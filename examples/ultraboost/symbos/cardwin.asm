;; cardwin.asm - CARD WINDOW for SymbOS: what the Ultraboost card draws, moving, in a window (ubsym.inc)
;;
;; Three pictures: a solid model over a sky; the sound (SCOPE), whatever program is playing it; and the colours: the
;; desktop's own 4 or 16 over the card's, mixed from them. When the desktop is the CPC's screen the V9990 is free,
;; and HDMI then has all 32768 of the card's at once, a dot each.
;; On the V9990's desktop the window shows them in the card's own colours, over the desktop (ub_overlay); O: as
;; SymbOS has them, in its 16. The window can then be any size, up to the whole desktop, and the drawing is as large;
;; from 256 x 150 on the colours are all 32768 at once, in the window.
;; The drawing goes into the card's memory (SURFACE), so this works on the CPC's desktop and on the V9990's.

PIC_W   equ 160
PIC_H   equ 100
WIDE_W  equ PIC_W*2             ; the window on the V9990's desktop: its dots are half as wide (not at 384 across)
ALL_W   equ 256                 ; the chart of all the colours: a dot each
ALL_H   equ 128

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Card Window"
        defs 24-11,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, PIC_W*PIC_H/2, 0
        defs 26,0
app_id: db 0,2
        incbin "gen/icon8.bin"
        incbin "gen/icon24.bin"

start:  call ub_check
        jr c,start1
        call ub_unlock
        ld hl,box_nocard
        call ub_infobox
        jp ub_quit
start1: call ub_desktop
        call ub_colours
        ld a,UB_BD16
        call setmode
        call nc,ubs_no
        ld a,(ub_width+1)       ; 384 across: its dots are square, so nothing twice
        cp 2
        ld a,0
        jr c,start0
        inc a
start0: ld (flat),a
        call ub_unlock
        ld hl,picture
        ld de,PIC_W
        ld b,PIC_H
        call ub_bitmap
        ld a,(ub_can32)
        or a
        jr z,start2
        ld (over),a
        ld hl,(ub_width)        ; as large as the user likes
        ld (window+24),hl
        ld (c_back+10),hl
        ld hl,(ub_height)
        ld (window+26),hl
        ld (c_back+12),hl
        ld hl,window+1
        set 1,(hl)
        inc hl
        ld (hl),3               ; (the contents as large as the window)
        ld a,(flat)
        or a
        jr z,start3
        ld hl,WIDE_W
        ld (window+8),hl
        ld (window+16),hl
        ld (window+20),hl
        ld hl,(WIDE_W-PIC_W)/2
        ld (c_pic+6),hl
start3: call controls
start2: ld hl,window
        ld de,group
        call ub_open
        jp nc,quit

;; a picture, then what the user did meanwhile
main:   call ub_lock
        ld a,(paused)
        or a
        jr nz,m_1
        ld a,(what)             ; the sound: the card draws it by itself, once told
        dec a
        jr nz,m_other
        call listen
        jr m_0
m_other: ld a,(ub_mine)
        or a
        call z,ours
        ld a,(fresh)
        or a
        call nz,view
        call page
        ld a,(what)
        or a
        jr z,m_solid
        call rainbow            ; (the colours do not move: once)
        ld a,1
        ld (paused),a
        jr m_00
m_solid:
        call solid
m_00:   ld a,(over)
        or a
        call nz,ub_show
m_0:    ld a,(over)
        or a
        jr nz,m_1
        ld hl,picture
        call ub_picture
        ld hl,window
        call ub_align
        ld b,1
        call ub_redraw
m_1:    ld a,(over)
        or a
        ld hl,window
        call nz,ub_follow
        call ub_unlock
        rst #30
m_2:    ld a,(pid)
        ld ixl,a
        ld ixh,-1
        ld iy,msg
        rst #18
        ld a,ixl
        rra
        jp nc,main
        call ub_focus
        ld a,(msg)
        or a
        jp z,quit
        cp 166                  ; another size: drawn again for it
        jr z,m_size
        cp 162
        jp nz,m_2
        ld a,(msg+2)
        cp 5
        jp z,quit
        cp 16
        jr z,m_key
        cp 14
        jr nz,m_3
        ld a,(msg+3)
        cp 7
        jp nz,m_2
m_key:  ld a,(msg+4)            ; 1 2 3: the picture, P: stop / go on
        and #DF
        cp "P"
        jp z,m_pause
        cp "O"
        jr z,m_over
        ld a,(msg+4)
        sub "1"
        cp 3
        jp nc,m_2
        call show
        jp m_2
