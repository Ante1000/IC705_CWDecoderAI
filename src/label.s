@ Which flash slot is running: shown at start-up and on the Version page, as BI1BIF's firmware does.
.syntax unified
.arm
.text
.global slot_label_boot
slot_label_boot:                @ replaces the BL at 0x20164750
    mov r6, r0
    movw r0, #0x1cd
    strh r0, [sp, #0x50]
    mov r0, #0x16
    strh r0, [sp, #0x52]
    mov r0, #1
    mov r1, #0x10
    stm sp, {r0, r1, r4, r7}
    mov r1, #2
    str r1, [sp, #0x10]
    str r8, [sp, #0x14]
    movw r1, #0x752
    ldr ip, =0x2014288c
    bl label
    mov r0, r6
    cmp r0, #0
    ldr pc, =0x20164754
.global slot_label_page
slot_label_page:                @ replaces the BL at 0x20180f44
    ldr ip, =0x2014277c
    blx ip
    movw r0, #0x186
    strh r0, [sp, #0x1c]
    mov r0, #0x10
    str r0, [sp, #4]
    mov r0, #2
    str r0, [sp, #0x10]
    movw r1, #0x4e8
    ldr ip, =0x2014277c
    bl label
    ldr pc, =0x20180f48
label:
    ldr r2, =0x2038089d
    ldrb r2, [r2]
    cmp r2, #0
    adreq r2, 2f
    adrne r2, 1f
    mov r0, #0x12
    mov r3, #10
    bx ip
1:  .ascii "A CWL6.8.8d      "
    .byte 0
2:  .ascii "B CWL6.8.8d      "
    .byte 0
.ltorg
