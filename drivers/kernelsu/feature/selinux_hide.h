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

// selinux_hide's list, hand-rolled hazard pointers via C11 atomics

#ifndef __KSU_H_SELINUX_HIDE
#define __KSU_H_SELINUX_HIDE

void ksu_selinux_hide_init();
void ksu_selinux_hide_exit();

// selinuxfs transaction_ops inode numbers (enum sel_inos in security/selinux/selinuxfs.c)
#define KSU_SEL_CONTEXT_INO 5
#define KSU_SEL_ACCESS_INO  6
#define KSU_SEL_CREATE_INO  7
#define KSU_SEL_RELABEL_INO 8
#define KSU_SEL_USER_INO    9
#define KSU_SEL_MEMBER_INO  14

static inline bool ksu_is_sel_txn_ino(ino_t ino)
{
	return ino == KSU_SEL_CONTEXT_INO ||
	       ino == KSU_SEL_ACCESS_INO ||
	       ino == KSU_SEL_CREATE_INO ||
	       ino == KSU_SEL_RELABEL_INO ||
	       ino == KSU_SEL_USER_INO ||
	       ino == KSU_SEL_MEMBER_INO;
}

static inline bool ksu_is_sel_space(char c)
{
	unsigned char uc = (unsigned char)c;

	return uc == ' ' || uc == '\t' || uc == '\n' ||
	       uc == '\r' || uc == '\v' || uc == '\f' || uc == 0xa0;
}

// flex array
struct ksu_hide_buf {
	size_t len;
	char data[];
} __attribute__((aligned(sizeof(size_t))));

// types
// :type1:\0:type2:\0:type3:\0
static struct ksu_hide_buf *ksu_hide_type_list __read_mostly = nullptr;

// rules
// :src1:\0:tgt1:\0:src2:\0:tgt2:\0:src3:\0:tgt3:\0
static struct ksu_hide_buf *ksu_hide_rule_list __read_mostly = nullptr;

static DEFINE_MUTEX(selinux_hide_list_mutex);

static struct ksu_hide_buf *__percpu *ksu_selinux_hide_hazptr_slot __read_mostly = nullptr;

static inline void ksu_selinux_hide_alloc_hazptr_slot(void)
{
	ksu_selinux_hide_hazptr_slot = alloc_percpu(struct ksu_hide_buf *);

	// asshole assert nofail.
	if (!ksu_selinux_hide_hazptr_slot) {
		__builtin_trap();
		__builtin_unreachable();
	}

	unsigned int cpu;
	for_each_possible_cpu(cpu) {
		struct ksu_hide_buf **slot = per_cpu_ptr(ksu_selinux_hide_hazptr_slot, cpu);
		pr_info("selinux_hide: hazptr_slot: 0x%lx cpu: %u \n", (uintptr_t)slot, cpu);
	}
}

// NOTE: can ret null on uninitialized state
static inline struct ksu_hide_buf *ksu_selinux_hide_get_buf(struct ksu_hide_buf **g_buf)
{
	// reader has to pin its own slot
	preempt_disable();
	struct ksu_hide_buf **slot = this_cpu_ptr(ksu_selinux_hide_hazptr_slot);
	struct ksu_hide_buf *buf;

check_buf:
	buf = __atomic_load_n(g_buf, __ATOMIC_ACQUIRE);
	__atomic_store_n(slot, buf, __ATOMIC_RELEASE);

	if (buf != __atomic_load_n(g_buf, __ATOMIC_ACQUIRE))
		goto check_buf;

	return buf;
}

static inline void ksu_selinux_hide_put_buf(struct ksu_hide_buf **unused)
{
	struct ksu_hide_buf **slot = this_cpu_ptr(ksu_selinux_hide_hazptr_slot);
	__atomic_store_n(slot, NULL, __ATOMIC_RELEASE);

	preempt_enable();
}

