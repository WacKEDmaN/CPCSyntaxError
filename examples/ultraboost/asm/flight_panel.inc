;; flight_panel.inc - COAST FLYER's instruments (flight.asm includes it)
;;
;; From the seat: the V9990's picture is half the world, half the panel (six dials and the words).
;; From outside: the world has all of it, and the same dials are on the CPC's own screen beside the
;; chart (the card draws them on its canvas; show_copy brings what changed, a dial a picture).
;; Dials: 0 speed, 1 the horizon, 2 height, 3 power, 4 heading, 5 climb.

DIAL_R  equ 22
C_TRI_FLAT equ &40

panel:  ld a,(view)
        or a
        jr nz,pl_cpc
        ld a,(pan_n)                    ; what does not change: once on each page
        or a
        jr z,pl1
        dec a
        ld (pan_n),a
        ld hl,pn_back
        call fill10
        ld hl,pn_edge
        call fill10
        ld b,6
pl2:    push bc
        ld a,b
        dec a
        call dial_at
        ld a,DIAL_R+2
        ld hl,&92
        call disc
        pop bc
        djnz pl2
pl1:    xor a
pl3:    push af
        call dial_at
        call dial_v
        pop af
        inc a
        cp 6
        jr nz,pl3
        ld hl,t_l0
        ld b,6
pl4:    push bc
        push hl
        call say
        pop hl
        ld de,LINE_N
        add hl,de
        pop bc
        djnz pl4
pl_cpc: jp messages

;; ---------------------------------------------------------------- what they show
values: ld hl,(vel+2)                   ; knots; a turn 256 of them (the jet: 512)
        ld de,1990
        call mulu
        ld (d_num),de
        ld a,(ac_jet)
        or a
        jr z,va1
        srl d
        rr e
va1:    ld a,e
        ld (d_ang),a
        ld hl,(pz)                      ; feet: 1/8 m x 0.41; a turn 1000 (1024)
        ld a,(pz+2)
        ld b,5
va2:    srl a
        rr h
        rr l
        djnz va2
        ld de,26877
        call mulu
        ld (d_num+4),de
        srl d
        rr e
        srl d
        rr e
        ld a,e
        ld (d_ang+2),a
        ld a,(thr)                      ; the power: from low on the left, round over the top
        ld l,a
        ld h,0
        srl a
        ld b,a
        srl a
        add a,b
        add a,160
        ld (d_ang+3),a
        ld a,101
        call mul16x8u
        ld l,h
        ld h,0
        ld (d_num+6),hl
        ld a,(psi+3)                    ; the compass
        ld b,a
        ld a,64
        sub b
        ld (d_ang+4),a
        call degrees
        ld (d_num+8),hl
        ld hl,(vel+2)                   ; the climb: feet a minute x 10 at the most of 4 figures
        ld de,(s_gam)
        call mulsin
        push hl
        ld de,60                        ; its needle: level to the left; a quarter turn 17 m/s
        call muls
        ld l,h
        ld h,e
        ld de,63
        call clip
        ld a,l
        sub 64
        ld (d_ang+5),a
        pop hl
        bit 7,h
        call nz,neghl
        ld de,201                       ; x 3.075
        call mulu
        ld b,6
va3:    srl e
        rr h
        rr l
        djnz va3
        ld a,e                          ; (over 65535, the jet straight down: the most)
        or a
        jr z,va_cl
        ld hl,65535
va_cl:
        ld (d_num+10),hl
        ;; the horizon's: the bank, and how far down it is
        ld a,(phi+1)
        neg
        ld (d_ang+1),a
        call pitch_now
        ld a,h
        bit 7,a
        jr z,va4
        neg
        cp 26
        jr c,va5
        ld a,26
va5:    neg
        jr va6
va4:    cp 26
        jr c,va6
        ld a,26
va6:    add a,a
        ld (d_pitch),a
        ;; the words
        ld a,(flap)
        add a,'0'
        ld (t_l3+11+5),a
        ld a,(gear)
        or a
        ld hl,w_up
        jr z,va7
        ld hl,w_dn
