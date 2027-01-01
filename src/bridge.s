.syntax unified
.arm
.text

.macro save
    push {r0-r4, lr}
    mrs r4, cpsr
    push {r4, r5}
.endm

.macro restore
    pop {r4, r5}
    msr APSR_nzcvqg, r4
    pop {r0-r4, lr}
.endm

.macro skip_before_cw_init label
    .ifdef CW_SIM_BOOT
    ldr r4, =cw_state_anchor
    ldr r4, [r4]
    cmp r4, #0
    beq \label
    .endif
.endm

.global cw_touch_bridge
cw_touch_bridge:
    save
    skip_before_cw_init 1f
    bl cw_lab_touch
    cmp r0, #0
    beq 1f
    restore
    mov r0, #0
    ldr pc, =0x2007f078
1:
    restore
    @ Reissue the stock BL at 0x2007f074 for all other samples.
    ldr lr, =0x2007f078
    ldr pc, =0x201086e0

.global cw_input_bridge
cw_input_bridge:
    save
    skip_before_cw_init 1f
    bl cw_lab_input
1:
    restore
    @ Reissue the stock BL at 0x2007f10c.
    ldr lr, =0x2007f110
    ldr pc, =0x2007d45c

@ Icom asks for the brightness to send to the processor of the backlight. In the first 4 s after power on it is 25 % at
@ most; the stored setting is not touched.
.global cw_backlight_bridge
cw_backlight_bridge:
    push {r4, lr}
    ldr ip, =0x20061b74         @ the replaced call: the set or the automatic level, 0 to 255
    blx ip
    ldr r1, =0x20381e08         @ milliseconds since power on
    ldr r1, [r1]
    cmp r1, #4000
    bhs 1f
    cmp r0, #64
    movhi r0, #64
1:
    pop {r4, pc}

