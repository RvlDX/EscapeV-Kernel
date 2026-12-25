// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * EROFS ZSTD decompressor backported from upstream Linux 6.10 for 5.4 + ZSTD 1.5.7.
 */
#include <linux/moduleparam.h>
#include <linux/zstd.h>
#include <linux/vmalloc.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/highmem.h>
#include "compress.h"

#define Z_EROFS_ZSTD_MAX_DICT_SIZE	(1U << 20)

struct z_erofs_zstd {
	struct z_erofs_zstd *next;
	u8 bounce[PAGE_SIZE];
	void *wksp;
	size_t wksp_size;
	unsigned int max_window_size;
};

static DEFINE_SPINLOCK(z_erofs_zstd_lock);
static unsigned int z_erofs_zstd_max_dictsize;
static unsigned int z_erofs_zstd_nstrms;
static struct z_erofs_zstd *z_erofs_zstd_head;
static DECLARE_WAIT_QUEUE_HEAD(z_erofs_zstd_wq);

module_param_named(zstd_streams, z_erofs_zstd_nstrms, uint, 0444);

void z_erofs_zstd_exit(void)
{
	while (z_erofs_zstd_head) {
		struct z_erofs_zstd *strm = z_erofs_zstd_head;

		z_erofs_zstd_head = strm->next;
		vfree(strm->wksp);
		kfree(strm);
	}
	z_erofs_zstd_max_dictsize = 0;
}

int __init z_erofs_zstd_init(void)
{
	unsigned int i;

	if (!z_erofs_zstd_nstrms)
		z_erofs_zstd_nstrms = min_t(unsigned int, num_possible_cpus(), 4);

	for (i = 0; i < z_erofs_zstd_nstrms; ++i) {
		struct z_erofs_zstd *strm = kzalloc(sizeof(*strm), GFP_KERNEL);

		if (!strm)
			goto err;
		strm->next = z_erofs_zstd_head;
		z_erofs_zstd_head = strm;
	}
	return 0;
err:
	z_erofs_zstd_exit();
	return -ENOMEM;
}

int z_erofs_load_zstd_config(struct super_block *sb,
			     struct erofs_super_block *dsb,
			     void *data, int size)
{
	struct z_erofs_zstd_cfgs *zstd = data;
	unsigned int dict_size;

	if (!zstd || size < sizeof(struct z_erofs_zstd_cfgs)) {
		erofs_err(sb, "invalid zstd cfgs, size=%u", size);
		return -EINVAL;
	}
	if (zstd->format) {
		erofs_err(sb, "unsupported zstd format %u", zstd->format);
		return -EOPNOTSUPP;
	}
	if (zstd->windowlog > 10) {
		erofs_err(sb, "unsupported zstd windowlog %u", zstd->windowlog);
		return -EOPNOTSUPP;
	}
	dict_size = 1U << (zstd->windowlog + 10);
	if (dict_size > Z_EROFS_ZSTD_MAX_DICT_SIZE)
		return -EOPNOTSUPP;

	spin_lock(&z_erofs_zstd_lock);
	if (dict_size > z_erofs_zstd_max_dictsize)
		z_erofs_zstd_max_dictsize = dict_size;
	spin_unlock(&z_erofs_zstd_lock);
	return 0;
}

static struct z_erofs_zstd *z_erofs_zstd_get(unsigned int window_size)
{
	struct z_erofs_zstd *strm;

	while (1) {
		spin_lock(&z_erofs_zstd_lock);
		strm = z_erofs_zstd_head;
		if (strm) {
			z_erofs_zstd_head = strm->next;
			spin_unlock(&z_erofs_zstd_lock);
			break;
		}
		spin_unlock(&z_erofs_zstd_lock);
		wait_event(z_erofs_zstd_wq,
			   READ_ONCE(z_erofs_zstd_head) != NULL);
	}

	if (strm->max_window_size < window_size) {
		size_t needed = zstd_dstream_workspace_bound(window_size);
		void *wksp = vmalloc(needed);

		if (!wksp) {
			spin_lock(&z_erofs_zstd_lock);
			strm->next = z_erofs_zstd_head;
			z_erofs_zstd_head = strm;
			spin_unlock(&z_erofs_zstd_lock);
			wake_up(&z_erofs_zstd_wq);
			return ERR_PTR(-ENOMEM);
		}
		vfree(strm->wksp);
		strm->wksp = wksp;
		strm->wksp_size = needed;
		strm->max_window_size = window_size;
	}
	return strm;
}

static void z_erofs_zstd_put(struct z_erofs_zstd *strm)
{
	spin_lock(&z_erofs_zstd_lock);
	strm->next = z_erofs_zstd_head;
	z_erofs_zstd_head = strm;
	spin_unlock(&z_erofs_zstd_lock);
	wake_up(&z_erofs_zstd_wq);
}

