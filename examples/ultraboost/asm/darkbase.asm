;; darkbase.asm - DARK BASE: a first-person shooter in 3D on the V9990, in machine code.
;;
;; A base on a dead moon, overrun: find the red key, reach the exit. Cyborg grunts throw balls
;; of plasma, horned brutes charge and claw. One blaster, health and ammo lying about, doors
;; that slide up as you come to them, a red one that needs the key.
;;
;; The card does the 3D: at the start of a level the Z80 builds the walls from the map (a 32 x
;; 32 grid of 4 m cells) into the card's 3D world (W_VERTS, W_FACES: every wall face between a
;; floor cell and a wall cell, textured, lit by its direction, darker with distance), and paints
;; five wall textures (TEX_DEF). The enemies, pickups and the gun are pictures sent beforehand
;; by DBART.BIN. Each frame: the camera at the player's eye (W_CAMERA), the floor and ceiling
;; graded by distance (W_SKY), the walls (W_DRAW, through the Z-buffer), every enemy, corpse and
;; pickup as a billboard (W_SPRITE), plasma, blood and sparks (W_PARTS), the gun and the status
;; line (SPR_PUT, GTEXT), the V9990's pages flipped. The Z80 runs the game: moving and sliding
;; along walls, the doors, the enemies (they see you along the grid, chase, throw, claw), the
;; shots (along the aim, the nearest enemy before the wall), the AY's sounds, and the map on the
;; CPC's own screen.
;;
;; Keys: cursor keys or joystick (up/down: walk, left/right: turn), Z and X: step sideways,
;; SPACE or fire: shoot. Q: give up, M: the menu. Load DBART.BIN, then this at &4000 after
;; MEMORY &3FFF (DARKBASE.BAS).

        org &4000
        jp start

        include "ub.inc"

;; the constants come before their first use: RASM takes -X as +X for an X defined later
CELL    equ 64                  ; units (1/25.6 m) a cell: 2.5 m
WALL_H  equ 80                  ; the walls: 3.1 m
EYE     equ 41                  ; the eye: 1.6 m up
NVG     equ 33*33*2             ; the grid's vertices: two heights at every corner
PR      equ 88                  ; the player's radius (subunits: units x 8): 0.7 m
ER      equ 72                  ; an enemy's
DOOR_PASS equ 60                ; a door this far up can be walked under
DOOR_SPD equ 3                  ; units a tick x 4 (a door opens in about a second)
NE      equ 24                  ; enemies at most
NPK     equ 16                  ; pickups
NFB     equ 8                   ; plasma balls
NPT     equ 32                  ; particles
NDOOR   equ 12
E_SIZE  equ 16
PK_SIZE equ 6
FB_SIZE equ 8
PT_SIZE equ 10
D_SIZE  equ 8
KEY_T   equ &E3                 ; the art's see-through value
HAZE    equ &00                 ; far things fade into the dark
WALK_V  equ 48                  ; subunits a tick x 16 (4.7 m/s)
TURN_V  equ 100                 ; angle a tick (65536 a turn: 165 degrees a second)
FIRE_T  equ 105                 ; ticks between shots (0.35 s)

;; an enemy (IX)
E_T     equ 0                   ; 0 none, 1 a grunt, 2 a brute
E_X     equ 1                   ; 2: subunits
E_Y     equ 3                   ; 2
E_HP    equ 5
E_ST    equ 6                   ; 0 asleep, 1 chasing, 2 attacking, 3 hurt, 4 dead
E_TM    equ 7                   ; ticks / 2 left in this state
E_CD    equ 8                   ; ticks / 4 to the next attack
E_SEE   equ 9                   ; 1: it sees the player
E_VS    equ 10                  ; the card's actor: the way it was last sent (255 still, 254 unknown)
E_LK    equ 11                  ; and its look (0 walking, 1 attacking, 2 dead; 255 unknown)
E_DIST  equ 12                  ; the distance to the player in cells (rough, 255 far)
E_DIR   equ 13                  ; the way to the player along the map (MAP_DIRS; 255 none)
E_WANT  equ 14                  ; the way it wants to walk this frame (255: stand)

;; the card's commands not in ub.inc
C_ZBUF_CLEAR equ &02
C_VIEWPORT  equ &03
C_SCREEN    equ &15
C_MEM_WRITE equ &80
C_SPR_PUT   equ &9B
C_TEX_DEF   equ &B4
C_W_VERTS   equ &D5
C_W_FACES   equ &D6
C_W_CAMERA  equ &D7
C_W_DRAW    equ &D8
C_W_SKY     equ &D9
C_W_SPRITE  equ &DE
C_W_PARTS   equ &F4
MC_SOUND_REGISTER equ &BD34
SCR_SET_INK2 equ &BC32
TXT_SET_CURSOR equ &BB75
TXT_SET_PEN equ &BB90
K_Z     equ 71
K_X     equ 63

start:  push ix
        push iy
        ld (saved_sp),sp
        call gfx_on                     ; |GFX: B1, 256 x 212, 8 bits a dot
        ld a,C_DRAW_RESET
        call cmd
        ld a,C_SCREEN                   ; the HDMI output: the V9990's picture, at the size in use (&FF)
        call cmd
        xor a
        call op
        ld a,&FF
        call op
        ld a,C_VIEWPORT                 ; the whole picture
        call cmd
        ld hl,vp_all
        ld e,8
        call opblk
        ld a,1
        call gbuf                       ; two pages: drawn into the hidden one, flipped
        ld a,C_DRAW_MODE                ; the gun and the status line into the hidden page only
        call cmd
        ld a,1
        call op
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        call paint_walls                ; the wall textures (slots 0-4)
        call snd_setup

;; ---------------------------------------------------------------- the title (attract mode)
title:  call flushkeys
        call cpc_title
        xor a
        ld (level),a
        call level_start
        ld a,1
        ld (attract),a
ti_loop:
        call frame_time
        ld hl,(pang)                    ; the camera looks round the start
        ld a,(dt)
        ld e,a
        ld d,0
        add hl,de
        add hl,de
        add hl,de
        add hl,de
        ld (pang),hl
        call enemies_step
        call shots_step
        call parts_step
        call draw_frame
        ld hl,st_t1
        ld de,txt_t1
        call gtext
        ld hl,st_t2
        ld de,txt_t2
        call gtext
        call gflipq
        call snd_step
        ld a,K_SPACE
        call key
        jr nz,game
        ld a,J_FIRE1
        call key
        jr nz,game
        ld a,K_M
        call key
        jp nz,quit
        ld a,K_Q
        call key
        jp nz,quit
        jr ti_loop

;; ---------------------------------------------------------------- the game
game:   call flushkeys
        xor a
        ld (attract),a
        call level_start
        call cpc_map
        ld hl,msg_start
        call message
gm_loop:
        call frame_time
        call player_input
        call doors_step
        call enemies_step
        call shots_step
        call parts_step
        call pickups_check
        call draw_frame
        call gflipq
        call snd_step
        call cpc_dot
        call fps_count
        call c,cpc_fps
        ld a,(health)
        or a
        jp z,dead
        ld a,(at_exit)
        or a
        jp nz,done
        ld a,K_Q
        call key
        jp nz,title
        ld a,K_M
        call key
        jp nz,quit
        jr gm_loop

;; dead: the view sinks to the floor, then the message until SPACE
dead:   ld hl,txt_dead
        ld (big_txt),hl
        ld b,0
dd1:    push bc
        call frame_time
        call enemies_step
        call shots_step
        call parts_step
        ld a,(eye_h)
        cp 6
        jr c,dd2
        dec a
        ld (eye_h),a
dd2:    call draw_frame
        call big_text
        call gflipq
        call snd_step
        pop bc
        inc b
        ld a,b
        cp 60
        jr c,dd1
        call flushkeys
dd3:    call frame_time
        call draw_frame
        call big_text
        ld hl,st_again
        ld de,txt_again
        call gtext
        call gflipq
        call snd_step
        ld a,K_SPACE
        call key
        jp nz,game
        ld a,J_FIRE1
        call key
        jp nz,game
        ld a,K_Q
        call key
        jp nz,title
        ld a,K_M
        call key
        jp nz,quit
        jr dd3

;; done: the level's end: kills and time
done:   call snd_done
        ld a,(kills)
        call dec2
        ld (txt_kl+7),hl
        ld a,(n_enemy)
        call dec2
        ld (txt_kl+10),hl
        ld hl,(lv_time)
        ld de,txt_tm+6
        call fmt_time
        call flushkeys
dn1:    call frame_time
        call draw_frame
        ld hl,txt_done
        ld (big_txt),hl
        call big_text
        ld hl,st_kl
        ld de,txt_kl
        call gtext
        ld hl,st_tm
        ld de,txt_tm
        call gtext
        ld hl,st_again2
        ld de,txt_again2
        call gtext
        call gflipq
        call snd_step
        ld a,K_SPACE
        call key
        jp nz,title
        ld a,J_FIRE1
        call key
        jp nz,title
        ld a,K_M
        call key
        jp nz,quit
        jr dn1

quit:   call snd_off
        call flushkeys
        ld sp,(saved_sp)
        pop iy
        pop ix
        ret

;; ---------------------------------------------------------------- time
;; frame_time: dt = ticks (1/300 s) since the last frame, 1-30; the level's clock (tenths)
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
        cp 31
        jr c,ft_ok
ft_big: ld a,30
ft_ok:  or a
        jr nz,ft_nz
        inc a
ft_nz:  ld (dt),a
        ld hl,clk_acc
        add a,(hl)
ft1:    cp 30
        jr c,ft2
        sub 30
        push af
        ld hl,(lv_time)
        inc hl
        ld (lv_time),hl
        pop af
        jr ft1
ft2:    ld (clk_acc),a
        ld a,(dt)                       ; the message's time: ticks / 4
        srl a
        srl a
        inc a
        ld c,a
        ld a,(msg_t)
        or a
        ret z
        sub c
        jr nc,ft3
        xor a
ft3:    ld (msg_t),a
        ret

;; ---------------------------------------------------------------- a level
;; level_start: the map, the player, the things, the doors; the walls sent to the card
level_start:
        ld hl,lv0_map                   ; (one level so far)
        ld de,map
        ld bc,1024
        ldir
        ld a,(lv0_start)                ; the player: in the middle of his cell
        call cell_mid
        ld (px),hl
        ld a,(lv0_start+1)
        call cell_mid
        ld (py),hl
        ld a,(lv0_start+2)
        ld h,a
        ld l,0
        ld (pang),hl
        ld a,100
        ld (health),a
        ld a,50
        ld (ammo),a
        xor a
        ld (has_key),a
        ld (kills),a
        ld (at_exit),a
        ld (hurt_t),a
        ld (fire_cd),a
        ld (gun_f),a
        ld (msg_t),a
        ld (los_i),a
        ld a,EYE
        ld (eye_h),a
        ld hl,0
        ld (lv_time),hl
        ld hl,enemies                   ; everything cleared
        ld bc,NE*E_SIZE+NPK*PK_SIZE+NFB*FB_SIZE+NPT*PT_SIZE-1
        ld (hl),0
        ld d,h
        ld e,l
        inc de
        ldir
        ;; the things: enemies and pickups
        ld hl,lv0_things
        ld b,lv0_nthing
        ld ix,enemies
        ld iy,pickups
        xor a
        ld (n_enemy),a
lv1:    push bc
        ld a,(hl)
        inc hl
        ld c,a
        ld a,(hl)
        inc hl
        push hl
        call cell_mid
        ex de,hl                        ; DE = x
        pop hl
        ld a,(hl)
        inc hl
        push hl
        call cell_mid                   ; HL = y
        ld a,c
        cp 3
        jr nc,lv_pk
        ld (ix+E_T),a
        ld (ix+E_X),e
        ld (ix+E_X+1),d
        ld (ix+E_Y),l
        ld (ix+E_Y+1),h
        cp 1
        ld a,30                         ; a grunt's health
        jr z,lv_hp
        ld a,90                         ; a brute's
