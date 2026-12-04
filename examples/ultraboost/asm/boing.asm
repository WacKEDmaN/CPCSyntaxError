;; boing.asm - BOINGMC: a red and white ball bouncing in a room, spinning on a tilted axis.
;;   1: on the V9990 (lit, double buffered), 2: on the CPC screen (mode 1, double buffered)
;; The ball is a solid 3D model (MODEL_DEF, MODEL_FACES). Each frame the card draws it turned
;; out of sight below the picture shown (V9990 lines 600 up; the viewport opened to 1024),
;; SPR_GRAB takes it as shape 1, and moving object 1 puts it where it bounces, over the grid
;; (object 0 is its shadow). For the CPC screen the V9990 (display off) is only the place it
;; is drawn: its faces' "colours" are the CPC inks.
;; Load at &8000 after MEMORY &3FFF (BOINGMC.BAS). Q or M: back to the menu.

        org &8000
        jp start

        include "ub.inc"

C_VIEWPORT  equ &03
C_SPR_GRAB  equ &A5

start:  push ix
        push iy
        ld (saved_sp),sp
        ld a,C_MODEL_DEF        ; the ball, sent once: id 0, 50 vertices, no edges
        call cmd
        ld hl,ball_def
        ld e,3
        call opblk
        ld hl,ball_verts
        ld e,150
        call opblk
        ld a,1                  ; the AY's envelopes: 1 dying away, 2 quicker; tone 1 falling
        ld hl,env_thump
        call SOUND_AMPL_ENVELOPE
        ld a,2
        ld hl,env_tap
        call SOUND_AMPL_ENVELOPE
        ld a,1
        ld hl,ent_fall
        call SOUND_TONE_ENVELOPE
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
quit:   xor a                   ; the model a wireframe again (other programs use model 0)
        ld (fc_n),a
        call send_faces_hdr
        ld a,1
        call SCR_SET_MODE
        ld sp,(saved_sp)
        call flushkeys
        pop iy
        pop ix
        ret

;; ---------------------------------------------------------------- the V9990
on_v9990:
        ld hl,&FF1C             ; white &FF, red &1C; lit
        ld de,&0302             ; inks white 3, red 2
        ld a,1
        call send_faces
        call gfx_on
        ld a,C_GFX_CLS
        call cmd
        ld hl,&B6               ; grey (only the 212 lines shown)
        call op16
        ld hl,1024
        call view
        call clear_out          ; out of sight: 0, see-through
        xor a
        ld (screen),a
        ld hl,&37               ; purple lines
        ld (colour),hl
        ld hl,256
        ld de,160
        call room
        ld hl,disc_v            ; the shadow: a dark disc, taken as shape 2
        call shadow
        ld a,1
        call gbuf
        ld a,190
        ld (xmax),a
        ld a,140
        ld (floor),a
        ld a,-15                ; 15 x 16 / 2: up 120 lines
        ld (jump),a
        call play
        jp menu

;; ---------------------------------------------------------------- the CPC screen
on_cpc: ld hl,&0302             ; the V9990's "colours" are the CPC inks
        ld de,&0302
        xor a
        call send_faces
        call gfx_on
        ld bc,&FF64             ; R#8: the V9990's display off (it only draws out of sight)
        ld a,8
        out (c),a
        dec c
        ld a,2
        out (c),a
        ld a,1
        call SCR_SET_MODE
        ld hl,cpc_inks
        call set_inks
        call canvas_setup       ; (DRAW_RESET: the viewport the whole image)
        ld a,C_CPC_FILL
        call cmd
        ld hl,0
        call op16
        ld hl,&4000
        call op16
        xor a
        call op
        call clear_out
        ld a,2
        ld (screen),a           ; the canvas, mode 1
        ld hl,1
        ld (colour),hl
        ld hl,320
        ld de,150
        call room
        ld hl,disc_c
        call shadow
        ld a,&A9                ; CANVAS_TOUCH: both screens brought up to date
        call cmd
        call show
        call show
        ld a,236                ; (240 and up would read as below 0)
        ld (xmax),a
        ld a,130
        ld (floor),a
        ld a,-15
        ld (jump),a
        call play
        jp menu

;; play: the ball bouncing until Q or M
play:   ld a,20
        ld (bx),a
        ld a,10
        ld (by),a
        ld a,3
        ld (dx),a
        xor a
        ld (vy),a
        ld (spin),a
        ld a,6
        ld (dspin),a
        call fps_reset
