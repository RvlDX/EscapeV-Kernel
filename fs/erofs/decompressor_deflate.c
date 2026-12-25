// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * EROFS DEFLATE decompressor backported from upstream Linux 6.6 for 5.4.
 */
#include <linux/moduleparam.h>
#include <linux/zlib.h>
#include <linux/vmalloc.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/highmem.h>
#include "compress.h"

struct z_erofs_deflate {
	struct z_erofs_deflate *next;
	struct z_stream_s z;
	u8 bounce[PAGE_SIZE];
};

static DEFINE_SPINLOCK(z_erofs_deflate_lock);
static unsigned int z_erofs_deflate_nstrms, z_erofs_deflate_avail_strms;
static struct z_erofs_deflate *z_erofs_deflate_head;
static DECLARE_WAIT_QUEUE_HEAD(z_erofs_deflate_wq);

module_param_named(deflate_streams, z_erofs_deflate_nstrms, uint, 0444);

void z_erofs_deflate_exit(void)
{
	while (z_erofs_deflate_head) {
		struct z_erofs_deflate *strm = z_erofs_deflate_head;

		z_erofs_deflate_head = strm->next;
		vfree(strm->z.workspace);
		kfree(strm);
	}
	z_erofs_deflate_avail_strms = 0;
}

int __init z_erofs_deflate_init(void)
{
	unsigned int i;

	if (!z_erofs_deflate_nstrms)
		z_erofs_deflate_nstrms = num_possible_cpus();

	for (i = 0; i < z_erofs_deflate_nstrms; ++i) {
		struct z_erofs_deflate *strm;

		strm = kzalloc(sizeof(*strm), GFP_KERNEL);
		if (!strm)
			goto err;
		strm->z.workspace = vmalloc(zlib_inflate_workspacesize());
		if (!strm->z.workspace) {
			kfree(strm);
			goto err;
		}
		strm->next = z_erofs_deflate_head;
		z_erofs_deflate_head = strm;
		++z_erofs_deflate_avail_strms;
	}
	return 0;
err:
	z_erofs_deflate_exit();
	return -ENOMEM;
}

int z_erofs_load_deflate_config(struct super_block *sb,
				struct erofs_super_block *dsb,
				void *data, int size)
{
	struct z_erofs_deflate_cfgs *dfl = data;

	if (!dfl || size < sizeof(struct z_erofs_deflate_cfgs)) {
		erofs_err(sb, "invalid deflate cfgs, size=%u", size);
		return -EINVAL;
	}
	if (dfl->windowbits > MAX_WBITS - 8) {
		erofs_err(sb, "unsupported deflate windowbits %u",
			  dfl->windowbits);
		return -EOPNOTSUPP;
	}
	return 0;
}

static struct z_erofs_deflate *z_erofs_deflate_get(void)
{
	struct z_erofs_deflate *strm;

	while (1) {
		spin_lock(&z_erofs_deflate_lock);
		strm = z_erofs_deflate_head;
		if (strm) {
			z_erofs_deflate_head = strm->next;
			--z_erofs_deflate_avail_strms;
			spin_unlock(&z_erofs_deflate_lock);
			return strm;
		}
		spin_unlock(&z_erofs_deflate_lock);
		wait_event(z_erofs_deflate_wq,
			   READ_ONCE(z_erofs_deflate_head) != NULL);
	}
}

static void z_erofs_deflate_put(struct z_erofs_deflate *strm)
{
	spin_lock(&z_erofs_deflate_lock);
	strm->next = z_erofs_deflate_head;
	z_erofs_deflate_head = strm;
	++z_erofs_deflate_avail_strms;
	spin_unlock(&z_erofs_deflate_lock);
	wake_up(&z_erofs_deflate_wq);
}

