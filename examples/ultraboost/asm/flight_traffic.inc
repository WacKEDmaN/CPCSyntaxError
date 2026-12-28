;; flight_traffic.inc - COAST FLYER's other aircraft (flight.asm includes it)
;;
;; Six of them, always near you: one more than 22 km away comes back as another one, out of sight. Each does what
;; a real one does: it waits beside the runway until that is free, lines up, takes off, climbs, flies round the
;; circuit or to another place, comes in on a 3 degree slope, lands, leaves the runway and taxies back beside it.
;; One of them thinks each picture (its heading, speed and climb to have); all of them move each picture.

TR_N    equ 6
T_X     equ 0                           ; places: a fraction, then m x 256 in 4 bytes
T_Y     equ 5
T_Z     equ 10
T_HD    equ 15                          ; the heading: a fraction, then 65536 a turn (2 more not used)
T_VX    equ 20                          ; 1/65536 m each 1/300 s
T_VY    equ 22
T_VZ    equ 24
T_TR    equ 26                          ; the turn: 1/256 of the heading's unit each 1/300 s
T_SPD   equ 28                          ; as T_VX: 218 is 1 m/s
T_ST    equ 30                          ; what it does (S_..)
T_FL    equ 31                          ; its airfield
T_TY    equ 32                          ; 0 light, 1 transport, 2 jet
T_TM    equ 33                          ; a wait, 1/300 s
T_ROLL  equ 35
T_PIT   equ 36
T_ACC   equ 37                          ; the time since it thought
T_ALT   equ 39                          ; its cruise, m
T_SEE   equ 41                          ; in reach of the eye: then from you, 1/8 m
T_RX    equ 42
T_RY    equ 44
T_RZ    equ 46
T_LOW   equ 48                          ; under 80 m: a shadow; how far down it is, 1/8 m
T_SH    equ 49
T_CH    equ 51                          ; its dot on the chart: on, where
T_CHP   equ 52
T_G     equ 54                          ; its middle's height on its airfield, m x 256
T_SIZE  equ 56

S_HOLD  equ 0
S_ROLL  equ 1
S_CLIMB equ 2
S_WAY   equ 3
S_FINAL equ 4
S_STOP  equ 5
S_LEAVE equ 6
S_TAXI  equ 7
S_LINE  equ 8
S_CROSS equ 9
S_NEAR  equ 10                          ; on final, 2.5 km or less
SIDE    equ 60                          ; how far beside the runway they wait, m (each at its own place, 45 m apart)
BACK    equ 110                         ; and where they taxi back
GATE    equ 6000                        ; the final's start, m before the runway
M_TR    equ 5                           ; their models: body, wheels (3 + 3), propellers (2), shadows (3)

macro MS n
        dw {n}*218
mend

;; ---------------------------------------------------------------- the start of a flight
traffic_new:
        call ticks
        ld a,l
        or 1
        ld l,a
        ld (rnd_s),hl
        call tr_models
        ld hl,tr_all
        ld de,tr_all+1
        ld bc,TR_N*T_SIZE-1
        ld (hl),0
        ldir
        xor a
        ld (tr_i),a
        ld hl,300*60
        ld (tw_t),hl
        ld a,(m_from)                   ; those where you start
        ld b,a
        ld a,(m_start)
        cp 1
        ld a,b
        jr nz,tn1
        ld a,(m_to)
tn1:    ld (tn_f),a
        ld ix,tr_all
        ld hl,tn_list
        ld b,TR_N
tn2:    push bc
        ld a,(hl)
        inc hl
        ld (ix+T_TY),a
        ld a,(tn_f)
        ld (ix+T_FL),a
        ld a,(hl)
        inc hl
        push af
        ld e,(hl)                       ; along, across
        inc hl
        ld d,(hl)
        inc hl
        ld c,(hl)
        inc hl
        ld b,(hl)
        inc hl
        push hl
        ex de,hl
        ld d,b
        ld e,c
        call place
        pop hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        pop af
        push hl
        ex de,hl
        cp S_CROSS
        jr nz,tn3
        call sp_cross
        jr tn4
tn3:    call sp_as
tn4:    ld de,T_SIZE
        add ix,de
        pop hl
        pop bc
        djnz tn2
        ret
;; type, what it does, along the runway, to its left, m over it
tn_list: db 0,S_HOLD
        dw 15,SIDE,0
        db 1,S_FINAL
        dw -9500,0,480
        db 0,S_CLIMB
        dw 2300,0,120
        db 0,S_WAY
        dw 1500,1800,320
        db 2,S_CROSS
        dw 0,0,0
        db 1,S_CROSS
        dw 0,0,0
tn_f:   db 0

;; tr_models: the three kinds, each in other colours than yours
tr_models:
        ld hl,tm_list
tl1:    ld a,(hl)
        or a
        jr z,tl2
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        push af
        call rnd
        and 3
        jr nz,tl3
        inc a
tl3:    ld c,a                          ; which quarter of the texture: 1, 2, 3
        and 1
        rrca
        rrca
        ld (sm_uv),a
        ld a,c
        and 2
        rrca
        rrca
        rrca
        ld (sm_uv+1),a
        pop af
        ex de,hl
        call send_model
        pop hl
        jr tl1
tl2:    ld hl,0
        ld (sm_uv),hl
        ret
tm_list: db M_TR
        dw m_light
        db M_TR+1
        dw m_trans
        db M_TR+2
        dw m_jet
        db M_TR+3
        dw m_light_g
        db M_TR+4
        dw m_trans_g
        db M_TR+5
        dw m_jet_g
        db M_TR+6
        dw m_light_p0
        db M_TR+7
        dw m_trans_p0
        db M_TR+8
        dw m_light_s
        db M_TR+9
        dw m_trans_s
        db M_TR+10
        dw m_jet_s
        db 0
