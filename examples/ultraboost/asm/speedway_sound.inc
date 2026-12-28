;; speedway_sound.inc - SPEEDWAY's sound (speedway.asm includes it)
;;
;; On the card's OPL4 (heard on HDMI):
;;   FM channels 0-7 of bank 0 and bank 1: the eight cars' engines, bank 0 the left side and bank 1
;;     the right. Each has its pitch from its own speed and gear, its level from how far it is from
;;     the car on screen (snd_car), its two sides from how far across it is, and the Doppler shift
;;     of the speed between them: higher as it comes, lower as it goes.
;;   FM channel 8 of both: the body (an octave down) of the engine of the car on screen.
;;   Sample channels 0, 1, 10, 11: a crash (four layers); 2: its glass; 3: a knock; 4: a pop as the throttle closes;
;;     5-9, always on, their levels set each frame: tyres, the wall's scrape, wind, the crowd, the grass.
;;     The samples (tools/make_swsound.py) are sent once by SWSND.BIN.
;; The start's lights beep on the AY. S (or a machine with no OPL4): all on the AY as before, for the
;; CPC's own speaker: the engine of the car on screen on A and B, its knocks as noise on C.
;;
;; Levels here are attenuations: 0.75 dB a step for FM, 0.375 dB for the samples.

K_S     equ 60
NLOOP   equ 5
L_SKID  equ 0
L_SCRP  equ 1
L_WIND  equ 2
L_CRWD  equ 3
L_GRAS  equ 4
TL_OWN  equ 9                  ; the engine of the car on screen
TL_RIV  equ 2                   ; another's, right beside it
W_IDLE  equ 960                 ; an engine's pitch, an F-number in block 1: 90 Hz idling, 332 at its top

;; ---------------------------------------------------------------- the start and the end
env_setup:
        ld a,7                          ; the AY: tones A and B (and C for the beeps), noise off
        ld c,%00111000
        call ay_reg
        ld a,6
        ld c,20
        call ay_reg
        call opl_find
        ld (snd_ay),a                   ; (0: it is there)
        ld (snd_no),a
        ret nz
        ld a,2
        ld (snd_thr),a
        ld a,8                          ; the engines' instruments, both banks
es_ch:  push af
        ld c,a
        ld b,0
        ld hl,fm_ops
        add hl,bc
        ld b,(hl)                       ; B: the channel's operator, C: the channel
        ld hl,fm_eng
        cp 8
        jr nz,es_i
        ld hl,fm_body
es_i:   ld a,10
es_r:   push af
        ld a,(hl)
        inc hl
        add a,b
        ld d,a
        ld e,(hl)
        inc hl
        call fm2
        pop af
        dec a
        jr nz,es_r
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
        jp p,es_ch
        ld hl,fx_loops                  ; the five that never stop, silent for now
        ld b,NLOOP
es_l:   push bc
        ld a,127
        ld (fx_att),a
        xor a
        ld (fx_pan),a
        call fx_key
        pop bc
        djnz es_l
        ret

sound_off:
        ld a,8
        call ay_quiet
        ld a,(snd_no)
        or a
        ret nz
opl_quiet:
        ld a,8
oq1:    add a,&B0                       ; the engines' keys up
        ld d,a
        ld e,0
        call fm2
        sub &B1
        jr nc,oq1
        ld de,&6840                     ; the samples off
oq2:    call pcm
        inc d
        ld a,d
        cp &68+12
        jr nz,oq2
        ret
ay_quiet:                               ; AY registers A - 10 = 0
        ld c,0
        push af
        call ay_reg
        pop af
        inc a
        cp 11
        jr nz,ay_quiet
        ret

        include "opl4.inc"              ; ay_reg, fm2, fm, pcm, fx_key, fx_lev, opl_find