static inline void ksu_selinux_hide_hazptr_free(struct ksu_hide_buf *old_ptr)
{
	if (!old_ptr)
		return;

	// acquire it on ALL cpus!
	// only free it once ALL slots say that their slot no longer contains old ptr
	unsigned int cpu;
	for_each_possible_cpu(cpu) {
		struct ksu_hide_buf **slot = per_cpu_ptr(ksu_selinux_hide_hazptr_slot, cpu);
		while (__atomic_load_n(slot, __ATOMIC_ACQUIRE) == old_ptr)
			cpu_relax();
	}

	kfree(old_ptr);
}

static inline bool ksu_colon_wrapped_eq(const char *wrapped, const char *raw, size_t raw_len)
{
	size_t wlen = strlen(wrapped);

	return wlen >= 3 &&
	       (wlen - 2) == raw_len &&
	       wrapped[0] == ':' &&
	       wrapped[wlen - 1] == ':' &&
	       !memcmp(wrapped + 1, raw, raw_len);
}

/*
 * Track custom types and (src, tgt) policy edges added by KernelSU/modules.
 * - Custom types (CMD_TYPE / CMD_ATTR) go to ksu_hide_type_list so context
 *   queries return -EINVAL (non-existent type on stock).
 * - CMD_TYPE_ATTR / CMD_TYPE_STATE are intentionally NOT added to type_list
 *   because modules often target existing stock domains (e.g. system_server,
 *   untrusted_app); hiding stock types breaks setcon() and context controls.
 * - Permission/transition edges go to ksu_hide_rule_list so /sys/fs/selinux/access
 *   rewrites the AV decision back to stock DENIED without returning -EINVAL
 *   on valid stock contexts.
 */
static noinline void ksu_add_shit_to_list(u32 cmd, const char *const args[])
{
	if (!args || !args[0] || !args[0][0])
		return;

	guarded_mutex_lock(&selinux_hide_list_mutex);

	if (cmd == KSU_SEPOLICY_CMD_TYPE || cmd == KSU_SEPOLICY_CMD_ATTR) {
		const char *name = args[0];
		size_t name_len = strlen(name);
		size_t needed_len = name_len + 3; // :type:\0

		if (ksu_hide_type_list) {
			size_t offset = 0;
			while (ksu_hide_type_list->len > offset) {
				const char *current_type = ksu_hide_type_list->data + offset;
				if (ksu_colon_wrapped_eq(current_type, name, name_len))
					return;
				offset += strlen(current_type) + 1;
			}
		}

		size_t old_len = ksu_hide_type_list ? ksu_hide_type_list->len : 0;
		size_t new_total_len = old_len + needed_len;

		struct ksu_hide_buf *new_ptr = kmalloc(sizeof(*new_ptr) + new_total_len, GFP_KERNEL | __GFP_NOFAIL);
		new_ptr->len = new_total_len;

		if (ksu_hide_type_list && old_len > 0)
			memcpy(new_ptr->data, ksu_hide_type_list->data, old_len);

		char *w_ptr = new_ptr->data + old_len;
		snprintf(w_ptr, needed_len, ":%s:", name);

		struct ksu_hide_buf *old_ptr = __atomic_exchange_n(&ksu_hide_type_list, new_ptr, __ATOMIC_ACQ_REL);
		ksu_selinux_hide_hazptr_free(old_ptr);

		pr_info("selinux_hide: tracking type: %s\n", w_ptr);

	} else if (cmd == KSU_SEPOLICY_CMD_NORMAL_PERM ||
		   cmd == KSU_SEPOLICY_CMD_XPERM ||
		   cmd == KSU_SEPOLICY_CMD_TYPE_TRANSITION ||
		   cmd == KSU_SEPOLICY_CMD_TYPE_CHANGE) {

		if (!args[1] || !args[1][0])
			return;

		const char *src = args[0];
		const char *tgt = args[1];
		size_t src_len = strlen(src);
		size_t tgt_len = strlen(tgt);
		size_t src_needed = src_len + 3; // :src:\0
		size_t tgt_needed = tgt_len + 3; // :tgt:\0
		size_t needed_len = src_needed + tgt_needed;

		if (ksu_hide_rule_list) {
			size_t offset = 0;
			while (ksu_hide_rule_list->len > offset) {
				const char *src_chk = ksu_hide_rule_list->data + offset;
				size_t src_sz = strlen(src_chk) + 1;

				const char *tgt_chk = src_chk + src_sz;
				size_t tgt_sz = strlen(tgt_chk) + 1;

				if (ksu_colon_wrapped_eq(src_chk, src, src_len) &&
				    ksu_colon_wrapped_eq(tgt_chk, tgt, tgt_len))
					return;

				offset += src_sz + tgt_sz;
			}
		}

		size_t old_len = ksu_hide_rule_list ? ksu_hide_rule_list->len : 0;
		size_t new_total_len = old_len + needed_len;

		struct ksu_hide_buf *new_ptr = kmalloc(sizeof(*new_ptr) + new_total_len, GFP_KERNEL | __GFP_NOFAIL);
		new_ptr->len = new_total_len;

		if (ksu_hide_rule_list && old_len > 0)
			memcpy(new_ptr->data, ksu_hide_rule_list->data, old_len);

		char *w_ptr_src = new_ptr->data + old_len;
		snprintf(w_ptr_src, src_needed, ":%s:", src);

		char *w_ptr_tgt = w_ptr_src + src_needed;
		snprintf(w_ptr_tgt, tgt_needed, ":%s:", tgt);

		struct ksu_hide_buf *old_ptr = __atomic_exchange_n(&ksu_hide_rule_list, new_ptr, __ATOMIC_ACQ_REL);
		ksu_selinux_hide_hazptr_free(old_ptr);

		pr_info("selinux_hide: tracking rule: %s %s\n", w_ptr_src, w_ptr_tgt);
	}
}

