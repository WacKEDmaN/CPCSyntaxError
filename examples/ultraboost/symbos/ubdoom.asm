;; ubdoom.asm - DOOM for SymbOS on the Ultraboost card: the real game in a window, in 32768 colours, with its sound on HDMI
;;
;; The card runs the game (PROG_*, coprocessor 2.14): the engine and the WAD are in its flash, where this program puts them
;; from DOOM.UBP and DOOM.WAD beside it (once; File has both again for another WAD). It draws into the window's overlay.
;; What is left to the CPC: the window, and the keys. (The engine is another work under its own licence, the GPL: doom/. This
;; program knows nothing of it but its keys' numbers: any card program can be run so.)
;; What follows the program's name goes to the game: ubdoom.exe -warp 1 3 -skill 4

UB_NEED equ #020E
BUF     equ 8192
BAR     equ 11                  ; the line under the picture
KFULL   equ 11                  ; ... and with the letters, when the whole screen is the game's
KSETS   equ 6                   ; held keys, six in each
TRACK_X equ 150

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "DOOM (Ultraboost)"
        defs 24-17,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, BUF, 0            ; more memory after the data
        defs 26,0
app_id: db 0,2
        incbin "gen/doom8.bin"
        incbin "gen/doom24.bin"

start:  ld hl,data_start-1      ; the command line is straight after the code: the program's path, a space, the rest
        inc hl
        ld de,folder
        ld b,200
st_1:   ld a,(hl)
        cp 33
        jr c,st_2
        ld (de),a
        inc hl
        inc de
        djnz st_1
st_2:   push hl
st_dir: dec de                  ; the program's folder
        ld a,(de)
        cp 92                   ; a backslash
        jr z,st_fol
        cp ":"
        jr z,st_fol
        cp "/"
        jr nz,st_dir
st_fol: inc de
        xor a
        ld (de),a
        pop hl
        ld a,(hl)
        cp 32
        jr nz,st_go
        inc hl
        ld de,args+1            ; what the game is told: a count, then the letters
        ld bc,#3C00             ; (60 at most)
st_a1:  ld a,(hl)
        cp 32
        jr c,st_a2
        ld (de),a
        inc hl
        inc de
        inc c
        djnz st_a1
st_a2:  ld a,c
        ld (args),a
st_go:  ld hl,buffer
        inc hl
        ld (bufat),hl
        call ub_check
        jr c,st_3
        call ub_unlock
        ld hl,box_none
        call ub_infobox
        jp ub_quit
st_3:   call setup
        call mo_find
        call ub_unlock
        ld hl,window
        ld de,group
        call ub_open
        jp nc,quit
        call begin

;; ---------------------------------------------------------------- round and round: the user, the keys, the card
events: ld a,(full)
        or a
        jr nz,ev_2
        call ub_lock
        ld hl,window
        call ub_follow
        call ub_unlock
ev_2:
        ld a,(pid)
        ld ixl,a
        ld ixh,-1
        ld iy,msg
        rst #18
        ld a,ixl
        rra
        jr c,ev_msg
        ld a,(job)              ; a file on its way to the card?
        or a
        jr z,ev_1
        call store
        rst #30
        jr events
ev_1:   ld hl,#8109             ; SymbOS's clock
        rst #28
        push ix
        pop hl
        ld de,(when)
        or a
        sbc hl,de
        ld de,2                 ; the keys, 50 times a second at most
        sbc hl,de
        jr c,ev_idle
        ld (when),ix
        call keys
        ld hl,beat              ; the card, now and then
        dec (hl)
        jr nz,ev_idle
        ld (hl),20
        call look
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
        cp 164                  ; the window has the keys now, or another one
        jr z,ev_foc
        cp 162
        jr nz,events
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
        jp nz,events
ev_key: call typed
        jp events
ev_click: ld a,(msg+3)
        cp 7
        jr z,ev_key
        or a                    ; the left button in the picture: the game has the mouse
        ld hl,mo_on
        or (hl)                 ; (it has it: this click is a shot)
        call z,mo_take
        jp events
ev_foc: ld a,(winid)
        ld b,a
        ld a,(msg+1)
        cp b
        jp nz,events
        ld a,(msg+2)
        ld (focus),a
        jp events
ev_menu:
        ld hl,(msg+8)
        ld a,l
        or h
        jp z,events
        ld a,l
        ld hl,events
        push hl
        cp 1
        jp z,about
        cp 2
        jp z,quit
        cp 10
        jp z,again
        cp 11
        jp z,pause
        cp 12
        jp z,fscreen
        cp 13
        jp z,speed
        cp 20
        jp z,ask_wad
        cp 21
        jp z,ask_prog
        ret
ev_size:
        call resize
        jp events

;; ---------------------------------------------------------------- the keys
;; Those held: six at a time from SymbOS. What has changed goes to the card
keys:   ld a,(live)
        or a
        ret z
        ld hl,#8148             ; Device_KeyStatus: Shift and Control are not in Device_KeyMulti
        rst #28
        ld a,e
        ld (shifts),a
        ld a,15                 ; f0: the whole screen, and back. The one with the point: the speed
        ld hl,k_f0
        call edge
        jp nz,fscreen
        ld a,7
        ld hl,k_fp
        call edge
        call nz,speed
        ld ix,k_scan
        ld iy,k_held
        ld hl,outq
        ld (outat),hl
        ld a,(full)
        or a
        ld b,KSETS
        jr z,ks_1
        ld b,KFULL
ks_1:   push bc
        ld e,0
        ld a,(focus)            ; (without the window's focus none is held)
        or a
        call nz,six
        ld a,(iy+0)
        ld (iy+0),e
        xor e
        ld d,a                  ; D changed, E held
        ld b,6
ks_2:   rr d
        jr nc,ks_3
        ld a,(ix+6*KFULL)       ; the game's number for it
        ld hl,(outat)
        ld (hl),a
        inc hl
        ld a,e
        and 1
        ld (hl),a
        inc hl
        ld (outat),hl
ks_3:   srl e
        inc ix
        djnz ks_2
        inc iy
        pop bc
        djnz ks_1
        call mouse
send:   ld de,(outat)           ; the pairs in outq
        ld hl,outq
        ld a,l
        cp e
        ret z
        push hl
        call ub_lock
        pop hl
sd_1:   ld a,#7C                ; PROG_KEY key down
        call cmd
        ld a,(hl)
        inc hl
        call op
        ld a,(hl)
        inc hl
        call op
        ld a,(outat)
        cp l
        jr nz,sd_1
        jp ub_unlock
;; is key A down that was not at (HL)? NZ: just pressed
edge:   ld e,a
        push hl
        ld hl,#8145             ; Device_KeyTest
        rst #28
        pop hl
        ld a,(focus)
        and e
        ld e,(hl)
        ld (hl),a
        cpl
        or e
        cpl                     ; (down now, and not before)
        or a
        ret
six:    push ix
        push iy
        push ix
        pop hl
        ld e,(hl)
        inc hl
        ld a,(hl)
        ld ixl,a
        inc hl
        ld a,(hl)
        ld ixh,a
        inc hl
        ld a,(hl)
        ld iyl,a
        inc hl
        ld a,(hl)
        ld iyh,a
        inc hl
        ld d,(hl)
        ld hl,#8160             ; Device_KeyMulti
        rst #28
        ld a,e
        and #3F
        ld e,a
        pop iy
        pop ix
        ld a,(shifts)
        rra
        jr nc,six_1
        ld d,a
        ld a,(ix+0)
        cp 21                   ; Shift is the first of its six
        ld a,d
        jr nz,six_1
        set 0,e
six_1:  rra
        ret nc
        ld a,(ix+4)
        cp 23                   ; Control the fifth
        ret nz
        set 4,e
        ret

;; ---------------------------------------------------------------- the mouse
;; A click in the picture gives it to the game: the pointer is then held at one place (on the line under the picture), and
;; what it has moved since the last time is the turn. Esc, or another window, gives it back. On the whole screen it is the game's.
;; SymbOS has no call to put the pointer somewhere: where it keeps its place is read from its own routine that tells it
;; (ld de,(x) : ld hl,(y) : ret). Another routine there: no mouse, and nothing is touched
mo_find: ld hl,#813D
        call mo_word
        ld h,b
        ld l,c
        call mo_word
        ld a,c
        cp #ED
        ret nz
        ld a,b
        cp #5B
        ret nz
        call mo_word
        ld (mo_xat),bc
        call mo_word
        ld a,c
        cp #2A
        ret nz
        ld a,b
        ld (mo_yat),a
        call mo_word
        ld a,b
        cp #C9
        ret nz
        ld a,c
        ld (mo_yat+1),a
        ld a,1
        ld (mo_ok),a
        ret
mo_word: xor a                  ; Banking_ReadWord, bank 0
        rst #20
        dw #8124
        ret
mo_take: ld a,(live)
        ld hl,mo_ok
        and (hl)
        ret z
        ld a,(full)
        or a
        jr nz,mt_full
        ld a,(window)
        and 127
        cp 2                    ; (maximised: from the corner)
        ld hl,0
        ld d,h
        ld e,l
        jr z,mt_1
        ld hl,(window+4)
        ld de,(window+6)
mt_1:   push de
        ld de,(window+16)
        srl d
        rr e
        add hl,de
        ld (mo_x),hl
        pop hl
        ld de,(window+18)
        add hl,de
        ld de,13                ; (the title and the menu above, half the line from below)
        add hl,de
        ld (mo_y),hl
        jr mt_2
mt_full: ld hl,(ub_width)
        srl h
        rr l
        ld (mo_x),hl
        ld hl,(ub_height)
        srl h
        rr l
        ld (mo_y),hl
mt_2:   ld a,1
        ld (mo_on),a
        ld (mo_hold),a          ; (the click that took it is not a shot)
mo_back: ld hl,(mo_xat)
        ld bc,(mo_x)
        call mo_put
        ld hl,(mo_yat)
        ld bc,(mo_y)
mo_put: xor a                   ; Banking_WriteWord
        rst #20
        dw #8127
        ret
;; its buttons and its way since the last time, into the queue for the card
mouse:  ld a,(mo_on)
        or a
        ret z
        ld a,(focus)
        or a
        jr z,mo_off
        ld a,(full)
        or a
        jr nz,mo_1
        ld a,(k_held+1)
        bit 5,a                 ; Esc
        jr z,mo_1
mo_off: xor a
        ld (mo_on),a
        ld e,a
        jr mo_keys
mo_1:   rst #20                 ; Device_MouseKeyStatus
        dw #813F
        and 3
        ld e,a
        ld hl,mo_hold
        ld a,(hl)
        or a
        jr z,mo_2
        ld a,e
        or a
        jr z,mo_3
        ld e,0
        jr mo_2
mo_3:   ld (hl),a
mo_2:   call mo_keys
        rst #20                 ; Device_MousePosition
        dw #813C
        push hl
        ld hl,(mo_x)
        ex de,hl
        or a
        sbc hl,de
        pop de
        push hl
        ld hl,(mo_y)
        or a
        sbc hl,de
        pop de
        ld a,h
        or l
        or d
        or e
        ret z
        push de
        call mo_back
        pop hl
        ld a,h
        or l
        ret z
        ld a,(k_held+4)         ; (a joystick that moves the pointer too: its own keys turn)
        and 15
        ret nz
        ld a,h                  ; -127 to 127
        rla
        ld a,l
        jr c,mo_neg
        inc h
        dec h
        jr nz,mo_max
        cp 128
        jr c,mo_send
mo_max: ld a,127
        jr mo_send
mo_neg: inc h
        jr nz,mo_min
        cp 129
        jr nc,mo_send
mo_min: ld a,129
mo_send: ld b,a
        ld c,#F6                ; (ub_port.c: a movement, and then how far)
        ld a,1
        call mo_out
        ld c,b
        xor a
        jr mo_out
mo_keys: ld a,(mo_held)
        xor e
        ld d,a
        ld a,e
        ld (mo_held),a
        ld c,#A3                ; left: shoot
        rr d
        call c,mo_key
        srl e
        ld c,#A2                ; right: open
        rr d
        ret nc
mo_key: ld a,e
        and 1
mo_out: ld hl,(outat)
        ld (hl),c
        inc hl
        ld (hl),a
        inc hl
        ld (outat),hl
        ret
;; a letter was typed (names of saved games, the cheats, Y and N): pressed and let go
typed:  ld a,(live)
        or a
        ret z
        ld a,(msg+4)
        cp 8
        jr z,ty_del
        cp 127
        jr z,ty_del
        cp 32
        ret c
        cp 127
        ret nc
        cp "1"                  ; (1 to 7 are held ones)
        jr c,ty_1
        cp "8"
        ret c
        cp "A"
        jr c,ty_1
        cp "Z"+1
        jr nc,ty_1
        or 32
        jr ty_1
ty_del: ld a,#7F
ty_1:   ld hl,outq
        ld (hl),a
        inc hl
        ld (hl),1
        inc hl
        ld (hl),a
        inc hl
        ld (hl),0
        inc hl
        ld (outat),hl
        jp send
pause:  ld a,(live)
        or a
        ret z
        ld a,#FF                ; (its Pause key)
        jr ty_1
speed:  ld a,(live)
        or a
        ret z
        ld a,#F5                ; (ub_port.c: pictures a second, on and off)
        jr ty_1

;; ---------------------------------------------------------------- the whole screen
;; SymbOS's desktop stops and fills the screen with its colour 0, which the game then shows through (its services 5
;; and 6, on again)
WHITE   equ 0
fscreen: ld a,(ub_can32)
        or a
        ret z
        ld a,(seen)
        or a
        ret z
        ld a,(full)
        or a
        jr nz,fs_off
        ld a,1
        ld (full),a
        ld hl,WHITE             ; that colour as it is (service 3), then black (4): what the game leaves free at its sides
        ld a,3
        call dsk
        ld b,10
fs_2:   push bc
        ld a,(pid)
        ld ixl,a
        ld ixh,DESKTOP
        call ub_wait
        pop bc
        ld a,(msg)
        cp 163
        jr z,fs_3
        djnz fs_2
        jr fs_4
fs_3:   ld hl,(msg+3)
        ld (paper),hl
fs_4:   ld hl,0
        call ink
        ld hl,0
        ld a,5
        call dsk
        call mo_take
fs_1:   xor a                   ; (its slot anew: the colour is another)
        ld (mode),a
        jp resize
fs_off: xor a
        ld (full),a
        ld (mo_on),a
        ld hl,(paper)
        call ink
        ld a,6
        call dsk
        jr fs_1
ink:    ld (msg+3),hl           ; the colour WHITE is HL now
        ld a,WHITE
        ld (msg+2),a
        ld a,4
        ld (msg+1),a
        jr dsk_1
dsk:    ld (msg+1),a
        ld (msg+2),hl
dsk_1:  ld a,48
        ld (msg),a
        jp ub_send
;; the overlay, when the whole screen is the game's: from the desktop's corner in the V9990's image
f_put:  ld hl,(over)
        ld de,(ub_orgx)
        add hl,de
        ld (ub_ovx),hl
        ld hl,(over+2)
        ld de,(ub_orgy)
        add hl,de
        ld (ub_ovy),hl
        ld a,(ub_flags)
        or 128                  ; (without the pointer)
        jp ub_put

;; ---------------------------------------------------------------- the card's program
status: call ub_lock            ; -> stat, 12 bytes
        ld a,#7D                ; PROG_STATUS
        call cmd
        call card
        ld hl,stat
        ld bc,UB_P_RES
        ld e,12
su_r:   in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,su_r
        jp ub_unlock
card:   ld de,300               ; until the card has done what it was sent
cr_1:   ld bc,UB_P_STAT
        in a,(c)
        rra
        ret nc
        dec de
        ld a,d
        or e
        jr nz,cr_1
        jp idle
one:    call card               ; its one byte of result, Z: 0
        ld bc,UB_P_RES
        in a,(c)
        or a
        ret

;; what the card lacks comes from the program's folder; then the game starts
begin:  ld hl,tries
        inc (hl)
        ld a,(hl)
        cp 4
        ld hl,s_nocard
        jp nc,none
        call status
        ld a,(stat+1)
        rra
        jr nc,be_prog
        rra
        jr c,again
        ld hl,n_wad
        ld a,1
        jr be_file
be_prog: ld hl,n_prog
        xor a
be_file: push af
        push hl
        ld hl,folder
        ld de,path
        call copy
        pop hl
        call copy
        xor a
        ld (de),a
        pop af
        jp put_file

again:  call halted
        call ub_lock
        ld a,#7A                ; PROG_OPEN n letters
        call cmd
        ld hl,args
        ld a,(hl)
        inc hl
        ld e,a
        push af
        call op
        pop af
        or a
        call nz,opblk
        call one
        push af
        call ub_unlock
        pop af
        ld hl,s_nocard
        jp z,none
        ld a,1
        ld (live),a
        xor a
        ld (tries),a
        ld (seen),a
        ld (mode),a
        ld hl,k_held
        ld b,KFULL
ag_1:   ld (hl),0
        inc hl
        djnz ag_1
        ld hl,s_start
        call say
        jp resize

look:   ld a,(live)
        or a
        ret z
        call status
        ld a,(stat)
        cp 3
        ld hl,s_ended
        jr z,lk_end
        cp 4
        ld hl,s_wrong
        jr z,lk_end
        or a
        ld hl,s_lost
        jr z,lk_end
        ld a,(seen)
        or a
        ret nz
        ld hl,(stat+2)          ; its first pictures are there
        ld a,h
        or a
        jr nz,lk_1
        ld a,l
        cp 3
        ret c
lk_1:   ld a,1
        ld (seen),a
        ld hl,(k_text)
        call say
        ld a,(ub_can32)
        or a
        ret z
        call ub_lock
        call reveal
        jp ub_unlock
lk_end: push hl
        ld a,(full)
        or a
        call nz,fs_off
        call halted
        pop hl
none:   push hl                 ; no game in the window now: black
        ld a,(c_all+4)
        ld (c_pic+4),a
        xor a
        ld (mode),a
        call place
        pop hl
        call say
        ld b,-1
        jp ub_redraw

halted: ld a,(live)
        or a
        ret z
        xor a
        ld (live),a
        ld (seen),a
        ld (mo_on),a
        ld (mo_held),a
        call ub_lock
        ld a,#7E                ; PROG_CTRL 0
        call cmd
        xor a
        call op
        call hide
        jp ub_unlock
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


;; ---------------------------------------------------------------- a file into the card's flash
;; path's; A: 0 a program, 1 the data. The game stops
put_file:
        ld (what),a
        call halted
        call close
        ld a,18                 ; File_Open
        ld hl,path
        call file
        ld hl,s_nofile
        jp c,pf_no
        ld (handle),a
        ld hl,0
        ld (fx),hl
        ld (fy),hl
        ld a,22                 ; File_Pointer, from its end: how long is it?
        ld bc,2
        call file
        jr c,pf_bad
        ld hl,(msg+10)
        ld (size),hl
        ld hl,(msg+12)
        ld (size+2),hl
        ld hl,0
        ld (fx),hl
        ld (fy),hl
        ld (sent),hl
        ld a,22
        ld bc,0
        call file
        jr c,pf_bad
        call ub_lock
        ld a,(what)             ; PROG_PUT what 4 size
        ld hl,4
        call put
        ld hl,size
        ld e,4
        call opblk
        call one
        push af
        call ub_unlock
        pop af
        ld hl,s_large
        jp z,pf_no
        ld a,1
        ld (job),a
        call place
        ld a,(what)
        or a
        ld hl,s_put0
        jr z,pf_1
        ld hl,s_put1
pf_1:   call say
        ld b,-1
        jp ub_redraw
pf_bad: ld hl,s_read
pf_no:  push hl
        call close
        pop hl
        jp none
close:  xor a
        ld (job),a
        ld a,(handle)
        cp 255
        ret z
        ld a,19
        call file
        ld a,255
        ld (handle),a
        ret
put:    push hl                 ; PROG_PUT A, HL bytes: its start
        push af
        ld a,#7F
        call cmd
        pop af
        call op
        pop hl
        jp op16
;; the next piece of it
store:  ld a,(eof)
        or a
        jp nz,so_end
        ld bc,BUF
        call read               ; HL: how many
        jr c,so_err
        ld de,(bufat)
so_1:   ld a,h                  ; 2048 at a time (the card's queue has 4096)
        or l
        jr z,so_4
        push hl
        ld bc,2048
        or a
        sbc hl,bc
        jr nc,so_3
        pop bc
        push bc
        ld hl,0
so_3:   ex (sp),hl              ; on the stack the rest
        push de
        push bc
        call ub_lock
        ld a,2
        pop hl
        push hl
        call put
        pop de
        pop hl
        call bytes
        push hl
        call one
        push af
        call ub_unlock
        pop af
        pop de
        pop hl
        jr nz,so_1
        ld hl,s_flash
        jr so_no
so_4:   ld hl,(sent)            ; (in 8 KB)
        inc hl
        ld (sent),hl
        jp progress
so_err: ld hl,s_read
so_no:  push hl
        call finish
        pop hl
        jp pf_no
finish: call ub_lock            ; PROG_PUT 3
        ld a,3
        ld hl,0
        call put
        call one
        push af
        call ub_unlock
        pop af
        ret
so_end: call finish
        ld hl,s_flash
        jp z,pf_no
        call close
        xor a
        ld (eof),a
        call place
        ld b,-1
        call ub_redraw
        jp begin                ; (what is missing still, or the game)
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

;; the window has another size, the picture as large as it can be, in the middle
resize: call place
        ld a,(ub_can32)
        or a
        jp z,rs_free
        ld a,(live)
        or a
        jp z,rs_draw
        call ub_lock
        ld hl,(pw)              ; a slot with lines that long; over 512 half as long, each dot twice (the game has 320 across,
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
rs_0:   ld a,(full)
        or a
        ld a,WHITE
        jr z,rs_6
        ld (ub_keycol),a
rs_6:   ld a,(ub_keycol)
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
        call show_it            ; and drawn at that size first: two pictures
        call ub_unlock
        call status
        ld a,(stat+2)
        ld c,a
        ld b,25
rs_4:   push bc
        rst #30
        call status
        pop bc
        ld a,(stat+2)
        sub c
        cp 3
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
        ld a,(full)
        or a
        ret nz
        ld b,-1
        jp ub_redraw
rs_free: ld a,(live)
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
        ld a,(full)
        or a
        jp nz,f_put
        ld hl,#7000             ; (ub_follow sends it)
        ld (ub_ovx),hl
        ld hl,window
        jp ub_follow
show_it:
        ld a,#7B                ; PROG_SHOW slot mode w h address address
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
        ld de,212*4/3           ; its dots together are 4 wide, 3 high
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
place:  ld hl,(ub_width)        ; the room there is: the whole screen
        ld (room_w),hl
        ld hl,(ub_height)
        ld a,(full)
        or a
        jr nz,pl_2
        ld hl,(window+16)       ; or the window's contents, without the bar
        ld (room_w),hl
        ld hl,(window+18)
        ld de,BAR
        or a
        sbc hl,de
pl_2:   ld (room_h),hl
        ld hl,(window+16)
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
        ld de,(room_w)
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
        ld de,(room_w)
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
        ld hl,TRACK_X
        ld (c_done+6),hl
        ld hl,TRACK_X-5
        ld (c_time+10),hl
        ld a,(col_done)
        ld (c_done+4),a
        ld a,(col_rest)
        ld (c_rest+4),a
        ld a,(job)              ; the line is for files only: else the words have all of the bar
        or a
        ret nz
        ld hl,(window+16)
        ld bc,4
        or a
        sbc hl,bc
        ld (c_time+10),hl
        ld hl,1
        ld (c_done+6),hl
        ld (c_rest+6),hl
        ld (c_rest+10),hl
        ld a,(c_bar+4)
        ld (c_done+4),a
        ld (c_rest+4),a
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


;; the line: how much of the file is there
progress:
        ld hl,(size+1)          ; size / 8192
        ld a,(size+3)
        ld b,5
pg_1:   srl a
        rr h
        rr l
        djnz pg_1
        inc hl
        push hl
        ld de,(sent)
        ld bc,(track)
        call mul
        pop bc
        call div
        ld de,(c_done+10)
        or a
        sbc hl,de
        ret z
        ret c
        add hl,de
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
        ld a,(full)
        or a
        ret nz
        ld b,2                  ; (the bar under it too: a longer text may have been there)
        call ub_redraw
        ld b,3
        call ub_redraw
        ld b,4
        call ub_redraw
        ld b,5
        jp ub_redraw
copy:   ld a,(hl)
        ld (de),a
        or a
        ret z
        inc hl
        inc de
        jr copy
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
about:  ld hl,box_about
        jp ub_about
ask_wad: ld hl,"a"*256+"w"           ; which files the file window shows
        ld a,"d"
        ld b,1
        jr as_1
ask_prog: ld hl,"b"*256+"u"
        ld a,"p"
        ld b,0
as_1:   ld (mask),hl
        ld (mask+2),a
        ld a,b
        ld (asked),a
        ld hl,mask              ; (it fills in path)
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
        jp nz,events
        xor a
        ld (tries),a
        ld a,(asked)
        call put_file
        jp events

quit:   ld a,(full)
        or a
        call nz,fs_off
        call halted
        call close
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
        ex de,hl                ; and as high as 4:3 is there
        ld bc,192
        call mul                ; w x 256 x 3 / 4 / aspect
        ld bc,(aspect)
        call div
        ld bc,BAR
        add hl,bc
        ld (window+10),hl
        ld (window+18),hl
        ld a,(ub_can32)         ; (no V9990 desktop: the game is on HDMI, and this only a small window for its menus)
        or a
        jr nz,se_4
        ld hl,BAR+30
        ld (window+10),hl
        ld (window+18),hl
        ld hl,s_keyh
        ld (k_text),hl
se_4:   ld hl,(ub_width)
        ld (window+24),hl
        ld hl,(ub_height)
        ld (window+26),hl
        ld a,(ub_ncol)          ; the bar's colours: 16, or 4
        cp 16
        jr z,se_3
        ld a,128+1
        ld (c_all+4),a
        ld (c_pic+4),a
        ld (col_rest),a
        ld a,128
        ld (c_bar+4),a
        ld a,128+3
        ld (col_done),a
se_3:   ld a,(ub_free)
        or a
        call nz,ub_hdmi16
        ld de,(aspect)          ; ratio, width / height x 1024 = 4 / 3 x aspect / 256 x 1024
        ld bc,1333
        call mul
        ld bc,250
        call div
        ld (ratio),hl
        jp place

        include "ubsym.inc"

winid:  db 0
handle: db 255
live:   db 0                    ; 1: a game is running
seen:   db 0                    ; 1: its first picture is there
focus:  db 1                    ; 1: the keys are this window's
job:    db 0                    ; 1: a file is on its way to the card
what:   db 0                    ; 0: a program, 1: its data
asked:  db 0
eof:    db 0
mode:   db 0                    ; the slot's: dots a line
beat:   db 5
tries:  db 0                    ; how often begin was here
col_done: db 128+2
col_rest: db 128+13
want:   dw 0
when:   dw 0
fx:     dw 0
fy:     dw 0
size:   dw 0,0                  ; the file's
sent:   dw 0
shape:  dw 1333
aspect: dw 0
ratio:  dw 0
pw:     dw 0                    ; the picture in the window
ph:     dw 0
room_h: dw 0
room_w: dw 0
paper:  dw #0FFF
full:   db 0                    ; 1: the whole screen is the game's
k_f0:   db 0
shifts: db 0                    ; b0 Shift, b1 Control
mo_ok:  db 0                    ; 1: where the pointer's place is kept is known
mo_on:  db 0                    ; 1: the mouse is the game's
mo_hold: db 0
mo_held: db 0                   ; the buttons held
mo_x:   dw 0
mo_y:   dw 0
mo_xat: dw 0
mo_yat: dw 0
k_fp:   db 0
drw:    dw 0                    ; its drawing's dots across
track:  dw 8
over:   dw 0,0,0,0
        db 0
stat:   defs 12,0
bufat:  dw 0                    ; BUF bytes
outat:  dw 0
outq:   defs 6*KFULL*2+8,0
k_held: defs KFULL,0
;; the keys that are held: their numbers on the CPC's keyboard, then in the game (doomkeys.h)
k_scan: db 0,2,8,1,23,47        ; up down left right Control Space
        db 21,9,71,63,18,66     ; Shift Copy Z X Return Esc
        db 68,64,65,57,56,49    ; Tab 1 2 3 4 5
        db 48,41,13,14,5,20     ; 6 7 f1 f2 f3 f4
        db 72,73,74,75,76,77    ; joystick 1
        db 12,4,10,11,3,6       ; f5 f6 f7 f8 f9 Enter
        db 69,54,62,61,58,53    ; a-f (only when the whole screen is the game's: else the window is told what was typed)
        db 52,44,35,45,37,36    ; g-l
        db 38,46,34,27,67,50    ; m-r
        db 60,51,42,55,59,63    ; s-x
        db 43,71,40,33,32,79    ; y z 8 9 0 Del
        db #AD,#AF,#AC,#AE,#A3,#A2      ; ... shoot, open
        db #B6,#B8,#A0,#A1,13,27        ; run, sideways, a step left, right
        db 9,"1","2","3","4","5"
        db "6","7",#BB,#BC,#BD,#BE      ; F1 help F2 save F3 load F4 sound
        db #AD,#AF,#AC,#AE,#A2,#A3      ; its buttons: 2 opens, 1 shoots
        db #BF,#C0,#C1,#C2,#C3,13       ; F5 detail F6 quick save F7 end F8 messages F9 quick load
        db "a","b","c","d","e","f","g","h","i","j","k","l","m","n","o","p","q","r"
        db "s","t","u","v","w","x","y","z","8","9","0",#7F

;; ================================================================ data
data_start:
        db 0
t_title: db "DOOM",0
t_file: db "File",0
t_play: db "Game",0
t_wad:  db "Put a WAD on the card...",0
t_prog: db "Put a game on the card...",0
t_about: db "About...",0
t_quit: db "Quit",0
t_again: db "Start again",0
t_pause: db "Pause / go on",0
t_full: db "Whole screen  f0",0
t_speed: db "Speed on / off  f.",0
s_start: db "Starting...",0
s_keys: db "Ctrl fire  Space open  Shift run  Esc menu  Click: mouse",0
s_keyh: db "On HDMI. Ctrl fire Space open Esc menu Click: mouse",0
k_text: dw s_keys
s_put0: db "Copying the game...",0
s_put1: db "Copying the WAD, once...",0
s_nofile: db "DOOM.UBP and DOOM.WAD go beside this program",0
s_read: db "The file cannot be read",0
s_large: db "That WAD is too large for the card (11 MB)",0
s_room: db "No free window slot",0
s_flash: db "The card could not store it",0
s_nocard: db "The card did not take DOOM.UBP (too old?)",0
s_ended: db "The game has ended. Game: Start again",0
s_wrong: db "The game stopped with an error",0
s_lost: db "The card was needed for something else",0
t_a1:   db "DOOM on the Ultraboost card",0
t_a2:   db "Engine: id Software, doomgeneric (GPL)",0
t_a3:   db "Games and WAD: yours, in the card's flash",0
t_n1:   db "DOOM needs an Ultraboost",0
t_n2:   db "card with coprocessor",0
t_n3:   db "version 2.14 or later.",0
n_prog: db "doom.ubp",0
n_wad:  db "doom.wad",0
args:   db 0
        defs 62,0
folder: defs 210,0
buffer: db 0                    ; and the memory after it. (An address past the end of this would be moved with the transfer
                                ; area: what is there has its place worked out: bufat)
;; ================================================================ transfer: what the desktop reads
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
t_time: dw s_start
        db 128+4+8,0
m_main: dw 2
        dw 5,t_file,m_file,0, 5,t_play,m_play,0
m_file: dw 6
        dw 1,t_wad,20,0, 1,t_prog,21,0, 8,0,0,0, 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
m_play: dw 4
        dw 1,t_again,10,0, 1,t_pause,11,0, 1,t_full,12,0, 1,t_speed,13,0
box_about: dw t_a1,6,t_a2,6,t_a3,6
box_none: dw t_n1,6,t_n2,6,t_n3,6
t_name: db "DOOM",0
icon:   incbin "gen/doom8.bin"
mask:   db "wad",0
path:   defs 256,0
        defs 160,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
