;; bricks.asm - BRICKSMC: break all 96 bricks with the ball, on the V9990, 50 frames a second.
;; The bat and the ball are the card's moving objects. Cursor keys or joystick move the bat;
;; SPACE or fire serves. Each wall cleared: the next one, faster.
;; Load at &8000 after MEMORY &3FFF (BRICKSMC.BAS). Q or M: back to the menu.

        org &8000
        jp start

        include "ub.inc"

BCOLS   equ 16
BROWS   equ 6
BTOP    equ 24                  ; the top row's y
BATY    equ 196

start:  push ix
        push iy
        ld (saved_sp),sp
        ld a,1
        call SCR_SET_MODE
        ld hl,intro
        call prints
        call KM_WAIT_CHAR
        call gfx_on
        ld a,1                  ; double buffered: no tearing
        call gbuf
        ld a,C_FORMAT
        call cmd
        xor a
        call op
        ld hl,colours
        call sprmap
        ld hl,shapes
        call defshapes
game:   ld hl,0
        ld (score),hl
        ld a,1
        ld (level),a
        ld a,3
        ld (lives),a
wall:   call hide_both
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld hl,bricks            ; every brick there
        ld b,BCOLS*BROWS
wl1:    ld (hl),1
        inc hl
        djnz wl1
        ld a,BCOLS*BROWS
        ld (left),a
        ld c,0                  ; row
wl_row: ld b,0                  ; column
wl_col: push bc
        ld a,c
        ld hl,row_colour
        add a,l
        ld l,a
        jr nc,wl2
        inc h
wl2:    ld a,(hl)
        push af
        ld a,b
        add a,a
        add a,a
        add a,a
        add a,a                 ; x = column * 16
        ld l,a
        ld h,0
        ld a,c
        add a,a
        add a,a
        add a,a
        add a,BTOP              ; y = BTOP + row * 8
        ld e,a
        ld d,0
        pop af
        ld bc,&0F07             ; 15 x 7: a gap round each
        call box
        pop bc
        inc b
        ld a,b
        cp BCOLS
        jr nz,wl_col
        inc c
        ld a,c
        cp BROWS
        jr nz,wl_row
        ld a,(level)            ; the ball's speed: 2 + level / 2, at most 4
        srl a
        add a,2
        cp 5
        jr c,wl3
        ld a,4
wl3:    ld (bspeed),a
        ld a,112
        ld (px),a
serve:  ld a,1
        ld (stuck),a
        call show_score
frame:  ld a,K_Q
        call key
        jp nz,quit
        ld a,K_M
        call key
        jp nz,quit
        ;; the bat
        ld a,(px)
        ld l,a
        ld a,K_LEFT
        call key
        jr nz,fr_l
        ld a,J_LEFT
        call key
        jr z,fr_r
fr_l:   ld a,l
        sub 4
        jr nc,fr_l1
        xor a
fr_l1:  ld l,a
fr_r:   ld a,K_RIGHT
        call key
        jr nz,fr_r0
        ld a,J_RIGHT
        call key
        jr z,fr_bat
fr_r0:  ld a,l
        add a,4
        cp 225
        jr c,fr_r1
        ld a,224
fr_r1:  ld l,a
fr_bat: ld a,l
        ld (px),a
        ;; the ball
        ld a,(stuck)
        or a
        jr z,fr_ball
        ld a,(px)               ; on the bat until served
        add a,14
        ld (bx),a
        ld a,BATY-6
        ld (by),a
        call fire_down
        jp z,fr_draw
        xor a
        ld (stuck),a
        ld a,1
        ld (bdx),a
        ld a,(bspeed)
        neg
        ld (bdy),a
        jp fr_draw
fr_ball:
        ld a,(bdx)
        ld b,a
        ld a,(bx)
        ld c,0
        ld d,252
        call bounce
        ld (bx),a
        ld a,b
        ld (bdx),a
        ld a,(bdy)
        bit 7,a
        jr nz,fr_up
        ld b,a                  ; going down: past the bat?
        ld a,(by)
        add a,b
        ld (by),a
        cp 209
        jp nc,lost
        jr fr_bat_hit
fr_up:  ld b,a
        ld a,(by)
        ld c,10
        ld d,252
        call bounce             ; off the top (y 10)
        ld (by),a
        ld a,b
        ld (bdy),a
        jr fr_bricks
fr_bat_hit:
        ld a,(by)
        cp BATY-4
        jr c,fr_bricks
        cp BATY+3
        jr nc,fr_bricks
        ld a,(px)               ; ball x + 4 > px and ball x < px + 32
        ld b,a
        ld a,(bx)
        add a,4
        cp b
        jr c,fr_bricks
        jr z,fr_bricks
        ld a,b
        add a,32
        jr nc,fbx
        ld a,255
fbx:    ld b,a
        ld a,(bx)
        cp b
        jr nc,fr_bricks
        ld a,(bdy)              ; back up
        neg
        ld (bdy),a
        ld a,(px)               ; across: by where it hit the bat, -3..3, not 0
        add a,14
        ld b,a
        ld a,(bx)
        sub b                   ; -18..18
        sra a
        sra a
        jr nz,fb1
        ld a,(bdx)
