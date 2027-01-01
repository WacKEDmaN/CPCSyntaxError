;; ubview.asm - ULTRABOOST PICTURES for SymbOS: JPEG, PNG, GIF (moving ones too) and BMP in a window, in 32768 colours
;;
;; The file goes to the card as it is; the card decodes it and draws the part that is wanted at the size that is wanted
;; (PICTURE_*, coprocessor 2.11, ubpic.inc). It is seen from the top as it comes. This program has the window, the keys, the
;; folder's other pictures and the pictures' place: larger, smaller, moved with the mouse or the arrows, behind the desktop.
;; On a desktop that is not the card's V9990 the picture is the whole of HDMI, and the window has its name and size.
;; The picture can be named after the program's name: ubview.exe holiday.jpg

UB_NEED equ #020B
BAR     equ 11                  ; the line under the picture
ZOOMS   equ 9
SLIDE_T equ 800                 ; 1/100 s a picture stays in a slide show

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Ultraboost Pictures"
        defs 24-19,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, 8192, 0           ; more memory after the data: PIC_BUF
        defs 26,0
app_id: db 0,2
        incbin "gen/pict8.bin"
        incbin "gen/pict24.bin"

start:  ld hl,data_start-1      ; the command line is straight after the code: the program's path, a space, a picture's name
        inc hl
        ld de,path
        ld b,250
st_1:   ld a,(hl)
        cp 33
        jr c,st_2
        ld (de),a
        inc hl
        inc de
        djnz st_1
st_2:   push hl
        push af
        xor a
        ld (de),a
        call folder             ; DE: after the program's folder in path
        push de                 ; kept: UBDESK.EXE is in it
        ld hl,path
        ex de,hl
        or a
        sbc hl,de
        ld b,h
        ld c,l
        ld hl,path
        ld de,runpath
        ld a,b
        or c
        jr z,st_r
        ldir
st_r:   ld hl,s_desk
        call copy
        ld (deskarg),de
        pop de
        pop af
        pop hl
        cp 32
        jr nz,st_go
st_sp:  inc hl
        ld a,(hl)
        cp 32
        jr z,st_sp
        or a
        jr z,st_go
        ld a,1
        ld (named),a
        inc hl                  ; a whole path (with a drive), or one beside the program?
        ld a,(hl)
        dec hl
        cp ":"
        jr z,st_abs
        ld a,(hl)
        cp 92                   ; a backslash
        jr nz,st_arg
st_abs: ld de,path
st_arg: ld b,120
st_a1:  ld a,(hl)
        cp 32
        jr c,st_a2
        ld (de),a
        inc hl
        inc de
        djnz st_a1
st_a2:  xor a
        ld (de),a
st_go:  ld hl,buffer
        ld (bufat),hl
        call ub_check
        jr c,st_3
        call ub_unlock
        ld hl,box_none
        call ub_infobox
        jp ub_quit
st_3:   call setup
        call ub_unlock
        call sizes
        ld hl,window
        ld de,group
        call ub_open
        jp nc,quit
        call resize
        ld a,(named)
        or a
        jr nz,st_4
        ld (path),a
        call open               ; (none named: the file window at once)
        jr events
st_4:   call load

;; ---------------------------------------------------------------- round and round: the user, the card, the file
events: call ub_lock
        ld hl,window
        call ub_follow
        call ub_unlock
        ld a,(pid)
        ld ixl,a
        ld ixh,-1
        ld iy,msg
        rst #18
        ld a,ixl
        rra
        jr c,ev_msg
        ld a,(held)
        or a
        call nz,drag
        call clock
        ld de,(when)
        or a
        sbc hl,de
        ld de,4                 ; the card is asked 25 times a second at most: the other programs' time
        sbc hl,de
        jr c,ev_idle
        call work               ; carry: something was sent, so there may be more to do at once
        jr c,ev_idle
        call clock
        ld (when),hl
ev_idle: rst #30
        jr events
clock:  ld hl,#8109             ; SymbOS's clock, 100 a second -> HL
        rst #28
        push ix
        pop hl
        ret
ev_msg: call ub_focus
        ld a,(msg)
        or a                    ; the system asks the program to end
        jp z,quit
        cp 166                  ; another size
        jr z,ev_size
        cp 159                  ; SymbOS's file window
        jp z,chosen
        cp SERV_WALL+8          ; UBDESK's answer: the picture is there
        jp z,answered
        cp 162
        jr nz,events
        ld a,(winid)
        ld b,a
        ld a,(msg+1)
        cp b
        jr nz,events
        ld a,(msg+2)
        cp 5                    ; the close button
        jp z,quit
        cp 6
        jr z,ev_menu
        cp 14
        jp z,ev_click
        cp 16
        jp nz,events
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
        jr ev_do
ev_size:
        call resize
        jp events
