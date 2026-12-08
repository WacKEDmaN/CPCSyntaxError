;; speedway.asm - SPEEDWAY 500: an oval race in 3D, in machine code. Two tracks, each its own
;; build (TRACK, set by the file that includes this one):
;;   swindy.asm (SWINDY.BIN), TRACK 0: the Indianapolis Motor Speedway's oval and IndyCars: two
;;     1 km straights, two short chutes, four turns banked 9 degrees, the yard of bricks on the
;;     start/finish line, grandstands, the Pagoda and the scoring pylon.
;;   swdayt.asm (SWDAYT.BIN), TRACK 1: Daytona International Speedway's tri-oval and NASCAR stock
;;     cars: turns banked 31 degrees, the tri-oval 18, the stands along the front stretch, the tower.
;; Each as it really is (its centreline from OpenStreetMap, tools/make_speedway.py). Eight cars.
;; The title's logo is sprite shapes 20-27 (SWART.BIN sends them first: tools/make_swlogo.py).
;;
;; The card does the 3D: the Z80 builds the track's mesh once (2048 vertices, 1536 faces: road,
;; apron, grass, the SAFER wall, the catch fence, the stands) into the card's 3D world (W_VERTS,
;; W_FACES), makes six textures (TEX_DEF), and sends the car models (MODEL_DEF / MODEL_FACES /
;; MODEL_UV). Then each frame: the camera (W_CAMERA), the sky and ground graded by height
;; (W_SKY), the whole world through the Z-buffer (W_DRAW: clipped, lit by the sun, hazed with
;; distance), the cars and buildings (W_MODEL), the dashboard (GTEXT), and the V9990's pages
;; flipped. The Z80 runs the race: the cars' physics, the rivals, the laps, the AY's engine, and
;; on the CPC's own screen a map of the track with every car on it and the order.
;;
;; Keys: cursor keys or joystick (up: throttle, down: brake), C: the camera (behind / cockpit),
;; Q: give up, M: the menu. Load at &4000 after MEMORY &3FFF (SPEEDWAY.BAS, the menu).

        org &4000
        jp start

        include "ub.inc"

;; the constants come before their first use: RASM takes -X as +X for an X defined later
        if TRACK==2
;; Bathurst's lap is 6.2 km (the ovals' 4 km): a speed unit is more there, a lap unit less
V_TOP   equ 730                 ; 290 km/h (a V8 Supercar down Conrod Straight)
GRIP    equ 44                  ; 1.7 g (its tightness: 2048 / the radius in metres)
        endif
        if TRACK==1
V_TOP   equ 1203                ; 195 mph (a stock car)
GRIP    equ 160                 ; the banking: about 190 mph through the turns, on the line
        endif
        if TRACK==0
V_TOP   equ 1450                ; 235 mph (an IndyCar)
GRIP    equ 225                 ; held up to about 220 mph through the turns
        endif
C_SPR_PUT equ &9B
        if TRACK==2
PIT_V   equ 151                 ; the pit lane's limit: 60 km/h
LIMP_V  equ 120                 ; out of fuel: what is left in the lines
        else
PIT_V   equ 370                 ; the pit lane's limit: 60 mph
LIMP_V  equ 300                 ; out of fuel: what is left in the lines (50 mph)
        endif
PIT_D   equ -360*16             ; the pit lane: down the middle of the paved infield by the main straight
SERVICE equ 1500                ; a stop: 5 s for the tyres, then the fuel (1/300 s)
K_P     equ 27
K_G     equ 52                  ; the gearbox: automatic / manual
K_Z     equ 71                  ; manual: down a gear
K_X     equ 63                  ; manual: up a gear
LOGO_ID equ 20                  ; the logo: shapes 20-27 (4 across, 2 down, 64 x 48 each)
LOGO_LO equ 24                  ; (its lower row)
STEER_IN  equ 34                ; the wheel turned 34/256 of a step a tick: full lock (16) in 0.4 s
STEER_OUT equ 91                ; back to the middle about three times as fast
WALL_D  equ (64-8)*16           ; the wall less half a car (units x 16)
        if TRACK==2
GRASS_D equ -72*16              ; the road course: off the road's left edge (1 m over): the grass
        else
GRASS_D equ -160*16             ; the apron's inner edge
        endif
FAR_D   equ -540*16
        if TRACK==2
CAR_LEN equ 59                  ; a car's length (lap units: 5.6 m)
        else
CAR_LEN equ 90                  ; a car's length (lap units: 5.6 m)
        endif
CAR_W   equ 15*16               ; its width (1.9 m)
        if TRACK==2
PASS_GAP equ 420                ; 40 m
        else
PASS_GAP equ 640                ; 40 m
        endif
PASS_W  equ 24*16               ; 3 m
PASS_MOVE equ 36*16
CAR_SCALE equ 45                ; 2.2 cm a model unit: 0.176 units x 256
SKY_KEY equ &E3                 ; the sky panoramas' see-through value
HAZE    equ &B3                 ; far things fade to it (G5 R4 B3)
        if TRACK==2
CRASH_DV equ 92                 ; running into a car this much faster: a spin (about 23 mph)
        else
CRASH_DV equ 140                ; running into a car this much faster: a spin (about 23 mph)
        endif
WALL_CRASH equ 48               ; into the wall this fast across (7.8 m/s): a spin
SPIN_T  equ 250                 ; a spin: 500 ticks (counted in twos)
NPUFF   equ 16                  ; smoke and sparks at once

NCAR        equ 8
NPT         equ 256             ; track points a lap
        if TRACK==2
NV_PT       equ 16              ; vertices a point (the profile's 8, the groove's 2, the kerbs' 2,
                                ; the inside fence's foot and top, the pit wall's foot and top)
        else
NV_PT       equ 10              ; vertices a point (the cross-section: the profile's 8, the groove's 2)
        endif
NV_PROF     equ 8               ; the profile's
GROOVE_W    equ 8               ; the groove: the racing line +- this (units: 2 m wide)
        if TRACK==2
NF_PT       equ 13              ; faces a point (the kerbs, the dirt, the inside fence, the pit wall)
        else
NF_PT       equ 8               ; faces a point
        endif
CAR_SIZE    equ 48

C_ZBUF_CLEAR equ &02
C_VIEWPORT  equ &03
C_SCREEN    equ &15
C_MEM_WRITE equ &80
C_TEX_DEF   equ &B4
C_W_VERTS   equ &D5
C_W_FACES   equ &D6
C_W_CAMERA  equ &D7
C_W_DRAW    equ &D8
C_W_SKY     equ &D9
C_W_MODEL   equ &DA
C_W_PATH    equ &DB
C_W_PMODEL  equ &DC
C_W_PCAMERA equ &DD
C_W_PSPRITE equ &DF

TXT_SET_CURSOR      equ &BB75
TXT_SET_PEN         equ &BB90
GRA_MOVE_ABSOLUTE   equ &BBC0
GRA_LINE_ABSOLUTE   equ &BBF6
GRA_PLOT_ABSOLUTE   equ &BBEA
GRA_SET_PEN         equ &BBDE
SCR_ACCESS          equ &BC59
MC_SOUND_REGISTER   equ &BD34
K_C     equ 62
K_A     equ 69
K_3     equ 57
K_4     equ 56
K_5     equ 49

;; a car (IX): its place on the lap, speed, place across the track, ...
C_S     equ 0               ; 2: the place on the lap (high byte: the point, low: the way to the next)
C_SF    equ 2               ; 1: below that
C_LAP   equ 3               ; 1: laps done
C_V     equ 4               ; 2: speed (place units a 1/300 s, x 256)
C_D     equ 6               ; 2: across the track (units x 16, + outwards)
C_DD    equ 8               ; 2: its change a 1/300 s
C_VMAX  equ 10              ; 2: a rival's top speed
C_LANE  equ 12              ; 2: a rival's move off its line (to pass)
C_FIN   equ 14              ; 1: its place at the finish (0 still racing)
C_SPIN  equ 15              ; 1: ticks of a spin left (a crash)
C_X     equ 16              ; 2, 2, 2: in the world
C_Y     equ 18
C_Z     equ 20
C_YAW   equ 22              ; 1: 256 a turn
C_ROLL  equ 23              ; 1
C_HEAD  equ 24              ; 2: the track's heading there (65536 a turn)
C_POS   equ 26              ; 1: its place in the race now
C_MAPX  equ 27              ; 2: where its dot is on the CPC's map (0: none)
C_MAPY  equ 29              ; 1 (y / 2)
C_K     equ 30              ; 1: the track's tightness there
C_SPYAW equ 31              ; 1: turned by a spin
C_TURNP equ 32              ; 2: a rival's slowing for the turns
C_SPARK equ 34              ; 1: ticks to the next puff of smoke
C_SIDE  equ 36              ; 1: passing: a car alongside set its lane this frame (that wins)
C_HOLD  equ 35              ; 1: from the grid: straight on in its lane until turn 1 is near
C_NUM   equ 37              ; 1: the car's number (0 the player): its box in the pits
C_FUEL  equ 38              ; 2: fuel left (65535 full: 32 laps)
C_WEAR  equ 40              ; 2: the tyres' wear (65535 worn out: about 26 laps)
C_PIT   equ 42              ; 1: 0 racing, 1 pitting next time by, 2 in the pit lane to its box,
                            ;    3 in its box (C_PT), 4 on its way out
C_PT    equ 43              ; 2: the stop's time left (1/300 s)
C_STOPS equ 45              ; 1: stops made
C_GEAR  equ 46              ; 1: its gear (1 - NGEAR)

start:  push ix
        push iy
        ld (saved_sp),sp
        call gfx_on             ; |GFX: B1, 256 x 212, 8 bits a dot
        ld a,C_DRAW_RESET
        call cmd
        ld a,C_SCREEN           ; the HDMI output: the V9990's picture, 720x576
        call cmd
        xor a
        call op
        xor a
        call op
        ld a,C_VIEWPORT         ; the whole picture
        call cmd
        ld hl,vp_all
        ld e,8
        call opblk
        ld a,1
        call gbuf               ; two pages: drawn into the hidden one, flipped
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        call make_rows
        call font_copy
        call cpc_title          ; the CPC's screen: the title while the card is set up
        call send_models
        call send_path
        call make_textures
        call build_track
        call env_setup
        ld a,5
        ld (laps),a

;; ---------------------------------------------------------------- the title (attract mode)
title:  call flushkeys
        call cpc_title
        call grid                       ; the cars on the grid, the rivals driving themselves
        ld hl,cars+CAR_SIZE*3           ; the engine and the knocks heard: the car on screen
        ld (snd_car),hl
        ld a,1
        ld (demo),a
        call fps_reset
        call ticks
        ld (t_last),hl
ti_loop:
        call frame_time
        call move_all
        ld ix,cars+CAR_SIZE*3           ; the camera follows a rival (and the sound: snd_car)
        call camera_chase
        call draw_world
        call draw_title_text
        call gflipq
        call engine_sound
        call show_fps
        call gear_keys                  ; (G: automatic or manual, on the title too)
        ld a,K_SPACE
        call key
        jp nz,race
        ld a,J_FIRE1
        call key
        jr nz,race
        ld hl,lap_keys                  ; 1-5: 5, 10, 50, 100 or 200 laps (and the rivals harder)
        ld b,5
ti_k:   ld a,(hl)
        call key
        jr nz,ti_kd
        inc hl
        inc hl
        djnz ti_k
        jr ti_kn
ti_kd:  inc hl
        ld a,(hl)
        ld c,a
        ld a,5
        sub b
        ld (diff),a
        jr ti_laps
ti_kn:
        ld a,K_Q
        call key
        jp nz,quit
        ld a,K_M
        call key
        jp nz,quit
        jr ti_loop
ti_laps:
        ld a,c
        ld (laps),a
        call cpc_title
        jr ti_loop

;; ---------------------------------------------------------------- the race
race:   call flushkeys
        xor a
        ld (demo),a
        ld (finished),a
        ld (cam_mode),a
        call grid
        ld hl,cars                      ; the player's engine and knocks
        ld (snd_car),hl
        call cpc_race                   ; the map and the order on the CPC's screen
        call cpc_heads                  ; and the race's time, the best lap, the last ten laps
        ;; the start: the lights, the cars held
        ld a,4
        ld (count),a
rc_cnt: call ticks
        ld (t_last),hl
        ld (t_count),hl
rc_cw:  call frame_time
        call gear_keys
        call place_all
        ld ix,cars
        call camera_now
        call draw_world
        call draw_count
        call gflipq
        call engine_sound
        call ticks
        ld de,(t_count)
        or a
        sbc hl,de
        ld de,300
        or a
        sbc hl,de
        jr c,rc_cw
        ld a,(count)
        dec a
        ld (count),a
        jr nz,rc_cnt
        call ticks
        ld (t_last),hl
        ld hl,0
        ld (best),hl
        ld (lastlap),hl
        ld (lap_t),hl
        ld (race_t),hl
        xor a
        ld (race_th),a
        ld (hist_n),a
        ld (hist_dirty),a
        dec hl
        ld (best_shown),hl              ; (-1: nothing shown yet)
        call fps_reset
        ld hl,0
        ld (steer_fx),hl                ; the wheel in the middle
        xor a
        ld (in_steer),a
        ld a,15                         ; "GO" shown for a while
        ld (go_t),a
rc_loop:
        call frame_time
        call player_input
        call move_all
        call order
        ld ix,cars
        call camera_now
        call draw_world
        call draw_hud
        call gflipq
        call engine_sound
        call map_update
        call cpc_times
        call show_fps
        ld a,K_Q
        call key
        jp nz,title
        ld a,K_M
        call key
        jp nz,quit
        ld a,(finished)
        or a
        jr z,rc_loop
        ;; the player is home: the result (the race goes on behind it, the player's car driving
        ;; itself) until SPACE or fire, after two seconds
        call cpc_final
        ld hl,0
        ld (end_t),hl
rc_end: call frame_time
        ld a,1
        ld (demo),a
        call move_all
        call order
        ld ix,cars
        call camera_now
        call draw_world
        call draw_result
        call gflipq
        call engine_sound
        call map_update
        call cpc_times
        ld hl,(end_t)
        inc hl
        ld (end_t),hl
        ld de,-50
        add hl,de
        jr nc,rc_end
        ld a,K_SPACE
        call key
        jp nz,title
        ld a,J_FIRE1
        call key
        jp nz,title
        ld a,K_Q
        call key
        jp nz,title
        jr rc_end

quit:   call sound_off
        call flushkeys
        ld a,C_DRAW_RESET
        call cmd
        xor a
        call gbuf
        ld sp,(saved_sp)
        pop iy
        pop ix
        ret

;; ---------------------------------------------------------------- time
;; frame_time: dt = the 1/300 s gone since the last frame (1-40: real time down to 7.5 frames
;; a second)
frame_time:
        call ticks
        ld de,(t_last)
        ld (t_last),hl
        or a
        sbc hl,de
        ld a,h
        or a
        jr nz,ft_big
        ld a,l
        cp 41
        jr c,ft_ok
ft_big: ld a,40
ft_ok:  or a
        jr nz,ft_nz
        inc a
ft_nz:  ld (dt),a
        ld hl,clk_acc                   ; the race clocks, in tenths of a second
        add a,(hl)
rk1:    cp 30
        jr c,rk2
        sub 30
        push af
        ld hl,(lap_t)
        inc hl
        ld (lap_t),hl
        ld a,(finished)
        or a
        jr nz,rk3
        ld hl,(race_t)
        inc hl
        ld (race_t),hl
        ld a,h
        or l
        jr nz,rk3
        ld hl,race_th                   ; (24 bits: over 109 minutes)
        inc (hl)
rk3:    pop af
        jr rk1
rk2:    ld (clk_acc),a
        ret

;; ---------------------------------------------------------------- the grid
;; grid: the cars in rows of three behind the line, the player in the third row
grid:   ld hl,puffs                     ; no smoke left over
        ld b,NPUFF*8
gr0:    ld (hl),0
        inc hl
        djnz gr0
        ld ix,cars
        ld iy,grid_tab
        ld b,NCAR
        ld c,0                          ; the car's number
gr1:    push bc
        ld l,(iy+0)
        ld h,(iy+1)
        ld (ix+C_S),l
        ld (ix+C_S+1),h
        ld l,(iy+2)
        ld h,(iy+3)
        ld (ix+C_D),l
        ld (ix+C_D+1),h
        xor a
        ld (ix+C_SF),a
        ld (ix+C_LAP),a
        ld (ix+C_V),a
        ld (ix+C_V+1),a
        ld (ix+C_DD),a
        ld (ix+C_DD+1),a
        ld (ix+C_LANE),a
        ld (ix+C_LANE+1),a
        ld (ix+C_FIN),a
        ld (ix+C_SPIN),a
        inc a
        ld (ix+C_HOLD),a                ; (1: straight on from the grid)
        ld (ix+C_GEAR),a                ; (first gear)
        dec a
        ld (ix+C_MAPX),a
        ld (ix+C_MAPX+1),a
        ld a,c
        ld (ix+C_POS),a
        ld l,(iy+4)                     ; a rival's top speed
        ld h,(iy+5)
        ld (ix+C_VMAX),l
        ld (ix+C_VMAX+1),h
        ld l,(iy+6)                     ; and its slowing in the turns
        ld h,(iy+7)
        ld (ix+C_TURNP),l
        ld (ix+C_TURNP+1),h
        xor a
        ld (ix+C_SPYAW),a
        ld (ix+C_SPARK),a
        ld (ix+C_WEAR),a
        ld (ix+C_WEAR+1),a
        ld (ix+C_PIT),a
        ld (ix+C_STOPS),a
        ld (ix+C_NUM),c
        dec a
        ld (ix+C_FUEL),a
        ld (ix+C_FUEL+1),a
        ifdef FUEL_TEST
        ld (ix+C_FUEL+1),&20             ; (a test: the tanks nearly empty)
        endif
        ld de,8
        add iy,de
        ld de,CAR_SIZE
        add ix,de
        pop bc
        inc c
        dec b
        jp nz,gr1
        ld a,1
        ld (fin_next),a
        xor a
        ld (finished),a
        ld a,&FF                        ; the grid is lap -1: the line crossed once to start
        ld (cars+C_LAP),a
        ld hl,cars+CAR_SIZE+C_LAP
        ld de,CAR_SIZE
        ld b,NCAR-1
gr2:    ld (hl),a
        add hl,de
        djnz gr2
        call place_all
        ret
;; s (2), d (2), top speed (2), slowing in the turns (2) for each car: the player (car 0) is
;; in the third row
grid_tab:                               ; rows 35 m apart, each in echelon: the inside car first,
        if TRACK==2                     ; (the middle 7.5 m back, the outside 15 m)
        dw -1100, 640, 718, 70          ; the player (on autopilot)
        dw -367, 640, 730, 56
        dw -288, 0, 726, 112
        dw -210, -640, 724, 48
        dw -734, 640, 728, 96
        dw -655, 0, 716, 40
        dw -577, -640, 720, 128
        dw -1021, 0, 712, 80
        endif
        if TRACK==1
        dw -1680, 640, 1188, 70         ; the player (on autopilot)
        dw -560, 640, 1203, 56
        dw -440, 0, 1195, 112
        dw -320, -640, 1192, 48
        dw -1120, 640, 1200, 96
        dw -1000, 0, 1180, 40
        dw -880, -640, 1186, 128
        dw -1560, 0, 1172, 80
        endif
        if TRACK==0
        dw -1680, 640, 1430, 90         ; the player (on autopilot)
        dw -560, 640, 1450, 70
        dw -440, 0, 1440, 140
        dw -320, -640, 1436, 60
        dw -1120, 640, 1446, 120
        dw -1000, 0, 1420, 50
        dw -880, -640, 1428, 160
        dw -1560, 0, 1412, 100
        endif

;; ---------------------------------------------------------------- the player's controls
player_input:
        ld ix,cars
        xor a
        ld (in_thr),a
        ld (in_brk),a
        ld (in_steer),a
        ld a,K_UP
        call key
        jr nz,pi_t
        ld a,J_UP
        call key
        jr nz,pi_t
        ld a,J_FIRE1
        call key
        jr z,pi_b
