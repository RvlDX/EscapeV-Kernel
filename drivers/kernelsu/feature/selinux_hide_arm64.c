// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 \xx
 *
 * This file is a downstream extension and NOT affiliated, endorsed by,
 * or maintained by the official KernelSU developers.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */

// selinux hide, arm64 only, mostly handlers. thas has random callbacks around

// callbacks
static void ksu_init_hook_transaction_ops_write(void);
static void ksu_init_hook_sel_handle_status_ops_open(void);

static void ksu_decide_inode_setxattr(bool sh_hooked);
static void ksu_decide_setprocattr(bool sh_hooked);
static bool ksu_selinux_hide_enabled __read_mostly;
static struct page *ksu_fake_status_page __read_mostly;

#if defined(CONFIG_ARM64) && defined(CONFIG_KALLSYMS)

// flag to check
#define KSU_HAS_ARM64_SELINUX_HIDE

#define __ksym_size(callsite)	ksu_get_ksym_size(callsite, (256 * sizeof(uint32_t)))
#define patch_arm64_branches_trampolined(callsite, symbol_addr, hook)	\
	arm64_branch_patch_trampolined(callsite, __ksym_size(callsite), symbol_addr, (uintptr_t)hook, true)

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 4, 0) && defined(KSU_COMPAT_HAS_SELINUX_STATE)
__attribute__((used)) struct page *sh_selinux_kernel_status_page(struct selinux_state *state)
#else
__attribute__((used)) struct page *sh_selinux_kernel_status_page(void)
#endif
{
	if (unlikely(!ksu_selinux_hide_enabled))
		goto orig_page;

	if (!ksu_is_seccomp_enabled())
		goto orig_page;

	if (current_uid().val < 10000)
		goto orig_page;

	assume(!!ksu_fake_status_page);
	if (unlikely(!ksu_fake_status_page))
		goto orig_page;

	if (IS_ENABLED(CONFIG_KSU_DEBUG))
		pr_info("selinux_hide: sel_open_handle_status: served fake_page\n");
	return ksu_fake_status_page;

orig_page:
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 4, 0) && defined(KSU_COMPAT_HAS_SELINUX_STATE)
	return selinux_kernel_status_page(&selinux_state);
#else
	return selinux_kernel_status_page();
#endif
}


static void patch_branch_sel_open_handle_status(void)
{
	uintptr_t target_callsite = kallsyms_lookup_retry("sel_open_handle_status");
	uintptr_t symbol_addr = kallsyms_lookup_retry("selinux_kernel_status_page");
	if (!symbol_addr || !target_callsite)
		goto hook_classic;

	int ret = patch_arm64_branches_trampolined(target_callsite, symbol_addr, (uintptr_t)&sh_selinux_kernel_status_page);
	pr_info("selinux_hide: hook_site: sel_open_handle_status->selinux_kernel_status_page ret: %d \n", ret);
	if (!ret)
		return;
hook_classic:
	pr_info("selinux_hide: fallback to function pointer hook!\n");
	ksu_init_hook_sel_handle_status_ops_open();
}

#define KSU_PENDING_DENY_SLOTS 64
struct ksu_pending_access_deny {
	pid_t tid;
	const struct file *file;
};
static struct ksu_pending_access_deny ksu_pending_deny_slots[KSU_PENDING_DENY_SLOTS];
static unsigned int ksu_pending_deny_cursor;
static DEFINE_SPINLOCK(ksu_pending_deny_lock);

static void ksu_set_pending_access_deny(const struct file *file, bool deny)
{
	pid_t tid = current->pid;
	unsigned long flags;
	int free_idx = -1;

	spin_lock_irqsave(&ksu_pending_deny_lock, flags);
	for (int i = 0; i < KSU_PENDING_DENY_SLOTS; i++) {
		if (ksu_pending_deny_slots[i].tid == tid) {
			if (deny) {
				ksu_pending_deny_slots[i].file = file;
			} else {
				ksu_pending_deny_slots[i].tid = 0;
				ksu_pending_deny_slots[i].file = NULL;
			}
			spin_unlock_irqrestore(&ksu_pending_deny_lock, flags);
			return;
		}
		if (free_idx < 0 && ksu_pending_deny_slots[i].tid == 0)
			free_idx = i;
	}
	if (deny) {
		int idx = (free_idx >= 0) ? free_idx :
			  (int)((ksu_pending_deny_cursor++) % KSU_PENDING_DENY_SLOTS);
		ksu_pending_deny_slots[idx].tid = tid;
		ksu_pending_deny_slots[idx].file = file;
	}
	spin_unlock_irqrestore(&ksu_pending_deny_lock, flags);
}