va7:    ld de,t_l3+11+12
        ld bc,4
        ldir
        ld hl,(dest_p)                  ; its code, the way there
        ld de,18
        add hl,de
        ld de,t_l0+11+3
        ld bc,4
        ldir
        ld a,(brg)
        ld b,a
        ld a,64
        sub b
        call degrees
        ld de,num_tmp
        call num5
        ld hl,num_tmp+2
        ld de,t_l0+11+10
        ld bc,3
        ldir
        ld hl,(dist16)                  ; km, with tenths: x 0.16
        ld de,10486
        call mulu
        ex de,hl
        ld de,num_tmp
        call num5
        ld hl,num_tmp+1
        ld de,t_l1+11+8
        ld bc,3
        ldir
        ld a,(num_tmp+4)
        ld (t_l1+11+12),a
        ld hl,(dist16)                  ; the height for a way down of 3 degrees: 2.751 feet a unit of 16 m, over it
        ld de,36060                     ; x 0.55, x 5
        call mulu
        ld h,d
        ld l,e
        add hl,hl
        add hl,hl
        add hl,de
        push hl
        ld hl,(dest_p)
        ld de,8
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld hl,13438
        call mulu
        pop hl
        add hl,de
        ld de,num_tmp
        call num5
        ld hl,num_tmp
        ld de,t_l2+11+7
        ld bc,5
        ldir
        ld a,(auto)
        or a
        ld hl,w_blank
        jr z,va8
        ld hl,w_auto
va8:    ld de,t_l4+11
        ld bc,9
        ldir
        ld a,(warp)
        add a,'0'
        ld (t_l5+11+6),a
        ld a,(paused)
        or a
        ld hl,w_time
        jr z,va9
        ld hl,w_pause
va9:    ld de,t_l5+11
        ld bc,5
        ldir
        ret
;; degrees: A (256 a turn) -> HL = 0 .. 359
degrees: ld l,a
        ld h,0
        ld a,180
        call mul16x8u
        add hl,hl                       ; / 128
        ld l,h
        ld h,0
        rl h
        ret

macro LINE y,ink,txt
@ls:    dw 158,VIEW_C+{y},{ink},&24
        db 1,SMALL,16,{txt}
mend
t_l0:   LINE 6,&FC,"TO YSSY   000^  "
t_l1:   LINE 20,&FC,"DIST    000.0 KM"
LINE_N  equ t_l1-t_l0
t_l2:   LINE 34,&B7,"3^ IS  00000 FT "
t_l3:   LINE 52,&DB,"FLAP 0 GEAR DOWN"
t_l4:   LINE 66,&9F,"                "
t_l5:   LINE 80,&9F,"TIME X1         "
w_up:   db "UP  "
w_dn:   db "DOWN"
w_auto: db "AUTOPILOT"
w_blank: db "BY HAND  "
w_time: db "TIME "
w_pause: db "PAUSE"

pn_back: dw 0,VIEW_C,256,212-VIEW_C,&24
pn_edge: dw 0,VIEW_C,256,1,&92

d_ang:  ds 6
d_num:  ds 12
d_pitch: db 0
;; each dial: its middle on the V9990's picture, on the CPC's screen (x, y), its mark
d_tab:  db 26,137, 40,24,  "KT  "
        db 78,137, 120,24, "    "
        db 130,137, 40,70, "FT  "
        db 26,186, 120,70, "%   "
        db 78,186, 40,116, "DEG "
        db 130,186, 120,116,"FPM "
;; dial_at: IX = dial A's place, (d_n) = A
dial_at: ld (d_n),a
        add a,a
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld ix,d_tab
        add ix,de
        ret
d_n:    db 0
;; d_get: A = this dial's angle
d_get:  ld hl,d_ang
d_g1:   ld a,(d_n)
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        ret
;; d_text: its number's letters: HL -> them, B = how many
d_text: ld hl,d_num
        call d_g1
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ld de,num_tmp
        call num5
        ld b,5
        ld hl,num_tmp
dt1:    ld a,(hl)
        cp '0'
        ret nz
        dec b
        jr z,dt2
        inc hl
        jr dt1
dt2:    inc b
        ret

;; ---------------------------------------------------------------- on the V9990
disc:   push hl                         ; HL = colour, A = radius
        ld e,a
        ld a,C_GFX_DISC
        call cmd
        ld l,(ix+0)
        ld h,0
        call op16
        ld l,(ix+1)
        call op16
        ld l,e
        call op16
        pop hl
        jp op16
;; point: angle A -> D = across, E = down from the middle, DIAL_R - 2 out
point:  ld l,a
        ld h,needle/256
        ld d,(hl)
        add a,64
        ld l,a
        xor a
        sub (hl)
        ld e,a
        ret
