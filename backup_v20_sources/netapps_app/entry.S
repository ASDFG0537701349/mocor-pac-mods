    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

/*
 * Hook entry points of the "netapps" cave (0x88EDC000).
 * Their offsets (+0x00 menu, +0x20 label) are fixed: the Tools hook at
 * 0x88EDD000 chains to 0x88EDC001 / 0x88EDC021.
 *
 *   menu  : r2 = menu_id   -> returns 1 when handled, else tail-jumps down the chain
 *   label : r0 = text_id, r1 = MMI_STRING_T*  -> same convention
 */
    .equ  BROWSER_MENU_ID,   0x000B0F60
    .equ  DATA_MENU_ID,      0x000B0F20
    .equ  BROWSER_LABEL_ID,  0x4000F004
    .equ  DATA_LABEL_ID,     0x4000F006
    .equ  PREV_MENU_HOOK,    0x88EDA001     /* Israel maps */
    .equ  PREV_LABEL_HOOK,   0x88EDA021

    .global NetMenuHook
    .type   NetMenuHook, %function
    .thumb_func
NetMenuHook:                        /* cave + 0x00 */
    b.w     NetMenuImpl
    .size   NetMenuHook, . - NetMenuHook

    .balign 32
    .global NetLabelHook
    .type   NetLabelHook, %function
    .thumb_func
NetLabelHook:                       /* cave + 0x20 */
    b.w     NetLabelImpl
    .size   NetLabelHook, . - NetLabelHook

    .balign 4
    .type   NetMenuImpl, %function
    .thumb_func
NetMenuImpl:
    ldr.w   ip, =BROWSER_MENU_ID
    cmp     r2, ip
    beq     1f
    ldr.w   ip, =DATA_MENU_ID
    cmp     r2, ip
    beq     2f
    ldr.w   ip, =PREV_MENU_HOOK
    bx      ip
1:
    push    {r4, lr}
    bl      NetBrowser_Open
    movs    r0, #1
    pop     {r4, pc}
2:
    push    {r4, lr}
    bl      NetData_Toggle
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   NetMenuImpl, . - NetMenuImpl

    .balign 4
    .type   NetLabelImpl, %function
    .thumb_func
NetLabelImpl:
    ldr.w   ip, =BROWSER_LABEL_ID
    cmp     r0, ip
    beq     1f
    ldr.w   ip, =DATA_LABEL_ID
    cmp     r0, ip
    beq     2f
    ldr.w   ip, =PREV_LABEL_HOOK
    bx      ip
1:
    push    {r4, lr}
    mov     r0, r1
    bl      BrowserLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
2:
    push    {r4, lr}
    mov     r0, r1
    bl      DataLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   NetLabelImpl, . - NetLabelImpl