pl_frame:
        ld a,(spin)             ; the ball turned, drawn out of sight, taken as shape 1
        ld (dr_block+3),a
        ld a,C_MODEL_DRAW
        call cmd
        ld hl,dr_block
        ld e,16
        call opblk
        ld a,C_SPR_GRAB
        call cmd
        ld hl,grab_ball
        ld e,8
        call opblk
        ld a,(bx)               ; the shadow (object 0), then the ball (object 1)
        add a,18
        ld l,a
        ld h,0
        ld a,(by)
        add a,4
        ld e,a
        ld d,2
        xor a
        call objset
        ld a,(bx)
        ld l,a
        ld h,0
        ld a,(by)
        ld e,a
        ld d,1
        ld a,1
        call objset
        ld a,C_OBJ_DRAW
        call cmd
        ld a,(screen)
        call op
        call fps_count
        jr nc,pl_show
        ld a,(screen)
        or a
        jr nz,pl_cfps
        ld hl,v_fps_at
        ld de,txt_fps
        call gtext
        jr pl_show
pl_cfps:
        ld hl,c_fps_at
        ld de,txt_fps
        call ctext
pl_show:
        ld a,(screen)
        or a
        jr nz,pl_cpc
        call gflip              ; the V9990's page, at its 50 a second
        jr pl_move
pl_cpc: call show               ; the CPC's screens swapped in the flyback
pl_move:
        ld a,(bx)               ; across, turning back (and spinning the other way) at a wall
        ld hl,dx
        add a,(hl)
        ld b,a
        ld a,(xmax)
        cp b
        jr c,pl_wall
        ld a,b
        cp 240
        jr c,pl_x
pl_wall:
        push hl
        ld hl,snd_wall          ; a tap on the AY
        call sound
        pop hl
        ld a,(hl)
        neg
        ld (hl),a
        ld a,(dspin)
        neg
        ld (dspin),a
        ld a,(bx)
        add a,(hl)
        ld b,a
pl_x:   ld a,b
        ld (bx),a
        ld a,(vy)               ; up and down: falling 1 a frame faster each frame
        ld b,a
        ld a,(by)
        add a,b
        ld c,a
        bit 7,b
        jr z,pl_y1              ; going down
        jr c,pl_y1              ; going up, still at 0 or more
        ld c,0
pl_y1:
        ld a,(floor)
        cp c
        jr nc,pl_y2
        ld c,a                  ; the floor: up again, with a thump
        push bc
        ld hl,snd_floor
        call sound
        pop bc
        ld a,(jump)
        ld b,a
        dec b
pl_y2:  ld a,c
        ld (by),a
        inc b
        ld a,b
        ld (vy),a
        ld a,(spin)
        ld hl,dspin
        add a,(hl)
        ld (spin),a
        ld a,K_Q
        call key
        jr nz,pl_end
        ld a,K_M
        call key
        jp z,pl_frame
pl_end: ld a,(screen)           ; nothing left on the screen it was on
        or a
        jr nz,pl_e1
        ld a,C_GFX_DBUF
        call cmd
        xor a
        call op
pl_e1:  call idle
        jp flushkeys

