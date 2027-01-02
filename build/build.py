#!/usr/bin/env python3
"""Compile src/ and write patch/cwl6.8.8t12.patch.

    python3 build.py 705E140.dat 705E140V1-10-0.dat

Needs arm-none-eabi-gcc and binutils (Debian/Ubuntu: apt install gcc-arm-none-eabi).
The two .dat files are the same as for patch/ic705_cw_patch.py.
A different compiler version gives a different, untested program.
"""
import hashlib,json,os,struct,subprocess,sys,tempfile,zlib
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S=ROOT+'/src'
sys.path.insert(0,ROOT+'/patch')
import ic705_cw_patch as P
O=tempfile.mkdtemp(prefix='cwl6-')
B=0x20005000
C=('arm-none-eabi-gcc -Wall -Wno-unused-variable -mcpu=cortex-a9 -mfloat-abi=soft -mfpu=neon -mthumb -Oz -fno-inline-functions-called-once -ffreestanding -fno-builtin '
   '-ffunction-sections -fdata-sections -DCW_RTX -DCW_STOCK_CANVAS -DCW_STOCK_STATE -DCW_MERGED_ENTRY -c').split()
A='arm-none-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -c -Wa,--defsym,CW_RTX_DRAW=1 -Wa,--defsym,CW_RTX_ALLOC_STATE=1 -Wa,--defsym,CW_SIM_BOOT=1 -Wa,--defsym,CW_MERGED_ENTRY=1'.split()
def sh(*a): subprocess.run(a,check=True)
def sections(path):
    d=open(path,'rb').read();sho,=struct.unpack_from('<I',d,32);n,sx=struct.unpack_from('<HH',d,48)
    h=[struct.unpack_from('<10I',d,sho+40*i) for i in range(n)];st=h[sx][4]
    return [(d[st+x[0]:d.index(b'\0',st+x[0])].decode(),x[1],x[2],x[3],d[x[4]:x[4]+x[5]] if x[1]!=8 else b'',x[5],x[8]) for x in h]
