;; ubdesk.asm - ULTRABOOST DESKTOP for SymbOS: a picture of 32768 colours behind the V9990's desktop
;;
;; SymbOS's own background is made one plain colour (UB_KEY, in its memory only: SYMBOS.INI stays as it is) and the card
;; shows the picture on HDMI wherever that colour is (OVERLAY slot 3). Icons, windows, menus and the task bar are
;; SymbOS's as ever, in its 16 colours. Leaving the program brings the old background back.
;; A picture is a JPEG, PNG, GIF or BMP, which the card decodes and draws to cover the desktop (ubpic.inc), or a .UBW
;; (make_wallpaper.py): "UBWALL1",0, then 30 times 8 lines of 512 dots: their 4096 low bytes, then the 4096 high ones
;; (G5 R5 B5). The first is the one named after the program (ubdesk.exe holiday.jpg), else the one kept (File, Keep: its
;; path is in UBDESK.CFG beside the program), else UBDESK.UBW beside the program.
;; It is a service for other programs too: ubserv.inc says what they can send it, and how. Closing the window leaves it
;; running, as the icon in the task bar: a click brings the window back. File, Quit ends it.
;; ubdesk.exe -b [picture]: with no window; -s: nor a picture. Started again, it hands over to the one that is there.

UB_NEED equ #020C
BUF     equ 8192

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
myname: db "Ultraboost Desktop"
        defs 24-18,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, BUF, 0            ; (the file, a piece at a time)
        defs 26,0
app_id: db 0,2
        incbin "gen/icon8.bin"
        incbin "gen/icon24.bin"

start:  ld hl,data_start-1      ; the command line is straight after the code: the program's path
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
st_2:   ld (sep),a
        push hl
        xor a
        ld (de),a
        ld hl,buffer
        ld (bufat),hl
        ld hl,path              ; .exe -> .cfg, and .ubw
        push de
        ld de,cfgpath
        ld bc,250
        ldir
        pop hl
        push hl
        ld de,cfgpath-path-3
        add hl,de
        ld de,ext_cfg
        call three
        pop hl
        push hl
        ld de,-3
        add hl,de
        ld de,ext
        call three
        pop de                  ; the program's folder in path ends where?
        pop hl
        ld a,(sep)
        cp 32
        jr nz,st_def
st_sp:  inc hl
        ld a,(hl)
        cp 32
        jr z,st_sp
        or a
        jr z,st_def
        cp "-"
        jr nz,st_nam
        inc hl
        ld a,(hl)
        or 32
        ld (quiet),a
        jr st_sp
st_nam: ld (named),a
        inc hl                  ; a whole path (with a drive), or one beside the program?
        ld a,(hl)
        dec hl
        cp ":"
        jr z,st_abs
        ld a,(hl)
        cp 92                   ; a backslash
        jr z,st_abs
st_dir: dec de
        ld a,(de)
        cp 92
        jr z,st_fol
        cp "/"
        jr z,st_fol
        cp ":"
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
st_def: ld a,"-"                ; is there one already? (Not this one: it goes by another name meanwhile)
        ld (myname),a
        call serv_find
        ld a,"U"
        ld (myname),a
        jr nc,st_own
        ld a,(named)            ; then that one does it
        or a
        ld a,SERV_WALL
        jr nz,st_tel
        ld a,(quiet)
        or a
        jp nz,ub_quit
        ld a,SERV_SHOW
st_tel: ld hl,path
        ld (msg+1),hl
        ld hl,app_bank
        ld l,(hl)
        ld h,0
        ld (msg+3),hl
        call serv_call
        jp ub_quit
st_own: call ub_check
        jr nc,none
        call ub_desktop
        ld a,(ub_can32)
        or a
        jr nz,st_3
none:   call ub_unlock
        ld a,(quiet)
        or a
        ld hl,box_none
        call z,ub_infobox
        jp ub_quit
st_3:   ld a,1                  ; the card's engine for SymbOS
        call ub_engine
        ld a,UB_KEY
        ld (ub_keycol),a
        ld a,3
        ld (ub_slotno),a
        call ub_unlock
        ld e,5                  ; the background as it is set
        call config
        ld a,(cfg)
        ld (old),a
        cp UB_KEY               ; (this program ended without putting it back: a plain dark blue then)
        jr nz,st_4
        ld a,5
        ld (old),a
st_4:   call tray
        ld a,(quiet)
        or a
        call z,appear
        ld a,(quiet)
        cp "s"
        ld hl,s_off
        ld (t_state),hl
        jr z,events
        ld a,(named)
        or a
        call z,recall
        call load

