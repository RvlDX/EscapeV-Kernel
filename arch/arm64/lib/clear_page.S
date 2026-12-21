/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2012 ARM Ltd.
 */

#include <linux/linkage.h>
#include <linux/const.h>
#include <asm/assembler.h>
#include <asm/page.h>

/*
 * Clear page @dest
 *
 * Parameters:
 *	x0 - dest
 */
	.p2align 4
SYM_FUNC_START(clear_page)
	mrs	x1, dczid_el0
	and	w2, w1, #0x1f
	cmp	w2, #4			/* DZP == 0 && BS == 4 (64-byte ZVA) */
	b.ne	2f

	/* Fast path: 4x unrolled 64-byte DC ZVA (256B per iteration) */
	.p2align 4
1:	dc	zva, x0
	add	x2, x0, #64
	dc	zva, x2
	add	x3, x0, #128
	dc	zva, x3
	add	x4, x0, #192
	dc	zva, x4
	add	x0, x0, #256
	tst	x0, #(PAGE_SIZE - 1)
	b.ne	1b
	ret

2:	tbnz	x1, #4, 4f		/* Branch if DC ZVA is prohibited */
	and	w1, w1, #0xf
	mov	x2, #4
	lsl	x1, x2, x1

3:	dc	zva, x0
	add	x0, x0, x1
	tst	x0, #(PAGE_SIZE - 1)
	b.ne	3b
	ret

	/* Non-temporal fallback (mainline Linux 6.x) when DC ZVA prohibited */
4:	stnp	xzr, xzr, [x0]
	stnp	xzr, xzr, [x0, #16]
	stnp	xzr, xzr, [x0, #32]
	stnp	xzr, xzr, [x0, #48]
	add	x0, x0, #64
	tst	x0, #(PAGE_SIZE - 1)
	b.ne	4b
	ret
SYM_FUNC_END(clear_page)
EXPORT_SYMBOL(clear_page)
