.syntax unified
.arm
.text

@ Emulator-only entry called by the stock RTX thread startup.
.global cw_rtx_worker
cw_rtx_worker:
    ldr r4, =0x202d496c
.global cw_rtx_wait
cw_rtx_wait:
    mov r0, #1
    mvn r1, #0
    blx r4
    cmp r0, #8
    bne cw_rtx_wait
1:
    mov r0, #64
.ifdef LEAN
    bl cw_lab_work
.else
    bl 0x2037f8e8   @ v1.10.0 shares this worker with FT8, then enters cw_work_entry
.endif
    cmp r0, #64
    beq 1b                     @ Recheck if it may still be nonempty.
    b cw_rtx_wait

.ifdef CW_RTX_ALLOC_STATE
@ ACARS and FT8 modules on the card look here to see whether the panel is in use.
.section .fix.2036e808,"ax"
.global cw_state_anchor
cw_state_anchor:
    .word 0                    @ Initialized before any bridge uses the session.
.endif
