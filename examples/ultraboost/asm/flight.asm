;; flight.asm - COAST FLYER: a flight simulator over the real coast of New South Wales, Port Macquarie to
;; Sydney and the Richmond air base, 258 x 340 km. For an Ultraboost card and an M4 board: the land
;; (LAND.WLD, tools/make_flightland.py) is read from the M4's memory card as you fly (ubland.inc).
;;
;; COAST.BIN, loaded and called at &4000 by COAST.BAS. Everything here is general but this file, its
;; data (flight_data.inc, flight_planes.inc) and its sound (flight_sound.inc).
;;
;; Each picture: the card's page shown; while the card is idle: the ground's height, a hit with a
;; building, what land is needed (land_ask); then the picture is sent: sky, clouds, ground (flat
;; shaded), scenery, the aircraft, the panel; and while the card draws it the Z80 works out the
;; aircraft's next movement and reads 2K more of the land.
;;
;; Units: places 1/256 m in 32 bits (x east, y north, z up); speeds 1/64 m/s; angles 65536 a turn
;; (0 east, anticlockwise); accelerations 1/256 m/s2; loads 4096 = 1 g; sines 16384 = 1.

        org &4000
        jp start
        include "ub.inc"
        include "ubworld.inc"
        include "ubland.inc"
        include "opl4.inc"

C_W_MODEL   equ &DA
C_MODEL_UV  equ &B3
C_SQRT32    equ &13
C_ATAN2     equ &22

HAZE    equ &DB
VIEW_H  equ 160                         ; the view's lines: the menu's, from the seat, from outside
VIEW_C  equ 112
VIEW_A  equ 212
F_SIZE  equ 39                          ; an airfield's bytes in fl_fields
M_BODY  equ 0
M_PROP  equ 1                           ; and 2: drawn in turn
M_SHAD  equ 3
M_GEAR  equ 4

;; ---------------------------------------------------------------- the start
start:  call gfx16_on                   ; 256 x 212, 32768 colours
        ld a,C_W_OPTIONS                ; b1: the colours here are the 256 colours' numbers
        call cmd
        ld a,3
        call op
        call cpc_start
        ld a,C_SCREEN
        call cmd
        xor a
        call op
        ld a,&FF
        call op
        ld a,1
        call gbuf
        ld a,C_DRAW_MODE                ; 2D into the page being drawn, over the whole of it
        call cmd
        ld a,3
        call op
        call font_send
        call loading
        ld hl,fn_1                      ; the land's file: in this folder, or the card's first, or /COAST
        call land_open
        jr c,st_ok
        cp 1
        jr z,st_no
        ld hl,fn_2
        call land_open
        jr c,st_ok
        ld hl,fn_3
        call land_open
        jr c,st_ok
st_no:  ld hl,tx_nofile
        dec a
        jr nz,st_n1
        ld hl,tx_nom4
st_n1:  jp prints
st_ok:  call world_boot
        call snd_init
        ld hl,load_tick
        ld (land_tick),hl
menu_in:
        call menu
        jr c,quit
        call fly
        jr menu_in
quit:   call snd_off
        call land_close
        ld a,C_DRAW_MODE
        call cmd
        xor a
        call op
        ld a,C_W_OPTIONS
        call cmd
        xor a
        call op
        call gfx_on
        jp flushkeys
fn_1:   db "LAND.WLD",0
fn_2:   db "/LAND.WLD",0
fn_3:   db "/COAST/LAND.WLD",0
tx_nom4: db "This game reads its land from an M4 board: none answers.",13,10,0
tx_nofile: db "LAND.WLD is not on the M4's card.",13,10,0

;; world_boot: what the card needs once: the colours, the blocks' table, the textures
world_boot:
        ld a,C_WT_DEF
        call cmd
        ld hl,wdef
        ld e,9
        call opblk
        ld hl,0
        ld c,&12
        call boot_chunk
        ld a,C_WT_PALETTE
        call cmd
        ld hl,0
        call op16
        ld a,&12
        call op
        ld hl,1
        ld c,&26
        call boot_chunk
        ld a,C_WS_DEF
        call cmd
        ld hl,0
        call op16
        ld a,&26
        call op
        ld hl,FL_BLOCKS
        call op16
        ld ix,tex_tab
        ld hl,2
wb1:    push hl
        ld c,&27                        ; unpacked to the store's page &1300, then to its slot
        call boot_chunk
        ld a,(ix+0)
        ld b,(ix+1)
        ld c,(ix+2)
        ld hl,&1300
        call ub_tex
        ld de,3
        add ix,de
        pop hl
        inc hl
        ld a,(ix+0)
        inc a
        jr nz,wb1
        ld a,C_TEX_DEF                  ; the clouds: 128 x 64 of their slot
        call cmd
        ld hl,wb_cl
        ld e,3
        call opblk
        ld a,C_W_SKYLAYER
        call cmd
        ld hl,cloud_l
        ld e,13
        call opblk
        ret
boot_chunk:
        push ix
        ld de,0
        ld a,LAND_BOOT
        call land_chunk
        pop ix
        ret
wdef:   db FL_LEVELS,2
        dw FL_CELL
        db 3
        dw FL_TX,FL_TY
tex_tab: db 0,128,255, 1,128,255, 2,128,255, 3,128,&1F     ; slot, size, see-through
        db 4,64,255, 5,64,255, 6,64,255, 7,64,255
        db 8,64,255, 9,128,255, 10,64,255, 11,64,255, 12,64,255, 13,64,&1F, 14,64,255, 15,64,255, 255
wb_cl:  db 3,128,64
cloud_l: db 0, 3, 3+8                   ; (+8: soft)
        dw 768, 74, 130, 24
        db 0, &1F
sky:    db 8,1,40,255
        db HAZE,HAZE,&D7,&D3,&B3,&AF,&8F,&8B, HAZE
skye:

;; loading: the words on both pages; load_tick: a dot for each part read
loading:
        ld b,2
ld1:    push bc
        ld hl,bx_all
        call fill10
        ld hl,t_title
        call say
        ld hl,t_load
        call say
        ld hl,t_credit
        call say
        ld hl,t_credit2
        call say
        ld hl,t_credit3
        call say
        call gflip
        pop bc
        djnz ld1
        xor a
        ld (lt_n),a
        ret
load_tick:
        ld a,(ld_st)                    ; (a part was read: only when one ends)
        cp 3
        ret nz
        ld a,(lt_n)
        inc a
        ld (lt_n),a
        and 63
        add a,a
        add a,64
        ld l,a
        ld h,0
        ld de,120
        ld bc,&0104
        ld a,&FC
        call box
        jp gflip
lt_n:   db 0
bx_all: dw 0,0,256,212,0
bx_keys: dw 0,VIEW_H,256,52,0

;; say: a text: x y ink paper (2 each) font size length characters
say:    ld a,C_GTEXT
        call cmd
        ld bc,10
        push hl
        add hl,bc
        ld a,(hl)
        pop hl
        add a,11
        ld e,a
        jp opblk

SMALL   equ &21                         ; the game's own letters (font 1): size 1, 6 dots apart
;; font_send: them to the card
font_send:
        ld a,&90                        ; FONT_WRITE
        call cmd
        ld hl,fs_h
        ld e,3
        call opblk
        ld hl,fs_font
        ld e,0                          ; (256)
        call opblk
        ld e,0
        jp opblk
fs_h:   db 1,32,64
fs_font: include "flight_font.inc"
macro TEXT x,y,ink,size,txt
        dw {x},{y},{ink},65535
        if {size}==1
        db 1,SMALL,@te-@ts
        else
        db 0,{size},@te-@ts
        endif
@ts:    db {txt}
@te:
mend
t_title: TEXT 40,40,&FF,2,"COAST FLYER"
t_load: TEXT 80,100,&DF,1,"BRINGING THE LAND"
t_credit: TEXT 3,168,&B6,1,"LAND (C) OPENSTREETMAP CONTRIBUTORS, ODBL"
t_credit2: TEXT 3,180,&B6,1,"LAND COVER: ESA WORLDCOVER 2021, CC BY 4.0"
t_credit3: TEXT 3,192,&B6,1,"HEIGHTS: SRTM, BY MAPZEN / TILEZEN"

;; ---------------------------------------------------------------- maths
;; muls: DEHL = HL x DE, signed; mulu: unsigned; divu: HL = HL / DE, DE = the rest. The Z80 does them (the
;; card is quicker at it, but it is drawing then: 0.1 to 0.25 ms each, for nothing)
muls:   ld a,h
        xor d
        push af
        bit 7,h
        call nz,neghl
        bit 7,d
        jr z,mls1
        ex de,hl
        call neghl
mls1:   call mulu
        pop af
        ret p
        xor a
        sub l
        ld l,a
        ld a,0
        sbc a,h
        ld h,a
        ld a,0
        sbc a,e
        ld e,a
        ld a,0
        sbc a,d
        ld d,a
        ret
