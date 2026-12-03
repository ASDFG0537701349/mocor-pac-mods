.syntax unified
.thumb
.section .text.hooks, "ax", %progbits

.global EpubMenuHook
.type EpubMenuHook, %function
.thumb_func
EpubMenuHook:
    movw ip, #0x0b00
    movt ip, #0x000b
    cmp  r2, ip
    bne  .Lmenu_orig
    push {r4, lr}
    bl   EpubReader_Open
    movs r0, #1
    pop  {r4, pc}
.Lmenu_orig:
    ldr.w ip, .Lmenu_orig_addr
    bx    ip
.align 2
.Lmenu_orig_addr:
    .word 0x88F75415

.global EpubLabelHook
.type EpubLabelHook, %function
.thumb_func
EpubLabelHook:
    ldr.w ip, .Llabel_id_val
    cmp   r0, ip
    beq   .Llabel_ours
    ldr.w ip, .Llabel_orig_addr
    bx    ip
.Llabel_ours:
    push {r4, lr}
    mov  r0, r1
    bl   EpubLabel_Fill
    movs r0, #1
    pop  {r4, pc}
.align 2
.Llabel_id_val:
    .word 0x4000F001
.Llabel_orig_addr:
    .word 0x88E59941
