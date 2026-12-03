    .syntax unified
    .thumb
    .section .text.entry, "ax", %progbits

    .equ TOOLS_MENU_ID, 0x000B0F80
    .equ ZIM_MENU_ID,   0x000B0F90
    .equ TOOLS_LABEL_ID, 0x4000F001
    .equ PREV_MENU_HOOK,  0x88EDC001
    .equ PREV_LABEL_HOOK, 0x88EDC021

    .global ZimMenuHook
    .type ZimMenuHook, %function
    .thumb_func
ZimMenuHook:
    b.w ZimMenuImpl

    .balign 32
    .global ZimLabelHook
    .type ZimLabelHook, %function
    .thumb_func
ZimLabelHook:
    b.w ZimLabelImpl

    .balign 4
    .thumb_func
ZimMenuImpl:
    ldr.w ip, =TOOLS_MENU_ID
    cmp r2, ip
    beq 1f
    ldr.w ip, =ZIM_MENU_ID
    cmp r2, ip
    beq 2f
    ldr.w ip, =PREV_MENU_HOOK
    bx ip
1:
    push {r4, lr}
    bl Tools_Open
    movs r0, #1
    pop {r4, pc}
2:
    push {r4, lr}
    bl ZimReader_Open
    movs r0, #1
    pop {r4, pc}
    .ltorg

    .balign 4
    .thumb_func
ZimLabelImpl:
    ldr.w ip, =TOOLS_LABEL_ID
    cmp r0, ip
    beq 3f
    ldr.w ip, =PREV_LABEL_HOOK
    bx ip
3:
    push {r4, lr}
    mov r0, r1
    bl ToolsLabel_Fill
    movs r0, #1
    pop {r4, pc}
    .ltorg
