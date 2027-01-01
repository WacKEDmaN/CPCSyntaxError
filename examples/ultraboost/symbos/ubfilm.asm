;; ubfilm.asm - ULTRABOOST FILM for SymbOS: films in a window, in 32768 colours, with sound on HDMI
;;
;; The card does the work (FILM_*, coprocessor 2.10): it decodes the pictures, scales them to the window, shows each at its
;; time and plays the sound. This program reads the file (.UBF, made by makefilm from any video) and passes it on whenever
;; the card has room: some seconds of it are always there, so other programs can have the CPC meanwhile.
;; On a desktop that is not the card's V9990 the film is the whole picture on HDMI, and the window has the controls.
;; The film can be named after the program's name: ubfilm.exe holiday.ubf

UB_NEED equ #020A
BUF     equ 8192
KEYMAX    equ 640                 ; key pictures it can go to (8 bytes each)
BAR     equ 11                  ; the controls under the picture
JUMP    equ 10                  ; seconds, the arrows

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Ultraboost Film"
        defs 24-15,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, BUF+(KEYMAX*8), 0  ; more memory after the data
        defs 26,0
app_id: db 0,2
        incbin "gen/film8.bin"
        incbin "gen/film24.bin"

start:  ld hl,data_start-1      ; the command line is straight after the code: the program's path, a space, a film's name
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
st_2:   cp 32
        jr nz,st_def
st_sp:  inc hl
        ld a,(hl)
        cp 32
        jr z,st_sp
        or a
        jr z,st_def
        ld a,(hl)               ; a whole path (with a drive), or one beside the program?
        ld c,a
        inc hl
        ld a,(hl)
        dec hl
        cp ":"
        jr z,st_abs
        ld a,c
        cp 92                   ; a backslash
        jr z,st_abs
st_dir: dec de                  ; the program's folder
        ld a,(de)
        cp 92                   ; a backslash
        jr z,st_fol
        cp ":"
        jr z,st_fol
        cp "/"
        jr nz,st_dir
st_fol: inc de
        jr st_arg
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
        jr st_go
st_def: xor a                   ; none: the one with its own name, .exe -> .ubf
        ld (de),a
        ld hl,-3
        add hl,de
        ex de,hl
        ld hl,mask
        ld bc,3
        ldir
st_go:  ld hl,keytab
        ld de,KEYMAX*8
        add hl,de
        ld (bufat),hl
        call ub_check
        jr c,st_3
        call ub_unlock
        ld hl,box_none
        call ub_infobox
        jp ub_quit
st_3:   call setup
        call ub_unlock
        ld hl,window
        ld de,group
        call ub_open
        jp nc,quit
        call load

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
        ld hl,#8109             ; SymbOS's clock, 100 a second
        rst #28
        push ix
        pop hl
        ld de,(when)
        or a
        sbc hl,de
        ld de,5                 ; the card is asked 20 times a second at most: the other programs' time
        sbc hl,de
        jr c,ev_idle
        call feed               ; carry: something was sent, so there may be more to do at once
        jr c,ev_idle
        ld hl,#8109
        rst #28
        ld (when),ix
ev_idle: rst #30
        jp events
ev_msg: call ub_focus
        ld a,(msg)
        or a                    ; the system asks the program to end
        jp z,quit
        cp 166                  ; another size
        jp z,ev_size
        cp 159                  ; SymbOS's file window
        jp z,chosen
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
        jr nz,events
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
keys:   db " ",10, "p",10, "P",10, "r",11, "R",11, "l",14, "L",14, "+",15, "=",15, "-",16, "o",20, "O",20, "c",19, "C",19
        db 138,12, 139,13, "a",12, "A",12, "d",13, "D",13, 0      ; (left, right)
ev_menu:
        ld hl,(msg+8)
        ld a,l
        or h
        jp z,events
        ld a,l
ev_do:  ld hl,events
        push hl
        cp 1
        jp z,about
        cp 2
        jp z,quit
        cp 20
        jp z,open
        ld b,a
        ld a,(film)             ; (the rest is about the film)
        or a
        ret z
        ld a,b
        cp 10
        jp z,pause
        cp 11
        jp z,rewind
        cp 12
        jp z,back10
        cp 13
        jp z,on10
        cp 14
        jp z,loop_on
        cp 15
        jp z,louder
        cp 16
        jp z,softer
        cp 17
        jp z,colours
        cp 18
        jp z,colours
        cp 19
        jr nz,ev_none
        ld a,(few)              ; the key: the other of the two
        xor 1
        add a,17
        jp colours