ev_menu:
        ld hl,(msg+8)
        ld a,l
        or h
        jp z,events
        ld a,l
ev_do:  ld hl,events
        push hl
        ld hl,jobs              ; its number -> what does it
        dec a
        add a,a
        ld e,a
        ld d,0
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        jp (hl)
keys:   db "o",3, "O",3, "n",4, "N",4, " ",13, "p",5, "P",5, "w",6, "W",6, "f",7, "F",7, "1",8, "+",9, "=",9, "-",10, "s",11, "S",11, "r",12, "R",12
        db 136,14, 137,15, 138,16, 139,17, 0      ; (up, down, left, right)
jobs:   dw about, quit, open, next, before, wall, fit, one, larger, smaller, slides, again, space, up, down, left, right

;; a click in the picture: held, it moves with the mouse; twice, larger there; the right button: all of it
ev_click:
        ld a,(msg+3)
        cp 7
        jp z,ev_key
        cp 1
        ld b,a
        ld a,7
        jr z,ev_do
        ld a,b
        cp 2
        ld a,9
        jr z,ev_do
        ld a,b
        or a
        jp nz,events
        rst #20
        dw #813C                ; where the mouse is: DE HL
        ld (held_x),de
        ld (held_y),hl
        ld hl,(midx)
        ld (held_mx),hl
        ld hl,(midy)
        ld (held_my),hl
        ld a,1
        ld (held),a
        jp events
drag:   rst #20
        dw #813F
        and 1
        ld (held),a
        ret z
        rst #20
        dw #813C
        push hl
        ld hl,(held_x)          ; dots to the left are dots of the picture to the right
        or a
        sbc hl,de
        call to_pic
        ld de,(held_mx)
        add hl,de
        ex de,hl
        pop bc
        ld hl,(held_y)
        or a
        sbc hl,bc
        push de
        call to_picy
        ld de,(held_my)
        add hl,de
        pop de
        ld bc,(midy)            ; moved?
        push hl
        or a
        sbc hl,bc
        pop hl
        jr nz,dr_1
        ld bc,(midx)
        ex de,hl
        push hl
        or a
        sbc hl,bc
        pop hl
        ex de,hl
        ret z
dr_1:   ld (midy),hl
        ld (midx),de
        jp changed
;; HL dots of the desktop, across or (to_picy) down, + or - -> dots of the picture
to_picy: bit 7,h
        jr z,ty_1
        call negate
        call ty_1
        jr negate
ty_1:   ex de,hl
        ld bc,(aspect)
        call mul256
        jr tx_1
to_pic: bit 7,h
        jr z,tx_1
        call negate
        call tx_1
negate: ex de,hl
        ld hl,0
        or a
        sbc hl,de
        ret
tx_1:   ex de,hl
        ld bc,1024
        call mul
        ld bc,(scale)
        jp div

;; ---------------------------------------------------------------- what the user can do
about:  ld hl,box_about
        jp ub_about
fit:    xor a
        jr zo_1
one:    ld a,ZOOMS              ; (a dot of the file on a dot of the desktop)
zo_1:   ld (zoom),a
        jr changed
larger: ld a,(zoom)
        inc a
        cp ZOOMS
        ret nc
        jr zo_1
smaller: ld a,(zoom)
        cp ZOOMS
        jr z,fit
        or a
        ret z
        dec a
        jr zo_1
left:   ld hl,(pd_from+4)       ; an eighth of what is seen
        call eighth
        call negate
        jr rt_1
right:  ld hl,(pd_from+4)
        call eighth
rt_1:   ld de,(midx)
        add hl,de
        ld (midx),hl
        jr changed
up:     ld hl,(pd_from+6)
        call eighth
        call negate
        jr dn_1
down:   ld hl,(pd_from+6)
        call eighth
dn_1:   ld de,(midy)
        add hl,de
        ld (midy),hl
changed: ld a,1
        ld (dirty),a
        ret
eighth: ld b,3
ei_1:   srl h
        rr l
        djnz ei_1
        inc hl
        ret
slides: ld a,(show)
        xor 1
        ld (show),a
        add a,a                 ; the menu's tick
        inc a
        ld (m_slide),a
        call clock
        ld (since),hl
        ret
space:  ld a,(pst+1)            ; a moving one: stops, goes on; another: the next picture
        and 63
        cp 5
        jp nz,next
        ld a,(pst+1)
        and 64
        ld a,2
        jr z,sp_1
        dec a
sp_1:   jp pic_ctrl
again:  ld a,(path)
        or a
        jp nz,load
        ret
;; SymbOS's own file window
open:   ld hl,mask              ; (it fills in path)
        ld (msg+8),hl
        ld a,31
        ld (msg),a
        ld a,(app_bank)
        ld (msg+6),a
        ld a,8
        ld (msg+7),a
        ld hl,200
        ld (msg+10),hl
        ld hl,8000
        ld (msg+12),hl
        jp ub_system