events: ld a,(pid)
        ld ixl,a
        ld ixh,-1
        call ub_wait
        ld a,ixl
        rra
        jp nc,events
        ld a,ixh
        ld (sender),a
        ld a,(msg)
        or a
        jp z,quit
        cp 159
        jp z,chosen
        cp 170                  ; the icon in the task bar
        jr z,ev_icon
        cp 162
        jr z,ev_win
        sub 224                 ; another program's question
        cp 8
        jp c,serve
        jp events
ev_icon: call appear
        jp events
ev_win: ld a,(msg+2)
        cp 5                    ; the close button: it goes on behind its icon, if it has one
        jp z,ev_shut
        cp 6
        jp nz,events
        ld a,(msg+8)
        cp 1
        jr z,about
        cp 2
        jp z,quit
        cp 10
        jp z,open
        cp 12
        jr z,ev_keep
        cp 11
        jp nz,events
        ld a,(on)               ; the picture off, or on again
        or a
        jr z,again
        call old_back
        jp events
ev_keep: call keep
        jp events
ev_shut: ld a,(tray_ok)
        or a
        jp z,quit
        call vanish
        jp events
again:  ld a,(have)
        or a
        call nz,show
        jp events
about:  ld hl,box_about
        call ub_about
        jp events
;; ---------------------------------------------------------------- the service: other programs' questions
;; A: which (its number - 224). Each answer: the number + 8, the status, what else it says
serve:  ld (asked),a
        ld hl,msg
        ld de,question
        ld bc,14
        ldir
        ld hl,answer
        ld de,answer+1
        ld bc,13
        ld (hl),0
        ldir
        ld l,a
        ld h,0
        add hl,hl
        ld de,services
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld hl,sv_done
        push hl
        ex de,hl
        jp (hl)
sv_done: ld (answer+1),a        ; (A: the status)
        ld a,(asked)
        add a,232
        ld (answer),a
        ld b,100                ; (a program that never looks does not hold up the others)
sv_1:   push bc
        ld a,(sender)
        ld ixh,a
        ld a,(pid)
        ld ixl,a
        ld iy,answer
        rst #10
        pop bc
        ld a,ixl
        or a
        jp nz,events
        rst #30
        djnz sv_1
        jp events
services:
        dw sv_wall,sv_info,sv_back,sv_open,sv_window,sv_close,sv_tidy,sv_show

;; a picture behind the desktop; if it is none the one before stays, with its path
sv_wall:
        ld hl,path
        ld de,oldpath
        ld bc,250
        push bc
        push de
        push hl
        ldir
        ld de,path
        call fetch
        call load
        pop de
        pop hl
        pop bc
        ld a,(result)
        or a
        ret z
        ldir
        ret