static bool ksu_take_pending_access_deny(const struct file *file)
{
	pid_t tid = current->pid;
	unsigned long flags;
	bool found = false;

	spin_lock_irqsave(&ksu_pending_deny_lock, flags);
	for (int i = 0; i < KSU_PENDING_DENY_SLOTS; i++) {
		if (ksu_pending_deny_slots[i].tid == tid) {
			if (ksu_pending_deny_slots[i].file == file)
				found = true;
			ksu_pending_deny_slots[i].tid = 0;
			ksu_pending_deny_slots[i].file = NULL;
			break;
		}
	}
	spin_unlock_irqrestore(&ksu_pending_deny_lock, flags);
	return found;
}

static char *sh_simple_transaction_get(struct file *file, const char __user *buf, size_t size)
{
	char *data = simple_transaction_get(file, buf, size);
	if (IS_ERR(data))
		return data;

	if (unlikely(!ksu_selinux_hide_enabled) ||
	    !ksu_is_seccomp_enabled() ||
	    current_uid().val < 10000)
		return data;

	ino_t ino = file_inode(file)->i_ino;
	if (!ksu_is_sel_txn_ino(ino))
		return data;

	bool deny_rule = false;
	bool hidden = ksu_mask_txn_hidden_types(ino, data, size, &deny_rule);

	if (IS_ENABLED(CONFIG_KSU_DEBUG)) {
		if (hidden)
			pr_info("selinux_hide: simple_transaction_get: masked: %.*s\n",
				(int)(size < 128 ? size : 128), data);
		else if (deny_rule)
			pr_info("selinux_hide: simple_transaction_get: deny rule: %.*s\n",
				(int)(size < 128 ? size : 128), data);
	}

	if (ino == KSU_SEL_ACCESS_INO)
		ksu_set_pending_access_deny(file, deny_rule);

	return data;
}

static void sh_simple_transaction_set(struct file *file, size_t n)
{
	ino_t ino = file_inode(file)->i_ino;
	bool deny_rule = (ino == KSU_SEL_ACCESS_INO) ?
			 ksu_take_pending_access_deny(file) : false;

	if (unlikely(!ksu_selinux_hide_enabled) ||
	    !ksu_is_seccomp_enabled() ||
	    current_uid().val < 10000 ||
	    ino != KSU_SEL_ACCESS_INO) {
		simple_transaction_set(file, n);
		return;
	}

	struct simple_transaction_argresp *ar = file->private_data;
	if (ar) {
		ssize_t new_len = ksu_rewrite_access_data(ar->data, deny_rule);
		if (new_len > 0)
			n = (size_t)new_len;
	}

	simple_transaction_set(file, n);
}

