/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Linux 5.4 compatibility shim for backported Linux 7.3.8 stable ZRAM.
 * Strictly scoped to drivers/block/zram/.
 */
#ifndef _ZRAM_COMPAT_H_
#define _ZRAM_COMPAT_H_

#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/highmem.h>
#include <linux/mm.h>
#include <linux/rwsem.h>
#include <linux/slab.h>
#include <linux/sysfs.h>
#include <linux/blkdev.h>
#include <linux/bio.h>
#include <linux/zsmalloc.h>

/* Preemptible kmap_local_page/kunmap_local (matches upstream on !HIGHMEM arm64). */
#ifndef kmap_local_page
static inline void *zram_kmap_local_page(struct page *page)
{
#ifdef CONFIG_HIGHMEM
	return kmap(page);
#else
	return page_address(page);
#endif
}
static inline void zram_kunmap_local(const void *addr)
{
#ifdef CONFIG_HIGHMEM
	if (addr)
		kunmap(kmap_to_page((void *)addr));
#else
	(void)addr;
#endif
}
#define kmap_local_page(page)	zram_kmap_local_page(page)
#define kunmap_local(addr)	zram_kunmap_local(addr)
#endif

#ifndef memzero_page
static inline void zram_memzero_page(struct page *page, size_t offset, size_t len)
{
	char *addr = kmap_local_page(page);

	memset(addr + offset, 0, len);
	kunmap_local(addr);
}
#define memzero_page(page, off, len) zram_memzero_page((page), (off), (len))
#endif

#ifndef sysfs_emit
static inline int zram_sysfs_emit(char *buf, const char *fmt, ...)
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
#define sysfs_emit(buf, fmt, ...) zram_sysfs_emit(buf, fmt, ##__VA_ARGS__)
#endif

#ifndef sysfs_emit_at
static inline int zram_sysfs_emit_at(char *buf, int at, const char *fmt, ...)
{
	va_list args;
	int len;

	if (WARN(!buf || offset_in_page(buf) || at < 0 || at >= PAGE_SIZE,
		 "invalid sysfs_emit_at: buf:%p at:%d\n", buf, at))
		return 0;

	va_start(args, fmt);
	len = vscnprintf(buf + at, PAGE_SIZE - at, fmt, args);
	va_end(args);
	return len;
}
#define sysfs_emit_at(buf, at, fmt, ...) zram_sysfs_emit_at(buf, at, fmt, ##__VA_ARGS__)
#endif

#ifndef kzalloc_obj
#define kzalloc_obj(var, ...)	kzalloc(sizeof(var), ##__VA_ARGS__ + 0 ? (__VA_ARGS__ + 0) : GFP_KERNEL)
#endif
#undef kzalloc_obj
#define __zram_kzalloc_1(var)		kzalloc(sizeof(var), GFP_KERNEL)
#define __zram_kzalloc_2(var, gfp)	kzalloc(sizeof(var), (gfp))
#define __zram_get_macro(_1, _2, NAME, ...) NAME
#define kzalloc_obj(...) __zram_get_macro(__VA_ARGS__, __zram_kzalloc_2, __zram_kzalloc_1)(__VA_ARGS__)

#ifndef kmalloc_obj
#define __zram_kmalloc_1(var)		kmalloc(sizeof(var), GFP_KERNEL)
#define __zram_kmalloc_2(var, gfp)	kmalloc(sizeof(var), (gfp))
#define kmalloc_obj(...) __zram_get_macro(__VA_ARGS__, __zram_kmalloc_2, __zram_kmalloc_1)(__VA_ARGS__)
#endif

#ifndef __cleanup
#define __cleanup(func) __attribute__((__cleanup__(func)))
#endif

#ifndef guard
typedef struct rw_semaphore *zram_rwsem_read_t;
typedef struct rw_semaphore *zram_rwsem_write_t;

