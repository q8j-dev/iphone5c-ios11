.syntax unified
.thumb
.text

.macro FN n
.globl \n
.p2align 2
.type \n, %function
.thumb_func
\n:
.endm

FN G_sigsetjmp
	movs r3, #0
	strd r2, r3, [r0, #0xB8]
	cmp r2, #0
	beq.w G_setjmp_bare

FN G_setjmp
	push.w {r0, lr}
	bl rt_mask_save
	pop.w {r0, lr}

FN G_setjmp_bare
	stmia r0!, {r4-r11}
	str sp, [r0], #4
	str lr, [r0], #4
	vstmia r0, {d8-d15}
	movs r0, #0
	movs r1, #0
	bx lr

FN G_siglongjmp
	ldr r3, [r0, #0xB8]
	cmp r3, #0
	beq.w G_longjmp_bare

FN G_longjmp
	push {r0, r2}
	bl rt_mask_restore
	pop {r0, r2}

FN G_longjmp_bare
	ldmia r0!, {r4-r11}
	ldr r1, [r0], #4
	ldr lr, [r0], #4
	vldmia r0, {d8-d15}
	mov sp, r1
	movs r1, #0
	movs r0, r2
	it eq
	moveq r0, #1
	bx lr
