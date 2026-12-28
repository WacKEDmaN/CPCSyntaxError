;; flight_sound.inc - COAST FLYER's sound (flight.asm includes it)
;;
;; On the card's OPL4 (heard on HDMI), FM channels, both sides: 0 the engine, 1 its body, 2 the wind,
;; 3 the stall's horn, 4 the flaps' and gear's motor, 5 tyres and crashes, 6 the nearest other aircraft. With no OPL4, or after S: the
;; CPC's own AY: A the engine, B the horn and motor, C noise (wind, tyres, crash).

FL_FM   equ 6                           ; the last channel

snd_init:
        ld a,7
        ld c,%00011100                  ; the AY: tones A and B, noise on C
        call ay_reg
        call snd_ayq
        call opl_find
        ld (snd_no),a
        ld (snd_ay),a
        ret nz
        ld a,FL_FM
si_ch:  push af
        ld c,a
        ld b,0
        ld hl,fl_ops
        add hl,bc
        ld b,(hl)
        ld h,0
        ld l,a                          ; 21 bytes each
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,de
        add hl,hl
        add hl,hl
        add hl,de
        ld de,fl_ins
        add hl,de
        ld a,10
si_r:   push af
        ld a,(hl)
        inc hl
        add a,b
        ld d,a
        ld e,(hl)
        inc hl
        call fm2
        pop af
        dec a
        jr nz,si_r
        ld a,&C0
        add a,c
        ld d,a
        ld a,(hl)
        or &30                          ; out on both sides
        ld e,a
        call fm2
        pop af
        dec a
        jp p,si_ch
snd_quiet:
        ld a,(snd_no)
        or a
        jr nz,snd_ayq
        ld b,FL_FM+1
sq1:    ld a,b
        dec a
        add a,&B0
        ld d,a
        ld e,0
        call fm2
        djnz sq1
snd_ayq:
        ld c,0
        ld a,8
        call ay_reg
        ld a,9
        call ay_reg
        ld a,10
        jp ay_reg
snd_off equ snd_quiet

snd_switch:                             ; S: the card's sound, the CPC's, none
        call snd_quiet
        ld a,(snd_way)
        inc a
        cp 3
        jr c,ss1
        xor a
ss1:    ld (snd_way),a
        ld hl,snd_no
        cp 1
        jr z,ss2
        ld a,(hl)
        jr ss3
ss2:    ld a,1
ss3:    ld (snd_ay),a
        ret
snd_motor: ld a,24
        ld (mot_t),a
        ret
snd_tyre: ld a,14
        ld hl,&0A00+12
        jr noise_on
snd_crash: ld a,90
        ld hl,&0400
noise_on: ld (noi_t),a
        ld (noi_k),hl                   ; H: the pitch's block, L: how much quieter
        ret

;; snd_frame: once a picture
snd_frame:
        ld a,(snd_way)
        cp 2
        ret z
        ld a,(paused)
        or a
        jp nz,snd_quiet
        ;; the engine's pitch: the power, and a little the speed; none once crashed
        ld a,(thr)
        ld l,a
        ld h,0
        ld de,(vel+2)
        ld a,d
        ld e,a
        ld d,0
        add hl,de
        add hl,de
        ld (eng),hl                     ; 0 .. 400
        ld a,(snd_ay)
        or a
        jp nz,sf_ay
        ld a,(crashed)
        or a
        jp nz,sf_off
        ld a,(ac_jet)
        or a
        jr nz,sf_jet
        ld hl,(eng)                     ; 350 .. 750 in block 2: 66 to 140 Hz
        ld de,350+&2800                 ; (&2000: the key, &0400 a block)
        add hl,de
        ld a,0
        call fl_note
        ld hl,(eng)
        srl h
        rr l
        ld de,360+&2400
        add hl,de
        ld a,1
        call fl_note
        ld a,(thr)
        call quieter
        add a,6
        ld e,a
        ld a,0
        call fl_level
        ld a,(thr)
        call quieter
        add a,4
        ld e,a
        ld a,1
        call fl_level
        jr sf_wind