;; heard: fx_att and fx_pan of car IX (as last frame; all but A and the flags kept)
heard:  push hl
        push de
        ld a,(ix+C_NUM)
        add a,a
        ld e,a
        ld d,0
        ld hl,snd_cars
        add hl,de
        ld a,(hl)
        add a,a
        ld (fx_att),a
        inc hl
        ld a,(hl)
        ld (fx_pan),a
        pop de
        pop hl
        ret

;; crash_noise: car IX spins out: the crash in its four layers, and glass
crash_noise:
        ld a,(snd_ay)
        or a
        jr nz,bump_ay
        call heard
        push bc
        push de
        ld hl,fx_crash
        call fx_key
        call fx_key
        call fx_key
        call fx_key
        jr bn2                          ; (fx_glass)
;; bump_noise: a knock between car IX and another (not two in under 6 frames)
bump_noise:
        ld a,(snd_ay)
        or a
        jr nz,bump_ay
        ld a,(noise_t)
        or a
        ret nz
        ld a,6
        ld (noise_t),a
        call heard
        push bc
        push de
        ld hl,fx_knock
bn2:    call fx_key
        pop de
        pop bc
        ret
bump_ay:
        push ix                         ; on the AY: only the car on screen's
        pop hl
        ld de,(snd_car)
        or a
        sbc hl,de
        ret nz
        ld a,30
        ld (noise_t),a
        ret
;; scrape: car IX along the wall
scrape: ld a,(snd_ay)
        or a
        jr nz,bump_ay
        ld de,L_SCRP*256+4
;; want: loop D as loud as E for car IX this frame, when nothing asked it louder (HL, DE used)
want:   call heard
        ld a,(fx_att)
        add a,e
;; want_a: the same, at A, on fx_pan's side
want_a: ld e,d
        ld d,0
        ld hl,loop_w
        add hl,de
        add hl,de
        cp (hl)
        ret nc
        ld (hl),a
        inc hl
        ld a,(fx_pan)
        ld (hl),a
        ret

;; beep: the start's lights, on the AY (the middle; C alone when the AY has the engine): HL = the period, A = how long (frames)
beep:   ld (beep_t),a
        xor a
be1:    ld c,l
        call ay_reg
        inc a
        ld c,h
        call ay_reg
        inc a
        cp 6
        jr c,be1
        ret

;; ---------------------------------------------------------------- each frame
engine_sound:
        ld a,K_S                        ; S: the OPL4 or the AY
        call key
        ld hl,s_down
        jr z,en_s0
        ld a,(hl)
        or a
        jr nz,en_s
        ld (hl),1
        ld a,(snd_no)
        or a
        jr nz,en_s
        ld hl,snd_ay
        ld a,(hl)
        xor 1
        ld (hl),a
        jr z,en_s2
        call opl_quiet
        jr en_s
en_s2:  call env_setup
        ld a,8
        call ay_quiet
        jr en_s
en_s0:  ld (hl),0
en_s:   ld hl,snd_fr
        inc (hl)
        ld hl,noise_t                   ; a knock dying away
        ld a,(hl)
        or a
        jr z,en_n
        dec (hl)
en_n:   ld iy,(snd_car)
        ld a,(beep_t)
        ld b,a
        or a
        jr z,en_b
        dec a
        ld (beep_t),a
        ld b,11
en_b:   ld a,(snd_ay)
        or a
        jr nz,en_ay
        ld l,b
        ld a,8
en_o:   ld c,l
        call ay_reg
        inc a
        cp 11
        jr c,en_o
        call cars_sound
        jp loops_sound

;; the AY: the engine of the car on screen on A and B (a little off, for the beat), its knocks on C
en_ay:  ld a,b                          ; (a beep: a tone on C; else noise)
        or a
        ld de,%0011100
        jr z,en_a1
        ld e,%00111000
en_a1:  push af
        ld a,7
        ld c,e
        call ay_reg
        pop af
        jr nz,en_a2
        ld a,(noise_t)
        srl a