mulu:   ld a,d
        or a
        jr z,mu8
        ld a,h
        or a
        jr nz,mu16
        ex de,hl
mu8:    ld b,h                          ; by a byte: 8 steps
        ld c,l
        ld a,e
        ld hl,0
        ld d,h
        ld e,h
        repeat 8
        add hl,hl
        rl e
        add a,a
        jr nc,@mn
        add hl,bc
        jr nc,@mn
        inc e
@mn:
        rend
        ret
mu16:   ld b,h
        ld c,l
        ld hl,0
        repeat 16
        add hl,hl
        rl e
        rl d
        jr nc,@mm
        add hl,bc
        jr nc,@mm
        inc de
@mm:
        rend
        ret
divu:   ld b,h
        ld c,l
        ld hl,0
        ld a,16
dv1:    sla c
        rl b
        adc hl,hl
        jr c,dv2
        sbc hl,de
        jr nc,dv3
        add hl,de
        dec a
        jr nz,dv1
        jr dv4
dv2:    or a
        sbc hl,de
dv3:    inc c
        dec a
        jr nz,dv1
dv4:    ex de,hl
        ld h,b
        ld l,c
        ret
;; get32: DEHL = the card's next 4 bytes of answer
get32:  call idle
        ld bc,P_RES
        in l,(c)
        in h,(c)
        in e,(c)
        in d,(c)
        ret
;; mulsin: HL = HL x DE / 16384 (DE a sine)
mulsin: call muls
        add hl,hl
        rl e
        rl d
        add hl,hl
        rl e
        rl d
        ex de,hl
        ret
;; cos16, sin16: HL an angle -> HL = its sine x 16384, between the table's
cos16:  ld a,h
        add a,64
        ld h,a
sin16:  push de
        ld a,l
        ld l,h
        ld h,0
        add hl,hl
        ld de,sintab
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push de
        ld c,(hl)
        inc hl
        ld h,(hl)
        ld l,c
        or a
        sbc hl,de                       ; the step to the next, x A / 256
        bit 7,h
        push af
        call nz,neghl_a
        call mul16x8u
        ld l,h
        ld h,a
        pop af
        call nz,neghl
        pop de
        add hl,de
        pop de
        ret
neghl_a: ld c,a
        call neghl
        ld a,c
        ret
;; asr: HL halved B times, signed
asr:    sra h
        rr l
        djnz asr
        ret
;; add32: the 32 bits at IX + HL, signed (HL kept)
add32:  ld a,h
        rla
        sbc a,a
        ld e,a
        ld a,l
        add a,(ix+0)
        ld (ix+0),a
        ld a,h
        adc a,(ix+1)
        ld (ix+1),a
        ld a,e
        adc a,(ix+2)
        ld (ix+2),a
        ld a,e
        adc a,(ix+3)
        ld (ix+3),a
        ret
;; add4: a 32-bit number of 16.16 at IX + DEHL
add4:   ld a,l
        add a,(ix+0)
        ld (ix+0),a
        ld a,h
        adc a,(ix+1)
        ld (ix+1),a
        ld a,e
        adc a,(ix+2)
        ld (ix+2),a
        ld a,d
        adc a,(ix+3)
        ld (ix+3),a
        ret
;; addpos: a place at IX (its 32 bits; 2 more of fraction before them at IX - 2) + DEHL / 65536
addpos: ld a,l
        add a,(ix-2)
        ld (ix-2),a
        ld a,h
        adc a,(ix-1)
        ld (ix-1),a
        ld a,e
        adc a,(ix+0)
        ld (ix+0),a
        ld a,d
        adc a,(ix+1)
        ld (ix+1),a
        push af
        ld a,d
        rla
        sbc a,a
        ld e,a
        pop af
        ld a,e
        adc a,(ix+2)
        ld (ix+2),a
        ld a,e
        adc a,(ix+3)
        ld (ix+3),a
        ret
;; copy4: 4 bytes from HL to DE
copy4:  ld bc,4
        ldir
        ret
;; clip: HL kept within -DE .. DE
clip:   bit 7,h
        jr nz,cl_n
        or a
        sbc hl,de
        add hl,de
        ret c
        ld h,d
        ld l,e
        ret
cl_n:   add hl,de
        bit 7,h
        jr nz,cl_n1
        or a
        sbc hl,de
        ret
cl_n1:  ld h,d
        ld l,e
        jp neghl
;; at16: HL -> a place's 32 bits -> DE = it in units of 16 m
at16:   inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,(hl)
        ld b,4
at1:    srl a
        rr d
        rr e
        djnz at1
        ret

;; ---------------------------------------------------------------- the menu, over the harbour
menu:   xor a
        ld (view),a
        ld a,VIEW_H
        ld (vp+6),a
        call loading
        call menu_eye
        call cpc_panel
        call send_eye
        call land_fill
        xor a
        ld (m_row),a
        ld (snd_mode),a
        call snd_quiet
        ld a,255
        ld (keys_was),a
mn1:    call gflip
        call land_ask
        call menu_eye
        call scene_far
        call menu_text
        call land_step
        call menu_keys
        jr nc,mn1
        ret
;; the eye: round the harbour's bridge, 1100 m from it
menu_eye:
        call ticks
        ld de,(m_last)
        ld (m_last),hl
        or a
        sbc hl,de
        add hl,hl
        ld de,(m_ang)
        add hl,de
        ld (m_ang),hl
        push hl
        call cos16
        ld ix,eye
        ld de,HB_X and 65535
        ld bc,HB_X/65536
        call me_ax
        pop hl
        push hl
        call sin16
        ld ix,eye+4
        ld de,HB_Y and 65535
        ld bc,HB_Y/65536
        call me_ax
        ld hl,330*256 and 65535
        ld (eye+8),hl
        ld hl,330*256/65536
        ld (eye+10),hl
        pop hl
        ld de,&8000
        add hl,de
        ld (eye+12),hl                  ; it looks at the bridge
        ld hl,-2700
        ld (eye+14),hl
        ld hl,0
        ld (eye+16),hl
        ret
me_ax:  ld (ix+0),e
        ld (ix+1),d
        ld (ix+2),c
        ld (ix+3),b
        ld b,17                         ; 16384 x 17 = 1088 m
me1:    call add32
        djnz me1
        ret
