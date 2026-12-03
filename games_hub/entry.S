    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

    .equ  GAMES_MENU_ID,   0x000B0C00
    .equ  GAMES_LABEL_ID,  0x4000F002
    .equ  PREV_MENU_HOOK,  0x88EC0101
    .equ  PREV_LABEL_HOOK, 0x88EC0121

    .global GamesMenuHook
    .type   GamesMenuHook, %function
    .thumb_func
GamesMenuHook:
    ldr.w   ip, =GAMES_MENU_ID
    cmp     r2, ip
    beq     1f
    ldr.w   ip, =PREV_MENU_HOOK
    bx      ip
1:
    push    {r4, lr}
    bl      GamesHub_Open
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   GamesMenuHook, . - GamesMenuHook

    .balign 32
    .global GamesLabelHook
    .type   GamesLabelHook, %function
    .thumb_func
GamesLabelHook:
    ldr.w   ip, =GAMES_LABEL_ID
    cmp     r0, ip
    beq     2f
    ldr.w   ip, =PREV_LABEL_HOOK
    bx      ip
2:
    push    {r4, lr}
    mov     r0, r1
    bl      GamesLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   GamesLabelHook, . - GamesLabelHook
