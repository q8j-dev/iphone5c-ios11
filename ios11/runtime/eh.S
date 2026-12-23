.syntax unified
.thumb
.text

.macro ENTER n target
.globl \n
.p2align 2
.type \n, %function
.thumb_func
\n:
	.fnstart
	.cantunwind
	sub sp, #160
	mov r1, r0
	add r2, sp, #16
	stmia r2, {r4-r11}
	add ip, sp, #160
	str ip, [sp, #52]
	str lr, [sp, #56]
	str lr, [sp, #60]
	add r3, sp, #64
	vstmia r3, {d8-d15}
	mov r0, sp
	bl \target
	ldr lr, [sp, #56]
	add sp, #160
	bx lr
	.fnend
.endm

ENTER E_RaiseException rt_eh_raise
ENTER E_Resume rt_eh_resume

.globl rt_eh_jump
.p2align 2
.type rt_eh_jump, %function
.thumb_func
rt_eh_jump:
	.fnstart
	.cantunwind
	orr ip, r1, #1
	add r3, r0, #64
	vldmia r3, {d8-d15}
	ldr r2, [r0, #52]
	ldr r1, [r0, #132]
	ldr r3, [r0, #128]
	add lr, r0, #16
	ldmia lr, {r4-r11}
	mov sp, r2
	mov r0, r3
	bx ip
	.fnend