lv_hp:  ld (ix+E_HP),a
        ld (ix+E_DIST),255
        ld de,E_SIZE
        add ix,de
        ld a,(n_enemy)
        inc a
        ld (n_enemy),a
        jr lv_n
lv_pk:  ld (iy+0),a                     ; 3 health, 4 ammo, 5 the key
        ld (iy+1),e
        ld (iy+2),d
        ld (iy+3),l
        ld (iy+4),h
        ld de,PK_SIZE
        add iy,de
lv_n:   pop hl
        pop bc
        djnz lv1
        ;; the doors
        ld hl,lv0_doors
        ld de,doors
        ld b,lv0_ndoor
        ld a,b
        ld (n_door),a
lv_d:   ld a,(hl)                       ; x y axis, then height 0, its time
        ld (de),a
        inc hl
        inc de
        ld a,(hl)
        ld (de),a
        inc hl
        inc de
        ld a,(hl)
        ld (de),a
        inc hl
        inc de
        xor a
        ld (de),a                       ; +3 height (units x 4)
        inc de
        ld (de),a                       ; +4 0 shut, 1 opening, 2 open, 3 shutting
        inc de
        ld (de),a                       ; +5 ticks / 4 open
        inc de
        inc de
        inc de
        djnz lv_d
        call build_world
        call map_send                   ; the map and the enemies to the card
        call act_init
        call fps_reset
        call ticks
        ld (t_last),hl
        ret

;; cell_mid: A = a cell -> HL = its middle in subunits (A x 512 + 256)
cell_mid:
        ld h,a
        ld l,0
        add hl,hl
        inc h
        ret

;; ---------------------------------------------------------------- the walls into the card
;; build_world: the grid's corners (two heights each), each door's four corners, then a face for
;; every side of a floor cell that has a wall cell next to it, then the doors' faces
build_world:
        xor a
        ld (bw_y),a
bw_row: ld a,C_W_VERTS                  ; one row of corners: 33 x 2
        call cmd
        ld a,(bw_y)
        ld l,a
        ld h,0
        ld e,l
        ld d,h
        add hl,hl                       ; x 2
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl                       ; x 32
        add hl,de                       ; x 33
        add hl,hl                       ; x 2: the first
        call op16
        ld a,66
        call op
        ld a,(bw_y)
        ld h,a
        ld l,0
        srl h
        rr l
        srl h
        rr l                            ; y x 64
        ld (bw_vy),hl
        ld hl,0
        ld (bw_vx),hl
        ld b,33
bw_c:   push bc
        ld hl,(bw_vx)
        call op16
        ld hl,(bw_vy)
        call op16
        ld hl,0
        call op16
        ld hl,(bw_vx)
        call op16
        ld hl,(bw_vy)
        call op16
        ld hl,WALL_H
        call op16
        ld hl,(bw_vx)
        ld de,CELL
        add hl,de
        ld (bw_vx),hl
        pop bc
        djnz bw_c
        call idle
        ld a,(bw_y)
        inc a
        ld (bw_y),a
        cp 33
        jr c,bw_row
        ;; the doors' corners (all shut)
        ld a,(n_door)
        or a
        jr z,bw_f
        ld b,a
        xor a
bw_dv:  push bc
        push af
        call door_verts
        pop af
        inc a
        pop bc
        djnz bw_dv
        ;; the faces
bw_f:   ld hl,0
        ld (n_face),hl
        xor a
        ld (bw_y),a
bw_fy:  xor a
        ld (bw_x),a
bw_fx:  ld a,(bw_x)
        ld c,a
        ld a,(bw_y)
        ld b,a
        call map_at                     ; A = this cell
        cp 1
        jr c,bw_fl
        cp 4
        jr c,bw_nx                      ; a wall: its faces belong to its neighbours
bw_fl:  ld a,0                          ; east: x+1
        call bw_side
        ld a,1                          ; south: y+1
        call bw_side
        ld a,2                          ; west
        call bw_side
        ld a,3                          ; north
        call bw_side
bw_nx:  ld a,(bw_x)
        inc a
        ld (bw_x),a
        cp 32
        jr c,bw_fx
        call idle
        ld a,(bw_y)
        inc a
        ld (bw_y),a
        cp 32
        jr c,bw_fy
        ;; the doors' faces (both sides)
        ld a,(n_door)
        or a
        ret z
        ld b,a
        ld ix,doors
        ld hl,NVG
        ld (bw_va),hl
bw_df:  push bc
        ld a,C_W_FACES
        call cmd
        ld hl,(n_face)
        call op16
        inc hl
        ld (n_face),hl
        ld a,1
        call op
        ld hl,(bw_va)                   ; a b c d
        call op16
        inc hl
        call op16
        inc hl
        call op16
        inc hl
        call op16
        inc hl
        ld (bw_va),hl
        ld a,&49
        call op
        ld a,(ix+0)                     ; the slot: 3 a door, 4 the red one
        ld c,a
        ld a,(ix+1)
        ld b,a
        call map_at
        dec a
        call op
        ld a,7                          ; lit, hazed, both sides
        call op
        ld hl,bw_uv
        ld e,4
        call opblk
        ld de,D_SIZE
        add ix,de
        pop bc
        djnz bw_df
        jp idle

;; bw_side: A = a side (0 east, 1 south, 2 west, 3 north) of cell bw_x, bw_y: a face when the
;; cell there is a wall (1-3). Seen from this cell: a = the bottom left, b the bottom right,
;; c the top right, d the top left
bw_side:
        ld (bw_s),a
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld hl,side_tab                  ; dx dy (the neighbour), then left x y, right x y
        add hl,de
        add hl,de
        push hl
        ld a,(bw_x)
        add a,(hl)
        ld c,a
        inc hl
        ld a,(bw_y)
        add a,(hl)
        ld b,a
        call map_at
        pop hl
        or a
        ret z
        cp 4
        ret nc                          ; not a wall
        dec a
        ld (bw_slot),a
        inc hl
        inc hl
        ld a,(bw_x)                     ; the left corner
        add a,(hl)
        ld c,a
        inc hl
        ld a,(bw_y)
        add a,(hl)
        ld b,a
        inc hl
        push hl
        call corner
        ld (bw_vl),hl
        pop hl
        ld a,(bw_x)                     ; the right corner
        add a,(hl)
        ld c,a
        inc hl
        ld a,(bw_y)
        add a,(hl)
        ld b,a
        call corner
        ld (bw_vr),hl
        ld a,C_W_FACES
        call cmd
        ld hl,(n_face)
        call op16
        inc hl
        ld (n_face),hl
        ld a,1
        call op
        ld hl,(bw_vl)                   ; a: the left, at the floor
        call op16
        ld hl,(bw_vr)                   ; b: the right
        call op16
        inc hl                          ; c: the right, at the top
        call op16
        ld hl,(bw_vl)                   ; d: the left, at the top
        inc hl
        call op16
        ld a,&49
        call op
        ld a,(bw_slot)
        call op
        ld a,3                          ; lit, hazed
        call op
        ld hl,bw_uv
        ld e,4
        jp opblk
bw_uv:  db 0, 64, 64, 0                 ; u0 v0 u1 v1: the texture upright
;; side_tab: dx dy, left x y, right x y (corners from the cell's own), a pad
side_tab:
        db 1, 0, 1, 1, 1, 0, 0, 0       ; east
        db 0, 1, 0, 1, 1, 1, 0, 0       ; south (+y)
        db -1, 0, 0, 0, 0, 1, 0, 0      ; west
        db 0, -1, 1, 0, 0, 0, 0, 0      ; north (-y)

;; corner: C = x, B = y (0-32) -> HL = its floor vertex ((y x 33 + x) x 2; the top one + 1)
corner: ld l,b
        ld h,0
        ld e,l
        ld d,h
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,de
        ld e,c
        ld d,0
        add hl,de
        add hl,hl
        ret

;; door_verts: A = a door: its four corners sent (W_VERTS), the bottom ones at its height
door_verts:
        ld (dv_n),a
        add a,a
        add a,a
        add a,a                         ; x 8 (D_SIZE)
        ld e,a
        ld d,0
        ld ix,doors
        add ix,de
        ld a,C_W_VERTS
        call cmd
        ld a,(dv_n)
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        ld de,NVG
        add hl,de
        call op16
        ld a,4
        call op
        ;; the two ends: along x (axis 0) or along y (1), through the cell's middle
        ld h,(ix+0)
        ld l,0
        srl h
        rr l
        srl h
        rr l                            ; x x 64
        ld (dv_x0),hl
        ld h,(ix+1)
        ld l,0
        srl h
        rr l
        srl h
        rr l
        ld (dv_y0),hl
        ld a,(ix+2)
        or a
        jr nz,dv_ay
        ld hl,(dv_x0)                   ; along x: (x, y+32) to (x+64, y+32)
        ld (dv_ax),hl
        ld de,CELL
        add hl,de
        ld (dv_bx),hl
        ld hl,(dv_y0)
        ld de,CELL/2
        add hl,de
        ld (dv_ay2),hl
        ld (dv_by),hl
        jr dv_send
dv_ay:  ld hl,(dv_x0)                   ; along y: (x+32, y) to (x+32, y+64)
        ld de,CELL/2
        add hl,de
        ld (dv_ax),hl
        ld (dv_bx),hl
        ld hl,(dv_y0)
        ld (dv_ay2),hl
        ld de,CELL
        add hl,de
        ld (dv_by),hl
dv_send:
        ld a,(ix+3)                     ; the height (units)
        ld l,a
        ld h,0
        ld (dv_z),hl
        ld hl,(dv_ax)                   ; a: one end, at the bottom
        call op16
        ld hl,(dv_ay2)
        call op16
        ld hl,(dv_z)
        call op16
        ld hl,(dv_bx)                   ; b: the other end
        call op16
        ld hl,(dv_by)
        call op16
        ld hl,(dv_z)
        call op16
        ld hl,(dv_bx)                   ; c: the other end, at the top
        call op16
        ld hl,(dv_by)
        call op16
        ld hl,WALL_H
        call op16
        ld hl,(dv_ax)                   ; d: the first end, at the top
        call op16
        ld hl,(dv_ay2)
        call op16
        ld hl,WALL_H
        jp op16

;; map_at: C = x, B = y -> A = the map there (outside: 1, a wall)
map_at: ld a,c
        cp 32
        jr nc,ma_out
        ld a,b
        cp 32
        jr nc,ma_out
        push hl
        push de
        ld l,b
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld e,c
        ld d,0
        add hl,de
        ld de,map
        add hl,de
        ld a,(hl)
        pop de
        pop hl
        ret
ma_out: ld a,1
        ret

;; ---------------------------------------------------------------- what is solid
;; solid: DE = x, HL = y (subunits) -> NZ when that place is in a wall or a shut door
solid:  bit 7,d
        jr nz,so_yes
        bit 7,h
        jr nz,so_yes
        ld a,d
        srl a
        ld c,a
        ld a,h
        srl a
        ld b,a
;; solid_cell: C = x, B = y -> NZ when that cell stops things (DE, HL kept)
solid_cell:
        call map_at
        or a
        ret z                           ; floor
        cp 6
        jr z,so_no                      ; the exit
        cp 4
        jr c,so_yes                     ; a wall
        push hl                         ; a door: shut unless high enough
        push de
        push ix
        call door_find
        jr nz,so_d1
        ld a,(ix+3)
        cp DOOR_PASS
        jr nc,so_d0
so_d1:  pop ix
        pop de
        pop hl
        jr so_yes
so_d0:  pop ix
        pop de
        pop hl
        jr so_no
so_yes: or 1
        ret
so_no:  xor a
        ret

;; door_find: C = x, B = y -> IX = that door, Z; NZ when none (A used)
door_find:
        ld a,(n_door)
        or a
        jr z,df_no
        ld ix,doors
        ld e,a
df1:    ld a,(ix+0)
        cp c
        jr nz,df2
        ld a,(ix+1)
        cp b
        ret z
df2:    push de
        ld de,D_SIZE
        add ix,de
        pop de
        dec e
        jr nz,df1
df_no:  or 1
        ret

;; clear_at: DE = x, HL = y, coll_r = a radius (subunits) -> Z when the square there is clear
clear_at:
        ld (ca_x),de
        ld (ca_y),hl
        ld bc,(coll_r)
        ld hl,(ca_x)                    ; the four corners
        or a
        sbc hl,bc
        ex de,hl
        ld hl,(ca_y)
        or a
        sbc hl,bc
        call solid
        ret nz
        ld bc,(coll_r)
        ld hl,(ca_x)
        add hl,bc
        ex de,hl
        ld hl,(ca_y)
        or a
        sbc hl,bc
        call solid
        ret nz
        ld bc,(coll_r)
        ld hl,(ca_x)
        or a
        sbc hl,bc
        ex de,hl
        ld hl,(ca_y)
        add hl,bc
        call solid
        ret nz
        ld bc,(coll_r)
        ld hl,(ca_x)
        add hl,bc
        ex de,hl
        ld hl,(ca_y)
        add hl,bc
        jp solid

;; slide: (mv_x, mv_y) a place (subunits), mv_dx, mv_dy a move -> the place moved, along each
;; axis that is clear (sliding along walls); carry when neither was
slide:  ld hl,(mv_x)
        ld de,(mv_dx)
        add hl,de
        ex de,hl
        ld hl,(mv_y)
        call clear_at
        jr nz,sld1
        ld hl,(mv_x)
        ld de,(mv_dx)
        add hl,de
        ld (mv_x),hl
        ld a,1
        ld (sl_ok),a
        jr sld2
sld1:    xor a
        ld (sl_ok),a
sld2:    ld de,(mv_x)
        ld hl,(mv_y)
        ld bc,(mv_dy)
        add hl,bc
        call clear_at
        jr nz,sld3
        ld hl,(mv_y)
        ld de,(mv_dy)
        add hl,de
        ld (mv_y),hl
        or a
        ret
sld3:    ld a,(sl_ok)
        or a
        ret nz
        scf
        ret

;; ---------------------------------------------------------------- the enemies on the card
;; The card keeps a copy of the map (MAP_*) and moves each enemy as an actor (ACT_*): it slides
;; along walls, animates its steps and draws itself. The Z80 decides (asleep, chasing, attacking,
;; hurt, dead) and sends a way to walk only when it changes; the way comes from the map's flow to
;; the player's cell (MAP_FLOW when he changes cell, MAP_DIRS for all of them in one command).
;; The questions (ACT_GET, MAP_DIRS) go after the frame's drawing; their answers are read when the
;; next frame starts (the card idle then): the Z80 and the card work at the same time.

;; map_send: the level's map to the card: 32 x 32 cells of 64 units (the world's), codes as the
;; Z80's (1-3 walls, 4 5 doors: solid, 6 the exit and 7 an open door: open)
map_send:
        ld a,C_MAP_DEF
        call cmd
        ld a,32
        call op
        ld a,32
        call op
        ld hl,CELL
        call op16
        ld hl,0
        call op16
        call op16
        ld a,C_MAP_KIND
        call cmd
        ld a,6
        call op
        xor a
        call op
        ld a,C_MAP_KIND
        call cmd
        ld a,7
        call op
        xor a
        call op
        xor a
        ld (bw_y),a