pi_t:   ld a,1
        ld (in_thr),a
pi_b:   ld a,K_DOWN
        call key
        jr nz,pi_b1
        ld a,J_DOWN
        call key
        jr z,pi_l
pi_b1:  ld a,1
        ld (in_brk),a
pi_l:   xor a
        ld (st_want),a                  ; the way the keys turn the wheel: -1 left, 1 right, 0 none
        ld a,K_LEFT
        call key
        jr nz,pi_l1
        ld a,J_LEFT
        call key
        jr z,pi_r
pi_l1:  ld a,-1
        ld (st_want),a
pi_r:   ld a,K_RIGHT
        call key
        jr nz,pi_r1
        ld a,J_RIGHT
        call key
        jr z,pi_w
pi_r1:  ld hl,st_want
        inc (hl)
pi_w:   call steer_wheel
        ld a,K_P                        ; P: pit next time by (again: not)
        call key
        ld hl,p_down
        jr z,pi_p0
        ld a,(hl)
        or a
        jr nz,pi_a
        ld (hl),1
        ld a,(cars+C_PIT)
        cp 2
        jr nc,pi_a
        xor 1
        ld (cars+C_PIT),a
        jr pi_a
pi_p0:  ld (hl),0
pi_a:   call gear_keys
        ld a,K_A                        ; the autopilot: on the key going down
        call key
        ld hl,a_down
        jr z,pi_a0
        ld a,(hl)
        or a
        jr nz,pi_c
        ld (hl),1
        ld a,(demo)
        xor 1
        ld (demo),a
        jr pi_c
pi_a0:  ld (hl),0
pi_c:   ld a,K_C                        ; the camera: on the key going down
        call key
        ld hl,c_down
        jr z,pi_c0
        ld a,(hl)
        or a
        ret nz
        ld (hl),1
        ld a,(cam_mode)
        xor 1
        ld (cam_mode),a
        ret
pi_c0:  ld (hl),0
        ret

;; steer_wheel: the wheel (steer_fx: 256 a step, 16 steps each way) turned by dt towards the
;; way held, STEER_IN a tick (full lock in about 0.4 s), or back towards the middle STEER_OUT a
;; tick (about 0.15 s) when let go or turned the other way; in_steer = its step, -16 .. 16
steer_wheel:
        ld a,(st_want)
        ld de,0                         ; DE = where the wheel is going
        ld c,STEER_OUT                  ; C = how fast, a tick
        or a
        jr z,sw_go
        ld de,4096
        bit 7,a
        jr z,sw_dir
        ld de,-4096
sw_dir: ld hl,(steer_fx)
        ld a,h
        or l
        jr z,sw_in                      ; from the middle: turning in
        ld a,h
        xor d
        and &80
        jr nz,sw_go                     ; the other way: back to the middle first, fast
sw_in:  ld c,STEER_IN
sw_go:  ld a,(dt)
        ld b,a
        ld hl,0
        ld a,c
sw_m:   add a,l                         ; HL = C x dt
        ld l,a
        ld a,0
        adc a,h
        ld h,a
        ld a,c
        djnz sw_m
        push hl                         ; the step
        ex de,hl                        ; HL = the target
        ld de,(steer_fx)
        or a
        sbc hl,de                       ; HL = the way to go (target - now)
        pop bc                          ; BC = the step
        bit 7,h
        jr nz,sw_neg
        or a
        sbc hl,bc
        jr c,sw_there                   ; less than a step: there
        ex de,hl
        add hl,bc                       ; now + step
        jr sw_set
sw_neg: add hl,bc
        jr c,sw_there                   ; (-way <= step: there)
        ex de,hl
        or a
        sbc hl,bc                       ; now - step
        jr sw_set
sw_there:
        ld a,(st_want)
        ld hl,0
        or a
        jr z,sw_set
        ld hl,4096
        bit 7,a
        jr z,sw_set
        ld hl,-4096
sw_set: ld (steer_fx),hl
        bit 7,h
        jr z,sw_hi
        ld de,255                       ; (to the step towards the middle: left as strong as right)
        add hl,de
sw_hi:  ld a,h
        ld (in_steer),a                 ; its step, -16 .. 16
        ret

;; ---------------------------------------------------------------- moving the cars
;; move_all: every car on by dt, then the knocks between them, then where each is in the world
move_all:
        call catchup_prep
        ld ix,cars
        ld b,NCAR
ma1:    push bc
        call pit_step
        call gear_auto
        pop bc
        push bc
        ld a,b
        cp NCAR
        jr nz,ma_ai                     ; a rival
        ld a,(demo)
        or a
        jr nz,ma_ai                     ; the player's car driving itself
        ld a,(cars+C_PIT)
        cp 2
        jr nc,ma_ai                     ; (and down the pit lane)
        call move_player
        jr ma_n
ma_ai:  call move_rival
ma_n:   call spin_step
        call move_on
        ld de,CAR_SIZE
        add ix,de
        pop bc
        djnz ma1
        call knocks
        call puffs_age
place_all:
        ld ix,cars
        ld b,NCAR
pa1:    push bc
        call place_car
        ld de,CAR_SIZE
        add ix,de
        pop bc
        djnz pa1
        ret

;; tightness: A = the track's tightness at car IX (0 on a straight)
tightness:
        ld l,(ix+C_S+1)
        ld h,0
        ld de,trk_k
        add hl,de
        ld a,(hl)
        ld (ix+C_K),a
        ret

;; demand: HL = how hard car IX is pushed outwards: (v / 16)^2 x k / 4096, less on the
;; outside of the turn (a bigger radius), more on the inside
demand: call tightness
        or a
        jr nz,de1
        ld hl,0
        ret
de1:    ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        call asr4                       ; v / 16 (0-127)
        ld a,l
        ld e,l
        call mul8x8                     ; (v/16)^2
        if TRACK<2
        call asr4
        endif
        ld a,(ix+C_K)
        call mul16x8u                   ; AHL = that x k
        ld l,h
        ld h,a                          ; / 256
        push hl
        ld l,(ix+C_D)                   ; the line: d outwards (units / 8) x k / 32768 of it
        ld h,(ix+C_D+1)
        if TRACK==2
        call turn_neg                   ; (outwards in a right-hand turn: to the left)
        endif
        call asr7
        ld a,(ix+C_K)
        call smul16x8u
        ex de,hl
        pop hl
        push hl
        call smul16x16_15
        ex de,hl
        pop hl
        or a
        sbc hl,de
        ret