int z_erofs_deflate_decompress(struct z_erofs_decompress_req *rq,
			       struct list_head *pagepool)
{
	const unsigned int nrpages_out =
		PAGE_ALIGN(rq->pageofs_out + rq->outputsize) >> PAGE_SHIFT;
	const unsigned int nrpages_in =
		PAGE_ALIGN(rq->inputsize) >> PAGE_SHIFT;
	struct super_block *sb = rq->sb;
	struct z_erofs_deflate *strm;
	u8 *in_buf = NULL, *kin = NULL, *kout = NULL;
	unsigned int in_left, out_left, pageofs_out = rq->pageofs_out;
	unsigned int ni = 0, no = 0, inputmargin = 0;
	bool copied_in = false;
	int ret;

	if (!rq->inputsize || !rq->outputsize)
		return 0;

	if (rq->inplace_io) {
		unsigned int rem = rq->inputsize, off = 0, i;

		in_buf = kvmalloc(rq->inputsize, GFP_KERNEL);
		if (!in_buf)
			return -ENOMEM;
		for (i = 0; i < nrpages_in && rem; ++i) {
			unsigned int chunk = min_t(unsigned int, rem, PAGE_SIZE);
			u8 *p = kmap_atomic(rq->in[i]);

			memcpy(in_buf + off, p, chunk);
			kunmap_atomic(p);
			off += chunk;
			rem -= chunk;
		}
		copied_in = true;
		while (inputmargin < rq->inputsize && !in_buf[inputmargin])
			++inputmargin;
		if (inputmargin >= rq->inputsize) {
			kvfree(in_buf);
			return -EIO;
		}
	} else {
		kin = kmap_atomic(rq->in[0]);
		while (inputmargin < PAGE_SIZE && inputmargin < rq->inputsize &&
		       !kin[inputmargin])
			++inputmargin;
		kunmap_atomic(kin);
		kin = NULL;
		if (inputmargin >= rq->inputsize)
			return -EIO;
	}

	strm = z_erofs_deflate_get();
	ret = zlib_inflateInit2(&strm->z, -MAX_WBITS);
	if (ret != Z_OK) {
		z_erofs_deflate_put(strm);
		if (copied_in)
			kvfree(in_buf);
		return -EIO;
	}

	in_left = rq->inputsize - inputmargin;
	out_left = rq->outputsize;
	strm->z.avail_in = 0;
	strm->z.avail_out = 0;

	if (copied_in) {
		strm->z.next_in = in_buf + inputmargin;
		strm->z.avail_in = in_left;
		in_left = 0;
	}

	while (out_left) {
		if (!strm->z.avail_out) {
			if (kout) {
				kunmap_atomic(kout);
				kout = NULL;
			}
			if (no >= nrpages_out) {
				ret = -EFSCORRUPTED;
				break;
			}
			if (rq->out[no]) {
				kout = kmap_atomic(rq->out[no]);
				strm->z.next_out = kout + pageofs_out;
			} else {
				strm->z.next_out = strm->bounce + pageofs_out;
			}
			strm->z.avail_out = min_t(unsigned int,
						  PAGE_SIZE - pageofs_out,
						  out_left);
			out_left -= strm->z.avail_out;
			pageofs_out = 0;
			++no;
		}

		if (!strm->z.avail_in && !copied_in) {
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
			strm->z.next_in = kin + ofs;
			strm->z.avail_in = chunk;
			in_left -= chunk;
			++ni;
		}

		ret = zlib_inflate(&strm->z, Z_SYNC_FLUSH);
		if (ret == Z_STREAM_END) {
			ret = (out_left || strm->z.avail_out) ? -EFSCORRUPTED : 0;
			break;
		}
		if (ret != Z_OK) {
			erofs_err(sb, "deflate decompress failed (%d)", ret);
			ret = -EFSCORRUPTED;
			break;
		}
		if (!out_left && !strm->z.avail_out) {
			ret = 0;
			break;
		}
	}

	if (kout)
		kunmap_atomic(kout);
	if (kin)
		kunmap_atomic(kin);
	zlib_inflateEnd(&strm->z);
	z_erofs_deflate_put(strm);
	if (copied_in)
		kvfree(in_buf);
	return ret;
}