/*
 * Safe exact comparison of a colon-wrapped entry (":name:") against a raw
 * token slice, checking length first to avoid reading past the entry NUL.
 */
static inline bool ksu_wrapped_type_eq(const char *wrapped, size_t wrapped_len,
				       const char *raw, size_t raw_len)
{
	return wrapped_len >= 3 &&
	       (wrapped_len - 2) == raw_len &&
	       wrapped[0] == ':' &&
	       wrapped[wrapped_len - 1] == ':' &&
	       !memcmp(wrapped + 1, raw, raw_len);
}

/*
 * Extract the 3rd colon-delimited field ("type") from a single SELinux
 * context string ("user:role:type[:mls]"), stopping at the first NUL or
 * limit. Mirrors string_to_context_struct() in security/selinux/ss/services.c.
 */
static inline bool ksu_extract_type_span(const char *ctx, size_t limit,
					 size_t *out_off, size_t *out_len)
{
	size_t i = 0;

	/* Field 0: user */
	while (i < limit && ctx[i] && ctx[i] != ':')
		i++;
	if (i >= limit || ctx[i] != ':')
		return false;
	i++;

	/* Field 1: role */
	while (i < limit && ctx[i] && ctx[i] != ':')
		i++;
	if (i >= limit || ctx[i] != ':')
		return false;
	i++;

	/* Field 2: type (terminated by ':', NUL, or limit) */
	size_t type_start = i;
	while (i < limit && ctx[i] && ctx[i] != ':')
		i++;

	size_t type_len = i - type_start;
	if (!type_len)
		return false;

	*out_off = type_start;
	*out_len = type_len;
	return true;
}

/*
 * Check whether an extracted type token is present in ksu_hide_type_list.
 * Scans the full list without early exit and compares equal-length entries
 * with a constant-iteration XOR fold so hidden and invalid types execute
 * symmetric work.
 */
static bool ksu_type_in_hide_list(const char *type_str, size_t type_len)
{
	if (!type_str || !type_len)
		return false;

	struct ksu_hide_buf *type_buf __cleanup(ksu_selinux_hide_put_buf) =
		ksu_selinux_hide_get_buf(&ksu_hide_type_list);
	if (unlikely(!type_buf))
		return false;

	bool matched = false;
	size_t offset = 0;
	while (type_buf->len > offset) {
		const char *entry = type_buf->data + offset;
		size_t entry_len = strlen(entry);

		if (entry_len >= 3 && (entry_len - 2) == type_len &&
		    entry[0] == ':' && entry[entry_len - 1] == ':') {
			unsigned char diff = 0;
			for (size_t k = 0; k < type_len; k++)
				diff |= (unsigned char)(entry[1 + k] ^ type_str[k]);
			if (!diff)
				matched = true;
		}
		offset += entry_len + 1;
	}

	return matched;
}

