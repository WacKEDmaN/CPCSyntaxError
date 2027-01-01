;; ubpic.inc - pictures (JPEG, PNG, GIF, BMP) for SymbOS programs: the file goes to the card as it is, the card decodes it
;; (PICTURE_*, coprocessor 2.11) and draws any part of it at any size. Include it beside ubsym.inc (which it needs), with
;; UB_NEED #020B or later. ubview.asm and ubdesk.asm use it.
;;
;;      ld hl,path:call pic_load        ; the file is opened, the card told. Carry: it cannot (pic_why: 0 no file, else it says)
;; and again and again, until pst+1 (its low 6 bits) is 3 or more:
;;      call pic_feed                   ; a piece of the file, if the card has room; pst is how it stands. Carry: something was sent
;; and to draw it: fill in pdraw, then
;;      call pic_draw                   ; done when b7 of pst+1 is 0 (pic_look asks)
;;      call pic_close                  ; the file; the card keeps the picture until another program shows a film or a picture
;;
;; pnum: the card's number for it. 0: none, or it is gone (another program has had the memory): pic_load again.
;; The program gives: file (as ubfilm.asm's: a file function A with HL, BC, IX and IY from fx and fy; handle), bufat (the
;; address of PIC_BUF bytes) and pic_msg, 14 bytes and 2 more in the transfer area, which may be msg itself.
PIC_BUF equ 8192

pic_load:
        push hl
        call pic_close
        xor a
        ld (pnum),a
        ld (pic_eof),a
        ld (pic_why),a
        pop hl
        ld a,18                 ; File_Open
        call file
        ret c
        ld (handle),a
        ld hl,0                 ; how long it is (File_Pointer: to its end, and back)
        ld (fx),hl
        ld (fy),hl
        ld bc,2
        ld a,22
        call file
        jr c,pic_no
        ld hl,(msg+10)
        ld (pic_size),hl
        ld hl,(msg+12)
        ld (pic_size+2),hl
        ld bc,0
        ld a,22
        call file
        jr c,pic_no
        call ub_lock
        ld a,#75                ; PICTURE_OPEN size
        call cmd
        ld hl,(pic_size)
        call op16
        ld a,(pic_size+2)
        call op
        call card
        ld bc,UB_P_RES
        in a,(c)
        ld (pnum),a
        call ub_unlock
        ld a,(pnum)
        or a
        ret nz                  ; (no carry)
pic_no: call pic_close
        scf
        ret
pic_close:                      ; the file
        ld a,(handle)
        cp 255
        ret z
        ld a,19
        call file
        ld a,255
        ld (handle),a
        ret

;; how it stands -> pst (20 bytes, PICTURE_STATUS). Zero flag: it is still ours; else pnum is 0 now
pic_look:
        call ub_lock
        ld a,#79
        call cmd
        call card
        ld hl,pst
        ld bc,UB_P_RES
        ld e,20
pl_r:   in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,pl_r
        call ub_unlock
        ld a,(pnum)
        or a
        jr z,pl_no
        ld hl,pst
        cp (hl)
        ret z
        xor a                   ; another program's, or a film: ours is gone
        ld (pnum),a
        call pic_close
pl_no:  or 1
        ret