;; move_player: the player's car (IX) from the keys
;; (all of it once a frame for the frame's dt ticks: a step a tick cost the Z80 most of a frame)
move_player:
        ld (ix+C_HOLD),0                ; (the autopilot, turned on later, steers at once)
        ;; speed: throttle towards the top, brake, or roll
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        ld a,(ix+C_SPIN)
        or a
        jr nz,mp_roll                   ; spinning: no power
        ld a,(in_brk)
        or a
        jr nz,mp_brake
        ld a,(in_thr)
        or a
        jr z,mp_roll
        call gear_lim                   ; g_top: this gear's top (top gear: p_top)
        push hl                         ; v + ((top - v) / 2^(the gear's shift) + 1) x dt, at most
        ex de,hl                        ; the top; in too high a gear for the speed: + dt only
        ld hl,(g_top)
        or a
        sbc hl,de
        jr c,mp_over
        call gear_shr
        call gear_bog
        inc hl
        ld a,(dt)
        call mul16x8u
        pop de
        add hl,de
        push hl
        ld de,(g_top)
        scf
        sbc hl,de                       ; (carry: v <= the top)
        pop hl
        jr c,mp_v
        ld hl,(g_top)
        jr mp_v
mp_over:
        pop hl
        jr mp_roll
mp_brake:
        ld a,(dt)                       ; 2 a tick
        add a,a
        ld e,a
        ld d,0
        or a
        sbc hl,de
        jr nc,mp_v
        ld hl,0
        jr mp_v
mp_roll:
        push hl                         ; v - (v / 2048 + 1) x dt (spinning: v / 512 more)
        call asr11
        inc hl
        ld a,(ix+C_SPIN)
        or a
        jr z,mp_r1
        ex de,hl
        pop hl
        push hl
        push de
        call asr9
        pop de
        add hl,de
mp_r1:  ld a,(dt)
        call mul16x8u
        ex de,hl
        pop hl
        or a
        sbc hl,de
        jr nc,mp_v
        ld hl,0
mp_v:   ld (ix+C_V),l
        ld (ix+C_V+1),h
        ;; across: the push outwards in the turns and the steering, a force a tick; dd goes towards
        ;; 8 x that (a tick takes away dd / 8): by 1 - (7/8)^dt of the way (damp_tab)
        call demand
        call grip_now
        add hl,de
        bit 7,h
        jr z,mp_dr
        ld hl,0                         ; held: no slide
mp_dr:  call asr2
        if TRACK==2
        call turn_neg                   ; a right-hand turn: pushed to the left
        endif
        ld a,(ix+C_SPIN)                ; spinning: no steering
        or a
        jr nz,mp_sn
        ld a,(in_steer)
        or a
        jr z,mp_sn
        push hl                         ; steering: by more at speed, and by how far the wheel is turned
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        call asr7
        ld de,4
        add hl,de                       ; 4-16 at full lock
        ld a,(in_steer)
        bit 7,a
        jr z,mp_sa
        neg
mp_sa:  cp 16
        ld b,255
        jr nc,mp_sf                     ; full lock: x 255/256
        add a,a
        add a,a
        add a,a
        add a,a
        ld b,a                          ; else x steps/16
mp_sf:  ld a,b
        call smul16x8u_256
        ld a,(in_steer)
        bit 7,a
        call nz,neghl
        ex de,hl
        pop hl
        add hl,de
mp_sn:  add hl,hl
        add hl,hl
        add hl,hl                       ; where dd goes
        ld e,(ix+C_DD)
        ld d,(ix+C_DD+1)
        or a
        sbc hl,de
        push hl
        ld a,(dt)
        ld l,a
        ld h,0
        ld de,damp_tab
        add hl,de
        ld a,(hl)
        pop hl
        call smul16x8u_256
        ld e,(ix+C_DD)
        ld d,(ix+C_DD+1)
        add hl,de
        ld (ix+C_DD),l
        ld (ix+C_DD+1),h
        jp across
        if TRACK==2
;; turn_neg: HL negated where the road course turns right (trk_sgn) at car IX (DE kept)
turn_neg:
        push de
        push hl
        ld e,(ix+C_S+1)
        ld d,0
        ld hl,trk_sgn
        add hl,de
        ld a,(hl)
        pop hl
        pop de
        or a
        ret z
        jp neghl
        endif
        if TRACK==2
;; Bathurst's trees: eight lists on the card (a W_SPRITEX each: the gum in slot 12, the pine in
;; 13), one for each 32 points, recorded by SWART.BIN with the logo (tools/make_speedway.py)
;; trees_draw: the lists for the camera's 32 points, the ones behind and the two ahead
trees_draw:
        ld a,(ix+C_S+1)
        rlca
        rlca
        rlca
        dec a
        and 7
        ld b,4
td1:    push bc
        push af
        ld a,C_LIST_RUN
        call cmd
        pop af
        push af
        call op
        pop af
        inc a
        and 7
        pop bc
        djnz td1
        ret
;; far_lim: DE = how far inside car IX can go: the pit lane's fence (in the lane, or by the pits
;; beyond the wall's ends), the pit wall (racing past it), else the fence (less half a car)
far_lim:
        push hl
        ld l,(ix+C_S+1)
        ld h,0
        ld de,trk_stand
        add hl,de
        ld c,(hl)
        pop hl
        ld de,-432*16
        ld a,(ix+C_PIT)
        cp 2
        ret nc
        bit 2,c
        ld de,-58*16
        ret nz
        bit 1,c
        ld de,-432*16
        ret nz
        ld de,-192*16
        ret
        endif
;; damp_tab: 256 x (1 - (7/8)^dt), dt 0-40
damp_tab:
        db 0,32,60,84,106,125,141,155,168,179,189,197,204,211,217,221,226,230,233,236,238,240,242,244,246,247,248,249,250,251,251,252,252,253,253,254,254,254,254,255,255

;; move_rival: a rival (IX) drives its line, faster on the straights, and moves over to pass
move_rival:
        call tightness
        if TRACK==2
        ld l,(ix+C_S+1)                 ; the road course: the speed for what is just ahead, less
        inc l                           ; each driver's own margin in the turns, at most its top
        ld h,0
        ld de,trk_vt
        add hl,de
        ld a,(hl)
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        ld a,(ix+C_K)
        or a
        jr z,mr_rd
        ld e,(ix+C_TURNP)
        srl e
        srl e
        ld d,0
        or a
        sbc hl,de
mr_rd:  ld e,(ix+C_VMAX)
        ld d,(ix+C_VMAX+1)
        or a
        sbc hl,de
        add hl,de
        jp c,mr_vt
        ex de,hl
        jp mr_vt
        endif
        ld l,(ix+C_VMAX)
        ld h,(ix+C_VMAX+1)
        or a
        jr z,mr_vt
        ld e,(ix+C_TURNP)               ; in the turns: slower, each by its own
        ld d,(ix+C_TURNP+1)
        or a
        sbc hl,de
mr_vt:  ld a,(ix+C_SPIN)
        or a
        jr z,mr_vt2
        ld hl,0                         ; spinning: down to nothing
mr_vt2: ld a,h                          ; (spinning: none of this)
        or l
        jr z,mr_vs
        push hl
        call is_player                  ; (the player's car on autopilot: as it is)
        pop hl
        jr z,mr_vs
        ld a,(diff)                     ; the laps chosen: faster rivals for longer races
        ld e,a
        ld d,0
        push hl
        ld hl,diff_add
        add hl,de
        ld e,(hl)
        pop hl
        add hl,de
        ;; catching up: well behind the player (over 1/16 lap): up to 40 more; well ahead: up to
        ;; 28 less (laps and 1/256ths of a lap)
        push hl
        ld a,(ix+C_LAP)
        inc a
        ld h,a
        ld l,(ix+C_S+1)
        ld de,(p_prog)
        or a
        sbc hl,de                       ; its lead over the player
        bit 7,h
        jr z,mr_ah
        call neghl
        ld de,-16
        add hl,de
        jr nc,mr_cz
        srl h
        rr l
        ld a,h
        or a
        jr nz,mr_bm
        ld a,l
        cp 40
        jr c,mr_bb
mr_bm:  ld a,40
mr_bb:  ld e,a
        ld d,0
        pop hl
        add hl,de
        jr mr_vs
mr_ah:  ld de,-16
        add hl,de
        jr nc,mr_cz
        srl h
        rr l
        ld a,h
        or a
        jr nz,mr_am
        ld a,l
        cp 28
        jr c,mr_ab
mr_am:  ld a,28
mr_ab:  ld e,a
        ld d,0
        pop hl
        or a
        sbc hl,de
        jr mr_vs
mr_cz:  pop hl
mr_vs:  ld (vt),hl
        call pit_vt
        ld l,(ix+C_V)                   ; once a frame for dt ticks
        ld h,(ix+C_V+1)
        ld de,(vt)
        or a
        sbc hl,de
        add hl,de
        jr nc,mr_slow
        push hl                         ; under: v + ((vt - v) / 1024 + 1) x dt, at most vt
        ex de,hl
        or a
        sbc hl,de
        call asr10
        inc hl
        ld a,(dt)
        call mul16x8u
        pop de
        add hl,de
        ld de,(vt)
        push hl
        or a
        sbc hl,de
        pop hl
        jr c,mr_v
        ex de,hl
        jr mr_v
mr_slow:
        ld a,(ix+C_SPIN)                ; over: 4 a tick (spinning 6)
        or a
        ld a,(dt)
        jr z,mr_s4
        ld c,a
        add a,a
        add a,c
        add a,a
        jr mr_s5
mr_s4:  add a,a
        add a,a
mr_s5:  ld e,a
        ld d,0
        or a
        sbc hl,de
        jr nc,mr_v
        ld hl,0
mr_v:   ld (ix+C_V),l
        ld (ix+C_V+1),h
        ;; from the grid: straight on in its lane until the track bends a point ahead (turn 1)
        ld a,(ix+C_HOLD)
        or a
        jr z,mr_line
        ld l,(ix+C_S+1)
        inc l
        ld h,0
        ld de,trk_k
        add hl,de
        ld a,(hl)
        or a
        jr nz,mr_free
        ld l,(ix+C_D)                   ; its own place across: no steering
        ld h,(ix+C_D+1)
        jr mr_tgt
mr_free:
        xor a
        ld (ix+C_HOLD),a
mr_line:
        ld a,(ix+C_PIT)                 ; in the pit lane: down its middle
        cp 2
        jr c,mr_ln2
        ld hl,PIT_D
        jp mr_tgt
mr_ln2:
        ;; the line: trk_line (units / 4) x 64 = units x 16, plus the move to pass
        ld l,(ix+C_S+1)
        ld h,0
        ld de,trk_line
        add hl,de
        ld a,(hl)
        ld l,a
        rla
        sbc a,a
        ld h,a
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl                       ; x 64
        ld e,(ix+C_LANE)
        ld d,(ix+C_LANE+1)
        add hl,de
        if TRACK==2
        push hl                         ; the road course: never past the left kerb either (7 m
        ld de,56*16                     ; from the middle: the car's side on it)
        add hl,de
        bit 7,h
        pop hl
        jr z,mr_kl
        ld hl,-56*16
mr_kl:
        endif
        push hl                         ; never nearer the wall than a metre
        ld de,WALL_D-8*16
        or a
        sbc hl,de
        pop hl
        jp m,mr_tgt
        ld hl,WALL_D-8*16
mr_tgt:
        ;; steer towards it: dd = (target - d) / 8 (not while spinning: it slides on)
        ld e,(ix+C_D)
        ld d,(ix+C_D+1)
        or a
        sbc hl,de
        call asr3
        ld a,(ix+C_SPIN)
        or a
        jr nz,mr_nos
        ld (ix+C_DD),l
        ld (ix+C_DD+1),h
mr_nos:
        ;; the move to pass dies away
        ld l,(ix+C_LANE)
        ld h,(ix+C_LANE+1)
        push hl
        call asr6
        ex de,hl
        pop hl
        or a
        sbc hl,de
        ld (ix+C_LANE),l
        ld (ix+C_LANE+1),h
        ;; across by dd x dt
across: ld l,(ix+C_DD)                   ; d += dd x dt / 16
        ld h,(ix+C_DD+1)
        ld a,(dt)
        call smul16x8u
        call asr4
        ld e,(ix+C_D)
        ld d,(ix+C_D+1)
        add hl,de
        ;; the wall outside (64 units less half a car), the grass inside
        ld de,WALL_D
        push hl
        or a
        sbc hl,de
        pop hl
        jp m,ac_in
        bit 7,h
        jr nz,ac_in
        ld hl,WALL_D                    ; the wall: back off it, slower
        ld (ix+C_D),l
        ld (ix+C_D+1),h
        ld l,(ix+C_DD)                  ; into it hard: a spin
        ld h,(ix+C_DD+1)
        ld de,-WALL_CRASH
        add hl,de
        jr nc,ac_scr
        call spin_start
        jr ac_bk
ac_scr: ld a,(ix+C_SPARK)               ; a scrape: sparks
        or a
        jr nz,ac_bk
        ld (ix+C_SPARK),6
        ld a,2
        call puff_add
ac_bk:  ld hl,-40
        ld (ix+C_DD),l
        ld (ix+C_DD+1),h
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        push hl
        call asr3
        ex de,hl
        pop hl
        or a
        sbc hl,de
        ld (ix+C_V),l
        ld (ix+C_V+1),h
        jp scrape
ac_in:
        if TRACK==2
        call far_lim                    ; the inside fence, the pit wall: held there
        push hl
        or a
        sbc hl,de
        pop hl
        jp p,ac_fl
        ex de,hl
ac_fl:
        endif
        ld de,GRASS_D                   ; on the grass: slower; past its edge: held
        push hl
        or a
        sbc hl,de
        pop hl
        jp p,ac_ok
        ld de,FAR_D
        push hl
        or a
        sbc hl,de
        pop hl
        jp p,ac_gr
        ld hl,FAR_D
ac_gr:  ld (ix+C_D),l
        ld (ix+C_D+1),h
        ld l,(ix+C_S+1)                 ; the pits by the main straight: paved
        ld h,0
        ld de,trk_stand
        add hl,de
        bit 1,(hl)
        ret nz
        ld l,(ix+C_V)                   ; the grass: v less (v / 256 + 1) x dt
        ld h,(ix+C_V+1)
        push hl
        call asr8
        inc hl
        ld a,(dt)
        call mul16x8u
        ex de,hl
        pop hl
        or a
        sbc hl,de
        jr nc,ac_g2
        ld hl,0
ac_g2:  ld (ix+C_V),l
        ld (ix+C_V+1),h
        ret
ac_ok:  ld (ix+C_D),l
        ld (ix+C_D+1),h
        ret

;; move_on: car IX along the lap by v x dt (and the laps counted)
move_on:
        if TRACK==2
        ld l,(ix+C_S+1)                 ; the road course: its points are closer in the turns,
        ld h,0                          ; so v x the lap units a metre there (trk_step: 32 the
        ld de,trk_step                  ; average) / 32
        add hl,de
        ld a,(hl)
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        call mul16x8u                   ; AHL
        add hl,hl
        rla
        add hl,hl
        rla
        add hl,hl
        rla
        ld l,h
        ld h,a
        ld a,(dt)
        else
        ld a,(dt)
        ld l,(ix+C_V)
        ld h,(ix+C_V+1)
        endif
        call mul16x8u                   ; AHL = v x dt (x 256)
        ld e,l                          ; the fraction
        ld l,h
        ld h,a                          ; HL = place units
        push de
        push hl
        call use_fuel
        pop hl
        pop de
        ld a,(ix+C_SF)
        add a,e
        ld (ix+C_SF),a
        ld e,(ix+C_S)
        ld d,(ix+C_S+1)
        adc hl,de
        ld (ix+C_S),l
        ld (ix+C_S+1),h
        ret nc
        inc (ix+C_LAP)                  ; over the line: a lap
        ld a,(ix+C_FIN)
        or a
        ret nz
        call is_player
        jr nz,mo_r
        ld a,(ix+C_LAP)
        or a
        jr z,mo_r                       ; the start
        ld hl,(lap_t)                   ; the player's lap: its time, the best
        ld (lastlap),hl
        ld de,(best)
        ld a,d
        or e
        jr z,mo_nb
        push hl
        or a
        sbc hl,de
        pop hl
        jr nc,mo_r0
mo_nb:  ld (best),hl
mo_r0:  call hist_add
        ld hl,0
        ld (lap_t),hl
mo_r:   ld a,(laps)
        cp (ix+C_LAP)
        ret nz
        ld hl,fin_next                  ; home
        ld a,(hl)
        inc (hl)
        ld (ix+C_FIN),a
        call is_player
        ret nz
        ld a,1
        ld (finished),a
        ret
;; gaps_at: a car's length and the passing distances in lap units at car IX (the road course's
;; points are closer in the turns: the lengths there are more units, by trk_step / 32)
gaps_at:
        if TRACK==2
        ld l,(ix+C_S+1)                 ; the car's length there (trk_clen: in 2s), from a table
        ld h,0
        ld de,trk_clen
        add hl,de
        ld l,(hl)
        ld h,0
        add hl,hl
        ld (cl_p),hl
        ex de,hl                        ; DE = the length
        xor a
        sub e
        ld l,a
        sbc a,a
        sub d
        ld h,a                          ; -length
        ld (cl_m),hl
        add hl,hl
        ld (cl_m2),hl
        ld c,l
        ld b,h
        add hl,hl
        add hl,bc                       ; -6 lengths: -(the passing gap (7) - a length)
        ld (pg_m),hl
        sra h
        rr l
        srl d
        rr e
        or a
        sbc hl,de                       ; -3.5: half the passing gap
        ld (pg_h),hl
        endif
        ret
cl_p:   dw CAR_LEN
cl_m:   dw -CAR_LEN
cl_m2:  dw -2*CAR_LEN
pg_m:   dw -(PASS_GAP-CAR_LEN)
pg_h:   dw -PASS_GAP/2
;; is_player: Z when IX is the player's car (HL, DE used)
is_player:
        push ix
        pop hl
        ld de,cars
        or a
        sbc hl,de
        ret

;; knocks: two cars touching (IY under a car's length ahead of IX and under a car's width
;; across): IX takes IY's speed and both go apart; the player's knocks make a noise
knocks: ld ix,cars
        ld a,NCAR
        ld (kn_i),a
kn1:    call gaps_at
        ld iy,cars
        ld b,NCAR                       ; (the pairs' quick test in B, C, DE: about 18 us a pair)
        ld c,(ix+C_S+1)
        ld de,CAR_SIZE
kn2:    ld a,(iy+C_S+1)                 ; quick: more than a track point apart (16 m), no touch
        sub c
        cp 2
        jr c,kn_pr
kn_nx:  add iy,de
        djnz kn2
        jp kn_out
kn_pr:  push bc
        push de
        push ix
        pop hl
        push iy
        pop de
        or a
        sbc hl,de
        jp z,kn_n                       ; itself
        ld l,(iy+C_S)
        ld h,(iy+C_S+1)
        ld e,(ix+C_S)
        ld d,(ix+C_S+1)
        or a
        sbc hl,de                       ; how far IY is ahead
        ld de,(cl_m)
        add hl,de
        jp c,kn_n                       ; more than a car's length (or behind)
        call gap_across
        jp c,kn_n
        push hl                         ; (IY's d - IX's d)
        ld l,(ix+C_V)                   ; how much faster IX was going
        ld h,(ix+C_V+1)
        ld e,(iy+C_V)
        ld d,(iy+C_V+1)
        or a
        sbc hl,de
        jr c,kn_quiet                   ; slower: only a touch (no knock heard)
        ld a,1
        ld (kn_hit),a
        ld de,-CRASH_DV
        add hl,de
        jr nc,kn_slow
        call spin_start                 ; hard: IX spins, and IY is knocked round too
        push ix
        push iy
        pop ix
        call spin_start
        pop ix
        jr kn_slow
kn_quiet:
        xor a
        ld (kn_hit),a
kn_slow:
        ld l,(iy+C_V)                   ; IX takes IY's speed, less a little
        ld h,(iy+C_V+1)
        ld de,-30
        add hl,de
        jr c,kn_v
        ld hl,0
kn_v:   ld (ix+C_V),l
        ld (ix+C_V+1),h
        pop hl
        bit 7,h                         ; H: IY's d - IX's d
        ld hl,48
        jr z,kn_push
        ld hl,-48
kn_push:
        ld (iy+C_DD),l
        ld (iy+C_DD+1),h
        call neghl
        ld (ix+C_DD),l
        ld (ix+C_DD+1),h
        ld a,(kn_hit)
        or a
        call nz,bump_noise
kn_n:   pop de
        pop bc
        jp kn_nx
kn_out: ld de,CAR_SIZE
        add ix,de
        ld hl,kn_i
        dec (hl)
        jp nz,kn1
;; passing: a rival with a slower car under 40 m ahead in its lane moves over (and the
;; player's car too while it drives itself: the title, the autopilot, after the finish)
passing:
        ld a,(demo)
        or a
        ld ix,cars
        ld a,NCAR
        jr nz,ps0
        ld ix,cars+CAR_SIZE
        ld a,NCAR-1
ps0:    ld (kn_i),a
ps1:    call gaps_at
        ld iy,cars
        ld (ix+C_SIDE),0
        ld b,NCAR
        ld c,(ix+C_S+1)
        ld de,CAR_SIZE
ps2:    ld a,(iy+C_S+1)                 ; quick: from a track point behind to 3 ahead, or nothing
        sub c
        inc a
        cp 5
        jr c,ps_hit
ps_nx:  add iy,de
        djnz ps2
        jp ps_out
ps_hit: push bc
        push de
        push ix
        pop hl
        push iy
        pop de
        or a
        sbc hl,de
        jp z,ps_n
        ld l,(iy+C_S)
        ld h,(iy+C_S+1)
        ld e,(ix+C_S)
        ld d,(ix+C_S+1)
        or a
        sbc hl,de                       ; how far IY is ahead (behind: under 0)
        ld (ps_ahead),hl
        ld de,(cl_p)
        add hl,de
        bit 7,h
        jp nz,ps_n                      ; over a car's length behind: not in the way
        ld de,(cl_m2)
        add hl,de
        bit 7,h
        jr nz,ps_side                   ; alongside: stay out until it is past
        ld de,(pg_m)
        add hl,de
        jr c,ps_n                       ; far
        ld l,(iy+C_V)
        ld h,(iy+C_V+1)
        ld e,(ix+C_V)
        ld d,(ix+C_V+1)
        or a
        sbc hl,de
        jr nc,ps_n                      ; not slower
        call gap_near
        jr c,ps_n                       ; well clear of its line
        push hl
        ld hl,(ps_ahead)                ; under 20 m and in the way: brake to its speed as well
        ld de,(pg_h)
        add hl,de
        jr c,ps_far
        call gap_across
        jr c,ps_far
        ld l,(iy+C_V)
        ld h,(iy+C_V+1)
        ld (ix+C_V),l
        ld (ix+C_V+1),h
        jr ps_far
ps_side:
        call gap_near                   ; alongside: only ever away from it
        jr c,ps_n
        ld (ix+C_SIDE),1
        bit 7,h
        ld hl,-PASS_MOVE
        jr z,ps_set
        ld hl,PASS_MOVE
        jr ps_set
ps_far: pop hl
        ld a,(ix+C_SIDE)                ; a car alongside: keep away from that one first
        or a
        jr nz,ps_n
        bit 7,h                         ; over to the side away from it: in when it is outside
        jr z,ps_in
        ld l,(iy+C_D)                   ; out, unless it is too near the wall for a car between
        ld h,(iy+C_D+1)
        ld de,WALL_D-2*CAR_W
        or a
        sbc hl,de
        jp p,ps_in
        ld hl,PASS_MOVE
        jr ps_set
ps_in:  ld hl,-PASS_MOVE
ps_set: ld (ix+C_LANE),l
        ld (ix+C_LANE+1),h
ps_n:   pop de
        pop bc
        jp ps_nx
ps_out: ld de,CAR_SIZE
        add ix,de
        ld hl,kn_i
        dec (hl)
        jp nz,ps1
        ret
;; gap_near: as gap_across, carry at two cars' widths or more (passing keeps that clear)
gap_near:
        ld l,(iy+C_D)
        ld h,(iy+C_D+1)
        ld e,(ix+C_D)
        ld d,(ix+C_D+1)
        or a
        sbc hl,de
        push hl
        bit 7,h
        call nz,neghl
        ld de,-2*CAR_W
        add hl,de
        pop hl
        ret
;; gap_across: HL = IY's d - IX's d; carry when they are a car's width or more apart
gap_across:
        ld l,(iy+C_D)
        ld h,(iy+C_D+1)
        ld e,(ix+C_D)
        ld d,(ix+C_D+1)
        or a
        sbc hl,de
        push hl
        bit 7,h
        call nz,neghl
        ld de,-CAR_W
        add hl,de
        pop hl
        ret

;; spin_start: car IX spins out (a crash): it turns one and a half times as it slows, and smokes
spin_start:
        ld a,(ix+C_SPIN)
        or a
        ret nz                          ; already
        ld a,SPIN_T
        ld (ix+C_SPIN),a
        ld a,3                          ; a puff of dark smoke at once
        call puff_add
        jp bump_noise
;; spin_step: a spin's time on by dt / 2, its turn (spin^2 / 128: fast at first, ending square on),
;; tyre smoke every few ticks; and the spark's wait
spin_step:
        ld a,(ix+C_SPARK)
        ld hl,dt
        sub (hl)
        jr nc,ss0
        xor a
ss0:    ld (ix+C_SPARK),a
        ld a,(hl)
        srl a
        ld c,a                          ; dt / 2
        ld a,(ix+C_SPIN)
        or a
        ret z
        sub c
        jr c,ss1z
        jr nz,ss1
ss1z:   xor a
ss1:    ld (ix+C_SPIN),a
        ld e,a
        call mul8x8                     ; spin^2
        call asr7
        ld a,l
        ld (ix+C_SPYAW),a
        ld a,(ix+C_SPARK)
        or a
        ret nz
        ld (ix+C_SPARK),6
        ld a,1                          ; a puff of tyre smoke
        jp puff_add

;; puff_add: A = kind (1 tyre smoke, 2 a spark, 3 dark smoke) where car IX is (round the ring):
;; its place on the path (s, d in units), its age, its kind
puff_add:
        push af
        ld a,(puff_next)
        inc a
        cp NPUFF
        jr c,pa_n
        xor a
pa_n:   ld (puff_next),a
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,puffs
        add hl,de
        ld e,(ix+C_S)
        ld d,(ix+C_S+1)
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        push hl
        ld l,(ix+C_D)
        ld h,(ix+C_D+1)
        call asr4
        ex de,hl
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        inc hl
        inc hl
        ld (hl),0                       ; its age
        inc hl
        pop af
        ld (hl),a                       ; its kind
        ret
;; puffs_age: every puff older by dt; smoke lasts 250 ticks, a spark 60
puffs_age:
        ld hl,puffs+6
        ld b,NPUFF
pg1:    inc hl
        ld a,(hl)                       ; the kind
        dec hl
        or a
        jr z,pg_n
        ld c,a
        ld a,(dt)
        add a,(hl)
        jr c,pg_off
        ld (hl),a
        ld e,250
        ld d,a
        ld a,c
        cp 2
        ld a,d
        jr nz,pg2
        ld e,60
pg2:    cp e
        jr c,pg_n
pg_off: inc hl
        ld (hl),0                       ; gone
        dec hl
pg_n:   ld de,8
        add hl,de
        djnz pg1
        ret
;; puffs_draw: each puff a billboard on the path (W_PSPRITE): smoke rising and growing (slots 6 and
;; 8), a spark small (slot 7); texel 0 see-through
puffs_draw:
        ld hl,puffs
        ld b,NPUFF
pd1:    push bc
        push hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (pf_x),de                    ; s
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (pf_y),de                    ; d
        inc hl
        inc hl
        ld a,(hl)
        ld (pf_age),a
        inc hl
        ld a,(hl)
        or a
        jp z,pd_n
        ld (pf_kind),a
        ld a,C_W_PSPRITE
        call cmd
        ld a,(pf_kind)
        add a,5                         ; slots 6, 7, 8
        call op
        xor a
        call op                         ; path 0
        ld hl,(pf_x)
        call op16
        ld hl,(pf_y)
        call op16
        ld a,(pf_age)                   ; up: 4 + age / 4
        srl a
        srl a
        add a,4
        ld l,a
        ld h,0
        call op16
        ld a,(pf_kind)
        cp 2
        ld hl,4                         ; a spark: half a metre
        jr z,pd_s
        ld a,(pf_age)                   ; smoke: 1 m across growing to 3
        rrca
        rrca
        rrca
        rrca
        rrca
        and 7
        add a,4
        ld l,a
        ld h,0
pd_s:   call op16
        xor a
        call op                         ; key: texel 0 see-through
        ld a,1+2+8
        call op
pd_n:   pop hl
        ld de,8
        add hl,de
        pop bc
        dec b
        jp nz,pd1
        ret

;; place_car: car IX's turn against the track: its sliding across (dd) and a spin (the card
;; puts it on the path, W_PMODEL)
place_car:
        ld l,(ix+C_DD)
        ld h,(ix+C_DD+1)
        call asr3
        ld a,h                          ; clamp to -12..12
        bit 7,a
        jr nz,pc_neg
        or a
        jr nz,pc_p
        ld a,l
        cp 12
        jr c,pc_y
pc_p:   ld a,12
        jr pc_y
pc_neg: inc a
        jr nz,pc_n
        ld a,l
        cp -12
        jr nc,pc_y
pc_n:   ld a,-12
pc_y:   neg
        add a,(ix+C_SPYAW)
        ld (ix+C_YAW),a
        ret

;; track_point: HL = the place on the lap, DE = across (units) -> tp_x, tp_y, tp_z, tp_h,
;; tp_bank
track_point:
        ld (tp_d),de
        ld a,l
        ld (tp_f),a
        ld a,h
        ld (tp_i),a
        ;; x: trk_x[i] + (trk_x[i+1] - trk_x[i]) x f / 256 + d x nx / 128
        ld hl,trk_x
        call tp_lerp
        ld (tp_x),hl
        ld hl,trk_y
        call tp_lerp
        ld (tp_y),hl
        ld hl,trk_h
        call tp_lerp
        ld (tp_h),hl
        ld a,(tp_i)
        ld l,a
        ld h,0
        ld de,trk_nx
        add hl,de
        ld a,(hl)
        ld hl,(tp_d)
        call smul16x8
        ld de,(tp_x)
        add hl,de
        ld (tp_x),hl
        ld a,(tp_i)
        ld l,a
        ld h,0
        ld de,trk_ny
        add hl,de
        ld a,(hl)
        ld hl,(tp_d)
        call smul16x8
        ld de,(tp_y)
        add hl,de
        ld (tp_y),hl
        ;; z: the banked road at d
        ld a,(tp_i)
        ld l,a
        ld h,0
        ld de,trk_bank
        add hl,de
        ld a,(hl)
        ld (tp_bank),a
        ld hl,(tp_d)
        ld de,64
        add hl,de                       ; d + 64 (0-128 on the road)
        bit 7,h
        jr nz,tp_z0
        ld a,h
        or a
        jr nz,tp_zt
        ld a,l
        cp 128
        jr nc,tp_zt
        ld e,l
        ld a,(tp_bank)
        call mul8x8
        add hl,hl
        ld l,h
        ld h,0
        jr tp_zs
tp_zt:  ld a,(tp_bank)
        ld l,a
        ld h,0
        jr tp_zs
tp_z0:  ld hl,0
tp_zs:  ld (tp_z),hl
        if TRACK==2
        ld hl,trk_z                     ; on the mountain
        call tp_lerp
        ld de,(tp_z)
        add hl,de
        ld (tp_z),hl
        endif
        ret
;; tp_lerp: HL -> a table of words: (i), (i+1) at f (tp_i, tp_f) -> HL
tp_lerp:
        ld a,(tp_i)
        ld e,a
        ld d,0
        add hl,de
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)                       ; DE = the value at i
        push de
        ld a,(tp_i)
        inc a
        jr nz,tpl1
        ld bc,-2*NPT+1                  ; the point after the last: the first
        add hl,bc
        jr tpl2
tpl1:   inc hl
tpl2:   ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                          ; HL = the next value
        pop de
        or a
        sbc hl,de                       ; the step (within -128..127 here)
        ld a,(tp_f)
        push de
        call smul16x8u_256              ; HL = step x f / 256
        pop de
        add hl,de
        ret

;; ---------------------------------------------------------------- the race order
;; ---------------------------------------------------------------- the gearbox
;; Six gears (NASCAR: four), each with its top (gear_top: a share of V_TOP; the top gear's is
;; p_top) and its pull (gear_sh: the shift of (top - v): lower gears pull harder). Too high a gear
;; for the speed (under gear_dnv): it hardly pulls. Automatic (the rivals always; the player
;; unless G chose manual: Z down, X up): up at 97% of the gear's top, down under gear_dnv.
        if TRACK==1
NGEAR   equ 4
gear_top: dw V_TOP*52/100, V_TOP*70/100, V_TOP*86/100, V_TOP
gear_sh: db 9, 10, 10, 11
gear_dnv: dw 0, V_TOP*52*72/10000, V_TOP*70*72/10000, V_TOP*86*72/10000
        else
NGEAR   equ 6
gear_top: dw V_TOP*40/100, V_TOP*54/100, V_TOP*66/100, V_TOP*78/100, V_TOP*89/100, V_TOP
gear_sh: db 9, 9, 10, 10, 11, 11
gear_dnv: dw 0, V_TOP*40*72/10000, V_TOP*54*72/10000, V_TOP*66*72/10000, V_TOP*78*72/10000, V_TOP*89*72/10000
        endif
gb_man: db 0                            ; 1: the player's gearbox manual
g_down: db 0                            ; (the keys: on going down)
g_top:  dw 0
;; gear_topa: HL = gear A's top (the top gear: p_top)
gear_topa:
        cp NGEAR
        jr c,gt1
        ld hl,(p_top)
        ret
gt1:    dec a
        add a,a
        ld l,a
        ld h,0
        ld de,gear_top
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ret
;; gear_lim: g_top = car IX's gear's top, at most p_top (out of fuel: less)
gear_lim:
        push hl
        ld a,(ix+C_GEAR)
        call gear_topa
        ld de,(p_top)
        push hl
        or a
        sbc hl,de
        pop hl
        jr c,gl1
        ex de,hl
gl1:    ld (g_top),hl
        pop hl
        ret
;; gear_shr: HL >>= the gear's shift (DE kept)
gear_shr:
        ld a,(ix+C_GEAR)
        push hl
        ld l,a
        ld h,0
        push de
        ld de,gear_sh-1
        add hl,de
        pop de
        ld b,(hl)
        pop hl
gs1:    sra h
        rr l
        djnz gs1
        ret
;; gear_bog: HL = 0 when v (DE) is under the gear's gear_dnv (too high a gear)
gear_bog:
        push hl
        call gear_dn
        ex de,hl
        or a
        sbc hl,de                       ; v - that
        ex de,hl
        pop hl
        ret nc
        ld hl,0
        ret
;; gear_dn: HL = car IX's gear's gear_dnv (DE kept)
gear_dn:
        push de
        ld a,(ix+C_GEAR)
        dec a
        add a,a
        ld l,a
        ld h,0
        ld de,gear_dnv
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        pop de
        ret
;; gear_auto: car IX's gear changed by its speed (not the player's in manual, while driving)
gear_auto:
        ld a,(gb_man)
        or a
        jr z,ga1
        call is_player
        jr nz,ga1
        ld a,(demo)
        or a
        ret z                           ; (manual: the keys)
ga1:    ld a,(ix+C_GEAR)
        cp NGEAR
        jr nc,ga_dn
        call gear_topa                  ; up at 97% of the gear's top
        ld d,h
        ld e,l
        srl d
        rr e
        srl d
        rr e
        srl d
        rr e
        srl d
        rr e
        srl d
        rr e                            ; (top / 32: 3%)
        or a
        sbc hl,de
        ld e,(ix+C_V)
        ld d,(ix+C_V+1)
        ex de,hl
        or a
        sbc hl,de
        jr c,ga_dn
        inc (ix+C_GEAR)
        ret
ga_dn:  ld a,(ix+C_GEAR)
        cp 2
        ret c
        ld e,(ix+C_V)
        ld d,(ix+C_V+1)
        call gear_dn
        ex de,hl
        or a
        sbc hl,de
        ret nc
        dec (ix+C_GEAR)
        ret
;; gear_keys: G the gearbox automatic / manual; manual: Z down, X up (on the key going down)
gear_keys:
        ld a,K_G
        call key
        ld b,1
        jr nz,gk1
        ld a,K_Z
        call key
        ld b,2
        jr nz,gk1
        ld a,K_X
        call key
        ld b,4
        jr nz,gk1
        ld b,0
gk1:    ld a,(g_down)
        cp b
        ret z                           ; (the same as last time)
        ld a,b
        ld (g_down),a
        or a
        ret z
        ld ix,cars
        bit 0,b
        jr z,gk2
        ld a,(gb_man)
        xor 1
        ld (gb_man),a
        ret
gk2:    ld a,(gb_man)
        or a
        ret z
        ld a,(ix+C_GEAR)
        bit 1,b
        jr z,gk_up
        cp 2
        ret c
        dec (ix+C_GEAR)
        ret
gk_up:  cp NGEAR
        ret nc
        inc (ix+C_GEAR)
        ret

;; ---------------------------------------------------------------- the pits
;; pit_rel: A = car IX's point counted from the pit lane's start (0 .. PIT_LEN-1: in it)
pit_rel:
        ld a,(ix+C_S+1)
        sub PIT_IN
        ret
;; pit_step: car IX's stop: wanting one (a rival, or the player on autopilot: fuel for under 2-3
;; laps and more to go, or the tyres nearly gone), into the lane at its start (asked for, or the
;; player driving in on the inside), stopped in its box, serviced, back out at its end
pit_step:
        call pit_rel
        ld c,a
        ld a,(ix+C_PIT)
        cp 3
        jp z,pt_svc
        jp nc,pt_out
        cp 2
        jr z,pt_box
        ld a,c                          ; 0 or 1: at the lane's start?
        cp 3
        jr nc,pt_want
        ld a,(ix+C_PIT)
        or a
        jr nz,pt_go
        call is_player                  ; the player, on the inside there: in
        ret nz
        ld l,(ix+C_D)
        ld h,(ix+C_D+1)
        ld de,GRASS_D
        or a
        sbc hl,de
        ret p
pt_go:  ld (ix+C_PIT),2
        ret
pt_want:
        cp 240                          ; deciding: the last 16 points before the lane
        ret c
        ld a,(ix+C_PIT)
        or a
        ret nz
        ld a,(ix+C_FIN)
        or a
        ret nz
        call is_player
        jr nz,pt_w1
        ld a,(demo)
        or a
        ret z
pt_w1:  ld a,(laps)                     ; laps to go
        sub (ix+C_LAP)
        ld b,a
        ld a,(ix+C_FUEL+1)              ; laps of fuel (8 a lap)
        rrca
        rrca
        rrca
        and 31
        cp b
        jr nc,pt_tyre                   ; enough to the end
        ld e,a
        ld a,(ix+C_TURNP)               ; 2 or 3 laps left (each car its own)
        and 16
        rrca
        rrca
        rrca
        rrca
        add a,2
        cp e
        jr nc,pt_req
pt_tyre:
        ld a,(ix+C_WEAR+1)
        cp 224
        ret c
        ld a,b
        cp 5
        ret c
pt_req: ld (ix+C_PIT),1
        ret
pt_box: ld a,c                          ; 2: past the lane's end (somehow): back racing
        cp PIT_LEN
        jr c,pt_b1
        ld (ix+C_PIT),0
        ret
pt_b1:  ld a,(ix+C_NUM)                 ; at its box: stopped
        ld b,a
        ld a,7
        sub b                           ; (the player's the last: nearest the exit)
        add a,a
        add a,PIT_BOX0
        cp c
        ret nc
        ld (ix+C_PIT),3
        xor a
        ld (ix+C_V),a
        ld (ix+C_V+1),a
        ld (ix+C_DD),a
        ld (ix+C_DD+1),a
        ld a,(ix+C_FUEL+1)              ; the time: the tyres, then the fuel put in
        cpl
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl                       ; (empty: 3.4 s)
        ld de,SERVICE
        add hl,de
        ld (ix+C_PT),l
        ld (ix+C_PT+1),h
        ret
pt_svc: xor a                           ; 3: held while serviced
        ld (ix+C_V),a
        ld (ix+C_V+1),a
        ld (ix+C_DD),a
        ld (ix+C_DD+1),a
        ld l,(ix+C_PT)
        ld h,(ix+C_PT+1)
        ld a,(dt)
        ld e,a
        ld d,0
        or a
        sbc hl,de
        jr c,pt_done
        jr z,pt_done
        ld (ix+C_PT),l
        ld (ix+C_PT+1),h
        ret
pt_done:
        ld (ix+C_PIT),4                 ; full and new: away
        xor a
        ld (ix+C_WEAR),a
        ld (ix+C_WEAR+1),a
        dec a
        ld (ix+C_FUEL),a
        ld (ix+C_FUEL+1),a
        inc (ix+C_STOPS)
        ret
pt_out: ld a,c                          ; 4: out at the lane's end
        cp PIT_LEN
        ret c
        ld (ix+C_PIT),0
        ret
;; pit_vt: the limits on a car's speed vt: the pit lane's, coming to its box, stopped; out of fuel;
;; worn tyres in the turns
pit_vt: ld a,(ix+C_PIT)
        cp 2
        jr c,pv_f
        ld hl,0
        cp 3
        jr z,pv_set
        ld hl,PIT_V
        call pv_min
        ld a,(ix+C_PIT)
        cp 2
        jr nz,pv_f
        ld a,(ix+C_NUM)                 ; nearly at the box: slow
        ld b,a
        ld a,7
        sub b
        add a,a
        add a,PIT_BOX0-3
        ld b,a
        call pit_rel
        cp b
        jr c,pv_f
        ld hl,120
        call pv_min
pv_f:   ld a,(ix+C_FUEL)
        or (ix+C_FUEL+1)
        jr nz,pv_w
        ld hl,LIMP_V
        call pv_min
pv_w:   ld a,(ix+C_K)
        or a
        ret z
        ld a,(ix+C_WEAR+1)              ; (wear / 256)^2 / 512: 127 at the most (20 mph)
        ld e,a
        call mul8x8
        ld a,h
        srl a
        ld e,a
        ld d,0
        ld hl,(vt)
        or a
        sbc hl,de
        jr nc,pv_set
        ld hl,0
pv_set: ld (vt),hl
        ret
;; pv_min: vt = the least of it and HL
pv_min: ld de,(vt)
        push hl
        or a
        sbc hl,de
        pop hl
        ret nc
        ld (vt),hl
        ret
;; grip_now: DE = -(the grip less the worn tyres' (wear / 256)^2 / 1024: 63 at the most); HL kept
grip_now:
        push hl
        ld a,(ix+C_WEAR+1)
        ld e,a
        call mul8x8
        ld a,h
        srl a
        srl a
        ld e,a
        ld d,0
        ld hl,-GRIP
        add hl,de
        ex de,hl
        pop hl
        ret
;; use_fuel: HL = place units gone (65536 a lap): fuel less HL / 32, the tyres' wear more by
;; that and a quarter
use_fuel:
        ld de,16                        ; (rounded: no fuel left over a lap)
        add hl,de
        call asr5
        ld c,l
        ld b,h
        ld l,(ix+C_FUEL)
        ld h,(ix+C_FUEL+1)
        or a
        sbc hl,bc
        jr nc,uf1
        ld hl,0
uf1:    ld (ix+C_FUEL),l
        ld (ix+C_FUEL+1),h
        ld l,c
        ld h,b
        srl h
        rr l
        srl h
        rr l
        add hl,bc
        ld c,(ix+C_WEAR)
        ld b,(ix+C_WEAR+1)
        add hl,bc
        jr nc,uf2
        ld hl,&FFFF
uf2:    ld (ix+C_WEAR),l
        ld (ix+C_WEAR+1),h
        ret

order:  ld a,(map_tick)                  ; every 4th frame is enough
        and 3
        ret nz
        ld ix,cars
        ld b,NCAR
or1:    push bc
        ;; its place: 1 + the cars further on
        ld c,1
        ld iy,cars
        ld b,NCAR
or2:    ld a,(iy+C_FIN)                 ; finished: by the finish
        or a
        jr z,or_nf
        ld e,a
        ld a,(ix+C_FIN)
        or a
        jr z,or_inc                     ; IY home, IX not: IY ahead
        cp e
        jr z,or_n                       ; (itself)
        jr nc,or_inc                    ; IY home first
        jr or_n
or_nf:  ld a,(ix+C_FIN)
        or a
        jr nz,or_n                      ; IX home, IY not
        ld a,(ix+C_LAP)                 ; laps (+ 1: the grid's -1 is 0), then the place on the lap
        inc a
        ld e,a
        ld a,(iy+C_LAP)
        inc a
        cp e
        jr z,or_eq
        jr c,or_n
        jr or_inc
or_eq:  ld l,(iy+C_S)
        ld h,(iy+C_S+1)
        ld e,(ix+C_S)
        ld d,(ix+C_S+1)
        or a
        sbc hl,de
        jr z,or_n
        jr c,or_n
or_inc: inc c
or_n:   ld de,CAR_SIZE
        add iy,de
        djnz or2
        ld (ix+C_POS),c
        ld de,CAR_SIZE
        add ix,de
        pop bc
        djnz or1
        ret

;; ---------------------------------------------------------------- the camera
;; camera_now: the player's camera (cam_mode 0: behind, 1: the cockpit) on car IX
camera_now:
        ld a,(cam_mode)
        or a
        jr z,camera_chase
        ld hl,-12                       ; the cockpit: 1.5 m ahead of the middle, 1.1 m up, level
        ld (cam_back),hl
        ld hl,9
        ld (cam_up),hl
        ld hl,0
        ld (cam_pitch),hl
        ld a,170
        ld (cam_focal),a
        jr cam_send
;; camera_chase: 10 m behind car IX and 3 m up, looking a little down
camera_chase:
        ld hl,80
        ld (cam_back),hl
        ld hl,24
        ld (cam_up),hl
        ld hl,-700
        ld (cam_pitch),hl
        ld a,190
        ld (cam_focal),a
;; cam_send: W_PCAMERA on path 0 at car IX's place, rolled with the banking
cam_send:
        ld a,C_W_PCAMERA
        call cmd
        xor a
        call op                         ; path 0
        ld l,(ix+C_S)
        ld h,(ix+C_S+1)
        call op16
        ld l,(ix+C_D)
        ld h,(ix+C_D+1)
        call asr4
        call op16                       ; d
        ld hl,(cam_up)
        call op16
        ld hl,(cam_back)
        call op16
        ld hl,0
        call op16                       ; yaw: the track's
        if TRACK==2
        call pitch_at
        ld d,a
        ld e,0
        ld hl,(cam_pitch)
        add hl,de
        else
        ld hl,(cam_pitch)
        endif
        call op16
        ld a,255
        call op                         ; all of the banking's roll
        ld a,(cam_focal)
        ld l,a
        ld h,0
        call op16
        ld hl,4                         ; near: half a metre
        call op16
        ld hl,2400                      ; haze from 300 m
        call op16
        ld hl,12800                     ; to all of it at 1.6 km
        call op16
        ld a,HAZE
        jp op

;; ---------------------------------------------------------------- drawing a frame
draw_world:
        call idle                       ; the card done with the last frame's commands
        ld a,C_ZBUF_CLEAR
        call cmd
        ld hl,sky_cmd                   ; the sky and the ground
        ld e,sky_end-sky_cmd
        ld a,C_W_SKY
        call cmd
        call opblk
        ld a,C_W_SKYTEX                 ; the clouds and the hills over them
        call cmd
        call draw_track                 ; the track: the parts that can be seen
        if TRACK==2
        call trees_draw
        endif
        ;; the Pagoda and the pylon, by the start
        ld hl,pagoda_at
        call w_model_fixed
        ld hl,pylon_at
        call w_model_fixed
        call puffs_draw
        ;; the cars: each a body and its wheels
        ld ix,cars
        ld b,NCAR
        ld c,0
dw_c:   push bc
        ld a,c
        call w_model_car                ; the body: model = its livery
        ld a,8
        call w_model_car                ; the wheels
        ld de,CAR_SIZE
        add ix,de
        pop bc
        inc c
        djnz dw_c
        ret
;; w_model_car: model A at car IX: on path 0 at its place, turned by its sliding and spin
w_model_car:
        push af
        ld a,C_W_PMODEL
        call cmd
        pop af
        call op
        xor a
        call op                         ; path 0
        ld l,(ix+C_S)
        ld h,(ix+C_S+1)
        call op16
        ld l,(ix+C_D)
        ld h,(ix+C_D+1)
        call asr4
        call op16                       ; d
        ld hl,0
        call op16                       ; up
        ld a,(ix+C_YAW)
        call op
        if TRACK==2
        call pitch_at                   ; up or down the mountain
        else
        xor a
        endif
        call op
        xor a
        call op
        ld hl,CAR_SCALE
        call op16
        ld a,2+8                        ; hazed, not below the ground
        jp op
        if TRACK==2
;; pitch_at: A = the slope at car IX (256 a turn, + up)
pitch_at:
        ld l,(ix+C_S+1)
        ld h,0
        ld de,trk_pitch
        add hl,de
        ld a,(hl)
        ret
        endif
;; draw_track: the track's faces the camera (car IX) can see: trk_vis has, for its 8 points (a
;; group), the groups it can see (a bit each); each run of them is a W_DRAW for each kind of face
;; (faces are numbered kind x 256 + point). About half the track: the card looks at half the faces
draw_track:
        ld a,(ix+C_S+1)
        rrca
        rrca
        add a,a                         ; (the group x 4: bits 7-3 of the point, x 4)
        and &7C
        ld e,a
        ld d,0
        ld hl,trk_vis
        add hl,de
        ld de,dt_m
        ld bc,4
        ldir
        xor a
        ld (dt_h),a
        dec a
        ld (dt_s),a                     ; (255: not in a run)
        ld hl,dt_m
        ld c,4
dt_b:   ld a,(hl)
        inc hl
        push hl
        ld b,8
dt_bit: rra
        push af
        push bc
        jr nc,dt_0
        ld a,(dt_s)                     ; seen: a run starts here
        inc a
        jr nz,dt_n
        ld a,(dt_h)
        ld (dt_s),a
        jr dt_n
dt_0:   ld a,(dt_s)                     ; not: a run ends here
        inc a
        jr z,dt_n
        call dt_run
dt_n:   ld hl,dt_h
        inc (hl)
        pop bc
        pop af
        djnz dt_bit
        pop hl
        dec c
        jr nz,dt_b
        ld a,(dt_s)
        inc a
        ret z
;; dt_run: the run from group dt_s to dt_h (not included): a W_DRAW for each kind of face
dt_run: ld a,(dt_h)
        ld hl,dt_s
        sub (hl)
        add a,a
        add a,a
        add a,a
        ld (dt_n8),a                    ; its points (count)
        ld a,(hl)
        add a,a
        add a,a
        add a,a
        ld (dt_f),a                     ; its first point
        ld (hl),255
        ld b,NF_PT
        ld c,0                          ; the kind
dt_k:   push bc
        ld a,C_W_DRAW
        call cmd
        pop bc
        push bc
        ld a,(dt_f)
        call op                         ; first: kind x 256 + the point
        pop bc
        push bc
        ld a,c
        call op
        ld a,(dt_n8)
        ld l,a
        ld h,0
        or a
        jr nz,dt_c
        inc h                           ; (all 32 groups: 256)
dt_c:   call op16
        pop bc
        inc c
        djnz dt_k
        ret
dt_m:   ds 4
dt_h:   db 0
dt_s:   db 0
dt_f:   db 0
dt_n8:  db 0
;; w_model_fixed: HL -> id x y z yaw pitch roll scale flags (13 bytes)
w_model_fixed:
        ld a,C_W_MODEL
        call cmd
        ld e,13
        jp opblk

;; the dashboard: the lap, the place, the speed, the lap's time
draw_hud:
        ld a,(go_t)
        or a
        jr z,dh1
        dec a
        ld (go_t),a
        ld hl,st_go
        ld de,txt_go
        call gtext
dh1:    ;; LAP n/N
        ld a,(cars+C_LAP)
        inc a
        ld hl,laps
        cp (hl)
        jr c,dh_l
        ld a,(hl)
dh_l:   ld de,txt_lap+5                 ; "LAP n/N", padded with spaces
        call num_tight
        ld a,'/'
        ld (de),a
        inc de
        ld a,(laps)
        call num_tight
        ld hl,txt_lap+12
dh_p:   or a                            ; (spaces to the end)
        sbc hl,de
        add hl,de
        jr z,dh_q
        ld a,' '
        ld (de),a
        inc de
        jr dh_p
dh_q:

        ld hl,st_lap
        ld de,txt_lap
        call gtext
        ;; P n/8
        ld a,(cars+C_POS)
        add a,'0'
        ld (txt_pos+3),a
        ld hl,st_pos
        ld de,txt_pos
        call gtext
        ;; speed: v x 166 / 1024 miles an hour
        ld hl,(cars+C_V)
        if TRACK==2
        ld a,204                        ; (km/h: v x 204 / 512)
        call mul16x8u
        ld l,h
        ld h,a
        call asr1
        else
        ld a,166
        call mul16x8u                   ; AHL
        ld l,h
        ld h,a
        call asr2
        endif
        ld de,num_buf
        call num5
        ld hl,(num_buf+2)
        ld (txt_mph+2),hl
        ld a,(num_buf+4)
        ld (txt_mph+4),a
        ld hl,st_mph
        ld de,txt_mph
        call gtext
        ld a,(cars+C_GEAR)              ; the gear, and A(utomatic) or M(anual)
        add a,'0'
        ld (txt_gr+1),a
        ld a,(gb_man)
        or a
        ld a,'A'
        jr z,dh_ga
        ld a,'M'
dh_ga:  ld (txt_gr+2),a
        ld hl,st_gr
        ld de,txt_gr
        call gtext
        call draw_pit
        ld hl,(lap_t)                   ; this lap's time
        ld de,txt_time+2
        call fmt_time
        ld hl,st_time
        ld de,txt_time
        call gtext
        ld hl,(lastlap)                 ; the last lap and the best
        ld a,h
        or l
        ret z
        ld de,txt_best+7
        ld hl,(best)
        call fmt_time
        ld hl,st_best
        ld de,txt_best
        jp gtext

;; draw_pit: "F nn% T nn%" (fuel, tyres), and what the pits are doing, or a warning
draw_pit:
        ld a,(cars+C_FUEL+1)
        call pct
        ld de,txt_ft+2
        call dec3sp
        ld a,(cars+C_WEAR+1)
        cpl
        call pct
        ld de,txt_ft+8
        call dec3sp
        ld hl,st_ft
        ld de,txt_ft
        call gtext
        call pit_msg
        ret z
        ex de,hl
        ld hl,st_pm
        jp gtext
;; pct: A (0-255, 256 parts) -> A = per cent (0-100)
pct:    push de
        push hl
        inc a
        ld l,a
        ld h,0
        jr nz,pc1
        inc h                           ; (255: 256)
pc1:    ld a,100
        call mul16x8u
        ld a,h
        pop hl
        pop de
        ret
;; pit_msg: HL -> the player's message (GTEXT's: length first), NZ; Z: none
pit_msg:
        ld a,(cars+C_PIT)
        ld hl,txt_pm1
        cp 1
        jr z,pm_y
        ld hl,txt_pm2
        cp 2
        jr z,pm_y
        ld hl,txt_pm3
        cp 3
        jr z,pm_y
        ld hl,txt_pm4
        cp 4
        jr z,pm_y
        ld a,(cars+C_FIN)
        or a
        ret nz
        ld hl,(cars+C_FUEL)
        ld a,h
        or l
        ld hl,txt_pm5
        jr z,pm_y
        ld a,(cars+C_FUEL+1)            ; under 2 laps' fuel, and more to go than that
        cp 16
        jr nc,pm_t
        ld a,(cars+C_LAP)
        ld b,a
        ld a,(laps)
        sub b
        cp 2
        jr c,pm_t
        ld hl,txt_pm6
        jr pm_y
pm_t:   ld a,(cars+C_WEAR+1)
        cp 200
        jr c,pm_n
        ld hl,txt_pm7
pm_y:   or 1
        ret
pm_n:   xor a
        ret

draw_count:
        ld a,(count)
        add a,'0'-1
        cp '0'
        jr nz,dc1
        ld a,'!'
dc1:    ld (txt_cnt+1),a
        ld hl,st_cnt
        ld de,txt_cnt
        jp gtext

draw_title_text:
        ld hl,logo_at                   ; the logo: eight shapes (SPR_PUT id x y 0: the V9990)
        ld c,LOGO_ID
dtl:    ld a,C_SPR_PUT
        push bc
        call cmd
        pop bc
        ld a,c
        push bc
        call op
        ld e,4
        call opblk
        xor a
        call op
        pop bc
        inc c
        ld a,c
        cp LOGO_ID+4
        jr nz,dtl1
        ld c,LOGO_LO                    ; the lower row: 500 or 1000
dtl1:   cp LOGO_LO+4
        jr c,dtl
        ld hl,st_tn                     ; the track's name
        ld de,txt_tn
        call gtext
        ld hl,st_t2
        ld de,txt_t2
        call gtext
        ld a,(laps)
        ld de,txt_t3+1
        call dec3sp
        ld hl,st_t3
        ld de,txt_t3
        jp gtext

;; draw_result: the end: YOU WIN! (flashing) or the place, the race's time, the best lap,
;; and after two seconds SPACE
draw_result:
        ld a,(cars+C_FIN)
        cp 1
        jr nz,dr_pl
        ld a,(map_tick)                 ; the winner: flashing yellow and white
        and 8
        ld hl,&FC
        jr z,dr_w
        ld hl,&FF
dr_w:   ld (st_win+4),hl
        ld hl,st_win
        ld de,txt_win
        call gtext
        jr dr_t
dr_pl:  add a,'0'
        ld (txt_res+7),a
        ld hl,st_res
        ld de,txt_res
        call gtext
dr_t:   ld a,(race_th)
        ld hl,(race_t)
        ld de,txt_rt+6
        call fmt_htime
        ld hl,st_rt
        ld de,txt_rt
        call gtext
        ld hl,(best)
        ld de,txt_bl+10
        call fmt_time
        ld hl,st_bl
        ld de,txt_bl
        call gtext
        ld hl,(end_t)
        ld de,-50
        add hl,de
        ret nc
        ld hl,st_again
        ld de,txt_again
        jp gtext

;; fmt_htime: A:HL = tenths of a second (24 bits) -> "H:MM:SS.T" at DE
fmt_htime:
        push de
        ld c,'0'                        ; the hours: 36000 tenths each
fh1:    ld de,36000
        or a
        sbc hl,de
        sbc a,0
        jr c,fh2
        inc c
        jr fh1
fh2:    add hl,de                       ; (back over: under an hour)
        pop de
        ld a,c
        ld (de),a
        inc de
        ld a,':'
        ld (de),a
        inc de
        push de
        ld de,600
        call div16                      ; HL = minutes
        ld a,l
        call dec2
        pop de
        ex de,hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld (hl),':'
        inc hl
        push hl
        ld hl,(div_rem)
        ld de,10
        call div16                      ; HL = seconds, div_rem = tenths
        ld a,l
        call dec2
        pop de
        ex de,hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld (hl),'.'
        inc hl
        ld a,(div_rem)
        add a,'0'
        ld (hl),a
        ret
;; num_tight: A (0-255) as its digits only at DE (DE moves on)
num_tight:
        push de
        ld de,ct_buf+12
        call dec3sp
        pop de
        ld hl,ct_buf+12
        ld b,3
nt1:    ld a,(hl)
        inc hl
        cp ' '
        jr z,nt2
        ld (de),a
        inc de
nt2:    djnz nt1
        ret
;; dec3sp: A (0-255) -> three characters at DE, leading zeros as spaces; dec3: with the zeros
dec3sp: ld c,' '
        jr d3s
dec3:   ld c,'0'
d3s:    ld b,'0'-1
d3a:    inc b
        sub 100
        jr nc,d3a
        add a,100
        ld (d3_v),a
        ld a,b
        cp '0'
        jr nz,dc3hu
        ld a,c                          ; no hundreds
dc3hu:    ld (de),a
        inc de
        ld (d3_h),a
        ld a,(d3_v)
        call dec2                       ; L tens, H units
        ld a,l
        cp '0'
        jr nz,d3t
        ld a,(d3_h)                     ; no tens either: a space only if no hundreds
        cp ' '
        ld a,'0'
        jr nz,d3t
        ld a,' '
d3t:    ld (de),a
        inc de
        ld a,h
        ld (de),a
        ret

;; catchup_prep: p_prog = the player's progress (laps + 1, then 1/256ths of a lap), lead_prog the
;; best rival's; p_top = V_TOP, plus up to 30 while the player is over 1/16 lap behind it
catchup_prep:
        ld a,(cars+C_LAP)
        inc a
        ld h,a
        ld a,(cars+C_S+1)
        ld l,a
        ld (p_prog),hl
        ld hl,0
        ld (lead_prog),hl
        ld ix,cars+CAR_SIZE
        ld b,NCAR-1
cu1:    ld a,(ix+C_LAP)
        inc a
        ld d,a
        ld e,(ix+C_S+1)
        ld hl,(lead_prog)
        or a
        sbc hl,de
        jr nc,cu2
        ld (lead_prog),de
cu2:    push de
        ld de,CAR_SIZE
        add ix,de
        pop de
        djnz cu1
        ld hl,(lead_prog)
        ld de,(p_prog)
        or a
        sbc hl,de                       ; the leader's lead
        ld de,V_TOP
        jr c,cu_t                       ; the player leads
        ld bc,-16
        add hl,bc
        jr nc,cu_t
        srl h
        rr l
        ld a,h
        or a
        jr nz,cu_m
        ld a,l
        cp 30
        jr c,cu_b
cu_m:   ld a,30
cu_b:   ld l,a
        ld h,0
        add hl,de
        ex de,hl
cu_t:   ld (p_top),de
        ld hl,(cars+C_FUEL)
        ld a,h
        or l
        ret nz
        ld hl,LIMP_V                    ; out of fuel
        ld (p_top),hl
        ret

;; hist_add: the player's lap just done (HL its time, IX the player): first of the last ten
hist_add:
        push hl
        ld hl,hist_t+17                 ; the others one down
        ld de,hist_t+19
        ld bc,18
        lddr
        ld hl,hist_l+8
        ld de,hist_l+9
        ld bc,9
        lddr
        pop hl
        ld (hist_t),hl
        ld a,(ix+C_LAP)
        ld (hist_l),a
        ld a,(hist_n)
        cp 10
        jr nc,ha1
        inc a
        ld (hist_n),a
ha1:    ld a,10
        ld (hist_dirty),a               ; all ten lines written again, one a frame
        ret

;; cpc_heads: the CPC screen's labels for the times (text rows 12-14)
cpc_heads:
        ld a,1
        ld (ft_pen),a
        xor a
        ld (ft_col),a
        ld a,12
        ld (ft_row),a
        ld hl,txt_crt
        call fprint
        xor a
        ld (ft_col),a
        ld a,13
        ld (ft_row),a
        ld hl,txt_cbest
        call fprint
        xor a
        ld (ft_col),a
        ld a,14
        ld (ft_row),a
        ld a,2
        ld (ft_pen),a
        ld hl,txt_clast
        jp fprint
;; cpc_times: once a frame: a line of the last ten laps (when they changed), the race's time
;; every 8th frame, the best lap when it changes (straight into the screen: fprint)
cpc_times:
        ld a,(hist_dirty)
        or a
        jr z,ctm2
        dec a
        ld (hist_dirty),a
        ld c,a                          ; the line: 0 the newest
        add a,15
        ld (ft_row),a
        xor a
        ld (ft_col),a
        ld a,1
        ld (ft_pen),a
        ld a,c
        or a
        jr nz,ctm0
        ld a,3                          ; the newest in red
        ld (ft_pen),a
ctm0:   ld a,(hist_n)
        cp c
        jr z,ctm_b
        jr c,ctm_b
        ld a,'L'
        ld (ct_buf),a
        ld b,0
        ld hl,hist_l
        add hl,bc
        ld a,(hl)
        ld de,ct_buf+1
        push bc
        call dec3sp
        pop bc
        ld a,' '
        ld (ct_buf+4),a
        ld hl,hist_t
        add hl,bc
        add hl,bc
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ld de,ct_buf+5
        call fmt_time
        xor a
        ld (ct_buf+11),a
        ld hl,ct_buf
        call fprint
        jr ctm2
ctm_b:  ld hl,txt_c11
        call fprint
ctm2:   ld a,(map_tick)                 ; the race's time
        and 7
        cp 3
        jr nz,ctm3
        ld a,1
        ld (ft_pen),a
        ld a,5
        ld (ft_col),a
        ld a,12
        ld (ft_row),a
        ld a,(race_th)
        ld hl,(race_t)
        ld de,ct_buf
        call fmt_htime
        xor a
        ld (ct_buf+9),a
        ld hl,ct_buf
        call fprint
ctm3:   ld hl,(best)                    ; the best lap, when it changes
        ld de,(best_shown)
        or a
        sbc hl,de
        ret z
        ld hl,(best)
        ld (best_shown),hl
        ld a,h
        or l
        ret z
        ld a,2
        ld (ft_pen),a
        ld a,5
        ld (ft_col),a
        ld a,13
        ld (ft_row),a
        ld de,ct_buf
        call fmt_time
        xor a
        ld (ct_buf+6),a
        ld hl,ct_buf
        jp fprint
;; cpc_final: the order's heading: the result
cpc_final:
        ld a,3
        ld (ft_pen),a
        xor a
        ld (ft_col),a
        ld a,2
        ld (ft_row),a
        ld hl,txt_cfin
        jp fprint

;; fmt_time: HL = tenths of a second -> "M:SS.T" at DE
fmt_time:
        push de
        ld de,600
        call div16                      ; HL = minutes, div_rem = tenths in the minute
        ld a,l
        cp 10
        jr c,ft1
        ld a,9
ft1:    add a,'0'
        pop de
        ld (de),a
        inc de
        ld a,':'
        ld (de),a
        inc de
        push de
        ld hl,(div_rem)
        ld de,10
        call div16                      ; HL = seconds, div_rem = tenths
        ld a,l
        call dec2
        pop de
        ex de,hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld (hl),'.'
        inc hl
        ld a,(div_rem)
        add a,'0'
        ld (hl),a
        ret

;; dec2: A (0-99) -> L, H = two digits
dec2:   ld l,'0'-1
d2a:    inc l
        sub 10
        jr nc,d2a
        add a,'0'+10
        ld h,a
        ret

;; ---------------------------------------------------------------- the CPC's screen
cpc_title:
        xor a
        ld (xor_on),a
        call SCR_ACCESS
        ld a,2
        call SCR_SET_MODE
        ld a,1
        call TXT_SET_PEN                ; (the menu left another pen)
        ld hl,inks_cpc
        call set_inks
        ld hl,txt_ctitle
        call prints
        ld a,(laps)
        ld de,num_buf
        call dec3sp
        ld hl,num_buf                   ; (the leading spaces left out)
        ld b,3
ct_l:   ld a,(hl)
        inc hl
        cp ' '
        call nz,TXT_OUTPUT
        djnz ct_l
        ld hl,txt_ctitle2
        jp prints
;; cpc_race: the CPC's screen in a race (mode 2): the order (each car's laps, fuel, tyres, stops,
;; what it is doing), the player's fuel and tyres, the times, and a map of the track with every
;; car on it
cpc_race:
        ld ix,cars                      ; no dot drawn yet
        ld b,NCAR
        ld de,CAR_SIZE
cr_m:   ld (ix+C_MAPX),0
        ld (ix+C_MAPX+1),0
        add ix,de
        djnz cr_m
        ld a,2
        call SCR_SET_MODE
        call sh_clear                   ; (a fresh screen: nothing kept)
        ld a,1
        call TXT_SET_PEN
        ld hl,txt_crace
        call prints
        ld a,1
        call GRA_SET_PEN
        ld hl,(trk_x)
        ld de,(trk_y)
        call map_xy
        call GRA_MOVE_ABSOLUTE
        ld b,0
        ld hl,trk_x+2
        ld (cr_px),hl
        ld hl,trk_y+2
        ld (cr_py),hl
cr1:    push bc
        ld hl,(cr_px)
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (cr_px),hl
        push de
        ld hl,(cr_py)
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (cr_py),hl
        pop hl
        ld a,b
        cp 1
        jr nz,cr2
        ld hl,(trk_x)                   ; back to the start
        ld de,(trk_y)
cr2:    call map_xy
        call GRA_LINE_ABSOLUTE
        pop bc
        djnz cr1
        ret
;; map_xy: HL = x, DE = y (world units) -> DE = map x, HL = map y (the CPC's graphics): / 8 x
;; MAP_M / 128 (the track's own scale, to fit), from the map's middle (MAP_X, MAP_Y)
map_xy: push de
        call asr3
        ld a,MAP_M
        call smul16x8
        ld de,MAP_X
        add hl,de
        pop de
        push hl
        ex de,hl
        call asr3
        ld a,MAP_M
        call smul16x8
        ld de,MAP_Y
        add hl,de
        pop de
        ret
;; map_update: a little of the CPC's screen every frame: one rival's dot looked at (each every
;; 7th frame) and the player's, moved if they moved on the map; every other frame one line of the
;; order or of the player's fuel, tyres and stop (all of them every 22 frames)
map_update:
        ld hl,map_tick
        inc (hl)
        ld hl,mu_k
        inc (hl)
        ld a,(hl)
        cp NCAR
        jr c,mu_r
        ld a,1
        ld (hl),a
mu_r:   call mu_car                     ; rival A (1-7)
        xor a
        call mu_car                     ; the player
        ld a,(map_tick)
        rra
        ret c
        ld hl,mu_ln
        ld a,(hl)
        inc a
        cp 11
        jr c,mu_l1
        xor a
mu_l1:  ld (hl),a
        cp 8
        jp c,ord_line
        jp z,pan_fuel
        cp 9
        jp z,pan_tyre
        jp pan_msg
mu_k:   db 0
mu_ln:  db 0
mc_x:   dw 0
mc_y:   db 0
;; mu_car: car A's dot, if it moved on the map: the old one taken away, the new one drawn (both
;; XOR: what is under it comes back)
mu_car: ld ix,cars
        or a
        jr z,mc1
        ld b,a
        ld de,CAR_SIZE
mc0:    add ix,de
        djnz mc0
mc1:    ld a,(ix+C_S+1)                 ; the track's point (16 m: half a dot on the map)
        ld hl,trk_x
        call trk_word
        push hl
        ld a,(ix+C_S+1)
        ld hl,trk_y
        call trk_word
        ex de,hl
        pop hl
        call map_xy                     ; DE = x, HL = y
        ld a,(ix+C_PIT)                 ; in the pit lane: a little inside
        cp 2
        jr c,mc_np
        ld a,(ix+C_D+1)
        rlca
        jr nc,mc_np
        dec de
        dec de
        dec de
        dec de
mc_np:  ld a,l
        srl h
        rra
        ld (mc_y),a                     ; (as kept: y / 2)
        ld (mc_x),de
        ld a,(ix+C_MAPX)                ; where it is drawn now
        cp e
        jr nz,mc_mv
        ld a,(ix+C_MAPX+1)
        cp d
        jr nz,mc_mv
        ld a,(mc_y)
        cp (ix+C_MAPY)
        ret z
mc_mv:  ld e,(ix+C_MAPX)
        ld d,(ix+C_MAPX+1)
        ld a,d
        or e
        jr z,mc_new                     ; none yet
        ld l,(ix+C_MAPY)
        ld h,0
        add hl,hl
        call mu_dot                     ; the old one away
mc_new: ld de,(mc_x)
        ld (ix+C_MAPX),e
        ld (ix+C_MAPX+1),d
        ld a,(mc_y)
        ld (ix+C_MAPY),a
        ld l,a
        ld h,0
        add hl,hl
        jp mu_dot
;; mu_dot: car IX's mark XORed at DE (x), HL (y) (the graphics' units: x 0-639, y 0-399 up): the
;; player a ring, each rival a small block
mu_dot: ld (dk_x),de
        srl h
        rr l
        ld a,199
        sub l
        ld c,a                          ; C = y in pixels from the top
        push bc
        call is_player
        pop bc
        ld hl,dr_tab
        ld b,dr_rows
        jr nz,md2
        ld hl,dp_tab
        ld b,dp_rows
md2:    ld a,(dk_x)
        and 7
        add a,a
        add a,l
        ld l,a
        ld a,0
        adc a,h
        ld h,a
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                          ; HL = the table for this place in the byte
        ld a,b
        ld (dk_rows),a
        srl a
        neg
        add a,c
        ld (dk_y),a                     ; the top row
        ld de,(dk_x)
        srl d
        rr e
        srl d
        rr e
        srl d
        rr e
        ld a,e
        ld (dk_c0),a                    ; the centre's byte (column)
;; each row: the first byte's offset from the centre's byte, how many, their masks. Only the map's
;; columns (45-79) are touched.
        push ix                         ; (IX: the car, kept)
        push hl
        pop ix                          ; IX walks the table
dk_row: ld a,(ix+0)
        ld (dk_off),a
        ld b,(ix+1)                     ; B = the row's bytes
        inc ix
        inc ix
        ld a,(dk_y)
        cp 200
        jr nc,dk_skip                   ; off the screen
        ld l,a
        ld h,0
        add hl,hl
        ld de,row_addr
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)                       ; DE = the row on the screen
        ld a,(dk_c0)
        ld c,a
        ld a,(dk_off)
        add a,c
        ld c,a                          ; C = the first byte's column
        add a,e
        ld l,a
        ld a,0
        adc a,d
        ld h,a                          ; HL = its byte on the screen