ms1:    ld a,C_MAP_WRITE                ; a row a command
        call cmd
        ld a,(bw_y)
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        push hl
        call op16                       ; first: y x 32
        ld a,32
        call op
        pop hl
        ld de,map
        add hl,de
        ld e,32
        call opblk
        call idle
        ld a,(bw_y)
        inc a
        ld (bw_y),a
        cp 32
        jr c,ms1
        ret
;; map_door: IX = a door, A = its cell's code on the card's map now (and the flow again)
map_door:
        push af
        ld a,C_MAP_WRITE
        call cmd
        ld l,(ix+1)                     ; y x 32 + x
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld e,(ix+0)
        ld d,0
        add hl,de
        call op16
        ld a,1
        call op
        pop af
        call op
        ld a,255
        ld (fl_x),a                     ; (the way round has changed)
        ret

;; act_init: every actor off, every enemy's look and way unknown (act_sync sends them)
act_init:
        call drain
        xor a
        ld (q_pend),a
        ld a,255
        ld (fl_x),a
        ld ix,enemies
        xor a
        ld (as_i),a
ai1:    ld (ix+E_LK),255
        ld (ix+E_VS),254
        ld (ix+E_DIR),255
        ld (ix+E_WANT),255
        ld a,C_ACT_SET
        call cmd
        ld a,(as_i)
        call op
        ld b,19                         ; (all 0: off)
ai2:    push bc
        xor a
        call op
        pop bc
        djnz ai2
        ld de,E_SIZE
        add ix,de
        ld hl,as_i
        inc (hl)
        ld a,(hl)
        cp NE
        jr c,ai1
        jp idle
;; drain: any answers left unread thrown away
drain:  call idle
        ld bc,P_STAT
        in a,(c)
        and &40
        ret z
        ld bc,P_RES
        in a,(c)
        jr drain

;; act_sync: each enemy's look (ACT_SET) and way (ACT_VEL), sent when they change
act_sync:
        ld ix,enemies
        xor a
        ld (as_i),a
as1:    ld a,(ix+E_T)
        or a
        jr z,as_n
        ld a,(ix+E_ST)                  ; the look: 2 dead, 1 attacking, 0 walking or standing
        ld c,2
        cp 4
        jr z,as2
        ld c,1
        cp 2
        jr z,as2
        ld c,0
as2:    ld a,c
        cp (ix+E_LK)
        call nz,act_look
        ld a,(ix+E_WANT)
        cp (ix+E_VS)
        call nz,act_way
as_n:   ld de,E_SIZE
        add ix,de
        ld hl,as_i
        inc (hl)
        ld a,(hl)
        cp NE
        jr c,as1
        ret
;; act_look: A = the look for enemy IX (actor as_i): its frames, its place, standing
act_look:
        ld (ix+E_LK),a
        ld (al_lk),a
        ld (ix+E_VS),255                ; (ACT_SET leaves it standing)
        ld a,C_ACT_SET
        call cmd
        ld a,(as_i)
        call op
        ld a,(ix+E_T)                   ; the slot: 5 + 4 x (type - 1), + 2 attacking, + 3 dead
        dec a
        add a,a
        add a,a
        add a,5
        ld e,a
        ld a,(al_lk)
        or a
        jr z,al1
        inc a
al1:    add a,e
        call op
        ld a,(al_lk)                    ; frames: two steps walking, else one
        or a
        ld a,2
        jr z,al2
        ld a,1
al2:    call op
        ld a,5                          ; 5 steps a second
        call op
        ld l,(ix+E_X)
        ld h,(ix+E_X+1)
        call asr3
        call op16
        ld l,(ix+E_Y)
        ld h,(ix+E_Y+1)
        call asr3
        call op16
        ld hl,0
        call op16                       ; z
        call op16                       ; vx vy vz
        call op16
        call op16
        ld a,(ix+E_T)                   ; half its size: a grunt 26 (2 m), a brute 34
        cp 1
        ld hl,26
        jr z,al3
        ld hl,34
al3:    call op16
        ld a,(al_lk)                    ; on, key see-through, hazed; living ones slide on the map
        cp 2                            ; and step only while they move
        ld a,1+2+4
        jr z,al4
        ld a,1+2+4+8+16
al4:    call op
        ld a,KEY_T
        jp op
;; act_way: enemy IX (actor as_i) walks its E_WANT (255: stands): its velocity
act_way:
        ld a,(ix+E_WANT)
        ld (ix+E_VS),a
        ld (aw_a),a
        ld a,C_ACT_VEL
        call cmd
        ld a,(as_i)
        call op
        ld a,(aw_a)
        cp 255
        jr z,aw_st
        ld a,(ix+E_T)                   ; units a second: a grunt 61 (2.4 m/s), a brute 94 (3.7)
        cp 1
        ld hl,61
        jr z,aw1
        ld hl,94
aw1:    ld (aw_v),hl
        ld a,(aw_a)
        call cos_a
        ld hl,(aw_v)
        call smul16x8
        call op16
        ld a,(aw_a)
        call sin_a
        ld hl,(aw_v)
        call smul16x8
        call op16
        ld hl,0
        jp op16
aw_st:  ld hl,0
        call op16
        call op16
        jp op16

;; act_queries: after the frame's drawing: the flow again if the player has changed cell, then
;; every enemy's place (ACT_GET) and its way to him (MAP_DIRS)
act_queries:
        call player_cell
        ld a,(fl_x)
        cp c
        jr nz,aq_f
        ld a,(fl_y)
        cp b
        jr z,aq_g
aq_f:   ld a,c
        ld (fl_x),a
        ld a,b
        ld (fl_y),a
        ld a,C_MAP_FLOW
        call cmd
        ld hl,(px)
        call asr3
        call op16
        ld hl,(py)
        call asr3
        call op16
aq_g:   ld ix,enemies
        xor a
        ld (as_i),a
        ld (aq_n),a
aq1:    ld a,(ix+E_T)
        or a
        jr z,aq2
        ld hl,aq_n
        inc (hl)
        ld a,C_ACT_GET
        call cmd
        ld a,(as_i)
        call op
aq2:    ld de,E_SIZE
        add ix,de
        ld hl,as_i
        inc (hl)
        ld a,(hl)
        cp NE
        jr c,aq1
        ld a,(aq_n)
        or a
        ret z
        ld a,C_MAP_DIRS
        call cmd
        ld a,(aq_n)
        call op
        ld ix,enemies
        ld b,NE
aq3:    push bc
        ld a,(ix+E_T)
        or a
        jr z,aq4
        ld l,(ix+E_X)
        ld h,(ix+E_X+1)
        call asr3
        call op16
        ld l,(ix+E_Y)
        ld h,(ix+E_Y+1)
        call asr3
        call op16
aq4:    ld de,E_SIZE
        add ix,de
        pop bc
        djnz aq3
        ld a,1
        ld (q_pend),a
        ret
;; act_answers: (the card idle) the last frame's answers: each enemy's place, then its way
act_answers:
        ld a,(q_pend)
        or a
        ret z
        xor a
        ld (q_pend),a
        ld ix,enemies
        ld b,NE
an1:    push bc
        ld a,(ix+E_T)
        or a
        jr z,an2
        call res8                       ; x (units) -> subunits
        ld l,a
        call res8
        ld h,a
        add hl,hl
        add hl,hl
        add hl,hl
        ld (ix+E_X),l
        ld (ix+E_X+1),h
        call res8
        ld l,a
        call res8
        ld h,a
        add hl,hl
        add hl,hl
        add hl,hl
        ld (ix+E_Y),l
        ld (ix+E_Y+1),h
        call res8                       ; z, and whether it was stopped: not needed
        call res8
        call res8
an2:    ld de,E_SIZE
        add ix,de
        pop bc
        djnz an1
        ld ix,enemies
        ld b,NE
an3:    push bc
        ld a,(ix+E_T)
        or a
        jr z,an4
        call res8
        ld (ix+E_DIR),a
an4:    ld de,E_SIZE
        add ix,de
        pop bc
        djnz an3
        ret

;; ---------------------------------------------------------------- the player
player_input:
        ld a,(fire_cd)
        or a
        jr z,pi0
        ld hl,dt
        sub (hl)
        jr nc,pi00
        xor a
pi00:   ld (fire_cd),a
pi0:    ld a,(gun_f)
        or a
        jr z,pi01
        dec a
        ld (gun_f),a
pi01:   ld a,(hurt_t)
        or a
        jr z,pi02
        dec a
        ld (hurt_t),a