chosen: ld a,(msg+1)
        inc a
        jr nz,ch_1
        ld a,(msg+2)            ; it is open: in front of this window until it is closed
        ld (window+51),a
        jp events
ch_1:   dec a
        call z,load
        jp events
quit:   call pic_close
        ld a,(pnum)
        or a
        ld a,0
        call nz,pic_ctrl
        call ub_lock
        call ub_hdmi_off
        call ub_free_slot
        call ub_unlock
        jp ub_quit

;; the picture behind the desktop: Ultraboost Desktop does it. Is it there already?
wall:   ld a,(path)
        or a
        ret z
        ld a,(ub_can32)
        or a
        ld hl,s_v9990
        jp z,say
        call serv_find
        jr nc,wa_run
        ld hl,path              ; it runs: told which picture. Its answer comes when it is there (answered)
        ld (msg+1),hl
        ld a,(app_bank)
        ld (msg+3),a
        ld a,SERV_WALL
        ld (msg),a
        call svc_send
        ld hl,s_wall
        jr c,wa_say
        ld hl,s_nowall
        jr wa_say
wa_run: ld hl,path              ; no: started with its name, without a window
        ld de,(deskarg)
        call copy
        ld hl,runpath
        call serv_start
        ld hl,s_wall
        jr c,wa_say
        ld hl,s_nodesk
wa_say: jp say
answered:
        ld a,(msg+1)
        or a
        ld hl,s_iswall
        jr z,an_1
        ld hl,s_nowall
an_1:   call say
        jp events

;; ---------------------------------------------------------------- the folder's other pictures
next:   ld a,1
        jr nx_1
before: xor a
nx_1:   ld (onward),a
        ld a,(path)
        or a
        ret z
        ld a,(handle)           ; (not while this one is still coming: its file would have to be read on)
        cp 255
        call nz,pic_close
        ld de,path
nx_e:   ld a,(de)
        inc de
        or a
        jr nz,nx_e
        dec de
        call folder
        ld (namat),de
        ex de,hl                ; its name aside, a mask in its place
        ld de,name
        call copy
        ld hl,(namat)
        ld (hl),"*"
        inc hl
        ld (hl),"."
        inc hl
        ld (hl),"*"
        inc hl
        ld (hl),0
        xor a
        ld (skip),a
        ld (skip+1),a
        ld (first),a
        ld (passed),a
        ld hl,last
        ld (hl),a
nx_2:   ld hl,(skip)            ; Directory_Input: a buffer full of names at a time
        ld (fy),hl
        ld a,8+16
        ld (fx),a
        ld a,38
        ld hl,(bufat)
        ld (dirto),hl
        ld hl,path
        ld bc,4096
        call file
        jr c,nx_all
        ld bc,(msg+8)
        ld a,b
        or c
        jr z,nx_all
        ld hl,(skip)
        add hl,bc
        ld (skip),hl
        ld hl,(bufat)
nx_3:   push bc
        ld de,9
        add hl,de
        push hl
        call is_pic
        pop hl
        jr nc,nx_6
        push hl
        ld de,name              ; the one that is shown?
        call same
        pop hl
        jr nz,nx_4
        ld a,1
        ld (passed),a
        jr nx_6
nx_4:   ld a,(first)            ; the very first
        or a
        jr nz,nx_5
        push hl
        ld de,first
        call copy
        pop hl
nx_5:   ld a,(onward)
        or a
        ld a,(passed)
        jr z,nx_b
        or a                    ; onward: the first after it
        jr z,nx_6
        pop bc
        jr nx_this
nx_b:   or a                    ; back: the last before it; none before: the last of all
        jr z,nx_b1
        ld a,(last)
        or a
        jr z,nx_b1
        ld hl,last
        pop bc
        jr nx_this
nx_b1:  push hl
        ld de,last
        call copy
        pop hl
nx_6:   xor a                   ; the next name
nx_7:   cp (hl)
        inc hl
        jr nz,nx_7
        pop bc
        dec bc
        ld a,b
        or c
        jp nz,nx_3
        jp nx_2
nx_all: ld hl,first             ; round to the other end
        ld a,(onward)
        or a
        jr nz,nx_9
        ld hl,last
nx_9:   ld a,(hl)
        or a
        jr nz,nx_this
        ld hl,name              ; (the only one)
        call nx_put
        ld hl,s_only
        jp say
nx_this: call nx_put
        jp load
nx_put: ld de,(namat)
        jp copy
;; DE the end of a path -> DE where its last name begins
folder: push hl
        ld hl,path
fd_1:   push hl                 ; (at its beginning?)
        or a
        sbc hl,de
        pop hl
        jr nc,fd_3
        dec de
        ld a,(de)
        cp 92                   ; a backslash
        jr z,fd_2
        cp "/"
        jr z,fd_2
        cp ":"
        jr nz,fd_1