@ A finished block of the WLAN serial input of the IF-DSP, before Icom reads it: it carries the IF.
.global cw_wl_bridge
cw_wl_bridge:
    save
    skip_before_cw_init 1f
    ldr r0, [sp, #24]           @ the block: r4 as it was (the test above uses r4)
    bl cw_wl_feed
1:
    restore
    mov r0, #0                  @ the replaced instruction
    ldr pc, =0x20100194

.global cw_pcm_bridge
cw_pcm_bridge:
    save
    skip_before_cw_init 1f
    add r0, sp, #40
    bl cw_lab_pcm
1:
    restore
    @ Reissue the stock MOV at 0x2010ff90, then resume.
    mov r4, #0
    ldr pc, =0x2010ff94

.ifdef CW_RX_DIAGNOSTICS
.global cw_diag_raw_bridge
cw_diag_raw_bridge:
    save
    skip_before_cw_init 1f
    add r0, sp, #64             @ Original SP + 32, before the stock 6:1 copy.
    bl cw_diag_raw
1:
    restore
    ldr r0, [sp, #4]           @ Original AUDIO SCOPE flag load.
    ldr pc, =0x2010ff1c
.endif

.ifdef CW_RTX_DRAW
.global cw_rtx_draw_bridge
cw_rtx_draw_bridge:
    save
    skip_before_cw_init 1f
    push {r5, r12}
    vpush {d0-d7}
    vpush {d16-d31}
    vmrs r4, fpscr
    push {r4, r5}
    bl cw_rtx_draw
    pop {r4, r5}
    vmsr fpscr, r4
    vpop {d16-d31}
    vpop {d0-d7}
    pop {r5, r12}
1:
    restore
    @ Reissue the load immediately after stock frame composition.
    ldr r0, =0x20380c98
    ldr pc, =0x2013d590
.endif

.ifdef CW_SIM_BOOT
.global cw_sim_boot
cw_sim_boot:
    save
    and r0, r4, #0xbf
    cmp r0, #0x1f
    bne 2f
    skip_before_cw_init 1f
    b 2f
1:
    ldr r0, =0x20381e90
    ldr r0, [r0]                @ Current RTX thread
    cmp r0, #0
    beq 2f
    ldrb r0, [r0, #2]
    cmp r0, #0xf4               @ Original main task
    bne 2f
    ldr r0, =0x20380cc4
    ldr r0, [r0]                @ UI thread created by stock startup
    cmp r0, #0
    beq 2f
    ldrb r0, [r0, #2]
    cmp r0, #0xee
    bne 2f

    ldr r0, =0x2f400            @ panel state 6400, then Line (dictionary, text window) and the audio queue
    ldr ip, =0x20127b0c
    blx ip
    cmp r0, #0
    beq 2f
    mov r5, r0
    mov r1, #0
    ldr r2, =0x2f400
3:
    subs r2, r2, #4
    str r1, [r5, r2]
    bne 3b
    add r0, r5, #0x700
    ldr r2, =cw_rtx_worker
    str r2, [r0, #4]           @ State + 0x704: original RTX thread descriptor.
    mov r2, #0xe8
    str r2, [r0, #8]
    mov r2, #1
    str r2, [r0, #12]
    mov r2, #4096
    str r2, [r0, #16]
    add r0, r0, #4
    ldr ip, =0x202d49a1
    blx ip
    cmp r0, #0
    beq 4f
    str r0, [r5, #0x700]
    ldr r4, =cw_state_anchor
    str r5, [r4]
    b 2f
4:
    mov r0, r5
    ldr ip, =0x20127b5c
    blx ip
2:
    restore
    @ Resume the displaced original BL at 0x200d4fd4.
    ldr lr, =0x200d4fd8
    ldr pc, =0x2011e024
.endif

@ Stock ARM branches cannot reach Thumb code directly.
.ltorg
.global cw_open_entry
cw_open_entry:
    ldr pc, =cw_menu_decode
.global cw_voice_entry
cw_voice_entry:
    ldr pc, =cw_menu_voice
.global cw_work_entry
cw_work_entry:
    ldr pc, =cw_lab_work
.ltorg
.section .fix.2036cdc8,"ax"
    ldr pc, [pc, #-4]
    .word cw_lab_work

.text
@ 0x200845c0, Icom's change of band: ours first.
.balign 4
.global cw_band_bridge
cw_band_bridge:
    ldr ip, =cw_band
    bx ip
.global cw_band_stock
.type cw_band_stock, %function
cw_band_stock:
    push {r4-r10, lr}
    ldr pc, =0x200845c4

@ BAND page: one more tile in the free cell below GENE. r5: whole page being drawn; r7, r8, r9: Icom's drawing constants.
.global cw_tile_bridge
cw_tile_bridge:
    @ In place of Icom's last copy of the 1.8 tile, while that is still empty: the legends 1.8 and GENE come later.
    mov r10, lr
    ldr ip, =0x20147c58
    blx ip
    cmp r5, #0
    beq 1f
    @ One copy more, for 5.35 (the place of the 1.8 tile is still at sp+0x3c, its size at sp+0x26).
    movw r2, #0x610
    mov r1, #0
    add r0, sp, #0xc
    ldr ip, =0x20142198
    blx ip
    ldrh r0, [sp, #0x12]
    strh r0, [sp, #0x40]
    ldrh r0, [sp, #0x14]
    strh r0, [sp, #0x42]
    ldrh r0, [sp, #0x28]
    ldrh r1, [sp, #0x26]
    str r0, [sp, #4]
    str r1, [sp]
    add r1, sp, #0x40
    mov r2, #7
    add r3, sp, #0x3c
    mov r0, #7
    ldr ip, =0x20147c58
    blx ip
    mov r0, #34
    strh r0, [sp, #0x60]
    mov r0, #27
    strh r0, [sp, #0x62]
    mov r0, #0x2e
    str r0, [sp, #8]
    mov r0, #0x11
    str r0, [sp, #4]
    str r7, [sp, #0x14]
    str r9, [sp, #0xc]
    str r8, [sp, #0x10]
    str r8, [sp]
    mov r3, #4
    ldr r2, =cw_tile_text
    movw r1, #0x610
    mov r0, #7
    ldr ip, =0x2014277c
    blx ip
1:
    bx r10
.global cw_tile_text
cw_tile_text: .asciz "5.35"
.balign 4
.global cw_tile_zone
cw_tile_zone: .hword 12, 284, 350, 222, 264
.balign 4
.ltorg

@ RIT and its value in the red of the TX frame, delta-TX in Icom's yellow (39). Icom's own drawing calls follow.
@ 0x204bab5c+0x5c: 1 RIT, 2 delta-TX. The colour number is on the stack.
.global cw_gain_state_bridge        // r0: Icom's state of RFG
cw_gain_state_bridge:
    push {r4, lr}
    ldr ip, =cw_gain_state
    blx ip
    strb r0, [r8, #0x52]
    pop {r4, pc}
.global cw_gain_label_bridge        // r4: the place of RFG, already cleared
cw_gain_label_bridge:
    ldrb r0, [r6, #0x52]
    cmp r0, #0x80
    bxlo lr
    mov r1, r0
    mov r0, r4
    ldr ip, =cw_gain_label
    blx ip
    ldr pc, =0x2015d818
.global cw_nb_bridge                // sl: the screen's state; NB's place is cleared
cw_nb_bridge:
    push {r1, lr}
    ldr r0, [sp, #8+0x44]
    ldrb r1, [sl, #0x55]
    mov r2, #0
    ldr ip, =cw_off_sign
    blx ip
    pop {r1, pc}
.global cw_bright_bridge            // Icom draws a lit P.AMP, NB, NR or AN: its grey 6 a little brighter
cw_bright_bridge:
    ldr ip, [sp, #8]
    cmp ip, #6
    moveq ip, #0x63
    streq ip, [sp, #8]
    ldr pc, =0x2014277c
.ltorg
.global cw_nr_bridge                // the same for NR
cw_nr_bridge:
    push {r1, lr}
    ldr r0, [sp, #8+0x40]
    ldrb r1, [sl, #0x59]
    mov r2, #1
    ldr ip, =cw_off_sign
    blx ip
    pop {r1, pc}
.global cw_an_state_bridge          // r0: Icom's state of AN / MN
cw_an_state_bridge:
    push {r4, lr}
    ldr ip, =cw_an_state
    blx ip
    strb r0, [r8, #0x54]
    pop {r4, pc}
.global cw_an_label_bridge          // r4: the place of AN / MN, already cleared; r6: the screen's state
cw_an_label_bridge:
    push {r3, lr}
    ldrb r1, [r6, #0x54]
    cmp r1, #3
    blo 1f
    mov r0, r4
    mov r2, #2                  @ 3: AN
    movhi r2, #3                @ 5: MN
    mov r1, #0
    ldr ip, =cw_off_sign
    blx ip
1:  ldrb r0, [r6, #0x54]
    pop {r3, pc}
.global cw_memory_bridge            // Icom's painter of the memory number, its places cleared; r4: the state
cw_memory_bridge:
    ldrb ip, [r4, #0x6a]            @ 1: VFO A, 2: VFO B
    cmp ip, #1
    cmpne ip, #2
    ldrne pc, =0x2015eb7c           @ else on as Icom does
    pop {r4, r5, r6, r7, r8, sb, sl, lr}
    bx lr
.ltorg
.global cw_swr_state_bridge         // the state of the main screen is complete: P.AMP at r8+0x53
cw_swr_state_bridge:
    push {r4, lr}
    ldrb r0, [r8, #0x53]
    ldr ip, =cw_swr_state
    blx ip
    strb r0, [r8, #0x53]
    ldrb r0, [r8, #0x50]            @ COMP; Icom draws nothing for more than 1
    ldr ip, =cw_swr_state
    blx ip
    strb r0, [r8, #0x50]
    ldrb r0, [r8, #0x58]            @ EMR: SCAN while the radio scans
    ldr ip, =cw_scan_state
    blx ip
    strb r0, [r8, #0x58]
    pop {r4, lr}
    cmp r9, #0
    bx lr
.global cw_scan_label_bridge        // the state of the place of EMR, about to be drawn
cw_function_draw_bridge:                // five arguments: passed on untouched
    ldr ip, =cw_function_draw
    bx ip
    .pool
    .global cw_function_draw_bridge
cw_scan_label_bridge:
    push {r1, lr}
    ldr r0, [sp, #8+0x3c]
    ldrb r1, [sl, #0x58]
    ldr ip, =cw_scan_sign
    blx ip
    pop {r1, pc}
.global cw_rx_state_bridge          // r0: the RX/TX state about to be stored at r5
cw_rx_state_bridge:
    push {r1-r3, lr}
    skip_before_cw_init 1f
    ldr ip, =cw_rx_state
    blx ip
1:  strb r0, [r5]
    pop {r1-r3, pc}
.global cw_rx_index                  // the painter's picture number: without bit 7
cw_rx_index:
    ldrb r4, [r7, #0x28]
    and r4, r4, #0x7f
    bx lr
.global cw_squelch_bridge           // r4: the squelch of receiver r5 as just decided, r8: where it stands
cw_squelch_bridge:
    push {r3, lr}
    mov r0, r4
    mov r1, r5
    ldrb r2, [r8, r5]
    ldr ip, =cw_squelch
    blx ip
    mov r4, r0
    ldrb r0, [r8, r5]
    pop {r3, pc}
.global cw_swr_label_bridge         // r4: the place of P.AMP, already cleared
cw_swr_label_bridge:
    push {r3, lr}
    ldrb r1, [r6, #0x53]
    mov r0, r4
    ldr ip, =cw_swr_label
    blx ip
    pop {r3, pc}
.global cw_swr_small_bridge         // r0: the place of COMP, already cleared; the rest of Icom's function follows
cw_swr_small_bridge:
    push {r0, lr}
    ldr ip, =cw_swr_small
    blx ip
    pop {r0, lr}
    ldr pc, =0x2015d328
.global cw_register_force_bridge    // r0: draw the mode box in any case
cw_register_force_bridge:
    push {r4, lr}
    ldr ip, =cw_register_redraw
    blx ip
    pop {r4, lr}
    ldr pc, =0x2015ca64
.global cw_register_bridge          // the mode box has been drawn: r4 frame, r7 its place
cw_register_bridge:
    push {r3, lr}
    mov r0, r7
    ldr ip, =cw_register_label
    blx ip
    ldrb r0, [r4, #0x13b]
    pop {r3, pc}
.global cw_battery_state_bridge     // r0: Icom's picture of the battery, r4: the state of the main screen
cw_battery_state_bridge:
    push {r3, lr}
    ldr ip, =cw_battery_state
    blx ip
    strb r0, [r4, #0x2f]
    pop {r3, pc}
.global cw_battery_label_bridge     // painter of the battery, its place cleared: r4 the picture, r5 the place, r6 state
cw_battery_label_bridge:
    cmp r4, #8
    ldrne r0, =0x203196f0           @ Icom's own table of pictures
    bxne lr
    mov r0, r5
    ldrb r1, [r6, #5]
    ldr ip, =cw_bolt_label
    blx ip
    pop {r4, r5, r6, pc}            @ the end of Icom's painter
.global cw_volt_state_bridge        // r0: Icom's "USB COM", r4: the state of the main screen
cw_volt_state_bridge:
    push {r3, lr}
    mov r1, r4
    ldr ip, =cw_volt_state
    blx ip
    strb r0, [r4, #0x30]
    pop {r3, pc}
.global cw_af_state_bridge          // state of SPLIT / DUP just decided: r4 the state
cw_af_state_bridge:
    push {r1, r2, r3, lr}
    mov r0, r4
    ldr ip, =cw_af_state
    blx ip
    pop {r1, r2, r3, lr}
    ldr r0, =0x203809c7         @ the word of Icom's that stood here
    bx lr
.global cw_af_label_bridge          // painter of SPLIT / DUP, their places cleared: r5 the state, the widest at sp+0x1c
cw_af_label_bridge:
    ldrb r0, [r5, #0x4e]
    cmp r0, #4
    bxlo lr
    ldr r1, [sp, #0x1c]
    push {r4, lr}
    mov r2, r0
    mov r0, r1
    mov r1, r2
    ldr ip, =cw_af_label
    blx ip
    mov r0, #0                  @ nothing of Icom's to draw
    pop {r4, pc}
.global cw_temp_label_bridge        // painter of the signs left of the battery, cleared: r4 state, r6 first place
cw_temp_label_bridge:
    push {r3, lr}
    ldrb r0, [r4, #0x2b]
    cmp r0, #0
    bne 1f
    mov r0, r6
    ldrb r1, [r4, #0x2a]
    ldr ip, =cw_temp_label
    blx ip
    mov r0, #0
1:  pop {r3, pc}
.global cw_volt_label_bridge        // in the painter of "USB COM", its place cleared: r4 the flag, r5 the place
cw_volt_label_bridge:
    cmp r4, #2
    ldrlo r0, =0x203194d6           @ Icom's own table of pictures, for 0 and 1
    bxlo lr
    mov r0, r5
    mov r1, r4
    ldr ip, =cw_volt_label
    blx ip
    pop {r4, r5, r6, pc}            @ the end of Icom's painter
.global cw_ruler_bridge             // in the painter of the scope, where nothing has changed its ruler
cw_ruler_bridge:
    push {r0-r4, r12, lr}           @ seven words and one below: the stack stays eight-aligned
    sub sp, sp, #4
    mov r0, #0
    skip_before_cw_init 1f
    ldr ip, =cw_ruler_due
    blx ip
1:  cmp r0, #0
    add sp, sp, #4
    pop {r0-r4, r12, lr}
    ldreq pc, =0x2014b178           @ on to Icom's own comparison
    ldr pc, =0x2014b1ec             @ draw the ruler
.global cw_net_entry                // the network thread starts here, in ARM state, and returns to RTX
cw_net_entry:
    ldr pc, =cw_net_thread
.global cw_ruler_label            @ in place of the call that draws a figure of the ruler
cw_ruler_label:
    push {r0-r3, ip, lr}
    ldr r0, [sp, #36]             @ the fourth word of the caller's stack: where
    mov r1, r3                    @ and how many characters
    bl cw_ruler_hides
    cmp r0, #0
    pop {r0-r3, ip, lr}
    bxne lr
    ldr pc, =0x2014277c
.global cw_ruler_text_bridge        // at the end of the painter of the frequency ruler: its layer at sp+0x68
cw_ruler_text_bridge:
    ldr r0, [sp, #0x68]
    skip_before_cw_init 1f
    ldr ip, =cw_ruler_text
    blx ip                          @ the stack is eight-aligned here
1:  add sp, sp, #0x6c
    pop {r4, r5, r6, r7, r8, r9, r10, r11, pc}
.global cw_usb_place_bridge         // in the same painter: where "USB COM" goes in its widened place
cw_usb_place_bridge:
    adr r3, 1f
    bx lr
1:  .hword 4, 0, 0, 0, 0, 0
.global cw_volt_clear_bridge        // in the painter of T1 / M1, which clears its empty places: r4 the state
cw_volt_clear_bridge:
    ldrb r3, [r4, #0x31]
    cmp r3, #0
    bne 1f
    ldrb r3, [r4, #0x30]
    cmp r3, #2
    bxhs lr                         @ the voltage reaches into them, and they are empty already
1:  ldr pc, =0x201431c8
.global cw_clock_state_bridge       // r0: 1, the clock is shown
cw_clock_state_bridge:
    push {r4, lr}
    ldr ip, =cw_clock_state
    blx ip
    strb r0, [r4, #0x3f]
    pop {r4, pc}
.global cw_clock_label_bridge       // r4: the screen's state; the places are already cleared
cw_clock_label_bridge:
    ldrb r2, [r4, #0x3f]
    tst r2, #0x80
    bne 1f
    tst r2, #0x10               @ no colon in this half: it blinks
    movne r2, #0
    bx lr
1:
    ldr ip, =cw_clock_label
    blx ip
    ldr pc, =0x2015c834
.global cw_clock_dot_bridge         // r4 as above; the clock has just been drawn
cw_clock_dot_bridge:
    push {r3, lr}
    ldrb r0, [r4, #0x3f]
    tst r0, #0x40
    ldrne ip, =cw_clock_dot
    blxne ip
    ldrb r0, [r4, #0x40]
    ldrb r3, [r4, #0x42]
    cmp r3, #0
    beq 1f
    cmp r0, #11                 @ a value of NB, NR, FIL or SQL: the orange picture of RF PWR carries it
    cmpne r0, #14
    cmpne r0, #21
    cmpne r0, #12
    beq 2f
    b 1f
2:  mov r0, #5
1:  pop {r3, pc}
.global cw_popup_bridge             // r4 as above; r0: Icom's long window with a value is to be drawn
cw_popup_bridge:
    ldrb r0, [r4, #0x42]
    ldrb ip, [r4, #0x40]
    cmp ip, #12                 @ SQL, unless it is NB DEPTH itself
    bne 1f
    ldr ip, =0x203e8504
    ldrb ip, [ip]
    cmp ip, #16
    moveq r0, #0
    bx lr
1:  cmp ip, #11
    cmpne ip, #14
    cmpne ip, #21
    moveq r0, #0                @ not for NB, NR and FIL
    bx lr
.global cw_badge_text_bridge        // in the painter of the sign: r2 its text, r3 the length, r5 the screen's state
cw_badge_text_bridge:
    ldr r2, [sp, #0x20]
    ldrb ip, [r5, #0x40]
    cmp ip, #21                 @ FIL and SQL: their names too are ours
    cmpne ip, #12
    beq 1f
    ldrb ip, [r5, #0x42]
    cmp ip, #0
    bxeq lr
    ldrb ip, [r5, #0x40]
    cmp ip, #11
    cmpne ip, #14
    bxne lr
1:  push {r0, r1, r4, lr}
    mov r0, r5
    add r1, sp, #16+0x1c        @ a word of the painter's frame that is no longer read
    ldr ip, =cw_knob_value      @ r2 and r3 as they stand are its third and fourth argument
    blx ip
    mov r2, r0
    mov r3, r1
    pop {r0, r1, r4, pc}
.global cw_knob_state_bridge        // r0: a value is shown, r1: the screen's state
cw_knob_state_bridge:
    push {r1, lr}
    ldr ip, =cw_knob_popup
    blx ip
    pop {r1, lr}
    strb r0, [r1, #0x42]
    bx lr
.global cw_knob_turn_bridge
cw_knob_turn_bridge:
    ldr pc, =cw_knob_turn
.ltorg
.global cw_clock_set_bridge
cw_clock_set_bridge:
    push {r4, lr}
    ldr ip, =0x200e4698
    blx ip
    ldr ip, =rtc_written
    blx ip
    ldr ip, =cw_clock_set
    blx ip
    pop {r4, pc}
.global cw_clock_hand_bridge        // the clock set by hand, over CI-V or from the network
cw_clock_hand_bridge:
    push {r4, lr}
    ldr ip, =0x200e4698
    blx ip
    ldr ip, =cw_rtc_manual
    blx ip
    ldr ip, =cw_clock_forget
    blx ip
    pop {r4, pc}
.global cw_clock_same_bridge        // GPS time and clock compared; r4: Icom's GPS time, r6, r7: too far off for the first, a later time
cw_clock_same_bridge:
    push {r0-r2, lr}
    mov r0, r4                      @ GPS time and the clock, side by side
    ldr ip, =cw_gps_compare
    blx ip
    ldrb r2, [r4, #0x12]
    tst r2, #1
    moveq r2, r6
    movne r2, r7
    cmp r2, #0
    bne 1f
    ldr ip, =0x200e4778             // 0: no clock to compare with
    blx ip
    cmp r0, #0
    beq 1f
    ldr ip, =cw_clock_set
    blx ip
1:  pop {r0-r2, lr}
    ldr pc, =0x2021ec20
.global cw_colour_bridge
cw_colour_bridge:
    ldr pc, =cw_colour
.global cw_meter_bridge             // r7: the level, r4: where it goes
cw_meter_bridge:
    push {r4, lr}
    mov r0, r7
    ldr ip, =cw_meter
    blx ip
    strh r0, [r4]
    pop {r4, pc}
.global cw_scope_bridge             // r0: the place touched
cw_scope_bridge:
    ldr pc, =cw_scope_place
.ltorg
.global cw_rit_bridge
cw_rit_bridge:
    ldr ip, =0x204babb8
    ldrb ip, [ip]
    cmp ip, #2
    moveq ip, #39
    streq ip, [sp, #8]
    cmp ip, #1
    moveq ip, #9
    streq ip, [sp, #8]
    ldr pc, =0x2014277c
.global cw_rit_value_bridge
cw_rit_value_bridge:
    ldr ip, =0x204babb8
    ldrb ip, [ip]
    cmp ip, #2
    moveq ip, #39
    streq ip, [sp, #4]
    cmp ip, #1
    moveq ip, #9
    streq ip, [sp, #4]
    ldr pc, =0x2014252c
.global cw_image_bridge
cw_image_bridge:
    ldr pc, =cw_image
.ltorg

// Icom's page builder has filled the list of a SET page: r5 rows of {kind, number} at r10.
// MENU > GPS > GPS SET also gets Icom's own "GPS Time Correct" (setting 0xb0, else only under Time Set).
.global cw_gps_page
cw_gps_page:
    push {r0-r2, lr}
    movw r0, #0x84c9
    movt r0, #0x203e
    ldrh r0, [r0]
    cmp r0, #0xdb
    bne 1f
    add r1, r5, r5, lsl #1
    add r1, r1, r10
    mov r2, #2
    strb r2, [r1]
    mov r2, #0xb0
    strb r2, [r1, #1]
    mov r2, #0
    strb r2, [r1, #2]
    add r5, r5, #1
1:  pop {r0-r2, lr}
    cmp r9, #0
    ldr pc, =0x200a1cd4
.ltorg

// The key scanner is about to store the code of a new press (r4). cw_key_code() may take the press for itself: then
// r4 is 0, for the scanner's caller as well.
.global cw_key_code_bridge
cw_key_code_bridge:
    push {r3, lr}
    mov r0, r4
    bl cw_key_code
    mov r4, r0
    strb r4, [r7, #5]
    pop {r3, pc}
.ltorg

// MAIN DIAL Auto TS: how fast the dial turns is measured in cw_dial(). r4: tuning step, 0: 1 Hz, 1: 10 Hz ...; r0: its row
// of steps, the usual one at r0+1; r2 is still needed by what follows. Out: r1, the step.
.global cw_dial_bridge
cw_dial_bridge:
    push {r0, r2, r3, ip}
    mov r1, r0
    mov r0, r4
    bl cw_dial
    mov r1, r0
    pop {r0, r2, r3, ip}
    ldr pc, =0x20043cec
.ltorg

// The drawing code of Icom's RX HISTORY screen is given up (build/build.py): every word of it that is not ours is a
// branch to here. It notes that the code was entered (netui.c writes CD_TRAP.TXT) and returns to the caller.
.global cw_cd_trap
cw_cd_trap:
    ldr ip, =cw_state_anchor
    ldr ip, [ip]
    cmp ip, #0
    bxeq lr
    add ip, ip, #0x2f000            @ NET_AT (netui.h); 19: NetState.trap
    ldrb r0, [ip, #19]
    cmp r0, #0
    moveq r0, #1
    strbeq r0, [ip, #19]
    bx lr
.ltorg

// A touch on the main screen that met none of Icom's zones: P.AMP, NB, NR and AGC above the frequency.
.global cw_window_bridge            // a touch beside an open window
cw_window_bridge:
    ldr ip, =cw_window_touch
    bx ip
.ltorg

.global cw_home_bridge
cw_home_bridge:
    ldr ip, =cw_home_zone
    bx ip
.ltorg