dk_byte:
        ld a,c
        sub 45
        cp 35
        jr nc,dk_bx
        ld a,(ix+0)
        xor (hl)
        ld (hl),a
dk_bx:  inc hl
        inc ix
        inc c
        djnz dk_byte
        jr dk_rn
dk_skip:
        ld e,b                          ; past this row's masks
        ld d,0
        add ix,de
dk_rn:  ld hl,dk_y
        inc (hl)
        ld hl,dk_rows
        dec (hl)
        jr nz,dk_row
        pop ix
        ret
dk_x:   dw 0
dk_y:   db 0
dk_rows: db 0
dk_c0:  db 0
dk_off: db 0
;; ord_line: place A+1's line of the order: the car (the player's line inverted), laps done, fuel,
;; tyres, stops, what it is doing
ord_line:
        inc a
        ld b,a
        ld ix,cars
        ld c,0
ol_f:   ld a,(ix+C_POS)
        cp b
        jr z,ol_got
        ld de,CAR_SIZE
        add ix,de
        inc c
        ld a,c
        cp NCAR
        jr nz,ol_f
        ret
ol_got: ld a,b
        add a,2
        ld (ft_row),a
        xor a
        ld (ft_col),a
        ld a,c
        or a
        ld a,1
        jr nz,ol_p
        inc a
