;; snake.asm - SNAKEMC: SNAKE in machine code, on the V9990 (32 x 26 cells of 8 dots).
;; Cursor keys or joystick steer; the food makes you longer and faster.
;; Load at &8000 after MEMORY &3FFF (SNAKEMC.BAS). Q or M: back to the menu.

        org &8000
        jp start

        include "ub.inc"

GW      equ 32                  ; the grid: 32 x 26 cells
GH      equ 26
WALL    equ &92
GREEN   equ &E0

start:  push ix
        push iy
        ld (saved_sp),sp
        ld a,1
        call SCR_SET_MODE
        ld hl,intro
        call prints
        call KM_WAIT_CHAR
        call gfx_on
game:   ld hl,grid              ; an empty grid, walls round it
        ld de,grid+1
        ld bc,GW*GH-1
        ld (hl),0
        ldir
        ld hl,grid
        ld de,grid+GW*(GH-1)
        ld b,GW
gm_tb:  ld (hl),1
        ld a,1
        ld (de),a
        inc hl
        inc de
        djnz gm_tb
        ld hl,grid
        ld de,GW-1
        ld b,GH
gm_lr:  ld (hl),1
        push hl
        add hl,de
        ld (hl),1
        pop hl
        push de
        ld de,GW
        add hl,de
        pop de
        djnz gm_lr
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld hl,0                 ; the walls (box keeps DE and HL only)
        ld de,0
        ld bc,&FF08
        ld a,WALL
        call box
        ld de,200
        ld bc,&FF08
        ld a,WALL
        call box
        ld de,0
        ld bc,&08D0
        ld a,WALL
        call box
        ld hl,248
        ld bc,&08D0
        ld a,WALL
        call box
        ld a,10
        ld (sx),a
        ld a,12
        ld (sy),a
        ld a,1
        ld (dx),a
        ld (wdx),a
        xor a
        ld (dy),a
        ld (wdy),a
        ld hl,0
        ld (head),hl
        ld (tail),hl
        ld (score),hl
        ld hl,ring
        ld (hl),10
        inc hl
        ld (hl),12
        ld a,10
        ld l,12
        call cell_addr
        ld (hl),2
        ld a,10
        ld e,12
        ld c,GREEN
        call draw_cell
        ld a,4
        ld (grow),a
        ld a,6
        ld (delay),a
        ld (count),a
        call food
        call show_score
frame:  call vsync
        ld a,K_Q
        call key
        jp nz,quit
        ld a,K_M
        call key
        jp nz,quit
        ;; the way you want to go (not straight back)
        ld a,(dy)
        or a
        jr nz,fr_lr
        ld a,K_UP
        call key
        jr nz,fr_up
        ld a,J_UP
        call key
        jr z,fr_down
fr_up:  ld hl,&FF00             ; dx 0, dy -1
        jr fr_want
fr_down:
        ld a,K_DOWN
        call key
        jr nz,fr_dn
        ld a,J_DOWN
        call key
        jr z,fr_step
fr_dn:  ld hl,&0100
        jr fr_want
fr_lr:  ld a,K_LEFT
        call key
        jr nz,fr_lt
        ld a,J_LEFT
        call key
        jr z,fr_right
fr_lt:  ld hl,&00FF
        jr fr_want
fr_right:
        ld a,K_RIGHT
        call key
        jr nz,fr_rt
        ld a,J_RIGHT
        call key
        jr z,fr_step
fr_rt:  ld hl,&0001
fr_want:
        ld a,l
        ld (wdx),a
        ld a,h
        ld (wdy),a
fr_step:
        ld hl,count
        dec (hl)
        jp nz,frame
        ld a,(delay)
        ld (hl),a
        ld a,(wdx)              ; a step
        ld (dx),a
        ld b,a
        ld a,(wdy)
        ld (dy),a
        ld c,a
        ld a,(sx)
        add a,b
        ld (sx),a
        ld b,a
        ld a,(sy)
        add a,c
        ld (sy),a
        ld l,a
        ld a,b
        call cell_addr
        ld a,(hl)
        cp 1
        jp z,over
        cp 2
        jp z,over
        ld (hl),2
        ld (ate),a              ; 3: food
        ld hl,(head)            ; the new head into the ring
        inc hl
        ld a,h
        and 3
        ld h,a
        ld (head),hl
        add hl,hl
        ld de,ring
        add hl,de
        ld a,(sx)
        ld (hl),a
        inc hl
        ld a,(sy)
        ld (hl),a
        ld a,(sx)
        ld e,(hl)
        ld c,GREEN
        call draw_cell
        ld a,(ate)
        cp 3
        jr nz,fr_tail
        ld hl,(score)
        ld de,10
        add hl,de
        ld (score),hl
        ld hl,grow
        ld a,(hl)
        add a,3
        ld (hl),a
        ld hl,delay
        ld a,(hl)
        cp 2
        jr c,fr_food
        dec (hl)