static void patch_branches_selinux_transaction_write(void)
{
	uintptr_t target_callsite = kallsyms_lookup_retry("selinux_transaction_write");
	uintptr_t symbol_addr = kallsyms_lookup_retry("simple_transaction_get");
	if (!symbol_addr || !target_callsite)
		goto hook_classic;

	uintptr_t landing_pad1 = 0x0;
	int ret = arm64_b_or_bl_patch(target_callsite, ksu_get_ksym_size(target_callsite, 32 * 4), symbol_addr, (uintptr_t)&sh_simple_transaction_get);
	if (ret == -ERANGE) {
		landing_pad1 = create_landing_pad_kernel((uintptr_t)&sh_simple_transaction_get);
		if (!!landing_pad1)
			ret = arm64_b_or_bl_patch(target_callsite, ksu_get_ksym_size(target_callsite, 32 * 4), symbol_addr, landing_pad1);
	}
	pr_info("selinux_hide: hook_site: selinux_transaction_write->simple_transaction_get ret: %d \n", ret);
	if (ret)
		goto hook_classic;

	symbol_addr = kallsyms_lookup_retry("simple_transaction_set");
	ret = patch_arm64_branches_trampolined(target_callsite, symbol_addr, (uintptr_t)&sh_simple_transaction_set);
	pr_info("selinux_hide: hook_site: selinux_transaction_write->simple_transaction_set ret: %d \n", ret);
	if (!ret)
		return;

	/**
	 * on LTO + CONFIG_MODULES=n this can fail. (EXPORT_SYMBOL becomes useless, compiler inlines simple_transaction_set)
	 * 
	 * inline, melted.
	 * ffffff80104ea128: f100041f     	cmp	x0, #0x1
	 * ffffff80104ea12c: 54fffdab     	b.lt	0xffffff80104ea0e0 <selinux_transaction_write+0x30>
	 * ffffff80104ea130: f13fe41f     	cmp	x0, #0xff9
	 * ffffff80104ea134: 540000c2     	b.hs	0xffffff80104ea14c <selinux_transaction_write+0x9c>
	 * ffffff80104ea138: f9406688     	ldr	x8, [x20, #0xc8]	// ar = file->private_data; 
	 * ffffff80104ea13c: d5033bbf     	dmb	ish			// smp_mb()
	 * ffffff80104ea140: f9000100     	str	x0, [x8]		// ar->size = n;
	 * ffffff80104ea144: aa1303e0     	mov	x0, x19
	 * ffffff80104ea148: 17ffffe6     	b	0xffffff80104ea0e0 <selinux_transaction_write+0x30>
	 * ffffff80104ea14c: d4210000     	brk	#0x800 			// BUG_ON()
	 * ffffff80104ea150: 14000000     	b	0xffffff80104ea150 <selinux_transaction_write+0xa0>
	 *
	 * non-inlined here, as normal.
	 * ffffff8010470194: f100041f     	cmp	x0, #0x1
	 * ffffff8010470198: 540000ab     	b.lt	0xffffff80104701ac <selinux_transaction_write+0x8c>
	 * ffffff801047019c: aa1403e0     	mov	x0, x20
	 * ffffff80104701a0: 97f8d990     	bl	0xffffff80102a67e0 <simple_transaction_set>
	 *
	 * however lets be opportunistic here, we keep the code, maybe we can get lucky
	 * so if second hook fails, we just gc the first one and fallback to fnptr
	 */
	symbol_addr = kallsyms_lookup_retry("simple_transaction_get");
	assume(!!symbol_addr);
	if (!!landing_pad1)
		ret = arm64_b_or_bl_patch(target_callsite, ksu_get_ksym_size(target_callsite, 32 * 4), landing_pad1, symbol_addr);
	else
		ret = arm64_b_or_bl_patch(target_callsite, ksu_get_ksym_size(target_callsite, 32 * 4), (uintptr_t)&sh_simple_transaction_get, symbol_addr);
	pr_info("selinux_hide: unhook_site: selinux_transaction_write->transaction_get ret: %d \n", ret);
	if (ret) // uh oh, indeterminate state, just warn and limp on
		pr_info("selinux_hide: unhook_site: selinux_transaction_write->transaction_get unhook failed! indeterminate state!\n");

hook_classic:
	pr_info("selinux_hide: fallback to function pointer hook!\n");
	ksu_init_hook_transaction_ops_write();
}

#define KSU_SELINUX_CTX_STACK_BUF 128

static void *security_context_to_sid_core_fn __read_mostly = nullptr;

/*
 * Prepare a writable copy of scontext and mask any hidden type in-place
 * BEFORE invoking stock security_context_to_sid_core(). Copying unconditionally
 * for eligible callers guarantees symmetric work between hidden and invalid
 * types and prevents executing full MLS + sidtab lookup on hidden contexts.
 */
static __always_inline int ksu_prepare_masked_context(
	const char *scontext, u32 scontext_len, gfp_t gfp_flags, int force,
	char *stack_buf, size_t stack_sz,
	char **out_alloc, const char **out_effective)
{
	*out_alloc = NULL;
	*out_effective = scontext;

	if (unlikely(!ksu_selinux_hide_enabled) ||
	    force ||
	    !scontext || !scontext_len ||
	    !ksu_is_seccomp_enabled() ||
	    current_uid().val < 10000)
		return 0;

	char *buf;
	if (likely(scontext_len < stack_sz)) {
		buf = stack_buf;
	} else if (scontext_len <= PAGE_SIZE) {
		buf = kmalloc(scontext_len + 1, gfp_flags);
		if (!buf)
			return ksu_should_destroy_context(scontext, scontext_len) ? -EINVAL : 0;
		*out_alloc = buf;
	} else {
		return ksu_should_destroy_context(scontext, scontext_len) ? -EINVAL : 0;
	}

	memcpy(buf, scontext, scontext_len);
	buf[scontext_len] = '\0';

	bool masked = ksu_mask_context_hidden_type(buf, scontext_len);
	if (IS_ENABLED(CONFIG_KSU_DEBUG) && masked)
		pr_info("selinux_hide: security_context_to_sid: masked: %.*s\n",
			(int)(scontext_len < 128 ? scontext_len : 128), scontext);

	*out_effective = buf;
	return 0;
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 4, 0) && defined(KSU_COMPAT_HAS_SELINUX_STATE)
static __nocfi int sh_security_context_to_sid_core(struct selinux_state *state, const char *scontext, u32 scontext_len, u32 *sid, u32 def_sid, gfp_t gfp_flags, int force)
{
	char tmp_onstack[KSU_SELINUX_CTX_STACK_BUF] __aligned(sizeof(long));
	char *tmp_alloc = NULL;
	const char *effective = scontext;
	int prep = ksu_prepare_masked_context(scontext, scontext_len, gfp_flags, force,
					      tmp_onstack, sizeof(tmp_onstack),
					      &tmp_alloc, &effective);
	if (unlikely(prep))
		return prep;

	int ret = ((typeof (sh_security_context_to_sid_core) *)security_context_to_sid_core_fn)(state, effective, scontext_len, sid, def_sid, gfp_flags, force);
	kfree(tmp_alloc);
	return ret;
}
#else
static __nocfi int sh_security_context_to_sid_core(const char *scontext, u32 scontext_len, u32 *sid, u32 def_sid, gfp_t gfp_flags, int force)
{
	char tmp_onstack[KSU_SELINUX_CTX_STACK_BUF] __aligned(sizeof(long));
	char *tmp_alloc = NULL;
	const char *effective = scontext;
	int prep = ksu_prepare_masked_context(scontext, scontext_len, gfp_flags, force,
					      tmp_onstack, sizeof(tmp_onstack),
					      &tmp_alloc, &effective);
	if (unlikely(prep))
		return prep;

	int ret = ((typeof (sh_security_context_to_sid_core) *)security_context_to_sid_core_fn)(effective, scontext_len, sid, def_sid, gfp_flags, force);
	kfree(tmp_alloc);
	return ret;
}
#endif

#define SECURITY_CONTEXT_TO_SID_sstate	struct selinux_state *state, const char *scontext, u32 scontext_len, u32 *sid, gfp_t gfp
__overloaded static int sh_security_context_to_sstate(SECURITY_CONTEXT_TO_SID_sstate)
{
	assume(!!&security_context_to_sid);
	char tmp_onstack[KSU_SELINUX_CTX_STACK_BUF] __aligned(sizeof(long));
	char *tmp_alloc = NULL;
	const char *effective = scontext;
	int prep = ksu_prepare_masked_context(scontext, scontext_len, gfp, 0,
					      tmp_onstack, sizeof(tmp_onstack),
					      &tmp_alloc, &effective);
	if (unlikely(prep))
		return prep;

	int ret = ((typeof(sh_security_context_to_sstate) *)security_context_to_sid)(state, effective, scontext_len, sid, gfp);
	kfree(tmp_alloc);
	return ret;
}

#define SECURITY_CONTEXT_TO_SID_gfp	const char *scontext, u32 scontext_len, u32 *sid, gfp_t gfp
__overloaded static int sh_security_context_to_sid_gfp(SECURITY_CONTEXT_TO_SID_gfp)
{
	assume(!!&security_context_to_sid);
	char tmp_onstack[KSU_SELINUX_CTX_STACK_BUF] __aligned(sizeof(long));
	char *tmp_alloc = NULL;
	const char *effective = scontext;
	int prep = ksu_prepare_masked_context(scontext, scontext_len, gfp, 0,
					      tmp_onstack, sizeof(tmp_onstack),
					      &tmp_alloc, &effective);
	if (unlikely(prep))
		return prep;

	int ret = ((typeof(sh_security_context_to_sid_gfp) *)security_context_to_sid)(effective, scontext_len, sid, gfp);
	kfree(tmp_alloc);
	return ret;
}

#define SECURITY_CONTEXT_TO_SID_legacy	const char *scontext, u32 scontext_len, u32 *sid
__overloaded static int sh_security_context_to_sid_legacy(SECURITY_CONTEXT_TO_SID_legacy)
{
	assume(!!&security_context_to_sid);
	char tmp_onstack[KSU_SELINUX_CTX_STACK_BUF] __aligned(sizeof(long));
	char *tmp_alloc = NULL;
	const char *effective = scontext;
	int prep = ksu_prepare_masked_context(scontext, scontext_len, GFP_KERNEL, 0,
					      tmp_onstack, sizeof(tmp_onstack),
					      &tmp_alloc, &effective);
	if (unlikely(prep))
		return prep;

	int ret = ((typeof(sh_security_context_to_sid_legacy) *)security_context_to_sid)(effective, scontext_len, sid);
	kfree(tmp_alloc);
	return ret;
}

#define sh_security_context_to_sid_overloaded _Generic(					\
(security_context_to_sid),								\
	int(*)(SECURITY_CONTEXT_TO_SID_sstate): sh_security_context_to_sstate,		\
	int(*)(SECURITY_CONTEXT_TO_SID_gfp): 	sh_security_context_to_sid_gfp,		\
	int(*)(SECURITY_CONTEXT_TO_SID_legacy): sh_security_context_to_sid_legacy	\
)

static inline int patch_branch_context_to_sid_inode_setxattr(void)
{
	uintptr_t target_callsite = kallsyms_lookup_retry("selinux_inode_setxattr");
	uintptr_t symbol_addr = kallsyms_lookup_retry("security_context_to_sid_core");
	if (!symbol_addr || !target_callsite)
		goto noncore_xattr;

	if (!security_context_to_sid_core_fn)
		security_context_to_sid_core_fn = (void *)symbol_addr;

	int ret = patch_arm64_branches_trampolined(target_callsite, symbol_addr, (uintptr_t)&sh_security_context_to_sid_core);
	pr_info("selinux_hide: hook_site: selinux_inode_setxattr->security_context_to_sid_core ret: %d \n", ret);
	if (!ret)
		goto success_xattr;
noncore_xattr:;
	target_callsite = kallsyms_lookup_retry("selinux_inode_setxattr");
	symbol_addr = kallsyms_lookup_retry("security_context_to_sid");
	if (!symbol_addr || !target_callsite)
		goto failure_xattr;

	ret = patch_arm64_branches_trampolined(target_callsite, symbol_addr, (uintptr_t)&sh_security_context_to_sid_overloaded);
	pr_info("selinux_hide: hook_site: selinux_inode_setxattr->security_context_to_sid ret: %d \n", ret);
	if (ret)
		goto failure_xattr;
success_xattr:
	ksu_decide_inode_setxattr(true);
	return ret;

failure_xattr:
	ksu_decide_inode_setxattr(false);
	return ret;
}

static inline int patch_branch_context_to_sid_procattr(void)
{
	uintptr_t target_callsite = kallsyms_lookup_retry("selinux_setprocattr");
	uintptr_t symbol_addr = kallsyms_lookup_retry("security_context_to_sid_core");
	if (!symbol_addr || !target_callsite)
		goto noncore_procattr;

	if (!security_context_to_sid_core_fn)
		security_context_to_sid_core_fn = (void *)symbol_addr;

	int ret = patch_arm64_branches_trampolined(target_callsite, symbol_addr, (uintptr_t)&sh_security_context_to_sid_core);
	pr_info("selinux_hide: hook_site: selinux_setprocattr->security_context_to_sid_core ret: %d \n", ret);
	if (!ret)
		goto success_procattr;
noncore_procattr:;
	target_callsite = kallsyms_lookup_retry("selinux_setprocattr");
	symbol_addr = kallsyms_lookup_retry("security_context_to_sid");
	if (!symbol_addr || !target_callsite)
		goto failure_procattr;

	ret = patch_arm64_branches_trampolined(target_callsite, symbol_addr, (uintptr_t)&sh_security_context_to_sid_overloaded);
	pr_info("selinux_hide: hook_site: selinux_setprocattr->security_context_to_sid ret: %d \n", ret);
	if (ret)
		goto failure_procattr;
success_procattr:
	ksu_decide_setprocattr(true);
	return ret;
failure_procattr:
	ksu_decide_setprocattr(false);
	return ret;
}

static inline int patch_branch_context_to_sid(void)
{
	patch_branch_context_to_sid_inode_setxattr();
	patch_branch_context_to_sid_procattr();
	return 0;
}

static inline void init_arm64_selinux_hide(void)
{
	pr_info("selinux_hide: init aarch64 dedicated implementation! \n");
	patch_branch_sel_open_handle_status();
	patch_branches_selinux_transaction_write();
	patch_branch_context_to_sid();
}

#undef patch_arm64_branches_trampolined
#undef __ksym_size

#endif // ARM64 && KALLSYMS
