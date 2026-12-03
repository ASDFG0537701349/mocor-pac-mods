    .syntax unified
    .thumb
    .section .text.trampolines, "ax", %progbits

    .global SmsOptCheckR2
    .type   SmsOptCheckR2, %function
    .thumb_func
SmsOptCheckR2:
    push    {r0, r1, r3, r4, ip, lr}
    mov     r0, r4
    bl      SmsOptCheckHelper
    mov     r2, r0
    pop     {r0, r1, r3, r4, ip, pc}
    .size   SmsOptCheckR2, . - SmsOptCheckR2

    .global SmsOptCheckR1
    .type   SmsOptCheckR1, %function
    .thumb_func
SmsOptCheckR1:
    push    {r0, r2, r3, r4, ip, lr}
    mov     r0, r4
    bl      SmsOptCheckHelper
    mov     r1, r0
    pop     {r0, r2, r3, r4, ip, pc}
    .size   SmsOptCheckR1, . - SmsOptCheckR1