en_a2:  ld c,a
        ld a,10
        call ay_reg
        push iy
        pop ix
        call car_pitch
        call asr3
        ex de,hl
        ld hl,700                       ; the period: 580 down to 260
        or a
        sbc hl,de
        ld c,l
        xor a
        call ay_reg
        ld c,h
        ld a,1
        call ay_reg
        ld de,9
        add hl,de
        ld c,l
        ld a,2
        call ay_reg
        ld c,h
        ld a,3
        call ay_reg
        ld a,8
        ld c,12
        call ay_reg
        ld a,9
        ld c,9
        jp ay_reg

;; car_pitch: HL = car IX's engine, W_IDLE + 2560 x v / its gear's top; revved on the grid
car_pitch:
        ld e,(ix+C_GEAR)
        ld d,0
        ld hl,gear_rec-1
        add hl,de
        ld a,(hl)
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        call mul16x8u                   ; v x 81920 / the top
        add hl,hl
        rla
        add hl,hl
        rla
        add hl,hl
        rla
        ld l,h
        ld h,a                          ; / 32
        ld de,W_IDLE
        add hl,de
        ld a,h
        cp 16
        jr c,cp1
        ld hl,4095
cp1:    ld a,(count)                    ; the lights: each blips its throttle in its own time
        or a
        ret z
        ex de,hl
        ld a,(ix+C_NUM)
        add a,a
        add a,a
        add a,a
        ld l,a
        ld a,(snd_fr)
        add a,l                         ; (frames + 8 x the car) x 7
        ld l,a
        add a,a
        add a,l
        add a,a
        add a,l
        bit 7,a
        jr z,cp2
        cpl
cp2:    sub 48
        jr nc,cp3
        xor a
cp3:    ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,de
        ret

;; cars_sound: the eight engines, heard from car IY; and the tyres of any that spins
cars_sound:
        ld ix,cars
        ld hl,snd_cars
cs1:    push hl
        push ix
        pop hl
        push iy
        pop de
        or a
        sbc hl,de
        jp z,cs_own
        pop hl
        push hl
        ld a,(hl)                       ; the near ones every frame, the others turn about
        cp 20
        jr c,cs_do
        ld a,(snd_fr)
        add a,(ix+C_NUM)
        rra
        jr c,cs_do
        pop hl
        inc hl
        inc hl
        push hl
        jp cs_nx
cs_do:  ;; how far along: a car ahead over 0
        ld l,(ix+C_S)
        ld h,(ix+C_S+1)
        ld e,(iy+C_S)
        ld d,(iy+C_S+1)
        or a
        sbc hl,de
        ld a,h
        ld (cs_sgn),a
        bit 7,h
        call nz,neghl
        ld a,h
        cp 16                           ; over 4096 (250 m): not heard
        jp nc,cs_far
        push hl
        push af
        call car_pitch
        ld (cs_w),hl
        pop af
        pop hl
        push hl
        ;; the Doppler shift: the speed between them / 16 x how much of it is along the line from
        ;; one to the other (all of it from 256 units), about twice as deep as it really is
        or a
        ld a,64
        jr nz,cs2
        srl l
        srl l
        ld a,l
cs2:    push af
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        ld e,(iy+C_V)
        ld d,(iy+C_V+1)
        or a
        sbc hl,de
        call asr4
        pop af
        call smul16x8u
        call asr6
        ld a,(cs_sgn)
        rla
        call nc,neghl                   ; ahead and faster: going away, lower
        ld a,l
        bit 7,h
        jr nz,cs3
        cp 48
        jr c,cs4
        ld a,48
        jr cs4
cs3:    cp -48
        jr nc,cs4
        ld a,-48