sf_jet: ld hl,(eng)                     ; the jet: a whine, and its roar (the wind's noise more)
        add hl,hl
        ld de,300+&3000
        add hl,de
        ld a,h                          ; (over a block: the next)
        cp &34
        jr c,sj1
        ld de,&400
        or a
        sbc hl,de
        ld a,l
        and 1
        srl h
        rr l
        ld a,h
        and 3
        or &34
        ld h,a
sj1:    ld a,0
        call fl_note
        ld a,(thr)
        call quieter
        add a,14
        ld e,a
        ld a,0
        call fl_level
        ld hl,500+&2800
        ld a,1
        call fl_note
        ld a,(thr)
        call quieter
        add a,2
        ld e,a
        ld a,1
        call fl_level
        jr sf_wind
sf_off: ld a,0
        call fl_keyup
        ld a,1
        call fl_keyup
sf_wind: call tr_sound
        ld hl,500+&3400                ; the wind: its level from the speed
        ld a,2
        call fl_note
        ld a,(vel+3)                    ; 4 m/s each: to 72
        ld b,a
        ld a,46
        sub b
        jr nc,sw1
        xor a
sw1:    cp 14
        jr nc,sw2
        ld a,14
sw2:    ld e,a
        ld a,2
        call fl_level
        ld a,(stall)                    ; the horn: on, off
        or a
        ld a,3
        jr z,sw3
        ld hl,640+&3400
        call fl_note
        jr sw4
sw3:    call fl_keyup
sw4:    ld a,(mot_t)
        or a
        ld a,4
        jr z,sw5
        ld hl,mot_t
        dec (hl)
        ld hl,420+&3000
        call fl_note
        jr sw6
sw5:    call fl_keyup
sw6:    ld a,(noi_t)
        or a
        ld a,5
        jp z,fl_keyup
        ld hl,noi_t
        dec (hl)
        ld a,(noi_k+1)
        add a,&28
        ld h,a
        ld l,&F0
        ld a,5
        call fl_note
        ld a,(noi_t)                    ; it dies away
        cpl
        add a,91
        srl a
        ld hl,noi_k
        add a,(hl)
        cp 63
        jr c,sw7
        ld a,63
sw7:    ld e,a
        ld a,5
        jr fl_level
;; quieter: the power A -> 0 (all of it) .. 15
quieter: cpl
        rrca
        rrca
        rrca
        rrca
        and 15
        ret
;; fl_note: channel A at HL (an F-number, its block x &400, the key &2000)
fl_note: push af
        add a,&A0
        ld d,a
        ld e,l
        call fm2
        pop af
        add a,&B0
        ld d,a
        ld e,h
        jp fm2
fl_keyup: add a,&B0
        ld d,a
        ld e,0
        jp fm2
;; fl_level: channel A's level E (0 loudest .. 63)
fl_level: ld c,a
        ld b,0
        ld hl,fl_ops
        add hl,bc
        ld a,(hl)
        add a,&43
        ld d,a
        jp fm2

;; the AY's
sf_ay:  ld hl,(eng)                     ; the engine: a period of 1500 down to 700
        add hl,hl
        ex de,hl
        ld hl,1500
        or a
        sbc hl,de
        ld a,(ac_jet)
        or a
        jr z,sa1
        srl h
        rr l
        srl h
        rr l
sa1:    ld c,l
        xor a
        call ay_reg
        ld c,h
        ld a,1
        call ay_reg
        ld a,(thr)
        rlca
        rlca
        rlca
        and 7
        add a,6
        ld c,a
        ld a,(crashed)
        or a
        jr z,sa2
        ld c,0
sa2:    ld a,8
        call ay_reg
        ld c,0                          ; the horn, or the motor
        ld de,140
        ld a,(stall)
        or a
        jr nz,sa3
        ld a,(mot_t)
        or a
        jr z,sa4
        dec a
        ld (mot_t),a
        ld de,300
sa3:    ld c,11
sa4:    ld a,9
        call ay_reg
        ld c,e
        ld a,2
        call ay_reg
        ld c,d
        ld a,3
        call ay_reg
        ld a,(vel+3)                    ; the wind; or a noise over it
        srl a
        srl a
        srl a
        cp 8
        jr c,sa5
        ld a,8
sa5:    ld c,a
        ld b,8
        ld a,(noi_t)
        or a
        jr z,sa6
        dec a
        ld (noi_t),a
        srl a
        srl a
        srl a
        add a,6
        ld c,a
        ld b,24
sa6:    push bc
        ld a,10
        call ay_reg
        pop bc
        ld c,b
        ld a,6
        jp ay_reg

fl_ops: db 0,1,2,8,9,10,16
;; each: ten registers (the first operator's; + 3 the second's), then the feedback and how they join
fl_ins: db &20,&21, &23,&21, &40,18, &43,63, &60,&F0, &63,&F0, &80,&05, &83,&05, &E0,0, &E3,0, 5*2           ; the engine
        db &20,&20, &23,&21, &40,14, &43,63, &60,&F0, &63,&F0, &80,&05, &83,&05, &E0,1, &E3,0, 6*2           ; its body
        db &20,&2F, &23,&22, &40,0,  &43,63, &60,&F0, &63,&30, &80,&03, &83,&03, &E0,0, &E3,0, 7*2           ; the wind: noise
        db &20,&22, &23,&21, &40,20, &43,24, &60,&F0, &63,&F0, &80,&05, &83,&05, &E0,2, &E3,0, 4*2           ; the horn
        db &20,&21, &23,&23, &40,22, &43,28, &60,&F0, &63,&80, &80,&05, &83,&05, &E0,0, &E3,0, 3*2           ; the motor
        db &20,&2F, &23,&20, &40,0,  &43,0,  &60,&F0, &63,&F0, &80,&03, &83,&03, &E0,0, &E3,0, 7*2           ; tyres, a crash
        db &20,&21, &23,&21, &40,16, &43,63, &60,&F0, &63,&F0, &80,&05, &83,&05, &E0,0, &E3,0, 6*2           ; another aircraft
snd_no: db 0
snd_ay: db 0
snd_way: db 0
snd_mode: db 0
eng:    dw 0
mot_t:  db 0
noi_t:  db 0
noi_k:  dw 0