fb1:    cp 4
        jr c,fb2
        cp &FD
        jr nc,fb2
        bit 7,a
        ld a,3
        jr z,fb2
        ld a,-3
fb2:    ld (bdx),a
        ;; a brick under the ball's middle?
fr_bricks:
        ld a,(by)
        add a,2
        sub BTOP
        jr c,fr_draw
        cp BROWS*8
        jr nc,fr_draw
        and &F8                 ; row * 8
        ld c,a
        add a,a                 ; row * 16
        ld e,a
        ld a,(bx)
        add a,2
        rrca
        rrca
        rrca
        rrca
        and 15                  ; column
        ld b,a
        add a,e
        ld e,a
        ld d,0
        ld hl,bricks
        add hl,de
        ld a,(hl)
        or a
        jr z,fr_draw
        ld (hl),0               ; hit: the brick goes
        push bc
        ld a,1                  ; the ball away first (it would put the brick back)
        ld d,255
        call objset
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        call op
        pop bc
        ld a,b
        add a,a
        add a,a
        add a,a
        add a,a
        ld l,a
        ld h,0
        ld a,c
        add a,BTOP
        ld e,a
        ld d,0
        push bc
        ld bc,&0F07
        xor a
        call box
        pop bc
        ld a,(bdy)
        neg
        ld (bdy),a
        ld a,c                  ; points: 60 for the top row ... 10 for the bottom
        rrca
        rrca
        rrca
        ld b,a
        ld a,6
        sub b
        ld b,a
        ld hl,(score)
        ld de,10
fb_pts: add hl,de
        jr nc,fb_p1
        ld hl,65535
fb_p1:  djnz fb_pts
        ld (score),hl
        ld hl,left
        dec (hl)
        call show_score
fr_draw:
        ld a,(px)
        ld l,a
        ld h,0
        ld e,BATY
        ld d,0
        xor a
        call objset             ; the bat: object 0, shape 0
        ld a,(bx)
        ld l,a
        ld h,0
        ld a,(by)
        ld e,a
        ld d,1
        ld a,1
        call objset             ; the ball: object 1, shape 1
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        call op
        call gflip              ; shown from the next picture (and the frame's pace)
        ld a,(left)
        or a
        jp nz,frame
        ld hl,level             ; the wall is down: the next one
        inc (hl)
        jp wall

lost:   ld hl,lives
        dec (hl)
        call show_score
        ld a,(lives)
        or a
        jp nz,serve
        call hide_both
        ld hl,(score)
        ld de,(hi)
        or a
        sbc hl,de
        jr c,lo1
        ld hl,(score)
        ld (hi),hl
lo1:    call show_score
        ld hl,at_over
        ld de,txt_over
        call gtext
        ld hl,at_again
        ld de,txt_again
        call gtext
        call flushkeys
lo2:    call vsync
        ld a,K_Q
        call key
        jr nz,quit
        ld a,K_M
        call key
        jr nz,quit
        call fire_down
        jp nz,game
        jr lo2

quit:   call hide_both
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

fire_down:
        ld a,K_SPACE
        call key
        ret nz
        ld a,J_FIRE1
        call key
        ret nz
        ld a,J_FIRE2
        jp key

hide_both:
        xor a
        ld d,255
        call objset
        ld a,1
        ld d,255
        call objset
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        jp op

show_score:
        ld hl,(score)
        ld de,txt_score+7
        call num5
        ld hl,(hi)
        ld de,txt_score+16
        call num5
        ld a,(lives)
        add a,'0'
        ld (txt_score+28),a
        ld hl,at_score
        ld de,txt_score
        jp gtext

intro:  db "BRICKS (machine code)",13,10,13,10
        db "Cursor keys or joystick move the bat.",13,10
        db "SPACE or fire serves. Break every",13,10
        db "brick; the next wall is faster.",13,10
        db "Q or M: back to the menu.",13,10,13,10
        db "Press a key to start",0
at_score: dw 0,0,&FF,0
        db 0,1
txt_score: db 28,"SCORE 00000 HI 00000 BALLS 3"
at_over: dw 20,100,&1C,0
        db 0,3
txt_over: db 9,"GAME OVER"
at_again: dw 32,140,&FF,0
        db 0,1
txt_again: db 24,"FIRE: again  Q: the menu"
row_colour: db &1C,&5C,&FC,&E0,&E3,&03
colours: db 1,&FC, 2,&FF, &FF
shapes: db 0,32,6
        db "22222222222222222222222222222222"
        db "22222222222222222222222222222222"
        db "22222222222222222222222222222222"
        db "22222222222222222222222222222222"
        db "22222222222222222222222222222222"
        db "22222222222222222222222222222222"
        db 1,4,4
        db ".11.","1111","1111",".11."
        db &FF

saved_sp: dw 0
score:  dw 0
hi:     dw 0
level:  db 0
lives:  db 0
left:   db 0
px:     db 0
bx:     db 0
by:     db 0
bdx:    db 0
bdy:    db 0
bspeed: db 0
stuck:  db 0
bricks: ds BCOLS*BROWS
prog_end:
        assert prog_end < &A000
