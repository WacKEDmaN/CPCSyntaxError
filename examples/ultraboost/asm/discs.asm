;; discs.asm - DISCSMC: random discs, boxes and triangles on the V9990, as fast as the Z80 can
;; send them, with the number drawn each second at the top. Q or M: back to the menu.
;; Load at &8000 after MEMORY &3FFF (DISCSMC.BAS).

        org &8000
        jp start

        include "ub.inc"

start:  push ix
        push iy
        ld (saved_sp),sp
        call gfx_on
        ld a,C_GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld hl,vp_shapes         ; the shapes stay below the text line
        call viewport
        call ticks
        ld (last),hl
        ld hl,0
        ld (count),hl
shape:  ld c,3
        call rand_below
        or a
        jr z,sh_disc
        dec a
        jr z,sh_box
        ;; a triangle: three corners within 30 of a random dot
        call rand
        ld (cx),a
        ld c,212
        call rand_below
        ld (cy),a
        ld a,C_GFX_TRI
        call cmd
        ld b,3
tri1:   push bc
        ld a,(cx)
        call near
        call op16
        ld a,(cy)
        call near
        call op16
        pop bc
        djnz tri1
        jr sh_colour
sh_disc:
        ld a,C_GFX_DISC
        call cmd
        call rand
        ld l,a
        ld h,0
        call op16               ; x
        ld c,212
        call rand_below
        ld l,a
        call op16               ; y
        ld c,20
        call rand_below
        add a,2
        ld l,a
        call op16               ; r
        jr sh_colour
sh_box: ld a,C_GFX_FILL
        call cmd
        call rand
        ld l,a
        ld h,0
        call op16               ; x
        ld c,212
        call rand_below
        ld l,a
        call op16               ; y
        ld c,40
        call rand_below
        add a,2
        ld l,a
        call op16               ; w
        ld c,30
        call rand_below
        add a,2
        ld l,a
        call op16               ; h
sh_colour:
        call rand
        ld l,a
        ld h,0
        call op16
        ld hl,(count)
        inc hl
        ld (count),hl
        ld a,l
        and 15
        jp nz,shape
        ;; every 16 shapes: let the card catch up, the keys, and a second gone by?
        call idle
        ld a,K_Q
        call key
        jr nz,quit
        ld a,K_M
        call key
        jr nz,quit
        call ticks
        ld de,(last)
        or a
        sbc hl,de
        ld de,300
        or a
        sbc hl,de
        jp c,shape
        ld hl,(last)
        add hl,de
        ld (last),hl
        ld hl,(count)
        ld de,txt_n+1
        call num5
        ld hl,0
        ld (count),hl
        ld hl,vp_all
        call viewport
        ld hl,txt_at
        ld de,txt_n
        call gtext
        ld hl,vp_shapes
        call viewport
        jp shape
quit:   ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; viewport: HL -> x y w h (2 each): the coprocessor draws only inside it (w 0: everywhere)
viewport:
        ld a,3
        call cmd
        ld e,8
        jp opblk
vp_shapes: dw 0,10,256,202
vp_all: dw 0,0,0,0

;; near: A = a centre -> HL = A + random -30..30 (as a signed 16-bit number)
near:   ld l,a
        ld h,0
        ld c,61
        call rand_below
        ld e,a
        ld d,0
        add hl,de
        ld de,-30
        add hl,de
        ret

txt_at: dw 0,0,&FF,0            ; GTEXT: x y fg bg, font, size
        db 0,1
txt_n:  db 22,"00000 shapes a second "

saved_sp: dw 0
last:   dw 0
count:  dw 0
cx:     db 0
cy:     db 0
prog_end:
        assert prog_end < &A000
