    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

    .equ  BROWSER_MENU_ID,   0x000B0E00
    .equ  BROWSER_LABEL_ID,  0x4000F004
    .equ  PREV_MENU_HOOK,    0x88EDA001
    .equ  PREV_LABEL_HOOK,   0x88EDA021

    .global BrowserMenuHook
    .type   BrowserMenuHook, %function
    .thumb_func
BrowserMenuHook:
    ldr.w   ip, =BROWSER_MENU_ID
    cmp     r2, ip
    beq     1f
    ldr.w   ip, =PREV_MENU_HOOK
    bx      ip
1:
    push    {r4, lr}
    bl      Browser_Open
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   BrowserMenuHook, . - BrowserMenuHook

    .balign 32
    .global BrowserLabelHook
    .type   BrowserLabelHook, %function
    .thumb_func
BrowserLabelHook:
    ldr.w   ip, =BROWSER_LABEL_ID
    cmp     r0, ip
    beq     2f
    ldr.w   ip, =PREV_LABEL_HOOK
    bx      ip
2:
    push    {r4, lr}
    mov     r0, r1
    bl      BrowserLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   BrowserLabelHook, . - BrowserLabelHook
