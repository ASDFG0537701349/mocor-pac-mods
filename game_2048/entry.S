    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

    .global Game2048MenuHook
    .thumb_func
Game2048MenuHook:
    ldr     r3, =0x000B0C00
    cmp     r0, r3
    beq     1f
    ldr     r3, =0x88EC0101
    bx      r3
1:
    push    {r4, lr}
    bl      Game2048_Open
    movs    r0, #1
    pop     {r4, pc}

    .balign 32
    .global Game2048LabelHook
    .thumb_func
Game2048LabelHook:
    ldr     r3, =0x4000F002
    cmp     r0, r3
    beq     2f
    ldr     r3, =0x88EC0121
    bx      r3
2:
    b       Game2048Label_Fill
