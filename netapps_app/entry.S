    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

/*
 * netapps cave (0x88EDC000), v21.  Head of both hook chains:
 *   0x88E6811C -> NetMenuHook  (cave+0x00)   r2 = menu_id
 *   0x88EF40C4 -> NetLabelHook (cave+0x20)   r0 = text_id, r1 = MMI_STRING_T*
 * Unhandled ids tail-jump to the Israel-maps hooks.
 *
 * Firmware patch targets in this cave (resolved from the ELF by build_v21.py):
 *   DialHook      <- b.w at 0x88AF3972 (special-code lookup of the dialer)
 *   EntryGate     <- b.w at 0x88678D0A (Dorado MMIAPIBROWSER Entry)
 *   SearchWrap    <- bl  at 0x88B75B5E (only caller of BRW_AccessPage)
 *   BtCheckScoOrA2dp <- bl at 0x8801694E (BT sniff timeout check, from v18)
 */
    .equ  DATA_MENU_ID,      0x000B0F20
    .equ  DATA_LABEL_ID,     0x4000F006
    .equ  DATAOFF_LABEL_ID,  0x4000F007
    .equ  PREV_MENU_HOOK,    MAPS_VA + 0x01
    .equ  PREV_LABEL_HOOK,   MAPS_VA + 0x21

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
    ldr.w   ip, =DATA_MENU_ID
    cmp     r2, ip
    beq     2f
    ldr.w   ip, =PREV_MENU_HOOK
    bx      ip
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
    ldr.w   ip, =DATA_LABEL_ID
    cmp     r0, ip
    beq     2f
    ldr.w   ip, =DATAOFF_LABEL_ID
    cmp     r0, ip
    beq     3f
    ldr.w   ip, =PREV_LABEL_HOOK
    bx      ip
2:
    push    {r4, lr}
    mov     r0, r1
    bl      DataLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
3:
    push    {r4, lr}
    mov     r0, r1
    bl      DataOffLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   NetLabelImpl, . - NetLabelImpl

/*
 * DialHook: replaces the first instruction (push.w {r4-fp,ip,lr}) of the
 * special-code lookup  int lookup(const char *s, uint8 len, int *id, int *type).
 * Our code -> returns 1 with id 0x7FFF (absent from the table, so the caller's
 * dispatch is a no-op) after acting on it; anything else runs the original.
 */
    .balign 4
    .global DialHook
    .type   DialHook, %function
    .thumb_func
DialHook:
    push    {r0, r1, r2, r3, r4, lr}
    bl      Dial_Match
    cmp     r0, #0
    pop.w   {r0, r1, r2, r3, r4, lr}
    bne     1f
    push.w  {r4, r5, r6, r7, r8, r9, r10, r11, ip, lr}   /* displaced original */
    ldr.w   ip, =0x88AF3977
    bx      ip
1:
    cbz     r2, 2f
    movw    ip, #0x7FFF
    str.w   ip, [r2]
2:
    cbz     r3, 3f
    movs    r0, #0
    str     r0, [r3]
3:
    movs    r0, #1
    bx      lr
    .ltorg
    .size   DialHook, . - DialHook

/*
 * EntryGate: replaces the first instruction (push.w {r4-r8,lr}) of the Dorado
 * browser Entry.  Only a request carrying our token (set by the dialer code)
 * gets through; every other caller (menus, shortcuts, links, WAP push) gets
 * the native "fail" result 1.
 */
    .balign 4
    .global EntryGate
    .type   EntryGate, %function
    .thumb_func
EntryGate:
    push    {r0, lr}
    bl      Entry_Permit
    cmp     r0, #0
    pop.w   {r0, lr}
    beq     1f
    push.w  {r4, r5, r6, r7, r8, lr}                     /* displaced original */
    ldr.w   ip, =0x88678D0F
    bx      ip
1:
    movs    r0, #1
    bx      lr
    .ltorg
    .size   EntryGate, . - EntryGate