ol_p:   ld (ft_pen),a
        ld hl,ln_buf                    ; "n CAR n  LLL FFF% TTT%  SS STATE"
        ld a,b
        add a,'0'
        ld (hl),a
        inc hl
        ld (hl),' '
        inc hl
        ex de,hl
        ld hl,txt_you
        ld a,c
        or a
        jr z,ol_n
        ld hl,drv_names-12              ; a rival: its driver
        push bc
        ld b,c
        ld de,12
ol_d:   add hl,de
        djnz ol_d
        pop bc
        ld de,ln_buf+2
ol_n:   push bc
        ld bc,12
        ldir
        pop bc
ol_l:   ld a,(ix+C_LAP)
        inc a
        jr z,ol_l0
        dec a
ol_l0:  call dec3sp
        inc de
        ld a,' '
        ld (de),a
        inc de
        ld a,(ix+C_FUEL+1)
        call ol_pct
        ld a,(ix+C_WEAR+1)
        cpl
        call ol_pct
        ld a,(ix+C_STOPS)
        call dec3sp
        inc de
        ld a,' '
        ld (de),a
        inc de
        ld a,(ix+C_PIT)                 ; what it is doing
        add a,a
        ld l,a
        add a,a
        add a,l
        ld l,a
        ld h,0
        ld bc,txt_st
        add hl,bc
        ld a,(ix+C_FIN)
        or a
        jr z,ol_s
        ld hl,txt_sfin
