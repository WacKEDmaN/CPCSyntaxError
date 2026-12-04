;; racer.asm - RACERMC: ULTRA RACER in machine code. A pseudo-3D road with solid 3D cars,
;; trees, rocks and signs: the card draws the whole picture each frame (ROAD_DRAW) and drives
;; the rivals (ROAD_MOVE); the Z80 runs the game: the car, the clock, the laps, the score,
;; the AY's engine and crashes.
;;   1 / 3: on the V9990, the CPC screen keeping the map (the car on it) and the score
;;   2 / 4: on the CPC screen (mode 0, double buffered)
;;   3, 4: the car drives itself
;; Moves go by the time gone (the firmware's 1/300 s), so the race runs at the same speed at
;; any frame rate. Load at &8000 after MEMORY &3FFF (RACERMC.BAS). Q: give up; M: the menu.

        org &8000
        jp start

        include "ub.inc"

NSEG    equ 400
NCAR    equ 6
C_ROAD_CARS  equ &D1
C_ROAD_DRAW  equ &D2
C_ROAD_STYLE equ &D3
C_ROAD_MOVE  equ &D4
C_TRACK_SET  equ &D0
TXT_SET_CURSOR      equ &BB75
GRA_MOVE_ABSOLUTE   equ &BBC0
GRA_LINE_ABSOLUTE   equ &BBF6
GRA_LINE_RELATIVE   equ &BBF9
GRA_SET_PEN         equ &BBDE
SCR_ACCESS          equ &BC59   ; A = 0 normal, 1 XOR
SOUND_QUEUE         equ &BCAA
SOUND_AMPL_ENVELOPE equ &BCBC

start:  push ix
        push iy
        ld (saved_sp),sp
        ld hl,models_stream     ; the models: card commands, each command, length, bytes
st_m:   ld a,(hl)
        or a
        jr z,st_track
        inc hl
        call cmd
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
st_mb:  ld a,(hl)               ; DE bytes (over 255 for the faces)
        call op
        inc hl
        dec de
        ld a,d
        or e
        jr nz,st_mb
        jr st_m
st_track:
        ld hl,track             ; the track: two TRACK_SETs of 200 segments
        ld de,0
        call send_track
        ld de,200
        call send_track
        ld a,1                  ; the AY's envelopes: 1 a chime dying away, 2 a crash
        ld hl,env_chime
        call SOUND_AMPL_ENVELOPE
        ld a,2
        ld hl,env_crash
        call SOUND_AMPL_ENVELOPE

;; ---------------------------------------------------------------- the title
title:  xor a
        call SCR_ACCESS
        ld a,1
        call SCR_SET_MODE
        ld hl,title_inks
        call set_inks
        ld hl,txt_title
        call prints
        ld hl,(hi)
        ld de,num_buf
        call num5
        ld hl,num_buf
        call print5
ti_key: call KM_WAIT_CHAR
        ld c,a
        and &DF
        cp 'M'
        jp z,quit
        cp 'Q'
        jp z,quit
        ld a,c
        sub '1'                 ; 0-3: keys 1-4
        cp 4
        jr nc,ti_key
        ld c,a
        srl a
        ld (auto),a             ; 3, 4: driving itself
        ld a,c
        and 1
        ld (screen),a           ; 1, 3: the V9990 (0); 2, 4: the canvas in mode 0 (1)
        or a
        call z,setup_v9990
        ld a,(screen)
        or a
        call nz,setup_cpc
        call race
        call race_end
        jp title

quit:   ld a,C_GFX_DBUF
        call cmd
        xor a
        call op
        xor a
        call SCR_ACCESS
        ld a,1
        call SCR_SET_MODE
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; send_track: HL -> 200 segments (4 bytes each), DE = the first: TRACK_SET. HL moves on
send_track:
        ld a,C_TRACK_SET
        call cmd
        ex de,hl
        call op16
        ex de,hl
        ld a,200
        call op
        ld de,800
stt1:   ld a,(hl)
        call op
        inc hl
        dec de
        ld a,d
        or e
        jr nz,stt1
        ret

;; ---------------------------------------------------------------- the screens
setup_v9990:
        call gfx_on
        ld a,1
        call gbuf
        ld hl,style_v9990
        ld e,11
        call cmd_block
        ld a,1                  ; the CPC screen: the score, the map
        call SCR_SET_MODE
        ld hl,title_inks
        call set_inks
        ld hl,txt_hud
        call prints
        ld a,2
        call GRA_SET_PEN
        ld ix,map_pts           ; the track, a point every 4 segments
        call map_xy
        call GRA_MOVE_ABSOLUTE
        ld b,99
sv_map: push bc
        ld de,4
        add ix,de
        call map_xy
        call GRA_LINE_ABSOLUTE
        pop bc
        djnz sv_map
        ld ix,map_pts           ; and back to the start
        call map_xy
        call GRA_LINE_ABSOLUTE
        ld a,1
        call SCR_ACCESS         ; XOR: the marker drawn twice is gone
        ld a,3
        call GRA_SET_PEN
        ld a,&FF
        ld (marker),a
        ret

setup_cpc:
        xor a
        call SCR_SET_MODE
        ld hl,race_inks
        call set_inks
        call canvas_setup
        ld a,C_CPC_FILL
        call cmd
        ld hl,0
        call op16
        ld hl,&4000
        call op16
        xor a
        call op
        ld a,&A9                ; CANVAS_TOUCH
        call cmd
        call show
        call show
        ld hl,style_cpc
        ld e,11
        jp cmd_block

;; map_xy: IX -> a map point: DE = x, HL = y
map_xy: ld e,(ix+0)
        ld d,(ix+1)
        ld l,(ix+2)
        ld h,(ix+3)
        ret

;; cmd_block: HL -> a command and its operands, E bytes in all
cmd_block:
        ld a,(hl)
        inc hl
        dec e
        call cmd
        jp opblk

;; ---------------------------------------------------------------- a race
race:   ld hl,0
        ld (seg),hl
        ld (px),hl
        ld (v),hl
        ld (score),hl
        xor a
        ld (frac),a
        ld (frames),a
        ld a,1
        ld (lap),a
        ld ix,cars              ; the rivals: spread out ahead, three lanes, each its speed
        ld b,0
rc_init:
        ld a,b
        add a,a                 ; seg = 10 + 14 i
        ld c,a
        add a,a
        add a,a
        sub c                   ; 6 i
        ld c,a
        ld a,b
        add a,a
        add a,a
        add a,a                 ; 8 i
        add a,c
        add a,10
        ld (ix+0),a
        ld (ix+1),0
        ld (ix+2),0
        ld a,b                  ; x: a lane, by i mod 3
        call mod3
        ld e,a
        ld d,0
        ld hl,lane_x
        add hl,de
        ld a,(hl)
        ld (ix+3),a
        ld a,b
        call mod3
        add a,4
        ld (ix+4),a             ; model 4-6
        ld a,b
        add a,a
        ld c,a
        add a,a
        add a,a
        add a,c                 ; 10 i
        add a,96
        ld (ix+5),a             ; speed
        ld de,6
        add ix,de
        inc b
        ld a,b
        cp NCAR
        jr nz,rc_init
        ld a,C_ROAD_CARS
        call cmd
        ld a,NCAR
        call op
        ld hl,cars
        ld e,NCAR*6
        call opblk
        call now
        ld hl,(clock)
        ld (last),hl
        ld hl,(clock)           ; the end: 40 s on
        ld de,40*300
        add hl,de
        ld (t_end),hl
        ld hl,(clock+2)
        ld de,0
        adc hl,de
        ld (t_end+2),hl
        call fps_reset

frame:  call now                ; dt: 50ths of a second gone, 1-8
        ld hl,(clock)
        ld de,(last)
        ld (last),hl
        or a
        sbc hl,de
        ld de,6
        call div16              ; HL / DE
        ld a,h
        or a
        jr nz,f_dt8
        ld a,l
        cp 9
        jr c,f_dt1
f_dt8:  ld a,8
f_dt1:  or a
        jr nz,f_dt2
        inc a
f_dt2:  ld (dt),a
        ;; the controls (the demo steers itself, against the bend ahead and the edge)
        ld a,(auto)
        or a
        jr z,f_keys
        ld hl,(seg)
        ld de,4
        add hl,de
        call seg_wrap
        call seg_ptr
        ld a,(hl)               ; the curve 4 ahead, x 2, + px / 40
        add a,a
        ld l,a
        rla
        sbc a,a
        ld h,a
        push hl
        ld hl,(px)
        ld c,40
        call div_s
        pop de
        add hl,de
        ld a,h
        or l
        jr z,f_k0
        bit 7,h
        ld a,1
        jr nz,f_kset            ; negative: right
        ld a,-1
        jr f_kset
f_k0:   xor a
f_kset: ld (k),a
        ld a,1
        ld (gas),a
        xor a
        ld (brake),a
        jr f_speed
f_keys: xor a
        ld (k),a
        ld (gas),a
        ld (brake),a
        ld a,K_LEFT
        call key
        jr nz,f_kl
        ld a,J_LEFT
        call key
        jr z,f_kr
f_kl:   ld a,-1
        ld (k),a
f_kr:   ld a,K_RIGHT
        call key
        jr nz,f_krr
        ld a,J_RIGHT
        call key
        jr z,f_ku
f_krr:  ld hl,k
        inc (hl)
f_ku:   ld a,K_UP
        call key
        jr nz,f_kuu
        ld a,J_UP
        call key
        jr nz,f_kuu
        ld a,J_FIRE1
        call key
        jr z,f_kd
f_kuu:  ld a,1
        ld (gas),a
f_kd:   ld a,K_DOWN
        call key
        jr nz,f_kdd
        ld a,J_DOWN
        call key
        jr z,f_speed
f_kdd:  ld a,1
        ld (brake),a
        ;; the speed: up 4 a 50th with the gas, down 2 without, down 8 braking; 180 the most,
        ;; 60 on the grass
f_speed:
        ld a,(dt)
        ld b,a
        ld hl,(v)
        ld a,(gas)
        or a
        jr z,f_coast
        ld e,b
        ld d,0
        add hl,de
        add hl,de
        add hl,de
        add hl,de
        jr f_brk
f_coast:
        ld e,b
        ld d,0
        or a
        sbc hl,de
        sbc hl,de
f_brk:  ld a,(brake)
        or a
        jr z,f_clamp
        ld a,b
        add a,a
        add a,a
        add a,a
        ld e,a
        ld d,0
        or a
        sbc hl,de
f_clamp:
        bit 7,h
        jr z,f_c1
        ld hl,0
f_c1:   push hl
        ld hl,(px)              ; on the grass: 60 at most
        call abs_hl
        ld de,291
        or a
        sbc hl,de
        ld de,180
        jr c,f_c2
        ld de,60
f_c2:   pop hl
        or a
        sbc hl,de
        add hl,de
        jr c,f_c3
        ex de,hl
f_c3:   ld (v),hl
        ;; across: steering, k x v x dt / 20; the bend pushing out, curve x (v^2/256) x dt / 128
        ld a,(dt)
        ld e,a
        ld hl,(v)
        call mul8               ; HL = v x dt
        ld c,20
        call div_s
        ld a,(k)
        or a
        jr z,f_st0
        bit 7,a
        jr z,f_st1
        call neg_hl
        jr f_st1
f_st0:  ld hl,0
f_st1:  push hl
        ld hl,(v)
        ld e,l
        call mul8               ; v^2
        ld l,h
        ld h,0                  ; / 256
        ld a,(dt)
        ld e,a
        call mul8
        push hl
        ld hl,(seg)
        call seg_ptr
        ld a,(hl)               ; the curve here
        pop hl
        or a
        jr z,f_cen0
        ld c,a
        bit 7,a
        jr z,f_cp
        neg
f_cp:   ld e,a
        call mul8               ; x |curve|
        ld a,7
f_sh:   srl h
        rr l
        dec a
        jr nz,f_sh
        bit 7,c
        call z,neg_hl           ; curve > 0 (right): pushed left
        jr f_cen1
f_cen0: ld hl,0
f_cen1: pop de
        add hl,de
        ld de,(px)
        add hl,de
        ld de,700               ; -700 .. 700
        call clamp_s
        ld (px),hl
        ;; along: frac += v x dt; whole segments on; a lap at the end of the track
        ld a,(dt)
        ld e,a
        ld hl,(v)
        call mul8
        ld a,(frac)
        ld e,a
        ld d,0
        add hl,de
        ld a,l
        ld (frac),a
        ld e,h
        ld d,0
        ld hl,(seg)
        add hl,de
        ld de,NSEG
        or a
        sbc hl,de
        jr c,f_nolap
        ld (seg),hl
        call new_lap
        ld a,(lap)
        cp 4
        ret z                   ; finished
        jr f_obj
f_nolap:
        add hl,de
        ld (seg),hl
        ;; something by the road here, and the car on it?
f_obj:  ld hl,(seg)
        call seg_ptr
        inc hl
        inc hl
        ld a,(hl)
        or a
        jr z,f_move
        inc hl
        ld a,(hl)               ; its place: x 16 into px's units
        ld l,a
        rla
        sbc a,a
        ld h,a
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,(px)
        or a
        sbc hl,de
        call abs_hl
        ld de,110
        or a
        sbc hl,de
        call c,crash
        ;; the rivals driven on by the card; a touch slows the car and pushes it aside
f_move: ld a,C_ROAD_MOVE
        call cmd
        ld a,(dt)
        call op
        ld hl,(seg)
        call op16
        ld a,(frac)
        call op
        ld hl,(px)
        call op16
        call idle
        ld bc,P_RES
        in a,(c)
        ld (hit_car),a
        in a,(c)
        ld (passes),a
        ld a,(hit_car)
        cp 255
        jr z,f_pass
        ld hl,(v)
        srl h
        rr l
        ld (v),hl
        ld a,(hit_car)          ; aside: away from the car's x x 4
        ld l,a
        ld h,0
        add hl,hl
        ld e,l
        add hl,hl
        add hl,de               ; x 6
        ld de,cars+3
        add hl,de
        ld a,(hl)
        ld l,a
        rla
        sbc a,a
        ld h,a
        add hl,hl
        add hl,hl
        ex de,hl
        ld hl,(px)
        or a
        sbc hl,de
        ld de,80
        bit 7,h
        jr z,f_push
        ld de,-80
f_push: ld hl,(px)
        add hl,de
        ld (px),hl
        ld hl,snd_bump
        call sound
f_pass: ld a,(passes)           ; 50 a car passed, less for being passed
        or a
        jr z,f_dist
        ld l,a
        rla
        sbc a,a
        ld h,a
        ld e,50
        call mul_s8
        call add_score
f_dist: ld a,(dt)               ; and the distance
        ld e,a
        ld hl,(v)
        call mul8
        ld l,h
        ld h,0
        call add_score
        ;; the picture
        ld a,C_ROAD_DRAW
        call cmd
        ld a,(screen)
        call op                 ; 0 the V9990, 1 the canvas in mode 0
        ld hl,(seg)
        call op16
        ld a,(frac)
        call op
        ld hl,(px)
        call op16
        ld a,3
        call op                 ; the player's car
        ld a,(k)
        add a,a
        add a,a
        add a,a
        call op                 ; steer
        ld a,(screen)
        or a
        jr nz,f_cpc
        call gflipq             ; the V9990's page (its 60 a second paces the next one)
        call hud_cpc            ; a piece of the score each frame
        call fps_count          ; once a second: the frame rate
        jr nc,f_sound
        ld hl,&010B
        call TXT_SET_CURSOR
        ld hl,txt_fps+1
        ld b,6
        call p5
        jr f_sound
f_cpc:  call fps_count
        jr nc,f_cpc1
        ld hl,(txt_fps+5)
        ld (hc_txt+16),hl
f_cpc1: call hud_canvas
        call show
f_sound:
        ld hl,frames
        inc (hl)
        ld a,(hl)
        and 7
        call z,engine
        ;; the clock
        call now
        ld hl,(clock+2)
        ld de,(t_end+2)
        or a
        sbc hl,de
        jr c,f_time_ok
        jr nz,f_out
        ld hl,(clock)
        ld de,(t_end)
        or a
        sbc hl,de
        jr nc,f_out
f_time_ok:
        ld a,(auto)
        or a
        jr z,f_q
        call KM_READ_CHAR       ; the demo: any key ends it
        jr c,f_give
        jp frame
f_q:    ld a,K_Q
        call key
        jp z,frame
f_give: xor a
        ld (lap),a
        ret
f_out:  ld hl,snd_out
        call sound
        ld a,&FF
        ld (lap),a
        ret

;; new_lap: 500 points, 25 s more, a chime; after the third: the time left x 100
new_lap:
        ld hl,lap
        inc (hl)
        ld hl,500
        call add_score
        ld hl,(t_end)
        ld de,25*300
        add hl,de
        ld (t_end),hl
        ld hl,(t_end+2)
        ld de,0
        adc hl,de
        ld (t_end+2),hl
        ld hl,snd_lap
        call sound
        ld a,(lap)
        cp 4
        ret nz
        call secs_left
        ld e,100
        call mul8
        jp add_score

crash:  ld hl,0
        ld (v),hl
        ld hl,(score)
        ld de,100
        or a
        sbc hl,de
        jr nc,cr1
        ld hl,0
cr1:    ld (score),hl
        ld hl,snd_crash
        jp sound

;; add_score: HL (signed) added, kept 0 .. 65535
add_score:
        bit 7,h
        jr nz,as_neg
        ld de,(score)
        add hl,de
        jr nc,as_set
        ld hl,65535
        jr as_set
as_neg: ex de,hl
        ld hl,(score)
        add hl,de
        jr c,as_set
        ld hl,0
as_set: ld (score),hl
        ret

;; engine: the AY's channel C at a pitch rising with the speed
engine: ld hl,(v)
        ld e,3
        call mul8
        ex de,hl
        ld hl,700
        or a
        sbc hl,de
        ld de,80
        or a
        sbc hl,de
        add hl,de
        jr nc,en1
        ex de,hl
en1:    ld (snd_engine+3),hl
        ld hl,snd_engine
;; sound: HL -> a SOUND QUEUE block (IX kept)
sound:  push ix
        call SOUND_QUEUE
        pop ix
        ret

;; ---------------------------------------------------------------- the score
;; hud_cpc: the score, the clock, the lap and the speed, and the car on the map
hud_cpc:
        ld a,(frames)           ; one piece a frame, so no frame waits for them all
        and 7
        jr z,hc_score
        cp 2
        jr z,hc_time
        cp 4
        jr z,hc_lap
        cp 6
        ret nz
        ld hl,(v)
        ld e,l
        ld d,h
        srl d
        rr e
        add hl,de               ; km/h: x 1.5
        ex de,hl
        ld hl,&0709
        jp hud_num
hc_score:
        ld hl,&0703
        ld de,(score)
        jp hud_num
hc_time:
        call secs_left
        ex de,hl
        ld hl,&0705
        jp hud_num
hc_lap: ld hl,&0507
        call TXT_SET_CURSOR
        ld a,(lap)
        add a,'0'
        call TXT_OUTPUT
        ld hl,(seg)             ; the map: a point every 4 segments
        srl h
        rr l
        srl h
        rr l
        ld a,l
        ld hl,marker
        cp (hl)
        ret z
        push af
        ld a,(hl)
        cp &FF
        call nz,draw_marker     ; the old one away (XOR)
        pop af
        ld (marker),a
;; draw_marker: a square at map point (marker)
draw_marker:
        ld a,(marker)
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        ld de,map_pts
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        dec de
        dec de
        dec de
        dec de
        dec hl
        dec hl
        dec hl
        dec hl
        call GRA_MOVE_ABSOLUTE
        ld de,8
        ld hl,0
        call GRA_LINE_RELATIVE
        ld de,0
        ld hl,8
        call GRA_LINE_RELATIVE
        ld de,-8
        ld hl,0
        call GRA_LINE_RELATIVE
        ld de,0
        ld hl,-8
        jp GRA_LINE_RELATIVE
;; hud_num: DE as 5 digits at column H, row L
hud_num:
        push de
        call TXT_SET_CURSOR
        pop hl
        ld de,num_buf
        call num5
        ld hl,num_buf
;; print5: the 5 characters at HL
print5: ld b,5
p5:     ld a,(hl)
        call TXT_OUTPUT
        inc hl
        djnz p5
        ret

;; hud_canvas: the score, the clock and the lap on the canvas (mode 0's 20 columns)
hud_canvas:
        ld hl,(score)
        ld de,hc_txt+1
        call num5
        call secs_left
        ld de,num_buf
        call num5
        ld hl,(num_buf+3)
        ld (hc_txt+8),hl
        ld a,(lap)
        add a,'0'
        ld (hc_txt+12),a
        ld a,C_CTEXT
        call cmd
        ld hl,hc_blk
        ld e,9
        call opblk
        ld hl,hc_txt
        ld e,19
        jp opblk
hc_blk: db 0                    ; mode 0
        dw 0,0
        db 15,255,0,1           ; ink 15, no background, font 0, size 1
hc_txt: db 18,"00000 T00 L1/3 00"

;; secs_left: HL = the seconds left on the clock (0 when out)
secs_left:
        call now
        ld hl,(t_end)
        ld de,(clock)
        or a
        sbc hl,de
        ex de,hl
        ld hl,(t_end+2)
        ld bc,(clock+2)
        sbc hl,bc
        jr nc,sl_ok
        ld hl,0
        ret
sl_ok:  ex de,hl
        ld de,300
        jp div16

;; ---------------------------------------------------------------- the end of a race
race_end:
        ld a,(screen)
        or a
        jr nz,re1
        ld a,C_GFX_DBUF
        call cmd
        xor a
        call op
        call idle
        call gfx_on             ; (a fresh V9990, then its display off)
        ld bc,&FF64
        ld a,8
        out (c),a
        dec c
        ld a,2
        out (c),a
re1:    xor a
        call SCR_ACCESS
        ld a,1
        call SCR_SET_MODE
        ld hl,title_inks
        call set_inks
        ld a,(lap)
        ld hl,txt_finished
        cp 4
        jr z,re2
        ld hl,txt_out
        cp &FF
        jr z,re2
        ld hl,txt_over
re2:    call prints
        ld hl,txt_score
        call prints
        ld hl,(score)
        ld de,(hi)
        or a
        sbc hl,de
        jr c,re3
        ld hl,(score)
        ld (hi),hl
re3:    ld hl,(score)
        ld de,num_buf
        call num5
        ld hl,num_buf
        call print5
        ld hl,txt_key
        call prints
        ld b,100                ; a moment, then a key
re4:    call vsync
        djnz re4
        call flushkeys
        jp KM_WAIT_CHAR

;; ---------------------------------------------------------------- arithmetic
;; now: (clock) = the firmware's 1/300 s count, 32 bits
now:    call KL_TIME_PLEASE
        ld (clock),hl
        ld (clock+2),de
        ret
;; seg_wrap: HL kept within 0 .. NSEG-1 (HL < 2 NSEG)
seg_wrap:
        ld de,NSEG
        or a
        sbc hl,de
        ret nc
        add hl,de
        ret
;; seg_ptr: HL = a segment -> HL -> its 4 bytes in the track
seg_ptr:
        add hl,hl
        add hl,hl
        ld de,track
        add hl,de
        ret
;; mul8: HL = HL x E (unsigned, kept to 16 bits)
mul8:   push bc
        ex de,hl                ; DE = the number
        ld a,l                  ; A = the multiplier
        ld hl,0
        ld b,8
m8:     add hl,hl
        rla
        jr nc,m8n
        add hl,de
m8n:    djnz m8
        pop bc
        ret
;; mul_s8: HL (signed) x E (unsigned)
mul_s8: bit 7,h
        jr z,mul8
        call neg_hl
        call mul8
        jr neg_hl
;; div16: HL = HL / DE (unsigned)
div16:  push bc
        ld b,h
        ld c,l
        ld hl,0
        ld a,16
d16:    sla c
        rl b
        adc hl,hl
        sbc hl,de
        jr nc,d16k
        add hl,de
        dec a
        jr nz,d16
        jr d16e
d16k:   inc c
        dec a
        jr nz,d16
d16e:   ld h,b
        ld l,c
        pop bc
        ret
;; div_s: HL = HL / C (HL signed, C unsigned; towards 0)
div_s:  ld e,c
        ld d,0
        bit 7,h
        jr z,div16
        call neg_hl
        call div16
;; neg_hl: HL = -HL
neg_hl: ld a,h
        cpl
        ld h,a
        ld a,l
        cpl
        ld l,a
        inc hl
        ret
abs_hl: bit 7,h
        ret z
        jr neg_hl
;; clamp_s: HL kept within -DE .. DE
clamp_s:
        bit 7,h
        jr nz,cs_neg
        or a
        sbc hl,de
        add hl,de
        ret c
        ex de,hl
        ret
cs_neg: call neg_hl
        call clamp_s
        jr neg_hl
;; mod3: A = A mod 3
mod3:   cp 3
        ret c
        sub 3
        jr mod3

;; ---------------------------------------------------------------- data
txt_title:
        db "ULTRA RACER (machine code)",13,10,13,10
        db "Three laps. Pass the cars, keep off the",13,10
        db "grass, and beat the clock.",13,10,13,10
        db "Cursor keys or joystick: steer, up (or",13,10
        db "fire) to go, down to brake. Q: give up.",13,10,13,10
        db "1  race on the V9990 (the map here)",13,10
        db "2  race on the CPC screen",13,10
        db "3, 4  the same, driving itself",13,10
        db "M  back to the menu",13,10,13,10
        db "Best score ",0
txt_hud:
        db "ULTRA RACER",13,10,13,10,"SCORE",13,10,13,10,"TIME",13,10,13,10
        db "LAP   / 3",13,10,13,10,"SPEED       km/h",0
txt_finished: db "FINISHED!",13,10,0
txt_out:      db "OUT OF TIME",13,10,0
txt_over:     db "RACE OVER",13,10,0
txt_score:    db 13,10,"Score ",0
txt_key:      db 13,10,13,10,"Press a key",0

lane_x: db -40,0,40
title_inks: db 1,24,20,6, 26,0,2,8, 10,12,14,16, 18,22,1,24, 1
race_inks:  db 11,23,18,9, 6,26,13,0, 2,24,8,3, 4,15,14,20, 11
;; ROAD_STYLE: screen, sky haze grass1 grass2 rumble1 rumble2 road1 road2 lane
style_v9990: db C_ROAD_STYLE, 0, &AF,&D7,&C4,&A4,&1C,&FF,&6D,&49,&FF
style_cpc:   db C_ROAD_STYLE, 1, 0,1,2,3,4,5,6,6,5

;; SOUND QUEUE blocks: channels (+&80 flush), volume envelope, tone envelope, period,
;; noise, volume, duration (1/100 s)
snd_engine: db &84,0,0
        dw 600
        db 0,5
        dw 12
snd_lap:    db &81,1,0
        dw 120
        db 0,15
        dw 25
snd_crash:  db &81,2,0
        dw 0
        db 20,15
        dw 40
snd_bump:   db &82,0,0
        dw 40
        db 6,13
        dw 8
snd_out:    db &81,1,0
        dw 900
        db 0,15
        dw 60
env_chime: db 1, 10,-1,3
env_crash: db 1, 15,-1,2

        include "racer_data.inc"

saved_sp: dw 0
hi:     dw 0
screen: db 0
auto:   db 0
seg:    dw 0
frac:   db 0
px:     dw 0
v:      dw 0
k:      db 0
gas:    db 0
brake:  db 0
dt:     db 0
lap:    db 0
score:  dw 0
frames: db 0
hit_car: db 0
passes: db 0
marker: db 0
clock:  ds 4
last:   dw 0
t_end:  ds 4
num_buf: ds 5
cars:   ds NCAR*6               ; ROAD_CARS: seg(2) frac x model speed
prog_end:
        assert prog_end < &A000
