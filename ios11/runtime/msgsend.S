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

.macro LOOKUP hit miss
	ldr r9, [ip, #24]
	ldr r3, [ip, #16]
	and r9, r2, r9
	add r9, r3, r9, lsl #4
	ldr r3, [r9]
1:	cmp r3, r2
	bne 2f
	\hit
2:	cbz r3, 4f
	ldr r3, [ip, #16]
	cmp r9, r3
	beq 3f
	ldr r3, [r9, #-16]!
	b 1b
3:	ldr r3, [ip, #24]
	add r9, r9, r3, lsl #4
	ldr r3, [r9]
	b 1b
4:	\miss
.endm

.macro CALLIMP
	ldr ip, [r9, #8]
	movs r3, #0
	bx ip
.endm

.macro UNCACHED
	b.w G_uncached
.endm

.macro RETIMP
	ldr r0, [r9, #8]
	movs r1, #0
	bx lr
.endm

.macro RETNIL
	movs r0, #0
	movs r1, #0
	bx lr
.endm

FN G_objc_msgSend
	cmp r1, #0
	bmi 6f
	cbz r0, 7f
	ldr ip, [r0]
	bic ip, ip, #7
5:	LOOKUP CALLIMP UNCACHED
6:	lsr r9, r1, #28
	cmp r9, #15
	ite ne
	ldrne ip, =TAGGED
	ldreq ip, =TAGGED_EXT
	it eq
	ubfxeq r9, r1, #20, #8
	ldr ip, [ip, r9, lsl #3]
	b 5b
7:	movs r1, #0
	movs r2, #0
	movs r3, #0
	vmov.i32 q0, #0
	vmov.i32 q1, #0
	vmov.i32 q2, #0
	vmov.i32 q3, #0
	bx lr
.ltorg

FN G_objc_msgSendSuper
	ldr ip, [r0, #8]
	ldrd r0, r1, [r0]
	LOOKUP CALLIMP UNCACHED

FN G_objc_msgSendSuper2
	ldr ip, [r0, #8]
	ldrd r0, r1, [r0]
	ldr ip, [ip, #8]
	LOOKUP CALLIMP UNCACHED

FN G_cache_getImp
	mov ip, r0
	LOOKUP RETIMP RETNIL

FN G_uncached
	push {r0-r4, lr}
	vpush {d0-d7}
	sub sp, #128
	str ip, [sp]
	movs r3, #0
	str r3, [sp, #4]
	bl G_lookup3
	mov ip, r0
	add sp, #128
	vpop {d0-d7}
	pop {r0-r4, lr}
	bx ip
