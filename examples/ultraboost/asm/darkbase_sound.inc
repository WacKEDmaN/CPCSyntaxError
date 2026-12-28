;; darkbase_sound.inc - DARK BASE's sound (darkbase.asm includes it)
;;
;; On the card's OPL4 (heard on HDMI), every sound where it is made: quieter with distance (and
;; through a wall), to the side it is on as the player looks, a little quieter from behind (snd_at).
;;   FM channels 0-7 of bank 0 and bank 1: the plasma balls' hum, left and right, higher as a ball
;;     comes. Channel 8 of both: the base's own drone.
;;   Sample channels: 0-2 the gun (two layers, an echo), 3 clicks (no ammo, the shotgun's pump), 4-7 voices, 8-11 the enemies'
;;     steps, 12-15 bursts and doors, 16-19 the notes (seq_*), 20 the player's steps, 21 claws,
;;     22 the air (it never stops), 23 the player's heart.
;;     The samples (tools/make_dbsound.py) are sent once by DBSND.BIN.
;; S (or a machine with no OPL4): the AY's three voices as before, for the CPC's own speaker.
;;
;; Levels are attenuations: 0.75 dB a step for FM, 0.375 dB for the samples.

K_S     equ 60
BALL_TL equ 4
BALL_W  equ 2300                ; a ball's pitch, an F-number in block 1 (217 Hz)

        include "opl4.inc"

snd_setup:
        ld a,7                          ; the AY's mixer: tones A and B, noise on C
        ld c,%00011100
        call ay_reg
        call opl_find
        ld (snd_ay),a
        ld (snd_no),a
        ret nz
        ld a,8                          ; the instruments, both banks
su_ch:  push af
        ld c,a
        ld b,0
        ld hl,fm_ops
        add hl,bc
        ld b,(hl)                       ; B: the channel's operator, C: the channel
        ld hl,fm_ball
        cp 8
        jr nz,su_i
        ld hl,fm_drone
su_i:   ld a,10
su_r:   push af
        ld a,(hl)
        inc hl
        add a,b
        ld d,a
        ld e,(hl)
        inc hl
        call fm2
        pop af
        dec a
        jr nz,su_r
        ld a,&C0
        add a,c
        ld d,a
        ld a,(hl)                       ; feedback; out on the left (bank 1: the right)
        or &10
        ld e,a
        push bc
        ld bc,&FFC4
        call fm
        ld a,e
        xor &30
        ld e,a
        ld c,&C6
        call fm
        pop bc
        pop af
        dec a
        jp p,su_ch
        ld de,&A800+DRONE_F             ; the drone: the two sides a little apart
        ld bc,&FFC4
        call fm
        ld e,DRONE_F+3
        ld c,&C6
        call fm
        ld de,&B820+DRONE_B
        call fm2
        ld de,&BDC0                     ; the deep tremolo and vibrato
        ld bc,&FFC4
        call fm
        ld hl,snd_balls                 ; no ball heard yet
        ld b,8
su_b:   ld (hl),63
        inc hl
        inc hl
        inc hl
        djnz su_b
        call here
        ld hl,fx_vent
        jp fx_key

snd_off:
        call ay_quiet
        ld a,(snd_no)
        or a
        ret nz
opl_quiet:
        ld a,8
oq1:    add a,&B0                       ; the FM keys up
        ld d,a
        ld e,0
        call fm2
        sub &B1
        jr nc,oq1
        ld de,&6840                     ; the samples off
oq2:    call pcm
        inc d
        ld a,d
        cp &80
        jr nz,oq2
        ret
ay_quiet:                               ; the AY's three voices
        xor a
        ld (sn_av),a
        ld (sn_bv),a
        ld (sn_cv),a
        ld a,8
aq_1:   ld c,0
        call ay_reg
        inc a
        cp 11
        jr c,aq_1
        ret

;; ---------------------------------------------------------------- where a sound is
;; here: at the player
here:   ld hl,0
        ld (fx_att),hl                  ; (and fx_pan)
        ret
;; snd_at: HL, DE = a place (x, y in subunits) -> fx_att, fx_pan and sa_d (how far); IX, IY kept
snd_at: ld bc,(px)
        or a
        sbc hl,bc
        ld (sa_x),hl
        ex de,hl
        ld bc,(py)
        or a
        sbc hl,bc
        ld (sa_y),hl
        ;; to the right: dx sin - dy cos (the right is (sin, -cos))
        ld hl,(sa_x)
        ld a,(pang+1)
        call sin_a
        call smul16x8
        push hl
        ld hl,(sa_y)
        ld a,(pang+1)
        call cos_a
        call smul16x8
        ex de,hl
        pop hl
        or a
        sbc hl,de
        ld (sa_r),hl
        ;; ahead: dx cos + dy sin
        ld hl,(sa_x)
        ld a,(pang+1)
        call cos_a
        call smul16x8
        push hl
        ld hl,(sa_y)
        ld a,(pang+1)
        call sin_a
        call smul16x8
        pop de
        add hl,de
        ld a,h
        ld (sa_f),a
        ;; how far: the longer + half the shorter
        ld hl,(sa_x)
        bit 7,h
        call nz,neghl
        ex de,hl
        ld hl,(sa_y)
        bit 7,h
        call nz,neghl
        push hl
        or a
        sbc hl,de
        pop hl
        jr nc,sa1
        ex de,hl
sa1:    srl d
        rr e
        add hl,de
        ld (sa_d),hl
        ;; the side: 3 dB for each quarter of the way that is across
        srl h
        rr l
        srl h
        rr l
        inc hl
        ex de,hl
        ld hl,(sa_r)
        bit 7,h
        call nz,neghl
        ld b,-1
sa2:    inc b
        or a
        sbc hl,de
        jr nc,sa2
        ld a,(sa_r+1)
        rla
        ld a,b
        jr nc,sa3
        neg
sa3:    ld (fx_pan),a
        ld hl,(sa_d)
        call far
        ld c,a
        ld a,(sa_f)                     ; behind him: 2 dB
        rla
        ld a,c
        jr nc,sa4
        add a,6
sa4:    ld (fx_att),a
        ret
;; far: HL = a distance (subunits) -> A = how much quieter (0.375 dB): 4.5 dB each time it is twice
;; as far, from a cell away
far:    ld c,0
        ld a,h
        cp 2
        jr c,fa3
        ld c,15*8-72
fa1:    bit 7,h
        jr nz,fa2
        add hl,hl
        ld a,c
        sub 8
        ld c,a
        jr fa1
fa2:    ld a,h
        rrca
        rrca
        rrca
        rrca
        and 7
        add a,c                         ; 8 x log2(cells)
        ld c,a
fa3:    ld a,c
        srl a
        add a,c                         ; x 3/4 x 2
        ret
;; at_enemy: snd_at of enemy IX; 6 dB less when it can't see him (a wall between)
at_enemy:
        ld l,(ix+E_X)
        ld h,(ix+E_X+1)
        ld e,(ix+E_Y)
        ld d,(ix+E_Y+1)
        call snd_at
        ld a,(ix+E_SEE)
        or a
        ret nz
        ld a,16
;; more: fx_att A quieter
more:   ld hl,fx_att
        add a,(hl)
        ld (hl),a
        ret
;; fx_rr: the effect at HL on one of its four channels, turn about; not when it would not be heard
fx_rr:  ld a,(fx_att)
        cp 90
        ret nc
        ld a,(turn)
        inc a
        and 3
        ld (turn),a
        add a,(hl)
        jp fx_ch

;; ---------------------------------------------------------------- the effects
;; sel: after "call sel: dw ay_x": on the AY, ay_x instead of what follows
sel:    pop hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,(snd_ay)
        or a
        jr z,sel1
        ex de,hl
sel1:   jp (hl)

snd_shot:
        call sel
        dw ay_shot
        call here
        ld a,(gun)
        ld c,a
        add a,a
        add a,a
        add a,a
        add a,a
        sub c                           ; 15 bytes a gun
        ld e,a
        ld d,0
        ld hl,fx_guns
        add hl,de
        call fx_key
        call fx_key
        ld (echo_p),hl
        ld a,5                          ; its echo in 5 frames
        ld (echo_t),a
        ld a,(gun)
        dec a
        ret nz
        ld a,22                         ; the shotgun: pumped
        ld (pump_t),a
        ret
;; snd_spark: the shot on the wall sh_wall units ahead
snd_spark:
        call sel
        dw ay_none
        ld hl,(sh_wall)
        add hl,hl
        add hl,hl
        add hl,hl
        call far
        ld l,a
        ld h,0
        ld (fx_att),hl                  ; (straight ahead)
        ld hl,fx_spark
        jp fx_rr
snd_draw:                               ; a gun taken out
        call sel
        dw ay_none
        ld a,8
        ld (pump_t),a
        ret
snd_click:
        call sel
        dw ay_none
        call here
        ld hl,fx_click
        jp fx_key
;; the enemy IX: hurt, dying, awake, throwing, clawing
snd_pain:
        call sel
        dw ay_pain
        call at_enemy
        ld hl,fx_pain
        jr en_say
snd_wake:
        call sel
        dw ay_wake
        call at_enemy
        ld hl,fx_wake
        jr en_say
snd_die:
        call sel
        dw ay_die
        call at_enemy
        ld hl,fx_fall
        call fx_rr
        ld hl,fx_die
;; en_say: the grunt's record at HL, a brute's (and the Warden's) after it
en_say: ld a,(ix+E_T)
        cp 1
        jr z,es_g
        ld de,5
        add hl,de
es_g:   jp fx_rr
snd_throw:
        call sel
        dw ay_throw
        call at_enemy
        ld hl,fx_throw
        jp fx_rr
snd_claw:
        call sel
        dw ay_none
        call at_enemy
        ld hl,fx_claw
        jp fx_key
snd_hurt:
        call sel
        dw ay_hurt
        call here
        ld hl,fx_hurt
        jp fx_rr
;; snd_burst: the ball IY bursts
snd_burst:
        call sel
        dw ay_none
        ld l,(iy+1)
        ld h,(iy+2)
        ld e,(iy+3)
        ld d,(iy+4)
        call snd_at
        ld hl,fx_burst
        jp fx_rr
;; snd_boom: an explosion at (ex_x, ex_y)
snd_boom:
        call sel
        dw ay_hurt
        ld hl,(ex_x)
        ld de,(ex_y)
        call snd_at
        ld hl,fx_boom+5
        call fx_rr
        ld hl,fx_boom
        jp fx_rr
;; snd_door: the door IX (its cell) opens or shuts
snd_door:
        call sel
        dw ay_door
        ld a,(ix+0)
        call cell_mid
        push hl
        ld a,(ix+1)
        call cell_mid
        ex de,hl
        pop hl
        call snd_at
        ld hl,fx_open
        ld a,(ix+4)
        cp 1
        jp z,es_g
        ld hl,fx_shut
        jp es_g
snd_pickup:                             ; A = what (13 armour): 3 health, 5 the key, 8 or more a gun; else ammo
        ld (pk_what),a
        call sel
        dw ay_pickup
        ld a,(pk_what)
        ld hl,seq_health
        cp 4
        jr c,seq
        ld hl,seq_key
        cp 5
        jr z,seq
        ld hl,seq_gun
        cp 8
        jr nc,seq
        ld hl,seq_ammo
        jr seq
snd_deny:
        call sel
        dw ay_none
        ld hl,seq_deny
        jr seq
snd_done:
        call sel
        dw ay_done
        ld hl,seq_done
        jr seq
snd_dead:
        call sel
        dw ay_none
        call here
        ld hl,fx_dead
        call fx_key
        ld hl,seq_dead
;; seq: the notes at HL (pitch 2, frames to the next: 0 the last)
seq:    ld (seq_p),hl
        ld a,1
        ld (seq_t),a
ay_none:
        ret

;; ---------------------------------------------------------------- each frame
snd_step:
        ld a,K_S                        ; S: the OPL4 or the AY
        call key
        ld hl,s_down
        jr z,sp_s0
        ld a,(hl)
        or a
        jr nz,sp_s
        ld (hl),1
        ld a,(snd_no)
        or a
        jr nz,sp_s
        ld hl,snd_ay
        ld a,(hl)
        xor 1
        ld (hl),a
        jr z,sp_s2
        call opl_quiet
        jr sp_s
sp_s2:  call ay_quiet
        call snd_setup
        jr sp_s
sp_s0:  ld (hl),0
sp_s:   ld a,(snd_ay)
        or a
        jp nz,ay_step
        ld hl,snd_fr
        inc (hl)
        ;; the notes
        ld a,(seq_t)
        or a
        jr z,sp_e
        dec a
        ld (seq_t),a
        jr nz,sp_e
        ld hl,(seq_p)
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,(hl)
        inc hl
        ld (seq_t),a
        ld (seq_p),hl
        ld (fx_ping+2),de
        call here
        ld hl,fx_ping
        call fx_rr
        ;; the shot's echo, from the other end of the room
sp_e:   ld hl,echo_t
        ld a,(hl)
        or a
        jr z,sp_a
        dec (hl)
        jr nz,sp_a
        ld hl,&0300                     ; (to the right a little)
        ld (fx_att),hl
        ld hl,(echo_p)
        call fx_key
        ;; the pump: back, and home
sp_a:   ld hl,pump_t
        ld a,(hl)
        or a
        jr z,sp_b
        dec (hl)
        ld hl,fx_pump
        cp 8
        jr z,sp_p
        cp 1
        jr nz,sp_b
        ld hl,fx_pump+5
sp_p:   push hl
        call here
        pop hl
        call fx_key
sp_b:   call balls_hum
        ld a,(attract)
        or a
        ret nz
        call steps
        ;; his own steps: two each time round the bob
        ld hl,bob_l
        ld a,(bob)
        ld c,(hl)
        ld (hl),a
        xor c
        rla
        jr nc,sp_h
        ld a,(health)
        or a
        jr z,sp_h
        call here
        ld a,(bob)                      ; the left foot, the right
        rla
        ld a,1
        jr c,sp_f
        ld a,-1
sp_f:   ld (fx_pan),a
        ld hl,fx_step
        call fx_key
        ;; his heart, when there is not much left of him
sp_h:   ld a,(health)
        or a
        jr z,sp_r
        cp 30
        jr nc,sp_r
        ld a,(snd_fr)
        and 31
        jr z,sp_h1
        cp 7
        jr nz,sp_r
sp_h1:  call here
        ld hl,fx_heart
        call fx_key
        ;; now and then something far off
sp_r:   ld a,(snd_fr)
        cp 200
        ret nz
        ld c,9
        call rand_below
        sub 4
        ld h,a
        ld l,0
        ld (fx_att),hl
        ld hl,fx_far
        jp fx_rr

;; steps: the enemies that walk, two of them looked at a frame (each about every 0.4 s); a brute
;; growls now and then
steps:  call st_one
st_one: ld a,(st_i)
        inc a
        cp NE
        jr c,st1
        xor a
st1:    ld (st_i),a
        add a,a
        add a,a
        add a,a
        add a,a
        ld e,a
        ld a,0
        adc a,0
        ld d,a
        ld ix,enemies
        add ix,de
        ld a,(ix+E_T)
        or a
        ret z
        ld a,(ix+E_ST)
        cp 1
        ret nz
        ld a,(ix+E_WANT)
        inc a
        ret z                           ; standing
        call at_enemy
        ld hl,fx_walk
        call en_say
        ld a,(ix+E_T)
        cp 1
        ret z
        ld c,20
        call rand_below
        or a
        ret nz
        ld hl,fx_growl
        jp fx_rr

;; balls_hum: each ball in the air on its two FM channels
balls_hum:
        ld iy,balls
        ld hl,snd_balls
        ld b,0                          ; the ball
bh1:    push bc
        push hl
        ld a,(iy+0)
        or a
        jr z,bh_off
        ld l,(iy+1)
        ld h,(iy+2)
        ld e,(iy+3)
        ld d,(iy+4)
        call snd_at
        pop hl
        push hl
        ld a,(fx_att)
        srl a
        add a,BALL_TL
        ld c,(hl)                       ; as last heard: 63 not at all
        ld (hl),a
        ld b,a
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)                       ; DE: how far it was
        push de
        ld de,(sa_d)
        ld (hl),d
        dec hl
        ld (hl),e
        pop hl
        ld a,c
        cp 63
        jr nz,bh2
        ld h,d                          ; (new: no shift)
        ld l,e
bh2:    or a
        sbc hl,de                       ; nearer by so much: higher (x 8)
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,BALL_W
        add hl,de
        ex de,hl                        ; DE: the pitch
        ld a,(fx_pan)
        ld l,b                          ; L the left's level, H the right's
        ld h,b
        add a,a
        add a,a
        jp m,bh3
        add a,b
        ld l,a
        jr bh4
bh3:    neg
        add a,b
        ld h,a
bh4:    pop ix                          ; (snd_balls)
        pop bc
        push bc
        push ix
        push de
        ex de,hl
        ld c,b
        ld b,0
        ld hl,fm_ops
        add hl,bc
        ld a,(hl)
        add a,&43
        ld h,a                          ; H: the level's register
        ld a,c
        ld bc,&FFC4
        push af
        ld a,d
        ld d,h
        call lev                        ; the left
        ld e,a
        ld c,&C6
        call lev                        ; the right
        pop af
        ld b,a
        pop hl
        call note
        jr bh_n
bh_off: pop hl
        push hl
        ld a,63
        cp (hl)
        ld (hl),a
        jr z,bh_n
        ld a,b                          ; its keys up
        add a,&B0
        ld d,a
        ld e,0
        call fm2
bh_n:   pop hl
        inc hl
        inc hl
        inc hl
        ld de,FB_SIZE
        add iy,de
        pop bc
        inc b
        ld a,b
        cp 8
        jp nz,bh1
        ret
;; lev: level register D of bank BC = E, at most 63 (A kept)
lev:    push af
        ld a,e
        cp 63
        jr c,le1
        ld e,63
le1:    pop af
        jp fm
;; note: channel B of both banks at pitch HL (an F-number in block 1), its key down
note:   ld c,&24
no1:    ld a,h
        cp 4
        jr c,no2
        srl h
        rr l
        ld a,c
        add a,4
        ld c,a
        jr no1
no2:    or c
        ld h,a
        ld a,b
        add a,&A0
        ld d,a
        ld e,l
        call fm2
        add a,&10
        ld d,a
        ld e,h
        jp fm2

;; ---------------------------------------------------------------- the instruments and the effects
fm_ops: db 0,1,2,8,9,10,16,17,18        ; a channel's first operator (the second: + 3)
;; a ball: a hum that shakes (vibrato and tremolo), bent by an operator at three and a half times it
fm_ball: db &20,&63, &23,&E1, &40,18, &43,63, &60,&F0, &63,&A0, &80,&08, &83,&07, &E0,0, &E3,0
        db 4*2
;; the drone: 41 Hz, slowly swelling
DRONE_F equ 433 and &FF                 ; (block 1: 433 x 49516 / 2^19)
DRONE_B equ 433/256+4
fm_drone: db &20,&A1, &23,&A1, &40,26, &43,36, &60,&30, &63,&30, &80,&04, &83,&04, &E0,0, &E3,0
        db 5*2
;; the channel, the wave (128 + DBSND.BIN's: 0 the shot, 1 boom, 2 voice, 3 roar, 4 door, 5 step,
;; 6 ping, 7 claw, 8 air), its pitch (speedway_sound.inc says how), its level
;; the guns: two layers and the echo of each
fx_guns: db 0, 129, &B7, &00, 6         ; the pistol: a burst, short (24 kHz), and a crack
        db 1, 133, &B7, &00, 0
        db 2, 129, &01, &F0, 46
        db 0, 129, &01, &F0, 0          ; the shotgun: low and high
        db 1, 129, &85, &F6, 0
        db 2, 129, &29, &E2, 34
        db 0, 129, &B7, &00, 4          ; the machine gun: a crack, and a thump
        db 1, 133, &01, &F0, 0
        db 2, 129, &29, &F2, 46
        db 0, 128, &29, &F2, 0          ; the blaster: its bolt (14 kHz, as made), and a small burst
        db 1, 129, &01, &00, 14
        db 2, 128, &B7, &E0, 48
fx_pump: db 3, 133, &9D, &F3, 6         ; back, home
        db 3, 133, &B7, &00, 2
fx_click: db 3, 133, &B7, &00, 4
fx_boom: db 12, 129, &29, &D2, 0        ; a barrel (low, and a crack on top)
        db 0, 129, &B7, &F0, 6
fx_spark: db 12, 129, &9D, &03, 8
fx_burst: db 12, 129, &85, &F6, 0       ; (20 kHz x 1/2)
fx_fall: db 12, 129, &29, &E2, 14
fx_open: db 12, 132, &9D, &E3, 4
fx_shut: db 12, 132, &29, &E2, 6
fx_far: db 12, 132, &01, &D0, 54
fx_pain: db 4, 130, &85, &E6, 6         ; a grunt, a brute
        db 4, 131, &01, &F0, 4
fx_wake: db 4, 130, &29, &E2, 2
        db 4, 131, &11, &E5, 0
fx_die: db 4, 130, &85, &D6, 0
        db 4, 131, &B7, &E0, 0
fx_growl: db 4, 131, &29, &E2, 20
fx_throw: db 4, 128, &29, &E2, 8
fx_hurt: db 4, 130, &B7, &F0, 6         ; the player
fx_dead: db 23, 130, &29, &E2, 0
fx_claw: db 21, 135, &85, &E6, 2
fx_walk: db 8, 133, &01, &F0, 4
        db 8, 133, &29, &E2, 0
fx_step: db 20, 133, &11, &E5, 13
fx_heart: db 23, 133, &01, &D0, 6
fx_vent: db 22, 136, &29, &E2, 60
fx_ping: db 16, 134, 0, 0, 14           ; (its pitch from the notes)
;; the notes: C is &01,&F0
seq_health: db &01,&F0,3, &FD,&F3,0             ; C G
seq_ammo: db &FD,&F3,3, &01,&00,0               ; G C
seq_key: db &01,&F0,4, &15,&F2,4, &FD,&F3,4, &01,&00,0          ; C E G C
seq_gun: db &FD,&E3,3, &01,&F0,3, &FD,&F3,0             ; G C G
seq_deny: db &01,&E0,5, &7B,&E0,0               ; C C sharp, low
seq_done: db &01,&F0,4, &15,&F2,4, &FD,&F3,4, &01,&00,7, &FD,&F3,4, &01,&00,4, &15,&02,4, &FD,&03,0
seq_dead: db &01,&F0,9, &B3,&E4,9, &15,&E2,9, &01,&E0,0         ; C A flat E C, down

snd_ay: db 0                            ; 1: the sound on the AY
snd_no: db 0                            ; (not 0: no OPL4)
s_down: db 0
snd_fr: db 0                            ; frames
echo_t: db 0
echo_p: dw fx_guns+10
pump_t: db 0
seq_t:  db 0
seq_p:  dw 0
turn:   db 0
st_i:   db 0
bob_l:  db 0
pk_what: db 0
sa_x:   dw 0
sa_y:   dw 0
sa_r:   dw 0
sa_d:   dw 0
sa_f:   db 0
snd_balls: ds 8*3                       ; each ball: its level (63: silent), how far it was