m_3:    cp 6
        jp nz,m_2
        ld hl,(msg+8)
        ld a,l
        cp 2
        jp z,quit
        cp 1
        jp z,m_about
        cp 21
        jr z,m_over
        cp 20
        jp z,m_pause
        cp 10
        jp c,m_2
        cp 14
        jp nc,m_2
        sub 10
        call show
        jp m_2
m_size: xor a
        ld (paused),a
        inc a
        ld (fresh),a
        jp m_2
m_over: ld a,(ub_can32)         ; the card's colours, or SymbOS's
        or a
        jp z,m_2
        ld a,(over)
        xor 1
        ld (over),a
        call controls
        ld b,-1                 ; (all of the window)
        call ub_redraw
        ld a,(what)
        call show
        jp m_2
m_pause:
        ld a,(what)
        cp 2
        jp z,m_2
        ld a,(paused)
        xor 1
        ld (paused),a
        ld c,a
        ld a,1
        ld (fresh),a            ; (going on: the sound's picture is turned on again)
        ld a,(what)
        dec a
        jp nz,m_2
        or c
        jp z,m_2
        call ub_lock            ; the card's sound picture stands still
        xor a
        call scope
        call ub_unlock
        jp m_2
m_about:
        ld hl,box_about
        call ub_about
        jp m_2

quit:   call ub_lock
        xor a
        call scope
        call ub_hdmi_off
        call ub_free_slot
        ld a,#AE                ; the card as it was: drawing to the V9990 again
        call cmd
        call ub_unlock
        jp ub_quit

;; the window's contents as (over) says: filled with the key colour, or black with the bitmap
controls:
        ld a,(over)
        or a
        ld hl,1*256+128+1       ; (the menu's tick, the colour)
        ld a,10
        jr z,co_1
        ld a,(ub_keycol)
        or 128
        ld l,a
        ld h,3
        ld a,19                 ; hidden
co_1:   ld (c_pic+2),a
        ld a,l
        ld (c_back+4),a
        ld a,h
        ld (m_32),a
        ret

;; A: the picture to show
show:   ld (what),a
        ld c,a
        xor a
        ld (paused),a
        ld hl,m_what+2          ; the ticks
        ld de,8
        ld b,3
        ld a,c
sh_1:   ld (hl),1
        or a
        jr nz,sh_2
        ld (hl),3
sh_2:   dec a
        add hl,de
        djnz sh_1
        ld a,1
        ld (fresh),a
        ret
;; the card has been another program's: what this one needs in it
ours:   ld a,1
        ld (ub_mine),a
        ld (fresh),a
        ld a,#AE                ; DRAW_RESET
        call cmd
        call ub_again
        ld hl,model
        ld a,#B0                ; MODEL_DEF, MODEL_FACES
        ld e,3+8*3+12*2
        call send
        ld hl,faces
        ld a,#B2
        ld e,3+6*6
        jp send
;; the sound: its picture turned on in this window's memory and shown. After that the card draws it, 50 or 60 a second,
;; without a halt between; here it is only said again when another program has had the card (the same again changes
;; nothing), and the window followed. In SymbOS's 16 colours each picture still has to be fetched
listen: ld a,(fresh)
        or a
        jr z,li_1
        call view
        call page
        ld a,1
        call scope
        ld a,1
        ld (ub_mine),a
        ld a,(over)
        or a
        ret z
        jp ub_show
li_1:   ld a,(ub_mine)
        or a
        ret nz
        inc a
        ld (ub_mine),a
        ld a,(over)             ; the page that is shown, not the next one
        or a
        jr z,li_2
        ld hl,ub_pagead
        ld de,li_page
        ld bc,3
        ldir
        ld hl,ub_shown
        ld de,ub_pagead
        ld bc,3
        ldir
        call page
        ld hl,li_page
        ld de,ub_pagead
        ld bc,3
        ldir
        jr li_3
li_2:   call page
li_3:   ld a,1
        jp scope
;; another picture than before: HDMI's, when it is free. (The card's sound picture ends)
view:   xor a
        ld (fresh),a
        call scope
        call idle
        call ub_hdmi_off
        ld a,(over)
        or a
        call nz,layout
        ld a,(what)
        cp 2
        ret nz
        ld a,(ub_free)
        or a
        ret z
        jp all_colours
;; the card's memory to draw in, the window's size of it
page:   ld a,(over)
        or a
        jr nz,pa_2
        ld hl,PIC_W             ; (the bitmap's)
        ld (viewport+4),hl
        ld hl,PIC_H
        ld (viewport+6),hl
        ld a,UB_BD16
pa_2:   ld hl,mode
        jr z,pa_3
        ld a,(hl)
pa_3:   ld b,a                  ; (the solid needs no more than 8 bits)
        ld a,(what)
        cp 2
        ld a,b
        jr z,pa_1
        dec a
pa_1:   call ub_surface
        ld a,#03                ; SET_VIEWPORT
        ld hl,viewport
        ld e,8
        jp send

;; the drawing for the window as large as it is now. The solid and the sound are drawn with dots twice as wide, where the
;; desktop's are half as wide as high; all the colours need every dot there is
layout: ld a,(flat)
        ld b,a
        ld c,0
        ld a,(what)
        cp 2
        jr nz,la_1
        ld hl,(window+16)
        ld de,ALL_W
        or a
        sbc hl,de
        jr c,la_1
        ld a,(window+18)
        cp ALL_H+22
        jr c,la_1
        ld bc,1
la_1:   ld a,c
        ld (chart),a
        ld a,b
        ld (place+8),a
        ld hl,(window+16)
        or a
        jr z,la_2
        inc hl                  ; (an odd one: its last dot too)
        srl h
        rr l
la_2:   push hl
        call ub_fit
        ld hl,mode
        cp (hl)
        jr z,la_4
        push af                 ; other lines: another slot, or back to the smallest
        call ub_free_slot
        pop af
        call setmode
        jr c,la_4
        ld a,UB_BD16
        call setmode
        jr c,la_4
        pop hl
        xor a                   ; (even that is gone by now: as SymbOS has it)
        ld (ub_can32),a
        ld (over),a
        call controls
        ld b,-1
        jp ub_redraw
la_4:   pop hl
        ld a,(mode)             ; no longer than its lines
        cp UB_BD16
        ld de,256
        jr z,la_5
        cp UB_BD16W
        ld d,2
        jr z,la_5
        ld d,4
la_5:   or a
        sbc hl,de
        add hl,de
        jr c,la_6
        ex de,hl
la_6:   ld (viewport+4),hl
        ld hl,(window+16)
        ld (place+4),hl
        ld hl,(window+18)
        ld (viewport+6),hl
        ld (place+6),hl
        ld hl,place
        jp ub_overlay
;; A: ub_surface's 16 bit mode -> a slot for it. Carry: it is there
setmode:
        ld (mode),a
        push af
        ld e,2
        call ub_slot_as
        pop bc
        ret c
        ld a,b                  ; (1024 dots a line: one is enough, the solid flickers then)
        ld e,1
        jp ub_slot_as

;; the colours
rainbow:
        ld a,(over)
        ld hl,chart
        and (hl)
        jp nz,everyone
        ld a,#52                ; GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld hl,w_desk
        call text
        ld hl,w_card
        call text
        ld a,(ub_n)             ; the desktop's own
        ld hl,160               ; each 160 / n wide
        ld de,40
        cp 16
        jr nz,ra_1
        ld e,10
ra_1:   ld (box+4),de
        ld hl,10
        ld (box+2),hl
        ld l,18
        ld (box+6),hl
        call swatches
        ld hl,5                 ; the card's: hues, 5 x 3 dots each
        ld (box+4),hl
        ld l,3
        ld (box+6),hl
        ld l,40
        ld (box+2),hl
        ld hl,hues
        ld c,15
ra_2:   ld b,32
        call row
        push hl
        ld hl,(box+2)
        ld de,3
        add hl,de
        ld (box+2),hl
        pop hl
        dec c
        jr nz,ra_2
        ld hl,4                 ; and its 32 steps of red, green, blue
        ld (box+6),hl
        ld l,86
        ld (box+2),hl
        ld hl,32
        call ramp
        ld hl,1024
        call ramp
        ld hl,1
ramp:   ld (step),hl
        ld de,0
        ld (box),de
        ld b,32
rm_1:   push bc
        push de
        ld (box+8),de
        call onebox
        pop de
        ld hl,(step)
        add hl,de
        ex de,hl
        pop bc
        djnz rm_1
        ld hl,(box+2)
        ld de,5
        add hl,de
        ld (box+2),hl
        ret
;; the desktop's colours side by side, as box has it
swatches:
        ld a,(ub_n)
        ld b,a
        ld hl,ub_col
;; B boxes across from x 0, their colours at HL
row:    ld de,0
        ld (box),de
ro_1:   ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (box+8),de
        push bc
        push hl
        call onebox
        pop hl
        pop bc
        djnz ro_1
        ret
onebox: ld hl,box
        ld a,#50                ; GFX_FILL, then the next place across
        ld e,10
        call send
        ld hl,(box)
        ld de,(box+4)
        add hl,de
        ld (box),hl
        ret
text:   ld a,(hl)               ; the length, then GTEXT's operands
        inc hl
        ld e,a
        ld a,#92
        jp send

;; HDMI: 8 x 4 squares, one a green, each 32 blues across and 32 reds down: every colour once. Straight into
;; the V9990's memory: a dot's low byte (R low 3, B) in one half of it, the high byte (G, R high 2) in the other
all_colours:
        call ub_hdmi16
        ld hl,2*256             ; the lines: from 2, 128 of them (256 dots: 256 bytes in each half)
        ld (vline),hl
        ld c,0                  ; C: green x 4 of the row's first square, B: red
al_1:   ld b,0
al_2:   push bc
        xor a
        call vram
        ld a,b
        rrca
        rrca
        rrca
        and #E0
        ld d,a
        ld e,0                  ; 256 dots
        ld bc,UB_P_DATA
al_3:   ld a,e
        and 31
        or d
        out (c),a
        inc e
        jr nz,al_3
        pop bc
        push bc
        ld a,4                  ; (256K on)
        call vram
        ld a,b
        rrca
        rrca
        rrca
        and 3
        or c
        ld d,8
        ld bc,UB_P_DATA
al_4:   ld e,32
al_5:   out (c),a
        dec e
        jr nz,al_5
        add a,4
        dec d
        jr nz,al_4
        ld hl,(vline)
        inc h
        ld (vline),hl
        pop bc
        inc b
        ld a,b
        cp 32
        jr c,al_2
        ld a,c
        add a,32
        ld c,a
        cp 128
        jr c,al_1
        ld hl,h_card
        call text
        ld hl,h_desk
        call text
        ld hl,16
        ld a,(ub_n)
        cp 16
        jr z,al_6
        ld l,64
al_6:   ld (box+4),hl
        ld hl,168
        ld (box+2),hl
        ld l,40
        ld (box+6),hl
        jp swatches
vram:   push bc                 ; MEM_WRITE 256 bytes at the line, A: 0 or 4, the half
        push af
        call idle
        ld a,#80
        call cmd
        ld hl,(vline)
        call op16
        pop af
        call op
        ld hl,256
        call op16
        pop bc
        ret

send:   call cmd
        jp opblk

;; all of them in the window: the chart (all_colours'), every dot twice if there is the room, and the desktop's under it
everyone:
        ld a,#52                ; GFX_CLS
        call cmd
        ld hl,0
        call op16
        call idle
        ld hl,(viewport+4)
        ld de,ALL_W*2
        or a
        sbc hl,de
        ld a,2                  ; A: each dot so many times; HL: what is left at the sides
        jr nc,ev_1
        add hl,de
        ld de,ALL_W
        or a
        sbc hl,de
        ld a,1
ev_1:   ld (times),a
        srl h
        rr l
        push hl
        ld de,(ub_pagead)       ; the first line's place
        add hl,de
        ld (vline),hl
        ld a,(ub_pagead+2)
        adc a,0
        ld (vline+2),a
        ld a,(mode)             ; and a line's length: 256, 512, 1024 bytes in each half
        cp UB_BD16
        ld a,1
        jr z,ev_2
        ld a,(mode)
        sub UB_BD16W
        add a,2                 ; (4: 2, 6: 4)
ev_2:   ld (stride),a
        ld bc,0                 ; C: green x 4 of the row's first square, B: red
ev_3:   push bc
        xor a
        call ev_at
        ld a,b
        rrca
        rrca
        rrca
        and #E0
        ld d,a                  ; (red's low 3 bits)
        ld a,(times)
        ld h,a
        ld e,0
        ld bc,UB_P_DATA
ev_4:   ld a,e
        and 31
        or d
        ld l,h
ev_5:   out (c),a
        dec l
        jr nz,ev_5
        inc e
        jr nz,ev_4
        pop bc
        push bc
        ld a,4                  ; (256K on)
        call ev_at
        ld a,(times)
        ld e,a
        ld a,b
        rrca
        rrca
        rrca
        and 3
        or c
        ld h,8
        ld bc,UB_P_DATA
ev_6:   ld d,e
ev_7:   ld l,32
ev_8:   out (c),a
        dec l
        jr nz,ev_8
        dec d
        jr nz,ev_7
        add a,4
        dec h
        jr nz,ev_6
        ld hl,vline+1           ; the next line
        ld a,(stride)
        add a,(hl)
        ld (hl),a
        jr nc,ev_9
        inc hl
        inc (hl)
ev_9:   pop bc
        inc b
        ld a,b
        cp 32
        jr c,ev_3
        ld b,0
        ld a,c
        add a,32
        ld c,a
        cp 128
        jr c,ev_3
        call idle
        pop hl                  ; the chart's left: the desktop's own from there, as wide
        ld (box),hl
        ld (w_all+1),hl
        ld hl,w_all
        call text
        ld a,(ub_n)
        ld e,a
        ld hl,ALL_W             ; / 4 or 16, x times
        ld b,2
        cp 16
        jr nz,ev_10
        ld b,4
ev_10:  srl h
        rr l
        djnz ev_10
        ld a,(times)
        dec a
        jr z,ev_11
        add hl,hl
ev_11:  ld (box+4),hl
        ld hl,ALL_H+12
        ld (box+2),hl
        ld hl,(viewport+6)
        ld de,ALL_H+12
        or a
        sbc hl,de
        ld (box+6),hl
        ld a,(ub_n)
        ld b,a
        ld hl,ub_col
        jp ro_1
;; MEM_WRITE a line of the chart at vline, A: 0 or 4, the half. Keeps BC
ev_at:  push bc
        push af
        call idle
        ld a,#80
        call cmd
        ld hl,(vline)
        call op16
        pop af
        ld hl,vline+2
        add a,(hl)
        call op
        ld a,(times)
        ld h,a
        ld l,0
        call op16
        pop bc
        ret

;; A: 1 the sound drawn by the card at every picture (SCOPE 3), 0 off
scope:  ld hl,(viewport+4)
        ld (scope_ops+6),hl
        ld hl,(viewport+6)
        ld (scope_ops+8),hl
        cp 1
        ld a,0
        jr nz,sc_1
        ld a,3
sc_1:   ld (scope_ops),a
        ld a,#87
        ld hl,scope_ops
        ld e,10
        jp send

;; the sky, a floor, the model turned a little more, a line of text
solid:  ld hl,0
        ld (box),hl
        ld (box+2),hl
        ld (box+8),hl
        ld hl,(viewport+4)
        ld (box+4),hl
        ld hl,sky
        ld b,SKY_N
so_1:   push bc
        ld a,(hl)               ; where the band ends
        inc hl
        ld c,(hl)
        inc hl
        push hl
        call of_height
        ld hl,box+2
        sub (hl)
        ld (box+6),a            ; its lines
        ld a,c
        ld (box+8),a
        ld hl,box
        ld a,#50                ; GFX_FILL x y w h colour
        ld e,10
        call send
        ld hl,box+2
        ld a,(box+6)
        add a,(hl)
        ld (hl),a
        pop hl
        pop bc
        djnz so_1
        ld hl,(viewport+4)      ; the model in the middle, as large as there is room for
        srl h
        rr l
        ld (m_draw+5),hl
        ld a,h                  ; (512 across: 256)
        or a
        ld a,l
        jr z,so_2
        ld a,255
so_2:   ld d,a
        ld e,74
        call part
        ld b,a
        ld a,59
        call of_height
        cp b
        jr c,so_3
        ld a,b
so_3:   ld (m_draw+9),a
        ld a,61
        call of_height
        ld (m_draw+7),a
        ld a,(viewport+6)
        sub 12
        ld (words+2),a
        ld hl,m_ax
        ld a,(hl)
        add a,3
        ld (hl),a
        inc hl
        ld a,(hl)
        add a,5
        ld (hl),a
        ld hl,m_draw
        ld a,#B1                ; MODEL_DRAW
        ld e,16
        call send
        ld hl,words
        ld a,#92                ; GTEXT
        ld e,11+WORDS_N
        jp send
;; A: a part of the window's height, in 128ths -> A lines. D x E / 128 -> A. Keep C (part: B too)
of_height:
        ld e,a
        ld a,(viewport+6)
        ld d,a
part:   push bc
        ld hl,0
        ld b,8
        ld a,e
        ld e,d
        ld d,0
pt_1:   add hl,hl
        rlca
        jr nc,pt_2
        add hl,de
pt_2:   djnz pt_1
        add hl,hl
        ld a,h
        pop bc
        ret

        include "ubsym.inc"

what:   db 0
over:   db 0                    ; 1: the card's colours, over the desktop
place:  dw 0,0,WIDE_W,PIC_H
        db 1
flat:   db 0                    ; 1: the desktop's dots are half as wide as high
mode:   db 0                    ; the slot's: 16 bits a dot, 256, 512 or 1024 a line
chart:  db 0                    ; 1: there is room for all the colours
times:  db 0
stride: db 0
paused: db 0
li_page: defs 3,0
fresh:  db 1
winid:  db 0
viewport: dw 0,0,PIC_W,PIC_H
scope_ops: dw 0, 0,0,PIC_W,PIC_H
sky:    db 18,%00000010         ; bands: each to so many 128ths of the height, its colour
        db 36,%00100010
        db 51,%01000111
        db 67,%01101011
        db 79,%10010011
        db 90,%10110111
        db 102,%01000000
        db 128,%01100100
SKY_N   equ 8
model:  db 0,8,12
        db -70,-70,-70, 70,-70,-70, 70,70,-70, -70,70,-70
        db -70,-70,70, 70,-70,70, 70,70,70, -70,70,70
        db 0,1,1,2,2,3,3,0,4,5,5,6,6,7,7,4,0,4,1,5,2,6,3,7
faces:  db 0,6,1
        db 0,1,2,3,%00011100,1, 5,4,7,6,%11111100,2, 4,0,3,7,%11100000,3
        db 1,5,6,2,%00011111,1, 4,5,1,0,%11111111,2, 3,2,6,7,%10001100,3
m_draw: db 0,0
m_ax:   db 20,30,0
        dw 80,48,46,255
        db 0
        dw 0
words:  dw 4,88,255,#FFFF
        db 0,1,WORDS_N
        db "Drawn by the card"
WORDS_N equ 17
macro caption x,y,n
        db 11+{n}
        dw {x},{y},#7FFF,#FFFF
        db 0,1,{n}
mend
w_desk: caption 0,1,20
        db "The desktop's own:  "
w_all:  caption 0,130,31
        db "All 32768; the desktop's below "
w_card: caption 0,31,20
        db "Ultraboost's 32768: "
h_card: caption 4,136,30
        db "All 32768 Ultraboost colours  "
h_desk: caption 4,156,30
        db "The desktop's own, beside them"
box:    dw 0,0,0,0,0
step:   dw 0
vline:  dw 0
        db 0
hues:   incbin "gen/hues.bin"

data_start:
        db 0
t_title: db "Card Window",0
t_file: db "File",0
t_view: db "Show",0
t_about: db "About...",0
t_quit: db "Quit",0
t_solid: db "A solid model  1",0
t_sound: db "The sound  2",0
t_cols: db "The colours  3",0
t_32:   db "32768 colours  O",0
t_pause: db "Stop / go on  P",0
t_a1:   db "Card Window for the Ultraboost",0
t_a2:   db "The card draws, dithers and packs",0
t_a3:   db "the picture; SymbOS shows it.",0
t_n1:   db "Card Window needs an",0
t_n2:   db "Ultraboost card with coprocessor",0
t_n3:   db "version 2.9 or later.",0
picture: defs UB_HEADER,0

trans_start:
        db 0
msg:    defs 14,0
window: db 1
        dw 1+4+16+32
        db 0
        dw 59,20, PIC_W,PIC_H, 0,0, PIC_W,PIC_H, PIC_W,PIC_H, PIC_W,PIC_H
        dw icon,t_title,0,m_main,group,0,0
        defs 9+1+140,0
group:  db 2,0
        dw c_back,0,0
        db 0,0
        defs 4,0
        db 0,0
c_back: dw 0
        db 0,-1
        dw 1, 0,0,PIC_W,PIC_H,0
c_pic:  dw 1
        db 10,-1
        dw picture, 0,0,PIC_W,PIC_H,0
m_main: dw 2
        dw 5,t_file,m_file,0, 5,t_view,m_what,0
m_file: dw 3
        dw 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
m_what: dw 6
        dw 3,t_solid,10,0, 1,t_sound,11,0, 1,t_cols,12,0, 8,0,0,0
m_32:   dw 0,t_32,21,0, 1,t_pause,20,0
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
