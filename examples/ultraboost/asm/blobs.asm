;; blobs.asm - 16 bouncing balls, in machine code, as the card's moving objects.
;;   1: on the V9990 over a Mandelbrot (OBJ_DRAW target 0)
;;   2: on the CPC's own screen in mode 0: drawn into the canvas (target 1), then only the
;;      changed bytes copied into the hidden screen, and the CRTC flipped in the flyback
;;      (the |CSHOW,1 double buffer, done here in machine code)
;; The frames a second are shown at the top left.
;;
;; Load at &8000 after MEMORY &3FFF (the second screen is &4000-&7FFF): BLOBS.BAS does it.

        org &8000
        jp start

        include "ub.inc"

NOBJ        equ 16

start:  push ix
        push iy
        ld (saved_sp),sp
menu:   call hide_all
        ld a,1
        call SCR_SET_MODE       ; the screen back at &C000 too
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
quit:   call hide_all
        ld a,1
        call SCR_SET_MODE
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; hide_all: every object away (put back what each hid, on its own screen)
hide_all:
        ld c,0
ha1:    push bc
        ld a,c
        ld d,255
        call objset
        pop bc
        inc c
        ld a,c
        cp NOBJ
        jr nz,ha1
        ld a,C_OBJ_DRAW
        call cmd
        xor a
        call op
        jp idle

;; ---------------------------------------------------------------- the V9990
on_v9990:
        call gfx_on
        ld a,C_FORMAT
        call cmd
        xor a
        call op
        ld hl,v_maps            ; four balls: four colour sets, the same shape
        ld c,0
