;; fractal.asm - FRACTAL EXPLORER for SymbOS, drawn by the Ultraboost card (coprocessor 2.9 or later)
;;
;; Built by make_symbos.py: assembled at two addresses, and the words that differ make the relocation table.
;; So an address may only be used as a whole word here: never its high or low byte alone.
;;
;; The card draws the picture into its own memory in the desktop's format (FRACTAL_IMAGE) and MEM_READ
;; brings it into the window's bitmap: 16 colours when the desktop is on a V9990, else 4. When the desktop is on
;; the CPC's own screen the V9990 is free: the same picture goes there too, in 32768 colours (FRACTAL_SMOOTH).

IMG_H   equ 124
IMG_MAX equ 248*IMG_H/2         ; the bitmap: 248 x 124 in 16 colours

        org ORIGIN
code_start:
;; ---------------------------------------------------------------- the program's header (256 bytes)
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0                    ; relocations (make_symbos.py)
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Fractal Explorer"
        defs 24-16,0
        db 0
        db 0                    ; flags
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, IMG_MAX, 0        ; more memory after code, data (the bitmap), transfer
        defs 26,0
app_id: db 0,2                  ; needs SymbOS 2.0; once loaded: the program's number
        incbin "gen/icon8.bin"
        incbin "gen/icon24.bin"

;; ---------------------------------------------------------------- the start
start:  call ub_check
        jr c,start1
        call ub_unlock
        ld hl,box_nocard
        call ub_infobox
        jp ub_quit
start1: call setup
        call ub_unlock
        ld hl,window
        ld de,group
        call ub_open
        jp nc,quit
        call ub_lock
        call draw
        call ub_unlock

;; ---------------------------------------------------------------- what the user does
events: ld a,#FF
        ld (msg),a
        ld a,(pid)
        ld ixl,a
        ld ixh,-1
        ld iy,msg
        ld a,(ub_can32)
        or a
        jr nz,ev_look
        call ub_wait
        jr ev_got
ev_look:                        ; over the desktop: the window may have moved
        call moved
        ld a,(pid)
        ld ixl,a
        ld ixh,-1
        ld iy,msg
        rst #18
ev_got: ld a,ixl
        rra
        jr c,ev_msg
        rst #30
        jr events
ev_msg: call ub_focus
        ld a,(msg)
        or a                    ; the system asks the program to end
        jp z,quit
        cp 166                  ; another size
        jp z,ev_size
        cp 162
        jp nz,events
        ld a,(winid)
        ld b,a
        ld a,(msg+1)
        cp b
        jp nz,events
        ld a,(msg+2)
        cp 5                    ; the close button
        jp z,quit
        cp 6
        jr z,ev_menu
        cp 14
        jr z,ev_click
        cp 16
        jp z,ev_key
        jp events

ev_size:
        call turn
        call draw
        call ub_unlock
        jp events
ev_menu:
        ld hl,(msg+8)
        ld a,l
        or h
        jp z,events
        ld a,l
        call one_command
        jp events

;; a click in the picture: left zooms in there, right zooms out
ev_click:
        ld a,(msg+3)
        cp 7
        jp z,ev_key
        cp 8
        jp z,events
        ld hl,(msg+4)
        ld de,(msg+6)
        or a
        jr z,ec_in
        cp 2                    ; (a double click is one more click)
        jr z,ec_in
        cp 1
        jp nz,events
        call turn
        call zoom_out_at
        jr ev_done
ec_in:  call turn
        call zoom_in_at
ev_done:
        call ub_unlock
        jp events
;; the card's turn for this program (keeps HL, DE)
turn:   push hl
        push de
        call ub_lock
        ld a,(ub_mine)
        or a
        call z,ours
        pop de
        pop hl
        ret
;; the picture goes where the window is
moved:  call ub_lock
        ld hl,window
        call ub_follow
        jp ub_unlock
