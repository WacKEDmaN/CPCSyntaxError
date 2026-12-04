;; dodge.asm - DODGEMC: DODGE in machine code, on the V9990, 50 frames a second.
;; You and the falling blocks are the card's moving objects. Cursor keys or joystick.
;; Load at &8000 after MEMORY &3FFF (DODGEMC.BAS). Q or M: back to the menu.

        org &8000
        jp start

        include "ub.inc"

NB      equ 10                  ; blocks at most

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
game:   call hide_all
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld hl,0                 ; the floor
        ld de,198
        ld bc,&FF02             ; w 255, h 2
        ld a,&92
        call box
        ld hl,120
        ld (px),hl
        ld hl,0
        ld (score),hl
        ld a,3
        ld (nblocks),a
        ld a,2
        ld (speed),a
        ld a,20
        ld (next),a
        ld ix,blocks
        ld b,NB
gm_b:   push bc
        call new_block
        ld c,200                ; spread out above the top
        call rand_below
        ld e,a
        ld d,0
        ld hl,0
        or a
        sbc hl,de
        ld (ix+1),l
        ld (ix+2),h
        ld de,3
        add ix,de
        pop bc
        djnz gm_b
        call show_score
frame:  ld hl,(px)
        ld a,K_LEFT
        call key
        jr nz,fr_l
        ld a,J_LEFT
        call key
        jr z,fr_r
fr_l:   ld a,l
        sub 3
        jr nc,fr_l1
        xor a
fr_l1:  ld l,a
fr_r:   ld a,K_RIGHT
        call key
        jr nz,fr_r0
        ld a,J_RIGHT
        call key
        jr z,fr_p
fr_r0:  ld a,l
        add a,3
        cp 241
        jr c,fr_r1
        ld a,240
fr_r1:  ld l,a
fr_p:   ld (px),hl
        ld e,188
        ld d,1
        xor a
        call objset             ; you: object 0, shape 1
        ld ix,blocks
        ld c,1
fr_b:   push bc
        ld l,(ix+1)
        ld h,(ix+2)
        ld a,(speed)
        ld e,a
        ld d,0
        add hl,de
        ld (ix+1),l
        ld (ix+2),h
        bit 7,h
        jr nz,fr_hide           ; still above the top
        ld a,l
        cp 191
        jr c,fr_show
        call new_block          ; past the floor: a new one, a point
        ld hl,(score)
        inc hl
        ld (score),hl
        ld hl,next
        dec (hl)
        jr nz,fr_sc
        ld (hl),20
        ld a,(speed)
        cp 7
        jr nc,fr_sc
        inc a
        ld (speed),a
fr_sc:  call show_score
fr_hide:
        pop bc
        push bc
        ld a,c
        ld d,255
        call objset
        jr fr_next
fr_show:
        ld e,l                  ; y
        ld l,(ix+0)
        ld h,0
        pop bc
        push bc
        ld a,c
        ld d,0
        call objset
        ld a,e                  ; at your height?
        cp 181
        jr c,fr_next
        ld a,(px)               ; block x + 12 > px and block x < px + 16
        ld b,a
        ld a,(ix+0)
        add a,12
        cp b
        jr c,fr_next
        jr z,fr_next
        ld a,b
        add a,16
        jr nc,fr_x16
        ld a,255
fr_x16: ld b,a
        ld a,(ix+0)
        cp b
        jp c,crash
fr_next:
        ld de,3
        add ix,de
        pop bc
        inc c
        ld a,(nblocks)
        inc a
        cp c
        jp nz,fr_b
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        call op
        call gflip              ; shown from the next picture (and the frame's pace)
        ld a,(nblocks)          ; more blocks as the score goes up
        cp NB
        jr nc,fr_keys
        add a,a
        add a,a
        add a,a                 ; blocks * 8
        ld e,a
        ld d,0
        ld hl,(score)
        or a
        sbc hl,de
        jr c,fr_keys
        jr z,fr_keys
        ld hl,nblocks
        inc (hl)
fr_keys:
        ld a,K_Q
        call key
        jp nz,quit
        ld a,K_M
        call key
        jp nz,quit
        jp frame

crash:  pop bc
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        call op
        ld b,8
hit1:   push bc
        ld a,&1C
        bit 0,b
        jr z,hit2
        ld a,&FF
hit2:   ld hl,(px)
        ld de,188
        ld bc,&1008
        call box
        call vsync
        call vsync
        call vsync
        pop bc
        djnz hit1
        ld hl,(score)
        ld de,(hi)
        or a
        sbc hl,de
        jr c,hit3
        ld hl,(score)
        ld (hi),hl
hit3:   call show_score
        ld hl,at_over
        ld de,txt_over
        call gtext
        ld hl,at_again
        ld de,txt_again
        call gtext
        call flushkeys
hit4:   call vsync
        ld a,K_Q
        call key
        jr nz,quit
        ld a,K_M
        call key
        jr nz,quit
        ld a,K_SPACE
        call key
        jp nz,game
        ld a,J_FIRE1
        call key
        jp nz,game
        jr hit4

quit:   call hide_all
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; new_block: IX -> a block: a new place above the top
new_block:
        ld c,244
        call rand_below
        ld (ix+0),a
        ld c,60
        call rand_below
        ld e,a
        ld d,0
        ld hl,0
        or a
        sbc hl,de
        ld (ix+1),l
        ld (ix+2),h
        ret

;; hide_all: objects 0-10 away
hide_all:
        ld c,0
ha1:    push bc
        ld a,c
        ld d,255
        call objset
        pop bc
        inc c
        ld a,c
        cp NB+1
        jr nz,ha1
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
        ld hl,at_score
        ld de,txt_score
        jp gtext

intro:  db "DODGE (machine code)",13,10,13,10
        db "Cursor keys or joystick: left, right.",13,10
        db "Dodge the falling red blocks. More",13,10
        db "come, and faster, as the score goes up.",13,10
        db "Q or M: back to the menu.",13,10,13,10
        db "Press a key to start",0
at_score: dw 0,0,&FF,0
        db 0,1
txt_score: db 20,"SCORE 00000 HI 00000"
at_over: dw 56,80,&1C,0
        db 0,3
txt_over: db 4,"HIT!"
at_again: dw 32,120,&FF,0
        db 0,1
txt_again: db 24,"FIRE: again  Q: the menu"
colours: db 1,&1C, 2,&FC, &FF
shapes: db 0,12,8
        db "111111111111","111111111111","111111111111","111111111111"
        db "111111111111","111111111111","111111111111","111111111111"
        db 1,16,8
        db ".......22.......","......2222......",".....222222.....","....22222222...."
        db "...2222222222...","..222222222222..",".22222222222222.","2222222222222222"
        db &FF

saved_sp: dw 0
px:     dw 0
score:  dw 0
hi:     dw 0
nblocks: db 0
speed:  db 0
next:   db 0
blocks: ds NB*3                 ; x, y (2, signed)
prog_end:
        assert prog_end < &A000
