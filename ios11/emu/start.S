.syntax unified
.arm
.section .text.start,"ax"
.globl _start
_start:
    mov r8, sp
    adr r4, _start
    ldr r5, =_start
    sub r4, r4, r5
    ldr r5, =__rel_start
    ldr r6, =__rel_end
    add r5, r5, r4
    add r6, r6, r4
1:  cmp r5, r6
    bhs 2f
    ldr r7, [r5], #8
    ldr r9, [r7, r4]
    add r9, r9, r4
    str r9, [r7, r4]
    b 1b
2:  bic sp, sp, #15
    mov r0, r8
    mov r1, r4
    bl start
    udf #0