pi02:   ;; turning
        ld a,(dt)
        ld e,a
        ld d,0
        ld a,TURN_V
        call mul8de                     ; HL = TURN_V x dt
        ld (pi_turn),hl
        ld a,K_LEFT
        call key2
        jr z,pi_r
        ld hl,(pang)                    ; left: the angle up (y is to the left)
        ld de,(pi_turn)
        add hl,de
        ld (pang),hl
pi_r:   ld a,K_RIGHT
        call key2
        jr z,pi_m
        ld hl,(pang)
        ld de,(pi_turn)
        or a
        sbc hl,de
        ld (pang),hl
pi_m:   ;; walking: forward and sideways, then the move along the walls
        ld a,(dt)
        ld e,a
        ld d,0
        ld a,WALK_V
        call mul8de
        call asr4                       ; subunits this frame
        ld (pi_v),hl
        ld hl,0
        ld (pi_f),hl
        ld (pi_s),hl
        ld a,K_UP
        call key2
        jr z,pi_m1
        ld hl,(pi_v)
        ld (pi_f),hl
pi_m1:  ld a,K_DOWN
        call key2
        jr z,pi_m2
        ld hl,(pi_v)
        call neghl
        ld (pi_f),hl
pi_m2:  ld a,K_X                        ; X: a step to the right
        call key
        jr z,pi_m3
        ld hl,(pi_v)
        ld (pi_s),hl
pi_m3:  ld a,K_Z
        call key
        jr z,pi_m4
        ld hl,(pi_v)
        call neghl
        ld (pi_s),hl
pi_m4:  ;; dx = f cos + s sin, dy = f sin - s cos (the right is (sin, -cos))
        ld a,(pang+1)
        call cos_a
        ld (pi_c),a
        ld a,(pang+1)
        call sin_a
        ld (pi_sn),a
        ld hl,(pi_f)
        ld a,(pi_c)
        call smul16x8
        push hl
        ld hl,(pi_s)
        ld a,(pi_sn)
        call smul16x8
        pop de
        add hl,de
        ld (mv_dx),hl
        ld hl,(pi_f)
        ld a,(pi_sn)
        call smul16x8
        push hl
        ld hl,(pi_s)
        ld a,(pi_c)
        call smul16x8
        pop de
        ex de,hl
        or a
        sbc hl,de
        ld (mv_dy),hl
        ld a,h
        or l
        ld hl,(mv_dx)
        or h
        or l
        jr z,pi_fire
        ld hl,(px)
        ld (mv_x),hl
        ld hl,(py)
        ld (mv_y),hl
        ld hl,PR
        ld (coll_r),hl
        call slide
        ld hl,(mv_x)
        ld (px),hl
        ld hl,(mv_y)
        ld (py),hl
        ld hl,bob                       ; the step's bob
        ld a,(dt)
        add a,(hl)
        ld (hl),a
        ;; the exit
        ld de,(px)
        ld hl,(py)
        ld a,d
        srl a
        ld c,a
        ld a,h
        srl a
        ld b,a
        call map_at
        cp 6
        jr nz,pi_fire
        ld a,1
        ld (at_exit),a
pi_fire:
        ld a,K_SPACE
        call key
        jr nz,pi_sh
        ld a,J_FIRE1
        call key
        jr nz,pi_sh
        ld a,J_FIRE2
        call key
        ret z
pi_sh:  ld a,(fire_cd)
        or a
        ret nz
        ld a,(ammo)
        or a
        jr nz,pi_sh2
        ld a,(msg_t)
        or a
        ret nz
        ld hl,msg_noammo
        jp message
pi_sh2: dec a
        ld (ammo),a
        ld a,FIRE_T
        ld (fire_cd),a
        ld a,3
        ld (gun_f),a
        call snd_shot
        call wake_near
        jp shoot

;; key2: A = a cursor key -> NZ when it or its joystick twin is down (DE, HL kept)
key2:   push af
        call key
        jr nz,k2_y
        pop af
        push hl
        push de
        ld e,a
        ld d,0
        ld hl,k2_map
        add hl,de
        ld a,(hl)
        pop de
        pop hl
        jp key
k2_y:   pop af
        or 1
        ret
k2_map: db J_UP, J_RIGHT, J_DOWN, 0, 0, 0, 0, 0, J_LEFT   ; for K_UP 0, K_RIGHT 1, K_DOWN 2, K_LEFT 8

;; ---------------------------------------------------------------- the shot
;; shoot: along the aim, the nearest enemy whose middle is within its half-width of the line,
;; if it is nearer than the wall there; else sparks on the wall
shoot:  ld a,(pang+1)
        call cos_a
        ld (sh_c),a
        ld a,(pang+1)
        call sin_a
        ld (sh_s),a
        call ray_wall                   ; HL = the wall's distance (units)
        ld (sh_wall),hl
        ld hl,32767
        ld (sh_best),hl
        ld ix,enemies
        ld b,NE
        ld iy,0
sh1:    push bc
        ld a,(ix+E_T)
        or a
        jp z,sh_n
        ld a,(ix+E_ST)
        cp 4
        jp z,sh_n                       ; dead
        ld l,(ix+E_X)                   ; dx, dy in units
        ld h,(ix+E_X+1)
        ld de,(px)
        or a
        sbc hl,de
        call asr3
        ld (sh_dx),hl
        ld l,(ix+E_Y)
        ld h,(ix+E_Y+1)
        ld de,(py)
        or a
        sbc hl,de
        call asr3
        ld (sh_dy),hl
        ld hl,(sh_dx)                   ; along: dx c + dy s
        ld a,(sh_c)
        call smul16x8
        push hl
        ld hl,(sh_dy)
        ld a,(sh_s)
        call smul16x8
        pop de
        add hl,de
        bit 7,h
        jr nz,sh_n                      ; behind
        ld a,h
        or l
        jr z,sh_n
        ld (sh_f),hl
        ld hl,(sh_dy)                   ; across: dy c - dx s
        ld a,(sh_c)
        call smul16x8
        push hl
        ld hl,(sh_dx)
        ld a,(sh_s)
        call smul16x8
        ex de,hl
        pop hl
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld a,(ix+E_T)
        cp 1
        ld de,-15                       ; a grunt: 15 units either side
        jr z,sh_w
        ld de,-24
sh_w:   add hl,de
        jr c,sh_n                       ; wide of it
        ld hl,(sh_f)
        ld de,(sh_best)
        or a
        sbc hl,de
        jr nc,sh_n
        ld hl,(sh_f)
        ld (sh_best),hl
        push ix
        pop iy
sh_n:   ld de,E_SIZE
        add ix,de
        pop bc
        dec b
        jp nz,sh1
        ;; the nearest: before the wall?
        push iy
        pop hl
        ld a,h
        or l
        jr z,sh_miss
        ld hl,(sh_best)
        ld de,(sh_wall)
        or a
        sbc hl,de
        jr nc,sh_miss
        push iy
        pop ix
        ld c,15                         ; 15-29
        call rand_below
        add a,15
        jp hurt_enemy
sh_miss:
        ld hl,(sh_wall)                 ; sparks where it hit: the place along the aim
        ld de,-2
        add hl,de
        ld (sh_f),hl
        ld a,(sh_c)
        call smul16x8
        ld de,(px)
        call asr_px                     ; + px / 8
        ld (pt_x),hl
        ld hl,(sh_f)
        ld a,(sh_s)
        call smul16x8
        ld de,(py)
        call asr_px
        ld (pt_y),hl
        ld hl,EYE-4
        ld (pt_z),hl
        ld a,&FC                        ; yellow sparks
        ld b,5
        jp burst
;; asr_px: HL + DE / 8 (DE a place in subunits)
asr_px: push hl
        ex de,hl
        call asr3
        pop de
        add hl,de
        ret

;; ray_wall: from the player along (sh_c, sh_s) -> HL = the distance to a wall (units), in
;; steps of 4 units up to 2048
ray_wall:
        ld a,(sh_c)                     ; a step: 32 subunits along the aim (x 128 / 4)
        ld l,a
        rla
        sbc a,a
        ld h,a
        call asr2
        ld (rw_dx),hl
        ld a,(sh_s)
        ld l,a
        rla
        sbc a,a
        ld h,a
        call asr2
        ld (rw_dy),hl
        ld hl,(px)
        ld (rw_x),hl
        ld hl,(py)
        ld (rw_y),hl
        ld hl,0
        ld (rw_d),hl
rw1:    ld hl,(rw_x)
        ld de,(rw_dx)
        add hl,de
        ld (rw_x),hl
        ld hl,(rw_y)
        ld de,(rw_dy)
        add hl,de
        ld (rw_y),hl
        ld hl,(rw_d)
        ld de,4
        add hl,de
        ld (rw_d),hl
        ld de,2048
        or a
        sbc hl,de
        jr nc,rw_e
        ld de,(rw_x)
        ld hl,(rw_y)
        call solid
        jr z,rw1
rw_e:   ld hl,(rw_d)
        ret

;; hurt_enemy: IX = an enemy, A = the damage: blood, a cry, it wakes; at 0 it dies
hurt_enemy:
        ld c,a
        ld a,(ix+E_ST)
        cp 4
        ret z
        call enemy_pt                   ; pt_x, pt_y, pt_z: its middle
        push bc
        ld a,&1C                        ; red
        ld b,6
        call burst
        pop bc
        ld a,(ix+E_HP)
        sub c
        jr c,he_die
        jr z,he_die
        ld (ix+E_HP),a
        ld a,(ix+E_ST)
        or a
        jr nz,he1
        ld (ix+E_ST),1                  ; asleep: awake now
he1:    ld c,3
        call rand_below
        or a
        jr z,he2                        ; one time in three it keeps on
        ld (ix+E_ST),3                  ; hurt: it stops a moment
        ld (ix+E_TM),40
he2:    jp snd_pain
he_die: ld (ix+E_ST),4
        ld (ix+E_HP),0
        ld a,(kills)
        inc a
        ld (kills),a
        call enemy_pt
        ld a,&1C
        ld b,10
        call burst
        jp snd_die

;; enemy_pt: IX = an enemy -> pt_x, pt_y (units) its place, pt_z its middle's height
enemy_pt:
        ld l,(ix+E_X)
        ld h,(ix+E_X+1)
        call asr3
        ld (pt_x),hl
        ld l,(ix+E_Y)
        ld h,(ix+E_Y+1)
        call asr3
        ld (pt_y),hl
        ld hl,26
        ld (pt_z),hl
        ret

;; wake_near: the shot is heard: every enemy within 8 cells wakes
wake_near:
        ld ix,enemies
        ld b,NE
wn1:    ld a,(ix+E_T)
        or a
        jr z,wn2
        ld a,(ix+E_ST)
        or a
        jr nz,wn2
        ld a,(ix+E_DIST)
        cp 9
        jr nc,wn2
        ld (ix+E_ST),1
wn2:    ld de,E_SIZE
        add ix,de
        djnz wn1
        ret

;; ---------------------------------------------------------------- the doors
;; doors_step: a shut door opens when the player is in a cell next to it (the red one only with
;; the key); an open one shuts again after 4 s when nobody is in it
doors_step:
        ld a,(n_door)
        or a
        ret z
        ld b,a
        ld ix,doors
        xor a
        ld (dsn_i),a
ds1:    push bc
        ld a,(ix+4)
        or a
        jr nz,ds_mv
        ;; shut: the player next to it?
        call player_cell                ; C = x, B = y
        ld a,(ix+0)
        sub c
        call abs_a
        ld e,a
        ld a,(ix+1)
        sub b
        call abs_a
        add a,e
        cp 2
        jp nc,ds_n
        ld c,(ix+0)
        ld b,(ix+1)
        call map_at
        cp 5
        jr nz,ds_open
        ld a,(has_key)
        or a
        jr nz,ds_open
        ld a,(msg_t)
        or a
        jp nz,ds_n
        ld hl,msg_needkey
        call message
        jp ds_n
