;; astro.asm - ASTRO in machine code: the same game as ASTRO.BAS, on the V9990.
;; The Z80 talks to the card's ports directly (no RSX lookups), 50 frames a second.
;;
;; Load at &8000 (ASTROASM.BAS does MEMORY &3FFF:LOAD"ASTRO.BIN",&8000:CALL &8000).
;;   CALL &8000   the game (Q or M: back to BASIC)
;;   CALL &8003   a timing run: 250 frames, no waiting for the flyback, fire held;
;;                the time in 1/300 s is at &8006 (2 bytes)
;; Objects: 0 ship, 1 bullet, 2-9 aliens, 10-12 bombs.

        org &8000
        jp start
        jp bench
bench_t: dw 0

        include "ub.inc"

NALIEN  equ 8
NBOMB   equ 3
BENCH_FRAMES equ 250

start:  push ix
        push iy
        ld (saved_sp),sp
        xor a
        ld (benching),a
        ld a,1
        call SCR_SET_MODE
        ld hl,intro
        call prints
        call KM_WAIT_CHAR
        call setup
game:   call new_game
        jp play

bench:  push ix
        push iy
        ld (saved_sp),sp
        ld a,1
        ld (benching),a
        call setup
        call new_game
        call ticks
        ld (bench_start),hl
        ld hl,BENCH_FRAMES
        ld (bench_left),hl
        jp play

quit:   ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

setup:  call gfx_on
        ld a,1                  ; double buffered: no tearing
        call gbuf
        ld a,C_FORMAT           ; results raw (one byte for OBJ_HIT)
        call cmd
        xor a
        call op
        ld hl,colours
        call sprmap
        ld hl,shapes
        jp defshapes

;; ---------------------------------------------------------------- a new game, a new wave
new_game:
        ld hl,0
        ld (score),hl
        xor a
        ld (wave),a
        ld a,3
        ld (lives),a
        ld hl,120
        ld (ship_x),hl
        call hide_all
        ld a,C_GFX_CLS          ; the sky: colour 5, 60 stars
        call cmd
        ld hl,5
        call op16
        ld d,60
ng_star:
        call rand
        ld e,a                  ; x
        call rand
        and 127
        ld c,a
        call rand
        and 63
        add a,c
        add a,12                ; y 12..201
        push af
        ld a,C_GFX_PIXEL
        call cmd
        ld l,e
        ld h,0
        call op16
        pop af
        ld l,a
        call op16
        ld hl,&FF
        call op16
        dec d
        jr nz,ng_star
new_wave:
        ld hl,wave
        inc (hl)
        ld a,(hl)
        inc a                   ; speed in 1/4 dots a frame: wave + 1, at most 12
        cp 13
        jr c,nw_spd
        ld a,12
nw_spd: ld (speed),a
        xor a
        ld (subpx),a
        ld (bullet_on),a
        ld a,NALIEN
        ld (left),a
        ld ix,aliens
        ld b,NALIEN
        ld de,8                 ; x = 8, 36, 64 ...
        ld c,0
nw_al:  ld (ix+0),1             ; alive
        ld (ix+1),e
        ld (ix+2),d             ; x
        ld a,c
        and 1
        ld a,16
        jr z,nw_y
        ld a,28
nw_y:   ld (ix+3),a             ; y
        ld (ix+4),1             ; going right
        ld hl,28
        add hl,de
        ex de,hl
        inc c
        push bc
        ld bc,5
        add ix,bc
        pop bc
        djnz nw_al
        ld hl,bombs
        ld b,NBOMB*3
nw_bomb:
        ld (hl),0
        inc hl
        djnz nw_bomb
        jp show_score

;; hide_all: every object away, and what they hid put back
hide_all:
        ld b,16
        ld c,0
ha1:    push bc
        ld a,c
        ld d,255
        ld hl,0
        ld e,0
        call objset
        pop bc
        inc c
        djnz ha1
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        jp op

;; ---------------------------------------------------------------- the game loop
play:
frame:  ld a,(benching)
        or a
        jr nz,fr_nowait
        ld a,K_Q
        call key
        jp nz,quit
        ld a,K_M
        call key
        jp nz,quit
