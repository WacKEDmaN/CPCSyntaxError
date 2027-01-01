;; raystudio.asm - RAY STUDIO for SymbOS: a scene editor for the Ultraboost card's raytracer
;;
;; Balls, boxes, cylinders, cones, rings and lights are put into a scene, picked with the mouse in the camera's picture or in the
;; plans beside it, moved, sized, turned and coloured; the picture is traced again as they move: a coarse one first, a
;; fine one when the mouse is let go. What the mouse does can be recorded and played back in the tracer, as a film, or its
;; pictures made first and shown smoothly. The finished scene is rendered over the whole desktop, or into a .BMP file of any size.
;;
;; The card does the seeing: RT_PICK says what is under a dot, RT_WIRE draws the plans, RT_SCENE reads the scene, which this
;; program writes as text in POV-Ray's way: an object is a line of it, kept in its own place in card memory, so only what
;; has changed is written and sent. Files are such texts, with this program's own numbers behind them in lines that begin //:
;;
;; Built by make_symbos.py: an address may only be used as a whole word here, and none past the end of its area (SymbOS takes
;; it for the next area's): the memory after the code and the data is reckoned as the program runs.

N_OBJ   equ 20
REC     equ 24                  ; an object: type, material, r g b (hundredths), 0, then words: x y z, sizes, turns
O_POS   equ 6                   ; (hundredths of a unit)
O_SIZE  equ 12                  ; (halves: a radius, half a height)
O_TURN  equ 18                  ; (degrees)
SCENE   equ #027C000            ; card memory: the text
HEAD    equ 1200                ; its first part, then an object each
LINE    equ 240
STSIZE   equ N_OBJ*REC+16        ; the objects, how many, the camera, floor, sky
N_SAMP  equ 420                 ; the film: ten bytes each: when (1/100 s), what, which of its numbers, the numbers
SAMP    equ 10
TROOM    equ 1300
FRAMES  equ 30                  ; pictures made beforehand
PLAN_W  equ 112                 ; without the overlay: the plan's bitmap beside the picture's
SML_W   equ 176
SML_H   equ 100
BMPROOM equ 14440
T_LIGHT equ 6

        org ORIGIN
code_start:
        dw data_start-code_start, trans_start-data_start, trans_end-trans_start
        dw ORIGIN_VALUE
        dw 0
        dw stack_top-trans_start
        dw 0
app_bank: db 0
        db "Ray Studio"
        defs 24-10,0
        db 0
        db 0
        dw 0
        defs 5,0
        db "SymExe10"
        dw 256+N_SAMP*SAMP+TROOM, BMPROOM, 0
        defs 26,0
app_id: db 0,2
        incbin "gen/ray8.bin"
        incbin "gen/ray24.bin"

;; ---------------------------------------------------------------- the start
start:  ld hl,data_start-1      ; the memory behind the code: the command line, then the film and the text's room
        inc hl
        push hl
        inc h
        ld (samples),hl
        ld de,N_SAMP*SAMP
        add hl,de
        ld (tbuf),hl
        pop hl
        ld b,250                ; a scene's name may be behind the program's
st_1:   ld a,(hl)
        inc hl
        cp 32
        jr z,st_2
        jr c,st_4
        djnz st_1
        jr st_4
st_2:   ld de,path
st_3:   ld a,(hl)
        cp 33
        jr c,st_5
        ld (de),a
        inc hl
        inc de
        djnz st_3
st_5:   xor a
        ld (de),a
st_4:   call ub_check
        jr c,st_6
        call ub_unlock
        ld hl,box_nocard
        call ub_infobox
        jp ub_quit
st_6:   call setup
        call ub_unlock
        call first_scene
        ld a,(path)
        or a
        call nz,load
        ld hl,window
        ld de,group
        call ub_open
        jp nc,quit
        ld a,(winid)
        ld (mainwin),a
        call selected

;; ---------------------------------------------------------------- what the user does, the picture in between
events: ld a,(job)
        ld hl,movie
        or (hl)
        jr z,ev_look
        call turn
        call step
        call ub_unlock
ev_look:
        ld a,(ub_can32)
        or a
        jr z,ev_1
        call ub_lock
        ld hl,(topwin)          ; the picture goes where its window is
        call ub_follow
        call ub_unlock
ev_1:   ld a,(tx_1+12)          ; a number typed: SymbOS sends nothing, it only sets the field's bit 7
        ld hl,tx_2+12
        or (hl)
        ld hl,tx_3+12
        or (hl)
        call m,c_field
        call to_us
        rst #18
        ld a,ixl
        rra
        jr c,ev_msg
        rst #30
        jr events
to_us:  ld a,(pid)
        ld ixl,a
        ld ixh,-1
        ld iy,msg
        ret
ev_msg: call ub_focus
        ld a,(msg)
        or a                    ; the system asks the program to end
        jp z,quit
        cp 159
        jp z,chosen
        cp 162
        jr nz,ev_1
        ld a,(mainwin)
        ld b,a
        ld a,(msg+1)
        cp b
        jr z,ev_main
        ld a,(msg+2)            ; the large picture's window: a click or a key closes it
        cp 5
        jr z,ev_big
        cp 14
        jr c,ev_1
ev_big: call big_close
        jp events
ev_main:
        ld a,(msg+2)
        cp 5                    ; the close button
        ld a,2
        jr z,ev_do
        ld a,(msg+2)
        cp 16
        jp z,ev_key
        cp 6
        jr z,ev_menu
        cp 14
        jr nz,ev_1
ev_menu:
        ld hl,(msg+8)
        ld a,h
        or a
        jr nz,ev_1
        ld a,l
        cp 60
        jr c,ev_do
        cp 63
        jr nc,ev_do
        call drag
        jp events
ev_do:  call command
        jp events

;; a menu entry, a button or a key's number (A)
command:
        ld hl,commands
        ld c,a
co_1:   ld a,(hl)
        or a
        ret z
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        cp c
        jr nz,co_1
        ex de,hl
        ld a,c
        jp (hl)                 ; (A, C: the number)
commands:
        db 1:dw about
        db 2:dw c_quit
        db 3:dw c_new
        db 4:dw c_open
        db 5:dw c_save
        db 6:dw c_saveas
        db 7:dw c_help
        db 8:dw c_random
        db 10:dw c_undo
        db 11:dw c_copy
        db 12:dw c_delete
        db 13:dw c_next
        db 14:dw c_drop
        db 21:dw c_add
        db 22:dw c_add
        db 23:dw c_add
        db 24:dw c_add
        db 25:dw c_add
        db 26:dw c_add
        db 31:dw c_mode
        db 32:dw c_mode
        db 33:dw c_mode
        db 34:dw c_nextmat
        db 40:dw c_quality
        db 41:dw c_quality
        db 42:dw c_quality
        db 43:dw c_camera
        db 44:dw c_larger
        db 45:dw c_smaller
        db 46:dw c_plan
        db 50:dw c_record
        db 51:dw c_play
        db 52:dw c_forget
        db 53:dw c_frames
        db 54:dw c_big
        db 55:dw c_file1
        db 56:dw c_file2
        db 63:dw c_colour
        db 64:dw c_colour
        db 65:dw c_colour
        db 70:dw c_floor
        db 71:dw c_floor
        db 72:dw c_floor
        db 73:dw c_floor
        db 74:dw c_floor
        db 75:dw c_floor
        db 80:dw c_sky
        db 81:dw c_sky
        db 82:dw c_sky
        db 83:dw c_sky
        db 90:dw c_mat
        db 91:dw c_mat
        db 92:dw c_mat
        db 93:dw c_mat
        db 94:dw c_mat
        db 95:dw c_mat
        db 96:dw c_mat
        db 97:dw c_mat
        db 0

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
        cp 200
        jp c,ev_do
        call nudge
        jp events
keys:   db 136,200, 137,201, 138,202, 139,203, "u",204, "U",204, "d",205, "D",205
        db "m",31, "M",31, "s",32, "S",32, "t",33, "T",33, "c",11, "C",11, "x",12, "X",12, 127,12, 16,12, 9,13, "n",13, "N",13
        db "z",10, "Z",10, "+",44, "=",44, "-",45, " ",51, "r",50, "R",50, 0

about:  ld hl,box_about
        jp ub_about
c_help: ld hl,box_help
        jp ub_about
c_quit: call keep
        ret c
quit:   call ub_lock
        call ub_hdmi_off
        call ub_free_slot
        ld a,#AE                ; the card as it was: drawing to the V9990 again
        call cmd
        call ub_unlock
        jp ub_quit

;; the scene is about to go: carry when the user would rather keep it
keep:   call cease
        ld a,(unsaved)
        or a
        ret z
        ld hl,box_keep
        ld e,2+4*8              ; (Yes, No; "Confirmation")
        call ub_box
ke_1:   ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ld a,(msg)
        cp 157
        jr nz,ke_1
        ld a,(msg+1)
        dec a
        jr z,ke_1
        cp 2                    ; "Yes"
        ret z
        scf
        ret

;; ---------------------------------------------------------------- the scene: a new one, one at random
c_new:  call keep
        ret c
        call first_scene
        jr nw_1
c_random:
        call keep
        ret c
        ld a,r                  ; (when the user clicked is chance enough)
        ld hl,(seed)
        xor l
        ld l,a
        inc h
        ld (seed),hl
        call chance
nw_1:   xor a
        ld (path),a
        jp selected
first_scene:
        ld hl,scene0
        ld de,state
        ld bc,scene0_end-scene0
        ldir
        ld hl,scene0_set
        ld de,nobj
        ld bc,16
        ldir
new_1:  ld hl,0                 ; no film
        ld (nsamp),hl
        ld (tend),hl
        xor a
        ld (unsaved),a
        ld a,1
        ld (sel),a
        ld (job),a
        ret
scene0: db 6,0, 100,96,90, 0
        dw -600,900,-700, 0,0,0, 0,0,0
        db 1,2, 90,90,95, 0
        dw 0,100,60, 100,100,100, 0,0,0
        db 1,0, 95,15,12, 0
        dw -200,75,-50, 75,75,75, 0,0,0
        db 2,5, 25,45,40, 0
        dw 210,60,0, 60,60,60, 0,30,0
scene0_end:
scene0_set: db 4
        dw 0,14,850, 0,70,0     ; the camera: round, up, how far; what it looks at
        db 1,0,0

;; a scene of chance
chance: ld hl,scene0            ; its light and its settings
        ld de,state
        ld bc,REC
        ldir
        ld hl,scene0_set
        ld de,nobj
        ld bc,16
        ldir
        ld a,1
        ld (nobj),a
        ld a,2
        call random
        or a
        jr nz,cn_1
        ld hl,500
        ld (state+O_POS),hl
cn_1:   ld a,5
        call random
        inc a
        ld (floor),a
        ld a,4
        call random
        ld (sky),a
        ld a,60
        call random
        sub 30
        call extend
        ld (yaw),hl
        ld a,18
        call random
        add a,8
        ld l,a
        ld h,0
        ld (pitch),hl
        ld hl,slots
        ld b,9
cn_2:   ld (hl),0
        inc hl
        djnz cn_2
        ld a,4
        call random
        add a,4
        ld b,a
cn_3:   push bc
        ld a,5
        call random
        inc a
        call add_thing
        ld a,8                  ; (IX: it)
        call random
        ld (ix+1),a
        call new_slot
        ld a,(slotx)
        call extend
        call times10
        ld (ix+O_POS),l
        ld (ix+O_POS+1),h
        ld a,(slotz)
        call extend
        call times10
        ld (ix+O_POS+4),l
        ld (ix+O_POS+5),h
        ld a,180
        call random
        ld (ix+O_TURN+2),a
        ld a,60                 ; its size: 0.7 to 1.3 of the usual, its foot where it was
        call random
        add a,70
        call scale_it
        pop bc
        djnz cn_3
        jp new_1
;; the object IX: its sizes x A / 100
scale_it:
        ld c,a
        push ix
        pop hl
        ld de,O_SIZE
        add hl,de
        ld b,3
sc_1:   push bc
        ld e,(hl)
        inc hl
        ld d,(hl)
        push hl
        ld a,c
        call mul100
        ex de,hl
        pop hl
        ld (hl),d
        dec hl
        ld (hl),e
        inc hl
        inc hl
        pop bc
        djnz sc_1
        jp on_floor
;; DE x A / 100 -> HL
mul100: ld hl,0
        ld b,8
mu_1:   add hl,hl
        rla
        jr nc,mu_2
        add hl,de
mu_2:   djnz mu_1
        ld de,100
div16:  ld bc,-1                ; HL / DE -> HL (small answers)
dv_1:   inc bc
        or a
        sbc hl,de
        jr nc,dv_1
        ld h,b
        ld l,c
        ret
extend: ld l,a                  ; A -> HL with its sign
        rla
        sbc a,a
        ld h,a
        ret
times10:
        add hl,hl
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,de
        ret

;; ---------------------------------------------------------------- objects
;; A: its number -> IX its record
object: push hl
        push de
        ld l,a
        ld h,0
        ld d,h
        ld e,l
        add hl,hl
        add hl,de
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,state
        add hl,de
        push hl
        pop ix
        pop de
        pop hl
        ret
;; the picked one -> IX; carry: there is none
picked: ld a,(sel)
        cp 255
        scf
        ret z
        call object
        or a
        ret
;; one more, of type A, where the camera looks: IX, and it is picked. Carry: no room
add_thing:
        ld c,a
        ld a,(nobj)
        cp N_OBJ
        jp nc,at_no
        ld b,a
        inc a
        ld (nobj),a
        ld a,b
        ld (sel),a
        call object
        ld a,c
        ld l,c                  ; its first sizes
        ld h,0
        add hl,hl
        ld d,h
        ld e,l
        add hl,hl
        add hl,de
        ld de,shapes-6
        add hl,de
        push ix
        pop de
        ld (ix+0),a
        ld (ix+1),0
        ld (ix+5),0
        push hl
        ld hl,(looks)
        ld (ix+O_POS),l
        ld (ix+O_POS+1),h
        ld hl,(looks+4)
        ld (ix+O_POS+4),l
        ld (ix+O_POS+5),h
        ld hl,O_SIZE
        add hl,de
        ex de,hl
        pop hl
        ld bc,6
        ldir
        ld b,6
        xor a
at_1:   ld (de),a
        inc de
        djnz at_1
        call any_colour
        ld a,(ix+0)
        cp T_LIGHT
        jr nz,on_floor
        ld (ix+O_POS),300 and 255
        ld (ix+O_POS+1),1
        ld (ix+O_POS+2),600 and 255
        ld (ix+O_POS+3),2
        ld (ix+O_POS+4),12      ; (-500)
        ld (ix+O_POS+5),#FE
        ld (ix+1),2             ; (without shadows: quicker)
        ld (ix+2),45
        ld (ix+3),45
        ld (ix+4),50
        or a
        ret
on_floor:                       ; its foot on the floor (when it is not turned)
        ld l,(ix+O_SIZE+2)
        ld h,(ix+O_SIZE+3)
        ld (ix+O_POS+2),l
        ld (ix+O_POS+3),h
        or a
        ret
at_no:  ld hl,t_full
        call say_text
        scf
        ret
shapes: dw 70,70,70, 60,60,60, 50,80,50, 70,90,70, 75,22,75, 0,0,0
any_colour:
        ld b,3
        push ix
        pop hl
        inc hl
        inc hl
ac_1:   push bc
        push hl
        ld a,18
        call random
        ld c,a
        add a,a
        add a,a
        add a,c
        add a,12
        pop hl
        ld (hl),a
        inc hl
        pop bc
        djnz ac_1
        ret

c_add:  sub 20
        cp T_LIGHT
        jr nz,ca_1
        call lights             ; four at the most
        cp 4
        ret nc
        ld a,T_LIGHT
ca_1:   push af
        call cease
        call mark
        pop af
        call add_thing
        ret c
        jp changed
lights: ld b,N_OBJ              ; -> A how many
        ld a,(nobj)
        ld b,a
        ld c,0
        ld hl,state
        ld de,REC
        or a
        jr z,li_3
li_1:   ld a,(hl)
        cp T_LIGHT
        jr nz,li_2
        inc c
li_2:   add hl,de
        djnz li_1
li_3:   ld a,c
        ret
c_copy: call picked
        ret c
        ld a,(ix+0)
        cp T_LIGHT
        ret z
        push ix
        call cease
        call mark
        pop hl
        push hl
        ld a,(ix+0)
        call add_thing
        pop hl
        ret c
        push ix
        pop de
        ld bc,REC
        ldir
        ld l,(ix+O_POS)         ; beside it
        ld h,(ix+O_POS+1)
        ld de,120
        add hl,de
        ld (ix+O_POS),l
        ld (ix+O_POS+1),h
        jp changed
c_delete:
        call picked
        ret c
        call cease
        call mark
        ld a,(sel)
        call forget_it
        call picked
        push ix
        pop de
        ld hl,REC
        add hl,de
        ld a,(nobj)             ; those behind it one down
        dec a
        ld (nobj),a
        ld b,a
        ld a,(sel)
        ld c,a
        ld a,b
        sub c
        jr z,cd_2
        ld b,a
cd_1:   push bc
        ld bc,REC
        ldir
        pop bc
        djnz cd_1
cd_2:   ld a,255
        ld (sel),a
        jr changed
c_drop: call picked
        ret c
        ld a,(ix+0)
        cp T_LIGHT
        ret z
        call cease
        call mark
        call picked
        call on_floor
        jr changed
c_next: ld a,(nobj)
        or a
        ret z
        ld b,a
        ld a,(sel)
        inc a
        cp b
        jr c,cx_1
        xor a
cx_1:   ld (sel),a
        jr selected
c_undo: call cease               ; (once more: what was undone again)
        ld hl,state
        ld de,undo
        ld bc,STSIZE
cu_1:   ld a,(de)
        push af
        ld a,(hl)
        ld (de),a
        pop af
        ld (hl),a
        inc hl
        inc de
        dec bc
        ld a,b
        or c
        jr nz,cu_1
        ld a,(nobj)
        ld b,a
        ld a,(sel)
        cp b
        jr c,changed
        ld a,255
        ld (sel),a
;; the scene is another: its picture, and what the window says of the picked one
changed:
        ld a,1
        ld (unsaved),a
selected:
        xor a
        ld (edit_of),a
        call show_fields
redraft:
        ld a,(movie)
        or a
        ret nz
        ld a,1
        ld (job),a
        ret
;; the scene as it is, for Undo. mark_once: a slider's steps and a number's digits (A: 1, 2) are one change
mark_once:
        ld hl,edit_of
        cp (hl)
        ret z
        push af
        call mark
        pop af
        ld (edit_of),a
        ret
mark:   push ix
        xor a
        ld (edit_of),a
        ld hl,state
        ld de,undo
        ld bc,STSIZE
        ldir
        pop ix
        ret

c_mode: sub 31
        ld (mode),a
        ld b,a
        ld hl,b_mode
        ld de,c_movebt+4
        ld c,0
cm_1:   push de                 ; the one that is on in brackets
        ld a,c
        cp b
        ld a,(hl)
        jr nz,cm_2
        inc hl
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        dec hl
        dec hl
        dec hl
        jr cm_3
cm_2:   ld e,(hl)
        inc hl
        ld d,(hl)
        dec hl
cm_3:   inc hl
        inc hl
        inc hl
        inc hl
        ex (sp),hl
        ld (hl),e
        inc hl
        ld (hl),d
        ld de,15
        add hl,de
        ex de,hl
        pop hl
        inc c
        ld a,c
        cp 3
        jr nz,cm_1
        ld de,-3
        ld b,N_MOVEBT
        call redraw_some
        jp show_fields
b_mode: dw b_move,b_move1, b_size,b_size1, b_turn,b_turn1

c_nextmat:
        call picked
        ret c
        ld a,(ix+1)
        inc a
        jr mt_1
c_mat:  sub 90
        push af
        call picked
        pop bc
        ret c
        ld a,b
mt_1:   ld c,8                  ; (a light has three: its shadows)
        ld b,a
        ld a,(ix+0)
        cp T_LIGHT
        jr nz,mt_2
        ld c,3
mt_2:   ld a,b
        cp c
        jr c,mt_3
        xor a
mt_3:   push af
        call cease
        call mark
        call picked
        pop af
        ld (ix+1),a
        jp changed
c_floor:
        sub 70
        push af
        call cease
        call mark
        pop af
        ld (floor),a
        jp changed
c_sky:  sub 80
        push af
        call cease
        call mark
        pop af
        ld (sky),a
        jp changed
;; a colour's slider has been moved
c_colour:
        call picked
        ret c
        call cease
        ld a,1
        call mark_once
        call picked
        ld a,(sl_r+2)
        ld (ix+2),a
        ld a,(sl_g+2)
        ld (ix+3),a
        ld a,(sl_b+2)
        ld (ix+4),a
        ld a,1
        ld (unsaved),a
        jp redraft
;; a number has been typed
c_field:
        call picked
        jr c,cf_no
        call cease
        ld a,2
        call mark_once
        call picked
        call field_at           ; HL: the first of the three
        ld de,tx_1
        ld b,3
cf_1:   push bc
        push de
        push hl
        ld hl,12
        add hl,de
        bit 7,(hl)
        res 7,(hl)
        pop hl
        jr z,cf_2
        push hl
        ex de,hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        call parse              ; -> HL
        ex de,hl
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        dec hl
        ld a,1
        ld (unsaved),a
cf_2:   inc hl
        inc hl
        pop de
        ex de,hl
        ld bc,16
        add hl,bc
        ex de,hl
        pop bc
        djnz cf_1
        jp redraft
cf_no:  ld hl,tx_1+12           ; (nobody's number)
        res 7,(hl)
        ld hl,tx_2+12
        res 7,(hl)
        ld hl,tx_3+12
        res 7,(hl)
        ret
field_at:                       ; IX -> HL the three numbers the mode is about
        ld a,(mode)
        ld l,a
        add a,a
        add a,l
        add a,a
        add a,O_POS
        ld e,a
        ld d,0
        push ix
        pop hl
        add hl,de
        ret
;; the text at DE -> HL: hundredths, or whole degrees
parse:  ld hl,0
        ld a,(de)
        cp "-"
        push af
        jr nz,pr_1
        inc de
pr_1:   ld a,(de)
        call digit
        jr nc,pr_2
        push de
        call times10
        pop de
        call plus
        inc de
        jr pr_1
pr_2:   ld a,(mode)
        cp 2
        jr z,pr_4
        ld a,(de)
        ld b,2
        cp "."
        jr nz,pr_3
        inc de
pr_3:   push de
        call times10
        pop de
        ld a,(de)
        call digit
        jr nc,pr_5
        call plus
        inc de
pr_5:   djnz pr_3
pr_4:   pop af
        ret nz
negate: xor a
        sub l
        ld l,a
        sbc a,a
        sub h
        ld h,a
        ret
digit:  sub "0"                 ; carry: it is one
        cp 10
        ret
plus:   ld c,a
        ld a,l
        add a,c
        ld l,a
        ret nc
        inc h
        ret

;; what the window says of the picked object: its material, colours, numbers
show_fields:
        call picked
        ld hl,t_nothing
        jr c,sf_1
        ld a,(ix+1)
        ld hl,names_l
        ld c,a
        ld a,(ix+0)
        cp T_LIGHT
        ld a,c
        jr z,sf_0
        ld hl,names_m
sf_0:   add a,a
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
sf_1:   ld (c_matbt+4),hl
        ld a,(sel)
        inc a
        jr z,sf_3
        ld a,(ix+2)
        ld (sl_r+2),a
        ld a,(ix+3)
        ld (sl_g+2),a
        ld a,(ix+4)
        ld (sl_b+2),a
sf_3:   call field_at
        ld de,tx_1
        ld b,3
sf_4:   push bc
        push de
        ld c,(hl)
        inc hl
        ld b,(hl)
        inc hl
        push hl
        ex de,hl
        ld e,(hl)               ; its text
        inc hl
        ld d,(hl)
        inc hl
        push hl
        push de
        ld h,b
        ld l,c
        ld (outp),de
        ld a,(sel)
        inc a
        jr z,sf_5
        ld a,(mode)
        cp 2
        jr z,sf_6
        call cents
        jr sf_5
sf_6:   call signed
sf_5:   ld hl,(outp)
        ld (hl),0
        pop de
        or a
        sbc hl,de               ; its length
        ex de,hl
        pop hl
        xor a                   ; from its first character on, the cursor behind the last
        ld (hl),a
        inc hl
        ld (hl),a
        inc hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld (hl),a
        inc hl
        ld (hl),a
        inc hl
        ld (hl),e
        inc hl
        ld (hl),d
        pop hl
        pop de
        ex de,hl
        ld bc,16
        add hl,bc
        ex de,hl
        pop bc
        djnz sf_4
        ld de,-7
        ld b,N_MATBT
        ld a,(winid)
        inc a                   ; (no window yet)
        ret z
;; -E controls from B on
redraw_some:
        ld a,47
        ld (msg),a
        ld a,e
        ld (msg+2),a
        ld a,b
        ld (msg+3),a
        jp ub_send_win

;; the arrows, U, D: the picked object a tenth of a unit
nudge:  sub 200
        ld c,a
        call picked
        ret c
        ld a,c
        push af
        call cease
        call mark
        pop af
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld hl,nudges
        add hl,de
        ld e,(hl)
        inc hl
        inc hl
        push hl
        push ix
        pop hl
        add hl,de               ; the number
        ex de,hl
        pop hl
        ld c,(hl)
        inc hl
        ld b,(hl)
        ex de,hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        add hl,bc
        ex de,hl
        ld (hl),d
        dec hl
        ld (hl),e
        jp changed
nudges: dw O_POS+4,10, O_POS+4,-10, O_POS,-10, O_POS,10, O_POS+2,10, O_POS+2,-10

c_quality:
        sub 40
        ld (quality),a
        ld hl,m_qual+2
        ld b,3
        call mk
        jp redraft
mk:     ld de,8                 ; entry A of B ticked
mk_1:   ld (hl),1
        or a
        jr nz,mk_2
        ld (hl),3
mk_2:   dec a
        add hl,de
        djnz mk_1
        ret
c_camera:                       ; the camera as at first
        call cease
        ld hl,scene0_set+1
        ld de,camera
        ld bc,12
        ldir
        jp redraft
c_larger:
        ld hl,(plan_k)
        ld de,48
        add hl,de
        ld a,h
        cp 3
        ret nc
        jr cl_1
c_smaller:
        ld hl,(plan_k)
        ld de,-48
        add hl,de
        ld a,h
        or a
        jr nz,cl_1
        ld a,l
        cp 64
        ret c
cl_1:   ld (plan_k),hl
        jp redraft
c_plan: ld a,(plan_a)           ; the plan: from above, from in front, from the right
        inc a
        cp 4
        jr c,cp_1
        ld a,1
cp_1:   ld (plan_a),a
        jp redraft

;; ---------------------------------------------------------------- the mouse in the picture and in the plans
D_MOVE  equ 0                   ; what a drag does: these three as (mode)
D_SIZE  equ 1
D_TURN  equ 2
D_ORBIT equ 3
D_NEAR  equ 4
D_LIFT  equ 5
D_PAN   equ 6
drag:   sub 60
        ld (view),a
        ld hl,(msg+4)
        ld (dot_x),hl
        ld hl,(msg+6)
        ld (dot_y),hl
        ld a,(msg+3)
        ld (button),a
        ld a,(movie)            ; (a film that runs: stopped; one being recorded goes on)
        cp 2
        call nz,cease
        call mouse              ; where the pointer is on the screen, and in the view
        ld (from_x),de
        ld (from_y),hl
        ld a,(view)
        call view_at            ; IX: its x y w h
        ld hl,(dot_x)
        ld e,(ix+0)
        ld d,(ix+1)
        or a
        sbc hl,de
        ld (dot_x),hl
        ld hl,(dot_y)
        ld e,(ix+2)
        ld d,(ix+3)
        or a
        sbc hl,de
        ld (dot_y),hl
        ld hl,state             ; the scene as it is before: for Undo, and what the drag starts from
        ld de,before
        ld bc,STSIZE
        ldir
        ld hl,plan_x
        ld de,from_px
        ld bc,6
        ldir
        call turn
        call sync
        call rt_view
        ld hl,(dot_x)
        ld de,(dot_y)
        ld bc,0
        call pick
        call which              ; A: the object, or 255
        ld (hit),a
        cp 255
        jr z,dg_none
        ld (sel),a
        ld bc,(p_hit+2)         ; it moves in the plane of the place that was touched
        ld a,(view)
        or a
        jr z,dg_1
        ld bc,0
dg_1:   ld (plane),bc
        ld hl,(dot_x)
        ld de,(dot_y)
        call pick
        ld hl,p_on
        ld de,p_from
        ld bc,6
        ldir
        ld a,(mode)
        ld c,a
        ld a,(button)
        cp 1
        jr nz,dg_go
        ld c,D_LIFT             ; the right button: up and down
        jr dg_go
dg_none:
        ld a,(view)
        or a
        ld c,D_PAN
        jr nz,dg_go
        ld a,(button)
        cp 1
        ld c,D_NEAR
        jr z,dg_go
        ld c,D_ORBIT
dg_go:  ld a,c
        ld (doing),a
        call ub_unlock
        xor a
        ld (moved),a
dg_loop:
        rst #20                 ; the mouse's buttons
        dw #813F
        and 3
        jp z,dg_end
        call mouse
        ld bc,(from_x)
        ex de,hl
        or a
        sbc hl,bc
        ex de,hl
        ld bc,(from_y)
        or a
        sbc hl,bc               ; DE, HL: how far it has gone
        ld a,(moved)
        or a
        jr nz,dg_2
        ld a,d
        or e
        or h
        or l
        jr z,dg_idle
        push hl
        push de
        ld hl,before
        ld de,undo
        ld bc,STSIZE
        ldir
        pop de
        pop hl
        xor a
        ld (edit_of),a
        inc a
        ld (moved),a
        push hl
        push de
        ld a,(movie)            ; (where it starts from: until now it was there)
        cp 2
        call z,film_from
        pop de
        pop hl
        jr dg_3
dg_2:   ld bc,(way_x)           ; as it was?
        ld a,c
        cp e
        jr nz,dg_3
        ld a,b
        cp d
        jr nz,dg_3
        ld bc,(way_y)
        ld a,c
        cp l
        jr nz,dg_3
        ld a,b
        cp h
        jr z,dg_idle
dg_3:   ld (way_x),de
        ld (way_y),hl
        call turn
        call do_drag
        call draft
        call ub_unlock
        jr dg_loop
dg_idle:
        ld a,(movie)            ; (a film being recorded goes on)
        cp 2
        jr nz,dg_4
        ld a,(moved)
        or a
        jr z,dg_4
        call record
dg_4:   rst #30
        jp dg_loop
dg_end: ld a,(moved)
        or a
        jp z,selected
        ld a,(movie)
        cp 2
        call z,record_now
        ld a,(doing)
        cp D_PAN
        jp z,selected
        jp changed
;; the pointer's place: DE x, HL y
mouse:  rst #20
        dw #813C
        ret
;; the drag's answer: the scene from what it was before
do_drag:
        ld a,(movie)
        cp 2
        jr nz,dd_1
        ld a,(doing)            ; being recorded: this thing's earlier film goes, the others go on
        cp D_PAN
        jr z,dd_1
        call film_time
        call frame
dd_1:   ld a,(doing)
        cp D_ORBIT
        jp nc,dd_cam
        ld hl,before            ; the object as it was
        call dd_copy
        ld a,(doing)
        or a
        jr z,dd_move
        dec a
        jp z,dd_size
        ld hl,(way_x)           ; round, and over
        add hl,hl
        ld e,(ix+O_TURN+2)
        ld d,(ix+O_TURN+3)
        or a
        ex de,hl
        sbc hl,de
        ld (ix+O_TURN+2),l
        ld (ix+O_TURN+3),h
        ld hl,(way_y)
        add hl,hl
        ld e,(ix+O_TURN)
        ld d,(ix+O_TURN+1)
        ex de,hl
        or a
        sbc hl,de
        ld (ix+O_TURN),l
        ld (ix+O_TURN+1),h
        jp dd_note
dd_copy:                        ; HL: a state: the picked object's record from it -> IX
        push hl
        call picked
        pop de
        push ix
        pop hl
        ld bc,state
        or a
        sbc hl,bc
        add hl,de
        push ix
        pop de
        ld bc,REC
        ldir
        ret
dd_move:
        push ix
        call rt_view
        ld hl,(dot_x)
        ld de,(way_x)
        add hl,de
        push hl
        ld hl,(dot_y)
        ld de,(way_y)
        add hl,de
        ex de,hl
        pop hl
        ld bc,(plane)
        call pick
        pop ix
        push ix
        pop hl
        ld de,O_POS
        add hl,de
        ld de,p_on
        ld bc,p_from
        ld a,3
dm_1:   push af                 ; each: + where it is now - where it was
        push bc
        push hl
        ld a,(de)
        ld l,a
        inc de
        ld a,(de)
        ld h,a
        inc de
        push de
        ld a,(bc)
        ld e,a
        inc bc
        ld a,(bc)
        ld d,a
        or a
        sbc hl,de
        ld b,h
        ld c,l
        pop de
        pop hl
        push de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        add hl,bc
        call bounded
        ex de,hl
        ld (hl),d
        dec hl
        ld (hl),e
        inc hl
        inc hl
        pop de
        pop bc
        inc bc
        inc bc
        pop af
        dec a
        jr nz,dm_1
        jp dd_note
bounded:  ld a,h                  ; HL: -40.96 to 40.95
        add a,16
        cp 32
        ret c
        ld a,h
        rla
        ld hl,4095
        ret nc
        ld hl,-4096
        ret
dd_size:
        ld hl,(way_x)           ; wider, and deeper as much
        call x3
        ld c,l
        ld b,h
        ld a,(ix+0)
        cp 1
        jr z,ds_ball
        push bc
        ld e,O_SIZE
        call grow
        pop bc
        ld e,O_SIZE+4
        call grow
        ld hl,(way_y)           ; higher, its foot staying where it is
        call x3
        add hl,hl
        call negate
        ld b,h
        ld c,l
        jr ds_high
ds_ball:
        push bc
        ld e,O_SIZE
        call grow
        pop bc
        push bc
        ld e,O_SIZE+4
        call grow
        pop bc
ds_high:
        ld l,(ix+O_SIZE+2)
        ld h,(ix+O_SIZE+3)
        push hl
        ld e,O_SIZE+2
        call grow
        pop de
        ld l,(ix+O_SIZE+2)
        ld h,(ix+O_SIZE+3)
        or a
        sbc hl,de
        ld e,(ix+O_POS+2)
        ld d,(ix+O_POS+3)
        add hl,de
        ld (ix+O_POS+2),l
        ld (ix+O_POS+3),h
        jp dd_note
x3:     ld d,h
        ld e,l
        add hl,hl
        add hl,de
        ret
grow:   ld d,0                  ; the size at IX + E: + BC, from 0.05 on
        push ix
        pop hl
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        add hl,bc
        bit 7,h
        jr nz,gr_1
        ld a,h
        or a
        jr nz,gr_2
        ld a,l
        cp 5
        jr nc,gr_2
gr_1:   ld hl,5
gr_2:   call bounded
        ex de,hl
        ld (hl),d
        dec hl
        ld (hl),e
        ret
dd_cam: cp D_LIFT
        jr z,dd_lift
        cp D_PAN
        jp z,dd_pan
        push af
        ld hl,before+N_OBJ*REC+1
        ld de,camera
        ld bc,12
        ldir
        pop af
        cp D_NEAR
        jr z,dd_near
        ld hl,(yaw)             ; round what it looks at
        ld de,(way_x)
        add hl,de
        ld (yaw),hl
        ld hl,(pitch)
        ld de,(way_y)
        add hl,de
        bit 7,h
        jr z,do_1
        ld hl,0
do_1:   ld a,h
        or a
        jr nz,do_2
        ld a,l
        cp 88
        jr c,do_3
do_2:   ld hl,88
do_3:   ld (pitch),hl
        jp dd_note
dd_near:
        ld hl,(way_y)
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,(dist)
        add hl,de
        bit 7,h
        jr nz,dn_1
        ld a,h
        or a
        jr nz,dn_2
        ld a,l
        cp 150
        jr nc,dn_2
dn_1:   ld hl,150
dn_2:   call bounded
        ld (dist),hl
        jp dd_note
dd_lift:
        ld hl,before
        call dd_copy
        ld hl,(way_y)
        call x3
        add hl,hl
        ex de,hl
        ld l,(ix+O_POS+2)
        ld h,(ix+O_POS+3)
        or a
        sbc hl,de
        call bounded
        ld (ix+O_POS+2),l
        ld (ix+O_POS+3),h
        jp dd_note
dd_pan: ld hl,plan_a-1          ; the plan's middle goes the other way: 1600 x the way / dots a unit x 16
        ld a,(view)
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        push af
        ld hl,(way_x)
        call over_k
        call negate
        ex de,hl
        pop af
        push af
        ld c,0                  ; across: x, or z from the right
        cp 3
        jr nz,dp_1
        ld c,4
dp_1:   call dp_add
        ld hl,(way_y)
        call over_k
        ld a,(img_aspect)       ; (dots about twice as high as wide)
        or a
        jr z,dp_2
        add hl,hl
dp_2:   ex de,hl
        pop af
        ld c,4                  ; up: z from above, else y
        dec a
        jr z,dp_add
        ld c,2
dp_add: ld b,0                  ; plan_x + C = as it was + DE
        ld hl,from_px
        add hl,bc
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        add hl,de
        call bounded
        ex de,hl
        ld hl,plan_x
        add hl,bc
        ld (hl),e
        inc hl
        ld (hl),d
        ret
over_k: ld a,h                  ; HL x 1600 / plan_k
        push af
        or a
        call m,negate
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld b,h                  ; (x 16, then x 100 / k: k 64-767)
        ld c,l
        ld hl,1600
        ld de,(plan_k)
        push bc
        call div16
        pop bc
        ex de,hl                ; hundredths a dot
        srl b                   ; (the way itself again)
        rr c
        srl b
        rr c
        srl b
        rr c
        srl b
        rr c
        ld hl,0
ok_1:   ld a,b
        or c
        jr z,ok_2
        add hl,de
        dec bc
        jr ok_1
ok_2:   pop af
        rla
        ret nc
        jp negate
;; what the drag has set, into the film when it is being recorded
dd_note:
        ld a,(movie)
        cp 2
        ret nz
;; the film: this moment's numbers of what is being dragged
record: call film_time
        ld de,(last)
        or a
        sbc hl,de
        ld de,8
        sbc hl,de
        ret c                   ; (not so soon after the last one)
record_now:
        ld a,(doing)
        cp D_PAN
        ret z
        ld hl,(nsamp)
        ld de,N_SAMP
        or a
        sbc hl,de
        jp nc,film_full
        call film_time
        ld hl,(nsamp)
        call sample
        ld bc,(now)
        ld (last),bc
        push hl
        ld hl,(tend)            ; (the film is as long as its longest)
        or a
        sbc hl,bc
        jr nc,re_t
        ld (tend),bc
re_t:   pop hl
        ld (hl),c
        inc hl
        ld (hl),b
        inc hl
        call dragged            ; B what, C which, DE the numbers
        ld (hl),b
        inc hl
        ld (hl),c
        inc hl
        ex de,hl
        ld bc,6
        ldir
        ld hl,(nsamp)
        inc hl
        ld (nsamp),hl
        ld a,1
        ld (unsaved),a
        ret
;; what is being dragged: B the object or 255, C which of its numbers (0-2, the camera 3), DE where they are
dragged:
        push hl
        ld a,(doing)
        cp D_LIFT
        jr nz,da_1
        xor a
da_1:   cp D_ORBIT
        jr c,da_2
        ld b,255
        ld c,3
        ld de,camera
        pop hl
        ret
da_2:   ld c,a
        ld a,(sel)
        ld b,a
        push bc
        call object
        ld a,c
        add a,a
        add a,c
        add a,a
        add a,O_POS
        ld e,a
        ld d,0
        push ix
        pop hl
        add hl,de
        ex de,hl
        pop bc
        pop hl
        ret
;; the earlier film of what is being dragged goes (from before this recording)
film_from:
        ld a,(doing)
        cp D_PAN
        ret z
        call forget_old
        jp record_now
forget_old:
        call dragged
        ld (f_what),bc
        ld hl,(take)
        ld (f_until),hl
        ld a,1
        jr forget
;; all of object A's film goes, and those of the objects behind it are of one less
forget_it:
        ld b,a
        ld (f_what),bc
        ld hl,(nsamp)
        ld (f_until),hl
        xor a
forget: ld (f_one),a            ; 1: only which (f_what); 0: any of it
        ld hl,(samples)
        ld d,h
        ld e,l
        ld bc,0                 ; BC how many looked at; HL from, DE to
fo_1:   push hl
        ld hl,(nsamp)
        or a
        sbc hl,bc
        pop hl
        jr z,fo_end
        push bc
        push hl
        ld hl,(f_until)
        or a
        sbc hl,bc
        pop hl
        jr c,fo_keep
        jr z,fo_keep
        push hl
        inc hl
        inc hl
        ld bc,(f_what)
        ld a,(f_one)
        or a
        ld a,(hl)
        jr z,fo_any
        cp b
        jr nz,fo_k1
        inc hl
        ld a,(hl)
        cp c
        jr nz,fo_k1
        jr fo_drop
fo_any: cp b
        jr z,fo_drop
        jr c,fo_k1
        inc a
        jr z,fo_k1              ; (the camera's)
        dec (hl)
fo_k1:  pop hl
fo_keep:
        ld bc,SAMP
        ldir
        jr fo_2
fo_drop:
        pop hl
        ld bc,SAMP
        add hl,bc
fo_2:   pop bc
        inc bc
        jr fo_1
fo_end: ld hl,(samples)         ; how many are left
        ex de,hl
        or a
        sbc hl,de
        ld de,SAMP
        call div16
        ld de,(nsamp)
        ld (nsamp),hl
        ex de,hl
        or a
        sbc hl,de
        ex de,hl                ; this recording starts that much sooner
        ld hl,(take)
        or a
        sbc hl,de
        ret c
        ld (take),hl
        ret

;; ---------------------------------------------------------------- the film
c_record:
        ld a,(movie)
        cp 2
        jp z,cease
        call cease
        call to_base
        ld hl,(nsamp)
        ld (take),hl
        ld a,2
        ld hl,t_rec
rc_1:   ld (movie),a
        call say_text
        call clock_now
        ld (t0),hl
        ld hl,0
        ld (last),hl
        xor a
        ld (job),a
        ld (secs),a
        jp film_buttons
c_play: ld a,(movie)
        or a
        jp nz,cease
        ld hl,(nsamp)
        ld a,h
        or l
        ld hl,t_nofilm
        jp z,say_text
        call to_base
        ld a,1
        ld hl,t_play
        jr rc_1
c_forget:
        call cease
        ld hl,0
        ld (nsamp),hl
        ld (tend),hl
        ld hl,t_nofilm
        jp say_text
film_full:
        ld hl,t_filmfull
        jp say_text
c_frames:
        call cease
        ld hl,(nsamp)
        ld a,h
        or l
        ld hl,t_nofilm
        jp z,say_text
        call to_base
        xor a
        ld (f_no),a
        ld (row),a
        ld (job),a
        ld a,4
        ld (movie),a
        jp film_buttons
to_base:                        ; the scene as it is: the film starts from it
        ld hl,state
        ld de,base
        ld bc,STSIZE
        ldir
        ret
;; the film ends, the scene is as it was before
cease:  ld a,(movie)
        or a
        ret z
        push ix
        push af
        ld hl,base
        ld de,state
        ld bc,STSIZE
        ldir
        xor a
        ld (movie),a
        inc a
        ld (job),a
        call film_buttons
        call unframe
        pop af
        call show_fields
        pop ix
        ret
film_buttons:                   ; "Stop" on the one that runs
        ld a,(movie)
        ld hl,b_rec
        ld de,b_play
        or a
        jr z,fb_1
        ld de,b_stop
        cp 2
        jr nz,fb_1
        ex de,hl
        ld de,b_play
fb_1:   ld (c_recbt+4),hl
        ld (c_playbt+4),de
        ld de,-2
        ld b,N_RECBT
        jp redraw_some
clock_now:                      ; -> HL, 1/100 s
        ld hl,#8109
        rst #28
        push ix
        pop hl
        ret
film_time:
        call clock_now
        ld de,(t0)
        or a
        sbc hl,de
        ld (now),hl
        ret
sample: ld d,h                  ; HL: a number -> its place
        ld e,l
        add hl,hl
        add hl,hl
        add hl,de
        add hl,hl
        ld de,(samples)
        add hl,de
        ret
;; the scene at the time (now): as it was at first, then what the film says, in between by how far it is in between
frame:  ld hl,base
        ld de,state
        ld bc,STSIZE
        ldir
        ld hl,ktab              ; for each thing's each three numbers: 0, or 1 and when, or 2 done
        ld de,ktab+1
        ld bc,84*3-1
        ld (hl),0
        ldir
        ld bc,(nsamp)
        ld hl,(samples)
fr_1:   ld a,b
        or c
        ret z
        push bc
        push hl
        push hl
        pop iy
        ld a,(iy+2)             ; its place in the table
        inc a
        jr nz,fr_2
        ld de,camera
        ld a,80
        jr fr_3
fr_2:   dec a
        call object
        add a,a
        add a,a
        add a,(iy+3)
        push af
        ld a,(iy+3)
        ld l,a
        add a,a
        add a,l
        add a,a
        add a,O_POS
        ld e,a
        ld d,0
        push ix
        pop hl
        add hl,de
        ex de,hl
        pop af
fr_3:   ld l,a                  ; DE: the numbers
        ld h,0
        ld c,l
        ld b,h
        add hl,hl
        add hl,bc
        ld bc,ktab
        add hl,bc
        ld a,(hl)
        cp 2
        jp z,fr_next
        push hl
        ld c,(iy+0)
        ld b,(iy+1)
        ld hl,(now)
        or a
        sbc hl,bc
        pop hl
        jr c,fr_later
        ld (hl),1               ; it has been: so
        inc hl
        ld (hl),c
        inc hl
        ld (hl),b
        push iy
        pop hl
        ld bc,4
        add hl,bc
        ld c,6
        ldir
        jr fr_next
fr_later:
        ld (hl),2
        dec a
        jr nz,fr_next           ; (nothing before it: as at first)
        push de                 ; on the way from there to here: f = (now - then) x 256 / (this - then)
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld h,b
        ld l,c
        or a
        sbc hl,de
        ex de,hl                ; DE all of it, HL then
        ld b,h
        ld c,l
        ld hl,(now)
        or a
        sbc hl,bc
        ld b,8
        ld c,0
fr_4:   add hl,hl
        or a
        sbc hl,de
        jr nc,fr_5
        add hl,de
        scf
fr_5:   ccf
        rl c
        djnz fr_4
        pop hl                  ; HL the numbers, C f
        push iy
        pop de
        inc de
        inc de
        inc de
        inc de
        ld b,3
fr_6:   push bc
        push de
        push hl
        ld a,(de)
        ld b,a
        inc de
        ld a,(de)
        ld d,a
        ld e,b                  ; DE to, HL -> from
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        push hl
        ex de,hl
        or a
        sbc hl,de
        ld a,h
        push af
        or a
        call m,negate
        ex de,hl
        ld a,c                  ; x f / 256
        ld hl,0
        ld b,8
fr_7:   add hl,hl
        rla
        jr nc,fr_8
        add hl,de
        adc a,0
fr_8:   djnz fr_7
        ld l,h
        ld h,a
        pop af
        rla
        call c,negate
        pop de
        add hl,de
        ex de,hl
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        pop de
        inc de
        inc de
        pop bc
        djnz fr_6
fr_next:
        pop hl
        ld bc,SAMP
        add hl,bc
        pop bc
        dec bc
        jp fr_1

;; a step of it
film:   dec a
        jr z,fm_play
        dec a
        jr z,fm_rec
        dec a
        jp z,fm_show
        jp fm_make
fm_rec: ld a,(secs)             ; being recorded: how long it is, and what was there before goes on
        ld c,a
        push bc
        call film_time
        ld de,100
        call div16
        pop bc
        ld a,l
        cp c
        jr z,fm_1
        ld (secs),a
        ld hl,t_rec
        ld de,status
        call copy
        ld a,(secs)
        ld l,a
        ld h,0
        call decimal
        ld hl,t_secs
        call copy
        call say
fm_1:   ld hl,(nsamp)
        ld a,h
        or l
        jp z,draft_quiet
        call film_time
        call frame
        jp draft
fm_play:
        call film_loop
        call frame
        jp draft
;; the time, round again half a second after its end
film_loop:
        call film_time
        ld de,(tend)
        ld bc,50
        ex de,hl
        add hl,bc
        or a
        sbc hl,de
        ret nc
        call clock_now
        ld (t0),hl
        ld hl,0
        ld (now),hl
        ret
;; the pictures made beforehand: FRAMES of them, a few rows at a time
fm_make:
        call sync
        ld a,(row)
        or a
        jr nz,fk_1
        ld a,(f_no)             ; the time of the next one
        ld hl,(tend)
        call part
        ld (now),hl
        call frame
        call sync
        ld hl,t_frame
        ld de,status
        call copy
        ld a,(f_no)
        inc a
        ld l,a
        ld h,0
        call decimal
        ld hl,t_of
        call copy
        ld hl,FRAMES
        call decimal
        call say
fk_1:   ld a,(f_no)
        call frame_at           ; its place in card memory
        ld a,#67                ; SURFACE
        call cmd
        ld hl,(f_ad)
        call op16
        ld a,(f_ad+2)
        call op
        ld a,UB_BD16
        call op
        call rt_view
        call q_strip
        call cam_rows
        call q_get
        call trace_rows
        ld a,(cam_h)
        call advance
        ret nz
        ld a,(f_no)
        inc a
        ld (f_no),a
        cp FRAMES
        ret c
        ld hl,base              ; done: shown
        ld de,state
        ld bc,STSIZE
        ldir
        ld a,3
        ld (movie),a
        ld a,255
        ld (f_no),a
        call clock_now
        ld (t0),hl
        ld hl,t_smooth
        call say_text
        ld a,(ub_can32)
        or a
        ret z
        ld a,1                  ; the picture alone over the window: the plans black
        ld (c_key2+4),a
        ld b,2
        call ub_redraw
        ld hl,(cam_w)
        ld (ub_ovl+4),hl
        ret
part:   push af                 ; HL x A / FRAMES
        ld de,FRAMES
        call div16
        ex de,hl
        ld hl,0
        pop af
        or a
        ret z
        ld b,a
pt_1:   add hl,de
        djnz pt_1
        ret
frame_at:                       ; A: a picture -> f_ad: 32K each in the free halves of the programs' memory
        ld c,a
        and 7
        rrca                    ; x #8000: b0 the address's b15
        ld b,a
        and #80
        ld h,a
        ld l,0
        ld (f_ad),hl
        ld a,b
        and 3
        ld b,a
        ld a,c
        rrca
        rrca
        rrca
        and 3
        ld e,a
        ld d,0
        ld hl,f_banks
        add hl,de
        ld a,(hl)
        add a,b
        ld (f_ad+2),a
        ret
f_banks: db #18,#28,#30,#20
fm_show:
        call film_loop
        ld hl,(tend)
        ld de,FRAMES
        call div16
        inc hl
        ex de,hl
        ld hl,(now)
        call div16
        ld a,l
        cp FRAMES
        jr c,fs_1
        ld a,FRAMES-1
fs_1:   ld hl,f_no
        cp (hl)
        jr nz,fs_2
        rst #30
        ret
fs_2:   ld (hl),a
        call frame_at
        ld a,(ub_can32)
        or a
        jr z,fs_3
        ld hl,(f_ad)            ; only where it is: the card shows it from its next picture on
        ld (ub_shown),hl
        ld a,(f_ad+2)
        ld (ub_shown+2),a
        ld a,2+16
        ld (ub_flags),a
        or 8
        jp ub_put
fs_3:   ld a,#67
        call cmd
        ld hl,(f_ad)
        call op16
        ld a,(f_ad+2)
        call op
        ld a,UB_BD16
        call op
        jp cam_to_window
;; the window as it is for editing
unframe:
        ld a,(ub_can32)
        or a
        ret z
        ld a,(c_key2+4)
        cp 1
        ret nz
        ld a,(ub_keycol)
        or 128
        ld (c_key2+4),a
        ld hl,(pic_w)
        ld (ub_ovl+4),hl
        ld b,2
        jp ub_redraw

;; ---------------------------------------------------------------- the picture, a step at a time
;; the card's turn for this program
turn:   call ub_lock
        ld a,(ub_mine)
        or a
        ret nz
        inc a
        ld (ub_mine),a
card_new:
        ld a,#AE                ; DRAW_RESET: another program has had it. All of the scene is to be sent again
        call cmd
        xor a
        ld (all_sent),a
        jp ub_again
step:   ld a,(movie)
        or a
        jp nz,film
        ld a,(job)
        dec a
        jr z,first
        dec a
        jr z,fine
        dec a
        jp z,big_rows
        jp file_rows

first:  call draft
        ld a,2
        ld (job),a
        xor a
        ld (row),a
        ld (row0),a
        jp progress
;; the picture's next rows, all its rays, where it is shown
fine:   call sync
        call on_shown
        call rt_view
        call q_strip
        call cam_rows
        call q_get
        call trace_rows
        ld a,(cam_h)
        call advance
        push af
        call z,cage
        ld a,(ub_can32)
        or a
        jr nz,fi_1
        ld a,(row)              ; the bitmap: every 32 rows, and at the end
        ld hl,row0
        sub (hl)
        cp 32
        jr nc,fi_2
        pop af
        push af
        jr nz,fi_1
fi_2:   ld a,(row)
        ld (row0),a
        call cam_to_window
fi_1:   pop af
        jp nz,progress
        xor a
        ld (job),a
        jp ready
;; strip rows on: z when that was the last (A: how many there are)
advance:
        ld b,a
        ld a,(row)
        ld hl,strip
        add a,(hl)
        jr c,av_1
        cp b
        jr c,av_2
av_1:   xor a
        ld (row),a
        ld a,b
        ld (row0),a
        xor a
        ret
av_2:   ld (row),a
        or a
        ret
q_strip:
        call q_at
        ld a,(hl)
        ld (strip),a
        ret
q_get:  call q_at               ; -> B the rays, C 1
        inc hl
        inc hl
        inc hl
        ld b,(hl)
        ld c,1
        ret
q_at:   ld a,(quality)
        ld e,a
        ld d,0
        ld hl,q_tab
        add hl,de
        ret
q_tab:  db 8,3,1, 1,4,16
cam_rows:                       ; RT_PART: rows of the camera's picture
        ld hl,(cam_w)
        ld de,(cam_h)
        ld bc,0
;; RT_PART HL x DE, from BC, row
part_of:
        push bc
        ld a,#4B
        call cmd
        call op16
        ex de,hl
        call op16
        pop hl
        call op16
        ld a,(row)
        ld l,a
        ld h,0
        jp op16
trace_rows:                     ; RT_DRAW 0 row cam_w strip
        push bc
        ld a,#1E
        call cmd
        ld hl,0
        call op16
        ld a,(row)
        ld l,a
        ld h,0
        call op16
        ld hl,(cam_w)
        call op16
        ld a,(strip)
        ld l,a
        ld h,0
        call op16
        pop de
        jr trace_go
;; RT_DRAW 0 0 HL DE, B rays, every C dots; until it is done
trace:  push bc
        push hl
        ld a,#1E
        call cmd
        ld hl,0
        call op16
        call op16
        pop hl
        call op16
        ex de,hl
        call op16
        pop de
trace_go:
        ld a,d
        call op
        ld a,e
        call op
        jp idle

;; all of it, coarse: in the page that is not shown, then shown
draft_quiet:
        rst #30
        ret
draft:  call sync
        ld a,UB_BD16W
        call ub_surface
        call rt_view_fast
        call clock_now
        push hl
        ld hl,(cam_w)
        ld de,(cam_h)
        ld a,(coarse)
        ld c,a
        ld b,1
        call trace
        call clock_now
        pop de
        or a
        sbc hl,de               ; it took: as fine as the card can do in about a tenth of a second
        ld a,(coarse)
        ld c,a
        ld a,l
        cp 16
        jr nc,dr_1
        cp 5
        jr nc,dr_2
        ld a,c
        cp 3
        jr c,dr_2
        dec a
        jr dr_3
dr_1:   ld a,c
        cp 6
        jr nc,dr_2
        inc a
dr_3:   ld (coarse),a
dr_2:   call cage
        call plans
        ld a,(ub_can32)
        or a
        jr z,dr_4
        jp ub_show
dr_4:   call cam_to_window
        ld ix,plan_hdr
        ld hl,SML_W+4
        ld b,4
        jr pack
cam_to_window:
        ld ix,pic_hdr
        ld hl,0
        ld b,3
;; IX -> a bitmap's header's address: the drawing from HL, 0 packed into it; control B drawn
pack:   push bc
        ld a,#69                ; IMAGE_PACK x y w h address format dither
        call cmd
        call op16
        ld hl,0
        call op16
        ld l,(ix+0)
        ld h,(ix+1)
        push hl
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld l,e
        ld h,0
        call op16
        ld l,d
        call op16
        ld hl,UB_PACKED and #FFFF
        call op16
        ld a,UB_PACKED/65536
        call op
        ld a,(ub_fmt)
        call op
        ld a,(ub_dither)
        call op
        call idle
        pop hl
        call ub_fetch
        pop bc
        jp ub_redraw
;; the picked object's edges over the camera's picture
cage:   ld a,(movie)
        dec a                   ; (not in a film)
        ret z
        ld a,(sel)
        inc a
        ret z
        ld a,2
        ld (w_flags),a
        xor a
        jr wire
;; the plans: their paper, then every object's edges
plans:  ld a,5
        ld (w_flags),a
        ld a,#50                ; GFX_FILL: what is between them
        call cmd
        ld hl,(cam_w)
        call op16
        ex de,hl
        ld hl,0
        call op16
        ld hl,(pic_w)
        or a
        sbc hl,de
        call op16
        ld hl,(cam_h)
        call op16
        ld hl,0
        call op16
        ld a,1
        call paper
        ld a,1
        call wire
        ld a,(n_views)
        cp 3
        ret c
        ld a,2
        call paper
        ld a,2
;; RT_WIRE in view A
wire:   push af
        ld a,#4D
        call cmd
        pop af
        call view_ops
        ld a,(w_flags)
        call op
        call card_no
        call op
        ld hl,14*1024+14*32+16  ; the objects' lines, the picked one's, the grid's
        call op16
        ld hl,31*1024+30*32+4
        call op16
        ld hl,6*1024+5*32+9
        call op16
        jp idle
paper:  call view_at
        ld a,#50                ; GFX_FILL
        call cmd
        ld b,8
        push ix
        pop hl
        ld e,8
        call opblk
        ld hl,2*1024+2*32+5
        jp op16
;; view A -> IX: x y w h
view_at:
        add a,a
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld ix,views
        add ix,de
        ret
;; view A as RT_PICK and RT_WIRE want it
view_ops:
        push af
        call view_at
        pop af
        ld c,0
        or a
        jr z,vo_1
        ld hl,plan_a-1
        ld e,a
        ld d,0
        add hl,de
        ld c,(hl)
vo_1:   ld a,c
        push af
        call op
        push ix
        pop hl
        ld e,8
        call opblk
        pop af
        ld hl,(plan_x)          ; the middle: across, and up
        ld de,(plan_z)
        cp 2
        jr c,vo_2
        ld de,(plan_y)
        jr z,vo_2
        ld hl,(plan_z)
vo_2:   call op16
        ex de,hl
        call op16
        ld hl,(plan_k)
        jp op16
;; what is at the dot HL, DE of (view): p_no, p_hit, p_on. BC: the plane's place
pick:   push bc
        push de
        push hl
        ld a,#4C
        call cmd
        ld a,(view)
        call view_ops
        pop hl
        call op16
        pop hl
        call op16
        pop hl
        call op16
        call idle
        ld hl,p_no
        ld e,13
results:
        ld bc,UB_P_RES
re_1:   in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,re_1
        ret
;; p_no, the card's count -> A this program's (255: none, or the floor)
which:  ld a,(p_no)
        cp 255
        ret z
        ld c,1                  ; C 1: lights are looked for
        sub 128
        jr nc,wh_1
        add a,128
        dec c
        ld b,a
        ld a,(floor)
        or a
        ld a,b
        jr z,wh_1
        sub 1
        jr nc,wh_1
        ld a,255
        ret
wh_1:   ld b,a                  ; the B-th of its kind
        ld hl,state
        ld de,REC
        ld a,(nobj)
        ld ixl,a
        ld ixh,0
wh_2:   ld a,(nobj)
        cp ixh
        ld a,255
        ret z
        ld a,(hl)
        cp T_LIGHT
        ld a,0
        jr nz,wh_3
        inc a
wh_3:   cp c
        jr nz,wh_4
        ld a,b
        or a
        ld a,ixh
        ret z
        dec b
wh_4:   add hl,de
        inc ixh
        jr wh_2
;; the picked one -> A as the card counts
card_no:
        ld a,(sel)
        cp 255
        ret z
        ld b,a
        call object
        ld a,(ix+0)
        cp T_LIGHT
        ld c,128
        jr z,cn_a
        ld a,(floor)
        ld c,0
        or a
        jr z,cn_a
        inc c
cn_a:   ld a,(ix+0)             ; how many of its kind are before it
        sub T_LIGHT
        jr z,cn_b
        ld a,1
cn_b:   ld ixl,a                ; (0: lights)
        ld hl,state
        ld de,REC
        inc b
cn_c:   dec b
        ld a,c
        ret z
        ld a,(hl)
        sub T_LIGHT
        jr z,cn_d
        ld a,1
cn_d:   cp ixl
        jr nz,cn_e
        inc c
cn_e:   add hl,de
        jr cn_c
;; the drawing goes to the page that is shown (its rows change as they are done)
on_shown:
        ld a,(ub_can32)
        or a
        ld a,UB_BD16W
        jp z,ub_surface
        ld a,#67
        call cmd
        ld hl,(ub_shown)
        call op16
        ld a,(ub_shown+2)
        call op
        ld a,UB_BD16W
        jp op
;; RT_VIEW: the desktop's dots, the camera
rt_view_fast:
        ld c,3
        jr rv_1
rt_view:
        ld c,5
rv_1:   ld hl,(img_aspect)
rt_viewx:
        ld a,c
        push af
        ld a,#4A
        call cmd
        call op16
        ld hl,(yaw)
        call op16
        ld hl,(pitch)
        call op16
        ld hl,(dist)            ; zoom: 8 units away is 256: 204800 / the way
        call zoom_of
        call op16
        pop af
        jp op
zoom_of:
        ex de,hl                ; 204800 = 3 x 65536 + 8192: by long division, 18 bits
        ld hl,3
        ld bc,8192
        ld a,16
zo_1:   sla c
        rl b
        adc hl,hl
        or a
        sbc hl,de
        jr nc,zo_2
        add hl,de
        jr zo_3
zo_2:   inc c
zo_3:   dec a
        jr nz,zo_1
        ld h,b
        ld l,c
        ret

;; ---------------------------------------------------------------- the scene as text, and to the card what has changed of it
sync:   xor a
        ld (news),a
        ld a,(all_sent)
        or a
        jr nz,sy_1
        ld hl,sent              ; nothing is there: all of it
        ld de,sent+1
        ld bc,STSIZE-1
        ld (hl),#EE
        ldir
sy_1:   ld hl,floor             ; the first part: what is looked at, the floor, the sky
        ld de,sent+STSIZE-3
        ld b,2
        call same
        jr nz,sy_2
        ld hl,looks
        ld de,sent+STSIZE-9
        ld b,6
        call same
        jr z,sy_3
sy_2:   call text_new
        ld hl,p_camera
        call pattern
        call head_text
        ld de,HEAD
        ld hl,SCENE and #FFFF
        call send
sy_3:   ld b,0
sy_4:   push bc                 ; the objects
        ld a,b
        call object
        push ix
        pop hl
        ld de,sent-state
        add hl,de
        ex de,hl
        ld a,b                  ; (one there is not: empty)
        ld hl,nobj
        cp (hl)
        jr c,sy_5
        ld a,(de)
        or a
        jr z,sy_6
        xor a
        ld (de),a
        call text_new
        jr sy_7
sy_5:   push ix
        pop hl
        ld b,REC
        call same
        jr z,sy_6
        call text_new
        call thing_text
sy_7:   pop bc
        push bc
        ld hl,(SCENE and #FFFF)+HEAD
        ld de,LINE
        inc b
sy_8:   dec b
        jr z,sy_9
        add hl,de
        jr sy_8
sy_9:   call send
sy_6:   pop bc
        inc b
        ld a,b
        cp N_OBJ
        jr nz,sy_4
        ld a,1
        ld (all_sent),a
        ld a,(news)
        or a
        ret z
        call idle
        ld a,#49                ; RT_SCENE address length clock
        call cmd
        ld hl,SCENE and #FFFF
        call op16
        ld a,(SCENE-#C000)/65536
        call op
        ld hl,HEAD+N_OBJ*LINE
        call op16
        ld hl,0
        call op16
        call idle
        ld hl,answer
        ld e,8
        call results
        ld a,(answer+7)
        or a
        ld e,a
        ld hl,errtext
        jp nz,results
        ret
;; B bytes at HL the same as at DE? z; they are made so
same:   ld c,0
sa_1:   ld a,(de)
        cp (hl)
        jr z,sa_2
        ld a,(hl)
        ld (de),a
        inc c
sa_2:   inc hl
        inc de
        djnz sa_1
        ld a,c
        or a
        ret
;; the text in tbuf to card memory at HL (SCENE's 64K), DE bytes of it, spaces after its end
send:   ld a,1
        ld (news),a
        push hl
        push de
        call idle
        ld a,#80                ; MEM_WRITE address count
        call cmd
        pop de
        pop hl
        call op16
        ld a,(SCENE-#C000)/65536
        call op
        ex de,hl
        call op16
        ex de,hl
        push de
        ld hl,(outp)
        ld de,(tbuf)
        or a
        sbc hl,de
        ld b,h
        ld c,l                  ; BC: the text's length
        pop hl
        or a
        sbc hl,bc
        push hl                 ; the spaces
        ex de,hl
        ld d,b
        ld e,c
        ld bc,UB_P_DATA
se_1:   ld a,d
        or e
        jr z,se_2
        ld a,(hl)
        out (c),a
        inc hl
        dec de
        jr se_1
se_2:   pop de
        ld h," "
se_3:   ld a,d
        or e
        ret z
        out (c),h
        dec de
        jr se_3
text_new:
        ld hl,(tbuf)
        ld (outp),hl
        ret
head_text:
        ld a,(sky)
        ld hl,p_skies
        call nth
        call pattern
        ld a,(floor)
        ld hl,p_floors
        call nth
        call pattern
        ld hl,p_finish
        jr pattern
thing_text:                     ; the object IX
        ld a,(ix+0)
        dec a
        ld hl,p_things
        call nth
        jr pattern
nth:    add a,a                 ; HL: a table of addresses -> its A-th
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        ret

;; A pattern: text, and in it these, about the object IX or the camera
CENT    equ 1                   ; o: its word at o, in hundredths
MINUS   equ 2                   ; o: the same, the other way round
WHOLE   equ 3                   ; o: its word at o
COLOUR  equ 4                   ; its colour
MATTER  equ 5                   ; its material's pattern
WORDC   equ 6                   ; address: the word there, in hundredths
WORDW   equ 7                   ; address: the word there
CALL_P  equ 8                   ; pattern
pattern:
        ld a,(hl)
        inc hl
        or a
        ret z
        cp 9
        jr c,pa_1
        call emit
        jr pattern
pa_1:   cp COLOUR
        jr z,pa_colour
        cp MATTER
        jr z,pa_matter
        jr nc,pa_word
        ld e,(hl)               ; the object's
        inc hl
        ld d,0
        push hl
        push ix
        pop hl
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        cp WHOLE
        jr z,pa_whole
        cp MINUS
        call z,negate
pa_cent:
        call cents
        pop hl
        jr pattern
pa_whole:
        call signed
        pop hl
        jr pattern
pa_word:
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ex de,hl
        cp CALL_P
        jr z,pa_call
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        cp WORDC
        jr z,pa_cent
        jr pa_whole
pa_call:
        call pattern
        pop hl
        jr pattern
pa_colour:
        push hl
        ld hl,p_rgb
        call text
        ld b,3
        push ix
        pop de
        inc de
        inc de
pc_1:   ld a,(de)
        inc de
        push bc
        push de
        ld l,a
        ld h,0
        call cents
        pop de
        pop bc
        ld a,">"
        dec b
        jr z,pc_2
        ld a,","
        call emit
        jr pc_1
pc_2:   call emit
        pop hl
        jp pattern
pa_matter:
        push hl
        ld hl,p_matter
        ld a,(ix+0)
        cp T_LIGHT
        jr nz,pm_1
        ld hl,p_lights
pm_1:   ld a,(ix+1)
        call nth
        call pattern
        pop hl
        jp pattern
text:   ld a,(hl)
        inc hl
        or a
        ret z
        call emit
        jr text
;; A into the text at outp (10: the end of a line). Keeps all
emit:   push hl
        push af
        ld hl,(outp)
        cp 10
        jr nz,em_1
        ld (hl),13
        inc hl
em_1:   ld (hl),a
        inc hl
        ld (outp),hl
        pop af
        pop hl
        ret
;; HL into the text: hundredths, with its sign, no more digits than it needs
cents:  call sign
        ld de,100
        ld bc,-1
ce_1:   inc bc
        or a
        sbc hl,de
        jr nc,ce_1
        add hl,de
        push hl
        ld h,b
        ld l,c
        call number
        pop hl
        ld a,l
        or a
        ret z
        push af
        ld a,"."
        call emit
        pop af
        ld b,"0"-1
ce_2:   inc b
        sub 10
        jr nc,ce_2
        add a,10
        push af
        ld a,b
        call emit
        pop af
        ret z
        add a,"0"
        jp emit
sign:   bit 7,h
        ret z
        ld a,"-"
        call emit
        jp negate
signed: call sign
number: ex de,hl                ; HL >= 0 as it is
        ld hl,(outp)
        ex de,hl
        call decimal
        ld (outp),de
        ret

;; ---------------------------------------------------------------- the status line
progress:
        ld hl,t_drawing
percent:
        ld de,status
        call copy
        push de
        ld a,(row)              ; row x 100 / rows
        ld l,a
        ld h,0
        ld a,(cam_h)
        ld e,a
        ld a,(job)
        cp 3
        jr nz,pe_1
        ld a,(big_h)
        ld e,a
pe_1:   push de
        ld d,h
        ld e,l
        add hl,hl
        add hl,de
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,de
        add hl,hl
        add hl,hl
        pop de
        ld d,0
        call div16
        pop de
        call decimal
        ld hl,t_percent
        call copy
        jr say
ready:  ld a,(answer)           ; (the card did not understand its own scene: say so)
        or a
        jr z,rd_1
        ld de,status
        ld hl,t_wrong
        call copy
        ld hl,(answer+1)
        call decimal
        ld hl,t_colon
        call copy
        ld a,(answer+7)
        ld l,a
        ld h,0
        ld bc,errtext
        add hl,bc
        ld (hl),0
        ld h,b
        ld l,c
        call copy
        jr say
rd_1:   ld hl,t_ready
        ld de,status
        call copy
        ld a,(nobj)
        ld l,a
        ld h,0
        call decimal
        ld hl,t_objects
        call copy
        ld a,(sel)
        inc a
        jr z,rd_2
        call picked
        ld a,(ix+0)
        dec a
        ld hl,names_t
        push de
        call nth
        pop de
        call copy
        ld hl,t_picked
        call copy
rd_2:   jr say
say_text:
        ld de,status
        call copy
say:    ld a,(winid)
        inc a                   ; (no window yet)
        ret z
        ld a,37
        ld (msg),a
        jp ub_send_win
copy:   ld a,(hl)
        ld (de),a
        or a
        ret z
        inc hl
        inc de
        jr copy
;; HL in decimal at DE, no zeros before it, then a 0. Keeps IX
decimal:
        push ix
        ld c,0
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
        xor a
        ld (de),a
        pop ix
        ret
tens:   dw 10000,1000,100,10,0

;; ---------------------------------------------------------------- chance
;; A -> A: 0 to A-1. Destroys HL, DE
random: push bc
        ld b,a
        ld hl,(seed)
        ld a,h
        rra
        ld a,l
        rra
        xor h
        ld h,a
        ld a,l
        rra
        ld a,h
        rra
        xor l
        ld l,a
        xor h
        ld h,a
        ld (seed),hl
        ld e,b                  ; H x B / 256
        ld d,0
        ld a,h
        ld hl,0
        ld b,8
ra_1:   add hl,hl
        rla
        jr nc,ra_2
        add hl,de
ra_2:   djnz ra_1
        ld a,h
        pop bc
        ret
;; one of the nine places that is free, a little beside its middle (tenths)
new_slot:
        ld b,20
ns_1:   push bc
        ld a,9
        call random
        ld e,a
        ld d,0
        ld hl,slots
        add hl,de
        pop bc
        ld a,(hl)
        or a
        jr z,ns_2
        djnz ns_1
ns_2:   ld (hl),1
        ld hl,placexz
        add hl,de
        add hl,de
        push hl
        ld a,7
        call random
        pop hl
        sub 3
        add a,(hl)
        ld (slotx),a
        inc hl
        push hl
        ld a,7
        call random
        pop hl
        sub 3
        add a,(hl)
        ld (slotz),a
        ret
placexz: db -25,-14, 0,-18, 25,-14, -26,11, 1,8, 26,11, -28,34, 0,33, 28,34

;; ---------------------------------------------------------------- the large picture: over the desktop, or on HDMI alone
c_big:  call cease
        ld a,(ub_can32)
        or a
        jr nz,cb_win
        ld a,(ub_free)
        or a
        ld hl,t_nobig
        jp z,say_text
        call turn               ; the V9990: 512 x 212 in 32768 colours
        ld a,#97
        ld (ub_vregs+1),a
        call ub_hdmi16
        ld hl,512
        ld (ub_vport+4),hl
        ld a,#03
        call cmd
        ld hl,ub_vport
        ld e,8
        call opblk
        xor a
        ld (all_sent),a
        call ub_again
        call ub_unlock
        ld hl,512
        ld (big_w),hl
        ld hl,212
        ld (big_h),hl
        ld hl,464
        ld (big_a),hl
        jp cb_go
cb_win: rst #20                 ; (the button still down would click on the new window)
        dw #813F
        and 7
        jr z,cb_0
        rst #30
        jr cb_win
cb_0:   ld a,1                  ; a window as large as the desktop; behind it nothing of the overlay's colour
        ld (c_key+4),a
        ld (c_key2+4),a
        ld de,-2
        ld b,1
        call redraw_some
        ld hl,(ub_width)
        ld de,-4
        add hl,de
        ld a,h
        cp 2
        jr c,cb_1
        ld hl,512
cb_1:   ld (big_w),hl
        ld (place2+4),hl
        ex de,hl
        ld hl,(ub_height)
        ld bc,-35
        add hl,bc
        ld (big_h),hl
        ld (place2+6),hl
        ld ix,window2+8
        ld b,4
cb_2:   ld (ix+0),e
        ld (ix+1),d
        ld (ix+2),l
        ld (ix+3),h
        ld a,b                  ; (now, then after the place in the document: full, least, most)
        cp 4
        ld bc,4
        jr nz,cb_3
        ld bc,8
cb_3:   add ix,bc
        ld b,a
        djnz cb_2
        ld (c_back2+10),de
        ld (c_back2+12),hl
        ld (c_hid2+10),de
        ld (c_hid2+12),hl
        ld a,(ub_keycol)
        or 128
        ld (c_back2+4),a
        ld hl,(img_aspect)
        ld (big_a),hl
        ld hl,status
        ld (hl),0
        ld hl,window2
        ld de,group2
        call ub_open
        ret nc
        ld hl,window2
        ld (topwin),hl
        ld hl,place2
        call ub_overlay
        call turn
        ld a,(ub_pagead+2)      ; both pages are one: from the even one
        and #FE
        ld (ub_pagead+2),a
        ld (ub_shown+2),a
        ld hl,(ub_pagead)
        ld (ub_shown),hl
        ld a,UB_BD16W
        call ub_surface
        ld a,#52                ; GFX_CLS
        call cmd
        ld hl,0
        call op16
        ld a,6+16
        ld (ub_flags),a
        ld hl,#7001             ; (it is to be sent again)
        ld (ub_ovx),hl
        call ub_unlock
cb_go:  xor a
        ld (row),a
        ld a,3
        ld (job),a
        ret
big_close:
        ld a,(mainwin)
        ld b,a
        ld a,(winid)
        cp b
        ret z
        ld a,46                 ; the window away
        ld (msg),a
        call ub_send_win
        ld a,(mainwin)
        ld (winid),a
        ld hl,window
        ld (topwin),hl
        ld a,(ub_keycol)
        or 128
        ld (c_key+4),a
        ld (c_key2+4),a
        ld hl,place
        call ub_overlay
        ld de,-2
        ld b,1
        call redraw_some
        ld a,1
        ld (job),a
        ret
;; its next rows
big_rows:
        call sync
        ld a,(ub_can32)
        or a
        ld a,UB_OFF
        jr z,bg_1
        ld a,UB_BD16W
bg_1:   call ub_surface
        ld c,6
        ld hl,(big_a)
        call rt_viewx
        call q_strip
        ld hl,(big_w)
        ld de,(big_h)
        ld bc,0
        call part_of
        call q_get
        ld hl,(cam_w)
        push hl
        ld hl,(big_w)
        ld (cam_w),hl
        call trace_rows
        pop hl
        ld (cam_w),hl
        ld a,(big_h)
        call advance
        ld hl,t_drawing
        jp nz,percent
        xor a
        ld (job),a
        ld hl,t_bigdone
        jp say_text

;; ---------------------------------------------------------------- the picture into a .BMP file
c_file1:
        ld hl,320
        ld de,240
        jr cq_1
c_file2:
        ld hl,640
        ld de,480
cq_1:   ld (big_w),hl
        ld (big_h),de
        call cease
        ld hl,mask2
        ld a,3
        jp select_save
file_start:
        ld hl,path2             ; File_New
        call create
        jp c,sv_bad
        ld (f_handle),a
        ld hl,(big_w)           ; its sizes: W x 3 x H + 54
        ld (bmp+18),hl
        ld de,(big_h)
        ld (bmp+22),de
        call x3
        ld (f_line),hl
        ld a,(f_handle)
        ld (handle),a
        ld hl,bmp
        ld bc,54
        call write
        jr c,fl_bad
        ld hl,(big_h)
        ld (f_row),hl
        ld a,4
        ld (job),a
        ret
fl_bad: call close
        ld hl,t_notsaved
        ld a,1
        ld (job),a
        jp say_text
;; four rows more, from the lowest up, 320 dots of them at a time
file_rows:
        call sync
        ld a,UB_BD16W
        call ub_surface
        ld c,6
        ld hl,0
        call rt_viewx
        ld hl,(f_row)
        ld de,-4
        add hl,de
        ld (f_row),hl
        ld hl,0
fl_1:   ld (f_x),hl
        ld a,#4B                ; RT_PART
        call cmd
        ld hl,(big_w)
        call op16
        ld hl,(big_h)
        call op16
        ld hl,(f_x)
        call op16
        ld hl,(f_row)
        call op16
        call q_get
        ld hl,320
        ld de,4
        call trace
        ld b,4                  ; IMAGE_PACK: each row where it belongs in the file, the last one first
        ld hl,(f_x)
        call x3
        ld de,UB_PACKED and #FFFF
        add hl,de
fl_2:   push bc
        push hl
        ld a,#69
        call cmd
        ld hl,0
        call op16
        dec b
        pop hl
        pop bc
        push bc
        push hl
        ld l,b
        ld h,0
        dec l
        call op16
        ld hl,320
        call op16
        ld hl,1
        call op16
        pop hl
        call op16
        ld de,(f_line)
        add hl,de
        ld a,UB_PACKED/65536
        call op
        ld a,3
        call op
        xor a
        call op
        pop bc
        djnz fl_2
        call idle
        ld hl,(f_x)
        ld de,320
        add hl,de
        ld de,(big_w)
        push hl
        or a
        sbc hl,de
        pop hl
        jp c,fl_1
        ld hl,(f_line)          ; from the card, into the file (the bitmaps' memory is free for it)
        add hl,hl
        add hl,hl
        ld (fetch+7),hl
        ld hl,(bitmaps)
        ld (fetch+3),hl
        ld hl,fetch
        call ub_fetch
        ld a,(f_handle)
        ld (handle),a
        ld hl,(bitmaps)
        ld bc,(fetch+7)
        call write
        jp c,fl_bad
        ld hl,t_file
        ld de,status
        call copy
        ld hl,(f_row)
        call decimal
        ld hl,t_togo
        call copy
        call say
        ld hl,(f_row)
        ld a,h
        or l
        ret nz
        call close
        ld a,1
        ld (job),a
        ld hl,t_saved
        jp say_text

;; ---------------------------------------------------------------- files
c_open: call keep
        ret c
        ld a,1
        ld hl,mask
        ld b,0
        jr select
c_save: ld a,(path)
        or a
        jp nz,save_it
c_saveas:
        ld hl,mask
        ld a,2
select_save:
        ld b,64
;; SymbOS's file window: HL the mask and path, A what is done with it then
select: ld (sel_op),a
        ld (msg+8),hl
        ld a,(app_bank)
        or b
        ld l,a
        ld h,8                  ; (no volume's name)
        ld (msg+6),hl
        ld hl,100
        ld (msg+10),hl
        ld hl,5000
        ld (msg+12),hl
        ld a,31
        ld (msg),a
        jp ub_system
chosen: ld a,(msg+1)
        inc a
        jr nz,ch_1
        ld a,(msg+2)            ; it is open: in front of this window until it is closed
        ld (window+51),a
        jp events
ch_1:   dec a
        jp nz,events
        ld hl,events
        push hl
        ld a,(sel_op)
        dec a
        jr z,ch_load
        dec a
        jr z,save_it
        jp file_start
ch_load:
        call load
        jp selected

;; the scene as text, then all of its numbers
save_it:
        call cease
        ld hl,path
        call create
        jp c,sv_bad
        ld (handle),a
        call text_new
        ld hl,p_saved
        call pattern
        ld ix,state
        ld hl,p_savecam
        call pattern
        call head_text
        call write_text
        jr c,sv_err
        ld b,0
sv_1:   ld a,(nobj)
        cp b
        jr z,sv_2
        push bc
        ld a,b
        call object
        call text_new
        call thing_text
        call write_text
        pop bc
        jr c,sv_err
        inc b
        jr sv_1
sv_2:   ld hl,(nsamp)
        ld (film_n),hl
        ld hl,(tend)
        ld (film_n+2),hl
        ld hl,film_n
        ld bc,4
        call write_hex
        jr c,sv_err
        ld hl,state
        ld bc,STSIZE
        call write_hex
        jr c,sv_err
        ld hl,(nsamp)
        call sample
        ld de,(samples)
        or a
        sbc hl,de
        ld b,h
        ld c,l
        ex de,hl
        call write_hex
        jr c,sv_err
        call close
        xor a
        ld (unsaved),a
        ld hl,t_saved
        jp say_text
sv_err: call close
sv_bad: ld hl,t_notsaved
        jp say_text
;; BC bytes at HL, as lines: //: and up to 32 of them in hexadecimal
write_hex:
        ld a,b
        or c
        ret z
        push hl
        push bc
        call text_new
        ld a,"/"
        call emit
        call emit
        ld a,":"
        call emit
        pop bc
        pop hl
        ld d,32
wx_1:   ld a,(hl)
        inc hl
        push af
        rrca
        rrca
        rrca
        rrca
        call nibble
        pop af
        call nibble
        dec bc
        ld a,b
        or c
        jr z,wx_2
        dec d
        jr nz,wx_1
wx_2:   ld a,10
        call emit
        push hl
        push bc
        call write_text
        pop bc
        pop hl
        ret c
        jr write_hex
nibble: and 15
        cp 10
        jr c,ni_1
        add a,7
ni_1:   add a,"0"
        jp emit
write_text:
        ld hl,(outp)
        ld de,(tbuf)
        or a
        sbc hl,de
        ld b,h
        ld c,l
        ex de,hl
;; BC bytes from HL into the file; carry: not all of them
write:  ld a,21
        call file
        ret c
        or a
        ret z
        scf
        ret
create: xor a                   ; HL: a path -> A its handle (File_New)
        ld (handle),a
        ld a,17
        jp file
;; the file at path: the numbers in its //: lines
load:   call cease
        ld a,18                 ; File_Open
        ld hl,path
        call file
        jp c,lo_bad
        ld (handle),a
        ld hl,film_n            ; they go here first,
        ld (l_to),hl
        ld hl,4
        ld (l_left),hl
        xor a
        ld (l_part),a
        ld (l_state),a
lo_1:   ld hl,(tbuf)
        ld a,20                 ; File_Input
        ld bc,1024
        call file
        jr c,lo_err
        ld bc,(msg+4)
        ld a,b
        or c
        jr z,lo_end
        ld hl,(tbuf)
        push bc
lo_2:   ld a,(hl)
        push hl
        push bc
        call load_char
        pop bc
        pop hl
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,lo_2
        pop hl
        ld de,-1024
        add hl,de
        jr c,lo_1
lo_end: call close
        ld a,(l_part)           ; all three parts there, and in their bounds?
        cp 3
        jr nz,lo_bad
        ld a,(base+N_OBJ*REC)
        cp N_OBJ+1
        jr nc,lo_bad
        ld b,a
        ld hl,base
        or a
        jr z,lo_4
lo_3:   ld a,(hl)
        dec a
        cp T_LIGHT
        jr nc,lo_bad
        inc hl
        ld a,(hl)
        cp 8
        jr nc,lo_bad
        ld de,REC-1
        add hl,de
        djnz lo_3
lo_4:   ld hl,(base+STSIZE-3)
        ld a,l
        cp 6
        jr nc,lo_bad
        ld a,h
        cp 4
        jr nc,lo_bad
        ld hl,base
        ld de,state
        ld bc,STSIZE
        ldir
        call new_1
        ld hl,(film_n)
        ld (nsamp),hl
        ld hl,(film_n+2)
        ld (tend),hl
        ld hl,t_loaded
        jp say_text
lo_err: call close
lo_bad: xor a
        ld (path),a
        ld hl,0                 ; (the film may be half another's)
        ld (nsamp),hl
        ld hl,t_noload
        jp say_text
;; a character of the file. l_state: 0 a line's start, 1 / 2 // 3 //: 4 a byte's second half, 9 any other line
load_char:
        cp 13
        ret z
        cp 10
        jr nz,lc_1
        xor a
        ld (l_state),a
        ret
lc_1:   ld c,a
        ld a,(l_state)
        cp 9
        ret z
        cp 3
        jr nc,lc_hex
        ld e,a
        ld d,0
        ld hl,lc_mark
        add hl,de
        inc a
        ld b,a
        ld a,(hl)
        cp c
        ld a,b
        jr z,lc_2
        ld a,9
lc_2:   ld (l_state),a
        ret
lc_mark: db "//:"
lc_hex: ld a,c
        sub "0"
        cp 10
        jr c,lc_3
        sub 7
lc_3:   and 15
        ld c,a
        ld a,(l_state)
        cp 4
        jr z,lc_4
        ld a,c
        ld (l_half),a
        ld a,4
        jr lc_2
lc_4:   ld a,(l_half)
        rlca
        rlca
        rlca
        rlca
        or c
        ld c,a
        ld a,3
        ld (l_state),a
        ld hl,(l_left)
        ld a,h
        or l
        ret z                   ; (more than there should be)
        dec hl
        ld (l_left),hl
        ex de,hl
        ld hl,(l_to)
        ld (hl),c
        inc hl
        ld (l_to),hl
        ld a,d
        or e
        ret nz
        ld hl,l_part            ; that part is there: the next
        inc (hl)
        ld a,(hl)
        cp 2
        jr z,lc_film
        ret nc
        ld hl,base
        ld (l_to),hl
        ld hl,STSIZE
        ld (l_left),hl
        ret
lc_film:
        ld hl,(film_n)
        ld de,N_SAMP+1
        or a
        sbc hl,de
        ret nc
        add hl,de
        call sample
        ld de,(samples)
        ld (l_to),de
        or a
        sbc hl,de
        ld (l_left),hl
        ret nz
        ld a,3
        ld (l_part),a
        ret
close:  ld a,19
;; a file manager's function A, with HL, BC, the handle; its A and carry (msg+4: its BC)
file:   ld (msg+1),a
        ld (msg+8),hl
        ld (msg+4),bc
        ld a,26
        ld (msg),a
        ld a,(handle)
        ld (msg+3),a
        ld a,(app_bank)
        ld (msg+6),a
        ld (msg+11),a
        call ub_system
fz_1:   ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ld a,(msg)
        cp 154
        jr nz,fz_1
        ld hl,(msg+2)
        ld a,l
        rra
        ld a,h
        ret

;; ---------------------------------------------------------------- once: the desktop's kind, the window's shape
setup:  ld hl,data_end-1        ; the bitmaps' memory
        inc hl
        ld (bitmaps),hl
        ld hl,window
        ld (topwin),hl
        call ub_desktop
        call ub_colours
        call ub_slot
        ld hl,(ub_width)
        ld bc,464               ; 512 across: a dot 1.8 as high as wide
        ld a,h
        cp 2
        ld de,256               ; 320, 384: square, about
        jr c,su_1
        ld de,464
        jr nz,su_0
        ld a,l
        cp 88
        jr c,su_1
su_0:   ld de,614               ; 640, 768 (and 1024)
su_1:   ld (img_aspect),de
        ld a,h
        cp 2
        ld hl,lay_small
        jr c,su_2
        ld a,(ub_can32)
        or a
        jr z,su_2
        ld hl,lay_big
su_2:   ld a,(hl)               ; how many views; the window's size, the overlay's
        inc hl
        ld (n_views),a
        ld de,place+4
        ld bc,4
        ldir
        ld de,window+8
        call su_size
        ld de,window+16
        call su_size
        call su_size
        call su_size
        ld bc,4
        add hl,bc
        ld de,views             ; the views' places
        ld bc,24
        ldir
        ld de,controls+6        ; and the controls'
        ld a,N_CTRL
su_4:   ld bc,8
        ldir
        ex de,hl
        ld c,8
        add hl,bc
        ex de,hl
        dec a
        jr nz,su_4
        ld hl,(place+4)
        ld (pic_w),hl
        ld hl,(views+4)
        ld (cam_w),hl
        ld hl,(views+6)
        ld (cam_h),hl
        ld hl,place
        call ub_overlay
        ld a,(ub_can32)
        or a
        jr z,su_5
        ld a,(ub_keycol)        ; the picture's place in the overlay's key colour, the bitmaps hidden
        or 128
        ld (c_key+4),a
        ld (c_key2+4),a
        ld a,64+10
        ld (c_pic+2),a
        ld (c_pic2+2),a
        jr su_6
su_5:   ld hl,(bitmaps)
        ld (pic_hdr),hl
        ld (c_pic+4),hl
        ld de,SML_W
        ld b,SML_H
        push hl
        call ub_bitmap
        pop hl
        push hl
        pop ix
        ld e,(ix+7)
        ld d,(ix+8)
        add hl,de
        ld de,UB_HEADER
        add hl,de
        ld (plan_hdr),hl
        ld (c_pic2+4),hl
        ld de,PLAN_W
        ld b,SML_H
        call ub_bitmap
su_6:   ld a,1
        ld (ub_mine),a
        jp ub_again
su_size:
        push hl
        ld bc,4
        ldir
        pop hl
        ret

;; how many views, the overlay (w, h), the window's contents (w, h), the views (x, y, w, h), the controls (x, y, w, h)
lay_big: db 3
        dw 484,124, 486,153
        dw 0,0,248,124, 252,0,232,61, 252,63,232,61
        dw 0,0,486,153, 0,0,248,124, 248,0,236,124, 0,0,248,124, 252,0,232,124 ; ground, the key colour's two, the bitmaps
        dw 0,0,248,124, 252,0,232,61, 252,63,232,61                         ; to click on
        dw 1,126,26,12, 28,126,26,12, 55,126,24,12, 80,126,28,12, 109,126,28,12, 138,126,30,12     ; ball .. light
        dw 172,126,38,12, 211,126,34,12, 246,126,38,12                     ; move, size, turn
        dw 288,126,30,12, 319,126,28,12, 351,126,42,12, 397,126,32,12, 430,126,30,12               ; copy, delete, render, record, play
        dw 1,140,64,12, 70,142,60,8, 134,142,60,8, 198,142,60,8            ; material, red, green, blue
        dw 266,140,44,12, 314,140,44,12, 362,140,44,12                     ; the numbers
lay_small: db 2
        dw 292,100, 292,141
        dw 0,0,SML_W,SML_H, SML_W+4,0,PLAN_W,SML_H, 0,0,0,0
        dw 0,0,292,141, 0,0,SML_W,SML_H, SML_W,0,PLAN_W+4,SML_H, 0,0,SML_W,SML_H, SML_W+4,0,PLAN_W,SML_H
        dw 0,0,SML_W,SML_H, SML_W+4,0,PLAN_W,SML_H, 290,99,1,1
        dw 1,102,28,12, 30,102,26,12, 57,102,24,12, 82,102,30,12, 113,102,28,12, 142,102,32,12
        dw 176,102,38,12, 215,102,36,12, 252,102,39,12
        dw 1,115,32,12, 34,115,28,12, 64,115,44,12, 200,115,44,12, 246,115,44,12
        dw 1,128,60,12, 64,130,34,8, 100,130,34,8, 136,130,34,8
        dw 172,128,39,12, 212,128,39,12, 252,128,39,12

        include "ubsym.inc"

names_m: dw n_m0,n_m1,n_m2,n_m3,n_m4,t_f3,n_m6,t_f1
names_l: dw n_l0,n_l1,n_l2
names_t: dw i_ball,i_box,i_cyl,i_cone,i_ring,i_light
i_ball: db ", a ball",0
i_box:  db ", a box",0
i_cyl:  db ", a cylinder",0
i_cone: db ", a cone",0
i_ring: db ", a ring",0
i_light: db ", a light",0
t_picked: db " picked",0
t_ready: db "Ready: ",0
t_objects: db " things",0
t_wrong: db "Line ",0
t_colon: db ": ",0
t_drawing: db "Tracing: ",0
t_percent: db " %",0
t_full: db "No room for more things",0
t_nofilm: db "No film yet: Rec, then drag things",0
t_filmfull: db "The film is full",0
t_rec:  db "Recording: drag things or the view. ",0
t_secs: db " s",0
t_play: db "Playing, traced as it goes",0
t_frame: db "Making picture ",0
t_of:   db " of ",0
t_smooth: db "Playing the pictures made",0
t_nobig: db "Only with the V9990 free, or as the desktop",0
t_bigdone: db "Done",0
t_file: db "Writing the file: ",0
t_togo: db " rows to go",0
t_saved: db "Saved",0
t_loaded: db "Loaded",0
t_noload: db "That is no scene of Ray Studio",0
t_notsaved: db "It could not be saved",0

;; ---------------------------------------------------------------- the patterns: the scene's text
p_camera:                       ; for the card: RT_VIEW turns it
        db "camera { location <",WORDC:dw looks
        db ",",WORDC:dw looks+2
        db ",",WORDC:dw looks+4
        db ">+<0,0,-8> look_at <",WORDC:dw looks
        db ",",WORDC:dw looks+2
        db ",",WORDC:dw looks+4
        db "> angle 48 }",10,0
p_saved: db "// Ray Studio, for the Ultraboost card. The lines that begin //: are the editor's own",10,0
p_savecam:                      ; in a file: where it is
        db "#declare Round = ",WORDW:dw yaw
        db " * pi / 180;",10,"#declare Up = ",WORDW:dw pitch
        db " * pi / 180;",10,"#declare Far = ",WORDC:dw dist
        db ";",10,"camera { location <",WORDC:dw looks
        db " - Far * cos(Up) * sin(Round), ",WORDC:dw looks+2
        db " + Far * sin(Up), ",WORDC:dw looks+4
        db " - Far * cos(Up) * cos(Round)>",10,"  look_at <",WORDC:dw looks
        db ", ",WORDC:dw looks+2
        db ", ",WORDC:dw looks+4
        db "> angle 48 }",10,0
p_skies: dw k_day,k_dusk,k_night,k_grey
k_day:  db "sky_sphere { pigment { gradient y color_map { [0 color rgb <0.75,0.85,1>] [1 color rgb <0.1,0.25,0.7>] } } }",10,0
k_dusk: db "sky_sphere { pigment { gradient y color_map { [0 color rgb <1,0.6,0.3>] [1 color rgb <0.25,0.1,0.4>] } } }",10,0
k_night: db "background { color rgb <0.03,0.04,0.12> }",10,0
k_grey: db "background { color rgb <0.6,0.62,0.66> }",10,0
p_floors: dw k_none,k_check,k_wood,k_marble,k_water,k_plain
k_none: db 0
k_check: db "plane { y, 0 pigment { checker color rgb <0.9,0.9,0.85>, color rgb <0.15,0.2,0.35> } finish { reflection 0.1 } }",10,0
k_wood: db "plane { y, 0 pigment { wood color rgb <0.75,0.5,0.25>, color rgb <0.5,0.28,0.1> scale 0.6 turbulence 0.25 rotate x*90 translate <-9,2,0> } finish { reflection 0.06 } }",10,0
k_marble: db "plane { y, 0 pigment { marble color rgb <0.92,0.92,0.9>, color rgb <0.35,0.4,0.45> turbulence 0.8 scale 1.5 } finish { reflection 0.12 } }",10,0
k_water: db "plane { y, 0 pigment { color rgb <0.05,0.18,0.28> } normal { ripples 0.12 scale 0.5 } finish { reflection 0.5 } }",10,0
k_plain: db "plane { y, 0 pigment { color rgb <0.55,0.55,0.52> } }",10,0
p_finish:
        db "#declare Shiny = finish { phong 0.8 phong_size 70 reflection 0.12 }",10
        db "#declare Mirror = finish { diffuse 0.2 reflection 0.7 phong 1 phong_size 90 }",10
        db "#declare Clear = finish { phong 1 phong_size 120 diffuse 0.1 }",10
        db "#declare Metal = finish { phong 1 phong_size 50 reflection 0.4 diffuse 0.5 }",10
        db "#declare Stone = finish { phong 0.5 reflection 0.08 }",10,0
p_rgb:  db "rgb <",0
p_things: dw k_ball,k_box,k_cyl,k_cone,k_ring,k_light
k_ball: db "sphere { <0,0,0>, ",CENT,O_SIZE,MATTER,CALL_P:dw k_place
        db 0
k_box:  db "box { <",MINUS,O_SIZE,",",MINUS,O_SIZE+2,",",MINUS,O_SIZE+4,">, <",CENT,O_SIZE,",",CENT,O_SIZE+2,",",CENT,O_SIZE+4,">",MATTER,CALL_P:dw k_turn
        db 0
k_cyl:  db "cylinder { <0,",MINUS,O_SIZE+2,",0>, <0,",CENT,O_SIZE+2,",0>, ",CENT,O_SIZE,MATTER,CALL_P:dw k_turn
        db 0
k_cone: db "cone { <0,",MINUS,O_SIZE+2,",0>, ",CENT,O_SIZE,", <0,",CENT,O_SIZE+2,",0>, 0",MATTER,CALL_P:dw k_turn
        db 0
k_ring: db "torus { ",CENT,O_SIZE,", ",CENT,O_SIZE+2,MATTER,CALL_P:dw k_turn
        db 0
k_turn: db " rotate <",WHOLE,O_TURN,",",WHOLE,O_TURN+2,",",WHOLE,O_TURN+4,">",CALL_P:dw k_place
        db 0
k_place: db " translate <",CENT,O_POS,",",CENT,O_POS+2,",",CENT,O_POS+4,"> }",10,0
k_light: db "light_source { <",CENT,O_POS,",",CENT,O_POS+2,",",CENT,O_POS+4,"> color ",COLOUR,MATTER," }",10,0
p_matter: dw m_shiny,m_matt,m_mirror,m_glass,m_metal,m_marble,m_wood,m_check
m_shiny: db " pigment { ",COLOUR," } finish { Shiny }",0
m_matt: db " pigment { ",COLOUR," }",0
m_mirror: db " pigment { ",COLOUR," } finish { Mirror }",0
m_glass: db " pigment { ",COLOUR," transmit 0.9 } finish { Clear } interior { ior 1.45 }",0
m_metal: db " pigment { ",COLOUR," } finish { Metal }",0
m_marble: db " pigment { marble rgb <0.95,0.95,0.9>, ",COLOUR," turbulence 0.9 scale 0.7 } finish { Stone }",0
m_wood: db " pigment { wood ",COLOUR,", rgb <0.35,0.2,0.08> turbulence 0.2 scale 0.3 }",0
m_check: db " pigment { checker ",COLOUR,", rgb 0.95 scale 0.4 } finish { Stone }",0
p_lights: dw l_hard,l_soft,l_none
l_hard: db 0
l_soft: db " area_light <0.9,0,0>, <0,0,0.9>, 4, 4",0
l_none: db " shadowless",0

;; ---------------------------------------------------------------- what the program remembers
place:   dw 0,0,0,0
         db 0
place2:  dw 0,0,0,0
         db 0
views:   defs 24,0              ; the camera's, the plans': x y w h
n_views: db 0
plan_a:  db 1,2                 ; what the plans show: 1 from above, 2 from in front, 3 from the right
plan_x:  dw 0                   ; the plans' middle
plan_y:  dw 150
plan_z:  dw 80
plan_k:  dw 14*16               ; dots a unit x 16
topwin:  dw 0
mainwin: db 255
winid:   db 255
job:     db 0                   ; 1 a draft is wanted, 2 the fine rows, 3 the large picture's, 4 the file's
movie:   db 0                   ; 1 the film, 2 being recorded, 3 its pictures shown, 4 being made
mode:    db 0
quality: db 1
coarse:  db 4
row:     db 0
row0:    db 0
strip:   db 0
sel:     db 0
hit:     db 0
unsaved: db 0
all_sent: db 0
news:    db 0
w_flags: db 0
cam_w:   dw 0
cam_h:   dw 0
pic_w:   dw 0
img_aspect: dw 0
pic_hdr: dw 0
plan_hdr: dw 0
bitmaps: dw 0
big_w:   dw 0
big_h:   dw 0
big_a:   dw 0
outp:    dw 0
tbuf:    dw 0
samples: dw 0
seed:    dw #4C2D
slotx:   db 0
slotz:   db 0
slots:   defs 9,0
;; a drag
view:    db 0
button:  db 0
doing:   db 0
moved:   db 0
from_x:  dw 0
from_y:  dw 0
way_x:   dw 0
way_y:   dw 0
dot_x:   dw 0
dot_y:   dw 0
plane:   dw 0
from_px: dw 0,0,0
p_no:    db 0                   ; RT_PICK's answer
p_hit:   dw 0,0,0
p_on:    dw 0,0,0
p_from:  dw 0,0,0
;; the film
nsamp:   dw 0
tend:    dw 0
last:    dw 0
take:    dw 0
t0:      dw 0
now:     dw 0
secs:    db 0
f_what:  dw 0
f_until: dw 0
f_one:   db 0
f_no:    db 0
f_ad:    dw 0
         db 0
ktab:    defs 84*3,0
;; files
handle:  db 0
f_handle: db 0
sel_op:  db 0
f_line:  dw 0
f_row:   dw 0
f_x:     dw 0
edit_of: db 0                   ; what the last Undo state was kept for (mark_once)
fetch:   defs UB_HEADER,0
film_n:  dw 0,0
l_to:    dw 0
l_left:  dw 0
l_part:  db 0
l_state: db 0
l_half:  db 0
bmp:     db "BM"
         dw 0,0, 0,0, 54,0, 40,0, 0,0, 0,0
         dw 1,24
         defs 24,0
answer:  defs 8,0
errtext: defs 48,0
;; the scene, and four more of it: as the film starts, as the card has it, for Undo, before a drag
state:   defs N_OBJ*REC,0
nobj:    db 0
camera:
yaw:     dw 0
pitch:   dw 0
dist:    dw 0
looks:   dw 0,0,0
floor:   db 0
sky:     db 0
         db 0
base:    defs STSIZE,0
sent:    defs STSIZE,0
undo:    defs STSIZE,0
before:  defs STSIZE,0

;; ================================================================ data: texts, then the bitmaps (one 16K block)
data_start:
        db 0
t_title: db "Ray Studio",0
t_title2: db "Ray Studio: a click closes this",0
t_m1:   db "File",0
t_m2:   db "Edit",0
t_m3:   db "Scene",0
t_m4:   db "View",0
t_m5:   db "Film",0
t_m6:   db "Render",0
t_new:  db "New",0
t_open: db "Open...",0
t_save: db "Save",0
t_saveas: db "Save as...",0
t_help: db "How it works...",0
t_about: db "About...",0
t_quit: db "Quit",0
t_undo: db "Undo  Z",0
t_copy: db "Copy  C",0
t_del:  db "Delete  X",0
t_next: db "Next  N",0
t_drop: db "Down to the floor",0
t_random: db "Random scene",0
t_floor: db "Floor",0
t_sky:  db "Sky",0
t_mat:  db "Material",0
t_f0:   db "None",0
t_f1:   db "Squares",0
t_f2:   db "Boards",0
t_f3:   db "Marble",0
t_f4:   db "Water",0
t_f5:   db "Plain",0
t_k0:   db "Day",0
t_k1:   db "Dusk",0
t_k2:   db "Night",0
t_k3:   db "Grey",0
n_m0:   db "Shiny",0
n_m1:   db "Matt",0
n_m2:   db "Mirror",0
n_m3:   db "Glass",0
n_m4:   db "Metal",0
n_m6:   db "Wood",0
n_l0:   db "Shadows",0
n_l1:   db "Soft",0
n_l2:   db "No shadow",0
t_nothing: db "-",0
t_q1:   db "Fine: 1 ray a dot",0
t_q2:   db "4 rays",0
t_q3:   db "16 rays",0
t_home: db "Camera as at first",0
t_plus: db "Plans larger  +",0
t_less: db "Plans smaller  -",0
t_plan: db "Plan: next side",0
t_recm: db "Record / stop  R",0
t_playm: db "Play / stop  Space",0
t_forget: db "Forget the film",0
t_frames: db "Make its pictures first",0
t_big:  db "Large",0
t_bmp1: db "To a file, 320 x 240...",0
t_bmp2: db "To a file, 640 x 480...",0
b_ball: db "Ball",0
b_box:  db "Box",0
b_cyl:  db "Cyl",0
b_cone: db "Cone",0
b_ring: db "Ring",0
b_light: db "Light",0
b_move: db "Move",0
b_move1: db "[Move]",0
b_size: db "Size",0
b_size1: db "[Size]",0
b_turn: db "Turn",0
b_turn1: db "[Turn]",0
b_copy: db "Copy",0
b_del:  db "Del",0
b_render: db "Render",0
b_rec:  db "Rec",0
b_play: db "Play",0
b_stop: db "Stop",0
status: defs 80,0
t_1:    defs 10,0
t_2:    defs 10,0
t_3:    defs 10,0
t_a1:   db "Ray Studio for the Ultraboost",0
t_a2:   db "Scenes traced by the card, in",0
t_a3:   db "the way of POV-Ray's language",0
t_h1:   db "Drag things: Move, Size or Turn",0
t_h2:   db "Right button: up, down, nearer",0
t_h3:   db "Drag the ground: the camera",0
t_c1:   db "The scene has changes that are",0
t_c2:   db "not saved. Go on without them?",0
t_c3:   db " ",0
t_n1:   db "Ray Studio needs an Ultraboost",0
t_n2:   db "card with coprocessor version",0
t_n3:   db "2.9 or later.",0
data_end:

;; ================================================================ transfer: what the desktop reads
trans_start:
        db 0
msg:    defs 14,0
window: db 1
        dw 1+4+16+32+64         ; icon, close, title, menu, status line
        db 0
        dw 6,2, 0,0, 0,0, 0,0, 0,0, 0,0
        dw icon,t_title,status,m_main,group,0,0
        defs 9+1+140,0
window2: db 1
        dw 1+4+16+64
        db 0
        dw 0,0, 0,0, 0,0, 0,0, 0,0, 0,0
        dw icon,t_title2,status,0,group2,0,0
        defs 9+1+140,0
macro ctrl id,type,param
        dw {id}
        db {type},-1
        dw {param}
        defs 10,0
mend
N_CTRL   equ 29
N_MOVEBT equ 14                 ; (counted from 0)
N_RECBT  equ 20
N_MATBT  equ 22
group:  db N_CTRL,0
        dw controls,0,0
        db 0,0
        defs 4,0
        db 0,0
controls:
        ctrl 0,0,2
c_key:  ctrl 0,0,1
c_key2: ctrl 0,0,1
c_pic:  ctrl 0,10,0
c_pic2: ctrl 0,10,0
        ctrl 60,19,0
        ctrl 61,19,0
        ctrl 62,19,0
        ctrl 21,16,b_ball
        ctrl 22,16,b_box
        ctrl 23,16,b_cyl
        ctrl 24,16,b_cone
        ctrl 25,16,b_ring
        ctrl 26,16,b_light
c_movebt: ctrl 31,16,b_move1
        ctrl 32,16,b_size
        ctrl 33,16,b_turn
        ctrl 11,16,b_copy
        ctrl 12,16,b_del
        ctrl 54,16,b_render
c_recbt: ctrl 50,16,b_rec
c_playbt: ctrl 51,16,b_play
c_matbt: ctrl 34,16,t_nothing
        ctrl 63,24,sl_r
        ctrl 64,24,sl_g
        ctrl 65,24,sl_b
        ctrl 66,32,tx_1
        ctrl 67,32,tx_2
        ctrl 68,32,tx_3
sl_r:   db 1,0
        dw 0,100
        db 5,5
sl_g:   db 1,0
        dw 0,100
        db 5,5
sl_b:   db 1,0
        dw 0,100
        db 5,5
tx_1:   dw t_1,0,0,0,0,8
        db 0,0,0,0
tx_2:   dw t_2,0,0,0,0,8
        db 0,0,0,0
tx_3:   dw t_3,0,0,0,0,8
        db 0,0,0,0
group2: db 2,0
        dw controls2,0,0
        db 0,0
        defs 4,0
        db 0,0
controls2:
c_back2: ctrl 0,0,1
c_hid2: ctrl 69,19,0
m_main: dw 6
        dw 5,t_m1,m_file,0, 5,t_m2,m_edit,0, 5,t_m3,m_scene,0, 5,t_m4,m_view,0, 5,t_m5,m_film,0, 5,t_m6,m_render,0
m_file: dw 9
        dw 1,t_new,3,0, 1,t_open,4,0, 1,t_save,5,0, 1,t_saveas,6,0, 8,0,0,0, 1,t_help,7,0, 1,t_about,1,0, 8,0,0,0, 1,t_quit,2,0
m_edit: dw 5
        dw 1,t_undo,10,0, 1,t_copy,11,0, 1,t_del,12,0, 1,t_next,13,0, 1,t_drop,14,0
m_scene: dw 5
        dw 5,t_mat,m_mat,0, 5,t_floor,m_floor,0, 5,t_sky,m_sky,0, 8,0,0,0, 1,t_random,8,0
m_mat:  dw 8
        dw 1,n_m0,90,0, 1,n_m1,91,0, 1,n_m2,92,0, 1,n_m3,93,0, 1,n_m4,94,0, 1,t_f3,95,0, 1,n_m6,96,0, 1,t_f1,97,0
m_floor: dw 6
        dw 1,t_f0,70,0, 1,t_f1,71,0, 1,t_f2,72,0, 1,t_f3,73,0, 1,t_f4,74,0, 1,t_f5,75,0
m_sky:  dw 4
        dw 1,t_k0,80,0, 1,t_k1,81,0, 1,t_k2,82,0, 1,t_k3,83,0
m_view: dw 8
m_qual: dw 1,t_q1,40,0, 3,t_q2,41,0, 1,t_q3,42,0, 8,0,0,0, 1,t_home,43,0, 1,t_plus,44,0, 1,t_less,45,0, 1,t_plan,46,0
m_film: dw 4
        dw 1,t_recm,50,0, 1,t_playm,51,0, 1,t_frames,53,0, 1,t_forget,52,0
m_render: dw 3
        dw 1,t_big,54,0, 1,t_bmp1,55,0, 1,t_bmp2,56,0
box_about: dw t_a1,6,t_a2,6,t_a3,6
box_help: dw t_h1,6,t_h2,6,t_h3,6
box_keep: dw t_c1,6,t_c2,6,t_c3,6
box_nocard: dw t_n1,6,t_n2,6,t_n3,6
icon:   incbin "gen/ray8.bin"
mask:   db "pov",0
path:   defs 256,0
mask2:  db "bmp",0
path2:  defs 256,0
        defs 200,0
stack_top:
        defs 12,0
        dw start
pid:    db 0
        db 0
trans_end:
