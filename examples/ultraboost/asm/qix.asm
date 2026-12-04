;; qix.asm - QIXMC: two sets of 20 bouncing lines on the CPC screen (mode 0), in machine code.
;; The card draws the lines into its canvas (CPC_LINE); each frame the oldest line of each set
;; is drawn again in ink 0 and a new one added; ub.inc's show copies the changed bytes into
;; the hidden screen and flips. The frames a second are shown at the top left.
;; Load at &8000 after MEMORY &3FFF (QIXMC.BAS). Q or M: back to the menu.

        org &8000
        jp start

        include "ub.inc"

NQ      equ 2                   ; sets of lines
NL      equ 20                  ; lines in a set

start:  push ix
        push iy
        ld (saved_sp),sp
        xor a
        call SCR_SET_MODE
        ld hl,inks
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
        ld a,&A9                ; CANVAS_TOUCH
        call cmd
        call show
        call show
        xor a
        ld (cl_mode),a          ; lines in mode 0
        ld (pos),a
        ld (filled),a
        ld (tick),a
        call fps_reset
frame:  ld ix,sets
        ld iy,hist
        ld c,0
fr_set: push bc
        ;; this set's oldest line away (once the set is full)
        ld a,(pos)
        add a,a
        add a,a                 ; 4 bytes a line
        ld e,a
        ld d,0
        push iy
        pop hl
        add hl,de               ; HL -> hist[set][pos]
        push hl
        ld a,(filled)
        or a
        jr z,fr_new
        xor a                   ; ink 0
        call cline
        ;; the ends move on, bouncing
fr_new: ld c,0
        ld d,159
        ld a,(ix+0)
        ld b,(ix+4)
        call bounce
        ld (ix+0),a
        ld (ix+4),b
        ld c,0
        ld d,199
        ld a,(ix+1)
        ld b,(ix+5)
        call bounce
        ld (ix+1),a
        ld (ix+5),b
        ld c,0
        ld d,159
        ld a,(ix+2)
        ld b,(ix+6)
        call bounce
        ld (ix+2),a
        ld (ix+6),b
        ld c,0
        ld d,199
        ld a,(ix+3)
        ld b,(ix+7)
        call bounce
        ld (ix+3),a
        ld (ix+7),b
        pop de                  ; DE -> hist[set][pos]: the new line goes there
        push ix
        pop hl
        push de
        ld bc,4
        ldir
        pop hl
        ld a,(tick)             ; the ink: the set's 7 inks in turn, one more every 4 frames
        rrca
        rrca
        and 7
        cp 7
        jr c,fr_ink
        xor a
fr_ink: inc a
        add a,(ix+8)            ; the set's first ink - 1
        call cline
        ld de,9
        add ix,de
        ld de,NL*4
        add iy,de
        pop bc
        inc c
        ld a,c
        cp NQ
        jp nz,fr_set
        ld a,(pos)              ; the next slot in every set
        inc a
        cp NL
        jr c,fr_pos
        ld a,1
        ld (filled),a
        xor a
fr_pos: ld (pos),a
        ld hl,tick
        inc (hl)
        call fps_count
        jr nc,fr_show
        ld hl,fps_at
        ld de,txt_fps
        call ctext
fr_show:
        call show
        ld a,K_Q
        call key
        jr nz,quit
        ld a,K_M
        call key
        jp z,frame
quit:   ld a,1
        call SCR_SET_MODE
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; ---------------------------------------------------------------- data
;; inks 0-15 then the border: black, reds to yellow (1-7), blues to cyan (8-14), white
inks:   db 0, 3,6,15,24,25,26,16, 1,2,11,14,20,23,10, 26, 0
;; each set: x1 y1 x2 y2, dx1 dy1 dx2 dy2, first ink - 1
sets:   db 20,30,140,170, 2,3,-3,2, 0
        db 80,190,40,10, -2,-3,3,2, 7
fps_at: db 0                    ; CTEXT: mode 0, x 0, y 0, ink 15, background 0
        dw 0,0
        db 15,0,0,1

saved_sp: dw 0
pos:    db 0
filled: db 0
tick:   db 0
hist:   ds NQ*NL*4
prog_end:
        assert prog_end < &A000
