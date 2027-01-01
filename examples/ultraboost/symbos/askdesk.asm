;; askdesk.asm - ASK DESKTOP for SymbOS: every question Ultraboost Desktop answers (ubserv.inc), one a menu line, and
;; what it said. An example to start from: apart from the window it asks for (Window, New) it never touches the card.
;; UBDESK.EXE has to be beside it, and is started if it does not run yet. askdesk.exe c:\films\holiday.ubf names the file
;; that Wallpaper and Open use; else it is UBDESK.UBW beside the program.

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Ask Desktop"
        defs 24-11,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, 0, 0
        defs 26,0
app_id: db 0,2
        incbin "gen/icon8.bin"
        incbin "gen/icon24.bin"

start:  ld hl,data_start-1      ; the command line, straight after the code: this program's path, a file's name
        inc hl
        ld de,file_name
        ld bc,0
st_1:   ld a,(hl)
        cp 33
        jr c,st_2
        ld (de),a
        inc hl
        inc de
        cp 92                   ; a backslash: the folder goes as far as here
        jr nz,st_1
        ld b,d
        ld c,e
        jr st_1
st_2:   push hl
        ld a,b
        or c
        jr nz,st_3
        ld bc,file_name
st_3:   push bc
        ld h,b
        ld l,c
        ld (hl),0
        ld hl,file_name         ; the service's own program
        ld de,desk
        call copy
        ld hl,s_desk
        call copy
        pop de
        ld hl,s_ubw
        call copy
        pop hl
st_4:   ld a,(hl)
        inc hl
        cp 32
        jr z,st_4
        jr c,st_6
        dec hl
        ld de,file_name
st_5:   ld a,(hl)
        ld (de),a
        inc hl
        inc de
        cp 33
        jr nc,st_5
        dec de
        xor a
        ld (de),a
st_6:   ld hl,window
        ld de,group
        call ub_open
        jp nc,ub_quit
        call serv_find          ; is it there? Else start it
        jr c,st_7
        ld hl,desk
        call serv_start
        jr c,st_7
        ld hl,s_none
        call say
        jr events
st_7:   ld a,1                  ; windows an earlier one with this process number left behind
        ld (msg+1),a
        ld a,SERV_TIDY
        call question
        ld a,SERV_INFO
        call question

events: ld a,(pid)
        ld ixl,a
        ld ixh,-1
        call ub_wait
        ld a,(msg)
        or a
        jr z,quit
        cp 162
        jr nz,events
        ld a,(msg+2)
        cp 5
        jr z,quit
        cp 6
        jr nz,events
        ld a,(msg+8)            ; the menu's line: a question's number and what goes with it
        cp 1
        jr z,quit
        ld c,a
        ld hl,(slot)            ; (Window, Back: the last one it was given)
        ld a,l
        ld (msg+1),a
        ld a,c
        cp SERV_CLOSE
        jr z,ev_2
        cp SERV_WALL
        jr z,ev_1
        cp SERV_OPEN
        jr z,ev_1
        ld hl,2*256+2           ; (Window, New: 256 dots of 16 bits a line, two drawings)
        ld (msg+1),hl
        cp SERV_WINDOW
        jr z,ev_2
        cp 10                   ; 10 11 12: the picture off, on, kept
        jr c,ev_2
        cp 13
        jr nc,ev_2
        sub 10
        ld (msg+1),a
        ld a,SERV_BACK
        jr ev_2
ev_1:   ld hl,file_name
        ld (msg+1),hl
        ld hl,msg+3
        ex af,af'
        ld a,(app_bank)
        ld (hl),a
        ex af,af'
ev_2:   call question
        jr events
quit:   ld a,(slot)             ; its window given back. (If it could not: UBDESK sees that the program is gone, when
        cp 8                    ; there is no room left for another)
        jp nc,ub_quit
        ld (msg+1),a
        ld a,SERV_CLOSE
        call serv_call
        jp ub_quit

;; A, with msg+1 on: asked, and what came back shown
question:
        push af
        call serv_call
        pop bc
        jr c,qu_1
        ld hl,s_gone
        jr say
qu_1:   ld a,b
        cp SERV_WINDOW
        jr nz,qu_2
        ld hl,(msg+1)
        inc l
        dec l
        jr nz,qu_2
        ld a,h
        ld (slot),a
qu_2:   ld a,b                  ; "228: 00 01 .."
        ld hl,t_number
        ld de,100
        call digit
        ld e,10
        call digit
        ld e,1
        call digit
        ld hl,t_bytes
        ld de,msg+1
        ld b,9
qu_3:   ld a,(de)
        rrca
        rrca
        rrca
        rrca
        call hex
        ld a,(de)
        call hex
        inc hl
        inc de
        djnz qu_3
        ld hl,t_answer
say:    ld (t_state),hl
        ld b,1
        jp ub_redraw
digit:  ld (hl),"0"-1
di_1:   inc (hl)
        sub e
        jr nc,di_1
        add a,e
        inc hl
        ret
hex:    and 15
        add a,"0"
        cp "9"+1
        jr c,he_1
        add a,7
he_1:   ld (hl),a
        inc hl
        ret
copy:   ld a,(hl)
        ld (de),a
        or a
        ret z
        inc hl
        inc de
        jr copy

        include "ubsym.inc"
        include "ubserv.inc"

slot:   dw 255
winid:  db 0
s_desk: db "ubdesk.exe -s",0
s_ubw:  db "ubdesk.ubw",0

data_start:
        db 0
t_title: db "Ask Desktop",0
t_file: db "File",0
t_pict: db "Picture",0
t_wind: db "Window",0
t_info: db "What is there?",0
t_open: db "Open in a window",0
t_show: db "UBDESK's own window",0
t_quit: db "Quit",0
t_wall: db "Behind the desktop",0
t_off:  db "Off",0
t_on:   db "On",0
t_keep: db "Kept",0
t_new:  db "New",0
t_back: db "Given back",0
t_tidy: db "Those of ended programs",0
s_wait: db "Looking for UBDESK...",0
s_none: db "UBDESK.EXE is not beside it",0
s_gone: db "UBDESK does not run any more",0
t_help: db "The question, and its answer's bytes",0

trans_start:
        db 0
msg:    defs 14,0
        defs 2,0
window: db 1
        dw 1+4+16+32
        db 0
        dw 23,90, 200,28, 0,0, 200,28, 200,28, 200,28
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
        dw 0, 0,0,200,28,0
        dw 1
        db 1,-1
        dw t_state, 5,4,190,8,0
        dw 2
        db 1,-1
        dw t_line, 5,15,190,8,0
t_state: dw s_wait
        db 128+4,0
t_line: dw t_help
        db 128+4,0
t_answer:
t_number: db "000: "
t_bytes: db "00 00 00 00 00 00 00 00 00",0
m_main: dw 3
        dw 5,t_file,m_file,0, 5,t_pict,m_pict,0, 5,t_wind,m_wind,0
m_file: dw 5
        dw 1,t_info,SERV_INFO,0, 1,t_open,SERV_OPEN,0, 1,t_show,SERV_SHOW,0, 8,0,0,0, 1,t_quit,1,0
m_pict: dw 4
        dw 1,t_wall,SERV_WALL,0, 1,t_off,10,0, 1,t_on,11,0, 1,t_keep,12,0
m_wind: dw 3
        dw 1,t_new,SERV_WINDOW,0, 1,t_back,SERV_CLOSE,0, 1,t_tidy,SERV_TIDY,0
icon:   incbin "gen/icon8.bin"
file_name: defs 256,0
desk:   defs 256,0
        defs 256,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
