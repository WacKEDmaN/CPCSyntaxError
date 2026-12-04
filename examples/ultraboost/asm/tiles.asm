;; tiles.asm - TILESMC: the V9990's P1 mode in machine code: two 64x64 tile layers scrolled
;; by the chip at different speeds, 64 hardware sprites bouncing and a ship to steer, paced
;; by the V9990's own picture (P#6 VI). The CPC screen keeps the hits and the frame rate.
;; Load at &8000 after MEMORY &3FFF (TILESMC.BAS). Cursor keys or joystick: the ship. Q or M:
;; back to the menu.

        org &8000
        jp start

        include "ub.inc"

NBALL   equ 64                  ; the V9990 shows 16 sprites a line at most
SHIP    equ 100                 ; the ship's sprite number

start:  push ix
        push iy
        ld (saved_sp),sp
        ld a,1
        call SCR_SET_MODE
        ld hl,intro
        call prints
        call KM_WAIT_CHAR
        call pmode_on
        ld hl,shapes
        call defshapes
        ld hl,setup             ; patterns, sprite patterns, ground, title
        call commands
        ld hl,palettes          ; colour 5 of palettes 1-3: the balls' other colours
pl1:    ld a,(hl)
        cp &FF
        jr z,pl_done
        inc hl
        add a,a
        add a,a
        ld bc,&FF64             ; R#14 = entry * 4
        ld e,14
        out (c),e
        dec c
        out (c),a
        ld bc,&FF61             ; P#1: R G B
        ld a,(hl)
        out (c),a
        inc hl
        ld a,(hl)
        out (c),a
        inc hl
        ld a,(hl)
        out (c),a
        inc hl
        jr pl1
pl_done:
        ld b,200                ; stars on layer B
st1:    push bc
        ld a,C_P_NAMES
        call cmd
        ld a,1
        call op
        ld c,64
        call rand_below
        call op
        ld c,64
        call rand_below
        call op
        ld a,1
        call op
        ld hl,201
        call op16
        pop bc
        djnz st1
        ld ix,balls             ; the balls: anywhere, each its own speed
        ld b,NBALL
bl1:    push bc
        ld c,240
        call rand_below
        ld (ix+0),a
        ld c,160
        call rand_below
        add a,16
        ld (ix+1),a
        ld c,5
        call rand_below
        inc a
        ld (ix+2),a
        ld c,7
        call rand_below
        sub 3
        jr nz,bl2
        inc a
bl2:    ld (ix+3),a
        ld de,4
        add ix,de
        pop bc
        djnz bl1
        ld a,1
        call SCR_SET_MODE
        ld hl,status
        call prints
        call fps_reset
frame:  call vwait               ; the V9990's next picture
        ld hl,(ax)               ; the layers: A by 2, B by 1
        inc hl
        inc hl
        ld a,h
        and 1
        ld h,a
        ld (ax),hl
        ld de,0
        xor a
        call gscroll
        ld hl,(bx)
        inc hl
        ld a,h
        and 1
        ld h,a
        ld (bx),hl
        ld a,1
        call gscroll
        ;; the ship
        ld a,(sx)
        ld l,a
        ld a,K_LEFT
        call key
        jr nz,f_l
        ld a,J_LEFT
        call key
        jr z,f_r
f_l:    ld a,l
        sub 3
        jr nc,f_l1
        xor a
f_l1:   ld l,a
f_r:    ld a,K_RIGHT
        call key
        jr nz,f_r0
        ld a,J_RIGHT
        call key
        jr z,f_u
f_r0:   ld a,l
        add a,3
        cp 241
        jr c,f_r1
        ld a,240
f_r1:   ld l,a
f_u:    ld a,l
        ld (sx),a
        ld a,(sy)
        ld l,a
        ld a,K_UP
        call key
        jr nz,f_u0
        ld a,J_UP
        call key
        jr z,f_d
f_u0:   ld a,l
        sub 3
        cp 16
        jr nc,f_u1
        ld a,16
f_u1:   ld l,a
f_d:    ld a,K_DOWN
        call key
        jr nz,f_d0
        ld a,J_DOWN
        call key
        jr z,f_ship
f_d0:   ld a,l
        add a,3
        cp 177
        jr c,f_d1
        ld a,176
f_d1:   ld l,a
f_ship: ld a,l
        ld (sy),a
        ld c,a
        ld a,(sx)
        ld l,a
        ld h,0
        ld de,&0000              ; pattern 0, palette 0
        ld a,SHIP
        call hspr
        ;; the balls: moved, shown, and checked against the ship
        ld ix,balls
        xor a
        ld (ball),a