cs4:    ld hl,(cs_w)
        push hl
        call smul16x8                   ; x / 128
        pop de
        add hl,de
        ld (cs_w),hl
        ;; how far across, in the same units: + right
        ld l,(ix+C_D)
        ld h,(ix+C_D+1)
        ld e,(iy+C_D)
        ld d,(iy+C_D+1)
        or a
        sbc hl,de
        ld a,h
        ld (cs_sgn),a
        call asr3
        bit 7,h
        call nz,neghl
        pop de                          ; HL: across, DE: along
        push hl
        or a
        sbc hl,de
        pop hl
        push hl
        jr nc,cs5
        ex de,hl
cs5:    srl d                           ; the way there: the longer + half the shorter
        rr e
        add hl,de
        ld (cs_dst),hl
        srl h
        rr l
        srl h
        rr l
        inc hl
        ex de,hl                        ; DE: a quarter of it
        pop hl
        ld b,-1                         ; the side: 3 dB for each quarter of the way that is across
cs6:    inc b
        or a
        sbc hl,de
        jr nc,cs6
        ld a,(cs_sgn)
        rla
        ld a,b
        jr nc,cs7
        neg
cs7:    ld (cs_pan),a
        ;; the level: 8 x log2(the way / 64) x 3/4 (4.5 dB each time it is twice as far), and some
        ;; more to fade out at the end
        ld hl,(cs_dst)
        ld b,h
        ld c,0
        ld a,h
        or a
        jr nz,cs8
        ld a,l
        cp 64
        jr c,cs_a
cs8:    ld c,15*8-48
cs9:    bit 7,h
        jr nz,cs10
        add hl,hl
        ld a,c
        sub 8
        ld c,a
        jr cs9
cs10:   ld a,h
        rrca
        rrca
        rrca
        rrca
        and 7
        add a,c
        ld c,a
cs_a:   ld a,c
        srl a
        add a,c
        srl a                           ; x 3/4
        add a,b
        add a,TL_RIV
        cp 60
        jr nc,cs_far
        jr cs_set
cs_far: ld a,63
        pop hl
        cp (hl)
        ld (hl),a
        inc hl
        ld (hl),0
        inc hl
        push hl
        jr z,cs_nx                      ; (it was already)
        ld a,(ix+C_NUM)                 ; the key up: silent
        add a,&B0
        ld d,a
        ld e,0
        call fm2
        jr cs_nx
cs_own: call car_pitch
        ld (cs_w),hl
        ld b,8                          ; the engine's body, on channel 8
        call fm_note
        xor a
        ld (cs_pan),a
        ld a,(own_tl)
cs_set: pop hl
        ld (hl),a
        ld c,a
        inc hl
        ld a,(cs_pan)
        ld (hl),a
        inc hl
        push hl
        ;; the two sides' levels
        ld b,c                          ; B the left, C the right
        add a,a
        add a,a                         ; (4 x 0.75 dB a step)
        jp m,cs_l
        add a,b                         ; on the right: the left quieter
        ld b,a
        jr cs_v
cs_l:   neg
        add a,c
        ld c,a
cs_v:   ld l,(ix+C_NUM)
        ld h,0
        ld de,fm_ops
        add hl,de
        ld a,(hl)
        add a,&43
        ld d,a
        ld a,c
        ld e,b
        ld bc,&FFC4
        call fm_lev
        ld e,a
        ld c,&C6
        call fm_lev
        ld b,(ix+C_NUM)
        call fm_note
cs_nx:  ;; its tyres
        ld a,(ix+C_SPIN)
        or a
        jr z,cs_n1
        ld a,(ix+C_V+1)
        or a
        jr z,cs_n1
        ld de,L_SKID*256+4
        call want
cs_n1:  ld de,CAR_SIZE
        add ix,de
        pop hl
        ld a,l
        cp CARS_END
        jp nz,cs1
        ret
;; fm_lev: level register D of bank BC = E, at most 63 (A kept)
fm_lev: push af
        ld a,e
        cp 63
        jr c,fl1
        ld a,63
fl1:    ld e,a
        pop af
        jp fm
;; fm_note: channel B of both banks at pitch cs_w, its key down
fm_note:
        ld hl,(cs_w)
        ld c,&24                        ; block 1, the key