fd_2:   inc de
fd_3:   pop hl
        ret
;; HL a name: carry if it ends as a picture's does
is_pic: ld de,0
ip_1:   ld a,(hl)
        inc hl
        or a
        jr z,ip_2
        cp "."
        jr nz,ip_1
        ld d,h
        ld e,l
        jr ip_1
ip_2:   ld a,d
        or e
        ret z
        ld hl,kinds
ip_3:   ld a,(hl)
        or a
        ret z
        push de
        ld b,3
        ld c,0
ip_4:   ld a,(de)
        call upper
        cp (hl)
        jr z,ip_5
        inc c
ip_5:   inc hl
        or a                    ; (a shorter one)
        jr z,ip_6
        inc de
ip_6:   djnz ip_4
        pop de
        ld a,c
        or a
        jr nz,ip_3
        scf
        ret
kinds:  db "JPGJPEPNGGIFBMPJFI",0
upper:  cp "a"
        ret c
        cp "z"+1
        ret nc
        sub 32
        ret
;; HL and DE the same name? (zero flag)
same:   ld a,(hl)
        call upper
        ld c,a
        ld a,(de)
        call upper
        cp c
        ret nz
        inc hl
        inc de
        or a
        jr nz,same
        ret
copy:   ld a,(hl)
        ld (de),a
        or a
        ret z
        inc hl
        inc de
        jr copy

;; ---------------------------------------------------------------- a picture
load:   xor a
        ld (busy),a
        ld (zoom),a
        ld (dirty),a
        ld (sized),a
        ld (failed),a
        ld hl,s_load
        call say
        call clock
        ld (since),hl
        ld hl,path
        call pic_load
        call title              ; (whatever became of it: which it is)
        ld a,(pnum)
        or a
        ret nz
        ld a,1
        ld (failed),a
        ld hl,s_none
        jp say
title:  ld de,path
ti_1:   ld a,(de)
        inc de
        or a
        jr nz,ti_1
        dec de
        call folder
        ex de,hl
        ld de,t_name
        ld b,30
ti_2:   ld a,(hl)
        ld (de),a
        inc hl
        inc de
        or a
        jr z,ti_3
        djnz ti_2
        xor a
        ld (de),a
ti_3:   ld a,36
        ld (msg),a
        jp ub_send_win

;; What there is to do: carry if a piece of the file was sent
work:   ld a,(pnum)
        or a
        jr nz,wo_1
        ld a,(dirty)            ; gone (a film, another picture): got again when it is wanted
        or a
        ret z
        ld a,(failed)
        ld b,a
        ld a,(path)
        or a
        ret z
        ld a,b
        or a
        ret nz
        ld hl,(midx)            ; (seen as it was)
        push hl
        ld hl,(midy)
        push hl
        ld a,(zoom)
        push af
        call load
        pop af
        ld (zoom),a
        pop hl
        ld (midy),hl
        pop hl
        ld (midx),hl
        ld a,1
        ld (sized),a
        ld (dirty),a
        or a
        ret
wo_1:   call pic_feed
        push af
        ld a,(pnum)
        or a
        jr nz,wo_3
        ld (busy),a
        jp wo_out