dial_v: ld a,(d_n)
        dec a
        jp z,horizon
        ld a,DIAL_R
        ld hl,0
        call disc
        call d_text                     ; the number first, the needle over it
        ld a,b
        ld (dv_t+10),a
        push hl
        ld c,a                          ; (3 dots a letter each way)
        add a,a
        add a,c
        ld c,a
        ld a,(ix+0)
        sub c
        ld (dv_t),a
        ld a,(ix+1)
        add a,4
        ld (dv_t+2),a
        ld a,C_GTEXT
        call cmd
        ld hl,dv_t
        ld e,11
        call opblk
        pop hl
        ld a,(dv_t+10)
        ld e,a
        call opblk
        ld a,(ix+0)                     ; its mark
        sub 9
        ld (dv_m),a
        ld a,(ix+1)
        sub 13
        ld (dv_m+2),a
        ld a,C_GTEXT
        call cmd
        ld hl,dv_m
        ld e,11
        call opblk
        push ix
        pop hl
        ld de,4
        add hl,de
        ld e,3
        call opblk
        call d_get
        call point
        ld a,(ix+0)
        ld (dv_l),a
        add a,d
        ld (dv_l+4),a
        ld a,(ix+1)
        ld (dv_l+2),a
        add a,e
        ld (dv_l+6),a
        ld a,C_GFX_LINE
        call cmd
        ld hl,dv_l
        ld e,10
        jp opblk
dv_l:   dw 0,0,0,0,&FC
dv_t:   dw 0,0,&FF,65535
        db 1,SMALL,0
dv_m:   dw 0,0,&B6,65535
        db 1,SMALL,3