int z_erofs_zstd_decompress(struct z_erofs_decompress_req *rq,
			    struct list_head *pagepool)
{
	const unsigned int nrpages_out =
		PAGE_ALIGN(rq->pageofs_out + rq->outputsize) >> PAGE_SHIFT;
	const unsigned int nrpages_in =
		PAGE_ALIGN(rq->inputsize) >> PAGE_SHIFT;
	struct super_block *sb = rq->sb;
	struct z_erofs_zstd *strm;
	zstd_dstream *dstream;
	zstd_in_buffer in_buf = { NULL, 0, 0 };
	zstd_out_buffer out_buf = { NULL, 0, 0 };
	u8 *copied = NULL, *kin = NULL, *kout = NULL;
	unsigned int in_left, out_left, pageofs_out = rq->pageofs_out;
	unsigned int ni = 0, no = 0, inputmargin = 0;
	unsigned int window_size;
	size_t zret;
	int ret = 0;

	if (!rq->inputsize || !rq->outputsize)
		return 0;

	window_size = READ_ONCE(z_erofs_zstd_max_dictsize);
	if (!window_size)
		window_size = Z_EROFS_ZSTD_MAX_DICT_SIZE;

	if (rq->inplace_io) {
		unsigned int rem = rq->inputsize, off = 0, i;

		copied = kvmalloc(rq->inputsize, GFP_KERNEL);
		if (!copied)
			return -ENOMEM;
		for (i = 0; i < nrpages_in && rem; ++i) {
			unsigned int chunk = min_t(unsigned int, rem, PAGE_SIZE);
			u8 *p = kmap_atomic(rq->in[i]);

			memcpy(copied + off, p, chunk);
			kunmap_atomic(p);
			off += chunk;
			rem -= chunk;
		}
		while (inputmargin < rq->inputsize && !copied[inputmargin])
			++inputmargin;
		if (inputmargin >= rq->inputsize) {
			kvfree(copied);
			return -EIO;
		}
		in_buf.src = copied + inputmargin;
		in_buf.size = rq->inputsize - inputmargin;
		in_buf.pos = 0;
		in_left = 0;
	} else {
		kin = kmap_atomic(rq->in[0]);
		while (inputmargin < PAGE_SIZE && inputmargin < rq->inputsize &&
		       !kin[inputmargin])
			++inputmargin;
		kunmap_atomic(kin);
		kin = NULL;
		if (inputmargin >= rq->inputsize)
			return -EIO;
		in_left = rq->inputsize - inputmargin;
	}

	strm = z_erofs_zstd_get(window_size);
	if (IS_ERR(strm)) {
		kvfree(copied);
		return PTR_ERR(strm);
	}

	dstream = zstd_init_dstream(strm->max_window_size, strm->wksp,
				    strm->wksp_size);
	if (!dstream) {
		ret = -EIO;
		goto out_put;
	}

	out_left = rq->outputsize;
	while (out_left || out_buf.pos < out_buf.size) {
		if (out_buf.pos == out_buf.size) {
			if (kout) {
				kunmap_atomic(kout);
				kout = NULL;
			}
			if (!out_left)
				break;
			if (no >= nrpages_out) {
				ret = -EFSCORRUPTED;
				break;
			}
			if (rq->out[no]) {
				kout = kmap_atomic(rq->out[no]);
				out_buf.dst = kout + pageofs_out;
			} else {
				out_buf.dst = strm->bounce + pageofs_out;
			}
			out_buf.size = min_t(unsigned int,
					     PAGE_SIZE - pageofs_out,
					     out_left);
			out_buf.pos = 0;
			out_left -= out_buf.size;
			pageofs_out = 0;
			++no;
		}

		if (in_buf.pos == in_buf.size && !copied) {
			unsigned int ofs = (ni == 0) ? inputmargin : 0;
			unsigned int chunk;

			if (kin) {
				kunmap_atomic(kin);
				kin = NULL;
			}
			if (ni >= nrpages_in || !in_left) {
				ret = -EFSCORRUPTED;
				break;
			}
			chunk = min_t(unsigned int, PAGE_SIZE - ofs, in_left);
			kin = kmap_atomic(rq->in[ni]);
			in_buf.src = kin + ofs;
			in_buf.size = chunk;
			in_buf.pos = 0;
			in_left -= chunk;
			++ni;
		}

		zret = zstd_decompress_stream(dstream, &out_buf, &in_buf);
		if (zstd_is_error(zret)) {
			erofs_err(sb, "zstd decompress failed (%u)",
				  zstd_get_error_code(zret));
			ret = -EFSCORRUPTED;
			break;
		}
		if (zret == 0) {
			if (out_left || out_buf.pos < out_buf.size)
				ret = -EFSCORRUPTED;
			break;
		}
	}

	if (kout)
		kunmap_atomic(kout);
	if (kin)
		kunmap_atomic(kin);
out_put:
	z_erofs_zstd_put(strm);
	kvfree(copied);
	return ret;
}