LO,HI=0x2036a000,0x2037f000
TABLE,STRIDE,COUNT=0x202e66b0,72,277
REFS=(0x200cde6c,0x200cfc64,0x200d1a6c,0x200d35c0,0x20140c04)
OLD=('cwlm','cwsecond','cwlists','keys')
KEYER_AT,KEYER_SIZE,IN_KEYER=0x2017a980,3196,('rtccal','marks','tapdata')       # Icom's drawing code of the KEYER screen
VOICE_AT,VOICE_SIZE,IN_VOICE=0x20172c00,4060,('net','radio','netui')       # and of the VOICE TX screen
# The drawing code of the RX HISTORY (CD) screen, two pieces. Every word that is not ours becomes a branch to cw_cd_trap.
# Ours sits in the second piece and ends before 0x20185140, the screen's one entry, so that stays a trap.
CD=((0x20182eb0,2980),(0x20183dc4,6384));CD_AT,CD_SIZE=0x20183dc4,0x20185140-0x20183dc4
OB=('bridge','worker','label','marks','gain','keys','panel','cwq','cwfix','cwlm','cwsecond','cwlists','rtccal','tap','tapdata','net','radio','netui','luf')
# Code memory is limited. These change no behaviour, only how tightly loops and tables are compiled. cwlm.c and
# cwsecond.c, the second reading, are built with -Os: some 4.8 kB less than -O2 for about a third more instructions.
SMALL='-fno-tree-ch -fno-move-loop-invariants -fno-schedule-insns2 -fno-tree-switch-conversion -fira-region=one -fno-jump-tables'.split()
def in_cd(a): return any(lo<=a<lo+n for lo,n in CD)
def bl(site,to): return struct.pack('<I',0xeb000000|((to-site-8)>>2)&0xffffff)
def image(stock):
    for f in('marks.c','gain.c','keys.c','panel.c','cwq.c','cwfix.c','cwlm.c','cwsecond.c','cwlists.c','rtccal.c','tap.c','tapdata.c','net.c','radio.c','netui.c','luf.c'): sh(*C,*(['-Os'] if f in('cwlm.c','cwsecond.c') else [] if f=='tap.c' else SMALL),'-DLEAN','-I',S,S+'/'+f,'-o',O+'/'+f[:-2]+'.o')
    for f in('bridge','worker','label'): sh(*A,'-Wa,--defsym,LEAN=1',S+f'/{f}.s','-o',O+f'/{f}.o')
    items=[]
    for o in OB:
        for nm,ty,fl,_,dat,sz,al in sections(O+f'/{o}.o'):
            if not(fl&2) or not sz or nm in('.fix.2036cbe0','.fix.2036cdc8'): continue
            assert not(fl&1),('writable data',o,nm)
            items.append((o,nm))
    # Icom's selector table is used from our longer copy: its old place holds the modules OLD.
    MAIN=('.text.sec_mix','.text.sec_feed','.text.sec_turn')     # no room for them in the old table
    SPARE=('.text.cw_net_key','.rodata.cw_net_key','.text.cw_lab_draw','.text.cw_lab_work','.text.qso_poll')     # from panel.c: room there
    FAR=('.text.muf_fetch','.rodata.muf_fetch','.rodata.span','.text.table','.rodata.table','.rodata.names','.text.net_hundredths',
         '.text.cw_ruler_text','.text.ruler_','.text.cw_ruler_hides','.rodata.cw_ruler_text','.text.code_text','.text.value','.text.cw_function_draw','.text.cw_key_function','.text.cw_cd_log','.rodata.cw_cd_log','.text.cw_net_thread','.text.cw_log_write','.rodata.cw_log_write','.text.log_written','.text.log_poll','.text.log_line')
    area=lambda o,nm:'cd' if o=='luf' or nm.startswith(FAR) else 'old' if nm in SPARE else 'voice' if o in IN_VOICE or nm.startswith(('.text.netui_','.text.buttons_file')) else 'keyer' if o in IN_KEYER else 'old' if o in OLD and nm not in MAIN else 'cw'
    place=lambda w:''.join(f' . = ALIGN(4); {O}/{o}.o({nm})\n' for o,nm in items if area(o,nm)==w)+' . = ALIGN(4); }\n'
    ld=f'SECTIONS {{ .old {TABLE:#x} : {{\n'+place('old')+f' .keyer {KEYER_AT:#x} : {{\n'+place('keyer')+f' .voice {VOICE_AT:#x} : {{\n'+place('voice')+f' .cd {CD_AT:#x} : {{\n'+place('cd')+f' .cw {LO:#x} : {{\n'+place('cw')+' /DISCARD/ : { *(.fix.*) *(.ARM.*) *(.comment) *(.note*) }\n}\n'
    ld=ld.replace('*(.fix.*) ','')
    open(O+'/p.ld','w').write(ld)
    sh('arm-none-eabi-ld','-T',O+'/p.ld','--build-id=none','-o',O+'/p.elf',*[O+f'/{o}.o' for o in OB])
    sym={l.split()[2]:int(l.split()[0],16) for l in subprocess.run(['arm-none-eabi-nm',O+'/p.elf'],capture_output=True,text=True).stdout.splitlines() if len(l.split())==3}
    code=next(s[4] for s in sections(O+'/p.elf') if s[0]=='.cw');old=next(s[4] for s in sections(O+'/p.elf') if s[0]=='.old');assert len(old)<=STRIDE*COUNT
    keyer=next(s[4] for s in sections(O+'/p.elf') if s[0]=='.keyer');assert len(keyer)<=KEYER_SIZE
    voice=next(s[4] for s in sections(O+"/p.elf") if s[0]==".voice");assert len(voice)<=VOICE_SIZE,(len(voice),len(code),len(keyer),len(old))
    cd=next(s[4] for s in sections(O+'/p.elf') if s[0]=='.cd');assert len(cd)<=CD_SIZE,(len(cd),CD_SIZE)
    # Icom's selector table, unchanged, in a copy after our code: the original's place is ours.
    at=LO+len(code);t=TABLE-B;tab=bytearray(stock[t:t+STRIDE*COUNT]);data=b''
    m=bytearray(stock);assert B+len(m)<=LO
    m+=bytes(LO-B-len(m))+code+tab+data;m+=bytes(-len(m)%4);assert B+len(m)<=HI,hex(B+len(m))
    m[TABLE-B:TABLE-B+len(old)]=old
    m[KEYER_AT-B:KEYER_AT-B+len(keyer)]=keyer
    m[VOICE_AT-B:VOICE_AT-B+len(voice)]=voice
    trap=sym['cw_cd_trap'];assert trap%4==0
    for a,n_ in CD:
        for w in range(a,a+n_,4): m[w-B:w-B+4]=struct.pack('<I',0xea000000|((trap-w-8)>>2)&0xffffff)
    m[CD_AT-B:CD_AT-B+len(cd)]=cd
    changed=[]
    def put(a,new,was):
        assert stock[a-B:a-B+4]==was,(hex(a),stock[a-B:a-B+4].hex(),was.hex());m[a-B:a-B+4]=new;changed.append(a)
    def hook(a,name,was):
        to=sym[name];assert to%4==0,name;put(a,struct.pack('<I',0xea000000|((to-a-8)>>2)&0xffffff),was)
    h=bytes.fromhex
    hook(0x2007f074,'cw_touch_bridge',bl(0x2007f074,0x201086e0));hook(0x2007f10c,'cw_input_bridge',bl(0x2007f10c,0x2007d45c))
    # Every new key press: EXIT and the push of MULTI end the TX of the FUNCTION screen.
    put(0x2007f060,bl(0x2007f060,sym['cw_key_code_bridge']),h('0540c7e5'))
    hook(0x2010ff90,'cw_pcm_bridge',h('0040a0e3'));hook(0x20100190,'cw_wl_bridge',h('0000a0e3'));hook(0x2013d58c,'cw_rtx_draw_bridge',stock[0x2013d58c-B:0x2013d590-B])
    w,=struct.unpack('<I',stock[0x2013d58c-B:0x2013d590-B]);assert w&0xfffff000==0xe59f0000 and stock[0x2013d594+(w&0xfff)-B:][:4]==struct.pack('<I',0x20380c98)
    put(0x2014a394,bl(0x2014a394,sym['cw_ruler_label']),bl(0x2014a394,0x2014277c))       # -2.0 makes room for SFI
    # RX is drawn dim while the squelch is closed.
    put(0x200957f4,bl(0x200957f4,sym['cw_rx_state_bridge']),h('0000c5e5'));put(0x2015b05c,bl(0x2015b05c,sym['cw_rx_index']),h('2840d7e5'))
    hook(0x200d4fd4,'cw_sim_boot',bl(0x200d4fd4,0x2011e024));hook(0x200878f8,'cw_open_entry',h('0d00a0e3'))
    put(0x2013a7e0,h('1eff2fe1'),struct.pack('<I',0xea000000|((KEYER_AT-0x2013a7e0-8)>>2)&0xffffff))       # no KEYER screen
    put(0x2013a7e4,h('1eff2fe1'),struct.pack('<I',0xea000000|((VOICE_AT-0x2013a7e4-8)>>2)&0xffffff))       # no VOICE TX screen
    hook(0x200878f0,'cw_voice_entry',h('0b00a0e3'))                                  # its tile opens the decoder instead
    put(0x2031b59c,h('8a018d01'),h('8a018b01'))                                      # with the picture of Icom's DECODE
    hook(0x2014b3b8,'cw_ruler_text_bridge',h('6cd08de2'))
    for a in REFS: put(a,struct.pack('<I',at),struct.pack('<I',TABLE))
    for a,name,was in((0x202e2bc4,'cw_key_call',0x20083f14),(0x202e2c14,'cw_key_mpad',0x20084a00),(0x202e2c1c,'cw_key_scan',0x200e8114)): put(a,struct.pack('<I',sym[name]|1),struct.pack('<I',was))
    # 60 m: Icom's European tables hold 5.255-5.405 MHz but the code skips a range that starts at 5255000. Only the amateur part.
    for t in(0x20301124,0x20301198):
        a=next(a for a in range(t,t+0x74,8) if stock[a-B:a-B+8]==struct.pack('<II',5255000,5405000))
        put(a,struct.pack('<I',5351500),struct.pack('<I',5255000));put(a+4,struct.pack('<I',5366500),struct.pack('<I',5405000))
    hook(0x200845c0,'cw_band_bridge',h('f0472de9'));put(0x2013088c,bl(0x2013088c,sym['cw_tile_bridge']),bl(0x2013088c,0x20147c58))
    # The TX frame and RIT on the main screen.
    for a,name,was in((0x20145588,'cw_image_bridge',0x201454d4),(0x2015e440,'cw_rit_bridge',0x2014277c),(0x2015e538,'cw_rit_value_bridge',0x2014252c)): put(a,bl(a,sym[name]),bl(a,was))
    # RF gain in % at the place of RFG, and the S-meter corrected for it. TIME SET over the clock, after GPS has set it.
    put(0x20096054,bl(0x20096054,sym['cw_gain_state_bridge']),h('5200c8e5'));put(0x2015d778,bl(0x2015d778,sym['cw_gain_label_bridge']),h('5200d6e5'))
    put(0x20095488,bl(0x20095488,sym['cw_af_state_bridge']),h('cc049fe5'));put(0x2015d098,bl(0x2015d098,sym['cw_af_label_bridge']),h('4e00d5e5'))   # AF where SPLIT is
    # HI SWR!: the states of P.AMP and COMP carry it in bit 7; it is drawn with them.
    # AN like NB and NR: its own state for "off, to be had", the grey sign, and its touch on NB's key.
    put(0x20096048,bl(0x20096048,sym['cw_an_state_bridge']),h('5400c8e5'));put(0x2015d51c,bl(0x2015d51c,sym['cw_an_label_bridge']),h('5400d6e5'))
    put(0x20138260,bl(0x20138260,sym['cw_function_draw_bridge']),bl(0x20138260,0x20144380))      # FUNCTION page 2: TX
    put(0x202e2c04,struct.pack('<I',sym['cw_key_function']|1),struct.pack('<I',0x200883f8))
    put(0x202e2d04,struct.pack('<I',sym['cw_key_nb']|1),struct.pack('<I',0x2007faf0))
    # In a VFO no group and memory number at the top right; its painter also looks at VFO / MEMO, so that the number
    # comes back. VFO A and VFO B in green.
    put(0x2015f378,bl(0x2015f378,sym['cw_memory_bridge']),h('fffdffeb'))
    put(0x2015f264,h('0420a0e3'),h('0320a0e3'));put(0x2015f268,h('6a0084e2'),h('6b0084e2'))     # 4 bytes from +0x6a
    put(0x2015f4b4,struct.pack('<I',0x204bd6fa),struct.pack('<I',0x204bd6fb))
    put(0x2015e814,h('61c0a0e3'),h('0530a0e3'))        # mov ip,#OUR_GREEN; r3 is 5 there already
    put(0x20142e30,bl(0x20142e30,sym['cw_colour_bridge']),bl(0x20142e30,0x20141c10))
    for at in (0x2015d92c,0x2015db78,0x2015de18,0x2015d5bc,0x2015d2f8,0x2015dc88,0x2015deb8,0x2015e384): put(at,bl(at,sym['cw_bright_bridge']),bl(at,0x2014277c))
    put(0x2006c2f0,bl(0x2006c2f0,sym['cw_backlight_bridge']),bl(0x2006c2f0,0x20061b74))     # 25 % at power on
    put(0x200953e0,bl(0x200953e0,sym['cw_battery_state_bridge']),h('2f00c4e5'));put(0x2015b548,bl(0x2015b548,sym['cw_battery_label_bridge']),h('dc089fe5'))
    put(0x2015db18,h('1310a0e3'),h('0510a0e3'));put(0x2015db20,h('1110a0e3'),h('0310a0e3'))      # NB 14 to the right
    put(0x20163910,bl(0x20163910,sym['cw_register_force_bridge']),bl(0x20163910,0x2015ca64));put(0x2015cbc0,bl(0x2015cbc0,sym['cw_register_bridge']),h('3b01d4e5'))
    put(0x2015daa8,bl(0x2015daa8,sym['cw_nb_bridge']),h('5500dae5'));put(0x2015dd8c,bl(0x2015dd8c,sym['cw_nr_bridge']),h('5900dae5'))
    put(0x200960f8,bl(0x200960f8,sym['cw_swr_state_bridge']),h('000059e3'));put(0x2015d890,bl(0x2015d890,sym['cw_swr_label_bridge']),h('5300d6e5'))
    # SCAN where DV has EMR, and Icom's squelch: at the end of its routine it may still be held open or be closed.
    put(0x2015de1c,bl(0x2015de1c,sym['cw_scan_label_bridge']),h('5800dae5'));put(0x200b4884,bl(0x200b4884,sym['cw_squelch_bridge']),h('0500d8e7'))
    put(0x2015d494,struct.pack('<I',0xea000000|((sym['cw_swr_small_bridge']-0x2015d494-8)>>2&0xffffff)),h('a3ffffea'))
    # The place of RFG is wider in every layout, so that the whole of "RF 80%" is cleared. (site of the width, new, Icom's)
    for a,w,was in((0x2031c3da,49,30),(0x2031cb58,43,30),(0x2031cf10,43,30),(0x2031ded0,49,26),(0x2031e64e,49,27),(0x2031ea06,49,27)):
        at4=a&~3;old4=stock[at4-B:at4-B+4];o=a-at4;assert old4[o:o+2]==bytes((was,0));put(at4,old4[:o]+bytes((w,0))+old4[o+2:],old4)
    # The supply voltage in the place of "USB COM" (T1, M1 are not shown with it).
    put(0x2015b364,bl(0x2015b364,sym['cw_temp_label_bridge']),h('2b00d4e5'))   # TEMP left of the battery
    put(0x20095698,bl(0x20095698,sym['cw_volt_state_bridge']),h('3000c4e5'));put(0x2015b604,bl(0x2015b604,sym['cw_volt_label_bridge']),h('28089fe5'))
    for a in(0x2015b708,0x2015b72c): put(a,bl(a,sym['cw_volt_clear_bridge']),bl(a,0x201431c8))
    # That place starts 4 pixels further left, next to the battery, and is as wide as "13.8V" needs; Icom's "USB COM"
    # is drawn 4 pixels into it, where it always was.
    edits={}
    for base in(0x2031c130,0x2031dc26):
        for n in(0x0b,0x50,0x94,0xd8):
            a=base+14*n
            assert struct.unpack('<7H',stock[a-B:a-B+14])[1:6]==(133,1,133,1,24),hex(a)
            edits.update({a+2:129,a+6:129,a+10:42})
    for w in sorted({a&~3 for a in edits}):
        old4=stock[w-B:w-B+4];new4=bytearray(old4)
        for o in(0,2):
            if w+o in edits: new4[o:o+2]=struct.pack('<H',edits[w+o])
        put(w,bytes(new4),old4)
    put(0x2015b638,bl(0x2015b638,sym['cw_usb_place_bridge']),h('f8379fe5'))
    # MULTI held: the NR level on the knob, then the NB level, then AUTO NOTCH. Their signs are grey,
    # and in place of Icom's long window a turn shows the number alone on the orange sign.
    put(0x202e2e44,struct.pack('<I',sym['cw_key_vfo']|1),struct.pack('<I',0x200838f8))
    put(0x202e2dd4,struct.pack('<I',sym['cw_key_clock']|1),struct.pack('<I',0x20088bac))
    put(0x2008417c,struct.pack('<I',sym['cw_knob_held']|1),struct.pack('<I',0x2008313c))
    for a in(0x203198a4,0x203198b0,0x203198c8,0x2031991c): put(a,struct.pack('<I',1),struct.pack('<I',2))
    # SCAN SET - Resume Timer: two more steps, 10 and 20 s (the menu's last number, its words, the scan's times).
    put(0x202f4df8,struct.pack('<I',8),struct.pack('<I',6));put(0x202f4e20,struct.pack('<I',sym['cw_resume_names']),struct.pack('<I',0x202edf00))
    put(0x200e7b58,struct.pack('<I',sym['cw_resume_times']),struct.pack('<I',0x2030410a))
    put(0x20047448,bl(0x20047448,sym['cw_knob_turn_bridge']),bl(0x20047448,0x200b7c70))
    put(0x200951d0,bl(0x200951d0,sym['cw_knob_state_bridge']),h('4200c1e5'))
    put(0x2015c7d4,bl(0x2015c7d4,sym['cw_popup_bridge']),h('4200d4e5'));put(0x2015c0e0,bl(0x2015c0e0,sym['cw_badge_text_bridge']),h('20209de5'))
    # The ruler under the scope is drawn anew after the editor has lain over it.
    hook(0x2014b0b4,'cw_ruler_bridge',struct.pack('<I',0xea000000|((0x2014b178-0x2014b0b4-8)>>2)&0xffffff))
    put(0x200956e4,bl(0x200956e4,sym['cw_clock_state_bridge']),h('3f00c4e5'));put(0x2015c818,bl(0x2015c818,sym['cw_clock_label_bridge']),h('3f20d4e5'));put(0x2015c828,bl(0x2015c828,sym['cw_clock_dot_bridge']),h('4000d4e5'))
    put(0x20213534,bl(0x20213534,sym['cw_clock_set_bridge']),bl(0x20213534,0x200e4698));put(0x2002b504,bl(0x2002b504,sym['cw_clock_hand_bridge']),bl(0x2002b504,0x200e4698));put(0x2014284c,bl(0x2014284c,sym['cw_colour_bridge']),bl(0x2014284c,0x20141c10))
    # The clock is set from GPS when it is 0.9 s off, either way (Icom: 1.5 to 3 s). r2: GPS ahead, r3: clock ahead, ms
    for at4,a,b in((0x202133b4,'dc3500e3','0320a0e1'),(0x202133d8,'b83b00e3','7d2ea0e3'),(0x202133fc,'b83b00e3','7d2ea0e3')): put(at4,h('e13fa0e3'),h(a));put(at4+4,h('e12fa0e3'),h(b))
    put(0x20213440,bl(0x20213440,sym['cw_clock_same_bridge']),bl(0x20213440,0x2021ec20))
    put(0x200b4798,bl(0x200b4798,sym['cw_meter_bridge']),h('b070c4e1'))
    # A touch of the spectrum tunes there, without the magnifying window (SCOPE_ZOOM in gain.c brings it back).
    put(0x202e3004,struct.pack('<I',sym['cw_scope_touch']|1),struct.pack('<I',0x20088d68));put(0x20108d9c,bl(0x20108d9c,sym['cw_scope_bridge']),bl(0x20108d9c,0x20108c10))
    put(0x20085104,struct.pack('<I',sym['cw_tile_held']|1),struct.pack('<I',0x20084728))
    zones=stock[0x2030b818-B:0x2030b818-B+0x11*4]+struct.pack('<I',sym['cw_tile_zone'])
    put(0x2030a144,struct.pack('<I',B+len(m)),struct.pack('<I',0x2030b818));put(0x2030a148,struct.pack('<I',0x12),struct.pack('<I',0x11));m+=zones
    put(0x2030a22c+4*12,struct.pack('<I',0xf0069),bytes(4))  # touch code 12 is used by nothing
    hook(0x200a1cd0,'cw_gps_page',h('000059e3'))
    hook(0x20164750,'slot_label_boot',stock[0x20164750-B:0x20164754-B]);hook(0x20180f44,'slot_label_page',bl(0x20180f44,0x2014277c))
    # Touch on P.AMP, NB, NR and AGC of the main screen: four codes no zone has get Icom's keys 0x21, 0x49, 0x4a and 0x82.
    put(0x20107f20,bl(0x20107f20,sym['cw_home_bridge']),bl(0x20107f20,0x20107c08))
    put(0x2007da0c,bl(0x2007da0c,sym['cw_window_bridge']),bl(0x2007da0c,0x201089d8))
    for code_,key_,was in((25,0x82,0x10022),(26,0x21,0x23),(27,0x49,0x24),(28,0x4a,0x10025)): put(0x2030a22c+4*code_,struct.pack('<I',key_),struct.pack('<I',was))
    # Tuning step: not by a short touch of the kHz and Hz digits (TOUCH_TS = 1 brings it back), but by SPEECH. Held: as before.
    TOUCH_TS=0
    if not TOUCH_TS:
        for a,was in((0x20081404,0x20081168),(0x2008140c,0x200812fc)): put(a,struct.pack('<I',0x2007d2c0),struct.pack('<I',was))
    put(0x2008242c,struct.pack('<I',sym['cw_key_speech']|1),struct.pack('<I',0x20081d54))
    # MAIN DIAL Auto TS: a fourth choice, Highest.
    a=0x202ef9c4;opt=struct.unpack_from('<6I',stock,0x202ed6a8-B);assert stock[opt[2]-B:opt[2]-B+5]==b'High\0' and stock[a-B:a-B+4]==struct.pack('<I',0x203eaaab)
    text=B+len(m);m+=b'Highest\0'+struct.pack('<8I',*opt[:3],text,*opt[3:],text)
    put(a+16,struct.pack('<I',3),struct.pack('<I',2));put(a+56,struct.pack('<I',text+8),struct.pack('<I',0x202ed6a8))
    # The knob menu of CW: its empty fourth place gets SIDE TONE, Icom's Side Tone Level (0..255, shown in %).
    # Free places in Icom's tables: item 27 (16 bytes), value 36 (28 bytes, only its "do nothing" call was there).
    text=B+len(m);m+=b'SIDE TONE\0\0\0'
    for a_,new,was in((0x203032cc,4,0),(0x203032d0,text,0),(0x203032d4,0x02000000,0),(0x203032d8,36,0),     # 4: drawn as a level in %
                      (0x203036bc,0x203eaeab,0),(0x203036c0,1,0),(0x203036c4,0x80,0),(0x203036cc,0xff,0),(0x203036d0,0x50,0),(0x203036d4,0x200fd748,0x200b6b3c),
                      (0x20303098,0x1b060501,0x00060501)):
        put(a_,struct.pack('<I',new),struct.pack('<I',was))
    hook(0x20043ce4,'cw_dial_bridge',h('070080e0'))
    assert B+len(m)<=HI,hex(B+len(m))                     # also what was added behind the tables
    n=[a for a in range(0,len(stock),4) if stock[a:a+4]!=m[a:a+4] and not TABLE<=B+a<TABLE+len(old) and not KEYER_AT<=B+a<KEYER_AT+len(keyer) and not VOICE_AT<=B+a<VOICE_AT+len(voice) and not in_cd(B+a)];assert sorted(B+a for a in n)==sorted(changed)
    print('our code',len(code),'in the old table',len(old),'in the keyer',len(keyer),'in voice',len(voice),'in cd',len(cd),'selector table',len(tab)+len(data),'| changed Icom instructions/pointers:',len(changed),'| end',hex(B+len(m)))
    return bytes(m),len(code),len(old),len(keyer),len(voice)