;; each kind: its size (1/8 m x 256), its middle over the ground (m x 256), how near is a hit (1/8 m),
;; faster (1/16 of T_SPD's unit), its speeds: off the ground, cruise, approach; its climb
tk_list:
tk_0:   dw m_light_unit,307, 48, 26
        MS 31
        MS 50
        MS 33
        MS 4
tk_1:   dw m_trans_unit,819, 130, 24
        MS 55
        MS 105
        MS 60
        MS 8
        dw m_jet_unit,410, 52, 46
        MS 66
        MS 120
        MS 68
        MS 14
TK_SIZE equ tk_1-tk_0

rnd:    push hl                         ; A = any number (HL kept)
        ld hl,(rnd_s)
        ld a,h
        rra
        ld a,l
        rra
        xor h
        ld h,a
        ld a,l
        rra
        ld a,h
        rra
        xor l
        ld l,a
        xor h
        ld h,a
        ld (rnd_s),hl
        pop hl
        ret
rnd_s:  dw 1

;; kind_ptr: HL -> its kind's numbers; kind_n: HL = the one A bytes on
kind_ptr:
        ld a,(ix+T_TY)
        ld hl,tk_list
        or a
        ret z
        ld de,TK_SIZE
        add hl,de
        dec a
        ret z
        add hl,de
        ret
kind_n: push af
        call kind_ptr
        pop af
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ret

;; ---------------------------------------------------------------- where on a runway
;; use_field: its airfield, for what follows; T_G
use_field:
        ld a,(ix+T_FL)
        call field_ptr
        ld (so_f),hl
        ld de,8
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (so_h),de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld (so_l),de
        ld hl,(so_h)
        call cos16
        ld (so_c),hl
        ld hl,(so_h)
        call sin16
        ld (so_n),hl
        ld a,2
        call kind_n
        pop de
        ex de,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,de
        ld (ix+T_G),l
        ld (ix+T_G+1),h
        ret
;; so_calc: a place, x at HL and y at DE (4 bytes each) -> so_s along the runway, so_o to its left, m;
;; carry: more than 16 km away
so_calc:
        push de
        ld de,(so_f)
        call so_d
        pop de
        ret c
        push hl
        ld hl,(so_f)
        inc hl
        inc hl
        inc hl
        inc hl
        ex de,hl
        call so_d
        pop de
        ret c
        ld (so_y),hl
        ld (so_x),de
        ex de,hl
        ld de,(so_c)
        call mulsin
        push hl
        ld hl,(so_y)
        ld de,(so_n)
        call mulsin
        pop de
        add hl,de
        ld (so_s),hl
        ld hl,(so_x)
        ld de,(so_n)
        call mulsin
        push hl
        ld hl,(so_y)
        ld de,(so_c)
        call mulsin
        pop de
        or a
        sbc hl,de
        ld (so_o),hl
        or a
        ret
so_d:   ld a,(de)
        ld c,a
        ld a,(hl)
        sub c
        inc hl
        inc de
        ld a,(de)
        ld c,a
        ld a,(hl)
        sbc a,c
        ld (so_t),a
        inc hl
        inc de
        ld a,(de)
        ld c,a
        ld a,(hl)
        sbc a,c
        ld (so_t+1),a
        inc hl
        inc de
        ld a,(de)
        ld c,a
        ld a,(hl)
        sbc a,c
        ld hl,(so_t)
        or a
        jr z,sod1
        inc a
        scf
        ret nz
        ld a,h
        cp &C0
        ret
sod1:   ld a,h
        cp &40
        ccf
        ret
so_f:   dw 0
so_h:   dw 0
so_l:   dw 0
so_c:   dw 0
so_n:   dw 0
so_x:   dw 0
so_y:   dw 0
so_s:   dw 0
so_o:   dw 0
so_t:   dw 0

;; place: put on its airfield's runway: HL m along, DE m to the left
place:  ld (so_s),hl
        ld (so_o),de
        call use_field
        push ix
        pop hl
        ld (pl_d),hl
        ld hl,(so_o)
        ld de,(so_n)
        call mulsin
        push hl
        ld hl,(so_s)
        ld de,(so_c)
        call mulsin
        pop de
        or a
        sbc hl,de
        ld de,(so_f)
        call pl_ax
        ld hl,(so_o)
        ld de,(so_c)
        call mulsin
        push hl
        ld hl,(so_s)
        ld de,(so_n)
        call mulsin
        pop de
        add hl,de
        push hl
        ld hl,(so_f)
        ld de,4
        add hl,de
        ex de,hl
        pop hl
;; pl_ax: the 5 bytes at pl_d = the 4 at DE + HL m
pl_ax:  ld a,h
        rla
        sbc a,a
        ld b,a
        ex de,hl
        ld c,(hl)
        inc hl
        ld a,(hl)
        add a,e
        ld e,a
        inc hl
        ld a,(hl)
        adc a,d
        ld d,a
        inc hl
        ld a,(hl)
        adc a,b
        ld b,a
        ld hl,(pl_d)
        ld (hl),0
        inc hl
        ld (hl),c
        inc hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld (hl),b
        inc hl
        ld (pl_d),hl
        ret
pl_d:   dw 0

;; sp_as: it does A from now, HL m over its runway (placed before)
sp_as:  ld (ix+T_ST),a
        ld c,(ix+T_G)
        ld b,(ix+T_G+1)
        ld (ix+T_Z),0
        ld (ix+T_Z+1),c
        ld a,b
        add a,l
        ld (ix+T_Z+2),a
        ld a,0
        adc a,h
        ld (ix+T_Z+3),a
        ld (ix+T_Z+4),0
        ld de,(so_h)
        ld a,(ix+T_ST)
        or a
        jr nz,sa_1
        ld (ix+T_SPD),a                 ; waiting: it looks at the runway
        ld (ix+T_SPD+1),a
        ld a,d
        sub 64
        ld d,a
        call hold_time
        jr sa_2
sa_1:   push af
        ld a,12                         ; (its approach speed)
        call kind_n
        ld (ix+T_SPD),l
        ld (ix+T_SPD+1),h
        pop af
        ld de,(so_h)
        cp S_WAY
        jr nz,sa_2
        ld a,d                          ; on the circuit's far side: the other way
        add a,128
        ld d,a
sa_2:   ld (ix+T_HD),0
        ld (ix+T_HD+1),e
        ld (ix+T_HD+2),d
new_alt: call rnd                       ; its cruise: 450 to 960 m over the airfield
        ld l,a
        ld h,0
        add hl,hl
        ld de,450
        add hl,de
        ld e,(ix+T_G+1)
        ld d,0
        add hl,de
        ld (ix+T_ALT),l
        ld (ix+T_ALT+1),h
        ret
hold_time:                              ; 4 to 30 s
        push de
        call rnd
        ld l,a
        ld h,0
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,1200
        add hl,de
        ld (ix+T_TM),l
        ld (ix+T_TM+1),h
        pop de
        ret

;; ---------------------------------------------------------------- one that is far away: another, near you
respawn:
        call chart_dot_off
        ld (ix+T_SEE),0
        call nearest                    ; (its airfield; HL how far, 16 m)
        ld de,900
        or a
        sbc hl,de
        jp nc,sp_cross
        ld a,b
        ld (ix+T_FL),a
        call rnd
        and 3
        jp z,sp_cross
        dec a
        jr z,rs_wait
        dec a
        jr z,rs_way
        ld hl,-9000                     ; on final, when no other is on it
        ld de,0
        call place
        ld c,S_FINAL
        call others
        jp c,sp_cross
        call near_you
        jp c,sp_cross
        ld hl,480
        ld a,S_FINAL
        jp sp_as
rs_way: ld hl,3000                      ; to the circuit, from the side
        ld de,7500
        call place
        call near_you
        jr c,sp_cross
        ld hl,500
        ld a,S_WAY
        jp sp_as
rs_wait: ld hl,15                       ; at the runway
        ld de,SIDE
        call place
        ld c,S_HOLD
        call others
        jr c,sp_cross
        call near_you
        jr c,sp_cross
        ld hl,0
        xor a
        jp sp_as
;; sp_cross: 8 km ahead of you, coming near
sp_cross:
        push ix
        pop hl
        ld (pl_d),hl
        call rnd                        ; from ahead, 45 degrees each side
        and 63
        sub 32
        ld hl,(psi+2)
        add a,h
        ld h,a
        ld (so_h),hl
        call cos16
        ld de,8000
        call mulsin
        ld de,px
        call pl_ax
        ld hl,(so_h)
        call sin16
        ld de,8000
        call mulsin
        ld de,py
        call pl_ax
        ld (ix+T_Z),0                   ; as high as you, or 500 m; and a little
        ld (ix+T_Z+1),0
        call rnd
        and 127
        ld e,a
        ld d,0
        ld hl,(pz+1)
        add hl,de
        ld de,500
        or a
        sbc hl,de
        jr nc,sc_1
        ld hl,0
sc_1:   add hl,de
        ld (ix+T_Z+2),l
        ld (ix+T_Z+3),h
        ld (ix+T_Z+4),0
        ld (ix+T_ALT),l
        ld (ix+T_ALT+1),h
        ld (ix+T_ST),S_CROSS
        call rnd
        and 31
        sub 16
        add a,128
        ld hl,(so_h)
        add a,h
        ld (ix+T_HD),0
        ld (ix+T_HD+1),l
        ld (ix+T_HD+2),a
        ld a,10
        call kind_n
        ld (ix+T_SPD),l
        ld (ix+T_SPD+1),h
        ld hl,300*100
        ld (ix+T_TM),l
        ld (ix+T_TM+1),h
        call rnd                        ; then to any airfield
        and 15
        ld (ix+T_FL),a
        ret
;; nearest: B = the airfield nearest you, HL its distance, 16 m (the longer of x and y)
nearest:
        ld hl,px
        call at16
        ld (nr_x),de
        ld hl,py
        call at16
        ld (nr_y),de
        ld hl,65535
        ld (nr_d),hl
        ld hl,fl_fields+14
        ld bc,0                         ; (C: this one)
nr1:    push hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ld hl,(nr_x)
        call absdiff
        ex (sp),hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld hl,(nr_y)
        call absdiff
        pop de
        or a
        sbc hl,de
        add hl,de
        jr nc,nr2
        ex de,hl
nr2:    ld de,(nr_d)
        or a
        sbc hl,de
        add hl,de
        jr nc,nr3
        ld (nr_d),hl
        ld b,c
nr3:    pop hl
        ld de,F_SIZE
        add hl,de
        inc c
        ld a,c
        cp FL_NFIELDS
        jr nz,nr1
        ld hl,(nr_d)
        ret
nr_x:   dw 0
nr_y:   dw 0
nr_d:   dw 0
absdiff: or a
        sbc hl,de
        bit 7,h
        ret z
        jp neghl
;; far_from: HL = how far it is from you, 16 m (the longer of x and y)
far_from:
        push ix
        pop hl
        inc hl
        call at16
        push de
        ld hl,px
        call at16
        pop hl
        call absdiff
        push hl
        push ix
        pop hl
        ld de,T_Y+1
        add hl,de
        call at16
        push de
        ld hl,py
        call at16
        pop hl
        call absdiff
        pop de
        or a
        sbc hl,de
        add hl,de
        ret nc
        ex de,hl
        ret
near_you: call far_from                 ; carry: under 5 km
        ld de,312
        or a
        sbc hl,de
        ret
;; others: carry when another at its airfield does C (S_FINAL: near its end too)
others: ld a,TR_N
        ld hl,tr_all+T_ST
ot1:    push af
        push hl
        push ix
        pop de
        or a
        sbc hl,de
        ld de,T_ST
        or a
        sbc hl,de
        pop hl
        jr z,ot2                        ; (itself)
        ld a,(hl)
        cp c
        jr nz,ot2
        inc hl
        ld a,(hl)
        dec hl
        cp (ix+T_FL)
        jr nz,ot2
        pop af
        scf
        ret
ot2:    ld de,T_SIZE
        add hl,de
        pop af
        dec a
        jr nz,ot1
        or a
        ret
;; busy: carry when an other is on the runway
busy:   ld c,S_ROLL
        call others
        ret c
        ld c,S_LINE
        call others
        ret c
        ld c,S_STOP
        call others
        ret c
        ld c,S_LEAVE
        jp others

;; ---------------------------------------------------------------- each picture: all move
traffic_move:
        ld a,(warp)
        ld b,a
        ld a,(dt)
        ld c,a
        xor a
tv1:    add a,c
        djnz tv1
        ld (tr_tka),a
        ld a,(warp)                     ; on the ground: no more than twice the time (steering needs thinking)
        cp 2
        ld a,c
        jr c,tv3
        add a,a
tv3:    ld (tr_tkg),a
        ld hl,65535
        ld (tr_nd),hl
        ld ix,tr_all
        ld b,TR_N
tv2:    push bc
        call on_wheels
        ld a,(tr_tka)
        jr nc,tv4
        ld a,(tr_tkg)
tv4:    ld (tr_tk),a
        ld l,a
        ld h,0
        ld e,(ix+T_ACC)
        ld d,(ix+T_ACC+1)
        add hl,de
        ld (ix+T_ACC),l
        ld (ix+T_ACC+1),h
        push ix
        pop de
        ld l,(ix+T_VX)
        ld h,(ix+T_VX+1)
        ld a,h
        or l
        call nz,adv
        ld l,(ix+T_VY)
        ld h,(ix+T_VY+1)
        ld bc,T_Y
        call adv_at
        ld l,(ix+T_VZ)
        ld h,(ix+T_VZ+1)
        ld bc,T_Z
        call adv_at
        ld l,(ix+T_TR)
        ld h,(ix+T_TR+1)
        ld bc,T_HD
        call adv_at
        call tr_rel
        ld de,T_SIZE
        add ix,de
        pop bc
        djnz tv2
        ret
adv_at: ld a,h                          ; (nothing to add: at once)
        or l
        ret z
        push hl
        push ix
        pop hl
        add hl,bc
        ex de,hl
        pop hl
;; adv: the 5 bytes at DE + HL x the time
adv:    push de
        bit 7,h
        push af
        call nz,neghl
        ld a,(tr_tk)
        call mul16x8u
        ld c,a
        pop af
        jr z,ad1
        xor a
        sub l
        ld l,a
        ld a,0
        sbc a,h
        ld h,a
        ld a,0
        sbc a,c
        ld c,a
ad1:    ld a,c
        rla
        sbc a,a
        ld b,a
        ex de,hl
        pop hl
        ld a,(hl)
        add a,e
        ld (hl),a
        inc hl
        ld a,(hl)
        adc a,d
        ld (hl),a
        inc hl
        ld a,(hl)
        adc a,c
        ld (hl),a
        inc hl
        ld a,(hl)
        adc a,b
        ld (hl),a
        inc hl
        ld a,(hl)
        adc a,b
        ld (hl),a
        ret
;; on_wheels: carry when it taxies or waits
on_wheels: ld a,(ix+T_ST)
        or a
        scf
        ret z
        cp S_LEAVE
        ccf
        ret nc
        cp S_LINE+1
        ret
tr_tk:  db 0
tr_tka: db 0
tr_tkg: db 0
tr_wp:  db 1                            ; servo's: 1, 2 or 4
tr_nd:  dw 0                            ; the nearest: how far, 1/8 m; which
tr_np:  dw 0

;; tr_rel: where it is from you; a hit
tr_rel: ld (ix+T_SEE),0
        push ix
        pop hl
        inc hl
        ld de,px
        call rel1
        ret c
        ld (ix+T_RX),l
        ld (ix+T_RX+1),h
        push ix
        pop hl
        ld de,T_Y+1
        add hl,de
        ld de,py
        call rel1
        ret c
        ld (ix+T_RY),l
        ld (ix+T_RY+1),h
        push ix
        pop hl
        ld de,T_Z+1
        add hl,de
        ld de,pz
        call rel1
        ret c
        ld (ix+T_RZ),l
        ld (ix+T_RZ+1),h
        ld (ix+T_SEE),1
        ;; how far: the longest of the three
        call absl
        push hl
        ld l,(ix+T_RY)
        ld h,(ix+T_RY+1)
        call absl
        push hl
        ld l,(ix+T_RX)
        ld h,(ix+T_RX+1)
        call absl
        pop de
        call max
        ex de,hl
        ld hl,(tr_nd)
        or a
        sbc hl,de
        jr c,rl1
        ld (tr_nd),de
        ld (tr_np),ix
rl1:    pop bc                          ; (BC: up or down)
        ld a,d
        or a
        ret nz
        ld a,b
        or a
        ret nz
        push de
        ld a,4
        call kind_n
        pop de
        or a
        sbc hl,de
        ret c
        ld a,c                          ; 4 m up or down
        cp 32
        ret nc
        ld a,(crashed)
        or a
        ret nz
        ld hl,ms_air
        call crash
        jp respawn
absl:   bit 7,h
        ret z
        jp neghl
min:    or a
        sbc hl,de
        add hl,de
        ret c
        ex de,hl
        ret
max:    or a
        sbc hl,de
        add hl,de
        ret nc
        ex de,hl
        ret
;; rel1: HL = the 4 bytes at HL less those at DE, / 32; carry: 4 km or more
rel1:   ld a,(de)
        ld c,a
        ld a,(hl)
        sub c
        ld (so_t),a
        inc hl
        inc de
        ld a,(de)
        ld c,a
        ld a,(hl)
        sbc a,c
        ld (so_t+1),a
        inc hl
        inc de
        ld a,(de)
        ld c,a
        ld a,(hl)
        sbc a,c
        ld b,a
        inc hl
        inc de
        ld a,(de)
        ld c,a
        ld a,(hl)
        sbc a,c
        ld c,b                          ; A C (so_t)
        ld hl,(so_t)
        or a
        jr z,re1
        inc a
        scf
        ret nz
        ld a,c
        cp &F1
        ret c
        jr re2
re1:    ld a,c
        cp 15
        ccf
        ret c
re2:    ld b,5
re3:    sra c
        rr h
        rr l
        djnz re3
        or a
        ret

;; ---------------------------------------------------------------- the picture (the places from you, in 1/8 m)
traffic_draw:
        ld ix,tr_all
        ld b,TR_N
td1:    push bc
        ld a,(ix+T_SEE)
        or a
        call nz,td_one
        ld de,T_SIZE
        add ix,de
        pop bc
        djnz td1
        ret
td_one: xor a
        ld (tb_far),a
        call kind_ptr
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld (tb_sc),de
        ld a,(ix+T_LOW)                 ; in the air, over 500 m away: drawn larger (x 4 at 3.5 km), or it is a dot
        or a
        jr nz,td7
        push de
        ld l,(ix+T_RY)
        ld h,(ix+T_RY+1)
        call absl
        push hl
        ld l,(ix+T_RX)
        ld h,(ix+T_RX+1)
        call absl
        pop de
        call max
        ld de,4000
        or a
        sbc hl,de
        pop de
        jr c,td7
        add hl,hl
        push de
        call mulu                       ; + its size x the way / 1000 m
        ld a,d
        or a
        rl h
        rl e
        rl d
        rl h
        rl e
        rl d
        pop hl
        add hl,de
        ld (tb_sc),hl
        ld a,1
        ld (tb_far),a
td7:    push ix
        pop hl
        ld de,T_RX
        add hl,de
        ld de,tb_id+1
        ld bc,6
        ldir
        ld a,(ix+T_HD+2)
        ld (tb_a),a
        ld a,(ix+T_LOW)
        or a
        jr z,td2
        xor a                           ; its shadow
        ld (tb_a+1),a
        ld (tb_a+2),a
        ld l,(ix+T_RZ)
        ld h,(ix+T_RZ+1)
        push hl
        ld e,(ix+T_SH)
        ld d,(ix+T_SH+1)
        or a
        sbc hl,de
        ld (tb_id+5),hl
        ld a,M_TR+8
        call td_m
        pop hl
        ld (tb_id+5),hl
td2:    ld a,(tb_far)
        or a
        call nz,td_wing
        ld a,(ix+T_PIT)
        ld (tb_a+1),a
        ld a,(ix+T_ROLL)
        ld (tb_a+2),a
        ld a,M_TR
        call td_m
        ld a,(ix+T_ST)                  ; the wheels: not on the way (the light one's: always)
        cp S_WAY
        jr z,td3
        cp S_CROSS
        jr nz,td4
td3:    ld a,(ix+T_TY)
        or a
        jr nz,td5
td4:    ld a,M_TR+3
        call td_m
td5:    ld a,(ix+T_TY)
        cp 2
        ret z
        or a                            ; (the light one's propeller: a quarter round each picture)
        jr nz,td6
        ld a,(ch_t)
        and 1
        rrca
        rrca
        ld hl,tb_a+2
        add a,(hl)
        ld (hl),a
td6:    ld a,M_TR+6
td_m:   add a,(ix+T_TY)
        ld (tb_id),a
        ld a,C_W_MODEL
        call cmd
        ld hl,tb_id
        ld e,13
        jp opblk
;; td_wing: a far one's wings are thin: a line from tip to tip, so that it is seen from ahead too
td_wing:
        ld a,(ix+T_HD+2)                ; the left tip: from its middle, half its size
        ld h,a
        ld l,(ix+T_HD+1)
        push hl
        call sin16
        call neghl
        ld bc,T_RX
        ld de,tl_x
        call tw_ax
        pop hl
        call cos16
        ld bc,T_RY
        ld de,tl_x+2
        call tw_ax
        ld h,(ix+T_ROLL)
        ld l,0
        call sin16
        ld bc,T_RZ
        ld de,tl_x+4
        call tw_ax
        ld a,C_W_LINES
        call cmd
        ld hl,tl_n
        ld e,14
        jp opblk
tw_ax:  push de                         ; one axis: the middle at IX + BC, HL a sine -> the two ends at DE, + 6
        push ix
        pop de
        ex de,hl
        add hl,bc
        push hl
        ld hl,(tb_sc)
        srl h
        rr l
        call mulsin
        ex de,hl                        ; DE: the half
        pop hl
        ld c,(hl)
        inc hl
        ld b,(hl)
        ld h,b
        ld l,c
        add hl,de
        ex (sp),hl
        pop bc                          ; BC: one end; HL: where
        ld (hl),c
        inc hl
        ld (hl),b
        inc hl
        inc hl
        inc hl
        inc hl
        inc hl
        push hl
        ld h,b                          ; the other: 2 x the half less
        ld l,c
        or a
        sbc hl,de
        or a
        sbc hl,de
        ex de,hl
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        ret
tl_n:   db 1
tl_x:   dw 0,0,0, 0,0,0
        db &49
tb_far: db 0
tb_id:  db 0
        dw 0,0,0
tb_a:   db 0,0,0
tb_sc:  dw 0
        db 2

;; ---------------------------------------------------------------- once a picture, the card idle: the next one thinks
traffic_think:
        ld a,(warp)
        cp 4
        call nc,tt_next                 ; (time x 4, x 8: two of them)
tt_next: ld a,(tr_i)
        inc a
        cp TR_N
        jr c,tt1
        xor a
tt1:    ld (tr_i),a
        ld ix,tr_all
        ld de,T_SIZE
        or a
        jr z,tt2
        ld b,a
tt3:    add ix,de
        djnz tt3
tt2:    ld l,(ix+T_ACC)
        ld h,(ix+T_ACC+1)
        ld (tr_dt),hl
        ld a,(warp)
        cp 4
        jr c,tt4
        srl a
tt4:    ld (tr_wp),a
        call on_wheels
        jr nc,tt5
        ld a,(tr_wp)
        cp 2
        jr c,tt5
        ld a,2
        ld (tr_wp),a
tt5:    ld (ix+T_ACC),0
        ld (ix+T_ACC+1),0
        call far_from
        ld (tr_far),hl
        ld de,1400
        or a
        sbc hl,de
        jp nc,respawn
        call use_field
        push ix
        pop hl
        inc hl
        push hl
        ld de,5
        add hl,de
        ex de,hl
        pop hl
        call so_calc
        ld a,0
        rla
        ld (tr_out),a                   ; 1: too far for so_s, so_o
        ;; its height over the runway, m x 256 in 24 bits
        ld l,(ix+T_Z+1)
        ld h,(ix+T_Z+2)
        ld a,(ix+T_Z+3)
        ld e,(ix+T_G)
        ld d,(ix+T_G+1)
        or a
        sbc hl,de
        sbc a,0
        ld (tr_h),hl
        ld (tr_h+2),a
        call tt_state
        call tt_low
        ;; the way it goes now
        ld l,(ix+T_HD+1)
        ld h,(ix+T_HD+2)
        push hl
        call cos16
        ld e,(ix+T_SPD)
        ld d,(ix+T_SPD+1)
        call mulsin
        ld (ix+T_VX),l
        ld (ix+T_VX+1),h
        pop hl
        call sin16
        ld e,(ix+T_SPD)
        ld d,(ix+T_SPD+1)
        call mulsin
        ld (ix+T_VY),l
        ld (ix+T_VY+1),h
        call tr_bank
        call tr_warn
        jp chart_dot
tr_i:   db 0
tr_dt:  dw 0
tr_far: dw 0
tr_out: db 0
tr_h:   ds 3
;; the shadow, under 80 m
tt_low: ld (ix+T_LOW),0
        ld a,(tr_h+2)
        or a
        ret nz
        ld hl,(tr_h)
        ld a,h
        cp 80
        ret nc
        ld a,2                          ; its middle, and what it is over the runway, / 32
        push hl
        call kind_n
        pop de
        add hl,de
        ld b,5
        call asr
        dec hl
        ld (ix+T_SH),l
        ld (ix+T_SH+1),h
        ld (ix+T_LOW),1
        ret
;; the bank: with the turn, a little at a time; level on the ground
tr_bank:
        ld a,(ix+T_ST)
        cp S_CLIMB
        jr z,tb1
        cp S_WAY
        jr z,tb1
        cp S_FINAL
        jr z,tb1
        cp S_NEAR
        jr z,tb1
        cp S_CROSS
        jr z,tb1
        ld (ix+T_ROLL),0
        ret
tb1:    ld l,(ix+T_TR)
        ld h,(ix+T_TR+1)
        ld b,5
        call asr
        ld a,l
        neg
        sub (ix+T_ROLL)
        cp 128
        jr nc,tb2
        cp 4
        jr c,tb3
        ld a,4
        jr tb3
tb2:    cp 252
        jr nc,tb3
        ld a,252
tb3:    add a,(ix+T_ROLL)
        ld (ix+T_ROLL),a
        ret

;; steer: to the heading HL, DE the fastest turn
steer:  push de
        ld e,(ix+T_HD+1)
        ld d,(ix+T_HD+2)
        or a
        sbc hl,de
        pop de
        call servo
        ld (ix+T_TR),l
        ld (ix+T_TR+1),h
        ret
;; servo: HL slower with the time's speed, within DE
servo:  ld a,(tr_wp)
svo1:    srl a
        jp z,clip
        sra h
        rr l
        jr svo1
;; law: HL m to the side (within DE) x 2 ^ B: how much to turn to come back
law:    push bc
        call clip
        pop bc
law1:   add hl,hl
        djnz law1
        ret
;; along the runway in the air; on it; at the pace of taxiing, DE m to its left (HL: the heading then)
fly_line: ld hl,(so_o)
        ld de,512
        ld b,4
        call law
        ex de,hl
        ld hl,(so_h)
        or a
        sbc hl,de
        ld de,466                       ; 3 degrees a second
        jr steer
roll_line: ld hl,(so_o)
        ld de,128
        ld b,5
        call law
        ex de,hl
        ld hl,(so_h)
        or a
        sbc hl,de
        ld de,1500
        jr steer
taxi_line: ld hl,(so_o)
        or a
        sbc hl,de
        ld de,32
        ld b,9
        call law
        ex de,hl
        ld hl,(so_h)
        or a
        sbc hl,de
        ld de,4600
        jr steer

;; speed: to HL, its kind's push (x 2 when slowing down)
speed:  push hl
        ld a,6
        call kind_n
        ld de,(tr_dt)
        call mulu
        ld b,4
spd1:   srl e
        rr h
        rr l
        djnz spd1
        ex de,hl                        ; DE: this much
        pop hl
        ld c,(ix+T_SPD)
        ld b,(ix+T_SPD+1)
        or a
        sbc hl,bc
        jr c,spd2
        call min                        ; faster
        jr spd4
spd2:   call neghl                      ; slower
        sla e
        rl d
        call min
        call neghl
spd4:   add hl,bc
        ld (ix+T_SPD),l
        ld (ix+T_SPD+1),h
        ret
;; height: to A HL (m x 256, 24 bits), DE the fastest
height: push de
        ld e,(ix+T_Z+1)
        ld d,(ix+T_Z+2)
        or a
        sbc hl,de
        sbc a,(ix+T_Z+3)
        ld b,a
        rla                             ; more than 16 bits: the most
        ld a,b
        jr c,hg1
        or a
        jr nz,hg2
        bit 7,h
        jr z,hg3
hg2:    ld hl,32000
        jr hg3
hg1:    inc a
        jr nz,hg4
        bit 7,h
        jr nz,hg3
hg4:    ld hl,-32000
hg3:    pop de
        call servo
        ld (ix+T_VZ),l
        ld (ix+T_VZ+1),h
        ret
climb_most: ld a,14
        call kind_n
        ex de,hl
        ret

;; ---------------------------------------------------------------- what each does
tt_state:
        ld a,(ix+T_ST)
        add a,a
        ld l,a
        ld h,0
        ld de,ts_t
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        jp (hl)
ts_t:   dw ts_hold,ts_roll,ts_climb,ts_way,ts_final,ts_stop,ts_leave,ts_taxi,ts_line,ts_cross,ts_final

ts_hold:                                ; it waits, its nose to the runway
        ld hl,0
        ld (ix+T_VZ),l
        ld (ix+T_VZ+1),l
        ld (ix+T_PIT),l
        ld de,(so_o)                    ; (in from the taxiway: slowly to its place)
        ld hl,SIDE+2
        or a
        sbc hl,de
        bit 7,h
        ld hl,0
        jr z,th0
        ld hl,5*218
th0:    call speed
        ld hl,(so_h)
        ld de,-16384
        add hl,de
        ld de,4600
        call steer
        ld l,(ix+T_TM)
        ld h,(ix+T_TM+1)
        ld de,(tr_dt)
        or a
        sbc hl,de
        jr nc,th1
        ld hl,0
th1:    ld (ix+T_TM),l
        ld (ix+T_TM+1),h
        ld a,h
        or l
        ret nz
        ld hl,(so_o)
        ld de,-(SIDE+3)
        add hl,de
        bit 7,h
        ret z
        call busy
        ret c
        ld c,S_NEAR                     ; one is coming in: that one first
        call others
        jp c,hold_time
        call you_there
        ret c
        ld (ix+T_ST),S_LINE
        ld a,0
        jp radio
ts_line:                                ; on to the runway
        ld hl,(so_s)                    ; (not straight on it after 900 m: round again)
        ld de,-900
        add hl,de
        bit 7,h
        jr nz,tn_1
        ld (ix+T_ST),S_LEAVE
        ret
tn_1:
        ld hl,6*218
        call speed
        ld de,0
        call taxi_line
        ld hl,(so_o)
        call absl
        ld de,3
        sbc hl,de
        ret nc
        ld l,(ix+T_HD+1)
        ld h,(ix+T_HD+2)
        ld de,(so_h)
        or a
        sbc hl,de
        call absl
        ld a,h
        cp 6
        ret nc
        ld (ix+T_ST),S_ROLL
        ld a,1
        jp radio
ts_roll:
        call roll_line
        ld a,10
        call kind_n
        call speed
        ld a,8
        call kind_n
        ex de,hl
        ld l,(ix+T_SPD)
        ld h,(ix+T_SPD+1)
        or a
        sbc hl,de
        ret c
        ld (ix+T_ST),S_CLIMB
        ret
ts_climb:
        ld (ix+T_PIT),6
        ld a,10
        call kind_n
        call speed
        call fly_line
        call climb_most
        ld a,(ix+T_ALT+1)
        ld h,(ix+T_ALT)
        ld l,0
        call height
        ld a,(tr_h+2)                   ; 200 m up and past the end: on its way
        or a
        jr nz,tcl1
        ld a,(tr_h+1)
        cp 200
        ret c
tcl1:    ld hl,(so_s)
        bit 7,h
        ret nz
        ld de,(so_l)
        or a
        sbc hl,de
        ret c
        ld (ix+T_ST),S_WAY
        call rnd                        ; round again, or to another place
        cp 150
        ret c
        and 15
        ld (ix+T_FL),a
        ret
ts_cross:                               ; straight on for a time
        ld (ix+T_TR),0
        ld (ix+T_TR+1),0
        ld (ix+T_VZ),0
        ld (ix+T_VZ+1),0
        ld (ix+T_PIT),0
        ld l,(ix+T_TM)
        ld h,(ix+T_TM+1)
        ld de,(tr_dt)
        or a
        sbc hl,de
        ld (ix+T_TM),l
        ld (ix+T_TM+1),h
        ret nc
        ld (ix+T_ST),S_WAY
        ret
ts_way: ld (ix+T_PIT),0
        ld a,(tr_out)
        or a
        jr z,tw1
        ;; far: straight to the airfield
        ld a,10
        call kind_n
        call speed
        ld hl,(so_f)
        call at16
        push de
        push ix
        pop hl
        inc hl
        call at16
        pop hl
        or a
        sbc hl,de
        push hl
        ld hl,(so_f)
        ld de,4
        add hl,de
        call at16
        push de
        push ix
        pop hl
        ld de,T_Y+1
        add hl,de
        call at16
        pop hl
        or a
        sbc hl,de
        pop de
        call bearing
        ld h,a
        ld l,0
        jp tw_go
        ;; near: beside the runway to the final's start
tw1:    ld hl,(so_s)
        ld de,GATE
        add hl,de
        ld de,1000
        or a
        sbc hl,de
        ld hl,0                         ; (to the left, there)
        ld de,GATE
        jp m,tw2
        ld hl,1800
        ld de,GATE+600
tw2:    push hl
        ld hl,(so_s)
        add hl,de
        call neghl
        ld (tw_x),hl
        pop hl
        ld de,(so_o)
        or a
        sbc hl,de
        ld (tw_y),hl
        ;; there: in
        ld hl,(so_s)
        ld de,GATE
        add hl,de
        call absl
        ld de,1300
        or a
        sbc hl,de
        jr nc,tw3
        ld hl,(so_o)
        call absl
        ld de,1300
        or a
        sbc hl,de
        jr nc,tw3
        ld (ix+T_ST),S_FINAL
        ld a,2
        call radio
tw3:    ld hl,(tw_x)                    ; slower near it
        call absl
        ld de,4000
        or a
        sbc hl,de
        ld a,12
        jr c,tw4
        ld a,10
tw4:    call kind_n
        call speed
        ld hl,(tw_y)
        ld de,(tw_x)
        call bearing
        ld h,a
        ld l,0
        ld de,(so_h)
        add hl,de
tw_go:  ld de,466
        call steer
        call climb_most
        ld a,(tr_out)
        or a
        jr nz,tw5
        ld hl,(tw_x)
        call absl
        ld bc,4500
        or a
        sbc hl,bc
        jr nc,tw5
        ld l,(ix+T_G)                   ; near: 320 m over it
        ld h,(ix+T_G+1)
        ld bc,320*256-65536
        ld a,1
        add hl,bc
        adc a,0
        jp height
tw5:    ld a,(ix+T_ALT+1)
        ld h,(ix+T_ALT)
        ld l,0
        jp height
tw_x:   dw 0
tw_y:   dw 0
;; bearing: A = the way to HL up, DE across (256 a turn)
bearing: push de
        ld a,C_ATAN2
        call cmd
        call op16
        pop hl
        call op16
        jp res8

ts_final:
        ld (ix+T_PIT),1
        ld hl,(so_s)
        ld de,2500
        add hl,de
        bit 7,h
        jr nz,tf0
        ld (ix+T_ST),S_NEAR
tf0:    ld a,12
        call kind_n
        call speed
        call fly_line
        ld a,(tr_out)
        or a
        ret nz
        ld hl,150                       ; the slope: 13 / 256 of the way to 150 m along it
        ld de,(so_s)
        or a
        sbc hl,de
        ld de,13
        call muls
        ld c,(ix+T_G)
        ld b,(ix+T_G+1)
        add hl,bc
        ld a,e
        adc a,0
        push af
        push hl
        ld de,1100                      ; 5 m/s; the last 6 m: 1.2
        ld a,(tr_h+2)
        or a
        jr nz,tf1
        ld a,(tr_h+1)
        cp 6
        jr nc,tf1
        ld de,262
tf1:    pop hl
        pop af
        call height
        ;; down?
        ld a,(tr_h+2)
        rla
        jr c,tf_dn
        ld a,(tr_h+2)
        or a
        jr nz,tf2
        ld a,(tr_h+1)
        or a
        jr z,tf_dn
tf2:    ld hl,(so_s)                    ; 700 m before it: is it free?
        ld de,700
        add hl,de
        ret nc
        bit 7,h
        ret nz
        ld a,(tr_h+1)
        cp 8
        ret c
        ld hl,(so_o)
        call absl
        ld de,40
        or a
        sbc hl,de
        jr nc,tf_up
        call busy
        jr c,tf_up
        call you_on
        ret nc
tf_up:  ld (ix+T_ST),S_CLIMB
        ld a,3
        jp radio
tf_dn:  call on_ground
        ld (ix+T_ST),S_STOP
        ld a,4
        jp radio
on_ground: ld (ix+T_VZ),0
        ld (ix+T_VZ+1),0
        ld (ix+T_PIT),0
        ld a,(ix+T_G)
        ld (ix+T_Z+1),a
        ld a,(ix+T_G+1)
        ld (ix+T_Z+2),a
        ld (ix+T_Z+3),0
        ld (ix+T_Z+4),0
        ld hl,0
        ld (tr_h),hl
        ld a,l
        ld (tr_h+2),a
        ret
ts_stop:
        call roll_line
        ld hl,9*218
        call speed
        ld a,(ix+T_SPD+1)
        cp 10                           ; (12 m/s)
        ret nc
        ld (ix+T_ST),S_LEAVE
        ret
ts_leave:                               ; off it, to the left
        ld hl,9*218
        call speed
        ld de,BACK
        call taxi_line
        ld hl,(so_o)
        ld de,BACK-12
        or a
        sbc hl,de
        ret m
        ld (ix+T_ST),S_TAXI
        ret
ts_taxi:                                ; back beside it
        ld hl,16*218
        call speed
        ld hl,(so_o)
        ld de,BACK
        or a
        sbc hl,de
        ld de,32
        ld b,8
        call law
        ld de,(so_h)
        add hl,de
        ld a,h
        add a,128
        ld h,a
        ld de,4600
        call steer
        ld a,(tr_i)                     ; its place: 45 m each
        ld hl,35
        ld de,45
        or a
        jr z,tx2
        ld b,a
tx1:    add hl,de
        djnz tx1
tx2:    ld de,(so_s)
        or a
        sbc hl,de
        bit 7,h
        ret nz
        ld (ix+T_ST),S_HOLD
        call new_alt
        jp hold_time

;; you_there: carry when you use its runway or come in to it; you_on: when you stand on it
you_there: ld a,(ongnd)
        or a
        jp nz,you_on
        call you_so
        ccf
        ret nc
        call absl
        ld de,300
        sbc hl,de
        ret nc
        ld hl,(so_s)                    ; from 4 km before it to its end
        ld de,4000
        add hl,de
        bit 7,h
        jr nz,yt_no
        ld de,(so_l)
        or a
        sbc hl,de
        ld de,4000
        sbc hl,de
        bit 7,h
        jr z,yt_no
        ld hl,(pz+1)                    ; under 300 m
        ld e,(ix+T_G+1)
        ld d,0
        or a
        sbc hl,de
        ld de,300
        sbc hl,de
        bit 7,h
        jr z,yt_no
        scf
        ret
yt_no:  or a
        ret
you_on: ld a,(ongnd)
        or a
        ret z
        call you_so
        ccf
        ret nc
        call absl
        ld de,35
        sbc hl,de
        ret
you_so: ld hl,px                        ; -> HL so_o
        ld de,py
        call so_calc
        ld hl,(so_o)
        ret

;; ---------------------------------------------------------------- what they say, when you are near
;; radio: A = what (rd_t), and who
radio:  ld c,a
        ld hl,(tr_far)
        ld de,560                       ; 9 km
        or a
        sbc hl,de
        ret nc
        ld a,(msg_t)
        or a
        ret nz
        ld b,c
        ld hl,rd_t
        call nth
        push hl
        ld a,(tr_i)
        ld b,a
        ld hl,rd_who
        call nth
        ld de,rd_b+1
        call rd_put
        pop hl
        call rd_put
rd_say: ld hl,rd_b+1                    ; how long
        ex de,hl
        or a
        sbc hl,de
        ld a,l
        ld hl,rd_b
        ld (hl),a
        ld a,90
        jp message
rd_put: ld c,(hl)
        inc hl
        ld b,0
        ldir
        ret
nth:    inc b                           ; HL -> the B-th of the texts at HL
nt1:    dec b
        ret z
        ld e,(hl)
        ld d,0
        inc hl
        add hl,de
        jr nt1
rd_t:   MSG ": LINING UP"
        MSG ": TAKING OFF"
        MSG ": ON FINAL"
        MSG ": GOING AROUND"
        MSG ": DOWN, LEAVING THE RUNWAY"
rd_who: MSG "MAGPIE 7"
        MSG "PELICAN 40"
        MSG "GALAH 2"
        MSG "WOMBAT 9"
        MSG "DINGO 5"
        MSG "KOOKA 31"
ms_air: MSG "YOU HIT ANOTHER AIRCRAFT"
tw_1:   MSG "TRAFFIC AT "
tw_2:   MSG " O'CLOCK, HIGH"
        MSG " O'CLOCK, LOW"
        MSG " O'CLOCK, YOUR HEIGHT"
rd_b:   ds 40

;; tr_warn: one in the air within 1.2 km, and you too: where, each 10 s
tr_warn:
        ld hl,(tw_t)
        ld de,(tr_dt)
        or a
        sbc hl,de
        jr nc,tq1
        ld hl,0
tq1:    ld (tw_t),hl
        ld a,h
        or l
        ret nz
        ld a,(ongnd)
        or a
        ret nz
        ld a,(msg_t)
        or a
        ret nz
        ld a,(ix+T_SEE)
        or a
        ret z
        ld a,(ix+T_ST)
        cp S_CLIMB
        jr z,tq2
        cp S_WAY
        jr z,tq2
        cp S_FINAL
        jr z,tq2
        cp S_NEAR
        jr z,tq2
        cp S_CROSS
        ret nz
tq2:    ld l,(ix+T_RZ)                  ; 250 m up or down
        ld h,(ix+T_RZ+1)
        push hl
        call absl
        ld de,2000
        or a
        sbc hl,de
        pop hl
        ret nc
        ld b,2
        ld de,320
        add hl,de
        bit 7,h
        ld b,1
        jr nz,tq3                       ; 40 m or more lower
        ld de,640
        or a
        sbc hl,de
        ld b,2
        bit 7,h
        jr nz,tq3
        ld b,0
tq3:    push bc
        ld l,(ix+T_RY)
        ld h,(ix+T_RY+1)
        call absl
        push hl
        ld l,(ix+T_RX)
        ld h,(ix+T_RX+1)
        call absl
        pop de
        call max
        ld de,9600
        or a
        sbc hl,de
        pop bc
        ret nc
        push bc
        ld l,(ix+T_RY)
        ld h,(ix+T_RY+1)
        ld e,(ix+T_RX)
        ld d,(ix+T_RX+1)
        call bearing
        ld b,a
        ld a,(psi+3)                    ; clockwise from the nose, in 12 parts
        sub b
        ld l,a
        ld h,0
        ld d,h
        ld e,l
        add hl,de
        add hl,de
        add hl,hl
        add hl,hl
        ld de,128
        add hl,de
        ld a,h                          ; 0 .. 12
        or a
        jr nz,tq4
        ld a,12
tq4:    push af
        ld hl,300*60
        ld (tw_t),hl
        ld hl,tw_1
        ld de,rd_b+1
        call rd_put
        pop af
        cp 10
        jr c,tq5
        sub 10
        ex de,hl
        ld (hl),49
        inc hl
        ex de,hl
tq5:    add a,48
        ld (de),a
        inc de
        pop bc
        push de
        ld hl,tw_2
        call nth
        pop de
        call rd_put
        jp rd_say
tw_t:   dw 0

;; ---------------------------------------------------------------- the chart: a dot each
chart_dot:
        call chart_dot_off
        push ix
        pop hl
        ld de,T_X+3
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        ld de,9869                      ; (as chart_mark)
        call mulu
        ld a,d
        or a
        ret nz
        ld a,e
        cp 152
        ret nc
        add a,CH_X-160
        ld c,a
        push bc
        ld l,(ix+T_Y+3)
        ld h,(ix+T_Y+4)
        ld de,9869
        call mulu
        pop bc
        ld a,d
        or a
        ret nz
        ld a,199
        sub e
        ret c
        ret z
        ld b,a
        ld (ix+T_CHP),c
        ld (ix+T_CHP+1),b
        ld (ix+T_CH),1
        jr chd_2
chart_dot_off:
        ld a,(ix+T_CH)
        or a
        ret z
        ld (ix+T_CH),0
        ld c,(ix+T_CHP)
        ld b,(ix+T_CHP+1)
chd_2:  call ch_dot2                    ; two by two, turned over
        dec b
        call ch_dot2
        inc c
        call ch_dot2
        inc b
ch_dot2: push bc
        call ch_dot
        pop bc
        ret
traffic_end:                            ; the flight's end: none on the chart
        ld ix,tr_all
        ld b,TR_N
te1:    push bc
        call chart_dot_off
        ld de,T_SIZE
        add ix,de
        pop bc
        djnz te1
        ret
;; tr_sound: the nearest one's engine, on the card's channel 6; higher as it comes, lower as it goes
tr_sound:
        ld hl,(tr_nd)
        ld de,6400                      ; 800 m
        or a
        sbc hl,de
        add hl,de
        ld a,6
        jp nc,fl_keyup
        ld de,(ts_was)
        ld (ts_was),hl
        ex de,hl
        or a
        sbc hl,de                       ; how much nearer than the last time
        ld de,40
        call clip
        add hl,hl
        add hl,hl
        ld de,(ts_sh)                   ; (a quarter of the way there)
        or a
        sbc hl,de
        ld b,2
        call asr
        add hl,de
        ld (ts_sh),hl
        ld de,(tr_np)
        push hl
        ld hl,T_TY
        add hl,de
        ld a,(hl)
        add a,a
        ld l,a
        ld h,0
        ld de,ts_n
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        pop hl
        add hl,de
        ld a,6
        call fl_note
        ld hl,(tr_nd)                   ; quieter: 1 (0.75 dB) each 16 m
        add hl,hl
        ld a,h
        add a,5
        ld e,a
        ld hl,(tr_np)                   ; (one that waits: its engine only turns over)
        ld bc,T_ST
        add hl,bc
        ld a,(hl)
        or a
        jr nz,tz1
        ld a,e
        add a,14
        ld e,a
tz1:    ld a,6
        jp fl_level
ts_was: dw 0
ts_sh:  dw 0
ts_n:   dw 560+&2800, 400+&2800, 720+&3000
tr_all: ds TR_N*T_SIZE