fn1:    ld a,h
        cp 4
        jr c,fn2
        srl h
        rr l
        ld a,c
        add a,4
        ld c,a
        jr fn1
fn2:    or c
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

;; loops_sound: the car on screen's own (the throttle, its engine's body, tyres, wind, grass, the crowd),
;; then the five loops' levels: up at once, down 8 (3 dB) a frame
loops_sound:
        push iy
        pop ix
        ;; the throttle: closed, a softer and quieter engine (its own drivers never lift)
        ld a,(snd_thr)
        ld b,a
        ld a,(demo)
        ld hl,count
        or (hl)
        ld a,1
        jr nz,ls_t
        ld a,(in_thr)
ls_t:   inc (ix+C_SPIN)                 ; (spinning: closed too)
        dec (ix+C_SPIN)
        jr z,ls_t0
        xor a
ls_t0:  cp b
        jr z,ls_t2
        ld (snd_thr),a
        or a
        ld hl,TL_OWN*256+BODY_TL        ; own_tl, the body's
        ld c,ENG_MOD
        jr nz,ls_t1
        ld hl,(TL_OWN+6)*256+BODY_TL+8
        ld c,ENG_MOD+10
        push hl
        push bc
        xor a
        ld (fx_att),a
        ld (fx_pan),a
        ld a,(ix+C_V+1)                 ; from speed, a pop in the exhaust
        cp 2
        ld hl,fx_pop
        call nc,fx_key
        pop bc
        pop hl