;; another program has used the card: what this one needs in it
ours:   ld a,1
        ld (ub_mine),a
        ld a,#67                ; SURFACE off
        call cmd
        ld hl,0
        call op16
        call op16
        ld a,(ub_free)
        or a
        ld hl,ub_vport
        ld a,#03                ; SET_VIEWPORT: HDMI's
        ld e,8
        jr z,ou_1
        call cmd
        call opblk
ou_1:   call send_colours
        ret

ev_key: ld a,(msg+4)
        ld hl,keys
ek_1:   ld b,(hl)
        inc b
        dec b
        jp z,events
        inc hl
        cp b
        jr z,ek_2
        inc hl
        jr ek_1
ek_2:   ld a,(hl)
        call one_command
        jp events
one_command:
        cp 1
        jp z,about
        cp 2
        jp z,quit
        push af
        call turn
        pop af
        call do_command
        jp ub_unlock
keys:   db "+",20, "=",20, "-",21, "r",22, "R",22, "j",15, "J",15
        db "1",10, "2",11, "3",12, "4",13, "5",14, "c",49, "C",49
        db 136,23, 137,24, 138,25, 139,26       ; (the arrows; W A S D for those whose arrows are the joystick, SymbOS's pointer)
        db "w",23, "W",23, "s",24, "S",24, "a",25, "A",25, "d",26, "D",26, 0

;; ---------------------------------------------------------------- a menu entry or a key (A)
do_command:
        cp 10
        ret c
        cp 15
        jr c,dc_type
        jp z,julia_here
        cp 20
        jr z,zoom_in
        cp 21
        jr z,zoom_out
        cp 22
        jr z,home
        cp 27
        jp c,pan
        cp 30
        ret c
        cp 34
        jr c,dc_iter
        cp 40
        ret c
        cp 43
        jr c,dc_col
        cp 49                   ; the next colours
        ret nz
        ld a,(colours)
        inc a
        cp 3
        jr c,dc_col1
        xor a
        jr dc_col1
dc_col: sub 40
dc_col1:
        ld (colours),a
        call send_colours
        jp draw
dc_iter:
        sub 30
        ld (iter_no),a
        jp draw
dc_type:
        sub 10
        ld (type),a
        ld hl,julia_k           ; (the Julia set of the menu: a good looking one)
        call send_type
        jp draw
home:   ld a,#A0                ; FRACTAL_RESET
        call cmd
        xor a
        ld (depth),a
        jp draw

zoom_in:
        call middle
zoom_in_at:                     ; HL, DE: the dot
        ld a,(depth)
        cp 40                   ; the end of what the card's numbers can tell apart
        ret z
        inc a
        ld (depth),a
        ld a,32
        jr zoom
zoom_out:
        call middle
zoom_out_at:
        ld a,(depth)
        cp -3
        ret z
        dec a
        ld (depth),a
        ld a,8
zoom:   push af
        ld a,#A1                ; FRACTAL_ZOOM x y f
        call cmd
        call op16
        ex de,hl
        call op16
        pop af
        call op
        jp draw
middle: ld hl,(img_w)
        srl h
        rr l
        ld de,(pic_h)
        srl e
        ret
;; a quarter of the picture up, down, left, right (A = 23..26)
pan:    push af
        call middle
        pop af
        sub 24
        jr c,pan_up
        jr z,pan_dn
        dec a
        ld bc,(img_w)
        srl b
        rr c
        srl c
        or a
        jr z,pan_l
        add hl,bc
        jr pan_go
pan_l:  or a
        sbc hl,bc
        jr pan_go
pan_up: srl e                   ; (a quarter of the height)
        jr pan_go
pan_dn: ld a,e                  ; (three)
        srl a
        add a,e
        ld e,a
pan_go: ld a,16
        jr zoom

;; the Julia set whose constant is the middle of this picture
julia_here:
        call get_view
        ld a,1
        ld (type),a
        ld hl,view
        call send_type
        jp draw

;; ---------------------------------------------------------------- the picture
draw:   ld a,(ub_free)
        or a
        jr z,dr_win
        ld a,#A2                ; FRACTAL_DRAW on the V9990
        call cmd
        xor a
        call op
        call iterations
        call op16
dr_win: ld a,(ub_can32)
        or a
        call nz,layout
        ld hl,UB_PACKED and #FFFF
        ld a,(ub_can32)
        or a
        ld a,UB_PACKED/65536
        jr z,dr_1
        ld hl,(ub_pagead)         ; over the desktop: straight into the overlay's page, 16 bits a dot
        ld a,(ub_pagead+2)
dr_1:   push af
        ld a,#BD                ; FRACTAL_IMAGE: the window's (last: FRACTAL_ZOOM's dots are its)
        call cmd
        call op16
        pop af
        call op
        ld hl,(img_w)
        call op16
        ld hl,(pic_h)
        call op16
        ld hl,(img_aspect)
        call op16
        call iterations
        call op16
        ld a,(ub_can32)
        or a
        ld a,(ub_fmt)
        jr z,dr_2
        ld a,3
dr_2:   call op
        call idle
        ld a,(ub_can32)
        or a
        jr z,dr_3
        ld a,(mode)
        ld (ub_mode),a
        call ub_show
        jr dr_4
dr_3:   ld hl,picture
        call ub_fetch
dr_4:   call get_view
        call make_status
        call marks
        ld b,1
        call ub_redraw
        ld a,37                 ; and the status line
        ld (msg),a
        jp ub_send_win

iterations:                     ; -> HL
        ld a,(iter_no)
        add a,a
        ld e,a
        ld d,0
        ld hl,iter_tab
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ret
iter_tab: dw 64,128,256,1024

;; the picture as large as the window is now, in a slot with lines that long
layout: ld hl,(window+16)
        ld (img_w),hl
        call ub_fit
        ld hl,mode
        cp (hl)
        jr z,la_1
        push af
        call ub_free_slot
        pop af
        call setmode
        jr c,la_1
        ld a,UB_BD16            ; no room for them: the smallest
        call setmode
        jr c,la_1
        xor a                   ; not even that (another program has it by now): as SymbOS has it, in 16 colours
        ld (ub_can32),a
        ld hl,(small_w)
        ld (img_w),hl
        ld hl,IMG_H
        ld (pic_h),hl
        ld a,129
        ld (c_back+4),a
        ld a,10
        ld (c_pic+2),a
        ld b,-1
        jp ub_redraw
la_1:   ld hl,(window+18)
        ld (pic_h),hl
        ld (place+6),hl
        ld a,(mode)             ; no wider than its lines
        ld de,256
        cp UB_BD16
        jr z,la_2
        ld d,2
        cp UB_BD16W
        jr z,la_2
        ld d,4
la_2:   ld hl,(img_w)
        or a
        sbc hl,de
        jr c,la_3
        ld (img_w),de
la_3:   ld hl,(img_w)
        ld (place+4),hl
        ld hl,place
        jp ub_overlay
;; A: ub_surface's 16 bit mode -> a slot for it, two drawings or one. Carry: it is there
setmode:
        ld (mode),a
        push af
        ld e,2
        call ub_slot_as
        pop bc
        ret c
        ld a,b
        ld e,1
        jp ub_slot_as

;; the middle and the width of the picture, 16.16 each
get_view:
        ld a,#A3
        call cmd
        call idle
        ld hl,view
        ld bc,UB_P_RES
        ld e,12
gv_1:   in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,gv_1
        ret

;; the type (HL -> Julia's constant, 2 x 16.16): its whole picture
send_type:
        ld a,#A6
        call cmd
        ld a,(type)
        call op
        ld e,8
        call opblk
        xor a
        ld (depth),a
        ret
julia_k: dw #3333,#FFFF, #27F0,#0000      ; -0.8 + 0.156 i

;; ---------------------------------------------------------------- once: the desktop's kind, the window, HDMI
setup:  call ub_desktop
        call ub_slot
        ld hl,(ub_width)
        ld bc,464               ; 512 across: a dot 1.8 as high as wide
        ld de,248
        ld a,h
        cp 2
        jr nz,su_1
        ld a,l
        cp 88                   ; 600 or more
        jr c,su_2
        ld bc,614
        jr su_2
su_1:   jr c,su_4
        ld bc,546               ; 768
        cp 3
        jr z,su_2
        ld bc,728               ; 1024
        jr su_2
su_4:
        ld bc,256               ; 320 across: square dots
        ld de,176
su_2:   ld (img_w),de
        ld (small_w),de
        ld (img_aspect),bc
        ld hl,window+8          ; the window's sizes: now, then full, least, most
        call su_size
        ld hl,window+16
        call su_size
        call su_size
        call su_size
        ld (c_back+10),de
        ld (c_pic+10),de
        ld hl,picture
        ld b,IMG_H
        call ub_bitmap
        ld hl,(img_w)
        ld (place+4),hl
        ld hl,place
        call ub_overlay
        ld a,(ub_can32)
        or a
        jr z,su_3
        ld a,(ub_keycol)           ; the window filled with the overlay's key colour, the bitmap hidden
        or 128
        ld (c_back+4),a
        ld a,19
        ld (c_pic+2),a
        ld hl,(ub_width)        ; and as large as the user likes
        ld (window+24),hl
        ld (c_back+10),hl
        ld hl,(ub_height)
        ld (window+26),hl
        ld (c_back+12),hl
        ld hl,window+1
        set 1,(hl)
        inc hl
        ld (hl),3               ; (the contents as large as the window)
su_3:   ld a,1
        ld (ub_mine),a
        ld a,(ub_free)          ; the desktop is the CPC's screen, the V9990 free
        or a
        call nz,ub_hdmi16
        call send_colours
        ld hl,julia_k
        jp send_type
su_size:
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld (hl),IMG_H
        inc hl
        ld (hl),0
        inc hl
        ret

;; the colours, the window's and HDMI's
send_colours:
        ld a,(colours)
        add a,a
        ld e,a
        ld d,0
        push de
        ld a,(ub_ncol)
        cp 16
        ld hl,pal16
        jr z,sc_1
        ld hl,pal4
sc_1:   add hl,de
        call sc_at
        ld a,#AA                ; FRACTAL_PALETTE 1 n inside, n colours
        call cmd
        ld a,1
        call op
        ld e,(hl)
        inc e                   ; (n and the inside's before them)
        inc e
        call opblk
        pop de
        ld a,(ub_free)
        ld b,a
        ld a,(ub_can32)
        or b
        ret z
        ld hl,smooth
        add hl,de
        call sc_at
        ld a,#BE                ; FRACTAL_SMOOTH n cycle colours
        call cmd
        ld a,(hl)
        add a,a
        add a,3
        ld e,a
        jp opblk
sc_at:  ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ret
;; SymbOS's colours: 1 black, 5 7 6 4 blues to cyan, 8 white, 12 0 yellows, 2 orange, 15 3 reds, 11 14 magenta,
;; 13 grey, 9 10 greens
pal16:  dw p16_a,p16_b,p16_c
p16_a:  db 12,1, 5,7,6,4,8,12,2,15,3,11,14,6
p16_b:  db 8,1, 3,15,2,12,8,12,2,15
p16_c:  db 8,1, 5,7,6,4,8,4,6,7
pal4:   dw p4_a,p4_b,p4_c       ; light yellow 0, black 1, orange 2, red 3 (or as the user set them)
p4_a:   db 4,1, 3,2,0,2
p4_b:   db 6,1, 3,3,2,2,0,0
p4_c:   db 2,1, 0,3
smooth: dw sm_a,sm_b,sm_c
macro rgb r,g,b
        dw {g}*1024+{r}*32+{b}
mend
sm_a:   db 6
        dw 40
        rgb 0,1,10
        rgb 3,12,26
        rgb 28,31,31
        rgb 31,22,2
        rgb 20,4,2
        rgb 6,0,8
sm_b:   db 5
        dw 36
        rgb 4,0,0
        rgb 24,3,0
        rgb 31,18,1
        rgb 31,31,20
        rgb 16,3,2
sm_c:   db 4
        dw 32
        rgb 0,2,9
        rgb 1,14,20
        rgb 24,31,29
        rgb 2,9,24

;; ---------------------------------------------------------------- the status line and the menus' ticks
make_status:
        ld a,(type)
        add a,a
        ld e,a
        ld d,0
        ld hl,names
        add hl,de
        call sc_at
        ld de,status
        call copy
        ld hl,t_x
        call copy
        ld hl,view
        call number
        ld hl,t_y
        call copy
        ld hl,view+4
        call number
        ld hl,t_zoom
        call copy
        ld a,(depth)
        bit 7,a
        jr nz,ms_out
        cp 16
        jr nc,ms_pow
        ld hl,1
        or a
        jr z,ms_n
        ld b,a
ms_2:   add hl,hl
        djnz ms_2
ms_n:   call decimal
        jr ms_end
ms_out: ld hl,t_half            ; zoomed out: 1/2 1/4 1/8
        neg
        ld c,1
ms_h:   sla c
        dec a
        jr nz,ms_h
        push bc
        call copy
        pop bc
        ld l,c
        ld h,0
        jr ms_n
ms_pow: push af
        ld hl,t_pow
        call copy
        pop af
        ld l,a
        ld h,0
        jr ms_n
ms_end: xor a
        ld (de),a
        ret
copy:   ld a,(hl)
        or a
        ret z
        ld (de),a
        inc hl
        inc de
        jr copy
;; HL -> 16.16: with four decimals at DE
number: ld c,(hl)
        inc hl
        ld b,(hl)               ; BC the fraction
        inc hl
        ld a,(hl)               ; A the whole part (-128 to 127 is plenty)
        inc hl
        bit 7,(hl)
        jr z,nu_pos
        ld l,a
        ld a,"-"
        ld (de),a
        inc de
        xor a                   ; the number's opposite
        sub c
        ld c,a
        ld a,0
        sbc a,b
        ld b,a
        ld a,0
        sbc a,l
nu_pos: push bc
        ld l,a
        ld h,0
        call decimal
        pop hl
        ld a,"."
        ld (de),a
        inc de
        ld b,4
nu_1:   push de                 ; the fraction x 10: the digit is what comes out at the top
        xor a
        add hl,hl
        adc a,a                 ; x 2
        ld d,h
        ld e,l
        ld c,a
        add hl,hl
        adc a,a
        add hl,hl
        adc a,a                 ; x 8
        add hl,de
        adc a,c
        pop de
        add a,"0"
        ld (de),a
        inc de
        djnz nu_1
        ret
;; HL in decimal at DE, no zeros before it
decimal:
        push hl
        ld c,0
        pop hl
        ld ix,tens
de_1:   ld a,(ix+0)
        or (ix+1)
        jr z,de_last
        push de
        ld e,(ix+0)
        ld d,(ix+1)
        ld a,"0"-1
de_2:   inc a
        or a
        sbc hl,de
        jr nc,de_2
        add hl,de
        pop de
        inc ix
        inc ix
        cp "0"
        jr nz,de_3
        inc c
        dec c
        jr z,de_1
de_3:   ld (de),a
        inc de
        ld c,1
        jr de_1
de_last:
        ld a,l
        add a,"0"
        ld (de),a
        inc de
        ret
tens:   dw 10000,1000,100,10,0

marks:  ld hl,m_type+2
        ld b,5
        ld a,(type)
        call mk
        ld hl,m_iter+2
        ld b,4
        ld a,(iter_no)
        call mk
        ld hl,m_col+2
        ld b,3
        ld a,(colours)
mk:     ld de,8                 ; entry A of B ticked
mk_1:   ld (hl),1
        or a
        jr nz,mk_2
        ld (hl),3
mk_2:   dec a
        add hl,de
        djnz mk_1
        ret

about:  ld hl,box_about
        jp ub_about

quit:   call ub_lock
        call ub_hdmi_off        ; the V9990's picture off again
        call ub_free_slot
        call ub_unlock
        jp ub_quit

        include "ubsym.inc"

place:   dw 0,0,0,IMG_H         ; the overlay: all of the window's contents
         db 0
type:    db 0
colours: db 0
iter_no: db 1
depth:   db 0
winid:   db 0
img_w:   dw 0
pic_h:   dw IMG_H
small_w: dw 0                   ; the bitmap's
mode:    db UB_BD16             ; the slot's: dots a line
img_aspect: dw 0
view:    defs 12,0
        db 0

;; ================================================================ data: texts, the bitmap (one 16K block)
data_start:
        db 0
names:  dw n_0,n_1,n_2,n_3,n_4  ; (read by the program alone)
n_0:    db "Mandelbrot",0
n_1:    db "Julia",0
n_2:    db "Burning Ship",0
n_3:    db "Tricorn",0
n_4:    db "Cubic Mandelbrot",0
t_title: db "Fractal Explorer",0
t_x:    db "  x ",0
t_y:    db "  y ",0
t_zoom: db "  zoom ",0
t_half: db "1/",0
t_pow:  db "2^",0
t_file: db "File",0
t_frac: db "Fractal",0
t_view: db "View",0
t_colr: db "Colours",0
t_about: db "About...",0
t_quit: db "Quit",0
t_jhere: db "Julia set of this middle  J",0
t_in:   db "Zoom in  +",0
t_out:  db "Zoom out  -",0
t_home: db "Whole picture  R",0
t_i0:   db "64 iterations",0
t_i1:   db "128 iterations",0
t_i2:   db "256 iterations",0
t_i3:   db "1024 iterations",0
t_c0:   db "Classic",0
t_c1:   db "Fire",0
t_c2:   db "Ice",0
t_a1:   db "Fractal Explorer for the Ultraboost",0
t_a2:   db "Click: zoom in. Right click: out.",0
t_a3:   db "Arrows: move. 1-5: type. C: colours.",0
t_n1:   db "Fractal Explorer needs an",0
t_n2:   db "Ultraboost card with coprocessor",0
t_n3:   db "version 2.9 or later.",0
status: defs 64,0
picture: defs UB_HEADER,0       ; the bitmap is the memory after it

;; ================================================================ transfer: what the desktop reads
trans_start:
        db 0
msg:    defs 14,0
window: db 1
        dw 1+4+16+32+64         ; icon, close, title, menu, status line
        db 0
        dw 23,12, 0,0, 0,0, 0,0, 0,0, 0,0
        dw icon,t_title,status,m_main,group,0,0
        defs 9+1+140,0
group:  db 2,0
        dw c_back,0,0
        db 0,0
        defs 4,0
        db 0,0
c_back: dw 0
        db 0,-1
        dw 1, 0,0,0,IMG_H,0
c_pic:  dw 1
        db 10,-1
        dw picture, 0,0,0,IMG_H,0
m_main: dw 4
        dw 5,t_file,m_file,0, 5,t_frac,m_type,0, 5,t_view,m_view,0, 5,t_colr,m_col,0
m_file: dw 3
        dw 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
m_type: dw 7
        dw 3,n_0,10,0, 1,n_1,11,0, 1,n_2,12,0, 1,n_3,13,0, 1,n_4,14,0, 8,0,0,0, 1,t_jhere,15,0
m_view: dw 5
        dw 1,t_in,20,0, 1,t_out,21,0, 1,t_home,22,0, 8,0,0,0, 5,t_iter,m_iter,0
t_iter: db "Iterations",0
m_iter: dw 4
        dw 1,t_i0,30,0, 3,t_i1,31,0, 1,t_i2,32,0, 1,t_i3,33,0
m_col:  dw 3
        dw 3,t_c0,40,0, 1,t_c1,41,0, 1,t_c2,42,0
box_about: dw t_a1,6,t_a2,6,t_a3,6
box_nocard: dw t_n1,6,t_n2,6,t_n3,6
icon:   incbin "gen/icon8.bin"
        defs 160,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
