;; solid.asm - SOLIDMC: a SOLID cube, pyramid and octahedron, lit, spinning and bouncing on
;; both screens at once, the V9990 and the CPC's own (mode 1), each double buffered.
;; DUALMC with faces: MODEL_FACES gives each model its faces (vertices clockwise on screen
;; seen from outside, a V9990 colour, a CPC ink); the card leaves out the faces turned away,
;; fills the rest farthest first and lights the V9990's by their angle.
;; The card keeps the shapes (MODEL_DEF); one MODEL_DRAW a shape (target 5: both screens)
;; turns and projects it and draws it twice: into the V9990's hidden page and into the CPC
;; canvas. A model keeps a last drawing for each V9990 page and one for the canvas.
;; A frame:
;;   every old drawing taken away (both screens), every shape moved, turned and drawn twice;
;;   show_copy: the canvas bytes changed go into the CPC's hidden screen;
;;   gflipq: the V9990 page flip queued (the card holds the next frame's drawing until the
;;   V9990 shows it, so the Z80 does not wait for it here);
;;   show_flip: the CPC's screens swapped in the frame flyback.
;; Load at &8000 after MEMORY &3FFF (SOLIDMC.BAS). Q or M: back to the menu.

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
        jr z,md_faces
        ld e,a
        inc hl
        ld a,C_MODEL_DEF
        call cmd
        call opblk
        jr md1
md_faces:
        ld hl,model_faces
faces:  ld a,(hl)               ; then the faces
        or a
        jr z,intro
        ld e,a
        inc hl
        ld a,C_MODEL_FACES
        call cmd
        call opblk
        jr faces
intro:  ld a,1
        call SCR_SET_MODE
        ld hl,menu_inks
        call set_inks
        ld hl,txt_intro
        call prints
        call KM_WAIT_CHAR
        and &DF
        cp 'Q'
        jp z,quit
        cp 'M'
        jp z,quit
        ;; the V9990: on, clear, double buffered
        call gfx_on
        ;; the CPC screen: mode 1, a clear canvas, both screens the same
        ld a,1
        call SCR_SET_MODE
        ld hl,cpc_inks
        call set_inks
        call canvas_setup       ; (its DRAW_RESET turns the V9990 double buffer off: so first)
        ld a,C_CPC_FILL
        call cmd
        ld hl,0
        call op16
        ld hl,&4000
        call op16
        xor a
        call op
        ld a,&A9                ; CANVAS_TOUCH: both screens to be brought up to date
        call cmd
        call show
        call show
        ld a,1
        call gbuf
        ld hl,shape_start
        ld de,shapes
        ld bc,NSHAPE*10
        ldir
        call fps_reset
loop:   call frame
        call fps_count
        jr nc,lp_show
        ld hl,v_fps_at
        ld de,txt_fps
        call gtext
        ld hl,c_fps_at
        ld de,txt_fps
        call ctext
lp_show:
        call show_copy          ; the CPC's hidden screen brought up to date
        call gflipq             ; the V9990's flip, queued
        call show_flip          ; the CPC's flip, in the flyback
        ld a,K_Q
        call key
        jr nz,done
        ld a,K_M
        call key
        jr z,loop
done:   ld ix,shapes            ; the shapes off both screens
        ld c,0
dn1:    push bc
        ld a,c
        ld b,4
        call draw_both
        pop bc
        inc c
        ld a,c
        cp NSHAPE
        jr nz,dn1
        call idle
        ld b,3                  ; the models wireframe again
        xor a
wire:   push bc
        push af
        ld a,C_MODEL_FACES
        call cmd
        pop af
        push af
        call op
        xor a
        call op
        call op
        pop af
        inc a
        pop bc
        djnz wire
quit:   ld a,1
        call SCR_SET_MODE
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; frame: every shape away (both screens), every shape moved, turned and drawn (both)
frame:  ld ix,shapes
        ld c,0
