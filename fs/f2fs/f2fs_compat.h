/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Linux 5.4 compatibility shim for official Linux 5.15.227 LTS F2FS backport.
 * Scoped strictly to fs/f2fs/ so core VFS/MM headers remain untouched.
 */
#ifndef _F2FS_54_COMPAT_H
#define _F2FS_54_COMPAT_H

#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/fs.h>
#ifndef FSCRYPT_NEED_OPS
#define FSCRYPT_NEED_OPS
#endif
#include <linux/fscrypt.h>
#include <linux/genhd.h>
#include <linux/ioprio.h>
#include <linux/mount.h>
#include <linux/pagemap.h>
#include <linux/statfs.h>
#include <linux/unicode.h>

#ifndef BIO_MAX_VECS
#define BIO_MAX_VECS BIO_MAX_PAGES
#endif

static inline unsigned int f2fs_compat_bio_max_segs(unsigned int nr_segs)
{
	return min_t(unsigned int, nr_segs, BIO_MAX_PAGES);
}
#ifndef bio_max_segs
#define bio_max_segs(nr_segs) f2fs_compat_bio_max_segs(nr_segs)
#endif

#ifndef IOPRIO_NR_LEVELS
#define IOPRIO_NR_LEVELS 8
#endif

#ifndef bdev_nr_sectors
static inline sector_t bdev_nr_sectors(struct block_device *bdev)
{
	return i_size_read(bdev->bd_inode) >> 9;
}
#endif

#ifndef sb_has_strict_encoding
static inline bool sb_has_strict_encoding(const struct super_block *sb)
{
	return sb->s_encoding_flags & 1; /* SB_ENC_STRICT_MODE_FL */
}
#endif

#ifndef u64_to_fsid
static inline __kernel_fsid_t u64_to_fsid(u64 v)
{
	return (__kernel_fsid_t){ .val = { (u32)v, (u32)(v >> 32) } };
}
#endif

#ifndef f2fs_compat_dotdot_name
static const struct qstr f2fs_dotdot_name = QSTR_INIT("..", 2);
#define dotdot_name f2fs_dotdot_name
#endif

#define f2fs_part_stat_read(bdev, field) part_stat_read((bdev)->bd_part, field)

#define fscrypt_dummy_policy fscrypt_dummy_context
#define fscrypt_free_dummy_policy(p) fscrypt_free_dummy_context(p)
#ifdef CONFIG_FS_ENCRYPTION
#define DUMMY_ENCRYPTION_ENABLED(sbi) \
	(unlikely(F2FS_OPTION(sbi).dummy_enc_policy.ctx != NULL))
#else
#define DUMMY_ENCRYPTION_ENABLED(sbi) (0)
#endif

static inline int f2fs_fscrypt_prepare_readdir(struct inode *dir)
{
	return fscrypt_get_encryption_info(dir);
}
#define fscrypt_prepare_readdir(dir) f2fs_fscrypt_prepare_readdir(dir)

#define i_uid_into_mnt(mnt_userns, inode) ((inode)->i_uid)
#define i_gid_into_mnt(mnt_userns, inode) ((inode)->i_gid)

/*
 * Linux 5.13 introduced fiemap_prep(); Linux 5.4 uses fiemap_check_flags()
 * plus basic range clamping.
 */
static inline int f2fs_compat_fiemap_prep(struct inode *inode,
					  struct fiemap_extent_info *fieinfo,
					  u64 start, u64 *len,
					  u32 supported_flags)
{
	u64 maxbytes = inode->i_sb->s_maxbytes;

	if (*len == 0)
		return -EINVAL;
	if (start >= maxbytes)
		return -EFBIG;
	if (*len > maxbytes - start)
		*len = maxbytes - start;
	supported_flags |= FIEMAP_FLAG_SYNC;
	if (fieinfo->fi_flags & FIEMAP_FLAG_SYNC) {
		int ret = filemap_write_and_wait(inode->i_mapping);

		if (ret)
			return ret;
	}
	return fiemap_check_flags(fieinfo, supported_flags);
}
#define fiemap_prep(inode, fieinfo, start, len, flags) \
	f2fs_compat_fiemap_prep((inode), (fieinfo), (start), (len), (flags))

#endif /* _F2FS_54_COMPAT_H */
