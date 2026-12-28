;; darkbase.asm - DARK BASE: a first-person shooter in 3D on the V9990, in machine code.
;;
;; A base on a dead moon, overrun. Four levels: the outpost, the reactor, the hive under them, and
;; the surface, where the Warden waits. Three have a red key to find and a way out; kill the Warden
;; and see the end. Cyborg grunts throw balls of plasma, horned brutes charge and claw. A pistol to
;; start with; a shotgun, a machine gun and a blaster to find, their three kinds of ammo, medkits and
;; armour lying about, barrels that blow up, stairs, pits, floors that burn, doors that slide up as
;; you come to them, a red one that needs the key.
;;
;; The levels, their textures and the art are data in the card's memory (tools/make_darkbase.py makes
;; them with tools/ubworld.py; DBART1.BIN ... send them, packed). At the start of a level the Z80 has
;; the card put the level's textures in their slots and its world - 1000 to 1500 faces: walls, floors, ceilings,
;; stairs, each with its own light - in place (ubworld.inc: ub_tex, ub_world: made for any game), and
;; keeps the map itself: a code and a floor's height for each of 32 x 32 cells of 2.5 m.
;; Each frame: the camera at the player's eye (W_CAMERA), the stars and the planet on the surface,
;; the faces that can be seen (W_DRAWV, through the Z-buffer), every enemy, thing and corpse as a
;; billboard (ACT_DRAW, W_SPRITEX), plasma, blood, sparks (W_PARTS) and explosions (PS_EMIT,
;; PS_DRAW), the gun and the status bar, the V9990's pages flipped. The Z80 runs the game: moving and
;; sliding along walls, up and down stairs, the doors, the enemies (they see you along the grid,
;; chase, throw, claw), the shots (along the aim, the nearest enemy or barrel before the wall), the
;; sounds (darkbase_sound.inc), and the map on the CPC's own screen.
;;
;; Keys: cursor keys or joystick (up/down: walk, left/right: turn), Z and X: step sideways,
;; SPACE or fire: shoot, 1-4: a gun he has (the second button: the next). Q: give up, M: leave,
;; S: the sound (the OPL4 / the CPC's own chip).
;; Cheats, typed while playing: IDKFA every gun, all the ammo and the key; IDDQD nothing hurts;
;; IDINF the ammo never runs out; IDCLIP through walls; IDCLEV1 to IDCLEV4 that level; IDEND the end.
;; Load DBART1.BIN ... and DBSND.BIN, then this at &4000 after MEMORY &3FFF (DARKBASE.BAS).

        org &4000
        jp start

        include "ub.inc"
        include "ubworld.inc"

;; the constants come before their first use: RASM takes -X as +X for an X defined later
CELL    equ 64                  ; units (1/25.6 m) a cell: 2.5 m
WALL_H  equ 80                  ; the walls: 3.1 m
EYE     equ 41                  ; the eye: 1.6 m up
VIEW_H  equ 180                 ; the view's lines: the status bar is under it
ZUP     equ 128                 ; every height as the card has it is this much more
STEP_UP equ 16                  ; the highest step he walks up
PR      equ 88                  ; the player's radius (subunits: units x 8): 0.7 m
ER      equ 72                  ; an enemy's
DOOR_PASS equ 60                ; a door this far up can be walked under
DOOR_SPD equ 3                  ; units a tick x 4 (a door opens in about a second)
NE      equ 24                  ; enemies at most
NPK     equ 44                  ; things: pickups, barrels, lamps
NFB     equ 12                  ; plasma balls
NPT     equ 32                  ; particles
NDOOR   equ 12
E_SIZE  equ 16
PK_SIZE equ 8                   ; type, x(2), y(2), height, a barrel's health, its fuse
FB_SIZE equ 8
PT_SIZE equ 10
D_SIZE  equ 8
KEY_T   equ &E3                 ; the art's see-through value
WALK_V  equ 48                  ; subunits a tick x 16 (4.7 m/s)
TURN_V  equ 100                 ; angle a tick (65536 a turn: 165 degrees a second)
K_3     equ 57
K_4     equ 56

;; an enemy (IX)
E_T     equ 0                   ; 0 none, 1 a grunt, 2 a brute, 3 the Warden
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
E_Z     equ 15                  ; its feet's height

;; the card's commands not in ub.inc
SCR_SET_INK2 equ &BC32
TXT_SET_CURSOR equ &BB75
TXT_SET_PEN equ &BB90
K_Z     equ 71
BOSS_HP equ 250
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
        call vp_full
        ld a,1
        call gbuf                       ; two pages: drawn into the hidden one, flipped
        ld a,C_DRAW_MODE                ; the gun and the status bar into the hidden page only, outside the view too
        call cmd
        ld a,3
        call op
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        call load_art
        call snd_setup

;; ---------------------------------------------------------------- the title (attract mode)
title:  call flushkeys
        call cpc_title
        xor a
        ld (level),a
        ld (win_t),a
        call level_start
        call vp_full
        ld a,1
        ld (attract),a
        xor a
        ld (noclip),a
        ld (godmode),a
        ld (infammo),a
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
        ld a,J_FIRE2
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
        ld (level),a
        ld hl,tot_kills
        ld b,6
gm_t:   ld (hl),a
        inc hl
        djnz gm_t
        ld hl,inv_new
        ld de,inv
        ld bc,6
        ldir
;; the level (level) begun with what he has now
level_go:
        ld hl,inv
        ld de,inv_at
        ld bc,6
        ldir
level_run:
        xor a
        ld (attract),a
        ld (at_exit),a
        ld (lv_go),a
        ld (win_t),a
        call level_start
        call vp_view_on
        call cpc_map
        ld hl,lvinfo+128                ; its name
        call message
gm_loop:
        call frame_time
        call cheat_step
        call player_input
        call doors_step
        call enemies_step
        call shots_step
        call things_step
        call parts_step
        call pickups_check
        call draw_frame
        call gflipq
        call snd_step
        call cpc_dot
        call fps_count
        call c,cpc_fps
        ld a,(win_t)
        or a
        jr z,gm_l1
        call boss_dies
        jp nc,won
gm_l1:  ld a,(health)
        or a
        jp z,dead
        ld a,(at_exit)
        or a
        jp nz,done
        ld a,(lv_go)                    ; (a cheat: a level, 5 the end)
        or a
        jr nz,gm_go
        ld a,K_Q
        call key
        jr z,gm_l2
        call typing                     ; (not the Q of IDDQD)
        jp nz,title
gm_l2:  ld a,K_M
        call key
        jp nz,quit
        jr gm_loop
gm_go:  dec a
        cp 4
        jp z,ending
        ld (level),a
        jp level_go
next_level:
        ld hl,level
        inc (hl)
        ld a,(health)                   ; never less than 50 to begin with
        cp 50
        jp nc,level_go
        ld a,50
        ld (health),a
        jp level_go
;; the same level again, with what it began with
again:  ld hl,inv_at
        ld de,inv
        ld bc,6
        ldir
        jp level_run
won:    call totals
        jp ending
;; totals: this level's kills, enemies and time added up for the end
totals: ld hl,(tot_kills)
        ld a,(kills)
        call addhla
        ld (tot_kills),hl
        ld hl,(tot_foes)
        ld a,(n_enemy)
        call addhla
        ld (tot_foes),hl
        ld hl,(tot_time)
        ld de,(lv_time)
        add hl,de
        ld (tot_time),hl
        ret
addhla: add a,l
        ld l,a
        ret nc
        inc h
        ret
;; the picture used: all of it, or the view above the status bar
vp_view_on:
        ld hl,vp_view
        jr vp_set
vp_full:
        ld hl,vp_all
vp_set: ld a,C_VIEWPORT
        call cmd
        ld e,8
        jp opblk
;; to_z: A, a height -> HL, as the card has it: 128 higher, for its particles bounce on 0
to_z:   call sext
        push de
        ld de,ZUP
        add hl,de
        pop de
        ret
;; sext: A (signed) -> HL
sext:   ld l,a
        rla
        sbc a,a
        ld h,a
        ret

;; ---------------------------------------------------------------- the cheats
;; cheat_step: the letters and digits typed, the last seven kept; one of the words: done
cheat_step:
        call KM_READ_CHAR
        ret nc
        cp 'a'
        jr c,cs1
        sub 32
cs1:    cp '0'
        jr c,cheat_step
        cp 'Z'+1
        jr nc,cheat_step
        ld hl,chbuf+1
        ld de,chbuf
        ld bc,6
        ldir
        ld (de),a
        ld hl,ch_tab
cs2:    ld a,(hl)
        cp 255
        jr z,cheat_step
        ld de,chbuf
        ld b,7
        ld c,0
cs3:    ld a,(hl)
        or a
        jr z,cs4                        ; (0: any)
        ex de,hl
        cp (hl)
        ex de,hl
        jr z,cs4
        inc c
cs4:    inc hl
        inc de
        djnz cs3
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,c
        or a
        jr nz,cs2
        xor a
        ld (chbuf+6),a                  ; (once)
        push de
        ret
ch_tab: db 0,0,"IDKFA"
        dw ch_kfa
        db 0,0,"IDDQD"
        dw ch_god
        db 0,0,"IDINF"
        dw ch_inf
        db 0,"IDCLIP"
        dw ch_clip
        db "IDCLEV1"
        dw ch_l1
        db "IDCLEV2"
        dw ch_l2
        db "IDCLEV3"
        dw ch_l3
        db "IDCLEV4"
        dw ch_l4
        db 0,0,"IDEND"
        dw ch_l5
        db 255
ch_kfa: ld a,15
        ld (guns),a
        ld a,1
        ld (has_key),a
        ld hl,50*256+200
        ld (ammo),hl
        ld a,100
        ld (ammo+2),a
        ld hl,msg_kfa
        jr ch_say
ch_god: ld a,(health)
        cp 100
        jr nc,cg1
        ld a,100
        ld (health),a
cg1:    ld de,godmode
        ld hl,msg_god
        jr ch_sw
ch_inf: ld de,infammo
        ld hl,msg_inf
        jr ch_sw
ch_clip: ld de,noclip
        ld hl,msg_clip
;; ch_sw: the switch at DE over; HL: its message when on, the one for off after it
ch_sw:  ld a,(de)
        xor 1
        ld (de),a
        jr nz,ch_say
        ld a,(hl)
        inc a
        call addhla
ch_say: call message
        ld a,8
        jp snd_pickup
ch_l1:  ld a,1
        jr ch_lv
ch_l2:  ld a,2
        jr ch_lv
ch_l3:  ld a,3
        jr ch_lv
ch_l4:  ld a,4
        jr ch_lv
ch_l5:  ld a,5
ch_lv:  ld (lv_go),a
        ret
;; typing: Z when IDDQD is being typed: "IDD" among the last five
typing: ld hl,chbuf+2
        ld b,3
ty1:    ld a,(hl)
        inc hl
        cp 'I'
        jr nz,ty2
        ld a,(hl)
        cp 'D'
        jr nz,ty2
        inc hl
        ld a,(hl)
        dec hl
        cp 'D'
        ret z
ty2:    djnz ty1
        or 1
        ret

;; dead: the view sinks to the floor, then the message until SPACE
dead:   call snd_dead
        ld hl,txt_dead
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
dd2:    ld hl,hurt_t
        ld (hl),7
        call draw_frame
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
        jp nz,again
        ld a,J_FIRE2
        call key
        jp nz,again
        ld a,K_Q
        call key
        jp nz,title
        ld a,K_M
        call key
        jp nz,quit
        jr dd3

;; done: the level's end: kills and time
done:   call snd_done
        call totals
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
        jp nz,next_level
        ld a,J_FIRE2
        call key
        jp nz,next_level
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
;; level_start: the level's page, map and heights out of the card's store; its textures and its world
;; put in place; the player, the things, the doors
level_start:
        call drain
        xor a
        ld (q_pend),a
        ld hl,lv_pages
        ld a,(level)
        add a,a
        call addhla
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ld de,lvinfo
        ld b,2
        call ub_get
        ld de,map
        ld b,4
        call ub_get
        ld de,hmap
        ld b,4
        call ub_get
        ld (lv_world),hl
        ld hl,hmap
        ld (ub_hmap),hl
        ld hl,lvinfo+56
        ld (ub_kinds),hl
        ;; the textures: those not in their slot already
        ld ix,lvinfo+104
        ld iy,tx_slots
        ld b,11
lt1:    push bc
        ld l,(ix+0)
        ld h,(ix+1)
        ld e,(iy+11)
        ld d,(iy+22)
        or a
        sbc hl,de
        add hl,de
        jr z,lt2
        ld (iy+11),l
        ld (iy+22),h
        ld a,(iy+0)
        ld bc,64*256+KEY_T
        call ub_tex
lt2:    inc ix
        inc ix
        inc iy
        pop bc
        djnz lt1
        ld a,C_TEX_SCROLL               ; the floor that burns: it flows
        call cmd
        ld a,2
        call op
        ld hl,0
        ld a,(lvinfo+127)
        and 4
        jr z,lt3
        ld hl,90
lt3:    call op16
        call op16
        ld hl,stars_no                  ; the stars, where there is a sky: a band above the horizon
        ld a,(lvinfo+127)
        and 1
        jr z,lt4
        ld hl,stars_up
lt4:    ld de,0
        call stars_in
        ;; the player: in the middle of his cell
        ld a,(lvinfo)
        call cell_mid
        ld (px),hl
        ld a,(lvinfo+1)
        call cell_mid
        ld (py),hl
        ld a,(lvinfo+2)
        ld h,a
        ld l,0
        ld (pang),hl
        ld de,(px)
        ld hl,(py)
        call ub_floor
        ld (p_fl),a
        ld (pz),a
        xor a
        ld (has_key),a
        ld (kills),a
        ld (at_exit),a
        ld (hurt_t),a
        ld (pick_t),a
        ld (boom_t),a
        ld (fire_cd),a
        ld (gun_f),a
        ld (gun_dn),a
        ld (msg_t),a
        ld (los_i),a
        ld (burn_t),a
        ld (boss_ph),a
        ld (boss_n),a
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
        ld a,1
        ld (th_new),a
        ;; the things: enemies and pickups
        ld hl,lvinfo+160
        ld b,(hl)
        inc hl
        ld ix,enemies
        ld iy,pickups
        xor a
        ld (n_enemy),a
lv1:    push bc
        ld c,(hl)
        inc hl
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
        push de
        push hl
        call ub_floor
        ld b,a                          ; B: the floor there
        pop hl
        pop de
        ld a,c
        cp 15
        jr nz,lv2
        ld a,3                          ; the Warden
        jr lv3
lv2:    cp 3
        jr nc,lv_pk
lv3:    call new_enemy
        push de
        ld de,E_SIZE
        add ix,de
        pop de
        jr lv_n
lv_pk:  ld (iy+0),a                     ; 3 health, 4 bullets, 5 the key, 6 shells, 7 cells, 8-10 a gun,
        ld (iy+1),e                     ; 11 a barrel, 12 a lamp, 13 armour, 14 bones
        ld (iy+2),d
        ld (iy+3),l
        ld (iy+4),h
        ld (iy+5),b
        ld (iy+6),20
        ld de,PK_SIZE
        add iy,de
lv_n:   pop hl
        pop bc
        djnz lv1
        ;; the doors
        ld hl,lvinfo+4
        ld ix,doors
        ld a,(lvinfo+3)
        ld (n_door),a
        ld b,a
lv_d:   ld a,(hl)                       ; x y axis height
        ld (ix+0),a
        inc hl
        ld a,(hl)
        ld (ix+1),a
        inc hl
        ld a,(hl)
        ld (ix+2),a
        inc hl
        ld a,(hl)
        ld (ix+6),a
        inc hl
        xor a
        ld (ix+3),a                     ; how far up
        ld (ix+4),a                     ; 0 shut, 1 opening, 2 open, 3 shutting
        ld (ix+5),a                     ; ticks / 4 open
        ld de,D_SIZE
        add ix,de
        djnz lv_d
        ;; the world: the doors' corners (vertices 0-47), then the rest as it was made
        call map_send
        ld a,(n_door)
        ld b,a
        xor a
lv_v:   push bc
        push af
        call door_verts
        pop af
        inc a
        pop bc
        djnz lv_v
        ld hl,(lvinfo+54)
        ex de,hl
        ld hl,(lv_world)
        call ub_world
        ld a,C_W_GRID                   ; each face to its cell (W_DRAWV)
        call cmd
        ld hl,0
        call op16
        ld hl,(lvinfo+52)
        call op16
        call idle
        call act_init
        call fps_reset
        call ticks
        ld (t_last),hl
        ret
;; stars_in: HL -> two layers of the sky from slot 15: on, the texture's row at the horizon; DE = the drift
stars_in:
        ld b,2
stn1:   push bc
        ld a,C_W_SKYLAYER
        call cmd
        pop bc
        push bc
        ld a,2
        sub b
        call op
        ld a,15
        call op
        ld a,(hl)
        inc hl
        call op
        push de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ex (sp),hl                      ; HL: the drift, the table kept
        push hl
        ld hl,512                       ; texels a turn, the row, texels to 45 degrees up
        call op16
        ex de,hl
        call op16
        ld hl,64
        call op16
        pop hl
        call op16
        ex de,hl
        pop hl
        xor a
        call op
        ld a,KEY_T
        call op
        pop bc
        djnz stn1
        ret
stars_no: ds 6
stars_up: db 1                          ; (a band from the horizon to 45 degrees)
        dw 62
        ds 3
stars_all: db 1
        dw 62
        db 1
        dw -2

;; new_enemy: IX = its record: type A at DE, HL (subunits), its feet B up (BC, DE, HL kept)
new_enemy:
        ld (ix+E_T),a
        ld (ix+E_X),e
        ld (ix+E_X+1),d
        ld (ix+E_Y),l
        ld (ix+E_Y+1),h
        ld (ix+E_Z),b
        cp 2
        ld a,30                         ; a grunt's health
        jr c,ne1
        ld a,90                         ; a brute's
        jr z,ne1
        ld (ix+E_ST),1                  ; the Warden is awake
        ld (ix+E_CD),200
        ld a,BOSS_HP
ne1:    ld (ix+E_HP),a
        ld (ix+E_DIST),255
        ld (ix+E_LK),255
        ld (ix+E_VS),254
        ld (ix+E_DIR),255
        ld (ix+E_WANT),255
        ld a,(n_enemy)
        inc a
        ld (n_enemy),a
        ret
tx_slots: db 0, 1, 2, 3, 4, 9, 10, 11, 12, 14, 15
tx_now: ds 22,255                       ; the page in each: low bytes, high bytes

;; cell_mid: A = a cell -> HL = its middle in subunits (A x 512 + 256)
cell_mid:
        ld h,a
        ld l,0
        add hl,hl
        inc h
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
        ld a,(ix+6)                     ; its floor's height
        call to_z
        push hl
        ld de,WALL_H
        add hl,de
        ld (dv_t),hl
        pop hl
        ld e,(ix+3)                     ; how far up it is (units)
        ld d,0
        add hl,de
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
        ld hl,(dv_t)
        call op16
        ld hl,(dv_ax)                   ; d: the first end, at the top
        call op16
        ld hl,(dv_ay2)
        call op16
        ld hl,(dv_t)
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
;; solid: DE = x, HL = y (subunits) -> NZ when that place is in a wall or a shut door, or its floor is
;; above sol_z (127: any will do); sol_w: 1 for one who walks (boxes and barrels stop him). BC used
sol_z:  db 127
sol_w:  db 0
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
        call solid_cell
        ret nz
        ld a,(sol_z)
        cp 127
        ret z
        call ub_floor
        xor &80
        ld b,a
        ld a,(sol_z)
        xor &80
        cp b
        jr c,so_yes
        jr so_no
;; solid_cell: C = x, B = y -> NZ when that cell stops things (DE, HL kept)
solid_cell:
        call map_at
        or a
        ret z                           ; floor
        cp 4
        jr c,so_yes                     ; a wall
        cp 6
        jr z,so_no                      ; the exit
        cp 8
        jr z,so_no                      ; a floor that burns
        jr c,so_dr
        ld a,(sol_w)                    ; a box, a barrel, a lamp: only on foot
        or a
        ret
so_dr:  push hl                         ; a door: shut unless high enough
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
        ld a,(noclip)                   ; (a cheat: through everything but the map's edge)
        or a
        jr z,ca_1
        ld a,d
        or h
        and &C0
        ret
ca_1:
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
        call solid
        ret nz
        ld de,(ca_x)
        ld hl,(ca_y)
        jp boss_near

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
        ld hl,kinds_tab                 ; the exit, an open door, a floor that burns: open; a box, a
        ld b,5                          ; barrel: solid, but seen past
ms_k:   push bc
        ld a,C_MAP_KIND
        call cmd
        ld e,2
        call opblk
        pop bc
        djnz ms_k
        jr ms_0
kinds_tab: db 6,0, 7,0, 8,0, 9,1, 10,1
ms_0:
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
        ld c,(ix+0)
        ld b,(ix+1)
;; map_code: cell C, B on the card's map: code A
map_code:
        push af
        push bc
        ld a,C_MAP_WRITE
        call cmd
        pop bc
        ld l,b                          ; y x 32 + x
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld e,c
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
        cp 8                            ; (the Warden's are the brute's)
        jr c,al0
        ld a,4
al0:    add a,5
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
        ld a,(ix+E_Z)                   ; z
        call to_z
        call op16
        ld hl,0
        call op16                       ; vx vy vz
        call op16
        call op16
        ld a,(ix+E_T)                   ; half its size: a grunt 26 (2 m), a brute 34
        cp 1
        ld hl,26
        jr z,al3
        ld hl,34
        cp 2
        jr z,al3
        ld hl,48                        ; the Warden 48 (3.8 m)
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
        cp 2
        jr z,aw1
        ld hl,76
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
aq1:    call aq_flag                    ; none, asleep (0) or dead (4): it does not move
        ld (hl),0
        ld a,(ix+E_T)
        or a
        jr z,aq2
        ld a,(ix+E_ST)
        or a
        jr z,aq2
        cp 4
        jr z,aq2
        ld (hl),1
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
        ld de,aq_on
aq3:    push bc
        ld a,(de)
        inc de
        push de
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
        pop de
        pop bc
        djnz aq3
        ld a,1
        ld (q_pend),a
        ret
;; aq_flag: HL = enemy as_i's place in aq_on
aq_flag: ld hl,aq_on
        ld a,(as_i)
        jp addhla
;; act_answers: (the card idle) the last frame's answers: each enemy's place, then its way
act_answers:
        ld a,(q_pend)
        or a
        ret z
        xor a
        ld (q_pend),a
        ld ix,enemies                   ; (idle waited already: every answer is there)
        ld b,NE
        ld de,aq_on
an1:    push bc
        ld a,(de)
        inc de
        push de
        or a
        jr z,an2
        ld bc,P_RES
        in l,(c)                        ; x (units) -> subunits
        in h,(c)
        add hl,hl
        add hl,hl
        add hl,hl
        ld (ix+E_X),l
        ld (ix+E_X+1),h
        in l,(c)
        in h,(c)
        add hl,hl
        add hl,hl
        add hl,hl
        ld (ix+E_Y),l
        ld (ix+E_Y+1),h
        in a,(c)                        ; z, and whether it was stopped: not needed
        in a,(c)
        in a,(c)
        call enemy_z
an2:    ld de,E_SIZE
        add ix,de
        pop de
        pop bc
        djnz an1
        ld a,(aq_n)
        or a
        jp z,boss_calls
        ld ix,enemies
        ld b,NE
        ld de,aq_on
an3:    push bc
        ld a,(de)
        inc de
        push de
        or a
        jr z,an4
        ld bc,P_RES
        in a,(c)
        ld (ix+E_DIR),a
an4:    ld de,E_SIZE
        add ix,de
        pop de
        pop bc
        djnz an3
        jp boss_calls

;; enemy_z: IX = an enemy whose place is new: up or down to the floor there, a little at a time (sent by
;; act_sync when it changes)
enemy_z:
        ld a,(ix+E_ST)
        or a
        ret z
        cp 4
        ret z
        ld e,(ix+E_X)
        ld d,(ix+E_X+1)
        ld l,(ix+E_Y)
        ld h,(ix+E_Y+1)
        call ub_floor
        ld c,(ix+E_Z)
        ld b,6
        call glide
        cp (ix+E_Z)
        ret z
        ld (ix+E_Z),a
        ld (ix+E_LK),255
        ret
;; glide: A = C moved towards A by B at most (signed heights)
glide:  cp c
        ret z
        sub c
        jp m,gl2
        cp b
        jr c,gl1
        ld a,b
gl1:    add a,c
        ret
gl2:    neg
        cp b
        jr c,gl3
        ld a,b
gl3:    neg
        add a,c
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
pi01:   ld a,(gun_dn)                   ; a gun just taken out: it comes up
        sub 6
        jr nc,pi01a
        xor a
pi01a:  ld (gun_dn),a
        call pick_gun
        ld a,(hurt_t)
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
        ld a,(p_fl)                     ; up a step at most
        add a,STEP_UP
        ld (sol_z),a
        ld a,1
        ld (sol_w),a
        call slide
        xor a
        ld (sol_w),a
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
        call player_z
        ld a,K_SPACE
        call key
        jr nz,pi_sh
        ld a,J_FIRE2
        call key
        ret z
pi_sh:  ld a,(fire_cd)
        or a
        ret nz
        call gun_rec
        call ammo_at
        ld a,(hl)
        or a
        jr nz,pi_sh2
        ;; none left: the best other gun that has some
        ld c,3
pi_e1:  ld a,c
        push bc
        call has_gun
        pop bc
        ld a,c
        jp nz,gun_take
        dec c
        jp p,pi_e1
        ld a,(msg_t)
        or a
        ret nz
        call snd_click
        ld hl,msg_noammo
        jp message
pi_sh2: ld a,(infammo)
        or a
        jr nz,pi_sh3
        dec (hl)
pi_sh3:
        ld a,(ix+1)
        ld (fire_cd),a
        ld a,(ix+2)
        ld (gun_f),a
        call snd_shot
        call wake_near
        jp shoot

;; ---------------------------------------------------------------- his height
;; player_z: p_fl = the highest floor under him (his four corners), pz glides to it; standing on a floor
;; that burns hurts
player_z:
        ld de,(px)
        ld hl,(py)
        call ub_floor
        ld (p_mid),a
        ld (p_max),a
        ld a,(noclip)
        or a
        jr nz,pz2
        ld hl,pz_off
        ld b,4
pz1:    push bc
        push hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ld bc,(py)
        add hl,bc
        ex de,hl
        ld bc,(px)
        add hl,bc
        ex de,hl
        call ub_floor
        ld hl,p_max
        ld c,(hl)
        xor &80
        ld b,a
        ld a,c
        xor &80
        cp b
        jr nc,pz1a
        ld a,b
        xor &80
        ld (hl),a
pz1a:   pop hl
        pop bc
        inc hl
        inc hl
        inc hl
        inc hl
        djnz pz1
pz2:    ld a,(p_max)
        ld (p_fl),a
        ld a,(pz)
        ld c,a
        ld a,(dt)                       ; a third of a unit a tick up, half down
        srl a
        inc a
        ld b,a
        ld a,(p_fl)
        call glide
        ld (pz),a
        ld hl,p_fl
        cp (hl)
        jr nz,pz_no
        ld hl,p_mid
        cp (hl)
        jr nz,pz_no
        call player_cell
        call map_at
        cp 8
        jr nz,pz_no
        ld hl,burn_t                    ; burning: 6 every 0.4 s
        ld a,(dt)
        add a,(hl)
        ld (hl),a
        cp 120
        ret c
        ld (hl),0
        ld a,6
        jp hurt_player
pz_no:  xor a
        ld (burn_t),a
        ret
pz_off: dw PR, PR, -PR, PR, PR, -PR, -PR, -PR


;; ---------------------------------------------------------------- the guns
;; a gun: its ammo (0 bullets, 1 shells, 2 cells), ticks between shots, frames of flash, the least
;; damage and how much more there may be, and its name
G_SIZE  equ 8
gun_tab: db 0, 100, 3, 11, 10           ; the pistol: 11-20
        dw msg_g0
        db 0
        db 1, 240, 4, 64, 22            ; the shotgun: 64-85 with all its shot on (shoot: less far away)
        dw msg_g1
        db 0
        db 0, 33, 2, 9, 9               ; the machine gun: 9-17
        dw msg_g2
        db 0
        db 2, 115, 4, 38, 24            ; the blaster: 38-61
        dw msg_g3
        db 0
;; gun_rec: IX = the record of the gun in hand (gun_ix: of gun A). BC, HL kept
gun_rec:
        ld a,(gun)
gun_ix: push bc
        add a,a
        add a,a
        add a,a
        ld c,a
        ld b,0
        ld ix,gun_tab
        add ix,bc
        pop bc
        ret
;; ammo_at: HL = where the ammo of the gun IX is counted
ammo_at:
        ld a,(ix+0)
ammo_a: ld hl,ammo                      ; (of kind A)
        add a,l
        ld l,a
        ret nc
        inc h
        ret
;; has_gun: NZ when he has gun A (0-3) and ammo for it
has_gun:
        ld c,a
        call gun_ix
        ld b,c
        ld a,(guns)
        inc b
hg1:    dec b
        jr z,hg2
        rra
        jr hg1
hg2:    and 1
        ret z
        call ammo_at
        ld a,(hl)
        or a
        ret
;; gun_take: gun A in hand: it comes up, its name in the message line
gun_take:
        ld (gun),a
        ld a,48
        ld (gun_dn),a
        ld a,60
        ld (fire_cd),a
        xor a
        ld (gun_f),a
        call snd_draw
        call gun_rec
        ld l,(ix+5)
        ld h,(ix+6)
        jp message
;; pick_gun: 1-4, and the second button (J_FIRE1: a one-button joystick is J_FIRE2) for the next one
pick_gun:
        ld hl,gun_keys
        ld b,0
pg1:    push bc
        push hl
        ld a,(hl)
        call key
        pop hl
        pop bc
        jr nz,pg3
        inc hl
        inc b
        ld a,b
        cp 5
        jr c,pg1
        xor a
        ld (gun_k),a
        ret
pg3:    ld a,(gun_k)                    ; (once a press)
        or a
        ret nz
        inc a
        ld (gun_k),a
        ld a,b
        cp 4
        jr z,pg5
        ld hl,gun
        cp (hl)
        ret z
        push af
        call has_gun
        pop bc
        ret z
        ld a,b
        jr gun_take
pg5:    ld a,(gun)
        ld b,3
pg6:    inc a
        and 3
        push bc
        push af
        call has_gun
        pop bc
        ld a,b
        pop bc
        jr nz,gun_take
        djnz pg6
        ret
gun_keys: db K_1, K_2, K_3, K_4, J_FIRE1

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
        xor a
        ld (sh_thing),a
        ld iy,0
        ld ix,enemies
        ld b,NE
sh1:    push bc
        ld a,(ix+E_T)
        or a
        jr z,sh_n
        ld de,-15                       ; a grunt: 15 units either side
        cp 2
        jr c,sh_w
        ld de,-24
        jr z,sh_w
        ld de,-34
sh_w:   ld a,(ix+E_ST)
        cp 4
        call nz,sh_aim
sh_n:   ld de,E_SIZE
        add ix,de
        pop bc
        djnz sh1
        ld ix,pickups                   ; the barrels
        ld b,NPK
sh_b1:  push bc
        ld a,(ix+0)
        cp 11
        jr nz,sh_b2
        ld de,-13
        call sh_aim
        jr nc,sh_b2
        ld a,1
        ld (sh_thing),a
sh_b2:  ld de,PK_SIZE
        add ix,de
        pop bc
        djnz sh_b1
        jp sh_near
;; sh_aim: IX = a record (its place at + 1 to + 4), DE = - its half-width: on the line of the shot and
;; nearer than the nearest so far: carry, and IY = it
sh_aim: ld (sh_hw),de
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
        ld a,h
        or l
        ret z
        bit 7,h
        ret nz                          ; behind (no carry: OR cleared it)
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
        ld de,(sh_hw)
        ld a,(gun)
        cp 1
        jr nz,sh_w1
        push hl                         ; the shotgun: wider by an eighth of the way
        ld hl,(sh_f)
        call asr3
        ex de,hl
        or a
        sbc hl,de
        ex de,hl
        pop hl
sh_w1:  add hl,de
        ccf
        ret nc                          ; wide of it
        ld hl,(sh_f)
        ld de,(sh_best)
        or a
        sbc hl,de
        ret nc
        ld hl,(sh_f)
        ld (sh_best),hl
        push ix
        pop iy
        scf
        ret
sh_near:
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
        push ix
        call gun_rec
        ld c,(ix+4)
        call rand_below
        add a,(ix+3)
        pop ix
        ld b,a
        ld a,(gun)
        cp 1
        ld a,b
        jp nz,sh_do
        ;; the shotgun: all of it up to 120 units (4.7 m); then 120 / the distance of it
        ld hl,(sh_best)
        ld de,120
        or a
        sbc hl,de
        jp c,sh_do
        ld l,a
        ld h,0
        ld a,120
        call mul16x8u
        ld de,(sh_best)
        call div16
        ld a,l
        or a
        jr nz,sh_do
        inc a
;; the damage A to what was hit: IX, an enemy or a barrel
sh_do:  ld c,a
        ld a,(sh_thing)
        or a
        ld a,c
        jp z,hurt_enemy
        ld a,(ix+6)
        sub c
        ld (ix+6),a
        jr c,sh_bx
        ret nz
sh_bx:  ld (ix+7),1                     ; it goes up at once (things_step)
        ret
sh_miss:
        call snd_spark
        ld a,(gun)
        cp 1
        jr nz,sh_sp
        ld a,(pang+1)                   ; the shotgun: three marks, side by side
        sub 5
        call sh_mark
        ld a,(pang+1)
        add a,5
        call sh_mark
        ld a,(pang+1)
sh_mark:
        push af
        call cos_a
        ld (sh_c),a
        pop af
        call sin_a
        ld (sh_s),a
sh_sp:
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
        ld a,(pz)
        call sext
        ld de,EYE-4
        add hl,de
        ld (pt_z),hl
        ld a,(gun)
        cp 3
        ld a,&8B                        ; the blaster: blue sparks; the others yellow
        jr z,sh_co
        ld a,&FC
sh_co:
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
        ld a,127
        ld (sol_z),a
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
        ld a,(ix+E_T)
        cp 3
        jr nz,he0
        srl c                           ; the Warden: a quarter of it
        srl c
        inc c
he0:    ld a,(ix+E_HP)
        sub c
        jr c,he_die
        jr z,he_die
        ld (ix+E_HP),a
        ld a,(ix+E_ST)
        or a
        jr nz,he1
        ld (ix+E_ST),1                  ; asleep: awake now
he1:    ld a,(ix+E_T)
        cp 3
        jr z,he2b                       ; nothing stops the Warden
        ld c,3
        call rand_below
        or a
        jr z,he2                        ; one time in three it keeps on
        ld (ix+E_ST),3                  ; hurt: it stops a moment
        ld (ix+E_TM),40
he2:    jp snd_pain
he2b:   ld c,5
        call rand_below
        or a
        ret nz
        jp snd_pain
he_die: ld (ix+E_ST),4
        ld (ix+E_HP),0
        ld a,(kills)
        inc a
        ld (kills),a
        call enemy_pt
        ld a,&1C
        ld b,10
        call burst
        ld a,(ix+E_T)
        cp 3
        jr nz,he_d1
        ld a,1                          ; the Warden falls: the game is won
        ld (win_t),a
he_d1:  jp snd_die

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
        ld a,(ix+E_Z)
        call sext
        ld de,26
        add hl,de
        ld (pt_z),hl
        ret

;; ---------------------------------------------------------------- explosions
;; things_step: the barrels whose fuse burns
things_step:
        ld a,(boom_t)
        sub 1
        adc a,0
        ld (boom_t),a
        ld ix,pickups
        ld b,NPK
ts1:    ld a,(ix+0)
        cp 11
        jr nz,ts2
        ld a,(ix+7)
        or a
        jr z,ts2
        dec (ix+7)
        jr nz,ts2
        push bc
        push ix
        call barrel_up
        pop ix
        pop bc
ts2:    ld de,PK_SIZE
        add ix,de
        djnz ts1
        ret
;; barrel_up: the barrel IX blows up: what is within two cells is hurt, other barrels follow
barrel_up:
        ld (ix+0),0
        ld a,1
        ld (th_new),a
        ld l,(ix+1)
        ld h,(ix+2)
        ld (ex_x),hl
        ld a,h
        srl a
        ld c,a
        ld l,(ix+3)
        ld h,(ix+4)
        ld (ex_y),hl
        ld a,h
        srl a
        ld b,a
        push bc
        push ix
        call map_adr                    ; its cell is free
        pop ix
        ld (hl),0
        pop bc
        xor a
        call map_code
        ld a,(ix+5)
        add a,12
        ld (ex_z),a
        call boom
        ld hl,(px)                      ; the player
        ld (ex_o+1),hl
        ld hl,(py)
        ld (ex_o+3),hl
        ld ix,ex_o
        call ex_near
        jr nc,bx1
        ld a,h                          ; 50, less 8 for each half cell
        add a,a
        add a,a
        add a,a
        neg
        add a,50
        call hurt_player
bx1:    ld ix,enemies
        ld b,NE
bx2:    push bc
        ld a,(ix+E_T)
        or a
        jr z,bx3
        call ex_near
        jr nc,bx3
        ld a,h
        add a,a
        add a,a
        add a,a
        add a,a
        neg
        add a,110
        call hurt_enemy
bx3:    ld de,E_SIZE
        add ix,de
        pop bc
        djnz bx2
        ld ix,pickups
        ld b,NPK
bx4:    push bc
        ld a,(ix+0)
        cp 11
        jr nz,bx5
        ld a,(ix+7)
        or a
        jr nz,bx5
        call ex_near
        jr nc,bx5
        ld (ix+7),5
bx5:    ld de,PK_SIZE
        add ix,de
        pop bc
        djnz bx4
        ret
;; ex_near: carry when IX's place is within 1100 subunits (|dx| + |dy|, HL) of (ex_x, ex_y)
ex_near:
        ld l,(ix+1)
        ld h,(ix+2)
        ld de,(ex_x)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        push hl
        ld l,(ix+3)
        ld h,(ix+4)
        ld de,(ex_y)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        pop de
        add hl,de
        ld de,1100
        or a
        sbc hl,de
        push af
        add hl,de
        pop af
        ret
;; boom: an explosion at (ex_x, ex_y), ex_z up: fire and smoke (the card's particles), a flash, its sound
boom:   ld a,4
        ld (boom_t),a
        ld hl,boom_tab
        ld b,3
bm1:    push bc
        push hl
        ld a,C_PS_EMIT
        call cmd
        ld hl,(ex_x)
        call asr3
        call op16
        ld hl,(ex_y)
        call asr3
        call op16
        ld a,(ex_z)
        call to_z
        call op16
        pop hl
        ld e,6
        call opblk
        pop bc
        djnz bm1
        jp snd_boom
boom_tab: db 10, &FC, 60, 30, 20, 7     ; how many, the colour, speed, life, fall, size
        db 14, &9C, 80, 40, 25, 5
        db 10, &49, 40, 70, 0, 8
;; map_adr: C = x, B = y -> HL = that cell in map
map_adr:
        ld l,b
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld a,c
        call addhla
        ld de,map
        add hl,de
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
        call snd_deny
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
        ld e,14                         ; (out in the open, the Warden: further)
        ld a,(ix+E_T)
        cp 3
        jr nz,el2
        ld e,30
el2:    ld a,(ix+E_DIST)
        cp e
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
        cp 3
        jr z,ec_bo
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
ec_bo:  ld (ix+E_ST),2                  ; the Warden: whenever he is ready
        ld (ix+E_TM),70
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
        cp 1
        jr z,ec_m1
        cp 3
        jr z,ec_b3
        call enemy_near                 ; a brute next to him: no closer
        ret c
        jr ec_m1
ec_b3:  call en_d
        ld de,-1250
        add hl,de
        ret nc
ec_m1:  ld a,(ix+E_DIR)                 ; walk the way the map's flow says (the card moves it)
        ld (ix+E_WANT),a
        ret
en_attack:
        ld a,(ix+E_TM)
        or a
        ret nz
        ld (ix+E_ST),1                  ; the wind-up over: the blow or the throw
        ld a,(ix+E_T)
        cp 3
        jp z,boss_fire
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
        call snd_claw
        ld c,9                          ; a claw: 6-14
        call rand_below
        add a,6
        jp hurt_player

;; ---------------------------------------------------------------- the Warden
;; boss_near: HL, DE = a place (y, x): NZ when it is in the Warden's way: nearer than BOSS_R (the card draws no
;; billboard nearer than twice its size), and he is not already
BOSS_R  equ 1080
boss_near:
        ld a,(boss_n)
        or a
        ret z
        call bn_d
        jr nc,bn_no
        ld de,(px)
        ld hl,(py)
        call bn_d
        jr c,bn_no
        or 1
        ret
bn_no:  xor a
        ret
bn_d:   push hl                         ; carry: nearer
        ld hl,(bs_x)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ex de,hl
        pop hl
        ld bc,(bs_y)
        or a
        sbc hl,bc
        bit 7,h
        call nz,neghl
        add hl,de
        ld de,BOSS_R
        or a
        sbc hl,de
        ret
;; boss_fire: IX: his blow when the player is next to him, else a fan of three balls; five when half dead
boss_fire:
        ld c,40
        call rand_below
        add a,70
        ld (ix+E_CD),a
        call en_d                       ; (his arm is longer: 2.7 cells)
        ld de,-1400
        add hl,de
        jr c,bf1
        call snd_claw
        ld c,14
        call rand_below
        add a,14
        jp hurt_player
bf1:    xor a
        call throw_at
        ld a,-9
        call throw_at
        ld a,9
        call throw_at
        ld a,(ix+E_HP)
        cp BOSS_HP/2
        ret nc
        ld a,-18
        call throw_at
        ld a,18
        jp throw_at
;; boss_calls: (the last answers read: a new enemy asks nothing yet) at two thirds and one third of his health
;; he calls two grunts
boss_calls:
        ld ix,enemies
        ld b,NE
        ld de,E_SIZE
bc1:    ld a,(ix+E_T)
        cp 3
        jr z,bc2
        add ix,de
        djnz bc1
        ret
bc2:    ld a,(ix+E_HP)
        ld (boss_n),a                   ; (the status bar shows it)
        or a
        ret z
        ld e,(ix+E_X)
        ld d,(ix+E_X+1)
        ld (bs_x),de
        ld e,(ix+E_Y)
        ld d,(ix+E_Y+1)
        ld (bs_y),de
        ld hl,boss_ph
        ld c,(hl)
        cp BOSS_HP/3
        ld b,2
        jr c,bc3
        cp BOSS_HP*2/3
        ld b,1
        jr c,bc3
        ld b,0
bc3:    ld a,c
        cp b
        ret nc
        inc (hl)
        ld a,c                          ; the first two places, or the others
        ld hl,bc_at
        add a,a
        add a,a
        call addhla
        ld b,2
bc4:    push bc
        ld a,(hl)
        inc hl
        push hl
        call cell_mid
        ex de,hl
        pop hl
        ld a,(hl)
        inc hl
        push hl
        call cell_mid
        call bc_new
        pop hl
        pop bc
        djnz bc4
        ld hl,msg_calls
        jp message
bc_new: ld (ex_x),de                    ; a grunt in a free record, awake, out of a burst of light
        ld (ex_y),hl
        ld ix,enemies
        ld b,NE
bn1:    ld a,(ix+E_T)
        or a
        jr z,bn2
        push de
        ld de,E_SIZE
        add ix,de
        pop de
        djnz bn1
        ret
bn2:    ld b,0
        ld a,1
        call new_enemy
        ld (ix+E_ST),1
        ld a,20
        ld (ex_z),a
        jp boom
bc_at:  db 7,13, 24,13, 7,24, 24,24
;; boss_dies: win_t counts the frames: explosions all over him; no carry at the end
boss_dies:
        ld hl,win_t
        inc (hl)
        ld a,(hl)
        cp 100
        ret nc
        and 7
        cp 1
        scf
        ret nz
        ld ix,enemies
        ld b,NE
        ld de,E_SIZE
bd1:    ld a,(ix+E_T)
        cp 3
        jr z,bd2
        add ix,de
        djnz bd1
        scf
        ret
bd2:    call rand                       ; somewhere on him
        and 255
        ld l,a
        ld h,0
        ld de,-128
        add hl,de
        ld e,(ix+E_X)
        ld d,(ix+E_X+1)
        add hl,de
        ld (ex_x),hl
        call rand
        ld l,a
        ld h,0
        ld de,-128
        add hl,de
        ld e,(ix+E_Y)
        ld d,(ix+E_Y+1)
        add hl,de
        ld (ex_y),hl
        call rand
        and 31
        add a,(ix+E_Z)
        ld (ex_z),a
        call boom
        scf
        ret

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
;; throw: IX -> a ball of plasma from its hand towards the player (throw_at: A to the left of him)
throw:  xor a
throw_at:
        ld (th_a),a
        ld iy,balls
        ld b,NFB
th1:    ld a,(iy+0)
        or a
        jr z,th2
        ld de,FB_SIZE
        add iy,de
        djnz th1
        ret
th2:    ld a,(ix+E_T)
        cp 3
        ld a,1
        ld b,34
        jr nz,th3
        inc a                           ; the Warden's: green, from higher up
        ld b,50
th3:    ld (iy+0),a
        ld a,(ix+E_Z)
        add a,b
        ld (iy+7),a                     ; its height
        ld a,(ix+E_X)
        ld (iy+1),a
        ld a,(ix+E_X+1)
        ld (iy+2),a
        ld a,(ix+E_Y)
        ld (iy+3),a
        ld a,(ix+E_Y+1)
        ld (iy+4),a
        push iy
        call to_player
        pop iy
        ld hl,th_a
        add a,(hl)
        ld (iy+5),a
        ld (iy+6),200                   ; its life: ticks / 2
        jp snd_throw
;; ball_z: the ball IY towards the height of the player's chest; sol_z = it
ball_z: ld a,(iy+7)
        ld c,a
        ld a,(dt)
        srl a
        srl a
        srl a
        inc a
        ld b,a
        ld a,(pz)
        add a,30
        call glide
        ld (iy+7),a
        ld (sol_z),a
        ret

;; hurt_player: A = the damage
hurt_player:
        ld c,a
        ld a,(attract)
        ld hl,godmode
        or (hl)
        ld hl,win_t
        or (hl)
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
        call ball_z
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
        ld c,a
        ld a,(iy+0)                     ; (the Warden's: 7 more)
        dec a
        jr z,sb_g
        ld a,7
sb_g:   add a,c
        call hurt_player
sb_burst:
        call snd_burst
        ld l,(iy+1)
        ld h,(iy+2)
        call asr3
        ld (pt_x),hl
        ld l,(iy+3)
        ld h,(iy+4)
        call asr3
        ld (pt_y),hl
        ld a,(iy+7)
        call sext
        ld (pt_z),hl
        ld a,(iy+0)
        dec a
        ld a,&9C                        ; orange, or green
        jr z,sb_c
        ld a,&F4
sb_c:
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
        push de                         ; the floor under them
        ld hl,(pt_x)
        add hl,hl
        add hl,hl
        add hl,hl
        ex de,hl
        ld hl,(pt_y)
        add hl,hl
        add hl,hl
        add hl,hl
        call ub_floor
        ld (bu_f),a
        pop de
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
        ld a,(bu_f)
        ld (iy+9),a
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
        ex de,hl
        ld a,(iy+9)                     ; not under its floor
        call sext
        ex de,hl
        or a
        sbc hl,de
        bit 7,h
        jr z,ps3a
        ld hl,0
ps3a:   add hl,de
ps3:    ld (iy+4),l
        ld (iy+5),h
ps_n:   ld de,PT_SIZE
        add iy,de
        djnz ps1
        ret

;; ---------------------------------------------------------------- pickups
;; what 4 bullets, (5), 6 shells, 7 cells, 8 the shotgun, 9 the machine gun and 10 the blaster give:
;; the ammo's kind, how much, the most he can carry, the message
pk_tab: db 0, 20, 200
        dw msg_ammo
        ds 5
        db 1, 8, 50
        dw msg_shells
        db 2, 15, 100
        dw msg_cells
        db 1, 8, 50
        dw msg_f1
        db 0, 40, 200
        dw msg_f2
        db 2, 20, 100
        dw msg_f3
pickups_check:
        ld iy,pickups
        ld b,NPK
pc1:    push bc
        ld a,(iy+0)
        or a
        jp z,pc_n
        ld l,(iy+1)
        ld h,(iy+2)
        ld de,(px)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld de,-200
        add hl,de
        jp c,pc_n
        ld l,(iy+3)
        ld h,(iy+4)
        ld de,(py)
        or a
        sbc hl,de
        bit 7,h
        call nz,neghl
        ld de,-200
        add hl,de
        jp c,pc_n
        ld a,(iy+0)
        cp 11                           ; barrels, lamps, bones: left there
        jr c,pc_0
        cp 13
        jp nz,pc_n
        ld a,(health)                   ; armour: 100 more, up to 200
        add a,100
        jr c,pc_v
        cp 200
        jr c,pc_v1
pc_v:   ld a,200
pc_v1:  ld (health),a
        ld hl,msg_vest
        jp pc_take
pc_0:   cp 3
        jr nz,pc_a
        ld a,(health)                   ; health: +25 up to 100 (left when full)
        cp 100
        jp nc,pc_n
        add a,25
        cp 100
        jr c,pc_h
        ld a,100
pc_h:   ld (health),a
        ld hl,msg_health
        jp pc_take
pc_a:   cp 5
        jr z,pc_k
        ld a,(iy+0)
        sub 4
        ld e,a
        add a,a
        add a,a
        add a,e                         ; x 5
        ld e,a
        ld d,0
        ld ix,pk_tab
        add ix,de
        call ammo_at
        ld a,(iy+0)
        cp 8
        jr nc,pc_a2                     ; (a gun is always taken)
        ld a,(hl)
        cp (ix+2)
        jp nc,pc_n                      ; full
pc_a2:  ld a,(hl)
        add a,(ix+1)
        cp (ix+2)
        jr c,pc_am
        ld a,(ix+2)
pc_am:  ld (hl),a
        ld a,(iy+0)
        sub 7
        jr c,pc_am2
        jr z,pc_am2
        ld b,a                          ; the gun: his, and in his hand
        ld c,a
        ld a,1
pc_g:   add a,a
        djnz pc_g
        ld hl,guns
        or (hl)
        ld (hl),a
        ld a,c
        push ix
        call gun_take
        pop ix
pc_am2: ld l,(ix+3)
        ld h,(ix+4)
        jr pc_take
pc_k:   ld a,1
        ld (has_key),a
        ld hl,msg_key
pc_take:
        call message
        ld a,(iy+0)
        ld (iy+0),0
        ld (th_new),a                   ; (any value but 0)
        call snd_pickup
        ld a,5
        ld (pick_t),a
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
        ld a,(pz)                       ; the eye, bobbing a little while walking
        call to_z
        ld a,(eye_h)
        ld e,a
        ld d,0
        add hl,de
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
        ld hl,1400                      ; to all of it at 55 m; outside twice as far
        ld a,(lvinfo+127)
        and 1
        jr z,df_f
        ld hl,3000
df_f:   call op16
        ld a,(lvinfo+126)               ; the level's colour of it
        call op
        ld a,C_ZBUF_CLEAR
        call cmd
        ld a,(lvinfo+127)
        and 1
        jr z,df_w
        ld a,C_W_SKYTEX                 ; the stars, and the planet low over the rocks
        call cmd
        ld a,C_W_SPRITE
        call cmd
        ld a,2
        call op
        ld hl,(px)
        call asr3
        ld de,-900
        add hl,de
        call op16
        ld hl,(py)
        call asr3
        ld de,-1500
        add hl,de
        call op16
        ld hl,330
        call op16
        ld hl,300
        call op16
        ld a,KEY_T
        call op
        ld a,1
        call op
df_w:   ld a,C_W_DRAWV                  ; the faces that can be seen
        call cmd
        ld hl,2400
        call op16
        ld a,C_ACT_DRAW                 ; the enemies: moved and drawn by the card
        call cmd
        call act_queries
        call draw_things
        call draw_parts
        ld a,C_PS_DRAW                  ; the explosions
        call cmd
        ;; the gun (not in the title)
        ;; hurt: the picture tinted red, fading (W_TINT)
        ld a,(boom_t)                   ; a flash of white, then red when hurt, a touch of yellow
        or a
        ld b,&FF
        ld c,24
        jr nz,df_t
        ld a,(hurt_t)
        or a
        ld b,&1C
        ld c,11
        jr nz,df_t
        ld a,(pick_t)
        or a
        jr z,df_gun
        dec a
        ld (pick_t),a
        ld b,&FC
        ld c,16
df_t:   ld e,a
        push bc
        ld a,C_W_TINT
        call cmd
        pop bc
        push bc
        ld a,b
        call op
        pop bc
        xor a
        ld b,e
df_t1:  add a,c
        djnz df_t1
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
df_g:   ld hl,gun                       ; shapes: two for each gun
        add a,(hl)
        add a,(hl)
        call op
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
        ld de,VIEW_H-62
        add hl,de
        ld a,(gun_dn)
        ld e,a
        ld d,0
        add hl,de
        call op16
        xor a
        call op
df_hud: jp draw_hud

;; draw_things: the pickups, barrels and lamps, as billboards. They stand still, so the card keeps them as
;; its list 2: sent again only when one has gone (th_new)
draw_things:
        ld a,(th_new)
        or a
        jr z,dt_run
        xor a
        ld (th_new),a
        ld a,C_LIST_BEGIN
        call cmd
        ld a,2
        call op
        call dt_all
        ld a,C_LIST_END
        call cmd
dt_run: ld a,C_LIST_RUN
        call cmd
        ld a,2
        jp op
dt_all: ld iy,pickups
        ld b,NPK
dt1:    push bc
        ld a,(iy+0)
        or a
        jp z,dt_n
        sub 3                           ; its part of the sheet (slot 13): 32 x 32, four across
        ld c,a
        and 12
        add a,a
        add a,a
        add a,a
        ld (pk_v),a
        ld a,c
        and 3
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
        ld b,10                         ; 10 either way; a barrel, a lamp more
        ld a,(iy+0)
        cp 11
        jr c,dt_s
        ld b,17
        jr z,dt_s
        cp 12
        jr nz,dt_s
        ld b,22
dt_s:   ld a,(iy+5)
        call to_z
        ld e,b
        ld d,0
        add hl,de
        call op16                       ; its middle
        ex de,hl
        call op16
        call op16
        ld a,(pk_u)
        call op                         ; u0
        ld a,(pk_v)
        call op                         ; v0
        ld a,(pk_u)
        add a,31
        call op                         ; u1
        ld a,(pk_v)
        add a,31
        call op                         ; v1
        ld a,KEY_T
        call op
        ld a,3
        call op
dt_n:   ld de,PK_SIZE
        add iy,de
        pop bc
        dec b
        jp nz,dt1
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
        ld a,(iy+7)
        call sext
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
        ld a,(iy+0)
        dec a
        ld a,&9C
        jr z,dp_c
        ld a,&F4
dp_c:   ld c,3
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
        ld de,ZUP
        add hl,de
        call op16
        pop bc
        pop af
        push bc
        call op
        pop bc
        ld a,c
        jp op

;; draw_hud: the status bar under the view: its plates and words (list 1 on the card), then the ammo, the
;; health, his face, the guns he has, the key, the kills; the message, the Warden's health
draw_hud:
        ld a,(attract)
        or a
        ret nz
        ld a,C_LIST_RUN
        call cmd
        ld a,1
        call op
        call gun_rec                    ; what is left for the gun in hand
        call ammo_at
        push hl
        ld a,(ix+0)
        add a,a
        add a,a
        ld hl,ammo_n
        call addhla
        ld de,txt_an+1
        ld bc,4
        ldir
        pop hl
        ld a,(hl)
        ld de,txt_am+1
        call put3
        ld hl,st_am
        ld de,txt_am
        call gtext
        ld hl,st_an
        ld de,txt_an
        call gtext
        ld a,(health)
        ld de,txt_hp+1
        call put3
        ld hl,st_hp
        ld a,(health)
        cp 26
        jr nc,dh1
        ld hl,st_hp_low
dh1:    ld de,txt_hp
        call gtext
        ;; his face: dead, nothing hurts him, hit, badly hurt, or looking about
        ld a,(hud_fr)
        inc a
        ld (hud_fr),a
        rlca
        rlca
        rlca
        and 3
        ld c,a
        cp 2
        jr c,df_1
        ld c,0
        jr z,df_1
        ld c,2
df_1:   ld a,(health)
        ld b,a
        cp 35
        jr nc,df_2
        ld c,4
df_2:   ld a,(hurt_t)
        cp 4
        jr c,df_3
        ld c,3
df_3:   ld a,(godmode)
        or a
        jr z,df_4
        ld c,6
df_4:   ld a,b
        or a
        jr nz,df_5
        ld c,5
df_5:   push bc
        ld a,C_SPR_PUT
        call cmd
        pop bc
        ld a,c
        add a,8
        call op
        ld hl,112
        call op16
        ld hl,VIEW_H
        call op16
        xor a
        call op
        ;; the guns he has
        ld a,(guns)
        ld hl,txt_arms+1
        ld bc,4*256+'1'
dh_g:   rra
        ld (hl),c
        jr c,dh_g1
        ld (hl),'-'
dh_g1:  inc hl
        inc c
        djnz dh_g
        ld hl,st_arms
        ld de,txt_arms
        call gtext
        ld a,(kills)
        call dec2
        ld (txt_k+1),hl
        ld a,(n_enemy)
        call dec2
        ld (txt_k+4),hl
        ld hl,st_k
        ld de,txt_k
        call gtext
        ld a,(has_key)
        or a
        ld hl,hud_key
        call nz,boxes
        ld a,(boss_n)                   ; the Warden's health
        or a
        jr z,dh2
        srl a
        inc a
        ld b,a
        ld c,6
        ld hl,65
        ld de,18
        ld a,&1C
        call box
dh2:    ld a,(msg_t)
        or a
        ret z
        ld hl,st_msg
        ld de,(msg_p)
        jp gtext
;; hud_list: the bar's fixed part kept on the card
hud_list:
        ld a,C_LIST_BEGIN               ; (list 1: W_GRID works in list 0's memory)
        call cmd
        ld a,1
        call op
        ld hl,hud_box
        call boxes
        ld hl,st_l1
        ld de,txt_l1
        call gtext
        ld hl,st_l2
        ld de,txt_l2
        call gtext
        ld hl,st_l3
        ld de,txt_l3
        call gtext
        ld a,C_LIST_END
        jp cmd
;; boxes: HL -> w h colour y x of each, ending 0
boxes:  ld a,(hl)
        or a
        ret z
        ld b,a
        inc hl
        ld c,(hl)
        inc hl
        ld a,(hl)
        ld (bx_c),a
        inc hl
        ld e,(hl)
        ld d,0
        inc hl
        ld a,(hl)
        inc hl
        push hl
        ld l,a
        ld h,0
        ld a,(bx_c)
        call box
        pop hl
        jr boxes
bx_c:   db 0
hud_box: db 255,32,&49,180,0, 1,32,&49,180,255
        db 255,1,&92,180,0, 255,1,&24,211,0
        db 1,30,&24,181,55, 1,30,&92,181,56
        db 1,30,&24,181,110, 1,30,&92,181,145
        db 1,30,&24,181,186, 1,30,&92,181,187
        db 34,30,&24,181,111
        db 0
hud_key: db 10,12,&1C,183,240, 6,3,&FF,185,242, 0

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

;; ---------------------------------------------------------------- the art into its places
;; load_art: what every level uses: the grunt (slots 5-8), the sheet of things (13), the guns and the
;; faces (sprite shapes 0-7 and 8-14)
load_art:
        ld hl,PG_GRUNT0
        ld a,5
la1:    push af
        push hl
        ld bc,64*256+KEY_T
        call ub_tex
        pop hl
        ld de,16
        add hl,de
        pop af
        inc a
        cp 9
        jr c,la1
        ld hl,PG_THINGS
        ld a,13
        ld bc,128*256+KEY_T
        call ub_tex
        ld hl,PG_GUN0
        xor a
la2:    push af
        ld bc,64*256+KEY_T
        ld e,64
        cp 8
        jr c,la3
        ld b,32
        ld e,32
la3:    call ub_shape
        pop af
        inc a
        cp 15
        jr c,la2
        ld a,C_W_OPTIONS                ; the haze along every span
        call cmd
        ld a,1
        call op
        jp hud_list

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
        cp 7
        jr nc,cm_p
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

;; ---------------------------------------------------------------- sound
        include "darkbase_sound.inc"
;; the sound on the AY. A: tones that slide (shots, cries), B: a short beep, C: noise (shots, hits, doors)
;; the effects: A's period, its change a frame, its volume and its fall; B's; C's noise
ay_shot:
        ld a,15
        ld (sn_cv),a
        ld hl,ay_guns
        ld a,(gun)
        add a,l
        ld l,a
        jr nc,ay_sh1
        inc h
ay_sh1: ld a,(hl)
        ld (sn_cf),a
        cp 2
        ld a,9
        jr nz,ay_sh2                    ; (only the blaster's has a tone)
        ld a,4
        ld (sn_cp),a
        ld hl,80
        ld de,40
        ld a,13
        jp ay_a
ay_sh2: ld (sn_cp),a
        ret
ay_guns: db 3, 1, 4, 2                  ; how fast the noise dies away: each gun's
ay_pain:
        ld hl,300
        ld de,30
        ld a,14
        jp ay_a
ay_die:
        ld hl,500
        ld de,24
        ld a,15
        call ay_a
        ld a,14
        ld (sn_cv),a
        ld a,1
        ld (sn_cf),a
        ld a,20
        ld (sn_cp),a
        ret
ay_wake:
        ld hl,700
        ld de,-30
        ld a,12
        jp ay_a
ay_throw:
        ld hl,160
        ld de,12
        ld a,11
        jp ay_a
ay_hurt:
        ld a,15
        ld (sn_cv),a
        ld a,1
        ld (sn_cf),a
        ld a,28
        ld (sn_cp),a
        ret
ay_door:
        ld a,11
        ld (sn_cv),a
        ld a,1
        ld (sn_cf),a
        ld a,31
        ld (sn_cp),a
        ret
ay_pickup:
        ld hl,90
        ld (sn_bp),hl
        ld a,14
        ld (sn_bv),a
        ret
ay_done:
        ld hl,120
        ld de,-4
        ld a,15
        jp ay_a
;; ay_a: HL = A's period, DE = its change a frame, A = its volume
ay_a:  ld (sn_ap),hl
        ld (sn_ad),de
        ld (sn_av),a
        ret
;; ay_step: once a frame
ay_step:
        ld a,(sn_av)
        or a
        jr z,ss_b
        ld hl,(sn_ap)
        ld de,(sn_ad)
        add hl,de
        ld (sn_ap),hl
        ld a,0
        ld c,l
        call ay_reg
        ld a,1
        ld hl,(sn_ap)
        ld c,h
        call ay_reg
        ld a,(sn_av)
        dec a
        ld (sn_av),a
ss_b:   ld a,8
        ld hl,sn_av
        ld c,(hl)
        call ay_reg
        ld a,(sn_bv)
        or a
        jr z,ss_c
        ld a,2
        ld hl,(sn_bp)
        ld c,l
        call ay_reg
        ld a,3
        ld c,0
        call ay_reg
        ld a,(sn_bv)
        sub 2
        jr nc,ss_b1
        xor a
ss_b1:  ld (sn_bv),a
ss_c:   ld a,9
        ld hl,sn_bv
        ld c,(hl)
        call ay_reg
        ld a,6
        ld hl,sn_cp
        ld c,(hl)
        call ay_reg
        ld a,(sn_cv)
        ld c,a
        ld a,10
        call ay_reg
        ld a,(sn_cv)
        ld hl,sn_cf
        sub (hl)
        jr nc,ss_c1
        xor a
ss_c1:  ld (sn_cv),a
        ret

;; ---------------------------------------------------------------- data
vp_all: dw 0, 0, 256, 212
vp_view: dw 0, 0, 256, VIEW_H

inks_cpc: db 0, 13, 24, 6

st_t1:  dw 32, 60, &FC, &FFFF           ; the title: DARK BASE
        db 0, 3
txt_t1: db 9,"DARK BASE"
st_t2:  dw 48, 150, &FF, &0000
        db 0, 1
txt_t2: db 20,"SPACE OR FIRE: START"
st_am:  dw 4, 183, &FC, &FFFF
        db 0, 2
txt_am: db 3,"000"
st_an:  dw 12, 201, &DB, &FFFF
        db 0, 1
txt_an: db 4,"AMMO"
ammo_n: db "AMMOSHOTCELL"
st_hp:  dw 60, 183, &FC, &FFFF
        db 0, 2
st_hp_low: dw 60, 183, &1C, &FFFF
        db 0, 2
txt_hp: db 3,"000"
st_l1:  dw 60, 201, &DB, &FFFF
        db 0, 1
txt_l1: db 6,"HEALTH"
st_l2:  dw 151, 201, &DB, &FFFF
        db 0, 1
txt_l2: db 4,"ARMS"
st_l3:  dw 192, 201, &DB, &FFFF
        db 0, 1
txt_l3: db 5,"KILLS"
st_arms: dw 150, 187, &FC, &FFFF
        db 0, 1
txt_arms: db 4,"1---"
st_k:   dw 192, 187, &FF, &FFFF
        db 0, 1
txt_k:  db 5,"00/00"
st_msg: dw 4, 4, &FF, &0000
        db 0, 1
st_big: dw 20, 70, &FC, &FFFF
        db 0, 2
st_again: dw 40, 120, &FF, &0000
        db 0, 1
txt_again: db 22,"SPACE: AGAIN   Q: MENU"
st_again2: dw 72, 150, &FF, &0000
        db 0, 1
txt_again2: db 13,"SPACE OR FIRE"
msg_kfa: db 21,"ALL GUNS, AMMO, KEYS!"
msg_god: db 18,"NOTHING HURTS YOU."
        db 20,"YOU CAN BE HURT NOW."
msg_inf: db 20,"THE AMMO NEVER ENDS."
        db 19,"THE AMMO ENDS NOW. "
msg_clip: db 20,"WALLS? WHAT WALLS?  "
        db 16,"WALLS ARE WALLS."
msg_calls: db 22,"THE WARDEN CALLS HELP!"
st_kl:  dw 72, 100, &FF, &0000
        db 0, 1
txt_kl: db 11,"KILLS 00/00"
st_tm:  dw 72, 112, &FF, &0000
        db 0, 1
txt_tm: db 9,"TIME 0:00"
txt_dead: db 13,"YOU ARE DEAD!"
txt_done: db 13,"LEVEL CLEARED"
msg_needkey: db 22,"THE RED KEY IS NEEDED."
msg_noammo: db 8,"NO AMMO!"
msg_health: db 14,"A MEDKIT (+25)"
msg_ammo: db 13,"BULLETS (+20)"
msg_shells: db 11,"SHELLS (+8)"
msg_cells: db 18,"ENERGY CELLS (+15)"
msg_f1: db 18,"A SHOTGUN! (KEY 2)"
msg_f2: db 22,"A MACHINE GUN! (KEY 3)"
msg_f3: db 18,"A BLASTER! (KEY 4)"
msg_g0: db 6,"PISTOL"
msg_g1: db 7,"SHOTGUN"
msg_g2: db 11,"MACHINE GUN"
msg_g3: db 7,"BLASTER"
msg_key: db 15,"THE RED KEY! GO"
msg_vest: db 13,"ARMOUR (+100)"

txt_ctitle:
        db "DARK BASE",13,10,13,10
        db "A first-person shooter in 3D on the",13,10
        db "V9990: the card draws it all.",13,10,13,10
        db "Cursor keys / joystick: walk and turn",13,10
        db "Z X: step sideways  SPACE/fire: shoot",13,10
        db "1-4: the guns you have found",13,10
        db "Q: give up  M: leave  S: OPL4/AY sound",0

;; ---------------------------------------------------------------- the end of the game
;; ending: the ship away, the moon in pieces, the way home, the cast, THE END; 25 frames a second.
;; SPACE: the next scene
EN_X    equ 600                         ; the moon, ahead
EN_Z    equ 2000                        ; (far above the floor the card's particles bounce on)
EN_1    equ 125                         ; the frames each scene begins at: the explosion,
EN_2    equ 260                         ; the way home,
EN_3    equ 600                         ; the cast: 90 frames each,
EN_4    equ 870                         ; THE END
ending: call drain
        xor a
        ld (q_pend),a
        ld (win_t),a
        ld (boom_t),a
        inc a
        ld (attract),a
        ld hl,balls                     ; (no hum from balls left in the air)
        ld b,NFB*FB_SIZE
en_c:   ld (hl),0
        inc hl
        djnz en_c
        call flushkeys
        call vp_full
        ld hl,en_tex                    ; the pictures
en_t:   ld a,(hl)
        cp 255
        jr z,en_t1
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ex de,hl
        ld bc,64*256+KEY_T
        call ub_tex
        pop hl
        jr en_t
en_t1:  ld hl,tx_now                    ; (the levels' textures: to be sent again)
        ld b,22
en_t2:  ld (hl),255
        inc hl
        djnz en_t2
        ld a,C_TEX_SCROLL
        call cmd
        ld a,2
        call op
        ld hl,0
        call op16
        call op16
        ld hl,stars_all                 ; the stars, drifting
        ld de,40
        call stars_in
        ld a,(tot_kills)                ; the count of it all
        ld de,txt_ek+8
        call put3
        ld a,(tot_foes)
        ld de,txt_ek+12
        call put3
        ld hl,(tot_time)
        ld de,600
        call div16
        ld a,l
        call dec2
        ld (txt_et+7),hl
        ld hl,(div_rem)
        ld de,10
        call div16
        ld a,l
        call dec2
        ld (txt_et+10),hl
        ld hl,0
        ld (en_f),hl
        ld hl,seq_end
        call seq
        call ticks
        ld (t_last),hl
en_loop:
        call ticks                      ; 12 ticks a frame
        ld de,(t_last)
        or a
        sbc hl,de
        ld de,12
        sbc hl,de
        jr c,en_loop
        call ticks
        ld (t_last),hl
        call en_draw
        call gflipq
        call snd_step
        ld a,(seq_t)                    ; the tune again
        or a
        ld hl,seq_end
        call z,seq
        ld hl,(en_f)
        inc hl
        ld (en_f),hl
        ld a,K_M
        call key
        jp nz,quit
        ld a,K_SPACE
        call key
        jr nz,en_k
        ld a,J_FIRE2
        call key
        jr nz,en_k
        ld (en_kd),a
        jr en_loop
en_k:   ld hl,en_kd                     ; once a press: the next scene
        ld a,(hl)
        or a
        jr nz,en_loop
        inc (hl)
        ld hl,en_scenes
en_k1:  ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,d
        or e
        jp z,title
        push hl
        ld hl,(en_f)
        or a
        sbc hl,de
        pop hl
        jr nc,en_k1
        ld (en_f),de
        jr en_loop
en_scenes: dw EN_1, EN_2, EN_3, EN_4, 0
en_tex: db 0
        dw PG_PLANET
        db 1
        dw PG_SHIP
        db 2
        dw PG_MOON
        db 3
        dw PG_BRUTE0
        db 4
        dw PG_BRUTE0+16
        db 14
        dw PG_BRUTE0+48
        db 9
        dw PG_WARDEN0
        db 10
        dw PG_WARDEN0+16
        db 12
        dw PG_WARDEN0+48
        db 15
        dw PG_STARS
        db 255

en_draw:
        call idle
        ld a,C_GFX_FILL                 ; (GFX_CLS would clear the page on the screen too)
        call cmd
        ld hl,en_all
        ld e,10
        call opblk
        ld a,C_W_CAMERA                 ; at 0, 0, EN_Z, looking along x; no haze
        call cmd
        ld hl,en_cam
        ld e,21
        call opblk
        ld a,C_ZBUF_CLEAR
        call cmd
        ld a,C_W_SKYTEX
        call cmd
        ld hl,(en_f)
        ld de,EN_1
        or a
        sbc hl,de
        jp c,en_s1
        ld hl,(en_f)
        ld de,EN_2
        or a
        sbc hl,de
        jp c,en_s2
        ld hl,(en_f)
        ld de,EN_3
        or a
        sbc hl,de
        jp c,en_s3
        ld hl,(en_f)
        ld de,EN_4
        or a
        sbc hl,de
        jp c,en_s4
        ;; THE END, over the planet
        ld hl,900
        ld (es_x),hl
        ld hl,0
        ld (es_y),hl
        ld hl,-150
        ld (es_z),hl
        ld hl,460
        xor a
        call en_spr
        jp en_words
;; the ship comes up from the moon
en_s1:  ld hl,EN_X
        ld (es_x),hl
        ld hl,0
        ld (es_y),hl
        ld hl,-80
        ld (es_z),hl
        ld hl,260
        ld a,2
        call en_spr
        ld hl,(en_f)                    ; from x = 560 to 60, up and to the left
        add hl,hl
        add hl,hl
        ex de,hl
        ld hl,560
        or a
        sbc hl,de
        ld (es_x),hl
        ld hl,(en_f)
        srl h
        rr l
        srl h
        rr l
        ld (es_y),hl
        ld de,-20
        add hl,de
        ld (es_z),hl
        ld hl,15
        ld a,1
        call en_spr
        jp en_words
;; the moon goes: white, then its four quarters fly apart in fire, a ring of light round them
en_s2:  ld hl,(en_f)
        ld de,-EN_1
        add hl,de
        ld a,l
        ld (en_u),a
        ld hl,EN_X
        ld (es_x),hl
        ld b,4
en_q:   push bc
        dec b
        ld a,b
        ld (en_qn),a
        ld a,(en_u)                     ; how far out: 130 + 5 a frame
        ld l,a
        ld h,0
        ld e,l
        ld d,h
        add hl,hl
        add hl,hl
        add hl,de
        ld de,130
        add hl,de
        push hl
        ld a,(en_qn)
        rra
        call c,neghl                    ; quarters 1, 3: on the right (y down)
        ld (es_y),hl
        pop hl
        ld a,(en_qn)
        and 2
        call nz,neghl                   ; 2, 3: below
        ld de,-80
        add hl,de
        ld (es_z),hl
        ld a,C_W_SPRITEX
        call cmd
        ld a,2
        call op
        call en_place
        ld hl,130
        call op16
        call op16
        ld a,(en_qn)
        rra
        ld a,0
        jr nc,en_q1
        ld a,32
en_q1:  push af
        call op                         ; u0
        ld a,(en_qn)
        and 2
        rlca
        rlca
        rlca
        rlca
        push af
        call op                         ; v0
        pop bc
        pop af
        push bc
        add a,31
        call op                         ; u1
        pop af
        add a,31
        call op                         ; v1
        ld a,KEY_T
        call op
        ld a,1
        call op
        pop bc
        djnz en_q
        ;; fire, for 40 frames
        ld a,(en_u)
        cp 40
        jr nc,en_r
        and 3
        jr nz,en_r
        ld a,C_PS_EMIT
        call cmd
        ld hl,EN_X-40
        call op16
        call rand
        ld l,a
        ld h,0
        ld de,-128
        add hl,de
        call op16
        call rand
        ld l,a
        ld h,0
        ld de,EN_Z-208
        add hl,de
        call op16
        ld hl,en_ps
        ld e,6
        call opblk
        ld a,(en_u)
        and 7
        call z,en_boom
        ;; the ring: 24 lines
en_r:   ld a,(en_u)
        cp 60
        jr nc,en_fl
        ld l,a                          ; its radius: 14 a frame
        ld h,0
        ld e,l
        ld d,h
        add hl,hl
        add hl,hl
        add hl,hl
        sbc hl,de
        add hl,hl
        ld (en_rr),hl
        ld a,C_W_LINES
        call cmd
        ld a,24
        call op
        xor a
        ld b,24
en_r1:  push bc
        push af
        call en_pt
        pop af
        add a,11
        cp 253                          ; (23 x 11 = 253: the last one closes it)
        jr c,en_r2
        xor a
en_r2:  push af
        call en_pt
        ld a,&FC
        call op
        pop af
        pop bc
        djnz en_r1
        ;; the flash
en_fl:  ld a,C_PS_DRAW
        call cmd
        ld a,(en_u)
        cp 32
        jp nc,en_words
        add a,a
        add a,a
        add a,a
        cpl
        push af
        ld a,C_W_TINT
        call cmd
        ld a,&FF
        call op
        pop af
        call op
        jp en_words
;; en_pt: the ring's point at the angle A
en_pt:  push af
        call sin_a
        ld hl,(en_rr)
        call smul16x8
        push hl                         ; (it leans: nearer below)
        call asr3
        ld de,EN_X-60
        add hl,de
        ex (sp),hl
        push hl
        call asr2
        ld (en_pz),hl
        pop hl
        pop hl
        call op16
        pop af
        call cos_a
        ld hl,(en_rr)
        call smul16x8
        call op16
        ld hl,(en_pz)
        ld de,EN_Z-80
        add hl,de
        jp op16
en_boom: ld hl,(px)                     ; (heard as if it were here)
        ld (ex_x),hl
        ld hl,(py)
        ld (ex_y),hl
        jp snd_boom
;; the way home: the planet comes nearer, the ship goes to it
en_s3:  ld hl,(en_f)
        ld de,-EN_2
        add hl,de
        ld (en_v),hl
        add hl,hl                       ; x: 2400 - 4 a frame
        add hl,hl
        ex de,hl
        ld hl,2400
        or a
        sbc hl,de
        ld (es_x),hl
        ld hl,0
        ld (es_y),hl
        ld (es_z),hl
        ld hl,460
        xor a
        call en_spr
        ld hl,(en_v)
        add hl,hl
        ld de,70
        add hl,de
        ld (es_x),hl
        ld hl,(en_v)
        srl h
        rr l
        srl h
        rr l
        ex de,hl
        ld hl,40
        or a
        sbc hl,de
        ld (es_y),hl
        ld hl,-45
        ld (es_z),hl
        ld hl,14
        ld a,1
        call en_spr
        jp en_words
;; the cast: each walks on, and falls
en_s4:  ld hl,(en_f)
        ld de,-EN_3
        add hl,de
        ld de,90
        call div16
        ld a,l
        add a,a
        add a,a
        add a,a                         ; 8 bytes each: slots walking, walking, dead; half its size; text(2), pad
        ld hl,en_cast
        call addhla
        push hl
        pop ix
        ld a,(div_rem)
        ld (en_u),a
        cp 60
        jr nz,en_c1
        push ix                         ; shot
        ld a,C_PS_EMIT
        call cmd
        ld hl,105
        call op16
        ld hl,0
        call op16
        ld hl,EN_Z-10
        call op16
        ld hl,en_bl
        ld e,6
        call opblk
        call en_boom
        pop ix
en_c1:  ld hl,110
        ld (es_x),hl
        ld hl,0
        ld (es_y),hl
        ld l,(ix+3)
        ld de,-46
        add hl,de
        ld (es_z),hl
        ld a,(en_u)
        ld c,(ix+2)
        cp 60
        jr nc,en_c2
        ld c,(ix+0)
        and 8
        jr z,en_c2
        ld c,(ix+1)
en_c2:  ld l,(ix+3)
        ld h,0
        ld a,c
        push ix
        call en_spr
        ld a,C_PS_DRAW
        call cmd
        pop ix
        ld e,(ix+4)
        ld d,(ix+5)
        ld hl,st_ec
        jp gtext
en_cast: db 5,6,8,26
        dw txt_c1, 0
        db 3,4,14,34
        dw txt_c2, 0
        db 9,10,12,46
        dw txt_c3, 0

;; en_spr: slot A at (es_x, es_y, es_z), HL either way
en_spr: push hl
        push af
        ld a,C_W_SPRITEX
        call cmd
        pop af
        call op
        call en_place
        pop hl
        call op16
        call op16
        ld hl,en_uv
        ld e,6
        jp opblk
en_place:
        ld hl,(es_x)
        call op16
        ld hl,(es_y)
        call op16
        ld hl,(es_z)
        ld de,EN_Z
        add hl,de
        jp op16
en_uv:  db 0, 0, 63, 63, KEY_T, 1
en_all: dw 0, 0, 256, 212, 0
en_cam: dw 0, 0, EN_Z, 0, 0, 0, 128, 2, 20000, 30000
        db 0
en_ps:  db 14, &9C, 110, 100, 0, 14
en_bl:  db 16, &1C, 20, 40, 12, 2

;; en_words: the texts that are up at this frame: from, to, style, text
en_words:
        ld hl,en_wt
ew1:    ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,d
        inc a
        ret z
        push hl
        ld hl,(en_f)
        or a
        sbc hl,de
        pop hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        jr c,ew2
        push hl
        ld hl,(en_f)
        or a
        sbc hl,de
        pop hl
        jr nc,ew2
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ex (sp),hl
        call gtext
        pop hl
        jr ew1
ew2:    ld de,4
        add hl,de
        jr ew1
en_wt:  dw 8, EN_1, st_e1, txt_e1
        dw 45, EN_1, st_e2, txt_e2
        dw EN_1+45, EN_2, st_e3, txt_e3
        dw EN_2+15, EN_3, st_e4, txt_e4
        dw EN_2+60, EN_3, st_e5, txt_e5
        dw EN_2+110, EN_3, st_e6, txt_ek
        dw EN_2+140, EN_3, st_e7, txt_et
        dw EN_4+5, 60000, st_e8, txt_e8
        dw EN_4+60, 60000, st_e6, txt_e9
        dw EN_4+90, 60000, st_e7, txt_ea
        dw &FFFF
st_e1:  dw 60, 14, &FF, &0000
        db 0, 1
txt_e1: db 17,"THE WARDEN FALLS."
st_e2:  dw 12, 194, &FC, &0000
        db 0, 1
txt_e2: db 29,"THE REACTOR IS GOING UP. RUN!"
st_e3:  dw 16, 194, &FF, &0000
        db 0, 1
txt_e3: db 28,"NOTHING IS LEFT OF THE MOON."
st_e4:  dw 56, 12, &FC, &FFFF
        db 0, 2
txt_e4: db 9,"DARK BASE"
st_e5:  dw 16, 34, &FF, &0000
        db 0, 1
txt_e5: db 28,"IS NO MORE. YOU GO HOME NOW."
st_e6:  dw 72, 176, &FF, &0000
        db 0, 1
txt_ek: db 14," KILLS 000/000"
st_e7:  dw 72, 190, &FF, &0000
        db 0, 1
txt_et: db 14," TIME 00:00   "
st_e8:  dw 44, 24, &FC, &FFFF
        db 0, 3
txt_e8: db 7,"THE END"
txt_e9: db 14," WELL FOUGHT. "
txt_ea: db 14," SPACE: AGAIN "
st_ec:  dw 60, 20, &FC, &FFFF
        db 0, 1
txt_c1: db 17,"THE GRUNT        "
txt_c2: db 17,"THE HORNED BRUTE "
txt_c3: db 17,"THE WARDEN       "
en_f:   dw 0
en_u:   db 0
en_kd:  db 1
en_qn:  db 0
en_rr:  dw 0
en_pz:  dw 0
es_x:   dw 0
es_y:   dw 0
es_z:   dw 0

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
inv:                                    ; what he takes with him to the next level: 6 bytes
health: db 100
ammo:   db 50, 0, 0                     ; bullets, shells, cells
gun:    db 0                            ; in his hand: 0 pistol, 1 shotgun, 2 machine gun, 3 blaster
guns:   db 1                            ; the ones he has (bit 0 the pistol ...)
inv_at: ds 6                            ; the same as the level began (after a death)
inv_new: db 100, 50, 0, 0, 0, 1         ; a new game: health, bullets, shells, cells, the pistol, the guns
tot_kills: dw 0                         ; the levels before this one
tot_foes: dw 0
tot_time: dw 0
godmode: db 0                           ; the cheats
infammo: db 0
noclip: db 0
lv_go:  db 0
chbuf:  ds 7
lv_world: dw 0
win_t:  db 0                            ; frames since the Warden fell
boss_ph: db 0
boss_n: db 0
p_fl:   db 0                            ; the floor he stands on (signed, as all heights here)
pz:     db 0                            ; his feet
p_mid:  db 0
p_max:  db 0
burn_t: db 0
pick_t: db 0
boom_t: db 0
hud_fr: db 0
ex_x:   dw 0
ex_y:   dw 0
ex_z:   db 0
ex_o:   ds 5
bs_x:   dw 0
bs_y:   dw 0
th_a:   db 0
sh_hw:  dw 0
sh_thing: db 0
gun_dn: db 0                            ; how far down it still is
gun_k:  db 0                            ; one of its keys is held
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
bu_f:   db 0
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
aq_on:  ds NE                           ; the enemies asked about
th_new: db 1
q_pend: db 0
fl_x:   db 255
fl_y:   db 0
pk_v:   db 0
pk_u:   db 0
sp_x:   dw 0
sp_y:   dw 0
sp_hs:  dw 0
bw_y:   db 0
dv_n:   db 0
dv_x0:  dw 0
dv_y0:  dw 0
dv_ax:  dw 0
dv_ay2: dw 0
dv_bx:  dw 0
dv_by:  dw 0
dv_z:   dw 0
dv_t:   dw 0
cm_x:   db 0
cm_y:   db 0
cm_v:   db 0
cd_x:   db 255
cd_y:   db 0
sn_ap:  dw 0
sn_ad:  dw 0
sn_av:  db 0
sn_bp:  dw 0
sn_bv:  db 0
sn_cp:  db 0
sn_cv:  db 0
sn_cf:  db 1
div_rem: dw 0
code_end:
;; the tables and buffers: after the code, not in the file
doors   equ code_end
enemies equ doors+NDOOR*D_SIZE
pickups equ enemies+NE*E_SIZE
balls   equ pickups+NPK*PK_SIZE
parts   equ balls+NFB*FB_SIZE
map     equ parts+NPT*PT_SIZE
hmap    equ map+1024                    ; each cell's floor (ub_floor)
lvinfo  equ hmap+1024                   ; the level's own page (tools/make_darkbase.py: main)
the_end equ lvinfo+512
        assert the_end < &A50D               ; (HIMEM with the card: its ROM takes 362 bytes below &A67B)