def patch(s,m,code,old,keyer,voice):
    """Our code and the changed words; the moved tables are only described, not stored."""
    T=TABLE;tab=STRIDE*COUNT;t0=LO+code
    words=[(B+a,*struct.unpack('<I',s[a:a+4]),*struct.unpack('<I',m[a:a+4])) for a in range(0,len(s),4) if s[a:a+4]!=m[a:a+4] and not T<=B+a<T+old and not KEYER_AT<=B+a<KEYER_AT+keyer and not VOICE_AT<=B+a<VOICE_AT+voice and not in_cd(B+a)]
    end=B+len(m);zo=0x2030b818;zn=0x11*4;tail=4+8+8*4+12;z=end-zn-tail       # the added zone, "Highest" with its list, "SIDE TONE"
    assert m[z-B:z-B+zn]==s[zo-B:zo-B+zn]
    copies=[(t0,T,tab),(z,zo,zn)]
    blob=bytearray(m[LO-B:LO-B+code]);pieces=[(LO,code,0)]
    pieces.append((T,old,len(blob)));blob+=m[T-B:T-B+old]
    pieces.append((KEYER_AT,keyer,len(blob)));blob+=m[KEYER_AT-B:KEYER_AT-B+keyer]
    pieces.append((VOICE_AT,voice,len(blob)));blob+=m[VOICE_AT-B:VOICE_AT-B+voice]
    for a,n in CD: pieces.append((a,n,len(blob)));blob+=m[a-B:a-B+n]
    rest=(t0+tab,z);pieces.append((rest[0],rest[1]-rest[0],len(blob)));blob+=m[rest[0]-B:rest[1]-B]
    g=bytearray(len(m));fix=[]
    for to,fr,n in copies:
        a=s[fr-B:fr-B+n];b=m[to-B:to-B+n];i=0
        while i<n:
            if a[i]!=b[i]:
                j=i
                while j<n and a[j]!=b[j]: j+=1
                fix.append((to+i,len(blob),j-i));blob+=b[i:j];i=j
            else: i+=1
    fix.append((end-tail,len(blob),tail));blob+=m[-tail:]
    pieces.append((end-tail,tail,len(blob)-tail))
    info=dict(name='705E140CWL6.8.8t12.dat',program=hashlib.sha256(m).hexdigest(),pieces=pieces,copies=copies,fixes=fix,words=words)
    return info,bytes(blob)
def write(info,blob,to):
    j=json.dumps(info).encode()
    data=struct.pack('<I',len(j))+j+zlib.compress(blob,9)
    if to: open(to,'wb').write(data)
    return data
if __name__=='__main__':
    if len(sys.argv)!=3: sys.exit(__doc__)
    icom,base=(open(f,'rb').read() for f in sys.argv[1:])
    if P.sha(icom)!=P.STOCK or P.sha(base)!=P.BI1BIF: sys.exit('Not the expected .dat files; see patch/ic705_cw_patch.py.')
    f=P.plain(icom);n,full=struct.unpack_from('<II',f,P.BOOT);stock=P.unpack(f[P.BOOT+8:P.BOOT+8+n],full)
    m,code,old,keyer,voice=image(stock);info,blob=patch(stock,m,code,old,keyer,voice)
    assert P.program(stock,info,blob)==m
    info['dat']=P.finish(base,m)[1]
    write(info,blob,ROOT+'/patch/cwl6.8.8t12.patch');print('written: patch/cwl6.8.8t12.patch')