ol_s:   ld a,(ix+C_FUEL)
        or (ix+C_FUEL+1)
        jr nz,ol_s2
        ld hl,txt_sout
ol_s2:  ld bc,6
        ldir
        ld hl,ln_buf
        jp fprint
;; ol_pct: A (256 parts) as "nnn% " at DE
ol_pct: call pct
        call dec3sp
        inc de
        ex de,hl
        ld (hl),'%'
        inc hl
        ld (hl),' '
        inc hl
        ex de,hl
        ret
;; pan_fuel, pan_tyre: the player's fuel ("FUEL  ##########  nn LAPS") and tyres, a bar of ten
;; (text row 12 and 13, from column 20); pan_msg: what the pits are doing, or what to do (row 14)
pan_fuel:
        ld a,(cars+C_FUEL+1)
        ld hl,txt_pfuel
        call pan_bar
        ld a,(cars+C_FUEL+1)            ; laps of fuel
        rrca
        rrca
        rrca
        and 31
        call dec3sp
        inc de
        ld hl,txt_plaps
        ld bc,6
        ldir
        ld a,12
        jr pan_out
pan_tyre:
        ld a,(cars+C_WEAR+1)
        cpl
        push af
        ld hl,txt_ptyre
        call pan_bar
        pop af
        call pct
        call dec3sp
        inc de
        ld hl,txt_ppc
        ld bc,6
        ldir
        ld a,13
pan_out:
        ld (ft_row),a
        ld a,20
        ld (ft_col),a
        ld a,1
        ld (ft_pen),a
        ld hl,ln_buf
        jp fprint
;; pan_bar: HL -> 6 letters, A (256 parts) -> ln_buf: the letters, a bar of ten, a space; DE after
pan_bar:
        push af
        ld de,ln_buf
        ld bc,6
        ldir
        pop af
        call pct
        ld b,'#'
        ld c,10
pb1:    sub 10
        jr nc,pb2
        ld b,'.'
pb2:    push af
        ld a,b
        ld (de),a
        inc de
        pop af
        dec c
        jr nz,pb1
        ld a,' '
        ld (de),a
        inc de
        ret
pan_msg:
        call pit_msg
        jr nz,pm1
        ld hl,txt_pkey-1
pm1:    inc hl                          ; (past the length)
        ld de,ln_buf
        ld bc,14
        ldir
        xor a
        ld (de),a
        ld a,14
        jr pan_out
;; ---------------------------------------------------------------- the race's text on the CPC screen
;; The firmware's text costs a few ms a character here (a line of the order put 25-35 ms on a
;; frame); the race's text (the order, the frames a second) is drawn straight into the screen
;; instead, from a copy of the font (characters 32-127, made at the start): 8 rows of two bytes a
;; character in mode 1, pen ft_pen on paper 0, at text column ft_col (0-39), row ft_row (0-24).
KL_L_ROM_ENABLE  equ &B906
KL_ROM_RESTORE   equ &B90C
TXT_GET_MATRIX   equ &BBA5
font_copy:
        ld a,32
        call TXT_GET_MATRIX             ; HL = character 32's matrix (the lower ROM's font)
        push hl
        call KL_L_ROM_ENABLE
        pop hl
        push af
        ld de,ft_font
        ld bc,96*8
        ldir
        pop af
        jp KL_ROM_RESTORE
;; fprint: HL -> text ending 0
fprint: ld a,(hl)
        or a
        ret z
        call fchar
        inc hl
        jr fprint
;; fchar: character A, then the column on (keeps HL); mode 2: a byte a row, pen 1 as it is, any
;; other pen inverted. Text rows 3-14, columns 0-44 (the order, the player's panel, the times) are
;; kept in scr_sh: a character already there (and in the same pen) is not drawn again
fchar:  push hl
        sub 32
        cp 96
        jr c,fc1
        xor a                           ; (anything else: a space)
fc1:    ld b,a                          ; B = the character - 32
        ld a,(ft_pen)
        dec a
        jr z,fc_0
        ld a,&FF
fc_0:   ld c,a                          ; C: what the rows are XORed with
        ld a,(ft_row)                   ; kept?
        sub 3
        cp 12
        jr nc,fc_d
        ld e,a
        ld a,(ft_col)
        cp 45
        jr nc,fc_d
        ld l,e                          ; scr_sh + (row - 3) x 45 + column
        ld h,0
        add hl,hl
        ld de,sh_row
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld l,a
        ld h,0
        add hl,de
        ld de,scr_sh
        add hl,de
        ld a,c
        and &80
        or b                            ; the character, b7 inverted
        inc a                           ; (never 0: 0 is "nothing drawn")
        cp (hl)
        jr z,fc_skip
        ld (hl),a
fc_d:   ld l,b                          ; its matrix
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,ft_font
        add hl,de
        ex de,hl                        ; DE = its matrix
        ld a,(ft_row)                   ; the screen: its top row's address + the column, then
        add a,a                         ; &800 a row down (mode 2: no row_addr each row)
        add a,a
        add a,a
        ld l,a
        ld h,0
        add hl,hl
        push bc
        ld bc,row_addr
        add hl,bc
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ld a,(ft_col)
        add a,l
        ld l,a
        ld a,0
        adc a,h
        ld h,a
        pop bc
        ld b,8
fc_r:   ld a,(de)
        inc de
        xor c
        ld (hl),a
        ld a,h
        add a,8
        ld h,a
        djnz fc_r
fc_skip:
        ld hl,ft_col
        inc (hl)
        pop hl
        ret
;; sh_clear: nothing drawn yet in fchar's kept rows
sh_clear:
        ld hl,scr_sh
        ld de,scr_sh+1
        ld bc,12*45-1
        ld (hl),0
        ldir
        ret
sh_row: dw 0, 45, 90, 135, 180, 225, 270, 315, 360, 405, 450, 495
ft_col: db 0
ft_row: db 0
ft_pen: db 1

;; make_rows: row_addr = the screen address of each pixel row (the screen at &C000)
make_rows:
        xor a
        ld (mr_y),a
        ld hl,row_addr
        ld c,0                          ; y
mr1:    ld a,c
        and 7
        add a,a
        add a,a
        add a,a
        add a,&C0
        ld d,a                          ; &C000 + (y & 7) x &800
        ld e,0
        push hl
        ld a,c
        srl a
        srl a
        srl a
        ld l,a
        ld h,0                          ; (y / 8) x 80
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        push hl
        add hl,hl
        add hl,hl
        pop bc
        push bc
        add hl,bc
        pop bc
        add hl,de
        ex de,hl
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld a,(mr_y)
        inc a
        ld (mr_y),a
        ld c,a
        cp 200
        jr nz,mr1
        ret
mr_y:   db 0

;; show_fps: once a second, the frames a second on the CPC's screen (row 25)
show_fps:
        call fps_count
        ret nc
        ld a,1
        ld (ft_pen),a
        ld a,73
        ld (ft_col),a
        xor a
        ld (ft_row),a                   ; the top right
        ld hl,txt_fps+1
        ld b,7
sf1:    ld a,(hl)
        push bc
        call fchar
        pop bc
        inc hl
        djnz sf1
        ret

;; ---------------------------------------------------------------- sound (the AY)
env_setup:
        ld a,7                          ; the mixer: tones A and B, noise on C
        ld c,%00011100
        call ay_reg
        ld a,6
        ld c,20
        call ay_reg
        ret
;; ay_reg: AY register A = C, straight through the PPI (not the firmware's MC_SOUND_REGISTER:
;; about 20 us, not over 100); DE, HL kept
ay_reg: di
        push de
        ld e,c
        ld b,&F4
        out (c),a                       ; the register's number on port A
        ld bc,&F6C0
        out (c),c                       ; select it
        ld c,0
        out (c),c
        ld b,&F4
        out (c),e                       ; the value
        ld bc,&F680
        out (c),c                       ; write it
        ld c,0
        out (c),c
        pop de
        ei
        ret
;; engine_sound: the engine of the car on screen (snd_car, 6 gears) on A and B, a knock or a
;; scrape on C
engine_sound:
        ld hl,(snd_car)
        ld de,C_V
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ;; the engine's speed: its gear's (C_GEAR), 60 + v x 160 / the gear's top, at most 220
        push hl
        ld hl,(snd_car)
        ld de,C_GEAR
        add hl,de
        ld a,(hl)
        call gear_topa                  ; HL = its top
        srl h
        rr l
        srl h
        rr l
        ex de,hl                        ; DE = top / 4
        pop hl
        push de
        ld a,40
        call mul16x8u                   ; v x 40
        pop de
        ld a,d
        or e
        jr z,es0
        call div16                      ; v x 160 / top
es0:    ld a,h
        or a
        jr nz,es_hi
        ld a,l
        cp 161
        jr c,es1
es_hi:  ld a,160
es1:    add a,60
        ld e,a                          ; 60-220: higher, faster
        ld hl,700
        ld d,0
        or a
        sbc hl,de
        sbc hl,de                       ; the tone period: 700 down to 260
        ld (eng_p),hl
        ld a,0
        ld c,l
        call ay_reg
        ld a,1
        ld hl,(eng_p)
        ld c,h
        call ay_reg
        ld hl,(eng_p)                   ; B: a little off A's, for the beat
        ld de,9
        add hl,de
        ld a,2
        ld c,l
        push hl
        call ay_reg
        pop hl
        ld a,3
        ld c,h
        call ay_reg
        ld a,8
        ld c,12
        call ay_reg
        ld a,9
        ld c,9
        call ay_reg
        ld a,(noise_t)                  ; a knock dying away
        or a
        jr z,es_q
        dec a
        ld (noise_t),a
es_q:   srl a
        ld c,a
        ld a,10
        jp MC_SOUND_REGISTER
bump_noise:
scrape: push ix                         ; only the car on screen's (snd_car)
        pop hl
        ld de,(snd_car)
        or a
        sbc hl,de
        ret nz
        ld a,30
        ld (noise_t),a
        ret
sound_off:
        ld a,8
        ld c,0
        call ay_reg
        ld a,9
        ld c,0
        call ay_reg
        ld a,10
        ld c,0
        jp MC_SOUND_REGISTER

;; ---------------------------------------------------------------- setting up the card
;; send_models: the models (speedway_<track>_m.inc: length, then the bytes of a command)
send_models:
        ld hl,models_stream
smd1:   ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,d
        or e
        ret z
        ld a,(hl)                       ; the command
        inc hl
        dec de
        call cmd
smd2:   ld a,(hl)
        call op
        inc hl
        dec de
        ld a,d
        or e
        jr nz,smd2
        call idle
        jr smd1

;; trk_word: HL = the word A of the table at HL
trk_word:
        ld e,a
        ld d,0
        add hl,de
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ret
;; send_path: the track's middle as path 0 (W_PATH: x y, z half the banked edge's height,
;; heading, roll), 32 points a command
send_path:
        xor a
        ld (sp_i),a
sp_c:   ld a,C_W_PATH
        call cmd
        xor a
        call op
        ld a,(sp_i)
        ld l,a
        ld h,0
        call op16
        ld a,32
        call op
        ld b,32
sp_p:   push bc
        ld a,(sp_i)
        ld hl,trk_x
        call trk_word
        call op16
        ld a,(sp_i)
        ld hl,trk_y
        call trk_word
        call op16
        ld a,(sp_i)
        ld l,a
        ld h,0
        ld de,trk_bank
        add hl,de
        ld a,(hl)
        srl a
        ld l,a
        ld h,0
        if TRACK==2
        push hl
        ld a,(sp_i)
        ld hl,trk_z
        call trk_word
        pop de
        add hl,de
        endif
        call op16
        ld a,(sp_i)
        ld hl,trk_h
        call trk_word
        call op16
        ld a,(sp_i)
        ld l,a
        ld h,0
        ld de,trk_roll
        add hl,de
        ld a,(hl)
        call op
        xor a
        call op
        ld hl,sp_i
        inc (hl)
        pop bc
        djnz sp_p
        call idle
        ld a,(sp_i)
        or a
        jr nz,sp_c
        ret

;; build_track: the mesh. A point's cross-section (inside to outside): the grass's inner edge,
;; the apron's, the road's inner and outer edges, the wall's top, the fence's top, the stands'
;; front and back (or the grass outside). Then 6 faces from each point to the next.
build_track:
        xor a
        ld (bt_i),a
bt_pt:  ;; the 8 vertices of point bt_i, sent as one W_VERTS
        ld a,C_W_VERTS
        call cmd
        ld a,(bt_i)
        call times10                    ; first = i x 10
        call op16
        ld a,NV_PT
        call op
        ld a,(bt_i)
        ld l,a
        ld h,0
        ld de,trk_stand
        add hl,de
        ld a,(hl)
        ld (bt_st),a
        ld hl,profile
        ld b,NV_PROF
bt_v:   push bc
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl                          ; DE = across
        ld c,(hl)
        inc hl                          ; C = height
        ld a,(hl)
        inc hl                          ; A: b0 banked, b1 only with the stands
        push hl
        ld (bt_fl),a
        and 2
        jr z,bt_h
        ld a,(bt_st)
        and 1                           ; (b0 the stands; b1 the pits)
        jr nz,bt_h
        ld c,0                          ; no stands: the flat ground
bt_h:   ld a,c
        ld (bt_z),a
        ld a,(bt_i)
        ld h,a
        ld l,0
        call track_point                ; tp_x, tp_y, tp_z (on the road), tp_bank
        ld hl,(tp_x)
        call op16
        ld hl,(tp_y)
        call op16
        ld a,(bt_fl)
        and 1
        ld hl,0
        jr z,bt_nb
        ld a,(tp_bank)
        ld l,a
bt_nb:  ld a,(bt_z)
        ld e,a
        ld d,0
        add hl,de
        if TRACK==2
        push hl
        ld a,(bt_i)
        ld hl,trk_z
        call trk_word
        pop de
        add hl,de
        endif
        call op16
        pop hl
        pop bc
        djnz bt_v
        ld hl,-GROOVE_W                 ; the groove's edges: either side of the racing line
        call bt_groove
        ld hl,GROOVE_W
        call bt_groove
        if TRACK==2
        ld hl,-56                       ; the kerbs' inner edges: a metre in from the road's edges
        call bt_edge
        ld hl,56
        call bt_edge
        ;; inside: the fence (17 m off the road; by the pits beyond the lane), the pit wall (only
        ;; along the lane: elsewhere it has no height, and its top is the dirt's edge)
        ld hl,-200
        ld a,(bt_st)
        bit 1,a
        jr z,bt_f1
        ld hl,-440
bt_f1:  push hl
        call bt_edge                    ; 12: the fence's foot
        ld hl,12
        ld (bt_eh),hl
        pop hl
        call bt_edge                    ; 13: its top (1.5 m)
        ld hl,0
        ld (bt_eh),hl
        ld hl,-66
        call bt_edge                    ; 14: the pit wall's foot (the grass's edge)
        ld a,(bt_st)
        and 4
        jr z,bt_f2
        ld hl,9
        ld (bt_eh),hl
bt_f2:  ld hl,-66
        call bt_edge                    ; 15: its top (1.1 m)
        ld hl,0
        ld (bt_eh),hl
        endif
        ld a,(bt_i)
        inc a
        ld (bt_i),a
        jp nz,bt_pt
        call idle
        ;; the faces: point i's six (a W_FACES each point)
        xor a
        ld (bt_i),a
bt_f:        ld a,(bt_i)
        call times10
        ld (bt_va),hl                   ; this point's first vertex
        ld a,(bt_i)
        inc a
        call times10
        ld (bt_vb),hl                   ; the next point's
        ld a,(bt_i)
        ld l,a
        ld h,0
        ld de,trk_stand
        add hl,de
        ld a,(hl)
        ld (bt_st),a
        ld hl,faces
        ld b,NF_PT
