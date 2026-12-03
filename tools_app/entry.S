    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

    .equ  TOOLS_MENU_ID,    0x000B0F80   /* was 0xB0F00 = Settings>About */
    .equ  TOOLS_LABEL_ID,   0x4000F005
    .equ  PREV_MENU_HOOK,   0x88EDC001
    .equ  PREV_LABEL_HOOK,  0x88EDC021

    .global Tools_Entry
    .type   Tools_Entry, %function
    .thumb_func
Tools_Entry:
    ldr.w   ip, =TOOLS_MENU_ID
    cmp     r2, ip
    beq     1f
    ldr.w   ip, =PREV_MENU_HOOK
    bx      ip
1:
    push    {r4, lr}
    bl      Tools_Open
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   Tools_Entry, . - Tools_Entry

    .balign 32
    .global ToolsLabelHook
    .type   ToolsLabelHook, %function
    .thumb_func
ToolsLabelHook:
    ldr.w   ip, =TOOLS_LABEL_ID
    cmp     r0, ip
    beq     2f
    ldr.w   ip, =PREV_LABEL_HOOK
    bx      ip
2:
    push    {r4, lr}
    mov     r0, r1
    bl      ToolsLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   ToolsLabelHook, . - ToolsLabelHook