f_ball: ld a,(ix+0)
        ld b,(ix+2)
        ld c,0
        ld d,240
        call bounce
        ld (ix+0),a
        ld (ix+2),b
        ld a,(ix+1)
        ld b,(ix+3)
        ld c,16
        ld d,176
        call bounce
        ld (ix+1),a
        ld (ix+3),b
        ld e,a                  ; H_SPR n 1 x 0 y 0 palette, straight out
        ld d,0
        ld bc,P_CMD
        ld a,C_H_SPR
        out (c),a
        inc c
        ld a,(ball)
        out (c),a
        ld a,1
        out (c),a
        ld a,(ix+0)
        out (c),a
        out (c),d
        out (c),e
        out (c),d
        ld a,(ball)
        and 3                   ; a palette each
        out (c),a
        ld a,(sx)               ; |ball x - ship x| < 12 and |ball y - ship y| < 12: a hit
        sub (ix+0)
        jr nc,f_h1
        neg
f_h1:   cp 12
        jr nc,f_next
        ld a,(sy)
        sub (ix+1)
        jr nc,f_h2
        neg
f_h2:   cp 12
        jr nc,f_next
        ld hl,(hits)
        inc hl
        ld (hits),hl
f_next: ld de,4
        add ix,de
        ld hl,ball
        inc (hl)
        ld a,(hl)
        cp NBALL
        jr nz,f_ball
        call fps_count          ; once a second, the CPC screen: hits, frame rate
        jr nc,f_keys
        ld hl,&0706
        call TXT_SET_CURSOR
        ld hl,(hits)
        ld de,num_buf
        call num5
        ld hl,num_buf
        call print5
        ld hl,&0108
        call TXT_SET_CURSOR
        ld hl,txt_fps+1
        ld b,6
f_f1:   ld a,(hl)
        call TXT_OUTPUT
        inc hl
        djnz f_f1
f_keys: ld a,K_Q
        call key
        jr nz,quit
        ld a,K_M
        call key
        jp z,frame
quit:   ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; commands: HL -> length, then a command and its operands; 0 ends
commands:
        ld a,(hl)
        or a
        ret z
        inc hl
        ld e,a
        ld a,(hl)
        inc hl
        dec e
        call cmd
        call opblk
        jr commands

;; print5: the 5 characters at HL
print5: ld b,5
p5:     ld a,(hl)
        call TXT_OUTPUT
        inc hl
        djnz p5
        ret

TXT_SET_CURSOR equ &BB75

intro:  db "TILES (machine code)",13,10,13,10
        db "The V9990's P1 mode: two tile layers",13,10
        db "scrolled by the chip at two speeds,",13,10
        db "64 hardware sprites and a ship, paced",13,10
        db "by the V9990's own picture.",13,10,13,10
        db "Cursor keys or joystick: the ship.",13,10
        db "Q or M: back to the menu.",13,10,13,10
        db "Press a key",0
status: db "TILESMC: on the V9990",13,10,13,10
        db "Cursor keys: the ship   Q: stop",13,10,13,10,13,10
        db "Hits  00000",0

;; length, command, operands
setup:  db 5, C_P_SHAPE, 1, 201,0, 1          ; layer B pattern 201: a star
        db 5, C_P_SHAPE, 0, 202,0, 2          ; layer A pattern 202: a brick
        db 3, C_H_SHAPE, 0, 3                 ; sprite pattern 0: the ship
        db 3, C_H_SHAPE, 1, 4                 ; 1: a ball
        db 8, C_P_FILL, 0, 0,24, 64,3, 202,0  ; the ground
        db 5+62, C_P_TEXT, 0, 2,2, 62
        db "ULTRABOOST P1: TWO TILE LAYERS, 64 HARDWARE SPRITES, SCROLLING"
        db 0

palettes: db 21,31,10,0, 37,10,31,10, 53,31,10,31, &FF
shapes: db 1,8,8
        db "........","........","........","...F....","..F.F...","........","........","........"
        db 2,8,8
        db "88888888","8EEE8EEE","8EEE8EEE","88888888","EE8EEE8E","EE8EEE8E","88888888","........"
        db 3,16,16
        db "................","..CC............","..CCCC..........","..CCCCCCCC......"
        db "..CFFFCCCCCCC...","..CCCCCCCCCCCCC.",".CCCCCCCCCCCCCCC","CCCC999999CCCCCC"
        db "CCCC999999CCCCCC",".CCCCCCCCCCCCCCC","..CCCCCCCCCCCCC.","..CFFFCCCCCCC..."
        db "..CCCCCCCC......","..CCCC..........","..CC............","................"
        db 4,16,16
        db "................",".....555555.....","...5555555555...","..55FF55555555.."
        db ".55FFF555555555.",".55FF5555555555.","5555555555555555","5555555555555555"
        db "5555555555555555","5555555555555555",".55555555555555.",".55555555555555."
        db "..555555555555..","...5555555555...",".....555555.....","................"
        db &FF

saved_sp: dw 0
ax:     dw 0
bx:     dw 0
sx:     db 30
sy:     db 100
ball:   db 0
hits:   dw 0
num_buf: ds 5
balls:  ds NBALL*4               ; x, y, dx, dy
prog_end:
        assert prog_end < &A000