bt_fc:  push bc
        ld a,NF_PT                      ; the face's kind j: a W_FACES each, number j x 256 + i,
        sub b                           ; so the faces of a kind come one after another (the card's
        push hl                         ; lighting tables are kept from face to face)
        push af
        ld a,C_W_FACES
        call cmd
        pop af
        ld h,a
        ld a,(bt_i)
        ld l,a
        call op16
        ld a,1
        call op
        pop hl
        ld a,(hl)                       ; p (the inner corner), q (the outer)
        ld (bt_p),a
        inc hl
        ld a,(hl)
        ld (bt_q),a
        inc hl
        push hl
        if TRACK==2
        ld a,(bt_p)                     ; the pit wall's face where there is none: empty (a =
        cp 14                           ; 65535: the card passes over it at once)
        jr nz,bt_nw
        ld a,(bt_st)
        and 4
        jr nz,bt_nw
        push hl
        ld hl,65535
        call op16
        pop hl
        jr bt_aw
bt_nw:
        endif
        ld a,(bt_p)                     ; a = (i, p)
        call bt_vx
bt_aw:
        ld a,(bt_q)                     ; b = (i, q)
        call bt_vx
        ld a,(bt_q)                     ; c = (i+1, q)
        call bt_vy
        ld a,(bt_p)                     ; d = (i+1, p)
        call bt_vy
        pop hl
        ld a,(hl)                       ; colour
        ld (bt_col),a
        inc hl
        ld a,(hl)                       ; slot (&80-&82: chosen here)
        ld (bt_slot),a
        inc hl
        if TRACK==2
        xor a
        ld (bt_kv),a
        endif
        call bt_pick
        ld a,(bt_col)
        call op
        ld a,(bt_slot)
        call op
        if TRACK==2
        ld de,bt_uv                     ; flags u0 v0 u1 v1 (a kerb: its v1 by its length)
        ldi
        ldi
        ldi
        ldi
        ldi
        ld a,(bt_kv)
        or a
        jr z,bt_nk
        ld (bt_uv+4),a
bt_nk:  push hl
        ld hl,bt_uv
        ld e,5
        call opblk
        pop hl
        else
        ld e,5                          ; flags u0 v0 u1 v1
        call opblk
        endif
        pop bc
        dec b
        jp nz,bt_fc
        ld a,(bt_i)
        inc a
        ld (bt_i),a
        jp nz,bt_f
        jp idle
;; bt_pick: the face's colour and slot for point bt_i: &81 the infield (the pits by the main
;; straight in plain grey bands 32 m long, two shades; else the striped grass, slot 4), &80 the
;; stands (the crowd, slot 3) or the grass, &82 the road (asphalt and its lines, slot 0; the yard of
;; bricks at the line, slot 1)
bt_pick:
        ld a,(bt_slot)
        cp &81
        jr nz,bp1
        ld a,(bt_st)
        and 2
        ld a,&49                        ; the pits
        ld c,&24
        jp nz,bp_alt
        jp bp_grass
bp1:    cp &80
        jr nz,bp2
        ld a,(bt_st)
        and 1
        jr z,bp_grass
        ld a,3                          ; the crowd
        ld (bt_slot),a
        ret
bp2:
        if TRACK==2
        cp &86                          ; the dirt, or the pit wall's top
        jr nz,bp_d
        ld a,(bt_st)
        and 4
        ld a,&50
        jr z,bp_d1
        ld a,&6D
bp_d1:  ld (bt_col),a
        ld a,255
        ld (bt_slot),a
        ret
bp_d:   cp &83                          ; a kerb: red and white (slot 11) where trk_kerb has its
        jr z,bp_k1                      ; side (b0 the left, b1 the right), else the road's edge
        cp &85
        jr nz,bp_k3
        ld c,2
        jr bp_k2
bp_k1:  ld c,1
bp_k2:  push hl
        ld a,(bt_i)
        ld l,a
        ld h,0
        ld de,trk_kerb
        add hl,de
        ld a,(hl)
        pop hl
        and c
        ld a,0
        jr z,bp_kb
        push hl                         ; a kerb: a red and a white block every 3 m (the texture's
        ld a,(bt_i)                     ; 64 v; it repeats): v1 = 64 x the point's length / 3 m =
        ld l,a                          ; 16450 / trk_step, at most 255
        ld h,0
        ld de,trk_step
        add hl,de
        ld e,(hl)
        ld d,0
        ld hl,16450
        call div16
        ld a,h
        or a
        ld a,l
        jr z,bp_kv
        ld a,255
bp_kv:  ld (bt_kv),a
        pop hl
        ld a,11
        jr bp_kb
bp_k3:
        endif
        cp &82
        ret nz
        ld a,(bt_i)
        or a
        jr nz,bp_road
        ld a,1                          ; the bricks
        ld (bt_slot),a
        ret
bp_road:
        if TRACK==2

        endif
        xor a                           ; asphalt
bp_kb:  ld (bt_slot),a
        ret
bp_grass:
        ld a,4                          ; striped grass
        ld (bt_slot),a
        ret
bp_alt: ld b,a                          ; every other 2 points: the lighter shade
        ld a,(bt_i)
        and 2
        ld a,b
        jr z,bp_s
        add a,c
bp_s:   ld (bt_col),a
        ld a,255
        ld (bt_slot),a
        ret

;; times10: HL = A x NV_PT (10; the road course 16)
times10:
        ld l,a
        ld h,0
        if TRACK==2
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        else
        add hl,hl
        ld e,l
        ld d,h
        add hl,hl
        add hl,hl
        add hl,de
        endif
        ret
;; bt_groove: a vertex on the road at point bt_i, HL (units) across from the racing line there
;; (trk_line: units / 4), on the banked road
bt_groove:
        push hl
        ld a,(bt_i)
        ld l,a
        ld h,0
        ld de,trk_line
        add hl,de
        ld a,(hl)
        ld l,a
        rla
        sbc a,a
        ld h,a
        add hl,hl
        add hl,hl                       ; units
        pop de
        add hl,de
bt_edge:                                ; (bt_edge: a vertex HL units across from the middle)
        ex de,hl                        ; DE = across
        ld a,(bt_i)
        ld h,a
        ld l,0
        call track_point
        ld hl,(tp_x)
        call op16
        ld hl,(tp_y)
        call op16
        ld hl,(tp_z)
        if TRACK==2
        ld de,(bt_eh)                   ; (that far up)
        add hl,de
        endif
        jp op16
bt_vx:  ld de,(bt_va)
        jr bt_v2
bt_vy:  ld de,(bt_vb)
bt_v2:  push hl
        ld l,a
        ld h,0
        add hl,de
        call op16
        pop hl
        ret

;; the cross-section: across (2, units, + outwards), height (1, units), flags (b0 on the
;; banking, b1 the stands' (else the flat ground at 96 units out))
profile:
        dw -560
        db 0, 0                         ; 0 the grass's inner edge
        dw -160
        db 0, 0                         ; 1 the apron's inner edge
        dw -64
        db 0, 0                         ; 2 the road's inner edge
        dw 64
        db 0, 1                         ; 3 the road's outer edge (the wall's foot)
        dw 64
        db 9, 1                         ; 4 the wall's top (1.1 m)
        dw 58
        db 40, 1                        ; 5 the catch fence's top (5 m)
        dw 100
        db 14, 3                        ; 6 the stands' front
        dw 440
        db 150, 3                       ; 7 their back (19 m up)
;; the faces: p q (corner numbers), colour, slot (255 colour; &80 the stands or the grass),
;; flags (b0 lit, b1 hazed, b2 both sides), u0 v0 u1 v1
        if TRACK==2