ev_none:
        ret
ev_size:
        call resize
        jp events
;; a click: in the picture, or on the word in the bar, stops the film and starts it again; on the line it goes there
ev_click:
        ld a,(msg+3)
        cp 7
        jp z,ev_key
        or a
        jr z,ec_1
        cp 2
        jp nz,events
ec_1:   ld a,(film)
        or a
        jp z,events
        ld hl,(msg+6)
        ld de,(c_bar+8)
        or a
        sbc hl,de
        jr c,ec_stop
        ld hl,(msg+4)
        ld de,(c_done+6)
        or a
        sbc hl,de
        jr c,ec_stop
        ld de,(track)           ; HL x of (track): that part of (pics)
        push hl
        or a
        sbc hl,de
        pop hl
        jr nc,ec_stop
        ex de,hl
        ld bc,(pics)
        call mul
        ld bc,(track)
        call div
        call seek_near
        jp events
ec_stop: ld a,10
        jp ev_do

;; ---------------------------------------------------------------- the card's film
status: call ub_lock            ; -> stat, 20 bytes
        ld a,#74                ; FILM_STATUS
        call cmd
        call card
        ld hl,stat
        ld bc,UB_P_RES
        ld e,20
su_r:   in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,su_r
        jp ub_unlock
;; until the card has done what it was sent. It may be at a picture (a few ms): the CPC looks that long before it lets go
card:   ld de,300
cr_1:   ld bc,UB_P_STAT
        in a,(c)
        rra
        ret nc
        dec de
        ld a,d
        or e
        jr nz,cr_1
        jp idle
;; FILM_CTRL A, HL (value; its top byte 0)
ctrl:   push af
        ld a,#73
        call cmd
        pop af
        call op
        call op16
        xor a
        jp op
control: push hl
        push af
        call ub_lock
        pop af
        pop hl
        call ctrl
        jp ub_unlock

;; What there is to do: carry if a piece of the file was sent
feed:   ld a,(film)
        or a
        ret z
        call status
        ld a,(stat)
        ld b,a
        ld a,(film)
        cp b
        jp nz,lost              ; (another program shows one now)
        ld a,(stat+1)
        and 127
        cp 6
        jp z,bad
        cp 1
        call nz,appear          ; the first picture is there
        call progress
        ld a,(stat+1)
        cp 5
        jr nz,fe_1
        ld a,(loops)            ; the end: again?
        or a
        jr z,fe_1
        ld hl,0
        call seek_key
fe_1:   ld a,(eof)
        or a
        ret nz                  ; (carry clear)
        ld hl,(stat+2)          ; room for a piece?
        ld de,BUF/256+1
        sbc hl,de
        ccf
        ret nc
        ld bc,BUF
        call read               ; HL: how many
        jr c,fe_err
        push hl
        call ub_lock
        pop hl
        ld de,(bufat)