ds_open:
        ld (ix+4),1
        call snd_door
        jp ds_n
ds_mv:  cp 1
        jr nz,ds_2
        ld a,(dt)                       ; opening: up DOOR_SPD x dt / 4 ... a unit every tick or so
        srl a
        add a,(ix+3)
        cp WALL_H-2
        jr c,ds_up
        ld a,WALL_H-2
        ld (ix+4),2
        ld (ix+5),0
ds_up:  ld (ix+3),a
        cp DOOR_PASS                    ; high enough to pass: open on the card's map
        ld a,7
        call nc,map_door
        ld a,(dsn_i)
        call door_verts
        jp ds_n
ds_2:   cp 2
        jr nz,ds_3
        ld a,(dt)                       ; open: its time
        srl a
        srl a
        inc a
        add a,(ix+5)
        jr nc,ds_t
        ld a,255
ds_t:   ld (ix+5),a
        cp 255
        jp c,ds_n
        call player_cell                ; shut again unless the player is in it
        ld a,(ix+0)
        cp c
        jr nz,ds_sh
        ld a,(ix+1)
        cp b
        jp z,ds_n
ds_sh:  ld (ix+4),3
        ld c,(ix+0)                     ; shutting: solid on the card's map again
        ld b,(ix+1)
        call map_at
        call map_door
        call snd_door
        jp ds_n
ds_3:   ld a,(dt)                       ; shutting: down; back up if the player is under it
        srl a
        ld e,a
        ld a,(ix+3)
        sub e
        jr nc,ds_dn
        xor a
        ld (ix+4),0
ds_dn:  ld (ix+3),a
        call player_cell
        ld a,(ix+0)
        cp c
        jr nz,ds_d2
        ld a,(ix+1)
        cp b
        jr nz,ds_d2
        ld (ix+4),1
ds_d2:  ld a,(dsn_i)
        call door_verts
ds_n:   ld de,D_SIZE
        add ix,de
        ld hl,dsn_i
        inc (hl)
        pop bc
        dec b
        jp nz,ds1
        ret
;; door_verts uses IX: keep the loop's
player_cell:
        ld a,(px+1)
        srl a
        ld c,a
        ld a,(py+1)
        srl a
        ld b,a
        ret

abs_a:  bit 7,a
        ret z
        neg
        ret

;; ---------------------------------------------------------------- the enemies
;; enemies_step: one enemy a frame looks for the player along the grid; each awake one chases,
;; attacks when it can, and animates
enemies_step:
        ;; the next one's look
        ld a,(los_i)
        inc a
        cp NE
        jr c,es0
        xor a
es0:    ld (los_i),a
        add a,a
        add a,a
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld ix,enemies
        add ix,de
        ld a,(ix+E_T)
        or a
        jr z,es_all
        ld a,(ix+E_ST)
        cp 4
        jr z,es_all
        call enemy_look
es_all: ld ix,enemies
        ld b,NE
es1:    push bc
        ld a,(ix+E_T)
        or a
        jr z,es_n
        call enemy_step
es_n:   ld de,E_SIZE
        add ix,de
        pop bc
        djnz es1
        ret

;; enemy_look: IX: its distance in cells, and whether it sees the player (a line of cells with
;; no wall or shut door); seen from under 12 cells it wakes
enemy_look:
        ld a,(ix+E_X+1)
        srl a
        ld (lk_x0),a
        ld a,(ix+E_Y+1)
        srl a
        ld (lk_y0),a
        call player_cell
        ld a,c
        ld (lk_x1),a
        ld a,b
        ld (lk_y1),a
        ld a,(lk_x0)
        sub c
        call abs_a
        ld e,a
        ld a,(lk_y0)
        sub b
        call abs_a
        cp e
        jr nc,el1
        ld d,a                          ; the larger plus half the smaller
        ld a,e
        ld e,d
el1:    srl e
        add a,e
        ld (ix+E_DIST),a
        cp 14
        jr nc,el_no
        call los
        jr nz,el_no
        ld (ix+E_SEE),1
        ld a,(ix+E_DIST)
        cp 12
        ret nc
        ld a,(ix+E_ST)
        or a
        ret nz
        ld (ix+E_ST),1                  ; it wakes
        ld a,(attract)
        or a
        ret nz
        jp snd_wake
el_no:  ld (ix+E_SEE),0
        ret

;; los: the cells on the line from (lk_x0, lk_y0) to (lk_x1, lk_y1) -> Z when none stops it
los:    ld a,(lk_x1)
        ld hl,lk_x0
        sub (hl)
        ld (ls_dx),a                    ; signed
        ld a,(lk_y1)
        ld hl,lk_y0
        sub (hl)
        ld (ls_dy),a
        ld a,(ls_dx)
        call abs_a
        ld e,a
        ld a,(ls_dy)
        call abs_a
        cp e
        jr nc,lo1
        ld a,e
lo1:    or a
        ret z                           ; the same cell
        ld (ls_n),a                     ; steps: the larger
        ld b,a
        ;; x and y in 8.8, stepped by dx/n, dy/n
        ld a,(lk_x0)
        ld h,a
        ld l,128
        ld (ls_x),hl
        ld a,(lk_y0)
        ld h,a
        ld l,128
        ld (ls_y),hl
        ld a,(ls_dx)
        call ls_step
        ld (ls_sx),hl
        ld a,(ls_dy)
        call ls_step
        ld (ls_sy),hl
        ld a,(ls_n)
        ld b,a
lo2:    push bc
        ld hl,(ls_x)
        ld de,(ls_sx)
        add hl,de
        ld (ls_x),hl
        ld hl,(ls_y)
        ld de,(ls_sy)
        add hl,de
        ld (ls_y),hl
        ld a,(ls_x+1)
        ld c,a
        ld a,(ls_y+1)
        ld b,a
        call solid_cell
        pop bc
        ret nz
        djnz lo2
        xor a
        ret
;; ls_step: A = d (signed cells) -> HL = d x 256 / ls_n (signed)
ls_step:
        ld c,a
        call abs_a
        ld h,a
        ld l,0
        push bc
        ld a,(ls_n)
        ld e,a
        ld d,0
        call div16
        pop bc
        bit 7,c
        ret z
        jp neghl

;; enemy_step: IX = a live (or dead) enemy, for dt
enemy_step:
        ld (ix+E_WANT),255              ; (standing, unless it walks below)
        ld a,(ix+E_ST)
        cp 4
        ret z                           ; dead
        or a
        ret z                           ; asleep
        ;; the timers (ticks / 2, / 4)
        ld a,(dt)
        srl a
        inc a
        ld c,a
        ld a,(ix+E_TM)
        sub c
        jr nc,et1
        xor a
et1:    ld (ix+E_TM),a
        srl c
        inc c
        ld a,(ix+E_CD)
        sub c
        jr nc,et3
        xor a
et3:    ld (ix+E_CD),a
        ld a,(ix+E_ST)
        cp 2
        jp z,en_attack
        cp 3
        jr nz,en_chase
        ld a,(ix+E_TM)                  ; hurt: still until the time is up
        or a
        ret nz
        ld (ix+E_ST),1
        ret
en_chase:
        ;; an attack, if it can see the player and is ready
        ld a,(attract)
        or a
        jr nz,ec_mv
        ld a,(ix+E_SEE)
        or a
        jr z,ec_mv
        ld a,(ix+E_CD)
        or a
        jr nz,ec_mv
        ld a,(ix+E_T)
        cp 1
        jr nz,ec_br
        ld a,(ix+E_DIST)                ; a grunt: from under 10 cells, now and then
        cp 10
        jr nc,ec_mv
        ld c,24
        call rand_below
        or a
        jr nz,ec_mv
        ld (ix+E_ST),2
        ld (ix+E_TM),90                 ; 0.6 s's wind-up
        ret
ec_br:  call enemy_near                 ; a brute: when it is within a cell and a half
        jr nc,ec_mv
        ld (ix+E_ST),2
        ld (ix+E_TM),60
        ret
ec_mv:  ;; walk: towards the player (a grunt stops 3 cells off when it can see him), or round
        ;; something it is stuck on
        ld a,(ix+E_T)
        cp 1
        jr nz,ec_m0
        ld a,(ix+E_SEE)
        or a
        jr z,ec_m0
        ld a,(ix+E_DIST)
        cp 4
        ret c
ec_m0:  ld a,(ix+E_T)
        cp 2
        jr nz,ec_m1
        call enemy_near                 ; a brute next to him: no closer
        ret c
ec_m1:  ld a,(ix+E_DIR)                 ; walk the way the map's flow says (the card moves it)
        ld (ix+E_WANT),a
        ret
en_attack:
        ld a,(ix+E_TM)
        or a
        ret nz
        ld (ix+E_ST),1                  ; the wind-up over: the blow or the throw
        ld a,(ix+E_T)
        cp 1
        jr nz,ea_br
        ld c,100                        ; a grunt: 2-4 s to the next
        call rand_below
        add a,150
        ld (ix+E_CD),a
        jp throw
ea_br:  ld (ix+E_CD),90
        call enemy_near
        ret nc
        ld c,9                          ; a claw: 6-14
        call rand_below
        add a,6
        jp hurt_player

;; enemy_near: IX -> carry when it is within 1.4 cells of the player (|dx| + |dy| < 720 subunits)
enemy_near:
        call en_d
        ld de,-720
        add hl,de
        ccf
        ret
;; en_d: HL = |dx| + |dy| (subunits) from IX to the player
en_d:   ld l,(ix+E_X)
        ld h,(ix+E_X+1)
        ld de,(px)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        push hl
        ld l,(ix+E_Y)
        ld h,(ix+E_Y+1)
        ld de,(py)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        pop de
        add hl,de
        ret

;; to_player: IX -> A = the angle from it to the player (256 a turn)
to_player:
        ld hl,(px)
        ld e,(ix+E_X)
        ld d,(ix+E_X+1)
        or a
        sbc hl,de
        ld (at_dx),hl
        ld hl,(py)
        ld e,(ix+E_Y)
        ld d,(ix+E_Y+1)
        or a
        sbc hl,de
        ld (at_dy),hl
        jp atan2

;; throw: IX a grunt -> a ball of plasma from its hand towards the player
throw:  ld iy,balls
        ld b,NFB
th1:    ld a,(iy+0)
        or a
        jr z,th2
        ld de,FB_SIZE
        add iy,de
        djnz th1
        ret
th2:    ld (iy+0),1
        ld a,(ix+E_X)
        ld (iy+1),a
        ld a,(ix+E_X+1)
        ld (iy+2),a
        ld a,(ix+E_Y)
        ld (iy+3),a
        ld a,(ix+E_Y+1)
        ld (iy+4),a
        call to_player
        ld (iy+5),a
        ld (iy+6),200                   ; its life: ticks / 2
        jp snd_throw

;; hurt_player: A = the damage
hurt_player:
        ld c,a
        ld a,(attract)
        or a
        ret nz
        ld a,(health)
        sub c
        jr nc,hp1
        xor a
hp1:    ld (health),a
        ld a,12
        ld (hurt_t),a
        jp snd_hurt

;; ---------------------------------------------------------------- plasma balls
shots_step:
        ld iy,balls
        ld b,NFB
sb1:    push bc
        ld a,(iy+0)
        or a
        jp z,sb_n
        ld a,(dt)                       ; life
        srl a
        inc a
        ld c,a
        ld a,(iy+6)
        sub c
        jp c,sb_end
        ld (iy+6),a
        ld a,(dt)                       ; 10 m/s: 5.3 subunits a tick
        ld e,a
        ld d,0
        ld a,75                         ; (8 m/s)
        call mul8de
        call asr4
        ld (en_v),hl
        ld a,(iy+5)
        call cos_a
        ld hl,(en_v)
        call smul16x8
        ld e,(iy+1)
        ld d,(iy+2)
        add hl,de
        ld (iy+1),l
        ld (iy+2),h
        ld a,(iy+5)
        call sin_a
        ld hl,(en_v)
        call smul16x8
        ld e,(iy+3)
        ld d,(iy+4)
        add hl,de
        ld (iy+3),l
        ld (iy+4),h
        ;; a wall?
        ld e,(iy+1)
        ld d,(iy+2)
        ld l,(iy+3)
        ld h,(iy+4)
        call solid
        jr nz,sb_burst
        ;; the player? (within 0.9 m)
        ld l,(iy+1)
        ld h,(iy+2)
        ld de,(px)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld de,-116
        add hl,de
        jr c,sb_n
        ld l,(iy+3)
        ld h,(iy+4)
        ld de,(py)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld de,-116
        add hl,de
        jr c,sb_n
        ld c,8                          ; 5-12
        call rand_below
        add a,5
        call hurt_player
