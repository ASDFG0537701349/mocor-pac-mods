    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

    .equ  MAPS_MENU_ID,    0x000B0D00
    .equ  MAPS_LABEL_ID,   0x4000F003
    .equ  PREV_MENU_HOOK,  0x88ED8001
    .equ  PREV_LABEL_HOOK, 0x88ED8021

    .global Maps_Entry
    .type   Maps_Entry, %function
    .thumb_func
Maps_Entry:
    ldr.w   ip, =MAPS_MENU_ID
    cmp     r2, ip
    beq     1f
    ldr.w   ip, =PREV_MENU_HOOK
    bx      ip
1:
    push    {r4, lr}
    bl      Maps_Open
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   Maps_Entry, . - Maps_Entry

    .balign 32
    .global MapsLabelHook
    .type   MapsLabelHook, %function
    .thumb_func
MapsLabelHook:
    ldr.w   ip, =MAPS_LABEL_ID
    cmp     r0, ip
    beq     2f
    ldr.w   ip, =PREV_LABEL_HOOK
    bx      ip
2:
    push    {r4, lr}
    mov     r0, r1
    bl      MapsLabel_Fill
    movs    r0, #1
    pop     {r4, pc}
    .ltorg
    .size   MapsLabelHook, . - MapsLabelHook
