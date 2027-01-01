;; ubvol.asm - ULTRABOOST VOLUME for SymbOS: how loud each of the card's kinds of sound is on HDMI (its settings 9 to 13,
;; CMD_CONFIG; coprocessor 2.14). What is chosen counts at once; "Keep" writes it into the card's flash with its other settings.

UB_NEED equ #020E
ROWS    equ 5
FIRST   equ 9                   ; the first of the settings
STEP    equ 5                   ; per cent a step of a slider: 0 to 40

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Ultraboost Volume"
        defs 24-17,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 0, 0, 0
        defs 26,0
app_id: db 0,2
        incbin "gen/vol8.bin"
        incbin "gen/vol24.bin"

start:  call ub_check
        jr c,st_1
        call ub_unlock
        ld hl,box_none
        call ub_infobox
        jp ub_quit
st_1:   call ub_unlock
        call load
        ld hl,window
        ld de,group
        call ub_open
        jp nc,ub_quit

events: ld a,(pid)
        ld ixl,a
        ld ixh,-1
        call ub_wait
        ld a,(msg)
        or a
        jp z,ub_quit
        cp 162
        jp nz,events
        ld a,(winid)
        ld b,a
        ld a,(msg+1)
        cp b
        jp nz,events
        ld a,(msg+2)
        cp 5
        jp z,ub_quit
        cp 14                   ; something in the window
        jp nz,events
        ld a,(msg+8)
        or a
        jp z,events
        cp 20
        jr z,keep
        cp 21
        jr z,normal
        cp 10
        jp c,events
        cp 10+ROWS
        jp nc,events
        sub 10
        ld e,a
        call apply
        jp events
keep:   call ub_lock
        ld a,#2C                ; CONFIG 255: into flash
        call cmd
        ld a,255
        call op
        xor a
        call op
        call idle
        call ub_unlock
        ld hl,s_kept
        call say
        jp events
normal: ld e,0                  ; all as made
no_1:   push de
        call rec
        ld (hl),100/STEP
        call apply
        pop de
        push de
        ld a,e
        add a,a
        add a,3                 ; its slider
        ld b,a
        call ub_redraw
        pop de
        inc e
        ld a,e
        cp ROWS
        jr nz,no_1
        jp events

;; slider E's place -> HL: the byte with its value
rec:    ld l,e
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld bc,slides+2
        add hl,bc
        ret
;; slider E's value to the card, and its number shown
apply:  push de
        call rec
        ld a,(hl)
        call times
        ld d,a
        ld a,e
        add a,FIRST
        ld e,a
        push de
        call ub_lock
        pop de
        ld a,#2C                ; CONFIG item value
        call cmd
        ld a,e
        call op
        ld a,d
        call op
        call ub_unlock
        pop de
        call number
        ld a,e
        add a,ROWS*2+2
        ld b,a
        push de
        call ub_redraw
        pop de
        ld hl,s_new
say:    ld a,(t_line)           ; (only when it says something else)
        cp l
        ret z
        ld (t_line),hl
        ld b,1
        jp ub_redraw
times:  ld c,a                  ; x STEP
        add a,a
        add a,a
        add a,c
        ret
;; the number of slider E written: "100%"
number: call rec
        ld a,(hl)
        call times
        push af
        ld a,e
        add a,a
        add a,a
        add a,a
        ld l,a
        ld h,0
        ld bc,n_text
        add hl,bc
        pop af
        ld c," "
        ld b,100
        call digit
        ld b,10
        call digit
        add a,"0"
        ld (hl),a
        inc hl
        ld (hl),"%"
        ld a," "                ; (over the end of a wider one)
        inc hl
        ld (hl),a
        inc hl
        ld (hl),a
        ret
digit:  ld (hl),"0"-1
di_1:   inc (hl)
        sub b
        jr nc,di_1
        add a,b
        push af
        ld a,(hl)
        cp "0"
        jr nz,di_2
        ld (hl),c               ; (no zeros in front)
        jr di_3
di_2:   ld c,"0"
di_3:   inc hl
        pop af
        ret
;; what the card has now
load:   ld e,0
lo_1:   push de
        call ub_lock
        ld a,#2D                ; CONFIG_GET item
        call cmd
        pop de
        push de
        ld a,e
        add a,FIRST
        call op
        call idle
        ld bc,UB_P_RES
        in a,(c)
        push af
        call ub_unlock
        pop af
        pop de
        ld d,-1                 ; / STEP, to the nearest
        add a,STEP/2
        jr nc,lo_2
        ld a,255
lo_2:   inc d
        sub STEP
        jr nc,lo_2
        ld a,d
        call rec
        ld (hl),a
        push de
        call number
        pop de
        inc e
        ld a,e
        cp ROWS
        jr nz,lo_1
        ret

        include "ubsym.inc"

winid:  db 0

data_start:
        db 0
t_title: db "Ultraboost Volume",0
t_1:    db "CPC's AY",0
t_2:    db "PlayCity",0
t_3:    db "OPL4 FM",0
t_4:    db "Wavetable",0
t_5:    db "Samples, films",0
t_keep: db "Keep",0
t_norm: db "All 100%",0
s_now:  db "How loud on HDMI",0
s_new:  db "Changed: Keep, for the next time",0
s_kept: db "Kept in the card                               ",0
t_n1:   db "This needs an Ultraboost",0
t_n2:   db "card with coprocessor",0
t_n3:   db "version 2.14 or later.",0

trans_start:
        db 0
msg:    defs 14,0
        defs 2,0
window: db 1
        dw 1+4+16
        db 0
        dw 60,40, 200,98, 0,0, 200,98, 200,98, 200,98
        dw icon,t_title,0,0,group,0,0
        defs 9+1+140,0
group:  db 4+ROWS*3,0
        dw controls,0,0
        db 0,0
        defs 4,0
        db 0,0
controls:
        dw 0                    ; 0
        db 0,-1
        dw 2, 0,0,200,98,0
        dw 0                    ; 1: what there is to say
        db 1,-1
        dw t_line, 5,69,190,8,0

        repeat ROWS,r           ; 2, 4 ..: a name; 3, 5 ..: its slider
        dw 0
        db 1,-1
        dw names+(r-1)*4, 5,6+(r-1)*12,66,8,0
        dw 9+r
        db 24,-1
        dw slides+(r-1)*8, 72,6+(r-1)*12,96,8,0
        rend
        repeat ROWS,r           ; 12 on: the numbers
        dw 0
        db 1,-1
        dw nums+(r-1)*4, 172,6+(r-1)*12,24,8,0
        rend
        dw 20
        db 16,-1
        dw t_keep, 5,82,60,12,0
        dw 21
        db 16,-1
        dw t_norm, 70,82,60,12,0
t_line: dw s_now
        db 2+4,0
names:  dw t_1
        db 2+4,0
        dw t_2
        db 2+4,0
        dw t_3
        db 2+4,0
        dw t_4
        db 2+4,0
        dw t_5
        db 2+4,0
nums:   dw n_text
        db 2+4,0
        dw n_text+8
        db 2+4,0
        dw n_text+16
        db 2+4,0
        dw n_text+24
        db 2+4,0
        dw n_text+32
        db 2+4,0
n_text: defs ROWS*8,0
slides: repeat ROWS
        db 1,0
        dw 100/STEP, 200/STEP
        db 1,255                ; (what its right and left arrow add)
        rend
box_none: dw t_n1,6,t_n2,6,t_n3,6
icon:   incbin "gen/vol8.bin"
        defs 256,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