sb_burst:
        ld l,(iy+1)
        ld h,(iy+2)
        call asr3
        ld (pt_x),hl
        ld l,(iy+3)
        ld h,(iy+4)
        call asr3
        ld (pt_y),hl
        ld hl,EYE-4
        ld (pt_z),hl
        ld a,&9C                        ; orange
        ld b,6
        push iy
        call burst
        pop iy
sb_end: ld (iy+0),0
sb_n:   ld de,FB_SIZE
        add iy,de
        pop bc
        dec b
        jp nz,sb1
        ret

;; ---------------------------------------------------------------- particles
;; burst: B particles of colour A at (pt_x, pt_y, pt_z), thrown out at random
burst:  ld (bu_c),a
bu1:    push bc
        ld iy,parts
        ld b,NPT
bu2:    ld a,(iy+8)
        or a
        jr z,bu3
        ld de,PT_SIZE
        add iy,de
        djnz bu2
        pop bc
        ret                             ; all in use
bu3:    ld c,9                          ; -4..4 units from the place
        call rand_below
        sub 4
        ld e,a
        rla
        sbc a,a
        ld d,a
        ld hl,(pt_x)
        add hl,de
        ld (iy+0),l
        ld (iy+1),h
        ld c,9
        call rand_below
        sub 4
        ld e,a
        rla
        sbc a,a
        ld d,a
        ld hl,(pt_y)
        add hl,de
        ld (iy+2),l
        ld (iy+3),h
        ld hl,(pt_z)
        ld (iy+4),l
        ld (iy+5),h
        ld c,24                         ; up at first
        call rand_below
        add a,4
        ld (iy+6),a
        ld a,(bu_c)
        ld (iy+7),a
        ld c,60
        call rand_below
        add a,60
        ld (iy+8),a                     ; life: ticks / 2
        pop bc
        djnz bu1
        ret
;; parts_step: each particle rises and falls, and dies
parts_step:
        ld iy,parts
        ld b,NPT
ps1:    ld a,(iy+8)
        or a
        jr z,ps_n
        ld a,(dt)
        srl a
        inc a
        ld c,a
        ld a,(iy+8)
        sub c
        jr nc,ps2
        xor a
ps2:    ld (iy+8),a
        ld a,(iy+6)                     ; vz: down by dt / 2
        sub c
        ld (iy+6),a
        sra a
        sra a
        sra a
        ld e,a
        rla
        sbc a,a
        ld d,a
        ld l,(iy+4)
        ld h,(iy+5)
        add hl,de
        bit 7,h
        jr z,ps3
        ld hl,0                         ; on the floor
ps3:    ld (iy+4),l
        ld (iy+5),h
ps_n:   ld de,PT_SIZE
        add iy,de
        djnz ps1
        ret

;; ---------------------------------------------------------------- pickups
pickups_check:
        ld iy,pickups
        ld b,NPK
pc1:    push bc
        ld a,(iy+0)
        or a
        jr z,pc_n
        ld l,(iy+1)
        ld h,(iy+2)
        ld de,(px)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld de,-200
        add hl,de
        jr c,pc_n
        ld l,(iy+3)
        ld h,(iy+4)
        ld de,(py)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld de,-200
        add hl,de
        jr c,pc_n
        ld a,(iy+0)
        cp 3
        jr nz,pc_a
        ld a,(health)                   ; health: +25 up to 100 (left when full)
        cp 100
        jr nc,pc_n
        add a,25
        cp 100
        jr c,pc_h
        ld a,100
pc_h:   ld (health),a
        ld hl,msg_health
        jr pc_take
pc_a:   cp 4
        jr nz,pc_k
        ld a,(ammo)                     ; ammo: +20 up to 200
        cp 200
        jr nc,pc_n
        add a,20
        cp 200
        jr c,pc_am
        ld a,200
pc_am:  ld (ammo),a
        ld hl,msg_ammo
        jr pc_take
pc_k:   ld a,1
        ld (has_key),a
        ld hl,msg_key
pc_take:
        ld (iy+0),0
        call message
        call snd_pickup
pc_n:   ld de,PK_SIZE
        add iy,de
        pop bc
        dec b
        jp nz,pc1
        ret

;; message: HL -> a text (length first) shown for 2 s
message:
        ld (msg_p),hl
        ld a,240
        ld (msg_t),a
        ret