HB_X    equ 20638208                    ; the bridge: x, y x 256 (tools/make_flightland.py's place for it)
HB_Y    equ 11290880
m_last: dw 0
m_ang:  dw &6000

menu_text:
        ld hl,24
        ld de,8
        ld bc,&D01A
        xor a
        call box
        ld hl,t_mtitle
        call say
        ld hl,36
        ld de,VIEW_H-46
        ld bc,&B82C
        xor a
        call box
        ld a,(m_ac)                     ; the lines made: the aircraft's name, the airfields'
        call ac_ptr
        ld de,mi_ac_n
        ld bc,16
        ldir
        ld a,(m_from)
        ld de,mi_fr_n
        call field_name
        ld a,(m_to)
        ld de,mi_to_n
        call field_name
        ld a,(m_start)
        add a,a
        add a,a
        add a,a
        add a,a
        ld l,a
        ld h,0
        ld de,starts
        add hl,de
        ld de,mi_st_n
        ld bc,16
        ldir
        ld c,0
        ld hl,mi_ac
mt1:    push bc
        push hl
        ld a,(m_row)
        cp c
        ld de,&DB
        jr nz,mt2
        ld de,&FC
mt2:    ld bc,4
        add hl,bc
        ld (hl),e
        pop hl
        push hl
        call say
        pop hl
        ld bc,mi_fr-mi_ac
        add hl,bc
        pop bc
        inc c
        ld a,c
        cp 4
        jr nz,mt1
                                        ; the keys, on the panel's lines
        ld hl,bx_keys
        call fill10
        ld hl,t_k1
        call say
        ld hl,t_k2
        call say
        ld hl,t_k3
        call say
        ld hl,t_k4
        call say
        ld hl,t_k5
        jp say
t_mtitle: TEXT 40,13,&FF,2,"COAST FLYER"
mi_ac:  dw 46,VIEW_H-42,&DB,65535
        db 1,SMALL,27, "AIRCRAFT  "
mi_ac_n: db "                ",32
mi_fr:  dw 46,VIEW_H-32,&DB,65535
        db 1,SMALL,27, "FROM      "
mi_fr_n: db "                ",32
mi_to:  dw 46,VIEW_H-22,&DB,65535
        db 1,SMALL,27, "TO        "
mi_to_n: db "                ",32
mi_st:  dw 46,VIEW_H-12,&DB,65535
        db 1,SMALL,27, "START     "
mi_st_n: db "                ",32
starts: db "ON THE RUNWAY   "
        db "LANDING AT 'TO' "
        db "IN THE AIR      "
t_k1:   TEXT 46,VIEW_H+3,&FC,1,"ARROWS CHOOSE,  SPACE FLIES"
t_k2:   TEXT 10,VIEW_H+14,&B7,1,"ARROWS/JOYSTICK FLY  Q A POWER  F FLAPS"
t_k3:   TEXT 10,VIEW_H+24,&B7,1,"G GEAR  B BRAKES  V VIEW  O AUTOPILOT"
t_k4:   TEXT 10,VIEW_H+34,&B7,1,"T TIME  N NEXT PLACE  P PAUSE  S SOUND"
t_k5:   TEXT 10,VIEW_H+44,&B7,1,"ESC ENDS A FLIGHT; HERE, THE GAME"

field_ptr:                              ; airfield A -> HL
        ld l,a
        ld h,0
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,de                       ; 5
        add hl,hl
        add hl,hl
        add hl,hl                       ; 40
        or a
        sbc hl,de
        ld de,fl_fields
        add hl,de
        ret
field_name:                             ; airfield A's name, 16 long, to DE
        push de
        call field_ptr
        ld de,22
        add hl,de
        pop de
        ld b,16
fn1:    ld a,(hl)
        or a
        jr z,fn2
        inc hl
        jr fn3
fn2:    ld a,32
fn3:    ld (de),a
        inc de
        djnz fn1
        ret
ac_ptr: ld l,a                          ; aircraft A's record -> HL
        ld h,0
        ld de,AC_SIZE
        ex de,hl
        ld b,a
        ld a,e
        ld hl,aircraft
        or a
        ret z
        ld b,a
ap1:    ld de,AC_SIZE
        add hl,de
        djnz ap1
        ret

;; menu_keys -> carry: chosen (A 0... as MENU's own: carry clear goes on); ESC: MENU returns with carry
menu_keys:
        ld hl,menu_tab
        call keys_new
        or a
        ret z                           ; (no carry)
        dec a
        jr z,mk_up
        dec a
        jr z,mk_dn
        dec a
        jr z,mk_l
        dec a
        jr z,mk_r
        dec a
        jr z,mk_go
        pop hl                          ; ESC: back to START's QUIT
        scf
        ret
mk_go:  pop hl                          ; fly
        or a
        ret
mk_up:  ld a,(m_row)
        dec a
        jr mk_s
mk_dn:  ld a,(m_row)
        inc a
mk_s:   and 3
        ld (m_row),a
        or a
        ret
mk_l:   ld c,-1
        jr mk_c
mk_r:   ld c,1
mk_c:   ld a,(m_row)
        ld e,a
        ld d,0
        ld hl,m_max
        add hl,de
        ld b,(hl)
        ld hl,m_ac
        add hl,de
        ld a,(hl)
        add a,c
        cp 255
        jr nz,mk_c1
        ld a,b
        dec a
mk_c1:  cp b
        jr c,mk_c2
        xor a
mk_c2:  ld (hl),a
        or a
        ret
m_row:  db 0
m_ac:   db 0
m_from: db FL_SYD
m_to:   db FL_RIC
m_start: db 0
m_max:  db 3,FL_NFIELDS,FL_NFIELDS,3
FL_SYD  equ 12
FL_RIC  equ 10

;; keys_new: HL -> keys (two for each, 255 = none), 255 ends -> A = which has just gone down (1 on), 0: none
keys_new:
        ld c,0
kn1:    ld a,(hl)
        inc hl
        cp 255
        jr z,kn_no
        inc c
        ld b,(hl)
        inc hl
        push bc
        call key
        pop bc
        jr nz,kn_dn
        ld a,b
        cp 255
        jr z,kn1
        push bc
        call key
        pop bc
        jr z,kn1
kn_dn:  ld a,(keys_was)
        cp c
        ld a,c
        ld (keys_was),a
        ret nz
        xor a
        ret
kn_no:  xor a
        ld (keys_was),a
        ret
keys_was: db 0
menu_tab: db K_UP,J_UP, K_DOWN,J_DOWN, K_LEFT,J_LEFT, K_RIGHT,J_RIGHT, K_SPACE,J_FIRE1, 66,255, 255
fly_tab: db 53,255, 52,255, 55,J_FIRE2, 34,255, 51,255, 46,255, 27,255, 60,255, 66,255, 255  ; F G V O T N P S ESC

;; ---------------------------------------------------------------- a flight
fly:    call fly_new
        call loading
        call idle
        call navigate
        call cameras
        call send_eye
        call land_fill
        call ask_ground
        ld a,2
        ld (pan_n),a
        ld (snd_mode),a
        call values
        call ticks
        ld (t_last),hl
fl1:    call gflip                      ; the last picture shown: the card is idle, and answers
        call land_done
        call send_eye
        call ask_ground
        call hit_ask
        call traffic_think
        call navigate
        call cpc_panel
        call land_ask
        call scene                      ; the picture sent; while the card draws it, the next is worked out
        call panel
        call get_dt
        call fly_keys
        jr c,fl_end
        ld a,(paused)
        or a
        jr nz,fl2
        call traffic_move
        ld a,(crashed)
        or a
        jr nz,fl_cr
        call autopilot
        call stick
        ld a,(warp)
        ld b,a
fl_st:  push bc
        call step
        pop bc
        ld a,(crashed)
        or a
        jr nz,fl2
        djnz fl_st
        jr fl2
fl_cr:  call crash_time
        jr c,fl_end
fl2:    call cameras
        call values
        call snd_frame
        call chart_mark
        call land_step
        jr fl1
fl_end: call snd_quiet
        call traffic_end
        jp chart_off

get_dt: call ticks
        ld de,(t_last)
        ld (t_last),hl
        or a
        sbc hl,de
        ld a,h
        or a
        jr nz,gd1
        ld a,l
        cp 30
        jr c,gd2
gd1:    ld a,30
gd2:    or a
        jr nz,gd3
        inc a
gd3:    ld (dt),a
        ret

;; fly_new: the aircraft put where the menu says
fly_new:
        ld hl,fl_zero                   ; nothing left of the last flight
        ld de,fl_zero+1
        ld bc,fl_zend-fl_zero-1
        ld (hl),0
        ldir
        ld a,1
        ld (warp),a
        ld (view),a                     ; from behind, first
        ld a,(m_ac)
        call ac_ptr
        ld bc,16
        add hl,bc
        ld de,ac_now
        ld bc,AC_SIZE-16
        ldir
        ld hl,(ac_sc)
        ld (md_sc),hl
        call send_models
        ld a,(m_to)
        ld (dest),a
        ld a,1
        ld (gear),a
        ld a,(m_start)
        cp 1
        jr z,fn_land
        push af
        ld a,(m_from)
        call at_field
        pop af
        or a
        jr nz,fn_air
        ;; on the runway, 60 m in
        ld hl,60*4
        call ahead4
        ld a,1
        ld (ongnd),a
        ld a,2
        ld (msg_s),a
        ld hl,ms_ready
        ld a,250
        call message
        jr fn_z
fn_air: ld hl,900                       ; above it
        call up_m
        ld hl,(ac_vc)
        ld (vel+2),hl
        ld a,170
        ld (thr),a
        ld a,(ac_fix)
        ld (gear),a
        jr fn_z
fn_land:
        ld a,(m_to)                     ; 5 km out on a 3 degree slope
        call at_field
        ld b,5
fnl1:   push bc
        ld hl,-1000*4
        call ahead4
        pop bc
        djnz fnl1
        ld hl,275
        call up_m
        ld hl,(ac_vs)                   ; 1.45 x the slowest
        ld d,h
        ld e,l
        srl h
        rr l
        srl h
        rr l
        add hl,de
        ld (vel+2),hl
        ld hl,-546
        ld (gam+2),hl
        ld a,90
        ld (thr),a
        ld a,1
        ld (flap),a
fn_z:   ld hl,(psi+2)
        ld (cam_yaw),hl
        jp traffic_new
;; at_field: airfield A's threshold, height and heading
at_field:
        call field_ptr
        ld de,px
        call copy4
        ld de,py
        call copy4
        ld e,(hl)                       ; x 16
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ex de,hl
        xor a
        ld b,4
af1:    add hl,hl
        rla
        djnz af1
        ld de,(ac_gh)
        add hl,de
        adc a,0
        ld (pz),hl
        ld (pz+2),a
        xor a
        ld (pz+3),a
        pop hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld (psi+2),de
        ret
;; ahead4: HL / 4 m along the heading
ahead4: push hl
        ld hl,(psi+2)
        call cos16
        pop de
        push de
        call muls                       ; (m x 4) x 16384 = m x 65536: x 256 m, a fraction of 8
        ld ix,px
        call ah1
        ld hl,(psi+2)
        call sin16
        pop de
        call muls
        ld ix,py
ah1:    ld a,(ix+0)
        add a,h                         ; DEH: 1/256 m
        ld (ix+0),a
        ld a,(ix+1)
        adc a,e
        ld (ix+1),a
        ld a,(ix+2)
        adc a,d
        ld (ix+2),a
        push af
        ld a,d
        rla
        sbc a,a
        ld c,a
        pop af
        ld a,(ix+3)
        adc a,c
        ld (ix+3),a
        ret
;; up_m: HL m higher
up_m:   ld de,(pz+1)
        add hl,de
        ld (pz+1),hl
        ret

;; send_models: this aircraft's
send_models:
        ld hl,(ac_mod)
        ld a,M_BODY
        call send_model
        ld hl,(ac_p0)
        ld a,h
        or l
        jr z,sm_1
        ld a,M_PROP
        call send_model
        ld hl,(ac_p1)
        ld a,M_PROP+1
        call send_model
sm_1:   ld hl,(ac_sh)
        ld a,M_SHAD
        call send_model
        ld hl,(ac_gm)
        ld a,M_GEAR
;; send_model: the model at HL (tools/make_flightplanes.py's bytes) as number A
send_model:
        ld (sm_id),a
        ld a,&B0                        ; MODEL_DEF id vertices edges
        call sm_cmd
        ld b,(hl)
        inc hl
        ld a,b
        call sm_op
        ld a,(hl)
        inc hl
        call sm_op
        ld a,b                          ; 3 each, and the edge's 2
        add a,a
        add a,b
        add a,2
        ld e,a
        call opblk
        ld a,&B2                        ; MODEL_FACES id faces shaded
        call sm_cmd
        ld d,(hl)
        inc hl
        ld a,d
        call op
        ld a,(hl)
        inc hl
        call op
        ld b,d
sm_f:   push bc
        ld e,6
        call opblk
        pop bc
        djnz sm_f
        ld a,(hl)
        inc hl
        cp 255
        ret z
        ld c,a                          ; MODEL_UV id slot faces
        push bc
        ld a,C_MODEL_UV
        call sm_cmd
        pop bc
        ld a,c
        call op
        ld b,(hl)
        inc hl
        ld a,b
        push bc
        call op
        pop bc
sm_u:   push bc
        ld de,(sm_uv)                   ; (which quarter of its texture: other colours)
        ld bc,P_DATA
        repeat 4
        ld a,(hl)
        add a,e
        out (c),a
        inc hl
        ld a,(hl)
        add a,d
        out (c),a
        inc hl
        rend
        pop bc
        djnz sm_u
        ret
sm_uv:  dw 0
sm_cmd: call cmd
        ld a,(sm_id)
        jp op
sm_op:  push bc
        call op
        pop bc
        ret
sm_id:  db 0

;; ---------------------------------------------------------------- the keys
fly_keys:
        ld hl,fly_tab
        call keys_new
        or a
        jp z,fk_hold
        add a,a
        ld e,a
        ld d,0
        ld hl,fk_jump-2
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        jp (hl)
fk_jump: dw fk_flap,fk_gear,fk_view,fk_auto,fk_time,fk_next,fk_pause,fk_snd,fk_esc
fk_esc: scf
        ret
fk_flap: ld a,(flap)
        inc a
        cp 3
        jr c,fkf
        xor a
fkf:    ld (flap),a
        call snd_motor
        jr fk_hold
fk_gear: ld a,(ac_fix)
        ld hl,ongnd
        or (hl)
        jr nz,fk_hold
        ld a,(gear)
        xor 1
        ld (gear),a
        call snd_motor
        jr fk_hold
fk_view: ld a,(view)
        inc a
        cp 3
        jr c,fkv
        xor a
fkv:    ld (view),a
        ld a,2
        ld (pan_n),a
        jr fk_hold
fk_auto: ld a,(auto)
        xor 1
        ld (auto),a
        jr z,fk_hold
        ld hl,(pz+1)
        ld (ap_alt),hl
        jr fk_hold
fk_time: ld a,(warp)
        add a,a
        cp 9
        jr c,fkt
        ld a,1
fkt:    ld (warp),a
        jr fk_hold
fk_next: ld a,(dest)
        inc a
        cp FL_NFIELDS
        jr c,fkn
        xor a
fkn:    ld (dest),a
        jr fk_hold
fk_pause: ld a,(paused)
        xor 1
        ld (paused),a
        jr fk_hold
fk_snd: call snd_switch
;; the ones held down: the stick, the power, the brakes
fk_hold:
        ld hl,0                         ; L: up and down, H: across, -1 0 1
        ld a,K_DOWN
        call key
        jr nz,fh1
        ld a,J_DOWN
        call key
        jr z,fh2
fh1:    inc l
fh2:    ld a,K_UP
        call key
        jr nz,fh3
        ld a,J_UP
        call key
        jr z,fh4
fh3:    dec l
fh4:    ld a,K_RIGHT
        call key
        jr nz,fh5
        ld a,J_RIGHT
        call key
        jr z,fh6
fh5:    inc h
fh6:    ld a,K_LEFT
        call key
        jr nz,fh7
        ld a,J_LEFT
        call key
        jr z,fh8
fh7:    dec h
fh8:    ld (held),hl
        ld a,54                         ; B, or fire on the ground
        call key
        ld b,1
        jr nz,fh9
        ld a,J_FIRE1
        call key
        jr nz,fh9
        ld a,K_SPACE
        call key
        jr nz,fh9
        dec b
fh9:    ld a,b
        ld (brake),a
        ld a,(dt)                       ; all the power in about 1.7 s
        srl a
        jr nz,fha
        inc a
fha:    ld c,a
        ld a,K_Q
        call key_c
        jr z,fhb
        ld a,(thr)
        add a,c
        jr nc,fhp
        ld a,255
fhp:    ld (thr),a
fhb:    ld a,69
        call key_c
        jr z,fhc
        ld a,(thr)
        sub c
        jr nc,fhq
        xor a
fhq:    ld (thr),a
fhc:    or a
        ret
key_c:  push bc
        call key
        pop bc
        ret

;; stick: sx, sy go to what is held (or the autopilot's), not at once
stick:  ld a,(auto)
        or a
        ret nz
        ld a,(held)
        ld hl,sx
        call sk1
        ld a,(held+1)
        ld hl,sy
sk1:    add a,a                         ; -1 0 1: to -120, 0, 120
        add a,a
        add a,a
        ld c,a
        add a,a
        add a,a
        add a,a
        add a,a
        sub c
        ld c,a
        ld a,(dt)                       ; the step
        add a,a
        add a,a
        cp 100
        jr c,sk2
        ld a,100
sk2:    ld e,a
        ld a,c
        sub (hl)
        jp pe,sk_far                    ; more than 127 apart
        jp m,sk_dn
        cp e
        jr c,sk_at
sk_up:  ld a,(hl)
        add a,e
        ld (hl),a
        ret
sk_dn:  neg
        cp e
        jr c,sk_at
sk_d:   ld a,(hl)
        sub e
        ld (hl),a
        ret
sk_at:  ld (hl),c
        ret
sk_far: ld a,c
        or a
        jp m,sk_d
        jr sk_up

;; ---------------------------------------------------------------- the autopilot: to the place, at its height
autopilot:
        ld a,(auto)
        or a
        ret z
        ld a,(ongnd)
        or a
        jr nz,ap_off
        ld hl,(dist16)                  ; 8 km from it: yours
        ld de,500
        or a
        sbc hl,de
        jr nc,ap_on
        ld hl,ms_yours
        ld a,250
        call message
ap_off: xor a
        ld (auto),a
        ret
ap_on:  ld a,(brg)                      ; the turn there is to do
        ld h,a
        ld l,0
        ld de,(psi+2)
        or a
        sbc hl,de
        ld de,2700
        call clip                       ; x 2: 30 degrees of bank at most, left for a turn left
        add hl,hl
        call neghl
        ld de,(phi)
        or a
        sbc hl,de
        ld b,4
        call asr
        ld de,110
        call clip
        ld a,l
        ld (sy),a
        ld hl,(gz+1)                    ; not under 350 m over the ground
        ld de,350
        add hl,de
        ld de,(ap_alt)
        or a
        sbc hl,de
        bit 7,h
        jr nz,ap2
        add hl,de
        ex de,hl
ap2:    ld hl,(pz+1)
        ex de,hl
        or a
        sbc hl,de                       ; the climb there is to do, m
        ld de,60
        call clip
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl                       ; to 960: 5 degrees
        ld de,(gam+2)
        or a
        sbc hl,de
        ld b,3
        call asr
        ld de,70
        call clip
        ld a,l
        ld (sx),a
        ld hl,(vel+2)                   ; the power: the cruise
        ld de,(ac_vc)
        or a
        sbc hl,de
        ld a,(thr)
        jr nc,ap3
        cp 255
        ret z
        inc a
        jr ap4
ap3:    or a
        ret z
        dec a
ap4:    ld (thr),a
        ret

;; ---------------------------------------------------------------- the ground, and what is in the way
ask_ground:
        ld a,C_WT_HEIGHT
        call cmd
        ld hl,px
        call op4
        ld hl,py                        ; (a fraction is between them)
        call op4
        call get_h
        ld (kind),a
        ld (gz),hl
        ld (gz+2),de
        ret
get_h:  call get32
        in a,(c)
        ld b,4                          ; x 16 -> x 256
ag1:    add hl,hl
        rl e
        rl d
        djnz ag1
        ret
;; hit_ask: a building between the eye and the aircraft? (The eye is behind it or in it)
hit_ask:
        ld a,(ongnd)
        ld hl,crashed
        or (hl)
        ret nz
        ld a,(hit_n)                    ; (one picture in two: the eye is far enough behind)
        xor 1
        ld (hit_n),a
        ret z
        ld a,(view)
        cp 2
        ret z
        ld a,C_WS_HIT
        call cmd
        ld hl,px
        ld de,eye
        call hk1
        ld hl,py
        ld de,eye+4
        call hk1
        ld hl,pz
        ld de,eye+8
        call hk1
        call res8
        or a
        ret z
        ld hl,ms_hit
        jp crash
hk1:    ld a,(de)
        ld c,a
        ld a,(hl)
        sub c
        ld c,a
        inc hl
        inc de
        ld a,(de)
        ld b,a
        ld a,(hl)
        sbc a,b
        ld b,a
        inc hl
        inc de
        ld a,(de)
        push bc
        ld b,a
        ld a,(hl)
        sbc a,b
        pop bc
        ld h,a
        ld l,b
        ld a,c                          ; HLA / 16
        ld b,4
hk2:    sra h
        rr l
        rra
        djnz hk2
        ld h,l
        ld l,a
        jp op16

;; ---------------------------------------------------------------- the flight itself: one step of dt / 300 s
step:   ld hl,(phi)
        push hl
        call sin16
        ld (s_phi),hl
        pop hl
        call cos16
        ld (c_phi),hl
        ld hl,(gam+2)
        push hl
        call sin16
        ld (s_gam),hl
        pop hl
        call cos16
        ld (c_gam),hl
        ;; r2: (speed / the slowest it flies)^2, x 256
        ld hl,(vel+2)
        ld de,(ac_ivs)
        call mulu
        ld h,d
        ld l,e
        call mulu
        ld l,h
        ld h,e
        ld (r2),hl
        ;; the most it can lift, g x 4096: r2 x 16, flaps 1/4 more each; 7 g at most
        ld a,(flap)
        or a
        jr z,sp1
        ld b,a
        ld d,h
        ld e,l
        srl d
        rr e
        srl d
        rr e
sp0:    add hl,de
        djnz sp0
sp1:    ld (r2l),hl
        ld de,1791
        or a
        sbc hl,de
        add hl,de
        jr c,sp2
        ex de,hl
sp2:    add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld (nmax),hl
        ;; hold: the load that keeps the path as it is, cos climb / cos bank, 2 at most
        ld hl,(c_phi)
        ld de,8192
        or a
        sbc hl,de
        add hl,de
        jr nc,sp3                       ; (under 60 degrees of bank)
        ld hl,8192
        ld (hold),hl
        ex de,hl                        ; base = 2 cos bank - cos climb
        ld hl,(c_phi)
        ld b,1
        call asr
        ld de,(c_gam)
        srl d
        rr e
        srl d
        rr e
        or a
        sbc hl,de
        ld (base),hl
        jr sp4
sp3:    ld b,4                          ; 3 x cos climb / (cos bank / 16) = 48 .. 96, x 85
        call asr
        ex de,hl
        ld hl,(c_gam)
        ld b,h
        ld c,l
        add hl,hl
        add hl,bc
        call divu
        ld a,85
        call mul16x8u
        ld (hold),hl
        ld hl,0
        ld (base),hl
sp4:    ld hl,(sx)                      ; the stick's: sx x the most it gives
        call sext
        ld de,(ac_gn)
        call muls
        ld de,(hold)
        add hl,de
        ld de,(nmax)
        xor a
        ld (stall),a
        bit 7,h
        jr nz,sp5
        or a
        sbc hl,de
        add hl,de
        jr c,sp6
        ex de,hl
        ld a,(ongnd)
        or a
        jr nz,sp6
        inc a
        ld (stall),a
        jr sp6
sp5:    ld de,8192                      ; -2 g at most
        call clip
sp6:    ld (load),hl
        ;; Kdt: 341 / speed (m/s), a load of 1 g's turn in a tick, x dt
        ld hl,(vel+2)
        ld b,3
        call asr
        ld a,h
        or a
        jr nz,sp7
        ld a,l
        cp 80
        jr nc,sp7
        ld l,80
sp7:    ex de,hl
        ld hl,43658
        call divu
        ld a,(dt)
        call mul16x8u
        ld (kdt),hl
        ld a,(ongnd)
        or a
        jp nz,sp_gnd
        ;; the climb's angle: ((load - hold) cos bank + base) x Kdt
        ld hl,(load)
        ld de,(hold)
        or a
        sbc hl,de
        ld de,(c_phi)
        call mulsin
        ld de,(base)
        add hl,de
        ld de,(kdt)
        call muls
        ld ix,gam
        call add4
        ld hl,(gam+2)
        ld de,13600                     ; 75 degrees at most
        call clip
        ld (gam+2),hl
        ;; the heading: -load x sin bank x Kdt
        ld hl,(load)
        ld de,(s_phi)
        call mulsin
        call neghl
        ld de,(kdt)
        call muls
        ld ix,psi
        call add4
        ;; the bank: sy x dt x the rate
        ld hl,(sy)
        call sext
        ld a,(dt)
        call smul16                     ; HL = sy x dt
        ld de,(ac_rr)
        call muls
        ld l,h
        ld h,e
        ld de,(phi)
        add hl,de
        ld (phi),hl
        ld a,(ac_jet)
        or a
        jr nz,sp8
        ld de,&3400                     ; (73 degrees, but for the jet: it rolls right round)
        call clip
        ld (phi),hl
sp8:    ld a,(held+1)                   ; nothing held and nearly level: level
        ld b,a
        ld a,(auto)
        or b
        jr nz,sp9
        ld hl,(phi)
        ld de,&0300
        add hl,de
        ld de,&0600
        or a
        sbc hl,de
        jr nc,sp9
        ld hl,(phi)
        ld b,3
        call asr
        ex de,hl
        ld hl,(phi)
        or a
        sbc hl,de
        ld (phi),hl
sp9:    ld hl,(r2l)                     ; slow, climbing, nothing held: the nose comes down by itself
        ld de,410
        or a
        sbc hl,de
        jr nc,spa
        ld a,(sx)
        or a
        jr nz,spa
        ld hl,(gam+2)
        bit 7,h
        jr nz,spa
        ld d,h
        ld e,l
        ld b,5
        call asr
        ex de,hl
        or a
        sbc hl,de
        ld (gam+2),hl
spa:    ;; the wing's angle to the air: 15 degrees at the most it lifts
        ld hl,(nmax)
        xor a                           ; / 64 (it can be over 255)
        add hl,hl
        rla
        add hl,hl
        rla
        ld d,a
        ld e,h
        ld a,d
        or e
        jr nz,sp10
        inc e
sp10:   ld hl,(load)
        bit 7,h
        jr z,sp11
        ld hl,0
sp11:   call divu
        ld a,l
        cp 65
        jr c,sp12
        ld a,64
sp12:   ld l,a
        ld h,0
        ld a,43
        call mul16x8u
        ld de,-364
        add hl,de
        ld de,(alpha)
        or a
        sbc hl,de
        ld b,3
        call asr
        ld de,(alpha)
        add hl,de
        ld (alpha),hl
        jp sp_go
sp_gnd: ;; on the wheels: the stick across steers, back lifts the nose
        ld hl,(sy)
        call sext
        ld a,(dt)
        call smul16
        ld a,(vel+3)                    ; speed / 4 m/s
        cp 8
        ld de,40
        jr nc,spg1
        cp 2
        ld de,120
        jr nc,spg1
        ld e,60
        or a
        jr nz,spg1
        ld a,(vel+2)
        ld e,a
        srl e
        srl e
spg1:   call muls
        ld l,h
        ld h,e
        ld de,(psi+2)
        ex de,hl
        or a
        sbc hl,de
        ld (psi+2),hl
        ld hl,0
        ld (gam),hl
        ld (gam+2),hl
        ld (phi),hl
        ld hl,(r2l)                     ; the nose up: from 0.8 of its flying speed
        ld de,170
        or a
        sbc hl,de
        ld hl,0
        jr c,spg2
        ld hl,(sx)
        call sext
        bit 7,h
        jr z,spg3
        ld hl,0
spg3:   add hl,hl
        add hl,hl
        add hl,hl
        ld d,h
        ld e,l
        add hl,hl
        add hl,de                       ; to 16 degrees
        ld de,1800
        call clip
spg2:   ld de,(alpha)
        or a
        sbc hl,de
        ld b,3
        call asr
        ld de,(alpha)
        add hl,de
        ld (alpha),hl

sp_go:  ;; the power: TMX x thr x (1 - speed / the speed it gives none at)
        ld hl,(vel+2)
        ld de,(ac_itz)
        call mulu
        ld hl,256
        or a
        sbc hl,de
        jr nc,sg1
        ld hl,0
sg1:    ld de,(ac_tmx)
        call mulu
        ld l,h
        ld h,e
        ld a,(thr)
        call mul16x8u
        ld l,h
        ld h,a
        push hl
        ;; the drag: r2 x (KD, flaps, gear)
        ld hl,(ac_kd)
        ld de,(ac_kdf)
        ld a,(flap)
        or a
        jr z,sg2
        ld b,a
sg3:    add hl,de
        djnz sg3
sg2:    ld a,(gear)
        or a
        jr z,sg4
        ld de,(ac_kdg)
        add hl,de
sg4:    ld de,(r2)
        call mulu
        ld l,h
        ld h,e
        pop de
        ex de,hl
        or a
        sbc hl,de
        push hl
        ld a,(ongnd)
        or a
        jr nz,sg_g
        ;; the lift's own drag: KI x load^2 / r2
        ld hl,(load)
        bit 7,h
        call nz,neghl
        ld b,4
        call asr
        ld d,h
        ld e,l
        call mulu
        ld l,h
        ld h,e                          ; load^2 x 256
        ld de,(ac_ki)
        call mulu
        ld a,d
        or a
        ld b,4
sg5:    srl e
        rr h
        rr l
        djnz sg5
        ld a,e
        or a
        jr z,sg6
        ld hl,65535
sg6:    ex de,hl
        ld hl,(r2)
        ld b,4
sg7:    srl h
        rr l
        djnz sg7
        ld a,l
        cp 6
        jr nc,sg8
        ld a,h
        or a
        jr nz,sg8
        ld l,6
sg8:    ex de,hl
        call divu
        ex de,hl
        pop hl
        or a
        sbc hl,de
        push hl
        ld hl,(s_gam)                   ; the climb: 9.81 x its sine
        ld de,2511
        call mulsin2
        ex de,hl
        jr sg9
sg_g:   ld de,40                        ; the wheels; their brakes
        ld a,(kind)
        cp 5                            ; (5: grass, as an airfield is)
        jr z,sgb
        ld de,150
sgb:    ld a,(brake)
        or a
        jr z,sg9
        ld de,1100
sg9:    pop hl
        or a
        sbc hl,de
        push hl
        ld a,(dt)
        ld hl,55
        call mul16x8u
        pop de
        call muls
        ld ix,vel
        call add4
        ld hl,(vel+2)
        bit 7,h
        jr nz,sv0
        ld a,(ongnd)
        or a
        jr nz,sv1
        ld de,512
        sbc hl,de
        jr nc,sv1
        ld (vel+2),de
        jr sv1
sv0:    ld hl,0
        ld (vel),hl
        ld (vel+2),hl
sv1:    ld hl,(vel+2)                   ; 400 m/s at the most (over 512 the speed's own sign would change)
        ld de,400*64
        or a
        sbc hl,de
        jr c,sv2
        ld (vel+2),de
sv2:    ;; the way gone: speed x dt / 75, 1/256 m; x 2 here, doubled as it is added (x 4 was over 32767, so
        ;; backwards, from 320 m/s at the longest dt)
        ld a,(dt)
        ld hl,874
        call mul16x8u
        ld de,(vel+2)
        call mulu
        add hl,hl
        rl e
        rl d
        push de
        ex de,hl
        ld de,(s_gam)
        call muls
        add hl,hl
        rl e
        rl d
        ld ix,pz
        call addpos
        pop hl
        ld de,(c_gam)
        call mulsin
        push hl
        ld hl,(psi+2)
        call cos16
        pop de
        push de
        call muls
        add hl,hl
        rl e
        rl d
        ld ix,px
        call addpos
        ld hl,(psi+2)
        call sin16
        pop de
        call muls
        add hl,hl
        rl e
        rl d
        ld ix,py
        call addpos
        call edges
        ;; the ground under it: its height and the wheels'
        ld hl,(gz)
        ld de,(ac_gh)
        add hl,de
        ld (gw),hl
        ld hl,(gz+2)
        ld de,0
        adc hl,de
        ld (gw+2),hl
        ld a,(ongnd)
        or a
        jr nz,on_gnd
        ld hl,(pz)
        ld de,(gw)
        or a
        sbc hl,de
        ld hl,(pz+2)
        ld de,(gw+2)
        sbc hl,de
        ret p
        jp touch
on_gnd: ld hl,(gw)
        ld (pz),hl
        ld hl,(gw+2)
        ld (pz+2),hl
        ld a,(vel+3)                    ; over 4 m/s only where wheels can go
        or a
        call nz,soft
        ld a,(sx)                       ; off: back, and fast enough
        bit 7,a
        ret nz
        cp 25
        ret c
        ld hl,(r2l)
        ld de,290
        or a
        sbc hl,de
        ret c
        xor a
        ld (ongnd),a
        ld hl,500
        ld (gam+2),hl
        ld hl,(gw)
        ld de,40
        add hl,de
        ld (pz),hl
        ld hl,ms_off
        ld a,120
        jp message
;; soft: can wheels roll on this kind of ground? If not, that is the end
soft:   ld a,(kind)
        ld hl,ms_water
        cp 3
        jp c,crash
        ld hl,ms_trees
        cp 5
        jp c,crash
        cp 8
        ld hl,ms_houses
        jr z,crash
        cp 9
        jr z,crash
        cp 11
        ret nz
        ld hl,ms_rock
        jr crash
;; touch: the ground met. How hard, how level, on what
touch:  ld hl,(vel+2)
        ld de,(s_gam)
        call mulsin
        call neghl                      ; down, 1/64 m/s
        ld (sink),hl
        ld de,320
        or a
        sbc hl,de
        ld hl,ms_hard
        jr nc,crash
        ld hl,(phi)
        ld de,&0E00                     ; 20 degrees
        add hl,de
        ld de,&1C00
        or a
        sbc hl,de
        ld hl,ms_wing
        jr nc,crash
        ld a,(gear)
        or a
        ld hl,ms_gear
        jr z,crash
        call soft
        ld a,(crashed)
        or a
        ret nz
        inc a
        ld (ongnd),a
        call snd_tyre
        ld hl,(sink)
        ld de,96
        or a
        sbc hl,de
        ld hl,ms_good
        jr c,tc1
        ld hl,(sink)
        ld de,190
        or a
        sbc hl,de
        ld hl,ms_ok
        jr c,tc1
        ld hl,ms_bump
tc1:    ld a,200
        jp message
crash:  ld a,(crashed)
        or a
        ret nz
        inc a
        ld (crashed),a
        ld a,250
        call message
        ld hl,0
        ld (vel),hl
        ld (vel+2),hl
        ld (crash_t),hl
        ld a,1
        ld (warp),a
        ld (burst),a
        ld a,2
        ld (view),a
        jp snd_crash
;; crash_time: 5 s of it -> carry: over
crash_time:
        ld a,(dt)
        ld e,a
        ld d,0
        ld hl,(crash_t)
        add hl,de
        ld (crash_t),hl
        ld de,1800
        or a
        sbc hl,de
        ccf
        ret
;; edges: the world's: turned back into it
edges:  ld hl,(px+2)
        ld de,(FL_TX*FL_CELL/8*32-750)/32
        call ed1
        ld (px+2),hl
        ld hl,(py+2)
        ld de,(FL_TY*FL_CELL/8*32-750)/32
        call ed1
        ld (py+2),hl
        ld hl,(pz+1)                    ; and 7000 m its highest
        ld de,7000
        or a
        sbc hl,de
        ret c
        bit 7,h
        ret nz
        ld (pz+1),de
        ret
ed1:    bit 7,h                         ; (256 m each)
        jr nz,ed_lo
        ld a,h
        or a
        jr nz,ed_hi
        ld a,l
        cp 24
        jr c,ed_lo
ed_hi:  or a
        sbc hl,de
        add hl,de
        ret c
        ex de,hl
        jr ed_ms
ed_lo:  ld hl,24
ed_ms:  push hl
        ld hl,ms_edge
        ld a,60
        call message
        pop hl
        ret
sext:   ld a,l                          ; HL = L, signed
        rla
        sbc a,a
        ld h,a
        ret
;; smul16: HL = HL x A (A unsigned, HL small and signed)
smul16: bit 7,h
        jp z,mul16x8u
        call neghl_a
        call mul16x8u
        jp neghl
;; mulsin2: HL = HL x DE / 16384
mulsin2 equ mulsin

;; message: the text at HL (its length, then it) for A pictures
message:
        ld (msg_t),a
        ld (msg_p),hl
        ret
macro MSG txt
        db @me-@ms
@ms:    db {txt}
@me:
mend
ms_ready: MSG "HOLD Q FOR POWER, THEN PULL BACK"
ms_off: MSG "AIRBORNE"
ms_yours: MSG "THE PLACE IS NEAR: YOU HAVE HER"
ms_good: MSG "A SMOOTH LANDING!"
ms_ok:  MSG "DOWN SAFELY"
ms_bump: MSG "A HARD LANDING"
ms_hit: MSG "YOU HIT A BUILDING"
ms_water: MSG "DOWN IN THE WATER"
ms_trees: MSG "INTO THE TREES"
ms_houses: MSG "NO ROOM BETWEEN THE HOUSES"
ms_rock: MSG "INTO THE ROCKS"
ms_hard: MSG "TOO HARD: SHE BROKE UP"
ms_wing: MSG "A WING TOUCHED FIRST"
ms_gear: MSG "THE WHEELS WERE UP"
ms_edge: MSG "THE CHART ENDS HERE"
ms_stall: MSG "STALL: NOSE DOWN, POWER"
ms_there: MSG "YOU ARE THERE"

;; ---------------------------------------------------------------- the way to the place
navigate:
        ld a,(dest)
        call field_ptr
        ld (dest_p),hl
        call at16
        push de
        ld hl,px
        call at16
        pop hl
        or a
        sbc hl,de
        ld (nav_x),hl
        ld hl,(dest_p)
        ld de,4
        add hl,de
        call at16
        push de
        ld hl,py
        call at16
        pop hl
        or a
        sbc hl,de
        ld (nav_y),hl
        ld de,(nav_x)
        ld a,C_ATAN2                    ; y x
        call cmd
        call op16
        ex de,hl
        call op16
        call res8
        ld (brg),a
        ld hl,(nav_x)
        ld d,h
        ld e,l
        call muls
        push de
        push hl
        ld hl,(nav_y)
        ld d,h
        ld e,l
        call muls
        pop bc
        add hl,bc
        ex de,hl
        pop bc
        adc hl,bc
        ex de,hl
        ld a,C_SQRT32
        call cmd
        call op16
        ex de,hl
        call op16
        call res8
        ld l,a
        ld bc,P_RES
        in h,(c)
        ld (dist16),hl
        ;; there, down and stopped
        ld a,(ongnd)
        ld hl,arrived
        cp 1
        ret nz
        ld a,(vel+3)
        or a
        ret nz
        ld a,(hl)
        or a
        ret nz
        ld hl,(dist16)
        ld de,260
        sbc hl,de
        ret nc
        ld a,(dest)
        ld hl,m_from
        cp (hl)
        ret z
        ld a,1
        ld (arrived),a
        ld hl,ms_there
        ld a,250
        jp message

;; ---------------------------------------------------------------- the eye
cameras:
        ld a,(view)
        or a
        jp z,cam_in
        ld hl,(cam_yaw)
        cp 2
        jr nz,cm1
        ld a,(dt)                       ; round it: 20 degrees a second
        ld c,a
        ld b,0
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        add hl,bc
        jr cm2
cm1:    ex de,hl                        ; from behind: after its heading, a little late
        ld hl,(psi+2)
        or a
        sbc hl,de
        push de
        ex de,hl
        ld a,(dt)
        add a,a
        add a,a
        ld h,a
        ld l,0
        call muls
        pop hl
        add hl,de
cm2:    ld (cam_yaw),hl
        ld (eye+12),hl
        ;; up or down with the climb, half of it
        ld hl,(gam+2)
        ld a,(view)
        cp 2
        jr nz,cm3
        ld hl,0
cm3:    ld b,1
        call asr
        push hl
        ld de,-1000
        add hl,de
        ld (eye+14),hl
        pop hl
        call sin16
        ld de,(ac_cd)
        call mulsin                     ; as much lower as it climbs
        ld de,(ac_cd)
        srl d
        rr e
        srl d
        rr e
        or a
        sbc hl,de
        call neghl                      ; and a quarter of the way higher
        push hl
        ld hl,(cam_yaw)
        call cos16
        ld de,(ac_cd)
        call mulsin
        call neghl
        ld de,px
        ld ix,eye
        call cm_ax
        ld hl,(cam_yaw)
        call sin16
        ld de,(ac_cd)
        call mulsin
        call neghl
        ld de,py
        ld ix,eye+4
        call cm_ax
        pop hl
        ld de,pz
        ld ix,eye+8
        call cm_ax
        ld hl,0
        ld (eye+16),hl
        ;; never under the ground: 2 m over it there
        ld hl,(eye_g)                   ; (as it was a picture ago)
        ld de,(eye_g+2)
        ld bc,512
        add hl,bc
        jr nc,cm5
        inc de
cm5:    push hl
        push de
        ld bc,(eye+8)
        or a
        sbc hl,bc
        ex de,hl
        ld bc,(eye+10)
        sbc hl,bc
        pop de
        pop hl
        ret m
        ld (eye+8),hl
        ld (eye+10),de
        ret
cm_ax:  push hl
        ex de,hl
        push ix
        pop de
        call copy4
        pop hl
        jp add32
;; from the seat
cam_in: ld hl,px
        ld de,eye
        ld bc,12
cmi1:   ld b,3
cmi2:   push bc
        call copy4
        inc hl                          ; (each place's fraction is before the next)
        inc hl
        pop bc
        djnz cmi2
        ld hl,(eye+8)                   ; the eyes: 4.5 m over the wheels (lower, the ground's steps hide the runway)
        ld de,1152
        add hl,de
        ld (eye+8),hl
        jr nc,cmi3
        ld hl,(eye+10)
        inc hl
        ld (eye+10),hl
cmi3:
        ld hl,(psi+2)
        ld (eye+12),hl
        ld (cam_yaw),hl
        call pitch_now
        ld (eye+14),hl
        ld hl,(phi)
        call neghl
        ld (eye+16),hl
        ret
;; pitch_now: HL = the nose's angle: the climb's and the wing's, as banked
pitch_now:
        ld hl,(alpha)
        ld de,(c_phi)
        call mulsin
        ld de,(gam+2)
        add hl,de
        ret

;; ---------------------------------------------------------------- the picture
scene_far:                              ; the land alone (the menu's)
        ld a,C_VIEWPORT
        call cmd
        ld hl,vp
        ld e,8
        call opblk
        call send_eye
        ld a,C_W_SKY
        call cmd
        ld hl,sky
        ld e,skye-sky
        call opblk
        ld a,C_W_SKYTEX
        call cmd
        ld a,C_ZBUF_CLEAR
        call cmd
        ld a,C_WT_DRAW
        call cmd
        ld a,3                          ; blended, its colour once for two dots
        call op
        ld a,C_WS_DRAW
        jp cmd
send_eye:
        ld a,C_WT_EYE
        call cmd
        ld hl,eye
        ld e,27
        jp opblk
scene:  ld a,(view)
        or a
        ld a,VIEW_C
        jr z,sc1
        ld a,VIEW_A
sc1:    ld (vp+6),a
        call scene_far
        ld a,C_W_ORIGIN                 ; the aircraft: places from it, in 1/8 m
        call cmd
        ld hl,px
        call op4
        ld hl,py
        call op4
        ld hl,pz
        call op4
        ld a,3
        call op
        call traffic_draw
        ld a,(crashed)
        or a
        jp nz,wreck
        ld a,(view)
        or a
        ret z
        call shadow
        ld hl,0
        ld (md_z),hl
        ld a,(psi+3)
        ld (md_a),a
        call pitch_now
        ld a,l
        rla
        ld a,h
        adc a,0
        ld (md_a+1),a
        ld hl,(phi)
        ld a,l
        rla
        ld a,h
        adc a,0
        ld (md_a+2),a
        xor a
        call model
        ld a,(gear)
        or a
        ld a,M_GEAR
        call nz,model
        ld a,(ac_p0+1)
        or a
        ret z
        ld a,(pr_n)
        xor 1
        ld (pr_n),a
        inc a
model:  ld (md_id),a
        ld a,C_W_MODEL
        call cmd
        ld hl,md_id
        ld e,13
        jp opblk
op4:    ld e,4
        jp opblk
;; shadow: on the ground under it, when that is less than 250 m down
shadow: ld hl,(gz)
        ld de,(pz)
        or a
        sbc hl,de
        ex de,hl
        ld hl,(gz+2)
        ld bc,(pz+2)
        sbc hl,bc                       ; HLDE: down to it, 1/256 m (negative)
        inc hl                          ; (under 256 m)
        ld a,h
        or l
        ret nz
        ex de,hl
        ld b,5
shd1:   scf
        rr h
        rr l
        djnz shd1
        inc hl
        ld (md_z),hl
        ld a,(psi+3)
        ld (md_a),a
        xor a
        ld (md_a+1),a
        ld (md_a+2),a
        ld a,M_SHAD
        jr model
md_id:  db 0
        dw 0,0
md_z:   dw 0
md_a:   db 0,0,0
md_sc:  dw 0
        db 2                            ; hazed
;; wreck: fire and smoke, where it stopped
wreck:  ld a,C_W_ORIGIN
        call cmd
        ld hl,px
        call op4
        ld hl,py
        call op4
        ld hl,pz
        call op4
        ld a,3
        call op
        ld a,(burst)
        or a
        jr z,wk1
        xor a
        ld (burst),a
        ld hl,ps_1
        call emit
        ld hl,ps_2
        call emit
wk1:    ld a,(pr_n)
        inc a
        ld (pr_n),a
        and 3
        ld hl,ps_3
        call z,emit
        ld a,C_PS_DRAW
        jp cmd
emit:   ld a,C_PS_EMIT
        call cmd
        ld e,12
        jp opblk
ps_1:   dw 0,0,8                        ; x y z, how many, colour, speed, life, fall, size
        db 40,&9C,30,90,8,4
ps_2:   dw 0,0,8
        db 30,&FC,20,60,8,5
ps_3:   dw 0,0,8
        db 5,&49,8,150,0,7
vp:     dw 0,0,256,VIEW_H

        include "flight_panel.inc"

;; ---------------------------------------------------------------- the chart on the CPC's own screen (CHART.SCR)
CH_X    equ 164                         ; the chart's left dot; a dot is 1700 m
chart_mark:
        ld hl,(px+2)                    ; 256 m each: x 0.1506
        ld de,9869
        call mulu
        ld a,e
        add a,CH_X-160                  ; (from 160 on: a byte is enough)
        ld c,a
        push bc
        ld hl,(py+2)
        ld de,9869
        call mulu
        pop bc
        ld a,199
        sub e
        ld b,a
        ld hl,ch_t                      ; it flashes: on 12 pictures, off 5
        inc (hl)
        ld a,(hl)
        cp 17
        jr c,ch1
        ld (hl),0
ch1:    cp 12
        jr z,chart_off
        ret nc
        ld hl,(ch_at)
        or a
        sbc hl,bc
        jr nz,ch2
        ld a,(ch_on)
        or a
        ret nz
ch2:    push bc
        call chart_off
        pop bc
        ld (ch_at),bc
        ld a,1
        ld (ch_on),a
        jr ch_draw
chart_off:
        ld a,(ch_on)
        or a
        ret z
        xor a
        ld (ch_on),a
        ld bc,(ch_at)
;; a box round where it is, its dots turned over: C across, B down
ch_draw: ld hl,ch_dots
        ld e,20
chd1:   ld a,(hl)
        inc hl
        add a,c
        push bc
        ld c,a
        ld a,(hl)
        inc hl
        add a,b
        ld b,a
        cp 200
        call c,ch_dot
        pop bc
        dec e
        jr nz,chd1
        ret
ch_dots: db -3,-2, -2,-2, -1,-2, 0,-2, 1,-2, 2,-2, 3,-2, -3,2, -2,2, -1,2, 0,2, 1,2, 2,2, 3,2
        db -3,-1, -3,0, -3,1, 3,-1, 3,0, 3,1
ch_dot: push hl
        push de
        ld a,b                          ; its line: (y / 8) x 80 + (y and 7) x 2048
        and &F8
        ld l,a
        ld h,0
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,de
        add hl,hl                       ; x 10 of 8
        ld a,b
        and 7
        add a,a
        add a,a
        add a,a
        add a,&C0
        ld d,a
        ld a,c
        srl a
        srl a
        add a,40
        ld e,a
        add hl,de
        ld a,c
        and 3
        ld b,a
        ld a,&88
        jr z,chp2
chp1:   rrca
        djnz chp1
chp2:   xor (hl)
        ld (hl),a
        pop de
        pop hl
        ret
ch_at:  dw 0
ch_on:  db 0
ch_t:   db 0

        include "flight_traffic.inc"
        include "flight_sound.inc"

;; ---------------------------------------------------------------- the aircraft
;; the name (16), then as ac_now's names say
macro PLANE nm,ivs,itz,tmx,kd,kdf,kdg,ki,rr,gn,gh,cd,vc,vs,fix,jet,sc,m,p0,p1,g,s
        db {nm}
        dw {ivs},{itz},{tmx},{kd},{kdf},{kdg},{ki},{rr},{gn},{gh},{cd},{vc},{vs}
        db {fix},{jet}
        dw {sc},{m},{p0},{p1},{g},{s}
mend
aircraft:
        ;; the slowest it flies 25 m/s; 48; 60
        PLANE "TOURER LIGHT    ", 10486,2383,1229,69,60,0,230,73,39,307, 4352,3520,1600, 1,0, m_light_unit,m_light,m_light_p0,m_light_p1,m_light_g,m_light_s
ac_2:   PLANE "4-PROP TRANSPORT", 5461,874,1050,40,50,30,130,45,28,819,15872,8960,3072, 0,0, m_trans_unit,m_trans,m_trans_p0,m_trans_p1,m_trans_g,m_trans_s
        PLANE "JET TRAINER     ", 4369,291,1500,41,60,30,135,160,129,410, 5120,12800,3840, 0,1, m_jet_unit,m_jet,0,0,m_jet_g,m_jet_s
AC_SIZE equ ac_2-aircraft
ac_now:
ac_ivs: dw 0                            ; 256 x 65536 / the slowest speed
ac_itz: dw 0                            ; the same / the speed its engine gives nothing at
ac_tmx: dw 0                            ; its push, standing
ac_kd:  dw 0                            ; the drag at its slowest; more for each flap; for the gear
ac_kdf: dw 0
ac_kdg: dw 0
ac_ki:  dw 0                            ; the lift's
ac_rr:  dw 0                            ; how fast it rolls
ac_gn:  dw 0                            ; the load for the stick
ac_gh:  dw 0                            ; its middle over the ground on its wheels
ac_cd:  dw 0                            ; the eye behind it
ac_vc:  dw 0                            ; its cruise
ac_vs:  dw 0                            ; its slowest
ac_fix: db 0                            ; the gear always down
ac_jet: db 0
ac_sc:  dw 0
ac_mod: dw 0
ac_p0:  dw 0
ac_p1:  dw 0
ac_gm:  dw 0
ac_sh:  dw 0

;; ---------------------------------------------------------------- the flight's own numbers
eye:    ds 18                           ; WT_EYE's
        dw 200,2,1500,32000
        db HAZE
dt:     db 1
t_last: dw 0
cam_yaw: dw 0
gw:     ds 4
eye_g:  ds 4
hit_n:  db 0
fl_zero:
        dw 0                            ; (a fraction before each place)
px:     ds 4
        dw 0
py:     ds 4
        dw 0
pz:     ds 4
vel:    ds 4                            ; a fraction, then the speed; so for gam and psi
gam:    ds 4                            ; the path's climb
psi:    ds 4                            ; its heading
phi:    dw 0                            ; the bank, + right
alpha:  dw 0
s_phi:  dw 0
c_phi:  dw 0
s_gam:  dw 0
c_gam:  dw 0
r2:     dw 0
r2l:    dw 0
nmax:   dw 0
hold:   dw 0
base:   dw 0
load:   dw 0
kdt:    dw 0
sink:   dw 0
gz:     ds 4
kind:   db 0
thr:    db 0
flap:   db 0
gear:   db 0
ongnd:  db 0
stall:  db 0
crashed: db 0
crash_t: dw 0
burst:  db 0
paused: db 0
warp:   db 0
view:   db 0                            ; 0 the seat, 1 behind, 2 round it
auto:   db 0
ap_alt: dw 0
held:   dw 0
brake:  db 0
sx:     dw 0
sy:     dw 0
dest:   db 0
dest_p: dw 0
nav_x:  dw 0
nav_y:  dw 0
brg:    db 0
dist16: dw 0
arrived: db 0
msg_t:  db 0
msg_p:  dw 0
msg_s:  db 0
n_kt:   dw 0
n_ft:   dw 0
n_hd:   db 0
pr_n:   db 0
fl_zend:
pan_n:  db 0

        include "flight_data.inc"
        include "flight_planes.inc"
prog_end:
        assert prog_end<&A600