;; sound: HL -> a SOUND QUEUE block (the firmware's sound manager; IX kept)
sound:  push ix
        call SOUND_QUEUE
        pop ix
        ret
SOUND_QUEUE         equ &BCAA   ; HL -> channels+status, envelopes, tone, noise, volume, time
SOUND_AMPL_ENVELOPE equ &BCBC   ; A = number, HL -> sections: count, then steps, step, pause
SOUND_TONE_ENVELOPE equ &BCBF
;; channel A (and flush: a new bounce cuts the last), volume envelope 1, tone envelope 1,
;; period 500, no noise, volume 15, 30/100 s
snd_floor: db &81,1,1
        dw 500
        db 0,15
        dw 30
snd_wall: db &82,2,0
        dw 180
        db 0,12
        dw 12
env_thump: db 1, 15,-1,2       ; 15 steps of -1, 2/100 s each
env_tap:   db 1, 12,-1,1
ent_fall:  db 1, 12,6,1        ; the period up 6 a step: the pitch falls

;; send_faces: H, L = the V9990 colours of the two kinds of face, D, E = their CPC inks,
;; A = shade. The 60 faces: (round + band) odd or even
send_faces:
        ld (fc_shade),a
        ld (fc_vcol),hl
        ld (fc_ink),de
        ld a,60
        ld (fc_n),a
        call send_faces_hdr
        ld hl,ball_faces
        ld c,0                  ; the band
        ld b,0                  ; round
        ld a,60
sf_loop:
        push af
        push bc
        ld e,4
        call opblk              ; a b c d (HL moves on)
        pop bc
        push bc
        ld a,b
        add a,c
        and 1                   ; odd: the first kind
        push hl
        ld hl,fc_vcol
        ld de,fc_ink
        jr nz,sf_odd
        inc hl
        inc de
sf_odd: ld a,(hl)
        call op
        ld a,(de)
        call op
        pop hl
        pop bc
        inc b
        ld a,b
        cp 12
        jr nz,sf_next
        ld b,0
        inc c
sf_next:
        pop af
        dec a
        jr nz,sf_loop
        ret
send_faces_hdr:
        ld a,C_MODEL_FACES
        call cmd
        xor a
        call op                 ; id 0
        ld a,(fc_n)
        call op
        ld a,(fc_shade)
        jp op

;; clear_out: the place out of sight where the ball and its shadow are drawn, all 0 (both
;; pages' places: lines 560-959)
clear_out:
        ld a,C_GFX_FILL
        call cmd
        ld hl,clear_box
        ld e,10
        jp opblk
clear_box: dw 0,560,64,400,0

;; view: the V9990's viewport 0,0,256,HL
view:   push hl
        ld a,C_VIEWPORT
        call cmd
        ld hl,0
        call op16
        call op16
        ld hl,256
        call op16
        pop hl
        jp op16

;; shadow: HL -> the disc's operands (x y r colour): drawn out of sight, taken as shape 2
shadow: ld a,C_GFX_DISC
        call cmd
        ld e,8
        call opblk
        ld a,C_SPR_GRAB
        call cmd
        ld hl,grab_shadow
        ld e,8
        jp opblk

;; room: the back wall's grid (HL wide, DE the floor's line), then the floor going away
room:   ld (rw),hl
        ld (rf),de
        ld hl,0                 ; the wall: upright lines every 16
rm1:    ld (lx0),hl
        ld (lx1),hl
        ld de,0
        ld (ly0),de
        ld de,(rf)
        ld (ly1),de
        call line
        ld de,16
        add hl,de
        ld de,(rw)
        or a
        sbc hl,de
        add hl,de
        jr c,rm1
        jr z,rm1
        ld hl,0                 ; and level ones
rm2:    ld (ly0),hl
        ld (ly1),hl
        call level
        ld de,16
        add hl,de
        ld de,(rf)
        or a
        sbc hl,de
        add hl,de
        jr c,rm2
        jr z,rm2
        ld hl,0                 ; the floor: lines spreading towards the viewer
        ld de,(rw)
        srl d
        rr e
        ld (lx1),de             ; from x along the wall to 3x - w/2 at the bottom
        ld b,0
rm3:    push bc
        ld (lx0),hl
        ld de,(rf)
        ld (ly0),de
        ld de,199
        ld a,(screen)
        or a
        jr nz,rm3b
        ld de,211
rm3b:   ld (ly1),de
        push hl
        ld d,h
        ld e,l
        add hl,hl
        add hl,de               ; 3x
        ld de,(rw)
        srl d
        rr e
        or a
        sbc hl,de
        ld (lx1),hl
        call line
        pop hl
        ld de,16
        add hl,de
        pop bc
        ld de,(rw)
        or a
        sbc hl,de
        add hl,de
        jr c,rm3
        jr z,rm3
        ld hl,(rf)              ; level lines further apart nearer the viewer
        ld c,4
rm4:    ld (ly0),hl
        ld (ly1),hl
        call level
        ld e,c
        ld d,0
        add hl,de
        inc c
        inc c
        inc c
        ld de,199
        ld a,(screen)
        or a
        jr nz,rm4b
        ld de,211
rm4b:   ex de,hl
        or a
        sbc hl,de
        ex de,hl
        jr nc,rm4
        ret
;; level: a level line across the room at (ly0)
level:  push hl
        ld hl,0
        ld (lx0),hl
        ld hl,(rw)
        dec hl
        ld (lx1),hl
        pop hl
;; line: (lx0, ly0) to (lx1, ly1) in (colour), on the V9990 or the canvas (screen)
line:   push hl
        ld a,(screen)
        or a
        jr nz,ln_c
        ld a,C_GFX_LINE
        call cmd
        ld hl,lx0
        ld e,10
        call opblk
        pop hl
        ret
ln_c:   ld a,C_CPC_LINE
        call cmd
        ld a,1
        call op                 ; mode 1
        ld hl,lx0
        ld e,8
        call opblk
        ld a,(colour)
        call op
        pop hl
        ret
lx0:    dw 0
ly0:    dw 0
lx1:    dw 0
ly1:    dw 0
colour: dw 0

;; ---------------------------------------------------------------- data
txt_menu:
        db "BOING (machine code)",13,10,13,10
        db "A red and white ball, solid and",13,10
        db "spinning on a tilted axis, bouncing",13,10
        db "in a room, with its bounce on the AY.",13,10,13,10
        db "1  on the V9990 (lit)",13,10
        db "2  on the CPC screen (mode 1)",13,10,13,10
        db "Q or M (in a demo too): the menu",13,10,0
menu_inks: db 1,24,20,6, 26,0,2,8, 10,12,14,16, 18,22,1,24, 1
cpc_inks:  db 13,4,6,26, 26,0,2,8, 10,12,14,16, 18,22,1,24, 13

v_fps_at: dw 0,0,&FF,&B6
        db 0,1
c_fps_at: db 1
        dw 0,0
        db 3,0,0,1

;; MODEL_DRAW: id target ax ay az x(2) y(2) size(2) colour(2) flags bg(2): out of sight
dr_block:
        db 0,0,0,0,24
        dw 32,632,38,0
        db 1
        dw 0
grab_ball:   db 1
        dw 0,600
        db 64,64,0
grab_shadow: db 2
        dw 0,668
        db 64,64,0
disc_v: dw 32,700,30,&49
disc_c: dw 32,700,30,1

ball_def: db 0,50,0
ball_verts:
        db 0,-100,0
        db 59,-81,0
        db 51,-81,29
        db 29,-81,51
        db 0,-81,59
        db -29,-81,51
        db -51,-81,29
        db -59,-81,0
        db -51,-81,-29
        db -29,-81,-51
        db 0,-81,-59
        db 29,-81,-51
        db 51,-81,-29
        db 95,-31,0
        db 82,-31,48
        db 48,-31,82
        db 0,-31,95
        db -48,-31,82
        db -82,-31,48
        db -95,-31,0
        db -82,-31,-48
        db -48,-31,-82
        db 0,-31,-95
        db 48,-31,-82
        db 82,-31,-48
        db 95,31,0
        db 82,31,48
        db 48,31,82
        db 0,31,95
        db -48,31,82
        db -82,31,48
        db -95,31,0
        db -82,31,-48
        db -48,31,-82
        db 0,31,-95
        db 48,31,-82
        db 82,31,-48
        db 59,81,0
        db 51,81,29
        db 29,81,51
        db 0,81,59
        db -29,81,51
        db -51,81,29
        db -59,81,0
        db -51,81,-29
        db -29,81,-51
        db 0,81,-59
        db 29,81,-51
        db 51,81,-29
        db 0,100,0
ball_faces:
        db 2,1,0,255
        db 3,2,0,255
        db 4,3,0,255
        db 5,4,0,255
        db 6,5,0,255
        db 7,6,0,255
        db 8,7,0,255
        db 9,8,0,255
        db 10,9,0,255
        db 11,10,0,255
        db 12,11,0,255
        db 1,12,0,255
        db 1,2,14,13
        db 2,3,15,14
        db 3,4,16,15
        db 4,5,17,16
        db 5,6,18,17
        db 6,7,19,18
        db 7,8,20,19
        db 8,9,21,20
        db 9,10,22,21
        db 10,11,23,22
        db 11,12,24,23
        db 12,1,13,24
        db 13,14,26,25
        db 14,15,27,26
        db 15,16,28,27
        db 16,17,29,28
        db 17,18,30,29
        db 18,19,31,30
        db 19,20,32,31
        db 20,21,33,32
        db 21,22,34,33
        db 22,23,35,34
        db 23,24,36,35
        db 24,13,25,36
        db 25,26,38,37
        db 26,27,39,38
        db 27,28,40,39
        db 28,29,41,40
        db 29,30,42,41
        db 30,31,43,42
        db 31,32,44,43
        db 32,33,45,44
        db 33,34,46,45
        db 34,35,47,46
        db 35,36,48,47
        db 36,25,37,48
        db 49,37,38,255
        db 49,38,39,255
        db 49,39,40,255
        db 49,40,41,255
        db 49,41,42,255
        db 49,42,43,255
        db 49,43,44,255
        db 49,44,45,255
        db 49,45,46,255
        db 49,46,47,255
        db 49,47,48,255
        db 49,48,37,255

saved_sp: dw 0
screen: db 0
fc_n:   db 0
fc_shade: db 0
fc_vcol: dw 0
fc_ink: dw 0
rw:     dw 0
rf:     dw 0
xmax:   db 0
floor:  db 0
jump:   db 0
bx:     db 0
by:     db 0
dx:     db 0
vy:     db 0
spin:   db 0
dspin:  db 0
prog_end:
        assert prog_end < &A000