/*
 * If ctx (bounded by limit and first NUL) names a hidden type in its 3rd
 * colon field, overwrite the last byte of that type in-place with '!'
 * (invalid in SELinux identifiers, non-NUL, non-colon, non-whitespace).
 * Keeps exact token length and leading byte so stock string_to_context_struct()
 * traverses the same user->role->type hashtab-miss -EINVAL path as an invalid
 * type.
 */
static bool ksu_mask_context_hidden_type(char *ctx, size_t limit)
{
	size_t type_off = 0, type_len = 0;

	if (!ctx || !limit)
		return false;

	if (!ksu_extract_type_span(ctx, limit, &type_off, &type_len))
		return false;

	bool matched = ksu_type_in_hide_list(ctx + type_off, type_len);
	size_t mask_pos = type_off + type_len - 1;
	char orig = ctx[mask_pos];
	ctx[mask_pos] = matched ? '!' : orig;
	return matched;
}

/*
 * Check whether a single context string (up to first NUL or limit) names
 * a hidden custom type in its 3rd colon field.
 */
static bool ksu_should_hide_type(const char *str, size_t limit)
{
	size_t type_off = 0, type_len = 0;

	if (!str || !limit || !str[0])
		return false;

	if (!ksu_extract_type_span(str, limit, &type_off, &type_len))
		return false;

	return ksu_type_in_hide_list(str + type_off, type_len);
}

static inline bool ksu_should_destroy_context(const char *str, size_t limit)
{
	return ksu_should_hide_type(str, limit);
}

/*
 * Extract the next whitespace-delimited token from str[*pos .. limit),
 * stopping strictly at the first NUL or limit. Mirrors sscanf("%s").
 */
static inline bool ksu_next_sel_token(const char *str, size_t limit,
				      size_t *pos,
				      size_t *tok_off, size_t *tok_len)
{
	size_t i = *pos;

	while (i < limit && str[i] && ksu_is_sel_space(str[i]))
		i++;

	size_t start = i;
	while (i < limit && str[i] && !ksu_is_sel_space(str[i]))
		i++;

	*pos = i;
	if (i == start)
		return false;

	*tok_off = start;
	*tok_len = i - start;
	return true;
}

/*
 * Check whether pre-parsed (scon, tcon) context tokens match a tracked
 * (src, tgt) policy edge in ksu_hide_rule_list by comparing their exact
 * 3rd colon fields (type).
 */
static bool ksu_should_deny_rule_tokens(const char *scon, size_t scon_len,
					const char *tcon, size_t tcon_len)
{
	size_t st_off = 0, st_len = 0;
	size_t tt_off = 0, tt_len = 0;

	if (!scon || !scon_len || !tcon || !tcon_len)
		return false;

	if (!ksu_extract_type_span(scon, scon_len, &st_off, &st_len) ||
	    !ksu_extract_type_span(tcon, tcon_len, &tt_off, &tt_len))
		return false;

	const char *s_type = scon + st_off;
	const char *t_type = tcon + tt_off;

	struct ksu_hide_buf *rule_buf __cleanup(ksu_selinux_hide_put_buf) =
		ksu_selinux_hide_get_buf(&ksu_hide_rule_list);
	if (unlikely(!rule_buf))
		return false;

	size_t offset = 0;
	while (rule_buf->len > offset) {
		const char *src_rule = rule_buf->data + offset;
		size_t src_len = strlen(src_rule);
		size_t src_sz = src_len + 1;

		const char *tgt_rule = src_rule + src_sz;
		size_t tgt_len = strlen(tgt_rule);
		size_t tgt_sz = tgt_len + 1;

		if (ksu_wrapped_type_eq(src_rule, src_len, s_type, st_len) &&
		    ksu_wrapped_type_eq(tgt_rule, tgt_len, t_type, tt_len))
			return true;

		offset += src_sz + tgt_sz;
	}

	return false;
}

