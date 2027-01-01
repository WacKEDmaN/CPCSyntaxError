;; ubsym.inc - the Ultraboost card for SymbOS programs (RASM). Any card drawing in a window:
;;
;;      call ub_check           ; carry: the card is there, coprocessor UB_NEED or later
;;      call ub_desktop         ; the desktop: ub_ncol colours, ub_width x ub_height, ub_fmt, ub_free
;;      call ub_colours         ; its colours as the user has set them, told to the card (before the window opens)
;;      ld hl,pic:ld de,160:ld b,100
;;      call ub_bitmap          ; pic: a C_IMAGE_EXT header made for it (160 x 100, in the desktop's own format)
;;      ld a,UB_BD8             ; from now on everything the card draws goes into its memory, not to the V9990:
;;      call ub_surface         ; the V9990 may be the desktop
;; and for every picture:
;;      ...                     ; any card commands: GFX_*, GTEXT, models, W_*, SCOPE, FRACTAL_DRAW, sprites
;;      ld hl,pic
;;      call ub_picture         ; packed in the desktop's colours, dithered, and read into pic's bitmap
;;      ld b,1                  ; (the control's number)
;;      call ub_redraw          ; and shown
;;
;; On the V9990's desktop there is a better way (ub_can32): the drawing itself, all its colours, over the window.
;; The window's contents are filled with a key colour (ub_keycol: a paint_area control, 128 + the colour) and the card
;; shows the drawing on HDMI wherever that colour is, so menus and windows in front stay in front. Nothing is copied:
;;
;;      call ub_slot            ; after ub_desktop: a slot, its key colour, its memory. ub_can32 0 now: none was free
;;      ld hl,over              ; over: dw x,y,w,h (in the window's contents, desktop dots). One that can be resized
;;                              ; tells its size at +16, +18 of its record, if +2 has bits 0 and 1 set
;;      call ub_overlay         ;       db 1 for each dot twice across, else 0
;; for every picture:
;;      ld a,UB_BD16:call ub_surface    ; (in the page that is not on screen)
;;      ...                     ; the picture's commands
;;      call ub_show            ; and shown, from the next HDMI picture on
;; and every time round:
;;      ld hl,window:call ub_follow     ; the overlay goes where the window is
;; and for every message:
;;      call ub_focus                   ; the window has come to the front: so does its overlay
;;
;; ub_slot's drawings are 256 dots a line (UB_BD16 or UB_BD8), 256 lines, two of them. For a larger window:
;;
;;      ld hl,width:call ub_fit         ; A: the mode with lines long enough for it, up to 1024 dots: the whole desktop
;;      ld e,2:call ub_slot_as          ; a slot with 2 drawings (or 1) of that mode. No carry: no room for them
;;
;; All programs together have 7 slots, and room for 7 windows of 256 dots a line with two drawings, or 4 of 512, or one
;; of 1024 and two of 512. One that needs less gives its slot back (ub_free_slot) and asks again.
;;
;; Several programs can use the card at once: they take turns. Every use of it (any call here that sends it
;; something, from ub_check to ub_free_slot) goes between ub_lock and ub_unlock, and no message is waited for between
;; them. The card has one set of drawing settings: when ub_mine is 0 another program has had it since, so send yours
;; again (ub_colours' and ub_slot's need no more than ub_again), then set ub_mine to 1.
;;
;; The program gives: msg (14 bytes, transfer area), pid (its process number), app_bank, winid; and ub_vars'
;; bitmap room: a header of UB_HEADER bytes and the bitmap straight after it, in one 16K block of its data.
;; Addresses here are used as whole words only (make_symbos.py relocates them).
;;
        ifndef UB_NEED          ; (a program that needs a later one says so before it includes this)
UB_NEED   equ #0209             ; the coprocessor's version
        endif
UB_PACKED equ #0270000          ; card memory: the packed picture (64K)
UB_SURF   equ #0080000          ; card memory: the drawing (SURFACE): 512K from here, of which its lines are used
UB_OFF    equ 0                 ; ub_surface's modes
UB_BD8    equ 1                 ;   256 dots a line, 8 bits (G3 R3 B2)
UB_BD16   equ 2                 ;   256 dots a line, 16 bits (G5 R5 B5)
UB_BD8W   equ 3                 ;   512, 8 bits
UB_BD16W  equ 4                 ;   512, 16 bits
UB_BD8X   equ 5                 ;   1024, 8 bits
UB_BD16X  equ 6                 ;   1024, 16 bits
UB_HEADER equ 10                ; bytes before a bitmap: C_IMAGE_EXT's header and the encoding

UB_P_CMD  equ #FF40
UB_P_DATA equ #FF41
UB_P_RES  equ #FF42
UB_P_STAT equ #FF43
UB_P_LOCK equ #FF4A              ; whose turn it is: b7 now, else whose it was last
UB_P_ID   equ #FF5F
UB_P_VPAL equ #FF61              ; the V9990's
UB_P_VREG equ #FF63
UB_P_VSEL equ #FF64
UB_P_VSYS equ #FF67
UB_CHUNK  equ 960               ; read at a time (the card's result queue is 1K)

UB_KEY    equ 11                ; the key colour of the picture behind the desktop (slot 3; ub_keys has the others)
UB_BEHIND equ #0100000          ; card memory: that picture, 512 x 212 at 16 bits

DESKTOP   equ 2                 ; process numbers
SYSTEM    equ 3

;; ---------------------------------------------------------------- the card
;; the program's turn: waits for it (5 seconds or so: then the one that has it is gone, not busy)
ub_lock:
        ld de,1500
ubl_1:  ld bc,UB_P_LOCK
        di
        in a,(c)
        bit 7,a
        jr z,ubl_2
        ei
        push de
        rst #30
        pop de
        dec de
        ld a,d
        or e
        jr nz,ubl_1
        dec a                   ; (nobody's)
        ld bc,UB_P_LOCK
        di
ubl_2:  ld e,a
        ld a,(pid)
        ld d,a
        or #80
        out (c),a
        ei
        ld a,d
        cp e
        ret z
        xor a                   ; another program has had the card
        ld (ub_mine),a
        ret
ub_unlock:
        ld a,(pid)
        ld bc,UB_P_LOCK
        out (c),a
        ret

;; carry: it is there, and new enough. Results in the raw format from here on. It is the program's turn then (ub_lock)
ub_check:
        ld bc,UB_P_ID
        in a,(c)
        cp #55
        jr nz,ubc_no
        call ub_lock
        ld a,#0F
        call cmd
        xor a
        call op
ubc_1:  ld bc,UB_P_STAT         ; what a program before left unread
        in a,(c)
        and #40
        jr z,ubc_2
        ld bc,UB_P_RES
        in a,(c)
        jr ubc_1
ubc_2:  ld a,1
        call cmd
        call idle
        ld bc,UB_P_RES
        in a,(c)
        ld d,a
        in a,(c)
        ld e,a
        ld (ub_ver),de
        ld hl,UB_NEED-1
        or a
        sbc hl,de
        ret nc
        ld a,(pid)              ; slots in this process's name are of one before it, that ended without giving them back
        call ub_tidy_of
        scf
        ret
ubc_no: or a
        ret

;; A: the card's firmware engine (ENGINE): 1 the one made for SymbOS, which makes HDMI's rows as they are sent, in every
;; mode, and so keeps the overlays at 1280x720 60 Hz too; 0 the normal one. The CPC's reset brings that back. It changes
;; a few pictures later; nothing to wait for (ub_slot and ub_slot_as ask for 1 by themselves). A: the one it will be (0 for 1: the CPC's own screen is on HDMI)
ub_engine:
        push af
        ld a,#4E
        call cmd
        pop af
        call op
        call idle
        ld bc,UB_P_RES
        in e,(c)
        in a,(c)                ; (now; KB free in its place)
        in a,(c)
        ld a,e
        ret

cmd:    ld bc,UB_P_CMD          ; A: a command
        out (c),a
        ret
op:     ld bc,UB_P_DATA         ; A: an operand byte
        out (c),a
        ret
op16:   ld bc,UB_P_DATA         ; HL: an operand word
        out (c),l
        out (c),h
        ret
opblk:  ld bc,UB_P_DATA         ; E operand bytes from HL (more than about 4000 in all: call idle between)
ob_1:   ld a,(hl)
        out (c),a
        inc hl
        dec e
        jr nz,ob_1
        ret
;; until the card has done all of it: a short look first, then the other programs run meanwhile. Keeps HL, DE; not BC, A
idle:   ld bc,UB_P_STAT
        ld a,80
id_1:   push af
        in a,(c)
        rra
        jr nc,id_done
        pop af
        dec a
        jr nz,id_1
        push hl
        push de
        rst #30
        pop de
        pop hl
        jr idle
id_done:
        pop af
        ret

;; ---------------------------------------------------------------- the desktop
ub_desktop:
        ld hl,#8139             ; Device_ScreenMode -> E mode, D colours, IX x IY
        ld e,0
        rst #28
        ld (ub_width),ix
        ld (ub_height),iy
        ld a,d
        ld (ub_ncol),a
        cp 16
        ld a,1                  ; IMAGE_PACK's format: 1 for 16 colours, else 2
        jr z,ubd_1
        inc a
ubd_1:  ld (ub_fmt),a
        ld a,e                  ; modes 8-11 are the V9990's: else it is free for the program (HDMI, 32768 colours)
        sub 8
        cp 4
        ld a,1
        jr nc,ubd_2
        xor a
ubd_2:  ld (ub_free),a
        ld hl,ub_orgs           ; where SymbOS puts that desktop in the V9990's image
        ld a,e
        sub 8
        cp 4
        ld b,0
        jr nc,ubd_3
        inc b
        add a,a
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        ld (ub_orgx),a
        inc hl
        ld a,(hl)
        ld (ub_orgy),a
ubd_3:  ld a,b
        ld (ub_can32),a
        ret
ub_orgs: db 20,40, 4,0, 44,40, 0,0       ; 384 x 240, 512 x 212, 768 x 240, 1024 x 212

;; the desktop's colours -> PACK_COLOURS (it answers with messages: before the program's window opens)
ub_colours:
        ld a,(ub_ncol)
        cp 4
        jr nc,ubp_0
        ld a,4                  ; (a 2 colour desktop: SymbOS makes the 4 colours of a bitmap into its 2)
ubp_0:  ld (ub_n),a
        ld b,a
        ld e,0
        ld hl,ub_col
ubp_1:  push bc
        push de
        push hl
        ld a,48                 ; desktop service 3: a colour's definition
        ld (msg),a
        ld a,3
        ld (msg+1),a
        ld a,e
        ld (msg+2),a
        call ub_send
ubp_2:  ld a,(pid)
        ld ixl,a
        ld ixh,DESKTOP
        call ub_wait
        ld a,ixl
        rra
        jr nc,ubp_2
        ld a,(msg)
        cp 163
        jr nz,ubp_2
        pop hl
        ld a,(msg+3)            ; green, blue: 4 bits each -> G5 R5 B5
        and 15
        add a,a
        ld c,a
        ld a,(msg+4)
        and 15
        rrca
        rrca                    ; r x 64: its low two bits here (bits 6-7), the others in the high byte
        ld b,a
        and #C0
        or c
        ld (hl),a
        inc hl
        ld a,b
        and 3
        ld c,a
        ld a,(msg+3)
        and #F0
        srl a                   ; g x 8
        or c
        ld (hl),a
        inc hl
        pop de
        pop bc
        inc e
        djnz ubp_1
ub_again:
        ld a,#68                ; PACK_COLOURS n colours
        call cmd
        ld hl,ub_n
        ld a,(hl)
        add a,a
        inc a
        ld e,a
        jp opblk

;; HL: UB_HEADER bytes and a bitmap's room after them; DE its width (up to 252, a multiple of 8), B its height.
;; Makes the header, for a C_IMAGE_EXT control whose parameter is HL. The bitmap: width x height / 2 bytes at the most
ub_bitmap:
        ld (ub_hdr),hl
        ld a,(ub_ncol)
        cp 16
        ld a,e
        ld c,5                  ; the encoding: 16 colours
        jr z,ubb_1
        ld c,0
        srl a
ubb_1:  srl a
        ld (hl),a               ; bytes a line
        inc hl
        ld (hl),e
        inc hl
        ld (hl),b
        inc hl
        push bc
        push af
        ld de,(ub_hdr)
        ld a,b
        ex de,hl
        ld bc,UB_HEADER
        add hl,bc
        ex de,hl
        ld (hl),e               ; the bitmap
        inc hl
        ld (hl),d
        inc hl
        dec de
        ld (hl),e               ; the encoding, just before it
        inc hl
        ld (hl),d
        inc hl
        pop af
        pop bc
        push hl
        push de
        ld e,a                  ; its size
        ld d,0
        ld hl,0
ubb_2:  add hl,de
        djnz ubb_2
        ex de,hl
        pop hl
        ld (hl),c
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        ret

;; A: UB_BD8.. all drawing goes into card memory; UB_OFF: to the V9990. (DRAW_RESET does that too)
ub_surface:
        ld (ub_mode),a
        ld a,#67
        call cmd
        ld hl,(ub_pagead)
        call op16
        ld a,(ub_pagead+2)
        call op
        ld a,(ub_mode)
        jp op

;; HL: a header (ub_bitmap): the drawing's top left part of that size into its bitmap
ub_picture:
        ld (ub_hdr),hl
        ld a,#69                ; IMAGE_PACK x y w h address format dither
        call cmd
        ld hl,0
        call op16
        call op16
        ld ix,(ub_hdr)
        ld l,(ix+1)
        call op16
        ld l,(ix+2)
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
        ld hl,(ub_hdr)

;; HL: a header: the packed picture (UB_PACKED) into its bitmap, by SymbOS's fast copy from a port
ub_fetch:
        ld (ub_hdr),hl
        push hl
        pop ix
        ld e,(ix+3)
        ld d,(ix+4)
        ld c,(ix+7)
        ld b,(ix+8)
        ld hl,UB_PACKED and #FFFF
ubf_1:  ld a,b                  ; BC left, DE where to, HL the card's address
        or c
        ret z
        push bc
        push hl
        ld hl,UB_CHUNK
        or a
        sbc hl,bc
        jr nc,ubf_2             ; the last piece
        ld bc,UB_CHUNK
ubf_2:  pop hl
        ld (ub_len),bc
        ld a,#81                ; MEM_READ address count
        call cmd
        call op16
        ld a,UB_PACKED/65536
        call op
        push hl
        ld hl,(ub_len)
        call op16
        call idle
        push de
        ld hl,(ub_len)
        ld a,(app_bank)
        add a,a
        add a,a
        add a,a
        add a,a
        or h
        ld h,a
        push hl
        pop iy                  ; the bank x 4096 + the length
        ld ix,UB_P_RES
        rst #20                 ; Device_IO_MultiIn (SymbOS for the CPC)
        dw #8157
        pop hl
        ld bc,(ub_len)
        add hl,bc
        ex de,hl
        pop hl
        add hl,bc
        ex (sp),hl              ; what is left
        or a
        sbc hl,bc
        ld b,h
        ld c,l
        pop hl
        jr ubf_1

;; ---------------------------------------------------------------- the drawing over the window, in all its colours
;; a slot of the card's for the program's window (ub_can32: 0 when the desktop is not the V9990's, or none is free)
ub_slot:
        ld a,UB_BD16
        ld e,2
        call ub_slot_as
        ret c
        ld a,(ub_can32)
        or a
        ret z
        jp ubs_no
;; the same for drawings of ub_surface's mode A, E of them (2: ub_show changes between them; 1: it is drawn in as it is
;; shown). Carry: there is one; else there was no room, and the program has none
;; (No room: the slots of programs that are gone, ended by the Task Manager say, are given back, and it is tried again)
ub_slot_as:
        push af
        push de
        call ubs_ask
        pop de
        pop bc
        ret c
        ld a,(ub_can32)
        or a
        ret z
        push bc
        push de
        call ub_tidy
        pop de
        pop bc
        or a
        ret z
        ld a,b
ubs_ask:
        ld d,a
        ld a,(ub_can32)
        or a
        ret z
        ld a,#6E                ; OVERLAY_OPEN mode drawings -> slot, address, address
        call cmd
        ld a,d
        call op
        ld a,e
        call op
        call idle
        ld hl,ub_slotno
        ld bc,UB_P_RES
        ld e,7
ubs_1:  in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,ubs_1
        ld a,(ub_slotno)
        cp 8
        ret nc
        ld hl,ub_flip+2         ; the second's address -> what makes the one the other
        ld a,(hl)
        dec hl
        or (hl)
        dec hl
        or (hl)
        jr z,ubs_3              ; (one only)
        ld de,ub_pagead
        ld b,3
ubs_2:  ld a,(de)
        xor (hl)
        ld (hl),a
        inc de
        inc hl
        djnz ubs_2
ubs_3:  ld a,1                  ; the card's engine for SymbOS (there already: nothing happens): twice the windows in full detail
        call ub_engine
        xor a                   ; (nothing drawn in it yet)
        ld (ub_shown+2),a
        ld a,64
        ld (ub_top),a
        ld a,(ub_slotno)
        ld hl,ub_keys
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        ld (ub_keycol),a
        scf
        ret
;; HL: dots across -> A: the 16 bit mode with lines that long
ub_fit: dec hl
        ld a,h
        ld h,UB_BD16
        or a
        jr z,ubt_1
        ld h,UB_BD16W
        dec a
        jr z,ubt_1
        ld h,UB_BD16X
ubt_1:  ld a,h
        ret
;; a message has come (msg): if it says that the window has the focus now, its overlay goes in front of the others,
;; from the next ub_follow on (it matters between two with the same key colour). Keeps all registers but AF
ub_focus:
        ld a,(msg)
        cp 164
        ret nz
        ld a,(msg+2)
        dec a
        ret nz
        ld a,64
        ld (ub_top),a
        ret
ubs_no: ld hl,UB_SURF and #FFFF ; (as without)
        ld (ub_pagead),hl
        ld a,UB_SURF/65536
        ld (ub_pagead+2),a
        xor a
        ld (ub_can32),a
        ret
;; whose each slot is -> ub_owns: a process, 0 a program without a number (BASIC's), 255 nobody's. Coprocessor 2.12
ub_owners:
        ld a,#6F                ; OVERLAY_OWNERS
        call cmd
        call idle
        ld hl,ub_owns
        ld bc,UB_P_RES
        ld e,8
ubw_o:  in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,ubw_o
        ret
;; the slots of programs that are no more are given back -> A how many. In the program's turn (ub_lock); it waits for
;; nothing: SymbOS says at once that there is no such process to send a message 240 to
ub_tidy:
        ld a,-2                 ; (A: that one's too, though there is such a process now)
ub_tidy_of:
        ld (ub_gone),a
        ld hl,(ub_ver)
        ld de,#020C
        or a
        sbc hl,de
        ld a,0
        ret c
        call ub_owners
        ld a,(msg)
        push af
        ld a,240
        ld (msg),a
        ld bc,0                 ; B: how many, C: the slot
utd_1:  ld hl,ub_owns
        ld a,l
        add a,c
        ld l,a
        jr nc,utd_2
        inc h
utd_2:  ld a,(hl)
        or a
        jr z,utd_3
        cp 255
        jr z,utd_3
        ld hl,ub_gone
        cp (hl)
        jr z,utd_4
        ld hl,pid
        cp (hl)
        jr z,utd_3
        ld ixh,a
        ld a,(hl)
        ld ixl,a
        ld iy,msg
        push bc
        rst #10
        pop bc
        ld a,ixl
        cp 2
        jr nz,utd_3
utd_4:  inc b
        push bc
        ld a,#6C                ; OVERLAY_FREE
        call cmd
        pop bc
        ld a,c
        push bc
        call op
        pop bc
utd_3:  inc c
        ld a,c
        cp 8
        jr nz,utd_1
        pop af
        ld (msg),a
        ld a,b
        ret
;; and given back
ub_free_slot:
        ld a,(ub_can32)
        or a
        ret z
        ld a,(ub_slotno)
        cp 8
        ret nc                  ; (it has none. 255 would be everyone's)
        ld a,#6C                ; OVERLAY_FREE
        call cmd
        ld a,(ub_slotno)
        jp op
;; HL: the overlay's place in the window's contents and its flags (9 bytes, above)
ub_overlay:
        ld de,ub_ovl
        ld bc,9
        ldir
        ret
;; the page just drawn is shown (where the last ub_follow said), and the other is ub_surface's from now on
ub_show:
        ld hl,(ub_pagead)
        ld (ub_shown),hl
        ld a,(ub_pagead+2)
        ld (ub_shown+2),a
        ld de,ub_flip
        ld hl,ub_pagead
        ld b,3
ubh_1:  ld a,(de)
        xor (hl)
        ld (hl),a
        inc de
        inc hl
        djnz ubh_1
        ld a,(ub_mode)          ; OVERLAY's flags: b1 16 bits, b2 512 dots, b5 1024
        ld hl,ub_modefl-1
        ld e,a
        ld d,0
        add hl,de
        ld b,(hl)
        ld a,(ub_ovl+8)
        or b
        or 16                   ; b4: a place in the image: it scrolls with a virtual desktop
        ld (ub_flags),a
        or 8                    ; b3: not before it is on screen
        jr ub_put
;; HL: the window's record: OVERLAY sent if the window has moved, off while it is not on the desktop
ub_follow:
        push hl
        pop ix
        ld a,(ix+0)
        and 127
        cp 1
        ld l,(ix+4)             ; its contents' left and top: the frame, a title line, a menu line
        ld h,(ix+5)
        ld e,(ix+6)
        ld d,(ix+7)
        jr z,ubv_5
        cp 2
        ld hl,-1                ; (maximised: from the desktop's corner, without a frame)
        ld d,h
        ld e,l
        jr z,ubv_5
        ld hl,#7000             ; (off the desktop)
        ld d,h
        ld e,l
        jr ubv_1
ubv_5:  push de
        inc hl
        ld de,(ub_ovl)
        add hl,de
        ex (sp),hl
        inc hl
        ld de,(ub_ovl+2)
        add hl,de
        ld de,9
        bit 4,(ix+1)
        jr z,ubv_2
        add hl,de
ubv_2:  bit 5,(ix+1)
        jr z,ubv_3
        add hl,de
ubv_3:  ld e,(ix+40)            ; (and a tool bar)
        add hl,de
        ld de,(ub_orgy)
        add hl,de
        ex (sp),hl
        ld de,(ub_orgx)
        add hl,de
        pop de
ubv_1:  ld bc,(ub_ovx)          ; HL x, DE y: as they were?
        ld a,l
        cp c
        jr nz,ubv_4
        ld a,h
        cp b
        jr nz,ubv_4
        ld bc,(ub_ovy)
        ld a,e
        cp c
        jr nz,ubv_4
        ld a,d
        cp b
        jr nz,ubv_4
        ld a,(ub_top)
        or a
        ret z
ubv_4:  ld (ub_ovx),hl
        ld (ub_ovy),de
        ld a,(ub_flags)
ub_put: ld d,a                  ; OVERLAY slot key flags x y w h address
        ld a,(ub_shown+2)
        or a
        ret z                   ; (nothing drawn yet)
        ld a,#6A
        call cmd
        ld a,(ub_slotno)
        call op
        ld a,(ub_keycol)
        call op
        ld a,(ub_top)           ; b6: in front of the other slots
        or d
        call op
        xor a
        ld (ub_top),a
        ld hl,(ub_ovx)
        call op16
        ld hl,(ub_ovy)
        call op16
        ld hl,ub_ovl+4
        ld e,4
        call opblk
        ld hl,ub_shown
        ld e,3
        jp opblk

;; ---------------------------------------------------------------- HDMI, when the desktop is the CPC's screen (ub_free)
;; the V9990 on: 256 x 212 at 16 bits a dot, black; the card's drawing on it (DRAW_RESET: UB_OFF)
ub_hdmi16:
        ld bc,UB_P_VSYS
        ld a,2
        out (c),a
        xor a
        out (c),a
        ld hl,ub_vregs
        call ub_vout
        ld bc,UB_P_VPAL
        xor a
        out (c),a
        out (c),a
        out (c),a
        ld a,#AE                ; DRAW_RESET
        call cmd
        ld a,#03                ; SET_VIEWPORT
        call cmd
        ld hl,ub_vport
        ld e,8
        call opblk
        ld a,#52                ; GFX_CLS
        call cmd
        ld hl,0
        jp op16
;; and its picture off again (nothing done when it is the desktop)
ub_hdmi_off:
        ld a,(ub_free)
        or a
        ret z
        ld hl,ub_voff
ub_vout:
        ld a,(hl)
        inc a
        ret z
        dec a
        ld bc,UB_P_VSEL
        out (c),a
        inc hl
        ld a,(hl)
        ld bc,UB_P_VREG
        out (c),a
        inc hl
        jr ub_vout
ub_vregs: db 6,#83, 7,0, 8,#C2, 9,0, 13,0, 15,0, 16,0, 14,0, #FF
ub_voff:  db 8,#02, #FF
ub_vport: dw 0,0,256,212

;; ---------------------------------------------------------------- SymbOS
;; control B of our window drawn again, whether the window has the focus or not
ub_redraw:
        ld a,47
        ld (msg),a
        ld a,b
        ld (msg+2),a
ub_send_win:                    ; msg, about our window, to the desktop
        ld a,(winid)
        ld (msg+1),a
ub_send:                        ; msg to the desktop
        ld a,(pid)
        ld ixl,a
        ld ixh,DESKTOP
        ld iy,msg
        rst #10
        ld a,ixl
        or a
        ret nz
        rst #30                 ; its queue is full: later
        jr ub_send

;; HL: the window's record: moved a dot or two, if need be, so that its contents start on a whole byte of the CPC's screen.
;; SymbOS then copies a bitmap 5 times as quickly. For windows with moving bitmaps, before each ub_redraw
ub_align:
        push hl
        pop ix
        ld a,(ix+0)
        and 127
        dec a
        ret nz                  ; (closed, minimised, maximised)
        ld l,(ix+4)
        ld h,(ix+5)
        inc hl
        ld a,l
        and 3
        ret z
        inc hl                  ; the nearest one, not off the screen
        inc hl
        ld a,l
        and #FC
        ld l,a
        or h
        jr nz,uba_1
        ld l,4
uba_1:  dec hl
        ld (msg+2),hl
        ld l,(ix+6)
        ld h,(ix+7)
        ld (msg+4),hl
        ld a,44                 ; Window_Set_Position
        ld (msg),a
        jr ub_send_win

;; the window at HL (its number -> winid): carry, or none was free. DE: its control group
ub_open:
        push hl
        inc hl
        inc hl
        inc hl
        ld a,(pid)
        ld (hl),a
        inc de
        ld (de),a
        pop hl
        ld (msg+2),hl
        ld a,32
        ld (msg),a
        ld a,(app_bank)
        ld (msg+1),a
        call ub_send
ubo_1:  ld a,(pid)
        ld ixl,a
        ld ixh,DESKTOP
        call ub_wait
        ld a,(msg)
        cp 160
        ret z                   ; (no carry)
        cp 161
        jr nz,ubo_1
        ld a,(msg+4)
        ld (winid),a
        scf
        ret

;; HL -> three lines (address, 6): an info box with OK
ub_infobox:
        ld e,1                  ; one button, SymbOS's own title for a warning
        call ub_box
        ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ret
;; the same as information, the program going on meanwhile
ub_about:
        ld e,1+16               ; (one button; "Info")
ub_box:
        ld (msg+1),hl
        ld a,29
        ld (msg),a
        ld a,(app_bank)
        ld (msg+3),a
        ld a,e
        ld (msg+4),a
ub_system:                      ; msg to the system manager
        ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        ld iy,msg
        rst #10
        ld a,ixl
        or a
        ret nz
        rst #30                 ; (its queue is full: later)
        jr ub_system

;; a message for the program (IXL its process, IXH from which one, -1: any) -> msg, IX as RST #18's. It looks 50 times a
;; second. (RST #08 sleeps until there is one, but one that comes just as the program goes to sleep does not wake it)
ub_wait:
        ld (ub_from),ix
ubw_1:  ld ix,(ub_from)
        ld iy,msg
        rst #18
        ld a,ixl
        rra
        ret c
        rst #30
        jr ubw_1

;; the program ends (app_id: its number, in the header)
ub_quit:
        ld a,17
        ld (msg),a
        ld a,(app_id)
        ld (msg+1),a
        call ub_system
ubq_1:  rst #30
        jr ubq_1

ub_width:  dw 0
ub_height: dw 0
ub_ncol:   db 0                 ; 2, 4 or 16
ub_fmt:    db 0
ub_ver:    dw 0                 ; the coprocessor's version (#020C: 2.12)
ub_gone:   db 0
ub_owns:   defs 8,0             ; whose each slot is (ub_owners)
ub_free:   db 0                 ; 1: the V9990 is not the desktop's
ub_can32:  db 0                 ; 1: the desktop is the card's V9990's: ub_slot, ub_overlay, ub_show, ub_follow work
ub_orgx:   dw 0
ub_orgy:   dw 0
ub_mine:   db 0                 ; 0: the card's drawing settings are another program's
ub_slotno: db 0
ub_pagead:   dw UB_SURF and #FFFF ; (after ub_slotno: OVERLAY_OPEN's results)
           db UB_SURF/65536
ub_flip:   db 0,0,1            ; (after ub_pagead: OVERLAY_OPEN's second address) ub_show: ub_pagead xor this is the other page
ub_top:    db 64                ; 64: OVERLAY is to put the slot in front
ub_modefl: db 0,2,4,6,32,34      ; ub_surface's modes as OVERLAY's flags
ub_mode:   db 0
ub_shown:  dw 0
           db 0
ub_flags:  db 0
ub_keycol:    db UB_KEY
ub_keys:   db 14,10,9,UB_KEY     ; the slots' key colours: light red, light green, dark green, the desktop's (3)
           db 14,10,9,14        ; (windows with the same one: the one in front, ub_focus, has it)
ub_ovl:    dw 0,0,0,0
           db 0
ub_ovx:    dw #7000             ; (nowhere yet)
ub_ovy:    dw #7000
ub_dither: db 64
ub_hdr:    dw 0
ub_len:    dw 0
ub_from:   dw 0
ub_n:      db 0                 ; (ub_col after it)
ub_col:    defs 32,0