fe_2:   ld a,h                  ; 2048 at a time (the card's queue has 4096)
        or l
        jr z,fe_4
        push hl
        ld bc,2048
        or a
        sbc hl,bc
        jr nc,fe_3
        pop bc
        push bc
        ld hl,0
fe_3:   ex (sp),hl              ; BC now, on the stack the rest
        push de
        push bc
        call card
        ld a,#71                ; FILM_DATA
        call cmd
        pop hl
        push hl
        call op16
        pop de                  ; DE how many
        pop hl
        call bytes
        ex de,hl
        pop hl
        jr fe_2
fe_4:   call card
        ld a,(eof)
        or a
        jr z,fe_5
fe_end: ld a,3                  ; all sent
        ld hl,0
        call ctrl
fe_5:   call ub_unlock
        scf
        ret
fe_err: ld a,1                  ; (the disc's fault: what is there is played to its end)
        ld (eof),a
        call ub_lock
        jr fe_end
;; DE bytes from HL to the card -> HL after them
bytes:  ld bc,UB_P_DATA
        ld a,e
        and 15
        push af
        repeat 4
        srl d
        rr e
        rend
        jr by_2
by_1:   repeat 16
        inc b                   ; (OUTI counts B down first)
        outi
        rend
        dec de
by_2:   ld a,d
        or e
        jr nz,by_1
        pop af
        ret z                   ; (AND's)
by_3:   inc b
        outi
        dec a
        jr nz,by_3
        ret

lost:   call forget
        ld hl,s_lost
        jr none
bad:    call no_film
        ld hl,s_bad
none:   push hl                 ; no film in the window now: black, its line empty, the program's name in the title
        ld a,(c_all+4)
        ld (c_pic+4),a
        xor a
        ld (mode),a
        call place
        ld hl,t_none
        ld de,t_name
        ld bc,20
        ldir
        ld a,36
        ld (msg),a
        call ub_send_win
        pop hl
        call say
        ld b,-1
        jp ub_redraw

;; the film starts (load), or goes on from a key picture (seek)
no_film: ld a,(film)             ; none any more
        or a
        ret z
        xor a
        ld hl,0
        call control
        call ub_lock            ; the overlay off
        call hide
        call ub_unlock
forget: xor a
        ld (film),a
        ld (seen),a
        ld a,(handle)
        cp 255
        ret z
        ld a,19
        call file
        ld a,255
        ld (handle),a
        ret
hide:   ld a,(ub_can32)
        or a
        ret z
        xor a
        ld (ub_shown+2),a
        ld a,#6A                ; OVERLAY slot 255
        call cmd
        ld a,(ub_slotno)
        call op
        ld a,255
        call op
        ld e,12
hi_1:   xor a
        call op
        dec e
        jr nz,hi_1
        ret

load:   call no_film
        ld hl,s_load
        call say
        ld a,18                 ; File_Open
        ld hl,path
        call file
        ld hl,s_none
        jp c,none
        ld (handle),a
        ld bc,64                ; its head
        call read
        jp c,lo_bad
        ld de,64
        or a
        sbc hl,de
        jp nz,lo_bad
        ld hl,(bufat)
        ld de,head
        ld bc,64
        ldir
        ld hl,head
        ld de,magic
        ld b,8
lo_1:   ld a,(de)
        cp (hl)
        jp nz,lo_bad
        inc hl
        inc de
        djnz lo_1
        ld hl,(head+12)
        ld (f100),hl
        ld hl,(head+14)
        ld (shape),hl
        ld hl,(head+16)
        ld (pics),hl
        ld a,(head+23)        ; what it was made for: 12 bits, 4096 colours
        cp 12
        ld a,0
        jr nz,lo_3
        inc a
lo_3:   ld (few),a
        call ticks
        ld hl,(head+24)       ; the list of key pictures, as much as there is room for
        ld de,KEYMAX
        or a
        sbc hl,de
        add hl,de
        jr c,lo_2
        ex de,hl
lo_2:   ld (nkeys),hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld b,h
        ld c,l
        ld hl,keytab
        ld a,20
        call file
        jr c,lo_bad
        ld hl,(pics)            ; its length in seconds
        call seconds
        ld de,t_len
        call minutes
        ld hl,0                 ; and all of it to the card, from its start
        ld (pos),hl
        ld (pos+2),hl
        call go_to
        jr c,lo_bad
        call ub_lock
        ld a,#70                ; FILM_OPEN
        call cmd
        call card
        ld bc,UB_P_RES
        in a,(c)
        ld (film),a
        call ub_unlock
        ld a,(film)
        or a
        jr z,lo_bad
        xor a
        ld (eof),a
        ld (seen),a
        ld (paused),a
        ; the window's title: the film's name
        ld de,t_name
        ld hl,head+44
        ld bc,20
        ldir
        ld a,36
        ld (msg),a
        call ub_send_win
        call shape_it
        call volume
        ld hl,s_fill
        jp say
lo_bad: call forget
        ld hl,s_bad
        jp none

;; how the film's shape is in this desktop's dots: ratio, width / height x 1024 = shape / 1000 x aspect / 256 x 1024
shape_it:
        ld de,(shape)
        ld bc,(aspect)
        call mul
        ld bc,250
        call div
        ld (ratio),hl
        jp resize

;; the window has another size, or the film another shape: the picture as large as it can be, in the middle
resize: call place
        ld a,(ub_can32)
        or a
        jp z,rs_free
        ld a,(film)
        or a
        jp z,rs_draw
        call ub_lock
        ld hl,(pw)              ; a slot with lines that long; over 512 half as long, each dot twice (a film has 256 across,
        ld de,513               ; and the card keeps up with that)
        or a
        sbc hl,de
        add hl,de
        jr c,rs_5a
        srl h
        rr l
rs_5a:  call ub_fit
        ld hl,mode
        cp (hl)
        jr z,rs_1
        ld (mode),a
        call ub_free_slot
        ld a,(mode)
        call slot
        jr c,rs_0
        ld a,UB_BD16            ; no room for them: the smallest, each dot twice
        ld (mode),a
        call slot
        jr c,rs_0
        call ub_unlock
        xor a
        ld (mode),a
        ld hl,s_room
        jp say
rs_0:   ld a,(ub_keycol)
        or 128
        ld (c_pic+4),a
rs_1:   ld a,(mode)             ; dots of the drawing, and once or twice across
        ld (ub_mode),a
        ld hl,256
        cp UB_BD16
        jr z,rs_2
        add hl,hl
        cp UB_BD16W
        jr z,rs_2
        add hl,hl
rs_2:   ld de,(pw)
        ld c,0
        or a
        sbc hl,de
        jr nc,rs_3
        srl d
        rr e
        inc c
rs_3:   ld (drw),de
        ld a,c
        ld (over+8),a
        call show_it            ; and the film is drawn at that size first
        call ub_unlock
        ld b,25
rs_4:   push bc
        rst #30
        call status
        pop bc
        ld a,(stat+1)
        rla
        jr nc,rs_5
        djnz rs_4
rs_5:   call ub_lock
        ld hl,over
        call ub_overlay
        ld hl,#7000
        ld (ub_ovx),hl
        ld a,(seen)
        or a
        call nz,reveal
        call ub_unlock
rs_draw:
        ld b,-1
        jp ub_redraw
rs_free: ld a,(film)
        or a
        jr z,rs_draw
        call ub_lock
        call show_it
        call ub_unlock
        jr rs_draw
slot:   ld e,2
        call ub_slot_as
        ret c
        ld a,(mode)
        ld e,1
        jp ub_slot_as
;; the drawing goes on over the window (the first of the two: the card puts the finished one there)
reveal: ld hl,(ub_pagead)
        ld (ub_shown),hl
        ld a,(ub_pagead+2)
        ld (ub_shown+2),a
        ld hl,ub_modefl-1
        ld a,(ub_mode)
        ld e,a
        ld d,0
        add hl,de
        ld a,(over+8)
        or (hl)
        or 16
        ld (ub_flags),a
        ld hl,#7000             ; (ub_follow sends it)
        ld (ub_ovx),hl
        ld hl,window
        jp ub_follow
appear: ld a,(seen)
        or a
        ret nz
        inc a
        ld (seen),a
        ld a,(ub_can32)
        or a
        ret z
        call ub_lock
        call reveal
        jp ub_unlock
show_it:
        ld a,#72                ; FILM_SHOW slot mode w h address address
        call cmd
        ld a,(ub_can32)
        or a
        jr z,sh_v
        ld a,(ub_slotno)
        call op
        ld a,(mode)
        call op
        ld hl,(drw)
        call op16
        ld hl,(ph)
        call op16
        ld hl,ub_pagead
        ld e,3
        call opblk
        ld hl,ub_pagead         ; (the second: ub_flip has what makes the one the other)
        ld de,ub_flip
        ld b,3
sh_1:   push bc
        ld a,(de)
        xor (hl)
        call op
        pop bc
        inc hl
        inc de
        djnz sh_1
        ret
sh_v:   ld a,255                ; the V9990's own picture, 256 x 212: all of it
        call op
        ld a,UB_BD16
        call op
        ld hl,256
        call op16
        ld de,212*4/3           ; its dots together are 4 wide, 3 high: so many of them high is the film's shape
        ld bc,1000
        call mul
        ld bc,(shape)
        call div
        ld de,212
        or a
        sbc hl,de
        add hl,de
        jr c,sh_3
        ex de,hl
sh_3:   call op16
        ld a,212                ; in the middle: the row it starts in
        sub l
        srl a
        ld b,2
sh_2:   push bc
        push af
        xor a
        call op
        pop af
        push af
        call op
        pop af
        pop bc
        push af
        ld a,2
        sub b                   ; (the second 256 rows on: another 0x10000)
        push bc
        call op
        pop bc
        pop af
        djnz sh_2
        ret

;; ---------------------------------------------------------------- the window's parts
place:  ld hl,(window+16)       ; its contents
        ld (c_all+10),hl
        ld (c_bar+10),hl
        ld bc,TRACK_X+4         ; the line: what the time leaves
        or a
        sbc hl,bc
        jr nc,pl_0
        ld hl,8
pl_0:   ld (track),hl
        ld (c_rest+10),hl
        ld hl,(window+18)
        ld de,BAR
        or a
        sbc hl,de
        ld (room_h),hl
        ld (c_all+12),hl
        ld (c_bar+8),hl
        inc hl
        inc hl
        ld (c_time+8),hl
        inc hl
        inc hl
        ld (c_done+8),hl
        ld (c_rest+8),hl
        ld de,(room_h)              ; as high as there is room: how wide is it then?
        ld (ph),de
        ld bc,(ratio)
        call mul
        call by1024
        ld de,(window+16)
        ld (pw),hl
        or a
        sbc hl,de
        jr c,pl_1
        jr z,pl_1
        ld (pw),de              ; too wide: as wide as there is room
        ld bc,1024
        call mul
        ld bc,(ratio)
        call div
        ld (ph),hl
pl_1:   ld hl,(pw)              ; (4 dots at a time)
        ld a,l
        and #FC
        ld l,a
        ld (pw),hl
        ld de,(window+16)
        ex de,hl
        or a
        sbc hl,de
        srl h
        rr l
        ld (over),hl
        ld (c_pic+6),hl
        ld hl,(room_h)
        ld de,(ph)
        or a
        sbc hl,de
        srl h
        rr l
        ld (over+2),hl
        ld (c_pic+8),hl
        ld hl,(pw)
        ld (over+4),hl
        ld (c_pic+10),hl
        ld hl,(ph)
        ld (over+6),hl
        ld (c_pic+12),hl
        ld hl,1
        ld (c_done+10),hl
        ld hl,TRACK_X+1
        ld (c_rest+6),hl
        ret
by1024: ld l,h                  ; DEHL / 1024 -> HL
        ld h,e
        ld e,d
        srl e
        rr h
        rr l
        srl e
        rr h
        rr l
        ret

;; the time and the line, when they have changed
progress:
        ld a,(stat+1)
        and 127
        ld hl,s_fill
        cp 3
        jr c,pr_say
        ld hl,(stat+4)
        call seconds
        ld de,t_now+2
        call minutes
        ld a,"/"
        ld (de),a
        inc de
        ld hl,t_len
        call copy
        ld a,(stat+1)
        and 127
        ld hl,#203E             ; "> "
        cp 3
        jr z,pr_1
        ld hl,#203D             ; "= "
        cp 4
        jr z,pr_1
        ld hl,#202E             ; ". "
pr_1:   ld (t_now),hl
        ld hl,t_now
pr_say: ld (t_time),hl
        ld de,shown_txt         ; the same words as are there?
        ld c,0
pr_2:   ld a,(de)
        cp (hl)
        jr z,pr_3
        inc c
pr_3:   ld a,(hl)
        ld (de),a
        inc hl
        inc de
        or a
        jr nz,pr_2
        ld a,c
        or a
        ld b,3
        call nz,ub_redraw
        ld de,(stat+4)          ; the line: picture x track / pictures
        ld bc,(track)
        call mul
        ld bc,(pics)
        call div
        ld de,(c_done+10)
        or a
        sbc hl,de
        ret z
        add hl,de
        ld a,h
        or l
        jr nz,pr_4
        inc hl
pr_4:   push hl
        or a
        sbc hl,de
        pop hl
        ret z
        ld (c_done+10),hl
        ld de,TRACK_X
        push hl
        add hl,de
        ld (c_rest+6),hl
        pop de
        ld hl,(track)
        or a
        sbc hl,de
        jr z,pr_5
        jr nc,pr_6
pr_5:   ld hl,1
pr_6:   ld (c_rest+10),hl
        ld b,4
        call ub_redraw
        ld b,5
        jp ub_redraw
say:    ld (t_time),hl
        ld de,shown_txt
        call copy
        xor a
        ld (de),a
        ld b,2                  ; (the bar under it too: a longer text may have been there)
        call ub_redraw
        ld b,3
        call ub_redraw
        ld b,4
        call ub_redraw
        ld b,5
        jp ub_redraw
;; picture HL -> second HL
seconds: ex de,hl
        ld bc,100
        call mul
        ld bc,(f100)
        jp div
;; HL seconds at DE as m:ss, 0 after it
minutes: push de
        ex de,hl
        ld hl,0
        ex de,hl
        ld bc,60
        call div                ; HL minutes, DE seconds
        pop bc
        push de
        ld d,b
        ld e,c
        call decimal
        ld a,":"
        ld (de),a
        inc de
        pop hl
        ld a,l
        ld b,"0"-1
mi_1:   inc b
        sub 10
        jr nc,mi_1
        add a,10+"0"
        ld c,a
        ld a,b
        ld (de),a
        inc de
        ld a,c
        ld (de),a
        inc de
        xor a
        ld (de),a
        ret
copy:   ld a,(hl)
        ld (de),a
        or a
        ret z
        inc hl
        inc de
        jr copy
decimal:                        ; HL at DE, no zeros before it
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
        ret
tens:   dw 10000,1000,100,10,0
mul:    ld hl,0                 ; DE x BC -> DEHL
        ld a,16
mu_1:   add hl,hl
        rl e
        rl d
        jr nc,mu_2
        add hl,bc
        jr nc,mu_2
        inc de
mu_2:   dec a
        jr nz,mu_1
        ret
div:    ld a,d                  ; DEHL / BC -> HL, what is left DE (65535 if it is more)
        cp b
        jr c,di_0
        jr nz,di_big
        ld a,e
        cp c
        jr nc,di_big
di_0:   ld a,16
di_1:   add hl,hl
        ex de,hl
        adc hl,hl
        jr c,di_2
        sbc hl,bc
        jr nc,di_3
        add hl,bc
        ex de,hl
        jr di_4
di_2:   or a
        sbc hl,bc
di_3:   ex de,hl
        inc l
di_4:   dec a
        jr nz,di_1
        ret
di_big: ld hl,-1
        ld de,0
        ret

;; ---------------------------------------------------------------- what the user can do
pause:  call status             ; (at the end: from the start again)
        ld a,(stat+1)
        and 127
        cp 5
        jr z,rewind
        ld a,(paused)
        xor 1
        ld (paused),a
        inc a                   ; 1 play, 2 pause
        ld hl,0
        jp control
rewind: ld hl,0
        jr seek_key
back10: call at10
        or a
        sbc hl,de
        jr nc,seek_near
        ld hl,0
        jr seek_near
at10:   call status             ; HL the picture shown, DE 10 seconds of them
        ld de,(f100)
        ld bc,JUMP
        call mul
        ld bc,100
        call div
        ex de,hl
        ld hl,(stat+4)
        ret
on10:   call at10
        push hl
        add hl,de               ; the last key picture before that
        call find
        pop de
        push hl
        ld hl,(kfound)
        or a
        sbc hl,de
        pop hl
        jr c,on_1
        jr nz,seek_key
on_1:   inc hl                  ; it is not on from here: the next one
        ld de,(nkeys)
        push hl
        or a
        sbc hl,de
        pop hl
        ret nc
        jr seek_key
seek_near:
        call find
        jr seek_key
;; HL a picture -> HL the last key picture not after it (its place in the list), (kfound) its number
find:   ld (kn),hl
        ld ix,keytab
        ld hl,0
        ld (kfound),hl
        ld bc,(nkeys)
fi_n:   dec bc
        ld a,b
        or c
        ret z
        ld de,8
        add ix,de
        push hl
        ld hl,(kn)
        ld e,(ix+0)
        ld d,(ix+1)
        or a
        sbc hl,de
        pop hl
        ret c
        ld (kfound),de
        inc hl
        jr fi_n
;; HL: a key picture's place in the list: the film goes on from there
seek_key:
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,keytab
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        inc hl
        inc hl
        push de
        ld de,pos
        ld bc,4
        ldir
        call go_to
        pop hl
        ld a,0
        ld (eof),a
        ret c
        ld a,5
        jp control
;; the file from (pos) on. Carry: it cannot
go_to:  ld hl,(pos)
        ld (fx),hl
        ld hl,(pos+2)
        ld (fy),hl
        ld a,22                 ; File_Pointer
        ld bc,0
        jp file

loop_on: ld a,(loops)
        xor 1
        ld (loops),a
        add a,a                 ; the menu's tick
        inc a
        ld (m_loop),a
        ret
louder: ld a,(vol)
        cp 8
        ret nc
        inc a
        jr vo_1
softer: ld a,(vol)
        or a
        ret z
        dec a
vo_1:   ld (vol),a
volume: ld a,(vol)              ; 0-8 -> 0-256
        ld h,a
        ld l,0
        srl h
        rr l
        srl h
        rr l
        srl h
        rr l
        ld a,4
        jp control
colours: sub 17                  ; A: 17 32768 colours, 18 4096
        ld (few),a
        push af
        call ticks
        pop af
        inc a
        ld l,a
        ld h,0
        ld a,6
        jp control
ticks:  ld a,(few)              ; the menu's
        ld hl,m_15
        ld de,m_12
        or a
        jr z,tk_1
        ex de,hl
tk_1:   ld (hl),3
        ex de,hl
        ld (hl),1
        ret
about:  ld hl,box_about
        jp ub_about
;; SymbOS's own file window
open:   ld hl,mask              ; (it fills in path)
        ld (msg+8),hl
        ld a,31
        ld (msg),a
        ld a,(app_bank)
        ld (msg+6),a
        ld a,8
        ld (msg+7),a
        ld hl,100
        ld (msg+10),hl
        ld hl,5000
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

quit:   call no_film
        call ub_lock
        call ub_hdmi_off
        call ub_free_slot
        call ub_unlock
        jp ub_quit

;; ---------------------------------------------------------------- the file
;; up to BC bytes of it into the buffer -> HL how many (eof 1: that was the end); carry: an error
read:   ld (want),bc
        ld a,20                 ; File_Input
        ld hl,(bufat)
        call file
        ret c
        ld hl,(msg+4)
        ld de,(want)
        or a
        sbc hl,de
        add hl,de
        ret z
        ld a,1
        ld (eof),a
        or a
        ret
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
        ld a,26
        ld (msg),a
        ld a,(handle)
        ld (msg+3),a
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
        ld hl,(ub_width)        ; how much higher than wide its dots are, x 256
        ld bc,256
        ld a,h
        cp 2
        jr c,se_2
        jr nz,se_1
        ld bc,464
        ld a,l
        cp 88
        jr c,se_2
        ld bc,614
        jr se_2
se_1:   ld bc,546
        cp 3
        jr z,se_2
        ld bc,728
se_2:   ld (aspect),bc
        ld d,h                  ; 5/8 of the desktop across
        ld e,l
        srl d
        rr e
        push de
        srl d
        rr e
        srl d
        rr e
        pop hl
        add hl,de
        ld a,l
        and #F8
        ld l,a
        ld (window+8),hl
        ld (window+16),hl
        ex de,hl                ; and as high as 16:9 is there
        ld bc,144
        call mul                ; w x 256 x 9 / 16 / aspect
        ld bc,(aspect)
        call div
        ld bc,BAR
        add hl,bc
        ld (window+10),hl
        ld (window+18),hl
        ld hl,(ub_width)
        ld (window+24),hl
        ld hl,(ub_height)
        ld (window+26),hl
        ld a,(ub_ncol)          ; the bar's colours: 16, or 4
        cp 16
        jr z,se_3
        ld a,128+1
        ld (c_all+4),a
        ld (c_pic+4),a
        ld (c_rest+4),a
        ld a,128
        ld (c_bar+4),a
        ld a,128+3
        ld (c_done+4),a
se_3:   ld a,(ub_free)
        or a
        call nz,ub_hdmi16
        ld hl,1820
        ld (ratio),hl
        ld de,(aspect)          ; (16:9 until there is a film)
        ld bc,1778
        call mul
        ld bc,250
        call div
        ld (ratio),hl
        jp place

        include "ubsym.inc"

winid:  db 0
handle: db 255
film:   db 0                    ; the card's number for it (0: none)
seen:   db 0                    ; 1: its first picture is there
paused: db 0
loops:  db 0
vol:    db 8
eof:    db 0
few:    db 0                    ; 1: 4096 colours
mode:   db 0                    ; the slot's: dots a line
want:   dw 0
when:   dw 0                    ; the last look at the card
fx:     dw 0
fy:     dw 0
pos:    dw 0,0
f100:   dw 1250
shape:  dw 1778
pics:   dw 1
nkeys:  dw 0
kn:     dw 0
kfound: dw 0
aspect: dw 0
ratio:  dw 0
pw:     dw 0                    ; the picture in the window
ph:     dw 0
room_h: dw 0
drw:    dw 0                    ; its drawing's dots across
track:  dw 8
over:   dw 0,0,0,0
        db 0
magic:  db "UBFILM1",0
stat:   defs 20,0
bufat:  dw 0                    ; BUF bytes
head:   defs 64,0               ; the film's

;; ================================================================ data
data_start:
        db 0
t_title: db "Ultraboost Film",0
t_file: db "File",0
t_play: db "Film",0
t_open: db "Open film...  O",0
t_about: db "About...",0
t_quit: db "Quit",0
t_pause: db "Play / pause  Space",0
t_rew:  db "From the start  R",0
t_back: db "10 seconds back  Left",0
t_on:   db "10 seconds on  Right",0
t_loop: db "Again and again  L",0
t_loud: db "Louder  +",0
t_soft: db "Softer  -",0
t_15:   db "32768 colours  C",0
t_12:   db "4096 colours  C",0
s_load: db "Opening...",0
s_fill: db "Loading...",0
s_none: db "No film: File, Open",0
t_none: db "Ultraboost Film",0,0,0,0,0
s_bad:  db "Not a .UBF film",0
s_lost: db "Stopped: another film",0
s_room: db "No free window slot",0
t_a1:   db "Ultraboost Film",0
t_a2:   db "Films from the disc in 32768 colours",0
t_a3:   db "Space, arrows, + and -, click the line",0
t_n1:   db "Ultraboost Film needs an",0
t_n2:   db "Ultraboost card with coprocessor",0
t_n3:   db "version 2.10 or later.",0
t_now:  defs 32,0
t_len:  defs 12,0
shown_txt: defs 40,0
keytab: db 0                    ; and the memory after it: the list of key pictures, then the buffer. (An address past the end of this
                                ; would be moved with the transfer area: what is there has its place worked out: bufat)

;; ================================================================ transfer: what the desktop reads
TRACK_X equ 92
trans_start:
        db 0
msg:    defs 14,0
        defs 2,0                ; (a file function's answer writes one byte more: not into the window's record)
window: db 1
        dw 1+2+4+16+32+#300    ; icon, size, close, title, menu; the contents as large as the window
        db 0
        dw 60,20, 0,0, 0,0, 0,0, 160,50, 0,0
        dw icon,t_name,0,m_main,group,0,0
        defs 9+1+140,0
group:  db 6,0
        dw c_all,0,0
        db 0,0
        defs 4,0
        db 0,0
c_all:  dw 0                    ; 0: black, 1: the film
        db 0,-1
        dw 128+1, 0,0,0,0,0
c_pic:  dw 1
        db 0,-1
        dw 128+1, 0,0,0,0,0
c_bar:  dw 2                    ; 2: the bar, 3: its words, 4 and 5: the line
        db 0,-1
        dw 128+8, 0,0,0,BAR,0
c_time: dw 3
        db 1,-1
        dw t_time, 3,0,TRACK_X-5,8,0
c_done: dw 4
        db 0,-1
        dw 128+2, TRACK_X,0,1,4,0
c_rest: dw 5
        db 0,-1
        dw 128+13, TRACK_X+1,0,1,4,0
t_time: dw s_load
        db 128+4+8,0
m_main: dw 2
        dw 5,t_file,m_file,0, 5,t_play,m_play,0
m_file: dw 5
        dw 1,t_open,20,0, 8,0,0,0, 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
m_play: dw 12
        dw 1,t_pause,10,0, 1,t_rew,11,0, 1,t_back,12,0, 1,t_on,13,0, 8,0,0,0
m_loop: dw 1,t_loop,14,0, 8,0,0,0, 1,t_loud,15,0, 1,t_soft,16,0, 8,0,0,0
m_15:   dw 3,t_15,17,0
m_12:   dw 1,t_12,18,0
box_about: dw t_a1,6,t_a2,6,t_a3,6
box_none: dw t_n1,6,t_n2,6,t_n3,6
t_name: db "Ultraboost Film"
        defs 21-15,0
icon:   incbin "gen/film8.bin"
mask:   db "ubf",0
path:   defs 256,0
        defs 160,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