ls_t1:  ld a,h
        ld (own_tl),a
        ld d,&55                        ; (channel 8's second operator)
        ld e,l
        call fm2
        push bc
        ld e,(ix+C_NUM)                 ; how bright: the first operator's level
        ld d,0
        ld hl,fm_ops
        add hl,de
        ld a,(hl)
        add a,&40
        ld d,a
        pop bc
        ld e,c
        call fm2
ls_t2:  xor a
        ld (fx_pan),a
        ;; the tyres: sliding out, or braking hard
        ld hl,slide
        ld a,(hl)
        ld (hl),0
        or a
        jr z,ls_b
        ld a,18
        jr ls_s
ls_b:   ld a,(demo)
        ld hl,in_brk
        cp (hl)
        jr nc,ls_w
        ld a,(ix+C_V+1)
        cp 2
        jr c,ls_w
        ld a,34
ls_s:   ld d,L_SKID
        call want_a
ls_w:   ld l,(ix+C_V)                   ; the wind: more the faster
        ld h,(ix+C_V+1)
        call asr4
        ld a,WIND_TL
        sub l
        ld d,L_WIND
        call want_a
        ;; the crowd in the stands by the line, on their feet at the finish
        ld a,(ix+C_S+1)
        bit 7,a
        jr z,ls_c
        cpl
ls_c:   cp 28
        jr nc,ls_g
        add a,a
        add a,56
        ld b,a
        ld a,(finished)
        or a
        ld a,b
        jr z,ls_c1
        sub 24
ls_c1:  ld d,L_CRWD
        call want_a
ls_g:   ld l,(ix+C_D)                   ; off the road inside: the grass
        ld h,(ix+C_D+1)
        ld de,-GRASS_D
        add hl,de
        bit 7,h
        jr z,ls_o
        ld a,(ix+C_PIT)
        cp 2
        jr nc,ls_o
        ld a,(ix+C_V+1)
        or a
        jr z,ls_o
        ld a,12
        ld d,L_GRAS
        call want_a
ls_o:   ld hl,loop_w
        ld bc,NLOOP*256+5               ; C: the channel
lo1:    push bc
        ld a,(hl)                       ; asked for
        ld (hl),127
        inc hl
        ld e,(hl)                       ; its side
        push hl
        ld hl,loop_n-5
        ld b,0
        add hl,bc
        ld d,a
        ld a,(hl)                       ; now
        and d
        cp 127
        jr z,lo4                        ; silent, and to stay so
        ld a,(hl)
        add a,8
        cp d
        jr nc,lo2                       ; louder than that asked: at once
        ld d,a
        jr lo3
lo2:    ld a,e
        ld (fx_pan),a
lo3:    ld (hl),d
        ld a,d
        ld b,&80
        call fx_lev
lo4:    pop hl
        inc hl
        pop bc
        inc c
        djnz lo1
        ret

;; ---------------------------------------------------------------- the instruments
fm_ops: db 0,1,2,8,9,10,16,17,18        ; a channel's first operator (the second: + 3)
;; the engines: a fast attack, held, a quick release. The first operator, at half the pitch, bends
;; the second: the uneven beat of a V8; an IndyCar's twice as high
        if TRACK==0
ENG_MOD equ 14
fm_eng: db &20,&21, &23,&22, &40,ENG_MOD, &43,63, &60,&F0, &63,&F0, &80,&08, &83,&08, &E0,0, &E3,0
        db 6*2
fm_body: db &20,&21, &23,&21, &40,20, &43,63, &60,&F0, &63,&F0, &80,&08, &83,&08, &E0,1, &E3,0
        db 5*2
BODY_TL equ 14
        else
ENG_MOD equ 12
fm_eng: db &20,&20, &23,&21, &40,ENG_MOD, &43,63, &60,&F0, &63,&F0, &80,&08, &83,&08, &E0,0, &E3,0
        db 6*2
fm_body: db &20,&20, &23,&20, &40,18, &43,63, &60,&F0, &63,&F0, &80,&08, &83,&08, &E0,1, &E3,0
        db 5*2
BODY_TL equ 9
        endif
;; 81920 / each gear's top
        if TRACK==2
WIND_TL equ 106
gear_rec: db 8192000/(V_TOP*52), 8192000/(V_TOP*70), 8192000/(V_TOP*86), 81920/V_TOP
        else
WIND_TL equ 140
gear_rec: db 8192000/(V_TOP*40), 8192000/(V_TOP*54), 8192000/(V_TOP*66), 8192000/(V_TOP*78), 8192000/(V_TOP*89), 81920/V_TOP
        endif
;; the effects: the channel, the wave (128 + SWSND.BIN's), its pitch (44100 x 2^(octave - 1) x
;; (1 + f / 1024): f's low 7 bits x 2 + 1; the octave x 16 + f's high 3), its level
fx_crash:  db 0, 128, &71, &F1, 0       ; 13 kHz, as made
           db 1, 128, &01, &E1, 0       ; the octave down
           db 10, 128, &01, &F0, 0      ; both again a little lower: twice the size
           db 11, 128, &01, &E0, 0
           db 2, 129, &01, &F4, 4 
fx_knock:  db 3, 128, &01, &04, 10      ; the crash higher: a smaller one
fx_pop:    db 4, 132, &01, &F4, 14
fx_loops:  db 5, 130, &01, &F2, 0
           db 6, 131, &01, &F6, 0
           db 7, 131, &01, &F0, 0
           db 8, 133, &01, &F1, 0
           db 9, 131, &01, &D4, 0

snd_ay: db 0                            ; 1: the sound on the AY
snd_no: db 0                            ; (not 0: no OPL4)
s_down: db 0
snd_fr: db 0                            ; frames
snd_thr: db 2                           ; the throttle last frame (2: not set yet)
own_tl: db TL_OWN
slide:  db 0                            ; the car on screen slid this frame (move_player)
beep_t: db 0
cs_w:   dw 0
cs_dst: dw 0
cs_sgn: db 0
cs_pan: db 0
snd_cars: ds NCAR*2,63                  ; each car's level and side, as heard
CARS_END equ $ and &FF
loop_w: ds NLOOP*2,127                  ; the loops: the level and side asked for
loop_n: ds NLOOP,127                    ; and the level now