fr_nowait:
        ;; ---- the ship
        ld hl,(ship_x)
        ld a,K_LEFT
        call key
        jr nz,fr_left
        ld a,J_LEFT
        call key
        jr z,fr_right
fr_left:
        ld a,l
        sub 3
        jr nc,fr_l1
        xor a
fr_l1:  ld l,a
fr_right:
        ld a,K_RIGHT
        call key
        jr nz,fr_r0
        ld a,J_RIGHT
        call key
        jr z,fr_ship
fr_r0:  ld a,l
        add a,3
        cp 241
        jr c,fr_r1
        ld a,240
fr_r1:  ld l,a
fr_ship:
        ld (ship_x),hl
        ;; ---- fire
        ld a,(bullet_on)
        or a
        jr nz,fr_bullet
        call fire_down
        jr z,fr_bullet
        ld a,(ship_x)
        add a,7
        ld (bullet_x),a
        ld a,190
        ld (bullet_y),a
        ld a,1
        ld (bullet_on),a
        jr fr_aliens
fr_bullet:
        ld a,(bullet_on)
        or a
        jr z,fr_aliens
        ld a,(bullet_y)
        sub 6
        ld (bullet_y),a
        cp 8
        jr nc,fr_aliens
        xor a
        ld (bullet_on),a
        ;; ---- the aliens
fr_aliens:
        ld a,(subpx)
        ld hl,speed
        add a,(hl)
        ld c,a
        and 3
        ld (subpx),a
        ld a,c
        rrca
        rrca
        and 63
        ld (step),a             ; whole dots to move this frame
        xor a
        ld (landed),a
        ld ix,aliens
        ld b,NALIEN
fa1:    ld a,(ix+0)
        or a
        jr z,fa_next
        ld a,(step)
        or a
        jr z,fa_next
        ld e,a
        ld d,0
        ld a,(ix+4)
        or a
        jr nz,fa_add            ; 1 = right
        ld hl,0                 ; left: -step
        sbc hl,de
        ex de,hl
fa_add: ld l,(ix+1)
        ld h,(ix+2)
        add hl,de
        bit 7,h
        jr nz,fa_turn           ; past the left edge
        push hl
        ld de,244
        or a
        sbc hl,de
        pop hl
        jr c,fa_keep            ; x < 244
fa_turn:
        ld a,(ix+4)             ; turn round, a row down
        xor 1
        ld (ix+4),a
        ld l,(ix+1)
        ld h,(ix+2)
        ld a,(ix+3)
        add a,8
        ld (ix+3),a
        cp 185
        jr c,fa_keep
        ld a,1
        ld (landed),a
fa_keep:
        ld (ix+1),l
        ld (ix+2),h
fa_next:
        ld de,5
        add ix,de
        djnz fa1
        ;; ---- bombs fall; sometimes a new one
        ld ix,bombs
        ld b,NBOMB
fb1:    ld a,(ix+0)
        or a
        jr z,fb_next
        ld a,(ix+2)
        add a,3
        ld (ix+2),a
        cp 208
        jr c,fb_next
        ld (ix+0),0
fb_next:
        inc ix
        inc ix
        inc ix
        djnz fb1
        call rand
        and 127
        ld c,a
        ld a,(wave)
        cp c
        jr c,fr_objects         ; a chance of (wave + 1) in 128 a frame
        call rand
        and 7                   ; which alien drops it
        ld c,a
        add a,a
        add a,a
        add a,c                 ; * 5
        ld e,a
        ld d,0
        ld ix,aliens
        add ix,de
        ld a,(ix+0)
        or a
        jr z,fr_objects
        ld iy,bombs
        ld b,NBOMB
fb_free:
        ld a,(iy+0)
        or a
        jr z,fb_drop
        inc iy
        inc iy
        inc iy
        djnz fb_free
        jr fr_objects
fb_drop:
        ld (iy+0),1
        ld a,(ix+1)
        add a,5
        ld (iy+1),a
        ld a,(ix+3)
        add a,8
        ld (iy+2),a
        ;; ---- every object where it is now