fr_away:
        push bc
        ld a,c
        ld b,5                  ; take away only, from the slot drawn
        call draw_both
        pop bc
        inc c
        ld a,c
        cp NSHAPE
        jr nz,fr_away
        ld ix,shapes
        ld c,0
fr_move:
        push bc
        ld c,50                 ; x 50-206 on the V9990 (82-238 on the CPC)
        ld d,206
        ld a,(ix+0)
        ld b,(ix+2)
        call bounce
        ld (ix+0),a
        ld (ix+2),b
        ld c,62                 ; y 62-148 (56-142 on the CPC, 200 high)
        ld d,148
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
        ld b,0                  ; draw (the old ones are away already)
        call draw_both
        ld de,10
        add ix,de
        pop bc
        inc c
        ld a,c
        cp NSHAPE
        jr nz,fr_move
        ret

;; draw_both: A = shape (model id), B = flags, IX -> its state (x, y, dx, dy, ax, ay, az,
;; dax, day, daz): one MODEL_DRAW, target 5: the V9990 at x,y and the canvas (mode 1) at the
;; same place (x + 32, y - 6); colour: low byte the V9990's, high byte the CPC ink
draw_both:
        ld (dr_block),a         ; id
        ld e,a
        ld d,0
        ld a,b
        ld (dr_block+13),a      ; flags
        ld a,(ix+4)
        ld (dr_block+2),a
        ld a,(ix+5)
        ld (dr_block+3),a
        ld a,(ix+6)
        ld (dr_block+4),a
        ld a,(ix+0)
        ld (dr_block+5),a       ; x
        ld a,(ix+1)
        ld (dr_block+7),a       ; y
        ld hl,v_colours
        add hl,de
        ld a,(hl)
        ld (dr_block+11),a
        ld hl,c_colours
        add hl,de
        ld a,(hl)
        ld (dr_block+12),a
        ld a,C_MODEL_DRAW
        call cmd
        ld hl,dr_block
        ld e,16
        jp opblk
;; id target ax ay az x(2) y(2) size(2) colour(2) flags bg(2)
dr_block:
        db 0,5,0,0,0
        dw 0,0,96,0
        db 0
        dw 0

;; ---------------------------------------------------------------- data
txt_intro:
        db "SOLID (machine code)",13,10,13,10
        db "A solid cube, pyramid and octahedron,",13,10
        db "lit, on the V9990 AND the CPC screen",13,10
        db "at once, each double buffered. The",13,10
        db "card leaves out the faces turned away",13,10
        db "and fills the rest.",13,10,13,10
        db "Q or M: back to the menu.",13,10,13,10
        db "Press a key to start",0

menu_inks: db 1,24,20,6, 26,0,2,8, 10,12,14,16, 18,22,1,24, 1
cpc_inks:  db 0,24,6,20, 26,0,2,8, 10,12,14,16, 18,22,1,24, 0

v_colours: db &FC,&1C,&E3
c_colours: db 1,2,3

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
;; MODEL_FACES data: length, then id nf shade, faces (a b c d V9990-colour CPC-ink;
;; d = 255: a triangle); 0 ends
model_faces:
        db 3+6*6
        db 0,6,1
        db 0,1,2,3,&FC,1, 7,6,5,4,&E0,1, 4,5,1,0,&1C,2, 3,2,6,7,&1F,2, 0,3,7,4,&E3,3, 5,6,2,1,&03,3
        db 3+5*6
        db 1,5,1
        db 0,1,2,3,&92,1, 4,1,0,255,&1C,2, 4,2,1,255,&FC,3, 4,3,2,255,&1C,2, 4,0,3,255,&FC,3
        db 3+8*6
        db 2,8,1
        db 4,2,0,255,&E3,3, 0,2,5,255,&03,2, 0,3,4,255,&03,2, 5,3,0,255,&E3,3
        db 1,2,4,255,&03,2, 5,2,1,255,&E3,3, 4,3,1,255,&E3,3, 1,3,5,255,&03,2
        db 0

saved_sp: dw 0
shapes: ds NSHAPE*10
prog_end:
        assert prog_end < &A000