sv_info:
        call ub_lock
        call ub_owners
        ld hl,(ub_ver)
        call ub_unlock
        ld a,h
        ld h,l
        ld l,a
        ld (answer+5),hl
        ld hl,ub_owns
        ld bc,8*256+255         ; (slot 3 is the desktop's own)
si_1:   ld a,(hl)
        inc hl
        inc a
        jr nz,si_2
        inc c
si_2:   djnz si_1
        ld a,c
        ld (answer+4),a
        ld a,(have)
        add a,a
        ld hl,on
        or (hl)
        ld (answer+3),a
        ld a,SERVICE
        ld (answer+2),a
        xor a
        ret
sv_back:
        ld a,(question+1)
        cp 2
        jp z,keep
        or a
        jr z,sb_off
        ld a,(have)
        or a
        ld a,1
        ret z
        call show
        xor a
        ret
sb_off: ld a,(on)
        or a
        call nz,old_back
        xor a
        ret
;; another of the programs beside this one, with the file's name
sv_open:
        ld hl,cfgpath           ; this program's folder
        ld de,runpath
        call copy
so_1:   dec de
        ld a,(de)
        cp 92
        jr z,so_2
        cp "/"
        jr z,so_2
        cp ":"
        jr nz,so_1
so_2:   inc de
        push de
        ld de,buffer
        call fetch
        ld hl,buffer            ; its ending
        ld de,0
so_3:   ld a,(hl)
        inc hl
        or a
        jr z,so_4
        cp "."
        jr nz,so_3
        ld d,h
        ld e,l
        jr so_3
so_4:   ld a,d
        or e
        jr z,so_view
        ld hl,s_ubf
        ld b,3
so_5:   ld a,(de)
        or 32
        cp (hl)
        jr nz,so_view
        inc de
        inc hl
        djnz so_5
        ld hl,s_film
        jr so_6
so_view: ld hl,s_view
so_6:   pop de
        call copy
        ld hl,buffer
so_7:   ld a,(hl)               ; (as far as there is room: SymbOS passes 256 letters on)
        ld (de),a
        or a
        jr z,so_8
        inc hl
        inc de
        push hl
        ld hl,runpath+254
        or a
        sbc hl,de
        pop hl
        jr nz,so_7
        xor a
        ld (de),a
so_8:   ld hl,runpath
        call serv_start
        ld hl,(msg+8)
        ld (answer+2),hl
        ld a,(msg+1)
        ret
;; a window of 32768 colours: the slot is given out in the sender's name
sv_window:
        call ub_lock
        call wi_ask
        jr c,wi_ok
        call ub_tidy
        or a
        call nz,wi_ask
        jr c,wi_ok
        call ub_unlock
        ld hl,0
        ld (answer+2),hl
        ld a,1
        ret
wi_ok:  call ub_unlock
        ld a,(answer+2)
        ld hl,ub_keys
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        ld (answer+9),a
        xor a
        ret
wi_ask: ld a,(sender)
        or 128
        ld bc,UB_P_LOCK
        out (c),a
        ld a,#6E                ; OVERLAY_OPEN
        call cmd
        ld a,(question+1)
        call op
        ld a,(question+2)
        call op
        call idle
        ld hl,answer+2
        ld bc,UB_P_RES
        ld e,7
wi_1:   in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,wi_1
        ld a,(pid)
        or 128
        ld bc,UB_P_LOCK
        out (c),a
        ld a,(answer+2)
        cp 8
        ret
sv_close:
        call ub_lock
        call ub_owners
        ld a,(question+1)
        cp 8
        jr nc,sc_no
        ld e,a
        ld d,0
        ld hl,ub_owns
        add hl,de
        ld a,(sender)
        cp (hl)
        jr nz,sc_no
        ld a,#6C                ; OVERLAY_FREE
        call cmd
        ld a,(question+1)
        call op
        call ub_unlock
        xor a
        ret
sc_no:  call ub_unlock
        ld a,1
        ret
sv_tidy:
        call ub_lock
        ld a,(question+1)
        dec a
        ld a,(sender)
        jr z,st_mine
        ld a,-2
st_mine: call ub_tidy_of
        ld (answer+2),a
        call ub_unlock
        xor a
        ret
sv_show:
        call appear
        xor a
        ret
copy:   ld a,(hl)
        ld (de),a
        or a
        ret z
        inc hl
        inc de
        jr copy
;; the path the question names, from the sender's memory -> DE
fetch:  ld a,(app_bank)
        add a,a
        add a,a
        add a,a
        add a,a
        ld c,a
        ld a,(question+3)
        and 15
        or c
        ld hl,(question+1)
        ld bc,250
        rst #20
        dw #8130
        ret

;; ---------------------------------------------------------------- the window and the icon in the task bar
appear: ld a,(shown)
        or a
        jr z,ap_1
        ld a,(window)
        and 127
        cp 3
        ld a,43                 ; minimised: as it was
        jr z,ap_2
        ld a,40                 ; in front of the others
ap_2:   ld (msg),a
        jp ub_send_win
ap_1:   inc a
        ld (window),a
        ld hl,window
        ld de,group
        call ub_open
        ret nc
        ld a,1
        ld (shown),a
        ret
vanish: xor a
        ld (shown),a
        ld a,46                 ; Window_Close
        ld (msg),a
        jp ub_send_win
tray:   ld a,53                 ; SystrayIcon_Add
        ld (msg),a
        ld a,(app_bank)
        ld (msg+1),a
        ld hl,icon
        ld (msg+2),hl
        xor a
        ld (msg+4),a
        ld a,(pid)
        ld (msg+5),a
        call ub_send
tr_1:   ld a,(pid)
        ld ixl,a
        ld ixh,DESKTOP
        call ub_wait
        ld a,(msg)
        cp 169
        jr nz,tr_1
        ld a,(msg+1)
        rra
        ret c                   ; (no room there)
        ld a,(msg+2)
        ld (tray_id),a
        ld a,1
        ld (tray_ok),a
        ret
;; the path of the picture that is there -> UBDESK.CFG, for the next time. A: 0, or 1 it could not be written
keep:   xor a                   ; (the file's attributes)
        ld (handle),a
        ld hl,cfgpath
        ld a,17                 ; File_New
        ld bc,0
        call file
        ld hl,s_nokeep
        jr c,ke_1
        ld (handle),a
        ld hl,path
        ld bc,250
        ld a,21                 ; File_Output
        call file
        push af
        call close
        pop af
        ld hl,s_nokeep
        jr c,ke_1
        ld hl,s_kept
        call say
        xor a
        ret
ke_1:   call say
        ld a,1
        ret
recall: ld hl,cfgpath           ; and back. None: the path stays UBDESK.UBW
        ld a,18
        call file
        ret c
        ld (handle),a
        ld bc,250
        call read
        call close
        ld a,(msg+4)            ; (all of it, and something in it?)
        ld hl,buffer
        ld a,(hl)
        cp 33
        ret c
        ld de,path
        ld bc,250
        ldir
        ret
three:  ld b,3
th_1:   ld a,(de)
        ld (hl),a
        inc hl
        inc de
        djnz th_1
        ret
;; SymbOS's own file window
open:   ld hl,msg
        ld (hl),31
        ld de,6
        add hl,de
        ld a,(app_bank)
        ld (hl),a
        inc hl
        ld (hl),8
        ld hl,mask
        ld (msg+8),hl
        ld hl,100
        ld (msg+10),hl
        ld hl,5000
        ld (msg+12),hl
        call ub_system
        jp events
chosen: ld a,(msg+1)
        inc a
        jr nz,ch_1
        ld a,(msg+2)            ; it is open: in front of this window until it is closed
        ld (window+51),a
        jp events
ch_1:   dec a
        call z,load
        jp events

quit:   ld a,(on)
        or a
        call nz,old_back
        ld a,(tray_ok)
        or a
        ld a,54                 ; SystrayIcon_Remove
        ld (msg),a
        ld a,(tray_id)
        ld (msg+1),a
        call nz,ub_send
        jp ub_quit

;; ---------------------------------------------------------------- the picture
;; the file at path into card memory, then shown
load:   ld hl,s_load
        call say
        ld a,1                  ; (result: 0 done, 1 no such file, 2 not a picture)
        ld (result),a
        ld a,18                 ; File_Open
        ld hl,path
        call file
        ld hl,s_nofile
        jp c,say
        ld (handle),a
        ld a,2
        ld (result),a
        ld bc,8
        call read
        jp c,lo_bad
        ld hl,buffer            ; its first bytes
        ld de,magic
        ld b,8
lo_1:   ld a,(de)
        cp (hl)
        jp nz,decode            ; not a .UBW: the card looks what it is
        inc hl
        inc de
        djnz lo_1
        ld hl,UB_BEHIND and #FFFF
        ld (to),hl
        ld b,30
lo_2:   push bc
        ld bc,BUF
        call read
        jr c,lo_bad2
        call ub_lock
        ld hl,buffer
        ld a,UB_BEHIND/65536
        call plane
        ld a,UB_BEHIND/65536+4
        call plane
        call ub_unlock
        ld hl,(to)
        ld de,4096
        add hl,de
        ld (to),hl
        jr nc,lo_3              ; (into the next 64K)
        ld a,(to+2)
        inc a
        ld (to+2),a
lo_3:   pop bc
        djnz lo_2
        xor a
        ld (to+2),a
        call close
        ld a,1
        ld (have),a
        jp show
lo_bad2:
        pop bc
        xor a
        ld (to+2),a
lo_bad: call close
        ld hl,s_bad
        jp say
;; any other: decoded by the card, then drawn to cover all of the desktop, 512 dots across at the most
decode: ld hl,path
        call pic_load
        jr c,lo_bad
        ld a,10                 ; (looked at for so long: 1/50 s each)
de_1:   push af
        call pic_feed
        pop bc
        jr nc,de_2
        ld b,11
de_2:   ld a,(pnum)
        or a
        jr z,lo_bad
        ld a,(pst+1)
        and 63
        cp 6
        jr z,lo_bad
        cp 3
        jr nc,de_3
        push bc
        rst #30
        pop af
        jr de_1
de_3:   ld hl,(ub_width)        ; the desktop in dots of the drawing: over 512 half as many, each twice
        ld de,513
        or a
        sbc hl,de
        add hl,de
        jr c,de_4
        srl h
        rr l
de_4:   ld (pd_w),hl
        ld (pd_to+4),hl
        ld hl,(ub_height)
        ld (pd_w+2),hl
        ld (pd_to+6),hl
        ex de,hl                ; its height in dots as wide as its own
        call ub_aspect
        call mul256
        ld (sqh),hl
        ld de,(pst+10)          ; of the picture all its height, and so much of its width?
        ld bc,(ub_width)
        call mul
        ld bc,(sqh)
        call div
        ld de,(pst+8)
        ld bc,(pst+10)
        push hl
        or a
        sbc hl,de
        pop hl
        jr c,de_5
        ex de,hl                ; more than there is: all its width, and so much of its height
        push hl
        ex de,hl
        ld bc,(sqh)
        call mul
        ld bc,(ub_width)
        call div
        ld b,h
        ld c,l
        pop hl
de_5:   ld a,b
        or c
        jr nz,de_6
        inc bc
de_6:   ld a,h
        or l
        jr nz,de_7
        inc hl
de_7:   ld (pd_from+4),hl
        ld (pd_from+6),bc
        ex de,hl                ; the middle of it
        ld hl,(pst+8)
        or a
        sbc hl,de
        srl h
        rr l
        ld (pd_from),hl
        ld hl,(pst+10)
        or a
        sbc hl,bc
        srl h
        rr l
        ld (pd_from+2),hl
        ld a,UB_BD16W
        ld (pdraw),a
        ld hl,UB_BEHIND and #FFFF
        ld (pd_at),hl
        ld a,UB_BEHIND/65536
        ld (pd_at+2),a
        call ub_lock
        call pic_draw
        call ub_unlock
de_8:   rst #30
        call pic_look
        jp nz,lo_bad
        ld a,(pst+1)
        rla
        jr c,de_8
        xor a                   ; (its memory is anyone's now)
        call pic_ctrl
        ld a,1
        ld (have),a
        jp show
;; 4096 bytes from HL to the card, at A:(to) (+ the 64Ks gone by)
plane:  ld (half),a
        ld e,a
        ld a,(to+2)
        add a,e
        ld e,a
        push hl
        call idle
        ld a,#80                ; MEM_WRITE address count
        call cmd
        ld hl,(to)
        call op16
        ld a,e
        call op
        ld hl,4096-1024         ; (in two: the card's queue holds 4096)
        call op16
        pop hl
        ld e,12
        call pages
        push hl
        call idle
        ld a,#80
        call cmd
        ld hl,(to)
        ld bc,4096-1024
        add hl,bc
        call op16
        ld a,(to+2)
        ld c,a
        ld a,(half)
        add a,c
        call op
        ld hl,1024
        call op16
        pop hl
        ld e,4
pages:  ld bc,UB_P_DATA         ; E x 256 bytes from HL
pg_1:   ld d,64
pg_2:   repeat 4
        inc b                   ; (OUTI counts B down first)
        outi
        rend
        dec d
        jr nz,pg_2
        dec e
        jr nz,pg_1
        ret

;; BC bytes of the file into the buffer; carry: not all there
read:   ld (want),bc
        ld a,20                 ; File_Input
        ld hl,buffer
        call file
        ret c
        ld hl,(msg+4)
        ld de,(want)
        or a
        sbc hl,de
        ret z
        scf
        ret
close:  ld a,19
        call file
        push af
        ld a,255
        ld (handle),a
        pop af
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
        ld a,26
        ld (msg),a
        ld a,(handle)
        ld (msg+3),a
        ld a,(app_bank)
        ld (msg+6),a            ; E: the bank to read to
        jr z,fi_2
        ld (msg+11),a           ; IXH: the path's
fi_2:   call ub_system
fi_1:   ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ld a,(msg)
        cp 154
        jr nz,fi_1
        ld hl,(msg+2)
        ld a,l
        rra                     ; the carry
        ld a,h
        ret

show:   xor a
        ld (result),a
        call ub_lock
        ld hl,(ub_width)        ; dots half as wide (1024 across): each twice
        ld a,6
        ld bc,512
        or a
        sbc hl,bc
        jr z,sw_1
        jr c,sw_1
        inc a
sw_1:   or 16                   ; (it scrolls with a virtual desktop)
        ld (over+2),a
        ld hl,(ub_orgx)
        ld (over+3),hl
        ld hl,(ub_orgy)
        ld (over+5),hl
        ld a,#6A                ; OVERLAY
        call cmd
        ld hl,over
        ld e,14
        call opblk
        call ub_unlock
        ld a,128+UB_KEY         ; (b7: one of 16 colours, else one of 4)
        call back
        ld a,1
        ld (on),a
        ld hl,s_on
        jr say
old_back:
        ld a,(old)
        call back
        call ub_lock
        ld a,#6A                ; the slot off
        call cmd
        ld hl,off
        ld e,14
        call opblk
        call ub_unlock
        xor a
        ld (on),a
        ld hl,s_off
        jr say
;; SymbOS's background: A 0-15 a colour, -1 its picture
back:   ld (cfg),a
        ld e,6
        call config
        ld a,28                 ; System_Configuration: the background again, as it is set now
        ld (msg),a
        ld a,2
        ld (msg+1),a
        jp ub_system
config: ld hl,#8103             ; System_Information: E 5 read, 6 write, one byte
        ld d,1
        ld ix,cfg
        ld iy,196-163
        rst #28
        ret
;; HL: the line in the window
say:    ld (t_state),hl
        ld a,(shown)
        or a
        ret z
        ld b,1
        jp ub_redraw

        include "ubsym.inc"
        include "ubpic.inc"
        include "ubserv.inc"

SERVICE equ 1                   ; its version (SERV_INFO)
sender: db 0
asked:  db 0
result: db 0
quiet:  db 0                    ; "b" or "s": no window
shown:  db 0
tray_ok: db 0
tray_id: db 0
s_ubf:  db "ubf"
s_film: db "ubfilm.exe ",0
s_view: db "ubview.exe ",0

have:   db 0
on:     db 0
old:    db 0
handle: db 255
named:  db 0
sep:    db 0
fx:     dw 0
fy:     dw 0
sqh:    dw 0
bufat:  dw 0
want:   dw 0
to:     dw 0
        db 0
half:   db 0
winid:  db 0
ext:    db "ubw"
ext_cfg: db "cfg"
magic:  db "UBWALL1",0
over:   db 3,UB_KEY,6
        dw 0,0,1024,240
        dw UB_BEHIND and #FFFF
        db UB_BEHIND/65536
off:    db 3,255,0
        dw 0,0,0,0,0
        db 0

data_start:
        db 0
t_title: db "Ultraboost Desktop",0
t_file: db "File",0
t_open: db "Open picture...",0
t_onoff: db "Picture on / off",0
t_keep: db "Keep for the next time",0
t_about: db "About...",0
t_quit: db "Quit",0
s_load: db "Loading the picture...",0
s_nofile: db "No picture: File, Open",0
s_bad:  db "Not a picture it can show",0
s_kept: db "Kept for the next time",0
s_nokeep: db "It could not be written",0
s_on:   db "32768 colours behind the desktop",0
s_off:  db "SymbOS's own background",0
t_help: db "Close it: the picture stays",0
t_a1:   db "Ultraboost Desktop",0
t_a2:   db "A 32768 colour picture behind",0
t_a3:   db "SymbOS's desktop, on HDMI.",0
t_n1:   db "This needs the V9990 desktop of an",0
t_n2:   db "Ultraboost card (symg9k) and",0
t_n3:   db "coprocessor 2.12 or later.",0
buffer: db 0                    ; (and the memory after it: BUF)

trans_start:
        db 0
msg:    defs 14,0
        defs 2,0                ; (a file function's answer writes one byte more)
question: defs 14,0
answer: defs 14,0
window: db 1
        dw 1+4+16+32
        db 0
        dw 180,60, 170,28, 0,0, 170,28, 170,28, 170,28
        dw icon,t_title,0,m_main,group,0,0
        defs 9+1+140,0
group:  db 3,0
        dw controls,0,0
        db 0,0
        defs 4,0
        db 0,0
controls:
        dw 0
        db 0,-1
        dw 0, 0,0,170,28,0
        dw 1
        db 1,-1
        dw t_state, 5,4,160,8,0
        dw 2
        db 1,-1
        dw t_line, 5,15,160,8,0
t_state: dw s_load
        db 128+4,0
t_line: dw t_help
        db 128+4,0
m_main: dw 1
        dw 5,t_file,m_file,0
m_file: dw 7
        dw 1,t_open,10,0, 1,t_onoff,11,0, 1,t_keep,12,0, 8,0,0,0, 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
box_about: dw t_a1,6,t_a2,6,t_a3,6
box_none: dw t_n1,6,t_n2,6,t_n3,6
icon:   incbin "gen/icon8.bin"
cfg:    db 0
mask:   db "*  ",0
path:   defs 256,0
cfgpath: defs 256,0
oldpath: defs 256,0
runpath: defs 256,0
        defs 256,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