/*
 * Check whether an access query ("scon tcon tclass") matches a tracked
 * (src, tgt) policy edge in ksu_hide_rule_list. Tokenizes whitespace
 * identically to sscanf("%s %s %hu") in sel_write_access().
 */
static inline bool ksu_should_deny_rule(const char *str, size_t limit)
{
	size_t pos = 0, s_off = 0, s_len = 0, t_off = 0, t_len = 0;

	if (!str || !limit || !str[0])
		return false;

	if (!ksu_next_sel_token(str, limit, &pos, &s_off, &s_len))
		return false;

	if (!ksu_next_sel_token(str, limit, &pos, &t_off, &t_len))
		return false;

	return ksu_should_deny_rule_tokens(str + s_off, s_len,
					   str + t_off, t_len);
}

/*
 * Mask hidden types in-place strictly within the context token(s) parsed by
 * each selinuxfs transaction node (matching security/selinux/selinuxfs.c):
 * - SEL_CONTEXT: single context up to first NUL (ignores post-NUL tail).
 * - SEL_USER: token 1 ("con") only (ignores user token & trailing fields).
 * - SEL_ACCESS / CREATE / RELABEL / MEMBER: tokens 1 & 2 ("scon", "tcon")
 *   only (ignores tclass, objname, 4th+ tail fields, and post-NUL tail).
 * For SEL_ACCESS, also evaluates *out_deny_rule on the parsed (scon, tcon).
 */
static bool ksu_mask_txn_hidden_types(ino_t ino, char *data, size_t size,
				      bool *out_deny_rule)
{
	if (out_deny_rule)
		*out_deny_rule = false;

	if (!data || !size)
		return false;

	if (ino == KSU_SEL_CONTEXT_INO)
		return ksu_mask_context_hidden_type(data, size);

	size_t pos = 0, s_off = 0, s_len = 0, t_off = 0, t_len = 0;

	if (!ksu_next_sel_token(data, size, &pos, &s_off, &s_len))
		return false;

	if (ino == KSU_SEL_USER_INO)
		return ksu_mask_context_hidden_type(data + s_off, s_len);

	bool hidden = ksu_mask_context_hidden_type(data + s_off, s_len);

	if (ksu_next_sel_token(data, size, &pos, &t_off, &t_len))
		hidden |= ksu_mask_context_hidden_type(data + t_off, t_len);

	if (!hidden && out_deny_rule && ino == KSU_SEL_ACCESS_INO && t_len)
		*out_deny_rule = ksu_should_deny_rule_tokens(
			data + s_off, s_len, data + t_off, t_len);

	return hidden;
}

/*
 * Normalize /sys/fs/selinux/access 6-field response for unprivileged callers:
 * - Always clamp avd_seqno to 1.
 * - Mask AVD_FLAGS_PERMISSIVE (0x1) so permissive state is never leaked.
 * - If deny_rule is true, reset AV fields to stock avd_init() denied state.
 */
static inline ssize_t ksu_rewrite_access_data(char *data, bool deny_rule)
{
	uint32_t avd_allowed, ff, avd_auditallow, avd_auditdeny, avd_seqno, avd_flags;

	if (sscanf(data, "%x %x %x %x %u %x",
		   &avd_allowed, &ff, &avd_auditallow,
		   &avd_auditdeny, &avd_seqno, &avd_flags) != 6)
		return -EINVAL;

	if (IS_ENABLED(CONFIG_KSU_DEBUG))
		pr_info("ar->data: before: %s\n", data);

	if (deny_rule) {
		avd_allowed = 0;
		avd_auditallow = 0;
		avd_auditdeny = 0xffffffff;
		avd_flags = 0;
	} else {
		avd_flags &= ~1U;
	}
	avd_seqno = 1;

	ssize_t new_len = scnprintf(data, SIMPLE_TRANSACTION_LIMIT,
				    "%x %x %x %x %u %x",
				    avd_allowed, ff, avd_auditallow,
				    avd_auditdeny, avd_seqno, avd_flags);

	if (IS_ENABLED(CONFIG_KSU_DEBUG))
		pr_info("ar->data: after: %s\n", data);

	return new_len;
}

#endif
