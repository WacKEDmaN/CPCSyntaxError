;; cube.asm - CUBEMC: three 3D wireframe shapes (a cube, a pyramid, an octahedron) spinning
;; and bouncing, in machine code. The card keeps the shapes (MODEL_DEF) and turns, projects
;; and draws them (MODEL_DRAW): every old drawing is taken away first, then all three drawn.
;;   1: on the V9990, every frame
;;   2: on the CPC screen (mode 1): into the canvas, then the double buffer (ub.inc show)
;; Load at &8000 after MEMORY &3FFF (CUBEMC.BAS does it). Q or M: back to the menu.

        org &8000
        jp start

        include "ub.inc"

NSHAPE  equ 3

start:  push ix
        push iy
        ld (saved_sp),sp
        ld hl,models            ; the three shapes, sent once
md1:    ld a,(hl)
        or a
        jr z,menu
        ld e,a                  ; this definition's length
        inc hl
        ld a,C_MODEL_DEF
        call cmd
        call opblk
        jr md1
menu:   ld a,1
        call SCR_SET_MODE
        ld hl,menu_inks
        call set_inks
        ld hl,txt_menu
        call prints
menu_key:
        call KM_WAIT_CHAR
        cp '1'
        jp z,on_v9990
        cp '2'
        jp z,on_cpc
        and &DF
        cp 'Q'
        jr z,quit
        cp 'M'
        jr nz,menu_key
quit:   ld a,1
        call SCR_SET_MODE
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret
back:   call flushkeys
        jp menu

;; ---------------------------------------------------------------- the V9990
on_v9990:
        call gfx_on
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld a,1                  ; double buffered: no tearing
        call gbuf
        xor a
        ld (target),a
        ld hl,v_area
        call setup_shapes
        call fps_reset
ov_frame:
        call frame              ; into the hidden page
        call fps_count
        jr nc,ov_flip
        ld hl,v_fps_at
        ld de,txt_fps
        call gtext
ov_flip:
        call gflip              ; shown from the next picture
ov_keys:
        call keys
        jr z,ov_frame
        call take_away
        jp back

;; ---------------------------------------------------------------- the CPC screen
on_cpc: ld a,1
        call SCR_SET_MODE
        ld hl,cpc_inks
        call set_inks
        call canvas_setup
        ld a,C_CPC_FILL         ; a clear canvas
        call cmd
        ld hl,0
        call op16
        ld hl,&4000
        call op16
        xor a
        call op
        ld a,&A9                ; CANVAS_TOUCH: both screens to be brought up to date
        call cmd
        ld a,2                  ; target 2: the canvas in mode 1
        ld (target),a
        ld hl,c_area
        call setup_shapes
        call show
        call show
        call fps_reset
oc_frame:
        call frame
        call fps_count
        jr nc,oc_show
        ld hl,c_fps_at
        ld de,txt_fps
        call ctext
oc_show:
        call show
        call keys
        jr z,oc_frame
        call take_away
        jp back

;; setup_shapes: HL -> the area (x least, x most, y least, y most) and the colours for this
;; screen; places, speeds and turns from the start table
setup_shapes:
        ld de,area
        ld bc,4+NSHAPE
        ldir
        ld hl,shape_start
        ld de,shapes
        ld bc,NSHAPE*10
        ldir
        ret

;; frame: every shape away, every shape moved and turned, every shape drawn
frame:  ld ix,shapes
        ld c,0
fr_away:
        push bc
        ld a,c
        ld b,5                  ; flags: take away only, from the page drawn
        call draw_one
        pop bc
        inc c
        ld a,c
        cp NSHAPE
        jr nz,fr_away
        ld ix,shapes
        ld c,0
fr_move:
        push bc
        ld a,(area)
        ld c,a
        ld a,(area+1)
        ld d,a
        ld a,(ix+0)
        ld b,(ix+2)
        call bounce
        ld (ix+0),a
        ld (ix+2),b
        ld a,(area+2)
        ld c,a
        ld a,(area+3)
        ld d,a
        ld a,(ix+1)
        ld b,(ix+3)
        call bounce
        ld (ix+1),a
        ld (ix+3),b
        ld a,(ix+4)             ; the turns
        add a,(ix+7)
        ld (ix+4),a
        ld a,(ix+5)
        add a,(ix+8)
        ld (ix+5),a
        ld a,(ix+6)
        add a,(ix+9)
        ld (ix+6),a
        pop bc
        push bc
        ld a,c
        ld b,0                  ; flags: draw (the old one is already away)
        call draw_one
        ld de,10
        add ix,de
        pop bc
        inc c
        ld a,c
        cp NSHAPE
        jr nz,fr_move
        ret

