/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Linux 5.4 compatibility shim for backported Linux 6.6.164 LTS EROFS
 * (plus official Linux 6.12.121 LTS ZSTD decompressor).
 * Strictly scoped to fs/erofs/.
 */
#ifndef __EROFS_FS_COMPAT_H
#define __EROFS_FS_COMPAT_H

#include <linux/kernel.h>
#include <linux/highmem.h>
#include <linux/mm.h>
#include <linux/pagemap.h>
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/blkdev.h>
#include <linux/bio.h>
#include <linux/uio.h>
#include <linux/sysfs.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/xattr.h>
#include <linux/moduleparam.h>
#include <linux/preempt.h>
#include <linux/sched/mm.h>

/* Preemptible kmap_local_page/kunmap_local (matches Linux 6.6 on !HIGHMEM arm64). */
#ifndef kmap_local_page
static inline void *erofs_kmap_local_page(struct page *page)
{
#ifdef CONFIG_HIGHMEM
	return kmap(page);
#else
	return page_address(page);
#endif
}
static inline void erofs_kunmap_local(const void *addr)
{
#ifdef CONFIG_HIGHMEM
	if (addr)
		kunmap(kmap_to_page((void *)addr));
#else
	(void)addr;
#endif
}
#define kmap_local_page(page)	erofs_kmap_local_page(page)
#define kunmap_local(addr)	erofs_kunmap_local(addr)
#endif

#ifndef in_range32
static inline bool erofs_in_range32(u32 val, u32 start, u32 len)
{
	return (val - start) < len;
}
#define in_range32(val, start, len) erofs_in_range32((u32)(val), (u32)(start), (u32)(len))
#endif

#ifndef sysfs_emit
static inline int erofs_sysfs_emit(char *buf, const char *fmt, ...)
{
	va_list args;
	int len;

	if (WARN(!buf || offset_in_page(buf),
		 "invalid sysfs_emit: buf:%p\n", buf))
		return 0;

	va_start(args, fmt);
	len = vscnprintf(buf, PAGE_SIZE, fmt, args);
	va_end(args);
	return len;
}
#define sysfs_emit(buf, fmt, ...) erofs_sysfs_emit(buf, fmt, ##__VA_ARGS__)
#endif

#ifndef alloc_inode_sb
#define alloc_inode_sb(sb, cache, gfp) kmem_cache_alloc((cache), (gfp))
#endif

#ifndef inode_set_ctime
static inline struct timespec64 inode_set_ctime(struct inode *inode,
						time64_t sec, long nsec)
{
	inode->i_ctime.tv_sec = sec;
	inode->i_ctime.tv_nsec = nsec;
	return inode->i_ctime;
}
#endif

#ifndef inode_get_ctime
static inline struct timespec64 inode_get_ctime(const struct inode *inode)
{
	return inode->i_ctime;
}
#endif

#ifndef mapping_set_large_folios
static inline void mapping_set_large_folios(struct address_space *mapping)
{
}
#endif

#ifndef FS_ALLOW_IDMAP
#define FS_ALLOW_IDMAP 0
#endif

#ifndef IOMAP_DAX
#define IOMAP_DAX 0
#endif

#ifndef BIO_MAX_VECS
#define BIO_MAX_VECS BIO_MAX_PAGES
#endif

#ifndef bio_in_atomic
#define bio_in_atomic() (!in_task() || irqs_disabled())
#endif

#ifndef bdev_nr_bytes
static inline loff_t erofs_bdev_nr_bytes(struct block_device *bdev)
{
	return i_size_read(bdev->bd_inode);
}
#define bdev_nr_bytes(bdev) erofs_bdev_nr_bytes(bdev)
#endif

#ifndef xattr_handler_can_list
static inline bool erofs_xattr_handler_can_list(const struct xattr_handler *handler,
						struct dentry *dentry)
{
	return handler && (!handler->list || handler->list(dentry));
}
#define xattr_handler_can_list(h, d) erofs_xattr_handler_can_list((h), (d))
#endif

#ifndef alloc_pages_bulk_array
static inline unsigned long erofs_alloc_pages_bulk_array(gfp_t gfp,
		unsigned long nr_pages, struct page **page_array)
{
	unsigned long i;

	for (i = 0; i < nr_pages; i++) {
		if (page_array[i])
			continue;
		page_array[i] = alloc_page(gfp);
		if (!page_array[i])
			break;
	}
	return i;
}
#define alloc_pages_bulk_array(gfp, nr, arr) erofs_alloc_pages_bulk_array(gfp, nr, arr)
#endif

#ifndef attach_page_private
static inline void erofs_attach_page_private(struct page *page, void *data)
{
	get_page(page);
	set_page_private(page, (unsigned long)data);
	SetPagePrivate(page);
}
static inline void *erofs_detach_page_private(struct page *page)
{
	void *data = (void *)page_private(page);

	if (!PagePrivate(page))
		return NULL;
	ClearPagePrivate(page);
	set_page_private(page, 0);
	put_page(page);
	return data;
}
#define attach_page_private(page, data) erofs_attach_page_private(page, data)
#define detach_page_private(page)       erofs_detach_page_private(page)
#endif

#ifndef errorfc
#define errorfc(fc, fmt, ...) errorf((fc), fmt, ##__VA_ARGS__)
#endif
#ifndef warnfc
#define warnfc(fc, fmt, ...)  warnf((fc), fmt, ##__VA_ARGS__)
#endif
#ifndef infofc
#define infofc(fc, fmt, ...)  infof((fc), fmt, ##__VA_ARGS__)
#endif

#ifndef bdev_open_by_path
struct erofs_bdev_handle {
	struct block_device *bdev;
};
#define bdev_handle erofs_bdev_handle
#define BLK_OPEN_READ FMODE_READ
static inline struct erofs_bdev_handle *erofs_bdev_open_by_path(
		const char *path, fmode_t mode, void *holder, const void *hops)
{
	struct erofs_bdev_handle *h;
	struct block_device *bdev;

	(void)hops;
	bdev = blkdev_get_by_path(path, mode | FMODE_EXCL, holder);
	if (IS_ERR(bdev))
		return ERR_CAST(bdev);
	h = kmalloc(sizeof(*h), GFP_KERNEL);
	if (!h) {
		blkdev_put(bdev, mode | FMODE_EXCL);
		return ERR_PTR(-ENOMEM);
	}
	h->bdev = bdev;
	return h;
}
static inline void erofs_bdev_release(struct erofs_bdev_handle *h)
{
	if (!h)
		return;
	blkdev_put(h->bdev, FMODE_READ | FMODE_EXCL);
	kfree(h);
}
#define bdev_open_by_path(p, m, ho, ops) erofs_bdev_open_by_path((p), (m), (ho), (ops))
#define bdev_release(h)                  erofs_bdev_release((h))
#endif

#endif /* __EROFS_FS_COMPAT_H */