;; a piece of the file to the card. Carry: something was sent
pic_feed:
        call pic_look
        ret nz                  ; (OR's: no carry)
        ld a,(pst+1)            ; no more is wanted: all there, or it cannot. (5, a moving one: to its end)
        and 63
        cp 5
        jr z,pf_1
        cp 3
        jr c,pf_1
        ld (pic_eof),a
        call pic_close
        or a
        ret
pf_1:   ld a,(pic_eof)
        or a
        ret nz
        ld hl,(pic_size)        ; what is left of it, 8192 at the most
        ld a,(pic_size+2)
        ld e,a
        ld bc,PIC_BUF
        or a
        jr nz,pf_2
        push hl
        sbc hl,bc
        pop hl
        jr nc,pf_2
        ld b,h
        ld c,l
pf_2:   ld h,b                  ; room for it? (256 bytes at a time)
        ld l,0
        ld a,c
        or a
        jr z,pf_3
        inc h
pf_3:   ld a,(pst+3)
        or a
        jr nz,pf_4
        ld a,(pst+2)
        cp h
        ccf
        ret nc
pf_4:   ld a,b
        or c
        jr z,pf_end
        ld a,20                 ; File_Input
        ld hl,(bufat)
        ld e,0
        call file
        jr c,pf_end             ; (the disc's fault: what there is)
        ld hl,(msg+4)
        ld a,h
        or l
        jr z,pf_end
        push hl
        ex de,hl
        ld hl,(pic_size)
        or a
        sbc hl,de
        ld (pic_size),hl
        jr nc,pf_5
        ld hl,pic_size+2
        dec (hl)
pf_5:   call ub_lock
        pop hl
        ld de,(bufat)
pf_6:   ld a,h                  ; 2048 at a time (the card's queue has 4096)
        or l
        jr z,pf_8
        push hl
        ld bc,2048
        or a
        sbc hl,bc
        jr nc,pf_7
        pop bc
        push bc
        ld hl,0
pf_7:   ex (sp),hl              ; BC now, on the stack the rest
        push de
        push bc
        call card
        ld a,#76                ; PICTURE_DATA count
        call cmd
        pop hl
        push hl
        call op16
        pop de
        pop hl
        call bytes
        ex de,hl
        pop hl
        jr pf_6
pf_8:   call card
        call ub_unlock
        ld hl,(pic_size)
        ld a,(pic_size+2)
        or h
        or l
        scf
        ret nz
pf_end: ld a,1
        ld (pic_eof),a
        call pic_close
        ld a,3                  ; all sent
        call pic_ctrl
        scf
        ret
pic_ctrl:                       ; PICTURE_CTRL A
        push af
        call ub_lock
        ld a,#78
        call cmd
        pop af
        call op
        xor a
        call op
        call op
        call op
        jp ub_unlock

;; pdraw as PICTURE_DRAW (the program's turn: ub_lock)
pic_draw:
        ld a,#77
        call cmd
        ld hl,pdraw
        ld e,26
        jp opblk

;; until the card has done what it was sent. It may be at a picture (a millisecond or two): the CPC looks that long before it lets go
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

;; how much higher than wide the desktop's dots are, x 256 -> BC (after ub_desktop)
ub_aspect:
        ld a,(ub_can32)
        or a
        jr z,ua_cpc
        ld a,(ub_orgx)          ; (by where SymbOS puts it: a virtual desktop's width says nothing)
        ld bc,256
        cp 20
        ret z                   ; 384 x 240
        ld bc,464
        cp 4
        ret z                   ; 512 x 212
        ld bc,546
        cp 44
        ret z                   ; 768 x 240
        ld bc,728               ; 1024 x 212
        ret
ua_cpc: ld bc,256
        ld a,(ub_ncol)
        cp 2
        ret nz
        ld bc,512
        ret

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
;; DE x BC / 256 -> HL; DE x BC / 1024 -> HL
mul256: call mul
        ld l,h
        ld h,e
        ret
mul1024: call mul
        ld l,h
        ld h,e
        ld e,d
        srl e
        rr h
        rr l
        srl e
        rr h
        rr l
        ret

pnum:   db 0
pst:    defs 20,0
pic_eof: db 0
pic_why: db 0
pic_size: dw 0,0
;; PICTURE_DRAW's: mode, address, w h | x y w h in the drawing | x y w h of the picture | the colour round it
pdraw:  db UB_BD16
pd_at:  dw 0
        db 0
pd_w:   dw 0,0
pd_to:  dw 0,0,0,0
pd_from: dw 0,0,0,0
        dw 0