ov_def: push bc
        call sprmap
        inc hl                  ; past the &FF
        pop bc
        push hl
        ld a,c
        ld (big_ball),a
        ld hl,big_ball
        push bc
        call defshapes
        pop bc
        pop hl
        inc c
        ld a,c
        cp 4
        jr nz,ov_def
        ld a,C_M_RESET          ; the background: the Mandelbrot set, made on the card
        call cmd
        ld a,C_M_DRAW
        call cmd
        xor a                   ; target 0: the V9990
        call op
        ld hl,64
        call op16
        call idle               ; BUSY until the last row
        ld a,1                  ; double buffered: no tearing
        call gbuf
        ld a,240                ; x range 0-240, y 10-196 (the top line is the text's)
        ld (max_x),a
        ld a,196
        ld (max_y),a
        xor a
        ld (shape0),a
        ld a,4
        ld (shape_count),a
        call init_objects
        call fps_reset
ov_frame:
        call move_objects
        ld a,C_OBJ_DRAW         ; into the hidden page
        call cmd
        xor a
        call op
        call fps_count
        jr nc,ov_flip
        ld hl,v_fps_at
        ld de,txt_fps
        call gtext
ov_flip:
        call gflip              ; shown from the next picture
ov_keys:
        call keys
        jp z,ov_frame
        jp back

;; ---------------------------------------------------------------- the CPC screen, mode 0
on_cpc:
        xor a
        call SCR_SET_MODE       ; screen &C000, offset 0
        ld hl,cpc_inks
        call set_inks
        call canvas_setup
        ;; the background: eight bars (inks 8-15) and a few lines (ink 7)
        ld c,0
oc_bar: push bc
        ld a,C_CPC_BOX
        call cmd
        xor a                   ; mode 0
        call op
        pop bc                  ; C = the bar (cmd and op use BC)
        push bc
        ld a,c                  ; x = 20 * bar
        add a,a
        add a,a
        ld l,a
        add a,a
        add a,a
        add a,l
        ld l,a
        ld h,0
        call op16
        ld hl,0
        call op16
        ld hl,20
        call op16
        ld hl,200
        call op16
        pop bc
        push bc
        ld a,c
        add a,8
        call op
        pop bc
        inc c
        ld a,c
        cp 8
        jr nz,oc_bar
        ld hl,cpc_lines
        ld d,6
oc_line:
        ld a,C_CPC_LINE
        call cmd
        xor a
        call op
        ld e,8
        call opblk
        ld a,7
        call op
        dec d
        jr nz,oc_line
        ld a,C_FORMAT
        call cmd
        xor a
        call op
        ld hl,c_maps            ; two balls: red and green inks
        ld c,4
oc_def: push bc
        call sprmap
        inc hl
        pop bc
        push hl
        ld a,c
        ld (small_ball),a
        ld hl,small_ball
        push bc
        call defshapes
        pop bc
        pop hl
        inc c
        ld a,c
        cp 6
        jr nz,oc_def
        ld a,&A9                ; CANVAS_TOUCH: all of it counts as changed (both screens)
        call cmd
        call show               ; the background into &4000, shown
        call show               ; and into &C000, shown
        ld a,152                ; x 0-152 (mode 0: 160 dots), y 10-186
        ld (max_x),a
        ld a,186
        ld (max_y),a
        ld a,4
        ld (shape0),a
        ld a,2
        ld (shape_count),a
        call init_objects
        call fps_reset
oc_frame:
        call move_objects
        ld a,C_OBJ_DRAW         ; target 1: the canvas, mode 0
        call cmd
        ld a,1
        call op
        call fps_count
        jr nc,oc_show
        ld hl,c_fps_at
        ld de,txt_fps
        call ctext
oc_show:
        call show               ; the changes into the hidden screen, then flip
        call keys
        jp z,oc_frame
back:   call flushkeys          ; Q or M from a demo is not an answer for the menu
        jp menu

;; ---------------------------------------------------------------- the balls
;; init_objects: random places and speeds; shapes shape0, shape0+1, ...
init_objects:
        ld ix,objs
        ld c,0
io1:    push bc
        call rand
        ld b,a
        ld a,(max_x)
        ld c,a
        ld a,b
io_x:   cp c                    ; x = random mod (max_x + 1)
        jr c,io_x1
        jr z,io_x1
        sub c
        jr io_x
io_x1:  ld (ix+0),a
        call rand
        and 127
        add a,10
        ld (ix+1),a             ; y 10-137
        call rand
        and 3
        jr nz,io_dx
        inc a
io_dx:  bit 7,l
        jr z,io_dx1
        neg
io_dx1: ld (ix+2),a             ; dx: -3..3, not 0
        call rand
        and 3
        jr nz,io_dy
        inc a
io_dy:  bit 6,l
        jr z,io_dy1
        neg
io_dy1: ld (ix+3),a
        pop bc
        push bc
        ld a,(shape_count)
        dec a
        and c
        ld b,a
        ld a,(shape0)
        add a,b
        ld (ix+4),a             ; the shape
        ld de,5
        add ix,de
        pop bc
        inc c
        ld a,c
        cp NOBJ
        jr nz,io1
        ret

;; move_objects: each ball a step, bouncing off the edges; OBJ_SET for each
move_objects:
        ld ix,objs
        ld c,0
mo1:    push bc
        ld a,(ix+0)
        ld b,(ix+2)
        ld c,0
        ld a,(max_x)
        ld d,a
        ld a,(ix+0)
        call bounce
        ld (ix+0),a
        ld (ix+2),b
        ld a,(max_y)
        ld d,a
        ld c,10
        ld a,(ix+1)
        ld b,(ix+3)
        call bounce
        ld (ix+1),a
        ld (ix+3),b
        pop bc
        push bc
        ld l,(ix+0)
        ld h,0
        ld e,(ix+1)
        ld d,(ix+4)
        ld a,c
        call objset
        ld de,5
        add ix,de
        pop bc
        inc c
        ld a,c
        cp NOBJ
        jr nz,mo1
        ret

;; keys: NZ when Q or M is down
keys:   ld a,K_Q
        call key
        ret nz
        ld a,K_M
        jp key

;; ---------------------------------------------------------------- data
txt_menu:
        db "BLOBS (machine code)",13,10,13,10
        db "16 bouncing balls: the card's moving",13,10
        db "objects, which put back what they hid.",13,10,13,10
        db "1  on the V9990, over a Mandelbrot",13,10
        db "2  on the CPC screen (mode 0), double",13,10
        db "   buffered: no flicker",13,10,13,10
        db "Q or M (in a demo too): the menu",13,10,0

;; firmware colours: inks 0-15, then the border
menu_inks: db 1,24,20,6, 26,0,2,8, 10,12,14,16, 18,22,1,24, 1
cpc_inks:  db 0,3,6,15, 9,18,21,26, 1,2,11,14, 1,2,11,14, 0

;; SPR_MAP: digit, value. V9990 colours (G3 R3 B2): red, green, blue, yellow balls
v_maps: db 1,&08, 2,&10, 3,&1C, 4,&FF, &FF
        db 1,&40, 2,&80, 3,&E0, 4,&FF, &FF
        db 1,&01, 2,&02, 3,&23, 4,&FF, &FF
        db 1,&48, 2,&94, 3,&FC, 4,&FF, &FF
;; CPC inks: red (1 2 3), green (4 5 6), white 7
c_maps: db 1,1, 2,2, 3,3, 4,7, &FF
        db 1,4, 2,5, 3,6, 4,7, &FF

;; CPC_LINE: x1 y1 x2 y2 (2 each); mode 0 is 160 x 200
cpc_lines:
        dw 0,0,159,199
        dw 159,0,0,199
        dw 0,100,159,100
        dw 80,0,80,199
        dw 0,50,159,150
        dw 0,150,159,50

;; frames a second: x(2) y(2) fg(2) bg(2) font scale / mode x(2) y(2) ink bg font scale
v_fps_at: dw 0,0,&FF,0
        db 0,1
c_fps_at: db 0
        dw 0,0
        db 7,0,0,1

big_ball:
        db 0,16,16
        db ".....111111....."
        db "...1333222111..."
        db "..133333322211.."
        db ".13333333222211."
        db ".13344433322221."
        db "1133444333222211"
        db "1233343332222221"
        db "1233333332222221"
        db "1223333322222221"
        db "1222222222222221"
        db "1122222222222211"
        db ".12222222222221."
        db ".11222222222211."
        db "..112222222211.."
        db "...1112222111..."
        db ".....111111....."
        db &FF
small_ball:
        db 4,8,14
        db "...11..."
        db "..3321.."
        db ".333221."
        db ".343322."
        db "13443221"
        db "13433221"
        db "13332221"
        db "12332221"
        db "12222221"
        db "12222221"
        db ".222222."
        db ".122221."
        db "..1221.."
        db "...11..."
        db &FF

saved_sp:   dw 0
max_x:      db 0
max_y:      db 0
shape0:     db 0
shape_count: db 4
objs:       ds NOBJ*5           ; x, y, dx, dy, shape
prog_end:
        assert prog_end < &A000