static inline struct rw_semaphore *zram_guard_rwsem_read_init(struct rw_semaphore *s)
{
	down_read(s);
	return s;
}
static inline void zram_guard_rwsem_read_exit(struct rw_semaphore **sp)
{
	if (*sp)
		up_read(*sp);
}
static inline struct rw_semaphore *zram_guard_rwsem_write_init(struct rw_semaphore *s)
{
	down_write(s);
	return s;
}
static inline void zram_guard_rwsem_write_exit(struct rw_semaphore **sp)
{
	if (*sp)
		up_write(*sp);
}
#define __zram_cat2(a, b) a##b
#define __zram_cat(a, b)  __zram_cat2(a, b)
#define guard(_name) 	zram_##_name##_t __zram_cat(__guard_, __COUNTER__) 		__cleanup(zram_guard_##_name##_exit) = zram_guard_##_name##_init
#endif

#ifndef BIO_MAX_VECS
#define BIO_MAX_VECS BIO_MAX_PAGES
#endif

#ifndef bdev_nr_bytes
static inline loff_t zram_bdev_nr_bytes(struct block_device *bdev)
{
	return i_size_read(bdev->bd_inode);
}
#define bdev_nr_bytes(bdev) zram_bdev_nr_bytes(bdev)
#endif

#ifndef bdev_nr_sectors
static inline sector_t zram_bdev_nr_sectors(struct block_device *bdev)
{
	return i_size_read(bdev->bd_inode) >> SECTOR_SHIFT;
}
#define bdev_nr_sectors(bdev) zram_bdev_nr_sectors(bdev)
#endif

#ifndef bdev_is_partition
static inline bool zram_bdev_is_partition(struct block_device *bdev)
{
	return bdev->bd_partno != 0;
}
#define bdev_is_partition(bdev) zram_bdev_is_partition(bdev)
#endif

#ifndef sysfs_streq
#include <linux/string.h>
#endif

static inline unsigned long zram_zs_malloc_nid(struct zs_pool *pool,
					       size_t size, gfp_t flags,
					       int nid)
{
	unsigned long handle;

	(void)nid;
	handle = zs_malloc(pool, size, flags);
	/* Linux 5.4 zsmalloc uses zero, not an encoded errno, on failure. */
	return handle ? handle : (unsigned long)-ENOMEM;
}

static inline void zram_zs_obj_write(struct zs_pool *pool, unsigned long handle,
				     void *handle_mem, size_t mem_len)
{
	void *dst = zs_map_object(pool, handle, ZS_MM_WO);

	memcpy(dst, handle_mem, mem_len);
	zs_unmap_object(pool, handle);
}
#define zs_obj_write(pool, handle, mem, len) zram_zs_obj_write((pool), (handle), (mem), (len))

#ifndef memset_page
static inline void zram_memset_page(struct page *page, size_t offset, int val, size_t len)
{
	char *addr = kmap_local_page(page);

	memset(addr + offset, val, len);
	kunmap_local(addr);
}
#define memset_page(page, off, val, len) zram_memset_page((page), (off), (val), (len))
#endif

#ifndef memcpy_to_bvec
static inline void zram_memcpy_to_bvec(struct bio_vec *bvec, const char *from)
{
	char *to = kmap_local_page(bvec->bv_page);

	memcpy(to + bvec->bv_offset, from, bvec->bv_len);
	kunmap_local(to);
}
static inline void zram_memcpy_from_bvec(char *to, struct bio_vec *bvec)
{
	const char *from = kmap_local_page(bvec->bv_page);

	memcpy(to, from + bvec->bv_offset, bvec->bv_len);
	kunmap_local(from);
}
#define memcpy_to_bvec(bv, from)  zram_memcpy_to_bvec((bv), (from))
#define memcpy_from_bvec(to, bv)  zram_memcpy_from_bvec((to), (bv))
#endif

#ifndef system_dfl_wq
#define system_dfl_wq system_wq
#endif

#ifndef bio_advance_iter_single
#define bio_advance_iter_single(bio, iter, bytes) bio_advance_iter((bio), (iter), (bytes))
#endif

#ifndef GENHD_FL_NO_PART
#define GENHD_FL_NO_PART GENHD_FL_NO_PART_SCAN
#endif

#ifndef LZ4_ACCELERATION_DEFAULT
#define LZ4_ACCELERATION_DEFAULT 1
#endif

#endif /* _ZRAM_COMPAT_H_ */