faces:  db 0, 12, &84, 4, 3, 0, 0, 255, 64      ; the grass beyond the inside fence
        db 12, 13, &6D, 2, 7, 0, 0, 63, 64      ; the fence (both sides)
        db 12, 14, &84, &81, 3, 0, 0, 255, 64   ; the grass inside it (by the pits: the lane)
        db 14, 15, &FF, 2, 7, 0, 0, 63, 64      ; the pit wall (none elsewhere)
        db 15, 2, &50, &86, 3, 0, 0, 0, 0       ; a metre of dirt (by the pits: the wall's top)
        else
faces:  db 0, 1, &84, &81, 3, 0, 0, 255, 64    ; the infield grass, the pits by the main straight
        db 1, 2, &92, 255, 3, 0, 0, 0, 0        ; the apron and the warm-up lane
        endif
        if TRACK==2
        db 2, 10, &49, &83, 3, 0, 0, 4, 64      ; the left kerb (or the road's edge: &83, &85)
        db 10, 8, &49, &82, 3, 4, 0, 34, 64     ; the road inside the groove
        db 8, 9, &24, &82, 3, 34, 0, 44, 64     ; the groove: rubber laid down on the racing line
        db 9, 11, &49, &82, 3, 44, 0, 59, 64    ; the road outside it
        db 11, 3, &49, &85, 3, 59, 0, 63, 64    ; the right kerb
        else
        db 2, 8, &49, &82, 3, 0, 0, 34, 64      ; the road inside the groove (the bricks at the line)
        db 8, 9, &24, &82, 3, 34, 0, 44, 64     ; the groove: rubber laid down on the racing line
        db 9, 3, &49, &82, 3, 44, 0, 63, 64     ; the road outside it
        endif
        db 3, 4, &FF, 2, 3, 0, 0, 63, 64        ; the SAFER wall
        db 4, 6, &6D, 255, 3, 0, 0, 0, 0        ; the concourse behind the wall
        db 6, 7, &84, &80, 3, 0, 0, 63, 128     ; the stands (or the grass)

;; make_textures: six textures made here and written into the card's texture slots
;;   0 asphalt with the white lines, 1 the same with the yard of bricks, 2 the SAFER wall,
;;   3 a crowd, 4 striped grass, 5 a wheel (32 x 32)
make_textures:
        ld a,0
        call tx_asphalt
        ld a,0
        call tx_send
        ld a,1
        call tx_asphalt
        call tx_bricks
        ld a,1
        call tx_send
        call tx_wall
        ld a,2
        call tx_send
        call tx_crowd
        ld a,3
        call tx_send
        call tx_grass
        ld a,4
        call tx_send
        if TRACK==2
        call tx_kerbs                   ; the kerbs: red and white (slot 11)
        ld a,11
        call tx_send
        endif
        ld de,&B6DB                     ; light smoke: two greys
        ld c,200
        call tx_blob
        ld a,6
        ld c,32
        call tx_send_n
        ld de,&FCF8                     ; a spark: yellow and orange, small
        ld c,60
        call tx_blob
        ld a,7
        ld c,32
        call tx_send_n
        ld de,&4925                     ; dark smoke
        ld c,200
        call tx_blob
        ld a,8
        ld c,32
        call tx_send_n
        call tx_wheel
        ld a,5
        ld c,32
        call tx_send_n
        ;; the sky's panoramas (W_SKYLAYER): clouds drifting (slot 9), hills before them (slot 10)
        call tx_clouds
        ld a,9
        call tx_send_wide
        call tx_hills
        ld a,10
        call tx_send_wide
        ld hl,sky_l0
        ld a,C_W_SKYLAYER
        call cmd
        ld e,13
        call opblk
        ld hl,sky_l1
        ld a,C_W_SKYLAYER
        call cmd
        ld e,13
        jp opblk
;; tx_send_wide: slot A from tex as 128 x 32 (sent as 64 x 64's 4K, then its size put right)
tx_send_wide:
        push af
        call tx_send
        pop af
        push af
        ld a,C_TEX_DEF
        call cmd
        pop af
        call op
        ld a,128
        call op
        ld a,32
        jp op
;; tx_clouds: 128 x 32, see-through but for puffs of cloud (ellipses twice as wide as high: white
;; on top, grey below)
tx_clouds:
        ld hl,tex
        ld (hl),SKY_KEY
        ld de,tex+1
        ld bc,4095
        ldir
        ld b,13
tcl1:    push bc
        call rand
        and 127
        ld (tc_x),a
        call rand
        and 15
        add a,7
        ld (tc_y),a                     ; 7-22
        call rand
        and 3
        add a,3
        ld (tc_r),a                     ; 3-6
        ld b,a
        ld a,b
        neg
        ld (tc_dy),a                    ; dy from -r
tcl2:    ld a,(tc_r)
        add a,a
        neg
        ld (tc_dx),a                    ; dx from -2r
tcl3:    ;; inside when dx^2 + 4 dy^2 <= 4 r^2
        ld a,(tc_dx)
        call tc_sq
        push hl
        ld a,(tc_dy)
        call tc_sq
        add hl,hl
        add hl,hl
        pop de
        add hl,de
        push hl
        ld a,(tc_r)
        call tc_sq
        add hl,hl
        add hl,hl
        pop de
        or a
        sbc hl,de                       ; 4r^2 - (dx^2 + 4dy^2)
        jr c,tcl_n
        ld a,(tc_y)                     ; the row: y + dy (0-31)
        ld hl,tc_dy
        add a,(hl)
        cp 32
        jr nc,tcl_n
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl                       ; x 128
        ld a,(tc_x)
        ld de,tc_dx
        ex de,hl
        add a,(hl)
        ex de,hl
        and 127
        ld e,a
        ld d,0
        add hl,de
        ld de,tex
        add hl,de
        ld a,(tc_dy)                    ; the colour by the height in the puff
        ld c,&FF                        ; white
        bit 7,a
        jr nz,tcl_c
        ld c,&DB                        ; light grey
        cp 2
        jr c,tcl_c
        ld c,&B6                        ; grey-blue underneath
tcl_c:   ld (hl),c
tcl_n:   ld a,(tc_r)
        add a,a
        ld b,a
        ld a,(tc_dx)
        inc a
        ld (tc_dx),a
        dec a
        cp b
        jp nz,tcl3
        ld a,(tc_r)
        ld b,a
        ld a,(tc_dy)
        inc a
        ld (tc_dy),a
        dec a
        cp b
        jp nz,tcl2
        pop bc
        dec b
        jp nz,tcl1
        ret
;; tc_sq: HL = A x A (A signed, -12..12)
tc_sq:  bit 7,a
        jr z,tq1
        neg
tq1:    ld e,a
        ld d,0
        ld hl,0
        ld b,a
        or a
        ret z
tq2:    add hl,de
        djnz tq2
        ret
;; tx_hills: 128 x 32, see-through above a line of hills (two waves), a light ridge, green below
tx_hills:
        ld b,0
th1:    push bc
        ld a,b
        cp 128
        jr nc,th_e
        add a,a                         ; two waves round, and five
        ld e,a
        ld d,0
        ld hl,sin_tab
        add hl,de
        ld a,(hl)
        sra a
        sra a
        sra a
        sra a
        sra a                           ; -4..3
        ld c,a
        ld a,b
        ld e,a
        add a,a
        add a,a
        add a,e                         ; x 5
        add a,40
        ld e,a
        ld d,0
        ld hl,sin_tab
        add hl,de
        ld a,(hl)
        sra a
        sra a
        sra a
        sra a
        sra a
        add a,c
        add a,20                        ; the ridge: row 12-27
        ld c,a
        ld e,b                          ; the column: tex + y x 128 + x
        ld b,0
th2:    ld a,b
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld d,0
        add hl,de
        push de
        ld de,tex
        add hl,de
        pop de
        ld a,b
        sub c
        ld d,SKY_KEY
        jr c,th3                        ; above the ridge
        ld d,&A4                        ; the ridge: light green
        jr z,th3
        ld d,&64                        ; then green
        cp 4
        jr c,th3
        ld d,&44                        ; then darker
th3:    ld (hl),d
        inc b
        ld a,b
        cp 32
        jr c,th2
        pop bc
        inc b
        jr th1
th_e:   pop bc
        ret
;; tx_send: texture A (64 x 64) from tex; tx_send_n: C wide and high (32 or 64)
tx_send:
        ld c,64
tx_send_n:
        ld (tx_slot),a
        ld a,c
        ld (tx_w),a
        xor a
        ld (tx_k),a
        ld hl,tex
        ld b,4                          ; 64 x 64: four pieces of 1K
        ld a,c
        cp 32
        jr nz,ts1
        ld b,1
ts1:    push bc
        ld a,C_MEM_WRITE                ; MEM_WRITE &520000 + slot x 16K + k x 1K
        call cmd
        xor a
        call op
        ld a,(tx_slot)
        and 3
        rrca
        rrca
        ld b,a
        ld a,(tx_k)
        add a,a
        add a,a
        add a,b
        call op
        ld a,(tx_slot)
        srl a
        srl a
        add a,&52
        call op
        push hl
        ld hl,1024
        call op16
        pop hl
        ld de,1024
ts2:    ld a,(hl)
        call op
        inc hl
        dec de
        ld a,d
        or e
        jr nz,ts2
        call idle
        ld a,(tx_k)
        inc a
        ld (tx_k),a
        pop bc
        djnz ts1
        ld a,C_TEX_DEF
        call cmd
        ld a,(tx_slot)
        call op
        ld a,(tx_w)
        call op
        ld a,(tx_w)
        jp op

;; texture makers: tex is 64 x 64 (a row of 64 for each v), u across. rnd keeps HL.
rnd:    push hl
        call rand
        pop hl
        ret
tx_asphalt:
        ld hl,tex
        ld bc,4096
ta1:    call rnd
        and 15
        ld d,&6D                        ; grey
        cp 9
        jr c,ta2
        ld d,&49                        ; darker
        cp 14
        jr c,ta2
        ld d,&91                        ; lighter specks
ta2:    ld (hl),d
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,ta1
        ld hl,tex+34                    ; the groove: rubber laid down
        ld b,64
ta4:    push bc
        push hl
        ld b,10
ta5:    call rnd
        and 3
        ld a,&24
        jr nz,ta6
        ld a,&49
ta6:    ld (hl),a
        inc hl
        djnz ta5
        pop hl
        ld de,64
        add hl,de
        pop bc
        djnz ta4
        ld hl,tex+1                     ; the white lines at the edges
        ld b,64
ta3:    ld (hl),&FF
        inc hl
        ld (hl),&FF
        ld de,59
        add hl,de
        ld (hl),&FF
        inc hl
        ld (hl),&FF
        ld de,3
        add hl,de
        djnz ta3
        ret
        if TRACK==2
;; tx_kerbs: red for v 0-31, white for 32-63 (a block of each along a point's length)
tx_kerbs:
        ld hl,tex
        ld de,tex+1
        ld bc,64*32-1
        ld (hl),&1C
        ldir
        ld hl,tex+64*32
        ld de,tex+64*32+1
        ld bc,64*32-1
        ld (hl),&FF
        ldir
        ret
        endif
tx_bricks:
        ld hl,tex+64*28                 ; six rows of bricks across: the yard of bricks
        ld bc,6*64
tb1:    call rnd
        and 3
        add a,a
        add a,a
        add a,&30                       ; reds
        ld d,a
        ld a,l
        and 7
        jr nz,tb2
        ld d,&6D                        ; the mortar
tb2:    ld (hl),d
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,tb1
        ld hl,tex+64*34                 ; the start line: white
        ld b,64
tb3:    ld (hl),&FF
        inc hl
        djnz tb3
        ret
tx_wall:
        ld hl,tex
        ld b,64                         ; v rows
tw1:    ld c,0                          ; u up the wall
tw2:    ld a,c
        ld d,&01                        ; the foot: dark blue
        cp 6
        jr c,tw3
        ld d,&FF                        ; white
        cp 38
        jr c,tw3
        ld d,&03                        ; a blue stripe
        cp 44
        jr c,tw3
        ld d,&FF
        cp 58
        jr c,tw3
        ld d,&92                        ; the grey top
tw3:    ld a,b                          ; the joints between panels: every 16
        and 15
        jr nz,tw4
        ld a,d
        cp &FF
        jr nz,tw4
        ld d,&B6
tw4:    ld (hl),d
        inc hl
        inc c
        ld a,c
        cp 64
        jr nz,tw2
        djnz tw1
        ret
tx_crowd:
        ld hl,tex
        ld b,64                         ; v (along the stands)
tc1:    ld c,0                          ; u (up them)
tc2:    ld a,b                          ; aisles
        cp 21
        jr z,tc_a
        cp 22
        jr z,tc_a
        cp 42
        jr z,tc_a
        cp 43
        jr z,tc_a
        ld a,c
        and 3
        jr z,tc_s                       ; the seat rows' fronts
        call rnd                        ; people: any colour
        and 7
        jr z,tc_s
        call rnd
        jr tc_w
tc_s:   ld a,&49
        jr tc_w
tc_a:   ld a,&92
tc_w:   ld (hl),a
        inc hl
        inc c
        ld a,c
        cp 64
        jr nz,tc2
        djnz tc1
        ret
tx_grass:
        ld hl,tex
        ld b,64
tg1:    ld a,b                          ; stripes: 16 rows one green, 16 the other
        and 16
        ld d,&84
        jr z,tg2
        ld d,&A4
tg2:    ld c,64
tg3:    call rnd
        and 7
        ld a,d
        jr nz,tg4
        add a,&20                       ; a lighter blade
tg4:    ld (hl),a
        inc hl
        dec c
        jr nz,tg3
        djnz tg1
        ret
tx_wheel:
        ;; 32 x 32: the tyre black, a yellow ring, the rim silver with spokes, the hub
        ld hl,tex
        ld (tw_ptr),hl
        ld b,0                          ; v
twv:    ld c,0                          ; u
twu:    ld a,c
        sub 16
        jp p,twa
        neg
twa:    ld e,a
        call mul8x8sq
        push hl
        ld a,b
        sub 16
        jp p,twb
        neg
twb:    ld e,a
        call mul8x8sq
        pop de
        add hl,de                       ; r^2
        ld a,h
        or a
        ld d,&00                        ; the tyre
        jr nz,tws
        ld a,l
        ld d,&24
        cp 200
        jr nc,tws
        ld d,&F8                        ; the yellow ring
        cp 150
        jr nc,tws
        ld d,&00
        cp 121
        jr nc,tws
        ld d,&B6                        ; the rim
        cp 16
        jr nc,twsp
        ld d,&6D                        ; the hub
        jr tws
twsp:   ld a,c                          ; spokes
        add a,b
        and 7
        jr nz,tws
        ld d,&49
tws:    ld hl,(tw_ptr)
        ld (hl),d
        inc hl
        ld (tw_ptr),hl
        inc c
        ld a,c
        cp 32
        jr nz,twu
        inc b
        ld a,b
        cp 32
        jr nz,twv
        ret

;; tx_blob: a round blob 32 x 32 of radius^2 C, its dots D or E at random, 0 (see-through) outside
tx_blob:
        ld (tb_cols),de
        ld a,c
        ld (tb_r2),a
        ld hl,tex
        ld (tw_ptr),hl
        ld b,0
tbv:    ld c,0
tbu:    ld a,c
        sub 16
        jp p,tba
        neg
tba:    ld e,a
        call mul8x8sq
        push hl
        ld a,b
        sub 16
        jp p,tbb
        neg
tbb:    ld e,a
        call mul8x8sq
        pop de
        add hl,de
        ld a,h
        or a
        ld d,0
        jr nz,tbw
        ld a,(tb_r2)
        cp l
        jr c,tbw                        ; outside
        jr z,tbw
        call rnd
        and 1
        ld a,(tb_cols)
        jr z,tbc
        ld a,(tb_cols+1)
tbc:    ld d,a
tbw:    ld hl,(tw_ptr)
        ld (hl),d
        inc hl
        ld (tw_ptr),hl
        inc c
        ld a,c
        cp 32
        jr nz,tbu
        inc b
        ld a,b
        cp 32
        jr nz,tbv
        ret
tb_cols: dw 0
tb_r2:  db 0

;; ---------------------------------------------------------------- arithmetic
;; mul8x8: HL = A x E (unsigned)
mul8x8: ld h,a
        ld l,0
        ld d,0
        ld b,8
m88:    add hl,hl
        jr nc,m88n
        add hl,de
m88n:   djnz m88
        ret
;; mul8x8sq: HL = A x E where A = E (a square), keeping B, C
mul8x8sq:
        push bc
        call mul8x8
        pop bc
        ret
;; mul8u: HL = H x L (unsigned)
mul8u:  ld a,h
        ld e,l
        jr mul8x8
;; mul16x8u: AHL = HL x A (unsigned; 24 bits), DE kept? no: DE used
mul16x8u:
        ex de,hl
        ld hl,0
        ld c,a
        xor a
        ld b,8
m16s:   sla c                           ; (the multiplier's leading 0s: nothing to shift yet)
        jr c,m16f
        djnz m16s
        ret
m16f:   ld l,e
        ld h,d
        dec b
        ret z
m168:   add hl,hl
        rla
        sla c
        jr nc,m168n
        add hl,de
        adc a,0
m168n:  djnz m168
        ret
;; smul16x8: HL = HL x A / 128 (both signed)
smul16x8:
        ld c,a
        xor h
        ld (sm_sign),a
        bit 7,h
        jr z,sm1
        call neghl
sm1:    ld a,c
        bit 7,a
        jr z,sm2
        neg
sm2:    call mul16x8u                   ; AHL
        add hl,hl
        rla
        ld l,h
        ld h,a
        ld a,(sm_sign)
        bit 7,a
        ret z
        jp neghl
;; smul16x8u: HL = HL (signed) x A (unsigned 0-255)
smul16x8u:
        ld c,a
        bit 7,h
        jr z,su1
        call neghl
        ld a,c
        call mul16x8u
        jp neghl
su1:    ld a,c
        jp mul16x8u
;; smul16x8u_256: HL = HL (signed, small) x A (unsigned) / 256
smul16x8u_256:
        ld c,a
        bit 7,h
        jr nz,s256n
        call mul16x8u
        ld l,h
        ld h,a
        ret
s256n:  call neghl
        ld a,c
        call mul16x8u
        ld l,h
        ld h,a
        jp neghl
;; smul8x8_128: HL = A x E / 128 (both signed bytes)
smul8x8_128:
        ld l,e
        ld h,0
        bit 7,e
        jr z,s88
        dec h
s88:    jp smul16x8
;; smul16x16_15: HL = HL x DE / 32768 (both signed)
smul16x16_15:
        ld a,h
        xor d
        ld (sm_sign),a
        bit 7,h
        call nz,neghl
        ex de,hl
        bit 7,h
        call nz,neghl
        call mul16                      ; DEHL
        sla h                           ; / 32768: DE x 2 + HL's top bit
        rl e
        rl d
        ex de,hl
        ld a,(sm_sign)
        bit 7,a
        ret z
        jp neghl
;; mul16: DEHL = HL x DE (unsigned)
mul16:  ld b,h
        ld c,l
        ld hl,0
        ld a,16
ml1:    add hl,hl
        rl e
        rl d
        jr nc,ml2
        add hl,bc
        jr nc,ml2
        inc de
ml2:    dec a
        jr nz,ml1
        ret
;; div16: HL = HL / DE (unsigned), div_rem the remainder
div16:  ld a,h
        ld c,l
        ld hl,0
        ld b,16
dv1:    sla c
        rla
        adc hl,hl
        sbc hl,de
        jr nc,dv2
        add hl,de
        jr dv3
dv2:    inc c
dv3:    djnz dv1
        ld (div_rem),hl
        ld h,a
        ld l,c
        ret
neghl:  xor a
        sub l
        ld l,a
        sbc a,a
        sub h
        ld h,a
        ret
;; arithmetic shifts right of HL (8 and more: the high byte moved down, then the rest)
asr11:  call asr8
        jr asr3
asr10:  call asr8
        jr asr2
asr9:   call asr8
        jr asr1
asr8:   ld l,h
        ld a,h
        rla
        sbc a,a
        ld h,a
        ret
asr7:   sra h                           ; (falling through: 4 us a bit, not a call's 8 more)
        rr l
asr6:   sra h
        rr l
asr5:   sra h
        rr l
asr4:   sra h
        rr l
asr3:   sra h
        rr l
asr2:   sra h
        rr l
asr1:   sra h
        rr l
        ret

;; ---------------------------------------------------------------- data

vp_all: dw 0, 0, 256, 212              ; the viewport: the picture shown (not all of the VRAM)

;; the Pagoda and the pylon, on the infield by the line (W_MODEL's operands)
pagoda_at:
        db 9
        dw PAG_X, PAG_Y, PAG_Z  ; inside the pits by the line (Daytona, Bathurst: the tower)
        db 0, 0, 0
        dw 819                  ; 0.4 m a model unit
        db 2
pylon_at:
        db 10
        dw PYL_X, PYL_Y, PAG_Z
        db 64, 0, 0
        dw 819
        db 2

;; the sky's panoramas: W_SKYLAYER n slot flags turn hor vscale drift par key
;; clouds: eight times round (a texel about a dot), rows 0-31 from about 22 down to 8 degrees
;; up, drifting; hills: eight times round, standing on the horizon
sky_l0: db 0, 9, 3
        dw 1024, 48, 120, 40
        db 0, SKY_KEY
sky_l1: db 1, 10, 3
        dw 1024, 31, 200, 0
        db 0, SKY_KEY
;; the sky (from the horizon up) and the ground (down): W_SKY's operands
sky_cmd:
        db 12, 8, 40, 26
        db &B3, &AF, &8F, &8B, &6B, &67, &47, &43, &23, &22, &03, &02
        db &A6, &A5, &84, &84, &64, &64, &44, &44
sky_end:

inks_cpc:
        db 1, 24, 20, 6, 1, 24, 20, 6, 1, 24, 20, 6, 1, 24, 20, 6, 1

txt_ctitle:
        db "SPEEDWAY 500",13,10,13,10
        if TRACK==2
        db "Bathurst: Mount Panorama, 6.2 km, up and down the mountain, V8 Supercars",13,10,13,10
        db "SPACE/FIRE: race  1-5: 5 10 50 100 161 laps (161: the 1000 km)",13,10
        endif
        if TRACK==1
        db "Daytona, 2.5 miles, stock cars, in 3D",13,10,13,10
        db "SPACE/FIRE: race  1-5: 5 10 50 100 200 laps (200: the 500 miles)",13,10
        endif
        if TRACK==0
        db "Indianapolis, 2.5 miles, IndyCars, in 3D",13,10,13,10
        db "SPACE/FIRE: race  1-5: 5 10 50 100 200 laps (200: the 500 miles)",13,10
        endif
        db "(the longer the race, the faster the rivals)",13,10
        db "Up: throttle  down: brake  C: camera",13,10
        db "A: autopilot  Q: give up  M: the menu",13,10
        db "G: the gearbox automatic or manual (shown by the gear: 3A, 3M)  Z / X: down / up a gear",13,10
        db "P: pit next time by (fuel lasts 32 laps, tyres about 26: worn ones slide)",13,10
        db "   or drive into the pit lane on the inside, at the start of the main straight",13,10
        db 13,10
        db "Laps: ",0
txt_ctitle2:
        db 0
txt_crace:
        if TRACK==2
        db "SPEEDWAY 500   BATHURST",13,10,13,10
        endif
        if TRACK==1
        db "SPEEDWAY 500   DAYTONA",13,10,13,10
        endif
        if TRACK==0
        db "SPEEDWAY 500   INDIANAPOLIS",13,10,13,10
        endif
        db "P DRIVER      LAP FUEL TYRE STOPS",0
txt_you:
        db "YOU         "
;; the rivals (cars 1-7): racing's legends, each track its own (12 letters each)
drv_names:
        if TRACK==2
        db "P. BROCK    ","C. LOWNDES  ","J. WHINCUP  ","M. SKAIFE   ","A. MOFFAT   ","D. JOHNSON  ","G. MURPHY   "
        endif
        if TRACK==1
        db "R. PETTY    ","D. EARNHARDT","J. GORDON   ","J. JOHNSON  ","D. WALTRIP  ","C.YARBOROUGH","D. PEARSON  "
        endif
        if TRACK==0
        db "A.J. FOYT   ","R. MEARS    ","A. UNSER    ","M. ANDRETTI ","CASTRONEVES ","S. DIXON    ","W. POWER    "
        endif
txt_st: db "      ", "PIT?  ", "PITS  ", "STOP  ", "OUT   "
txt_sfin: db "HOME  "
txt_sout: db "EMPTY "
txt_pfuel: db "FUEL  "
txt_ptyre: db "TYRES "
txt_plaps: db " LAPS",0
txt_ppc: db "%    ",0
txt_pkey: db "P: PIT STOP   "

;; the logo's shapes' places (x, y)
logo_at:
        dw 0, 14, 64, 14, 128, 14, 192, 14
        dw 0, 62, 64, 62, 128, 62, 192, 62
;; GTEXT: x y fg bg (2 each) font scale, then the text (length first)
        if TRACK==2
st_tn:  dw 96, 120, &FF, &FFFF
        db 0, 1
txt_tn: db 8,"BATHURST"
        endif
        if TRACK==1
st_tn:  dw 100, 120, &FF, &FFFF
        db 0, 1
txt_tn: db 7,"DAYTONA"
        endif
        if TRACK==0
st_tn:  dw 80, 120, &FF, &FFFF
        db 0, 1
txt_tn: db 12,"INDIANAPOLIS"
        endif
st_t2:  dw 48, 160, &FC, &FFFF
        db 0, 1
txt_t2: db 19,"SPACE OR FIRE: RACE"
st_t3:  dw 84, 176, &FF, &FFFF
        db 0, 1
txt_t3: db 8,"  5 LAPS"
st_go:  dw 104, 60, &E0, &FFFF
        db 0, 3
txt_go: db 2,"GO"
st_cnt: dw 116, 60, &FC, &FFFF
        db 0, 3
txt_cnt: db 1,"3"
st_lap: dw 4, 4, &FF, &0000
        db 0, 1
txt_lap: db 11,"LAP 1/5    "
st_pos: dw 210, 4, &FC, &0000
        db 0, 1
txt_pos: db 5,"P 1/8"
st_mph: dw 4, 196, &FF, &0000
        db 0, 1
        if TRACK==2
txt_mph: db 7," 000KMH"
        else
txt_mph: db 7," 000MPH"
        endif
st_time: dw 186, 196, &FF, &0000
        db 0, 1
txt_time: db 7," 0:00.0"
st_gr:  dw 64, 196, &FC, &0000
        db 0, 1
txt_gr: db 3,"1A "
st_ft:  dw 4, 186, &FF, &0000
        db 0, 1
txt_ft: db 11,"F100% T100%"
st_pm:  dw 72, 24, &FC, &0000
        db 0, 1
txt_pm1: db 14,"PIT: NEXT LAP "
        if TRACK==2
txt_pm2: db 14,"PIT LANE 60KMH"
        else
txt_pm2: db 14,"PIT LANE 60MPH"
        endif
txt_pm3: db 14,"FUEL AND TYRES"
txt_pm4: db 14,"  GO GO GO!   "
txt_pm5: db 14," OUT OF FUEL! "
txt_pm6: db 14,"LOW FUEL: P   "
txt_pm7: db 14,"OLD TYRES: P  "
st_best: dw 156, 186, &E0, &0000
        db 0, 1
txt_best: db 12,"BEST  0:00.0"
st_res: dw 32, 50, &FC, &FFFF
        db 0, 2
txt_res: db 12,"PLACE 1 OF 8"
st_rt:  dw 64, 100, &FF, &FFFF
        db 0, 1
txt_rt: db 14,"TIME 0:00:00.0"
st_win: dw 32, 40, &FC, &FFFF
        db 0, 3
txt_win: db 8,"YOU WIN!"
st_bl:  dw 64, 116, &E0, &FFFF
        db 0, 1
txt_bl: db 15,"BEST LAP 0:00.0"
st_again: dw 80, 150, &FF, &0000
        db 0, 1
txt_again: db 12,"SPACE: AGAIN"
txt_crt: db "RACE 0:00:00.0",0
txt_cbest: db "BEST  -     ",0
txt_clast: db "LAST LAPS",0
txt_cfin: db "  THE RESULT ",0
txt_c11: db "           ",0
lap_keys: db K_1, 5, K_2, 10, K_3, 50, K_4, 100, K_5, LAPS5
diff_add: db 0, 8, 16, 22, 28       ; the rivals' top speed more, by the laps chosen

        if TRACK==2
        include "speedway_bathurst.inc"
        endif
        if TRACK==1
        include "speedway_daytona.inc"
        endif
        if TRACK==0
        include "speedway_indy.inc"
        endif
        include "speedway_discs.inc"

;; ---------------------------------------------------------------- variables
saved_sp: dw 0
laps:   db 5
diff:   db 0
p_prog: dw 0
lead_prog: dw 0
p_top:  dw V_TOP
race_th: db 0
hist_n: db 0
hist_dirty: db 0
hist_l: ds 10
hist_t: ds 20
best_shown: dw 0
end_t:  dw 0
d3_v:   db 0
d3_h:   db 0
ct_buf: ds 16
demo:   db 0
finished: db 0
fin_next: db 1
cam_mode: db 0
c_down: db 0
p_down: db 0
a_down: db 0
count:  db 0
go_t:   db 0
dt:     db 1
in_thr: db 0
in_brk: db 0
in_steer: db 0
md_ink: db 2
st_want: db 0
steer_fx: dw 0
noise_t: db 0
snd_car: dw cars                ; the car heard (the one the camera shows)
map_tick: db 0
t_last: dw 0
t_count: dw 0
clk_acc: db 0
lap_t:  dw 0
race_t: dw 0
best:   dw 0
lastlap: dw 0
kn_i:   db 0
kn_j:   db 0
ps_ahead: dw 0
kn_hit: db 0
tw_ptr: dw 0
tx_k:   db 0
sp_i:   db 0
cam_back: dw 0
cam_up: dw 0
puff_next: db 0
xor_on: db 0
pf_x:   dw 0
pf_y:   dw 0
pf_z:   dw 0
pf_age: db 0
pf_kind: db 0
puffs:  ds NPUFF*8
drift:  dw 0
vt:     dw 0
eng_p:  dw 0
sm_sign: db 0
m_hi:   dw 0
div_rem: dw 0
num_buf: ds 5
tp_i:   db 0
tp_f:   db 0
tp_d:   dw 0
tp_x:   dw 0
tp_y:   dw 0
tp_z:   dw 0
tp_h:   dw 0
tp_bank: db 0
co_dist: db 0
cam_x:  dw 0
cam_y:  dw 0
cam_z:  dw 0
cam_yaw: dw 0
cam_pitch: dw 0
cam_roll_v: dw 0
cam_focal: db 190
cr_px:  dw 0
cr_py:  dw 0
        if TRACK==2
bt_eh:  dw 0
bt_kv:  db 0
bt_uv:  ds 5
        endif
bt_i:   db 0
bt_st:  db 0
bt_fl:  db 0
bt_z:   db 0
bt_p:   db 0
bt_col: db 0
bt_slot: db 0
bt_q:   db 0
bt_va:  dw 0
bt_vb:  dw 0
tx_slot: db 0
tc_x:   db 0
tc_y:   db 0
tc_r:   db 0
tc_dx:  db 0
tc_dy:  db 0
tx_w:   db 0
end_of_code:
;; the tables and buffers (made or cleared at the start), then the models (sent once, at the
;; start): the textures are made over them after that
row_addr: ds 400
ft_font: ds 96*8                        ; the font's characters 32-127 (font_copy)
ln_buf: ds 40                           ; a line of the CPC's text
cars:   ds NCAR*CAR_SIZE
        if TRACK==2
        include "speedway_bathurst_m.inc"
        endif
        if TRACK==1
        include "speedway_daytona_m.inc"
        endif
        if TRACK==0
        include "speedway_indy_m.inc"
        endif
models_end:
tex     equ models_stream               ; the textures as they are made (after send_models)
scr_sh  equ tex                         ; (in a race: what fchar last drew in text rows 3-14,
                                        ; columns 0-44; cleared by cpc_race)
end_of_program equ tex+64*64
        assert end_of_program < &A50D       ; (HIMEM with the card: its ROM's workspace is above)
        assert models_end < &A50D