;; ---------------------------------------------------------------- drawing a frame
draw_frame:
        call idle                       ; the card done with the last frame's commands
        call act_answers                ; (and the answers to the last frame's questions)
        call act_sync
        ld a,C_W_CAMERA
        call cmd
        ld hl,(px)
        call asr3
        call op16
        ld hl,(py)
        call asr3
        call op16
        ld a,(eye_h)                      ; the eye, bobbing a little while walking
        ld l,a
        ld h,0
        ld a,(attract)
        or a
        jr nz,df_e
        ld a,(bob)
        call sin_a
        sra a
        sra a
        sra a
        sra a
        sra a
        sra a
        ld e,a
        rla
        sbc a,a
        ld d,a
        add hl,de
df_e:   call op16
        ld hl,(pang)
        call op16
        ld hl,0
        call op16                       ; pitch
        call op16                       ; roll
        ld hl,128                       ; focal: 90 degrees across
        call op16
        ld hl,2                         ; near
        call op16
        ld hl,160                       ; the dark from 6 m
        call op16
        ld hl,1400                      ; to all of it at 55 m
        call op16
        ld a,HAZE
        call op
        ld a,C_ZBUF_CLEAR
        call cmd
        ld hl,floor_cmd                 ; the floor and the ceiling: textured planes
        ld e,19
        ld a,C_W_PLANE
        call cmd
        call opblk
        ld hl,ceil_cmd
        ld e,19
        ld a,C_W_PLANE
        call cmd
        call opblk
        ld a,C_W_DRAW                   ; the walls
        call cmd
        ld hl,0
        call op16
        ld hl,(n_face)
        call op16
        ld a,C_ACT_DRAW                 ; the enemies: moved and drawn by the card
        call cmd
        call act_queries
        call draw_things
        call draw_parts
        ;; the gun (not in the title)
        ;; hurt: the picture tinted red, fading (W_TINT)
        ld a,(hurt_t)
        or a
        jr z,df_gun
        ld a,C_W_TINT
        call cmd
        ld a,&1C
        call op
        ld a,(hurt_t)
        add a,a
        add a,a
        add a,a
        add a,a
        call op
df_gun: ;; the gun (not in the title, not when dead), bobbing as the player walks
        ld a,(attract)
        or a
        jr nz,df_hud
        ld a,(health)
        or a
        jr z,df_hud
        ld a,C_SPR_PUT
        call cmd
        ld a,(gun_f)
        or a
        jr z,df_g
        ld a,1
df_g:   call op
        ld a,(bob)                      ; across: +-4, down: 0-3
        add a,64
        call sin_a
        sra a
        sra a
        sra a
        sra a
        sra a
        ld e,a
        rla
        sbc a,a
        ld d,a
        ld hl,96
        add hl,de
        call op16
        ld a,(bob)
        add a,a
        call sin_a
        bit 7,a
        jr z,df_b
        neg
df_b:   srl a
        srl a
        srl a
        srl a
        srl a
        ld l,a
        ld h,0
        ld de,133
        add hl,de
        call op16
        xor a
        call op
df_hud: jp draw_hud

;; draw_things: the pickups, then every enemy and corpse, as billboards
draw_things:
        ld iy,pickups
        ld b,NPK
dt1:    push bc
        ld a,(iy+0)
        or a
        jr z,dt_n
        sub 3                           ; its part of the sheet (slot 13): 32 across each
        add a,a
        add a,a
        add a,a
        add a,a
        add a,a
        ld (pk_u),a
        ld a,C_W_SPRITEX
        call cmd
        ld a,13
        call op
        ld l,(iy+1)
        ld h,(iy+2)
        call asr3
        call op16
        ld l,(iy+3)
        ld h,(iy+4)
        call asr3
        call op16
        ld hl,10                        ; its middle 10 up, 10 either way
        call op16
        call op16
        call op16
        ld a,(pk_u)
        call op                         ; u0
        xor a
        call op                         ; v0
        ld a,(pk_u)
        add a,31
        call op                         ; u1
        ld a,31
        call op                         ; v1
        ld a,KEY_T
        call op
        ld a,3
        call op
dt_n:   ld de,PK_SIZE
        add iy,de
        pop bc
        djnz dt1
        ret
;; draw_parts: the plasma balls (an orange ball round a yellow core) and the particles
draw_parts:
        ld b,0                          ; count them first
        ld iy,balls
        ld c,NFB
dp1:    ld a,(iy+0)
        or a
        jr z,dp2
        inc b
        inc b
        inc b
        inc b
dp2:    ld de,FB_SIZE
        add iy,de
        dec c
        jr nz,dp1
        ld iy,parts
        ld c,NPT
dp3:    ld a,(iy+8)
        or a
        jr z,dp4
        inc b
dp4:    ld de,PT_SIZE
        add iy,de
        dec c
        jr nz,dp3
        ld a,b
        or a
        ret z
        push bc
        ld a,C_W_PARTS
        call cmd
        pop bc
        ld a,b
        call op
        ld iy,balls
        ld b,NFB
dp5:    push bc
        ld a,(iy+0)
        or a
        jr z,dp6
        ld l,(iy+1)
        ld h,(iy+2)
        call asr3
        ld (pt_x),hl
        ld l,(iy+3)
        ld h,(iy+4)
        call asr3
        ld (pt_y),hl
        ld hl,EYE-4
        ld (pt_z),hl
        ld a,&FD                        ; the core
        ld c,4
        call part_op
        ld b,3                          ; and three sparks round it, a new place each frame
dp_s:   push bc
        ld hl,(pt_x)
        push hl
        ld hl,(pt_z)
        push hl
        call rand
        and 7
        sub 4
        ld e,a
        rla
        sbc a,a
        ld d,a
        ld hl,(pt_x)
        add hl,de
        ld (pt_x),hl
        call rand
        and 7
        sub 4
        ld e,a
        rla
        sbc a,a
        ld d,a
        ld hl,(pt_z)
        add hl,de
        ld (pt_z),hl
        ld a,&9C
        ld c,3
        call part_op
        pop hl
        ld (pt_z),hl
        pop hl
        ld (pt_x),hl
        pop bc
        djnz dp_s
dp6:    ld de,FB_SIZE
        add iy,de
        pop bc
        djnz dp5
        ld iy,parts
        ld b,NPT
dp7:    push bc
        ld a,(iy+8)
        or a
        jr z,dp8
        ld l,(iy+0)
        ld h,(iy+1)
        ld (pt_x),hl
        ld l,(iy+2)
        ld h,(iy+3)
        ld (pt_y),hl
        ld l,(iy+4)
        ld h,(iy+5)
        ld (pt_z),hl
        ld a,(iy+7)
        ld c,2
        call part_op
dp8:    ld de,PT_SIZE
        add iy,de
        pop bc
        djnz dp7
        ret
;; part_op: one particle's operands: pt_x pt_y pt_z, colour A, size C
part_op:
        push af
        push bc
        ld hl,(pt_x)
        call op16
        ld hl,(pt_y)
        call op16
        ld hl,(pt_z)
        call op16
        pop bc
        pop af
        push bc
        call op
        pop bc
        ld a,c
        jp op

;; draw_hud: the status line (a band at the bottom), the message, the frames a second
draw_hud:
        ld a,(attract)
        or a
        ret nz
        ld a,&49                        ; the band
        ld hl,0
        ld de,196
        ld b,255
        ld c,16
        call box
        ld a,(health)
        ld de,txt_hp+8
        call put3
        ld hl,st_hp
        ld a,(health)
        cp 26
        jr nc,dh1
        ld hl,st_hp_low
dh1:    ld de,txt_hp
        call gtext
        ld a,(ammo)
        ld de,txt_am+6
        call put3
        ld hl,st_am
        ld de,txt_am
        call gtext
        ld a,(kills)
        call dec2
        ld (txt_k+3),hl
        ld a,(n_enemy)
        call dec2
        ld (txt_k+6),hl
        ld hl,st_k
        ld de,txt_k
        call gtext
        ld a,(has_key)
        or a
        jr z,dh2
        ld a,&1C                        ; the key: a red card
        ld hl,244
        ld de,199
        ld b,8
        ld c,10
        call box
dh2:    ld a,(msg_t)
        or a
        jr z,dh3
        ld hl,st_msg
        ld de,(msg_p)
        call gtext
dh3:    ret

;; big_text: big_txt (length first) large across the middle
big_text:
        ld hl,st_big
        ld de,(big_txt)
        jp gtext

;; put3: A (0-255) -> three digits at DE
put3:   ld c,'0'-1
d3a:    inc c
        sub 100
        jr nc,d3a
        add a,100
        push af
        ld a,c
        ld (de),a
        inc de
        pop af
        call dec2
        ld a,l
        ld (de),a
        inc de
        ld a,h
        ld (de),a
        ret
;; dec2: A (0-99) -> L, H = two digits (L the tens)
dec2:   ld l,'0'-1
d2a:    inc l
        sub 10
        jr nc,d2a
        add a,'0'+10
        ld h,a
        ret
;; fmt_time: HL = tenths -> "M:SS" at DE
fmt_time:
        push de
        ld de,600
        call div16
        ld a,l
        cp 10
        jr c,ft4
        ld a,9
ft4:    add a,'0'
        pop de
        ld (de),a
        inc de
        ld a,':'
        ld (de),a
        inc de
        push de
        ld hl,(div_rem)
        ld de,10
        call div16
        ld a,l
        call dec2
        pop de
        ex de,hl
        ld (hl),e
        inc hl
        ld (hl),d
        ret

;; ---------------------------------------------------------------- the wall textures
;; paint_walls: each paint list into tex, then into its slot (TEX_DEF 64 x 64, MEM_WRITE)
paint_walls:
        ld hl,paint_stone
        xor a
        call paint
        ld hl,paint_metal
        ld a,1
        call paint
        ld hl,paint_tech
        ld a,2
        call paint
        ld hl,paint_door
        ld a,3
        call paint
        ld hl,paint_rdoor
        ld a,4
        call paint
        ld hl,paint_floor
        ld a,14
        call paint
        ld hl,paint_ceil
        ld a,15
        call paint
        ;; every slot's mipmaps (the card makes them): walls, floor and ceiling with nothing
        ;; see-through, the art with its key
        ld b,16
        ld c,0
pw1:    push bc
        ld a,C_TEX_MIP
        call cmd
        pop bc
        push bc
        ld a,c
        call op
        ld a,c
        cp 5
        ld a,255
        jr c,pw2
        cp 14
        jr nc,pw2
        ld a,KEY_T
pw2:    call op
        call idle
        pop bc
        inc c
        djnz pw1
        ld a,C_W_OPTIONS                ; the haze along every span
        call cmd
        ld a,1
        jp op
;; paint: HL -> a paint list, A = the slot
paint:  ld (pa_slot),a
pa1:    ld a,(hl)
        inc hl
        or a
        jr z,pa_send
        ld (pa_op),a
        ld a,(hl)                       ; x y w h
        ld (pa_x),a
        inc hl
        ld a,(hl)
        ld (pa_y),a
        inc hl
        ld a,(hl)
        ld (pa_w),a
        inc hl
        ld a,(hl)
        ld (pa_h),a
        inc hl
        ld de,pa_c
        ld bc,1
        ld a,(pa_op)
        cp 1
        jr z,pa2
        ld c,4
pa2:    ldir
        push hl
        ld a,(pa_y)                     ; the box
        ld b,a
pa_r:   ld a,(pa_y)
        ld c,a
        ld a,(pa_h)
        add a,c
        cp b
        jr z,pa_rd
        jr c,pa_rd
        ld l,b                          ; tex + y x 64 + x
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld a,(pa_x)
        ld e,a
        ld d,0
        add hl,de
        ld de,tex
        add hl,de
        ld a,(pa_w)
        ld c,a
pa_d:   ld a,(pa_op)
        cp 1
        ld a,(pa_c)
        jr z,pa_p
        push hl
        push bc
        call rand
        and 3
        ld e,a
        ld d,0
        ld hl,pa_c
        add hl,de
        ld a,(hl)
        pop bc
        pop hl
pa_p:   ld (hl),a
        inc hl
        dec c
        jr nz,pa_d
        inc b
        ld a,b
        cp 64
        jr c,pa_r
pa_rd:  pop hl
        jp pa1
pa_send:
        ld a,C_TEX_DEF
        call cmd
        ld a,(pa_slot)
        call op
        ld a,64
        call op
        ld a,64
        call op
        ld hl,tex
        xor a
        ld (pa_k),a
        ld b,4                          ; four pieces of 1K
ps_k:   push bc
        call idle
        ld a,C_MEM_WRITE                ; &520000 + slot x 16K + k x 1K
        call cmd
        xor a
        call op
        ld a,(pa_slot)
        and 3
        rrca
        rrca
        ld b,a
        ld a,(pa_k)
        add a,a
        add a,a
        add a,b
        call op
        ld a,(pa_slot)
        srl a
        srl a
        add a,&52
        call op
        push hl
        ld hl,1024
        call op16
        pop hl
        ld bc,1024
ps_b:   ld a,(hl)
        push bc
        call op
        pop bc
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,ps_b
        ld a,(pa_k)
        inc a
        ld (pa_k),a
        pop bc
        djnz ps_k
        jp idle

;; ---------------------------------------------------------------- maths
;; sin_a, cos_a: A = an angle (256 a turn) -> A = its sine / cosine x 127 (signed)
cos_a:  add a,64
sin_a:  push hl
        push de
        ld e,a
        ld d,0
        ld hl,sin_tab
        add hl,de
        ld a,(hl)
        pop de
        pop hl
        ret
;; mul8de: HL = A x DE (unsigned, A x DE under 65536)
mul8de: ld hl,0
        ld b,8
m8d1:   add hl,hl
        rla
        jr nc,m8d2
        add hl,de
m8d2:   djnz m8d1
        ret
;; atan2: (at_dx, at_dy) -> A = its angle (256 a turn: 0 along +x, 64 along +y)
atan2:  ld hl,(at_dx)
        ld a,h
        ld (at_sx),a
        bit 7,h
        call nz,neghl
        ld (at_ax),hl
        ld hl,(at_dy)
        ld a,h
        ld (at_sy),a
        bit 7,h
        call nz,neghl
        ld (at_ay),hl
        ;; the first octant's angle from the smaller over the larger x 32 (a table: 0-32)
        ld de,(at_ax)
        or a
        sbc hl,de                       ; ay - ax
        jr nc,at_ybig
        ld hl,(at_ay)                   ; ay < ax: t = ay / ax
        ld de,(at_ax)
        call at_ratio
        jr at_q
at_ybig:
        ld hl,(at_ax)
        ld de,(at_ay)
        call at_ratio
        ld c,a
        ld a,64
        sub c                           ; 64 - t
at_q:   ld c,a                          ; the quadrant
        ld a,(at_sx)
        bit 7,a
        jr z,at_q1
        ld a,128
        sub c
        ld c,a
at_q1:  ld a,(at_sy)
        bit 7,a
        ld a,c
        ret z
        neg
        ret
;; at_ratio: HL / DE (HL <= DE) -> A = atan of it (0-32)
at_ratio:
        ld a,d
        or e
        ret z
at_r1:  ld a,d                          ; both under 256 first
        or a
        jr z,at_r2
        srl d
        rr e
        srl h
        rr l
        jr at_r1
at_r2:  ld a,e
        or a
        ret z
        ld h,l                          ; HL = num x 256
        ld l,0
        ld d,0
        call div16                      ; 0-256
        srl h
        rr l
        srl h
        rr l
        srl h
        rr l                            ; 0-32
        ld e,l
        ld d,0
        ld hl,atan_tab
        add hl,de
        ld a,(hl)
        ret
;; atan(i / 32) x 128 / pi, i = 0-32: 0-32
atan_tab:
        db 0, 1, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 15, 16, 17, 18
        db 19, 20, 21, 22, 22, 23, 24, 25, 26, 27, 27, 28, 29, 29, 30, 31, 32
;; mul16x8u: AHL = HL x A (unsigned; 24 bits; DE used)
mul16x8u:
        ex de,hl
        ld hl,0
        ld c,a
        xor a
        ld b,8
m168:   add hl,hl
        rla
        sla c
        jr nc,m168n
        add hl,de
        adc a,0
m168n:  djnz m168
        ret
;; smul16x8: HL = HL x A / 128 (both signed; BC, DE used)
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
sm2:    call mul16x8u
        add hl,hl
        rla
        ld l,h
        ld h,a
        ld a,(sm_sign)
        bit 7,a
        ret z
        jp neghl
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
;; arithmetic shifts right of HL
asr4:   call asr1
asr3:   call asr1
asr2:   call asr1
asr1:   sra h
        rr l
        ret

;; ---------------------------------------------------------------- the CPC's screen
cpc_title:
        ld a,1
        call SCR_SET_MODE
        ld hl,inks_cpc
        xor a
ct1:    push af
        push hl
        ld b,(hl)
        ld c,b
        call SCR_SET_INK2
        pop hl
        pop af
        inc hl
        inc a
        cp 4
        jr c,ct1
        ld bc,0
        call SCR_SET_BORDER
        ld hl,txt_ctitle
        jp prints

;; cpc_map: the level's map on the CPC's screen (a cell = 4 dots across, 4 lines), and the text
cpc_map:
        call cpc_title
        xor a
        ld (cm_y),a
cm1:    xor a
        ld (cm_x),a
cm2:    ld a,(cm_x)
        ld c,a
        ld a,(cm_y)
        ld b,a
        call map_at
        ld e,0
        or a
        jr z,cm_p
        ld e,&F0                        ; walls: pen 1
        cp 4
        jr c,cm_p
        ld e,&0F                        ; doors: pen 2
        cp 6
        jr c,cm_p
        ld e,&FF                        ; the exit: pen 3
cm_p:   ld a,e
        call cm_cell
        ld a,(cm_x)
        inc a
        ld (cm_x),a
        cp 32
        jr c,cm2
        ld a,(cm_y)
        inc a
        ld (cm_y),a
        cp 32
        jr c,cm1
        ld a,255
        ld (cd_x),a
        ret
;; cm_cell: A = the byte for cell (cm_x, cm_y): its four lines
cm_cell:
        push af
        ld a,(cm_y)                     ; the line: 8 + y x 4 (y down the screen as on the view: the
        ld b,a                          ; picture's left is +y... the map as seen from above)
        ld a,31
        sub b
        add a,a
        add a,a
        add a,72
        ld b,a
        pop af
        ld (cm_v),a
        ld c,4
cc1:    push bc
        ld a,b
        call scr_line                   ; HL = the line's address
        ld a,(cm_x)
        add a,44
        add a,l
        ld l,a
        jr nc,cc2
        inc h
cc2:    ld a,(cm_v)
        ld (hl),a
        pop bc
        inc b
        dec c
        jr nz,cc1
        ret
;; scr_line: A = a line (0-199) -> HL = its address (&C000 + (A / 8) x 80 + (A mod 8) x &800)
scr_line:
        push af
        and 7
        add a,a
        add a,a
        add a,a
        add a,&C0
        ld h,a
        ld l,0
        pop af
        and &F8
        ld e,a
        ld d,0
        ex de,hl
        add hl,hl                       ; (A / 8) x 16
        push hl
        add hl,hl
        add hl,hl                       ; x 64
        pop bc
        add hl,bc                       ; x 80
        add hl,de
        ret
;; cpc_dot: the player's dot on the map moved when his cell changes
cpc_dot:
        call player_cell
        ld a,(cd_x)
        cp c
        jr nz,cd1
        ld a,(cd_y)
        cp b
        ret z
cd1:    push bc
        ld a,(cd_x)                     ; the old cell back as it was
        cp 255
        jr z,cd2
        ld (cm_x),a
        ld a,(cd_y)
        ld (cm_y),a
        xor a
        call cm_cell
cd2:    pop bc
        ld a,c
        ld (cd_x),a
        ld (cm_x),a
        ld a,b
        ld (cd_y),a
        ld (cm_y),a
        ld a,&66                        ; pen 3, the middle two dots
        jp cm_cell

;; cpc_fps: the frames a second, bottom left of the CPC's screen
cpc_fps:
        ld hl,&0119
        call TXT_SET_CURSOR
        ld hl,txt_fps+1
        ld b,6
cf1:    ld a,(hl)
        call TXT_OUTPUT
        inc hl
        djnz cf1
        ret

;; ---------------------------------------------------------------- sound (the AY)
;; A: tones that slide (shots, cries), B: a short beep, C: noise (shots, hits, doors)
snd_setup:
        ld a,7                          ; the mixer: tones A and B, noise on C
        ld c,%00011100
        call MC_SOUND_REGISTER
        ret
snd_off:
        ld a,8
        ld c,0
        call MC_SOUND_REGISTER
        ld a,9
        ld c,0
        call MC_SOUND_REGISTER
        ld a,10
        ld c,0
        jp MC_SOUND_REGISTER
;; the effects: A's period, its change a frame, its volume and its fall; B's; C's noise
snd_shot:
        ld a,15
        ld (sn_cv),a
        ld a,2
        ld (sn_cf),a
        ld a,4
        ld (sn_cp),a
        ld hl,80
        ld de,40
        ld a,13
        jp snd_a
snd_pain:
        ld hl,300
        ld de,30
        ld a,14
        jp snd_a
snd_die:
        ld hl,500
        ld de,24
        ld a,15
        call snd_a
        ld a,14
        ld (sn_cv),a
        ld a,1
        ld (sn_cf),a
        ld a,20
        ld (sn_cp),a
        ret
snd_wake:
        ld hl,700
        ld de,-30
        ld a,12
        jp snd_a
snd_throw:
        ld hl,160
        ld de,12
        ld a,11
        jp snd_a
snd_hurt:
        ld a,15
        ld (sn_cv),a
        ld a,1
        ld (sn_cf),a
        ld a,28
        ld (sn_cp),a
        ret
snd_door:
        ld a,11
        ld (sn_cv),a
        ld a,1
        ld (sn_cf),a
        ld a,31
        ld (sn_cp),a
        ret
snd_pickup:
        ld hl,90
        ld (sn_bp),hl
        ld a,14
        ld (sn_bv),a
        ret
snd_done:
        ld hl,120
        ld de,-4
        ld a,15
        jp snd_a
;; snd_a: HL = A's period, DE = its change a frame, A = its volume
snd_a:  ld (sn_ap),hl
        ld (sn_ad),de
        ld (sn_av),a
        ret
;; snd_step: once a frame
snd_step:
        ld a,(sn_av)
        or a
        jr z,ss_b
        ld hl,(sn_ap)
        ld de,(sn_ad)
        add hl,de
        ld (sn_ap),hl
        ld a,0
        ld c,l
        call MC_SOUND_REGISTER
        ld a,1
        ld hl,(sn_ap)
        ld c,h
        call MC_SOUND_REGISTER
        ld a,(sn_av)
        dec a
        ld (sn_av),a
ss_b:   ld a,8
        ld hl,sn_av
        ld c,(hl)
        call MC_SOUND_REGISTER
        ld a,(sn_bv)
        or a
        jr z,ss_c
        ld a,2
        ld hl,(sn_bp)
        ld c,l
        call MC_SOUND_REGISTER
        ld a,3
        ld c,0
        call MC_SOUND_REGISTER
        ld a,(sn_bv)
        sub 2
        jr nc,ss_b1
        xor a
ss_b1:  ld (sn_bv),a
ss_c:   ld a,9
        ld hl,sn_bv
        ld c,(hl)
        call MC_SOUND_REGISTER
        ld a,6
        ld hl,sn_cp
        ld c,(hl)
        call MC_SOUND_REGISTER
        ld a,(sn_cv)
        ld c,a
        ld a,10
        call MC_SOUND_REGISTER
        ld a,(sn_cv)
        ld hl,sn_cf
        sub (hl)
        jr nc,ss_c1
        xor a
ss_c1:  ld (sn_cv),a
        ret

;; ---------------------------------------------------------------- data
vp_all: dw 0, 0, 256, 212

;; W_PLANE: z slot flags scale uo vo x0 y0 x1 y1 colour (a texel a unit; no bounds)
floor_cmd:
        dw 0
        db 14, 3
        dw 16, 0, 0, 0, 0, 0, 0
        db 0
ceil_cmd:
        dw WALL_H
        db 15, 3
        dw 16, 0, 0, 0, 0, 0, 0
        db 0
inks_cpc: db 0, 13, 24, 6

st_t1:  dw 32, 60, &FC, &FFFF           ; the title: DARK BASE
        db 0, 3
txt_t1: db 9,"DARK BASE"
st_t2:  dw 48, 150, &FF, &0000
        db 0, 1
txt_t2: db 20,"SPACE OR FIRE: START"
st_hp:  dw 4, 200, &FF, &FFFF
        db 0, 1
st_hp_low: dw 4, 200, &1C, &FFFF
        db 0, 1
txt_hp: db 11,"HEALTH 000 "
st_am:  dw 96, 200, &FC, &FFFF
        db 0, 1
txt_am: db 9,"AMMO 000 "
st_k:   dw 176, 200, &FF, &FFFF
        db 0, 1
txt_k:  db 8,"K 00/00 "
st_msg: dw 4, 4, &FF, &0000
        db 0, 1
st_big: dw 20, 70, &1C, &FFFF
        db 0, 2
st_again: dw 40, 120, &FF, &0000
        db 0, 1
txt_again: db 22,"SPACE: AGAIN   Q: MENU"
st_again2: dw 72, 150, &FF, &0000
        db 0, 1
txt_again2: db 13,"SPACE OR FIRE"
st_kl:  dw 72, 100, &FF, &0000
        db 0, 1
txt_kl: db 13,"KILLS 00/00  "
st_tm:  dw 72, 112, &FF, &0000
        db 0, 1
txt_tm: db 10,"TIME 0:00 "
txt_dead: db 13,"YOU ARE DEAD!"
txt_done: db 13,"OUTPOST CLEAR"
msg_start: db 22,"FIND THE RED KEY. EXIT"
msg_needkey: db 22,"THE RED KEY IS NEEDED."
msg_noammo: db 8,"NO AMMO!"
msg_health: db 14,"A MEDKIT (+25)"
msg_ammo: db 19,"ENERGY CELLS (+20) "
msg_key: db 15,"THE RED KEY! GO"

txt_ctitle:
        db "DARK BASE",13,10,13,10
        db "A first-person shooter in 3D on the",13,10
        db "V9990: the card draws it all.",13,10,13,10
        db "Cursor keys / joystick: walk and turn",13,10
        db "Z X: step sideways  SPACE/fire: shoot",13,10
        db "Q: give up    M: the menu",0

        include "darkbase_data.inc"

;; ---------------------------------------------------------------- variables
saved_sp: dw 0
t_last: dw 0
dt:     db 1
clk_acc: db 0
lv_time: dw 0
level:  db 0
attract: db 0
px:     dw 0
py:     dw 0
pang:   dw 0
eye_h:  db EYE
bob:    db 0
health: db 100
ammo:   db 50
has_key: db 0
kills:  db 0
n_enemy: db 0
at_exit: db 0
hurt_t: db 0
fire_cd: db 0
gun_f:  db 0
msg_t:  db 0
msg_p:  dw 0
big_txt: dw 0
los_i:  db 0
n_face: dw 0
n_door: db 0
coll_r: dw 0
ca_x:   dw 0
ca_y:   dw 0
mv_x:   dw 0
mv_y:   dw 0
mv_dx:  dw 0
mv_dy:  dw 0
sl_ok:  db 0
pi_turn: dw 0
pi_v:   dw 0
pi_f:   dw 0
pi_s:   dw 0
pi_c:   db 0
pi_sn:  db 0
sh_c:   db 0
sh_s:   db 0
sh_wall: dw 0
sh_best: dw 0
sh_dx:  dw 0
sh_dy:  dw 0
sh_f:   dw 0
rw_dx:  dw 0
rw_dy:  dw 0
rw_x:   dw 0
rw_y:   dw 0
rw_d:   dw 0
pt_x:   dw 0
pt_y:   dw 0
pt_z:   dw 0
bu_c:   db 0
dsn_i:  db 0
lk_x0:  db 0
lk_y0:  db 0
lk_x1:  db 0
lk_y1:  db 0
ls_dx:  db 0
ls_dy:  db 0
ls_n:   db 0
ls_x:   dw 0
ls_y:   dw 0
ls_sx:  dw 0
ls_sy:  dw 0
en_a:   db 0
en_v:   dw 0
at_dx:  dw 0
at_dy:  dw 0
at_ax:  dw 0
at_ay:  dw 0
at_sx:  db 0
at_sy:  db 0
sp_slot: db 0
as_i:   db 0
al_lk:  db 0
aw_a:   db 0
aw_v:   dw 0
aq_n:   db 0
q_pend: db 0
fl_x:   db 255
fl_y:   db 0
pk_u:   db 0
sp_x:   dw 0
sp_y:   dw 0
sp_hs:  dw 0
bw_x:   db 0
bw_y:   db 0
bw_s:   db 0
bw_slot: db 0
bw_vx:  dw 0
bw_vy:  dw 0
bw_vl:  dw 0
bw_vr:  dw 0
bw_va:  dw 0
dv_n:   db 0
dv_x0:  dw 0
dv_y0:  dw 0
dv_ax:  dw 0
dv_ay2: dw 0
dv_bx:  dw 0
dv_by:  dw 0
dv_z:   dw 0
cm_x:   db 0
cm_y:   db 0
cm_v:   db 0
cd_x:   db 255
cd_y:   db 0
pa_slot: db 0
pa_op:  db 0
pa_x:   db 0
pa_y:   db 0
pa_w:   db 0
pa_h:   db 0
pa_c:   ds 4
pa_k:   db 0
sn_ap:  dw 0
sn_ad:  dw 0
sn_av:  db 0
sn_bp:  dw 0
sn_bv:  db 0
sn_cp:  db 0
sn_cv:  db 0
sn_cf:  db 1
div_rem: dw 0
sm_sign: db 0
code_end:
;; the tables and buffers: after the code, not in the file
doors   equ code_end
enemies equ doors+NDOOR*D_SIZE
pickups equ enemies+NE*E_SIZE
balls   equ pickups+NPK*PK_SIZE
parts   equ balls+NFB*FB_SIZE
map     equ parts+NPT*PT_SIZE
tex     equ map+1024
the_end equ tex+4096
        assert the_end < &A50D               ; (HIMEM with the card: its ROM takes 362 bytes below &A67B)