;; draw_one: A = shape (model id), B = flags, IX -> its state
;; state: x, y, dx, dy, ax, ay, az, dax, day, daz
draw_one:
        ld (dr_block),a         ; id
        ld a,b
        ld (dr_block+13),a      ; flags
        ld a,(target)
        ld (dr_block+1),a
        ld a,(ix+4)
        ld (dr_block+2),a
        ld a,(ix+5)
        ld (dr_block+3),a
        ld a,(ix+6)
        ld (dr_block+4),a
        ld a,(ix+0)
        ld (dr_block+5),a       ; x (0-255)
        ld a,(ix+1)
        ld (dr_block+7),a       ; y
        ld a,(dr_block)
        ld e,a
        ld d,0
        ld hl,colours
        add hl,de
        ld a,(hl)
        ld (dr_block+11),a      ; colour
        ld a,C_MODEL_DRAW
        call cmd
        ld hl,dr_block
        ld e,16
        jp opblk
;; id target ax ay az x(2) y(2) size(2) colour(2) flags bg(2)
dr_block:
        db 0,0,0,0,0
        dw 0,0,100,0
        db 0
        dw 0

;; take_away: the shapes off the screen they are on
take_away:
        ld ix,shapes
        ld c,0
ta1:    push bc
        ld a,c
        ld b,4
        call draw_one
        pop bc
        inc c
        ld a,c
        cp NSHAPE
        jr nz,ta1
        ret

;; keys: NZ when Q or M is down
keys:   ld a,K_Q
        call key
        ret nz
        ld a,K_M
        jp key

;; ---------------------------------------------------------------- data
txt_menu:
        db "CUBE (machine code)",13,10,13,10
        db "A cube, a pyramid and an octahedron,",13,10
        db "kept, turned and drawn by the card.",13,10,13,10
        db "1  on the V9990",13,10
        db "2  on the CPC screen (mode 1), double",13,10
        db "   buffered: no flicker",13,10,13,10
        db "Q or M (in a demo too): the menu",13,10,0

menu_inks: db 1,24,20,6, 26,0,2,8, 10,12,14,16, 18,22,1,24, 1
cpc_inks:  db 0,24,6,20, 26,0,2,8, 10,12,14,16, 18,22,1,24, 0

;; x least, x most, y least, y most, then a colour for each shape
v_area: db 50,206,62,166, &FC,&1C,&E3
c_area: db 50,255,52,150, 1,2,3

v_fps_at: dw 0,0,&FF,0
        db 0,1
c_fps_at: db 1
        dw 0,0
        db 3,0,0,1

;; x, y, dx, dy, ax, ay, az, dax, day, daz
shape_start:
        db 80,90, 2,1,   0,0,0,     3,2,1
        db 150,120, -1,2, 40,80,0,  1,3,2
        db 120,70, 1,-2, 0,40,90,   2,1,3

;; MODEL_DEF data: length, then id nv ne, vertices (x y z), edges (a b); 0 ends
models: db 3+8*3+12*2
        db 0,8,12
        db -40,-40,-40, 40,-40,-40, 40,40,-40, -40,40,-40
        db -40,-40,40, 40,-40,40, 40,40,40, -40,40,40
        db 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7
        db 3+5*3+8*2
        db 1,5,8
        db -45,35,-45, 45,35,-45, 45,35,45, -45,35,45, 0,-55,0
        db 0,1, 1,2, 2,3, 3,0, 0,4, 1,4, 2,4, 3,4
        db 3+6*3+12*2
        db 2,6,12
        db 55,0,0, -55,0,0, 0,55,0, 0,-55,0, 0,0,55, 0,0,-55
        db 0,2, 0,3, 0,4, 0,5, 1,2, 1,3, 1,4, 1,5, 2,4, 4,3, 3,5, 5,2
        db 0

saved_sp: dw 0
target: db 0
area:   ds 4
colours: ds NSHAPE
shapes: ds NSHAPE*10
prog_end:
        assert prog_end < &A000