fr_food:
        call food
        call show_score
fr_tail:
        ld hl,grow
        ld a,(hl)
        or a
        jr z,fr_cut
        dec (hl)
        jp frame
fr_cut: ld hl,(tail)            ; the tail end goes
        push hl
        add hl,hl
        ld de,ring
        add hl,de
        ld a,(hl)
        inc hl
        ld e,(hl)
        push af
        push de
        ld l,e
        call cell_addr
        ld (hl),0
        pop de
        pop af
        ld c,0
        call draw_cell
        pop hl
        inc hl
        ld a,h
        and 3
        ld h,a
        ld (tail),hl
        jp frame

over:   ld b,6
ov1:    push bc
        ld a,(sx)
        ld e,a
        ld a,(sy)
        ld l,a
        ld a,e
        ld e,l
        ld c,&1C
        bit 0,b
        jr z,ov2
        ld c,&FF
ov2:    call draw_cell
        call vsync
        call vsync
        call vsync
        call vsync
        pop bc
        djnz ov1
        ld hl,(score)
        ld de,(hi)
        or a
        sbc hl,de
        jr c,ov3
        ld hl,(score)
        ld (hi),hl
ov3:    call show_score
        ld hl,at_over
        ld de,txt_over
        call gtext
        ld hl,at_again
        ld de,txt_again
        call gtext
        call flushkeys
ov4:    call vsync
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
        jr ov4

quit:   ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; cell_addr: A = x, L = y -> HL -> the grid cell
cell_addr:
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl               ; y * 32
        ld e,a
        ld d,0
        add hl,de
        ld de,grid
        add hl,de
        ret

;; draw_cell: A = x, E = y (cells), C = colour
draw_cell:
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld a,c
        ex de,hl
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ex de,hl
        ld bc,&0808
        jp box

;; food: in a free cell, a red disc
food:   ld c,GW-2
        call rand_below
        inc a
        ld (fx),a
        ld c,GH-2
        call rand_below
        inc a
        ld (fy),a
        ld l,a
        ld a,(fx)
        call cell_addr
        ld a,(hl)
        or a
        jr nz,food
        ld (hl),3
        ld a,C_GFX_DISC
        call cmd
        ld a,(fx)
        call cell_mid
        call op16
        ld a,(fy)
        call cell_mid
        call op16
        ld hl,3
        call op16
        ld hl,&1C
        jp op16
;; cell_mid: A = a cell -> HL = its middle in dots
cell_mid:
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        inc hl
        inc hl
        inc hl
        inc hl
        ret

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

intro:  db "SNAKE (machine code)",13,10,13,10
        db "Cursor keys or joystick steer.",13,10
        db "Eat the red food; each one makes you",13,10
        db "longer and faster. Do not hit a wall",13,10
        db "or yourself. Q or M: back to the menu.",13,10,13,10
        db "Press a key to start",0
at_score: dw 8,0,&FF,WALL
        db 0,1
txt_score: db 20,"SCORE 00000 HI 00000"
at_over: dw 20,80,&1C,0
        db 0,3
txt_over: db 9,"GAME OVER"
at_again: dw 32,120,&FF,0
        db 0,1
txt_again: db 24,"FIRE: again  Q: the menu"

saved_sp: dw 0
sx:     db 0
sy:     db 0
dx:     db 0
dy:     db 0
wdx:    db 0
wdy:    db 0
fx:     db 0
fy:     db 0
ate:    db 0
grow:   db 0
delay:  db 0
count:  db 0
head:   dw 0
tail:   dw 0
score:  dw 0
hi:     dw 0
grid:   ds GW*GH
ring:   ds 2048                 ; 1024 cells: x, y
prog_end:
        assert prog_end < &A000