wo_3:   ld a,(pst+1)
        and 63
        cp 6
        jp z,wo_bad
        cp 2
        jp c,wo_out
        call told
        ld a,(pst+1)            ; (a slide's time begins when all of it is there)
        and 63
        cp 2
        jr nz,wo_7
        call clock
        ld (since),hl
wo_7:   ld a,(sized)            ; its size is known now: its middle
        or a
        jr nz,wo_2
        inc a
        ld (sized),a
        ld hl,(pst+8)
        srl h
        rr l
        ld (midx),hl
        ld hl,(pst+10)
        srl h
        rr l
        ld (midy),hl
        ld a,1
        ld (dirty),a
wo_2:   ld a,(busy)
        or a
        jr z,wo_4
        ld a,(pst+1)            ; the drawing is done: shown
        rla
        jp c,wo_out
        xor a
        ld (busy),a
        call shown
wo_4:   ld a,(dirty)
        or a
        jr nz,wo_5
        ld a,(pst+13)           ; more of it, or the next of a moving one?
        ld hl,moved
        cp (hl)
        jr z,wo_6
        ld a,(pst+1)
        and 63
        cp 2
        jr nz,wo_5
        call clock              ; while it comes three times a second
        ld de,(drawn)
        or a
        sbc hl,de
        ld de,33
        sbc hl,de
        jp c,wo_out
wo_5:   call draw
        jp wo_out
wo_6:   call slide
wo_out: pop af
        ret
wo_bad: ld a,1
        ld (failed),a
        xor a
        ld (pnum),a
        ld hl,s_why             ; what the card says: 1 to 4
        ld a,(pst+15)
        dec a
        and 3
        add a,a
        ld e,a
        ld d,0
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        call say
        call slide_now          ; (a slide show goes on over it)
        jp wo_out
slide:  ld a,(pst+1)
        and 63
        cp 3
        ret c
slide_now:
        ld a,(show)
        or a
        ret z
        call clock
        push hl
        ld de,(since)
        or a
        sbc hl,de
        ld de,SLIDE_T
        sbc hl,de
        pop hl
        ret c
        ld (since),hl
        jp next

;; what is seen: of the picture (pst+8 x pst+10 dots as the card keeps it) the part round midx, midy, at the size (zoom)
view:   ld hl,(cw)              ; all of it in the window: dots of the desktop for one of the picture, x 1024
        ld de,1024
        ld b,h
        ld c,l
        call mul
        ld bc,(pst+8)
        call div
        push hl
        ld de,(high)
        ld bc,(aspect)
        call mul256
        ld (highq),hl             ; (the window's height in dots as wide)
        ex de,hl
        ld bc,1024
        call mul
        ld bc,(pst+10)
        call div
        pop de
        push hl
        or a
        sbc hl,de
        pop hl
        jr c,vi_1
        ex de,hl
vi_1:   ld de,4096              ; (a small one four times its size at the most)
        push hl
        or a
        sbc hl,de
        pop hl
        jr c,vi_2
        ex de,hl
vi_2:   ld a,(zoom)
        cp ZOOMS
        jr z,vi_one
        ld e,a                  ; x its step's sixteenths
        ld d,0
        push hl
        ld hl,steps
        add hl,de
        ld c,(hl)
        ld b,0
        inc bc
        pop de
        call mul
        ld bc,16
        call div
        jr vi_3
vi_one: ld de,(pst+4)           ; one of the file's dots for each
        ld bc,1024
        call mul
        ld bc,(pst+8)
        call div
vi_3:   ld a,h
        cp 128
        jr c,vi_4
        ld hl,32767
vi_4:   ld a,h
        or l
        jr nz,vi_5
        inc hl
vi_5:   ld (scale),hl
        ; across: so many dots of the picture, or all of them
        ld de,(pst+8)
        ld b,h
        ld c,l
        call mul1024            ; dw
        ld de,(cw)
        call part               ; HL dw, zero flag: there is more of it than the window's
        ld (pd_to+4),hl
        ld hl,(cw)
        ld de,(pst+8)
        ld bc,midx
        call place
        ld (pd_from),hl
        ld (pd_from+4),de
        ; down
        ld de,(pst+10)
        ld bc,(scale)
        call mul                ; x scale / 1024 x 256 / aspect
        srl e
        rr h
        rr l
        srl e
        rr h
        rr l
        ld bc,(aspect)
        call div
        ld de,(high)
        call part
        ld (pd_to+6),hl
        ld hl,(highq)
        ld de,(pst+10)
        ld bc,midy
        call place
        ld (pd_from+2),hl
        ld (pd_from+6),de
        ; in the middle
        ld hl,(cw)
        ld de,(pd_to+4)
        or a
        sbc hl,de
        srl h
        rr l
        ld (pd_to),hl
        ld hl,(high)
        ld de,(pd_to+6)
        or a
        sbc hl,de
        srl h
        rr l
        ld (pd_to+2),hl
        ret
;; HL dots wanted, DE there is room for -> HL as many as there will be (1 at least), more: 1 if not all fit
part:   xor a
        ld (more),a
        ld a,h
        or l
        jr nz,pa_1
        inc hl
pa_1:   push hl
        or a
        sbc hl,de
        pop hl
        ret c
        ret z
        ex de,hl
        ld a,1
        ld (more),a
        ret
;; HL room in dots, DE dots of the picture, BC where its middle is kept -> HL the first that is seen, DE how many
place:  ld (kept),bc
        ld (seen),de
        push de
        ld a,(more)
        or a
        jr z,pc_1
        ex de,hl                ; room x 1024 / scale of them
        ld bc,1024
        call mul
        ld bc,(scale)
        call div
        ld a,h
        or l
        jr nz,pc_0
        inc hl
pc_0:   pop de                  ; (never more than there are)
        push de
        or a
        sbc hl,de
        jr nc,pc_1
        add hl,de
        ld (seen),hl
pc_1:   pop hl                  ; the first can be 0 to this
        ld de,(seen)
        or a
        sbc hl,de
        ld b,h
        ld c,l
        ld hl,(kept)
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        srl d
        rr e
        or a
        sbc hl,de
        jp p,pc_2
        ld hl,0
pc_2:   push hl
        or a
        sbc hl,bc
        pop hl
        jr c,pc_3
        ld h,b
        ld l,c
pc_3:   push hl
        add hl,de               ; and the middle is where that puts it
        ex de,hl
        ld hl,(kept)
        ld (hl),e
        inc hl
        ld (hl),d
        pop hl
        ld de,(seen)
        ret
steps:  db 15,23,31,47,63,95,127,191,255        ; (one less: 1, 1 1/2, 2, 3 ... 16 times)

;; the drawing begins
draw:   ld a,(mode)
        or a
        ret z                   ; (no room for one)
        call view
        xor a
        ld (dirty),a
        ld a,(pst+13)
        ld (moved),a
        call clock
        ld (drawn),hl
        ld hl,(cw)
        ld (pd_w),hl
        ld hl,(high)
        ld (pd_w+2),hl
        ld a,(mode)
        ld (pdraw),a
        ld a,(over+8)           ; each dot of the drawing twice: half as many
        rra
        jr nc,dw_1
        ld hl,pd_w+1
        srl (hl)
        dec hl
        rr (hl)
        ld hl,pd_to+1
        srl (hl)
        dec hl
        rr (hl)
        ld hl,pd_to+5
        srl (hl)
        dec hl
        rr (hl)
        ld a,(hl)
        inc hl
        or (hl)
        jr nz,dw_1
        dec hl
        inc (hl)
dw_1:   call ub_lock
        ld a,(ub_can32)
        or a
        jr z,dw_2
        ld hl,(ub_pagead)
        ld (pd_at),hl
        ld a,(ub_pagead+2)
        ld (pd_at+2),a
dw_2:   call pic_draw
        call ub_unlock
        ld a,1
        ld (busy),a
        ret
;; and is there
shown:  ld a,(ub_can32)
        or a
        ret z
        call ub_lock
        ld a,(mode)
        ld (ub_mode),a
        ld hl,over
        call ub_overlay
        ld hl,window            ; (where the window is now, without the page before)
        call ub_follow
        call ub_show
        call ub_unlock
        ld a,(veil)
        or a
        ret z
        xor a
        ld (veil),a
        ld a,(ub_keycol)
        or 128
        ld (c_pic+4),a
        ld b,0
        jp ub_redraw

;; ---------------------------------------------------------------- the window's parts
;; (before it opens too: SymbOS fills a part without a size over all of the V9990's memory)
sizes:  ld hl,(window+16)       ; its contents
        ld (c_pic+10),hl
        ld (c_bar+10),hl
        ld de,-4
        add hl,de
        ld (c_text+10),hl
        ld hl,(window+18)
        ld de,BAR
        or a
        sbc hl,de
        ld (c_pic+12),hl
        ld (c_bar+8),hl
        inc hl
        inc hl
        ld (c_text+8),hl
        ret
resize: call sizes
        ld a,128+1              ; black until the picture is there at that size
        ld (c_pic+4),a
        ld a,1
        ld (veil),a
        xor a
        ld (busy),a
        ld a,(ub_can32)
        or a
        jr z,rz_out             ; (HDMI's picture stays as it is)
        ld hl,(window+16)
        ld a,l
        and #FC
        ld l,a
        ld (cw),hl
        ld (over+4),hl
        ld hl,(c_pic+12)
        ld (high),hl
        ld (over+6),hl
        xor a
        ld (over+8),a
        call ub_lock
        ld hl,(cw)
        call ub_fit
        ld hl,mode
        cp (hl)
        jr z,rz_1
        ld b,a
        ld a,(mode)
        or a
        ld a,b
        push af
        call nz,ub_free_slot
        pop af
        ld (mode),a
        call slot
        jr c,rz_1
        ld a,(mode)             ; no room for them: half as long, each dot twice
        sub 2
        jr z,rz_no
        ld (mode),a
        call slot
        jr c,rz_1
rz_no:  call ub_unlock
        xor a
        ld (mode),a
        ld hl,s_room
        call say
        jr rz_out
rz_1:   call ub_unlock
        ld a,(mode)             ; (a mode kept from before may be the half one)
        ld hl,256
        cp UB_BD16
        jr z,rz_2
        add hl,hl
        cp UB_BD16W
        jr z,rz_2
        add hl,hl
rz_2:   ld de,(cw)
        or a
        sbc hl,de
        jr nc,rz_3
        ld a,1
        ld (over+8),a
rz_3:   call changed
rz_out: ld b,-1
        jp ub_redraw
slot:   ld e,2
        call ub_slot_as
        ret c
        ld a,(mode)
        ld e,1
        jp ub_slot_as

;; the line under it: 1200 x 800 JPEG  45%
told:   ld de,t_line
        ld hl,(pst+4)
        call decimal
        ld hl,s_x
        call copy
        ld hl,(pst+6)
        call decimal
        ld a,(pst+12)
        cp 6
        jr nc,to_1
        add a,a
        ld c,a
        ld b,0
        ld hl,s_kinds
        add hl,bc
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call copy
to_1:   ld a,(pst+1)
        and 63
        cp 2
        jr nz,to_2
        ld a,32
        ld (de),a
        inc de
        ld (de),a
        inc de
        ld a,(pst+14)
        ld l,a
        ld h,0
        call decimal
        ld a,"%"
        ld (de),a
        inc de
        xor a
        ld (de),a
        jr to_3
to_2:   cp 4
        ld hl,s_cut
        call z,copy
to_3:   ld hl,t_line
        jr say
;; HL: the words in the line, if they are others than those there
say:    ld de,t_shown
        ld c,0
sa_1:   ld a,(de)
        cp (hl)
        jr z,sa_2
        inc c
sa_2:   ld a,(hl)
        ld (de),a
        inc hl
        inc de
        or a
        jr nz,sa_1
        ld a,c
        or a
        ret z
        ld b,2
        jp ub_redraw
decimal:                        ; HL at DE, no zeros before it, 0 after it
        ld ix,tens
        ld c,0
de_1:   ld a,(ix+0)
        or a
        jr z,de_last
        push de
        ld e,a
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
de_last: ld a,l
        add a,"0"
        ld (de),a
        inc de
        xor a
        ld (de),a
        ret
tens:   dw 10000,1000,100,10,0

;; a file manager's function A, with HL, BC, IX and IY from fx and fy, the handle; its A and carry
file:   ld (msg+1),a
        ld (msg+8),hl
        ld (msg+4),bc
        ld hl,(fx)
        ld (msg+10),hl
        ld hl,(fy)
        ld (msg+12),hl
        cp 22
        ld a,(app_bank)
        jr z,fl_1
        ld (msg+11),a           ; IXH: the path's bank
fl_1:   ld (msg+6),a            ; E: the bank to read to
        ld a,(msg+1)
        cp 38                   ; Directory_Input: A the bank, DE where to
        ld a,(handle)
        jr nz,fl_3
        ld hl,(dirto)
        ld (msg+6),hl
        ld a,(app_bank)
fl_3:   ld (msg+3),a
        ld a,26
        ld (msg),a
        call ub_system
fl_2:   ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ld a,(msg)
        cp 154
        jr nz,fl_2
        ld hl,(msg+2)
        ld a,l
        rra                     ; the carry
        ld a,h
        ret

;; ---------------------------------------------------------------- once: the desktop, the window's size
setup:  call ub_desktop
        ld a,255                ; (no slot yet)
        ld (ub_slotno),a
        call ub_aspect
        ld (aspect),bc
        ld hl,(ub_width)        ; the window: 9/16 of the screen across, clear of the bar at the bottom (a virtual desktop is wider than that)
        ld a,(ub_can32)
        or a
        jr z,se_2
        ld a,(ub_orgx)
        ld hl,384
        cp 20
        jr z,se_2
        ld hl,512
        cp 4
        jr z,se_2
        ld hl,768
        cp 44
        jr z,se_2
        ld hl,1024
se_2:   ld d,h
        ld e,l
        srl d
        rr e
        push de
        srl d
        rr e
        srl d
        rr e
        srl d
        rr e
        pop hl
        add hl,de
        ld a,l
        and #F8
        ld l,a
        ld a,(ub_can32)
        or a
        jr nz,se_3
        ld hl,176               ; (only the line)
se_3:   ld (window+8),hl
        ld (window+16),hl
        ex de,hl                ; and as high as 4:3 is there
        ld bc,192
        call mul
        ld bc,(aspect)
        call div
        ld a,(ub_can32)
        or a
        jr nz,se_4
        ld hl,12
se_4:   ld bc,BAR
        add hl,bc
        ld (window+10),hl
        ld (window+18),hl
        ld hl,(ub_width)
        ld (window+24),hl
        ld hl,(ub_height)
        ld (window+26),hl
        ld a,(ub_ncol)          ; the line's colours: 16, or 4
        cp 16
        jr z,se_5
        ld a,128
        ld (c_bar+4),a
se_5:   ld a,(ub_free)
        or a
        ret z
        call ub_hdmi16          ; the whole picture on HDMI: 256 x 212 dots, together 4 wide and 3 high
        ld hl,256
        ld (cw),hl
        ld l,212
        ld h,0
        ld (high),hl
        ld hl,232
        ld (aspect),hl
        ld a,UB_BD16
        ld (mode),a
        ret

        include "ubsym.inc"
        include "ubpic.inc"
        include "ubserv.inc"

winid:  db 0
handle: db 255
named:  db 0
mode:   db 0                    ; the slot's: dots a line (0: no slot)
zoom:   db 0                    ; 0 all of it ... ZOOMS - 1; ZOOMS: a dot for a dot
dirty:  db 0                    ; to be drawn
busy:   db 0                    ; the card is drawing
moved:  db 0                    ; what was there then (PICTURE_STATUS's changes)
sized:  db 0
failed: db 0
veil:   db 1                    ; the window's place is black, not the key colour
show:   db 0
held:   db 0
more:   db 0
onward: db 0
passed: db 0
held_x: dw 0
held_y: dw 0
held_mx: dw 0
held_my: dw 0
when:   dw 0                    ; the last look at the card
drawn:  dw 0
since:  dw 0
fx:     dw 0
fy:     dw 0
dirto:  dw 0
skip:   dw 0
namat:  dw 0
deskarg: dw 0
aspect: dw 256
cw:     dw 0                    ; the picture's place in the window
high:   dw 0
highq:    dw 0
scale:  dw 1024
midx:   dw 0
midy:   dw 0
seen:   dw 0
kept:   dw 0
over:   dw 0,0,0,0
        db 0
bufat:  dw 0
s_why:  dw s_kind, s_sort, s_size, s_file
s_kinds: dw s_k0, s_k1, s_k2, s_k3, s_k4, s_k5

;; ================================================================ data
data_start:
        db 0
t_file: db "File",0
t_view: db "Picture",0
t_open: db "Open...  O",0
t_next: db "Next  N",0
t_prev: db "Previous  P",0
t_wall: db "Behind the desktop  W",0
t_about: db "About...",0
t_quit: db "Quit",0
t_fit:  db "All of it  F",0
t_one:  db "Dot for dot  1",0
t_large: db "Larger  +",0
t_small: db "Smaller  -",0
t_slide: db "Slide show  S",0
t_stop: db "Stop / go on  Space",0
s_load: db "Opening...",0
s_none: db "It cannot be opened",0
s_kind: db "Not a JPG, PNG, GIF or BMP",0
s_sort: db "A sort it does not know",0
s_size: db "Too large",0
s_file: db "The file is damaged",0
s_room: db "No free window slot",0
s_only: db "No other picture here",0
s_wall: db "It goes behind the desktop",0
s_iswall: db "It is behind the desktop",0
s_nowall: db "UBDESK could not show it",0
s_nodesk: db "UBDESK.EXE is not beside this one",0
s_v9990: db "This needs the V9990 desktop",0
s_x:    db " x ",0
s_k0:   db 0
s_k1:   db "  JPEG",0
s_k2:   db "  JPEG",0
s_k3:   db "  PNG",0
s_k4:   db "  GIF",0
s_k5:   db "  BMP",0
s_cut:  db "  (cut short)",0
s_desk: db "ubdesk.exe -b ",0
t_a1:   db "Ultraboost Pictures",0
t_a2:   db "JPG PNG GIF BMP in 32768 colours",0
t_a3:   db "Drag it, + - F 1, N P the next, W",0
t_n1:   db "Ultraboost Pictures needs an",0
t_n2:   db "Ultraboost card with coprocessor",0
t_n3:   db "version 2.11 or later.",0
t_line: defs 48,0
name:   defs 40,0
first:  defs 40,0
last:   defs 40,0
buffer: db 0                    ; (and the memory after it: PIC_BUF)

;; ================================================================ transfer: what the desktop reads
trans_start:
        db 0
msg:    defs 14,0
        defs 2,0                ; (a file function's answer writes one byte more: not into the window's record)
window: db 1
        dw 1+2+4+16+32+#300    ; icon, size, close, title, menu; the contents as large as the window
        db 0
        dw 50,8, 0,0, 0,0, 0,0, 120,32, 0,0
        dw icon,t_name,0,m_main,group,0,0
        defs 9+1+140,0
group:  db 3,0
        dw c_pic,0,0
        db 0,0
        defs 4,0
        db 0,0
c_pic:  dw 1                    ; 0: the picture (black, then the key colour), 1: the line, 2: its words
        db 0,-1
        dw 128+1, 0,0,0,0,0
c_bar:  dw 2
        db 0,-1
        dw 128+8, 0,0,0,BAR,0
c_text: dw 3
        db 1,-1
        dw t_text, 3,0,8,8,0
t_text: dw t_shown
        db 128+4+8,0
m_main: dw 2
        dw 5,t_file,m_file,0, 5,t_view,m_view,0
m_file: dw 8
        dw 1,t_open,3,0, 1,t_next,4,0, 1,t_prev,5,0, 1,t_wall,6,0, 8,0,0,0, 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
m_view: dw 8
        dw 1,t_fit,7,0, 1,t_one,8,0, 1,t_large,9,0, 1,t_small,10,0, 8,0,0,0
m_slide: dw 1,t_slide,11,0, 1,t_stop,13,0, 8,0,0,0
box_about: dw t_a1,6,t_a2,6,t_a3,6
box_none: dw t_n1,6,t_n2,6,t_n3,6
icon:   incbin "gen/pict8.bin"
t_shown: defs 48,0
t_name: db "Ultraboost Pictures"
        defs 32-19,0
mask:   db "*  ",0
path:   defs 256,0
runpath: defs 256,0
        defs 192,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