fr_objects:
        call set_objects
        ;; ---- the bullet against each alien (the card's OBJ_HIT)
        ld a,(bullet_on)
        or a
        jr z,fr_bombhits
        ld ix,aliens
        ld b,NALIEN
        ld c,2
fh1:    ld a,(ix+0)
        or a
        jr z,fh_next
        push bc
        ld a,1
        ld e,c
        call hit
        pop bc
        jr z,fh_next
        ld (ix+0),0             ; hit
        xor a
        ld (bullet_on),a
        push bc
        ld a,c
        ld d,255
        call objset
        ld a,1
        ld d,255
        call objset
        pop bc
        ld a,(wave)             ; 10 points a wave
        ld e,a
        ld d,0
        ld hl,(score)
        ld a,10
fh_add: add hl,de
        jr nc,fh_ok
        ld hl,65535             ; never wraps
        jr fh_sc
fh_ok:  dec a
        jr nz,fh_add
fh_sc:
        ld (score),hl
        ld hl,left
        dec (hl)
        call show_score
        jr fr_bombhits
fh_next:
        ld de,5
        add ix,de
        inc c
        djnz fh1
        ;; ---- bombs against the ship
fr_bombhits:
        ld iy,bombs
        ld b,NBOMB
        ld c,10
fbh1:   ld a,(iy+0)
        or a
        jr z,fbh_next
        push bc
        xor a
        ld e,c
        call hit
        pop bc
        jr z,fbh_next
        ld (iy+0),0
        push bc
        ld a,c
        ld d,255
        call objset
        pop bc
        ld a,(benching)
        or a
        jr nz,fbh_next
        ld hl,lives
        dec (hl)
        push bc
        call show_score
        call flash
        pop bc
        ld a,(lives)
        or a
        jp z,game_over
fbh_next:
        inc iy
        inc iy
        inc iy
        inc c
        djnz fbh1
        ;; ---- draw: every object moves at once on the card
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        call op
        ld a,(benching)
        or a
        jr nz,fr_bench
        call gflip              ; shown from the next picture (and the frame's pace)
        ld a,(landed)
        or a
        jp nz,game_over
        ld a,(left)
        or a
        call z,new_wave
        jp frame
fr_bench:
        ld a,(left)
        or a
        call z,new_wave
        ld a,(landed)
        or a
        call nz,new_wave_same
        ld hl,(bench_left)
        dec hl
        ld (bench_left),hl
        ld a,h
        or l
        jp nz,frame
        call idle
        call ticks
        ld de,(bench_start)
        or a
        sbc hl,de
        ld (bench_t),hl
        jp quit
new_wave_same:
        ld hl,wave
        dec (hl)
        jp new_wave

;; fire_down: NZ when a fire key is down (always, in the timing run)
fire_down:
        ld a,(benching)
        or a
        ret nz
        ld a,K_SPACE
        call key
        ret nz
        ld a,J_FIRE1
        call key
        ret nz
        ld a,J_FIRE2
        jp key

;; set_objects: OBJ_SET for all 13 objects
set_objects:
        ld hl,(ship_x)
        ld e,196
        ld d,10
        xor a
        call objset
        ld d,255
        ld a,(bullet_on)
        or a
        jr z,so_b
        ld d,11
so_b:   ld a,(bullet_x)
        ld l,a
        ld h,0
        ld a,(bullet_y)
        ld e,a
        ld a,1
        call objset
        ld ix,aliens
        ld b,NALIEN
        ld c,2
so_al:  push bc
        ld d,255
        ld a,(ix+0)
        or a
        jr z,so_al1
        ld d,12
so_al1: ld l,(ix+1)
        ld h,(ix+2)
        ld e,(ix+3)
        ld a,c
        call objset
        ld de,5
        add ix,de
        pop bc
        inc c
        djnz so_al
        ld ix,bombs
        ld b,NBOMB
        ld c,10
so_bo:  push bc
        ld d,255
        ld a,(ix+0)
        or a
        jr z,so_bo1
        ld d,13
so_bo1: ld l,(ix+1)
        ld h,0
        ld e,(ix+2)
        ld a,c
        call objset
        inc ix
        inc ix
        inc ix
        pop bc
        inc c
        djnz so_bo
        ret

;; flash: the ship hit - its box flashes red and white
flash:  ld b,6
fl1:    push bc
        ld a,C_GFX_BOX
        call cmd
        ld hl,(ship_x)
        call op16
        ld hl,196
        call op16
        ld hl,16
        call op16
        ld hl,8
        call op16
        pop bc
        push bc
        ld hl,&1C
        bit 0,b
        jr z,fl2
        ld hl,&FF
fl2:    call op16
        call vsync
        call vsync
        call vsync
        pop bc
        djnz fl1
        ;; taking the ship away puts back what it hid; it is drawn again next frame
        ld a,0
        ld d,255
        call objset
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        jp op

;; show_score: the top line
show_score:
        ld hl,(score)
        ld de,txt_score+7
        call num5
        ld hl,(hi)
        ld de,txt_score+16
        call num5
        ld a,(wave)
        ld l,a
        ld h,0
        ld de,num_tmp
        call num5
        ld hl,(num_tmp+3)
        ld (txt_score+27),hl
        ld a,(lives)
        add a,"0"
        ld (txt_score+31),a
        ld hl,at_score
        ld de,txt_score
        jp gtext

game_over:
        call hide_all
        ld hl,(score)
        ld de,(hi)
        or a
        sbc hl,de
        jr c,go1
        ld hl,(score)
        ld (hi),hl
go1:    call show_score
        ld hl,at_over
        ld de,txt_over
        call gtext
        ld hl,at_again
        ld de,txt_again
        call gtext
go_rel: call vsync              ; let go of fire first
        call fire_down
        jr nz,go_rel
go_wait:
        call vsync
        ld a,K_Q
        call key
        jp nz,quit
        ld a,K_M
        call key
        jp nz,quit
        call fire_down
        jr z,go_wait
        jp game

;; ---------------------------------------------------------------- data
intro:  db "ASTRO (machine code)",13,10,13,10
        db "Cursor keys or joystick: left, right.",13,10
        db "SPACE or fire shoots. Stop the aliens",13,10
        db "before they land, dodge their bombs.",13,10
        db "Q or M: back to the menu.",13,10,13,10
        db "Press a key to start",0

;; x(2) y(2) fg(2) bg(2) font scale, then the text with its length first
at_score: dw 0,1,&FF,5
        db 0,1
txt_score: db 31,"SCORE 00000 HI 00000 WAVE 00 L3"
at_over: dw 20,80,&1C,5
        db 0,3
txt_over: db 9,"GAME OVER"
at_again: dw 32,120,&FF,5
        db 0,1
txt_again: db 24,"FIRE: again  Q: the menu"

;; SPR_MAP: digit, V9990 colour (G3 R3 B2)
colours: db 1,&FC, 2,&FF, 3,&1C, 4,&E0, 5,&03, &FF

shapes: db 10,16,8              ; the ship
        db ".......11......."
        db "......1221......"
        db "......1221......"
        db ".....122221....."
        db "..1..12222221..1"
        db ".1211222222112.1"
        db "1222222222222221"
        db "1111111111111111"
        db 11,2,6               ; the bullet (all white: the old see-through value)
        db "22","22","22","22","22","22"
        db 12,12,8              ; an alien
        db "...3....3..."
        db "....3..3...."
        db "...333333..."
        db "..33.33.33.."
        db ".3333333333."
        db ".3.333333.3."
        db ".3.3....3.3."
        db "....33.33..."
        db 13,2,5               ; a bomb
        db "11","33","11","33","11"
        db &FF

saved_sp: dw 0
benching: db 0
bench_start: dw 0
bench_left: dw 0
score:  dw 0
hi:     dw 0
wave:   db 0
lives:  db 0
left:   db 0
speed:  db 0
subpx:  db 0
step:   db 0
landed: db 0
ship_x: dw 0
bullet_on: db 0
bullet_x: db 0
bullet_y: db 0
aliens: ds NALIEN*5             ; alive, x (2), y, direction (1 right, 0 left)
bombs:  ds NBOMB*3              ; on, x, y
prog_end:
        assert prog_end < &A000