;; horizon: the sky's disc, the ground's part of it as seven triangles, the aircraft's wings
horizon: ld a,C_VIEWPORT                ; (triangles stop at the view's edge: the whole picture now)
        call cmd
        ld hl,hz_vp
        ld e,8
        call opblk
        ld a,DIAL_R-1
        ld hl,&8B
        call disc
        ld a,(d_ang+1)                  ; its right end: a quarter turn from up, the bank, the pitch
        add a,64
        ld b,a
        ld a,(d_pitch)
        ld c,a                          ; (up: it goes down)
        add a,b
        ld (hz_a),a
        ld a,64                         ; an eighth of what is under it: (128 - 2 x pitch) / 8
        sub c
        srl a
        srl a
        ld (hz_s),a
        ld hl,hz_p                      ; nine points round it
        ld b,9
hz1:    push hl
        ld a,(hz_a)
        call point
        pop hl
        ld a,(ix+0)
        add a,d
        ld (hl),a
        inc hl
        ld a,(ix+1)
        add a,e
        ld (hl),a
        inc hl
        ld a,(hz_a)
        ld c,a
        ld a,(hz_s)
        add a,c
        ld (hz_a),a
        djnz hz1
        ld hl,hz_p+2
        ld b,7
hz2:    push bc
        push hl
        ld a,C_TRI_FLAT
        call cmd
        ld hl,(hz_p)
        call hz_pt
        pop hl
        push hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call hz_pt
        pop hl
        inc hl
        inc hl
        push hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call hz_pt
        ld hl,&4C
        call op16
        pop hl
        pop bc
        djnz hz2
        ld a,(ix+0)
        sub 12
        ld (hz_w),a
        add a,24
        ld (hz_w+4),a
        ld a,(ix+1)
        ld (hz_w+2),a
        ld (hz_w+6),a
        ld a,C_GFX_LINE
        call cmd
        ld hl,hz_w
        ld e,10
        jp opblk
hz_pt:  ld a,h                          ; L across, H down
        ld h,0
        push af
        call op16
        pop af
        ld l,a
        jp op16
hz_vp:  dw 0,0,256,212
hz_a:   db 0
hz_s:   db 0
hz_p:   ds 18
hz_w:   dw 0,0,0,0,&FC

;; the message, on the view
messages:
        ld a,(stall)
        or a
        jr z,ms1
        ld hl,ms_stall
        ld a,3
        call message
ms1:    ld a,(msg_t)
        or a
        ret z
        dec a
        ld (msg_t),a
        ld hl,(msg_p)
        ld a,(hl)
        push hl
        ld l,a                          ; its middle at 128
        add a,a
        add a,l
        ld l,a
        ld a,128
        sub l
        ld (t_msg),a
        ld (mb_blk),a
        neg
        add a,a
        ld (mb_blk+4),a
        ld a,0
        jr nz,ms2
        inc a
ms2:    ld (mb_blk+5),a
        ld hl,mb_blk
        call fill10
        ld a,C_GTEXT
        call cmd
        ld hl,t_msg
        ld e,10
        call opblk
        pop hl
        ld a,(hl)
        inc hl
        ld e,a
        call op
        jp opblk
fill10: ld a,C_GFX_FILL
        call cmd
        ld e,10
        jp opblk
mb_blk: dw 0,3,0,12,0
t_msg:  dw 0,5,&FC,65535
        db 1,SMALL

;; ---------------------------------------------------------------- on the CPC's screen, left of the chart
;; cpc_start: the canvas, its left half and the screen's as empty as each other
cpc_start:
        call canvas_setup
        ld hl,&C000
        ld c,8
cs1:    push hl
        ld b,25
cs2:    push bc
        push hl
        ld bc,39
        ld d,h
        ld e,l
        inc de
        ld (hl),0
        ldir
        pop hl
        ld de,80
        add hl,de
        pop bc
        djnz cs2
        pop hl
        ld de,2048
        add hl,de
        dec c
        jr nz,cs1
        ld a,255
        ld (cp_view),a
        ;; the canvas counts as shown (its list read and forgotten), so the chart stays
cs3:    call idle
        ld a,C_DIRTY
        call cmd
        ld a,2
        call op
        call idle
        ld bc,P_RES
cs4:    in h,(c)
        bit 6,h
        jr nz,cs5
        bit 7,h
        jr nz,cs6
cs5:    in a,(c)
        in a,(c)
        jr cs4
cs6:    bit 0,h
        jr z,cs3
        ret
;; cpc_show: the canvas's changes to the screen at &C000
cpc_show:
        ld a,&40
        ld (shown),a
        jp show_copy

;; cpc_panel: once a picture, the card idle: the dials' screen or the keys', then a part of it
cpc_panel:
        ld a,(view)
        or a
        ld a,1
        jr nz,cp1
        xor a
cp1:    ld hl,cp_view
        cp (hl)
        jr z,cp2
        ld (hl),a
        or a
        jp z,cpc_keys
        call cp_clear                   ; the dials' rings and marks
        ld a,5
cp3:    push af
        call dial_at
        call cp_ring
        pop af
        dec a
        jp p,cp3
        ld hl,cp_old
        ld b,24
cp4:    ld (hl),0
        inc hl
        djnz cp4
        jp cpc_show
cp2:    or a
        ret z
        ld a,(cp_n)                     ; one dial, or the words
        inc a
        cp 8
        jr c,cp5
        xor a
cp5:    ld (cp_n),a
        cp 6
        jr nc,cp_words
        call dial_at
        call dial_c
        jp cpc_show
cp_words: sub 6                         ; three lines of them
        ld b,3
        ld hl,t_l0
        ld e,142
        jr z,cw1
        ld hl,t_l3
        ld e,142+30
cw1:    ld a,e
        ld (cw_t+3),a
        push de
        push hl
        ld de,10
        add hl,de
        ex de,hl
        ld hl,cw_t
        push bc
        call ctext
        pop bc
        pop hl
        ld de,LINE_N
        add hl,de
        pop de
        ld a,e
        add a,10
        ld e,a
        djnz cw1
        jp cpc_show
cw_t:   db 1
        dw 12,0
        db 2,0,1,SMALL
cp_view: db 255
cp_n:   db 0

cp_clear:
        ld a,C_CPC_BOX
        call cmd
        ld hl,cc_b
        ld e,10
        jp opblk
cc_b:   db 1
        dw 0,0,160,200
        db 0
cpc_keys:
        call cp_clear
        ld hl,ck_list
        ld a,2
ck1:    ld (ck_t+3),a
        ld a,(hl)
        or a
        jp z,cpc_show
        push hl
        ex de,hl
        ld hl,ck_t
        call ctext
        pop hl
        ld e,(hl)
        ld d,0
        add hl,de
        inc hl
        ld a,(ck_t+3)
        add a,11
        jr ck1
ck_t:   db 1
        dw 4,0
        db 2,0,1,SMALL
macro KEYS txt
        db @ke-@ks
@ks:    db {txt}
@ke:
mend
ck_list:
        KEYS "       COAST FLYER ["
        KEYS " "
        KEYS "ARROWS OR JOYSTICK:"
        KEYS "     THE STICK"
        KEYS "     (DOWN: NOSE UP)"
        KEYS "Q A  POWER"
        KEYS "F    FLAPS"
        KEYS "G    THE GEAR"
        KEYS "B    THE BRAKES"
        KEYS "V    THE VIEW"
        KEYS "O    AUTOPILOT"
        KEYS "T    TIME X2 X4 X8"
        KEYS "N    NEXT PLACE"
        KEYS "P    PAUSE"
        KEYS "S    SOUND"
        KEYS "ESC  THE MENU"
        KEYS "TO LAND: FLY AT THE HEIGHT"
        KEYS "'3^ IS', FLAPS, GEAR DOWN"
        db 0

;; c_line: a line on the canvas from B,C to D,E in ink A
c_line: push af
        ld a,C_CPC_LINE
        call cmd_k
        ld a,1
        call op_k
        ld a,b
        call op_z
        ld a,c
        call op_z
        ld a,d
        call op_z
        ld a,e
        call op_z
        pop af
        jp op_k
op_z:   call op_k
        xor a
op_k:   push bc
        call op
        pop bc
        ret
cmd_k:  push bc
        call cmd
        pop bc
        ret
;; c_pt: angle A -> D, E the point there, x 1.1 when carry
c_pt:   push af
        call point
        pop af
        jr nc,cq1
        ld a,d
        sra a
        sra a
        sra a
        add a,d
        ld d,a
        ld a,e
        sra a
        sra a
        sra a
        add a,e
        ld e,a
cq1:    ld a,d
        add a,(ix+2)
        ld d,a
        ld a,e
        add a,(ix+3)
        ld e,a
        ret
cp_ring: xor a
        scf
        call c_pt
        ld a,16
cr1:    ld b,d
        ld c,e
        push af
        push bc
        scf
        call c_pt
        pop bc
        push de
        ld a,1
        call c_line
        pop de
        pop af
        add a,16
        jr nz,cr1
        ld b,d
        ld c,e
        xor a
        scf
        call c_pt
        ld a,1
        call c_line
cp_mark: ld a,(ix+2)                    ; its mark, under the top
        sub 9
        ld (cm_t+1),a
        ld a,(ix+3)
        sub 14
        ld (cm_t+3),a
        push ix
        pop hl
        ld de,4
        add hl,de
        ld de,cm_n+1
        ld bc,3
        ldir
        ld hl,cm_t
        ld de,cm_n
        jp ctext
cm_t:   db 1
        dw 0,0
        db 1,0,1,SMALL
cm_n:   db 3,"   "
;; dial_c: the last needle taken away, the number, the needle
dial_c: ld a,(d_n)
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld hl,cp_old
        add hl,de
        ld (dc_p),hl
        ld b,(hl)
        inc hl
        ld c,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld e,(hl)
        ld a,b
        or a
        ld a,0
        call nz,c_line
        ld a,(d_n)
        cp 1
        jp z,dc_h
        call cp_mark
        call d_text                     ; five letters, spaces before
        ld a,5
        sub b
        ld c,a
        push hl
        ld hl,dc_n+1
        ld b,5
dc1:    ld (hl),32
        inc hl
        djnz dc1
        ld hl,num_tmp
        ld de,dc_n+1
        ld bc,5
        ldir
        pop hl
        ld de,num_tmp                   ; the zeros before it: spaces
        ld bc,dc_n+1
dc2:    ld a,e
        cp l
        jr nz,dc3
        ld a,d
        cp h
        jr z,dc4
dc3:    ld a,32
        ld (bc),a
        inc bc
        inc de
        jr dc2
dc4:    ld a,(ix+2)
        sub 19
        ld (dc_t+1),a
        ld a,(ix+3)
        add a,2
        ld (dc_t+3),a
        ld hl,dc_t
        ld de,dc_n
        call ctext
        call d_get
        or a
        call c_pt
        ld b,(ix+2)
        ld c,(ix+3)
        jr dc5
dc_h:   ld a,(d_ang+1)                  ; the horizon: its two ends
        add a,64
        ld b,a
        ld a,(d_pitch)
        ld c,a
        add a,b
        push bc
        or a
        call c_pt
        pop bc
        push de
        ld a,b
        add a,128
        sub c
        or a
        call c_pt
        pop bc
        push bc
        push de
        ld a,(ix+2)                     ; the wings
        sub 10
        ld b,a
        add a,20
        ld d,a
        ld a,(ix+3)
        ld c,a
        ld e,a
        ld a,1
        call c_line
        pop de
        pop bc
dc5:    ld hl,(dc_p)
        ld (hl),b
        inc hl
        ld (hl),c
        inc hl
        ld (hl),d
        inc hl
        ld (hl),e
        ld a,3
        jp c_line
dc_p:   dw 0
dc_t:   db 1
        dw 0,0
        db 2,0,1,SMALL
dc_n:   db 5,"     "
cp_old: ds 24
