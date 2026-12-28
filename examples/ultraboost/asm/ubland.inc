;; ubland.inc - a world too large for the card, read from an M4 board's memory card as the eye moves:
;; the ground in tiles (the card's WT_ commands) and the scenery in blocks (WS_). It knows no game;
;; include it after ub.inc. The file is tools/make_flightland.py's (write() there says what is in it).
;;
;;   land_open   HL -> the file's name, ending 0 -> carry: it is open; else A = 1 no M4, 2 no such file
;;   land_chunk  a chunk of the file unpacked into card memory (A = the list, HL = which, C:DE = where)
;;   land_done   before the program's own questions to the card in a frame (land_ask does it too)
;;   land_ask    once a frame, when the card has nothing to do: what is needed next
;;   land_step   once a frame, after the drawing is sent: a part of it read (2K at most)
;;   land_fill   everything needed now, at once (it calls (land_tick) after each part)
;;   land_close
;;
;; A chunk is packed (deflate). It goes as it is to &100000 on the card, which unpacks it.

C_W_ORIGIN  equ &E0
C_WT_DEF    equ &88
C_WT_TILE   equ &89
C_WT_EYE    equ &8A
C_WT_DRAW   equ &8B
C_WT_NEED   equ &8C
C_WT_HEIGHT equ &8D
C_WS_DEF    equ &8E
C_WS_NEED   equ &8F
C_WS_PUT    equ &94
C_WS_DRAW   equ &95
C_WS_HIT    equ &96
C_WT_PALETTE equ &97
C_INFLATE   equ &85

LAND_BLOCKS equ 7                       ; the lists after the levels': the blocks', the game's own
LAND_BOOT   equ 8

M4_DATA     equ &FE00
M4_ACK      equ &FC00
M4_REPLY    equ &E800                   ; (in the M4's ROM; its data from + 3)
M4C_OPEN     equ &4301
M4C_READ     equ &4302
M4C_CLOSE    equ &4304
M4C_SEEK     equ &4305

;; m4_cmd: HL -> a packet (the bytes after the first: how many; the command, 2; its data) sent
m4_cmd: ld a,(hl)
        inc a
        ld bc,M4_DATA
m4c1:   inc b
        outi
        dec a
        jr nz,m4c1
        ld b,M4_ACK/256
        out (c),c
        ret
;; m4_in, m4_out: the M4's ROM in, and what was there before back
m4_in:  ld a,(m4_rom)
        ld c,a
        call KL_ROM_SELECT
        ld (m4_was),bc
        ret
m4_out: push bc
        ld bc,(m4_was)
        call KL_ROM_DESELECT
        pop bc
        ret
;; m4_find: the ROM whose name is "M4 BOARD" -> carry
m4_find:
        ld a,31
mf1:    ld (m4_rom),a
        call m4_in
        ld hl,(&C004)                   ; its table of names
        ld a,h
        cp &C0
        jr c,mf_n
        ld de,mf_name
        ld b,6
mf2:    ld a,(de)
        cp (hl)
        jr nz,mf_n
        inc hl
        inc de
        djnz mf2
        call m4_out
        scf
        ret
mf_n:   call m4_out
        ld a,(m4_rom)
        dec a
        jp p,mf1
        or a
        ret
mf_name: db "M4 BOA"

land_open:
        ld (lo_name),hl
        xor a
        ld (ld_st),a
        call m4_find
        ld a,1
        ret nc
        ld hl,(lo_name)                 ; the packet: 2 + 1 + the name and its 0
        ld de,lo_text
        ld b,3
lo1:    ld a,(hl)
        ld (de),a
        inc hl
        inc de
        inc b
        or a
        jr nz,lo1
        ld a,b
        ld (lo_pack),a
        ld hl,lo_pack
        call m4_cmd
        call m4_in
        ld a,(M4_REPLY+3)
        ld hl,M4_REPLY+4
        ld h,(hl)
        call m4_out
        ld (m4_fd),a
        ld (m4_fd2),a
        ld (m4_fd3),a
        ld a,h
        or a
        jr nz,lo_no
        ld hl,0                         ; the lists' places
        ld d,h
        ld e,h
        call m4_seek
        ld bc,256
        call m4_read
        call m4_in
        ld hl,M4_REPLY+4
        ld de,land_head
        ld bc,128
        ldir
        call m4_out
        ld hl,land_head
        ld de,lo_mark
        ld b,8
lo2:    ld a,(de)
        cp (hl)
        jr nz,lo_no
        inc hl
        inc de
        djnz lo2
        scf
        ret
lo_no:  ld a,2
        or a
        ret
lo_mark: db "UBWORLD1"
land_close:
        ld hl,m4_pclose
        jp m4_cmd

;; m4_seek: to DEHL in the file. m4_read: BC bytes (2048 at most), at M4_REPLY + 4
m4_seek:
        ld (m4_pseek+4),hl
        ld (m4_pseek+6),de
        ld hl,m4_pseek
        jp m4_cmd
m4_read:
        ld (m4_pread+4),bc
        ld hl,m4_pread
        jp m4_cmd

;; land_find: list A, chunk HL -> (ld_at) its place, (ld_len) its length; Z: there is none (all 0)
land_find:
        push hl
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,land_head+8
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                          ; HL:DE its place; + 8 x the chunk
        pop bc
        push hl
        ld h,b
        ld l,c
        xor a
        add hl,hl
        rla
        add hl,hl
        rla
        add hl,hl
        rla
        add hl,de
        adc a,0
        ld c,a
        ex (sp),hl
        ld b,0
        add hl,bc
        ex de,hl
        pop hl
        call m4_seek
        ld bc,8
        call m4_read
        call m4_in
        ld hl,M4_REPLY+4
        ld de,ld_at
        ld bc,6
        ldir
        call m4_out
        ld hl,(ld_len)
        ld a,h
        or l
        ret z
        ld hl,(ld_at)
        ld de,(ld_at+2)
        call m4_seek
        ld hl,0
        ld (ld_done),hl
        or 1
        ret
;; land_part: the next 2K of it to the card -> Z: that was the last
land_part:
        ld hl,(ld_len)
        ld de,(ld_done)
        or a
        sbc hl,de
        ld a,h
        cp 8
        jr c,lp1
        ld hl,2048
lp1:    ld b,h
        ld c,l
        push bc
        call m4_read
        pop de                          ; DE: how many
        ld a,UL_WRITE
        call cmd
        ld hl,(ld_done)
        call op16                       ; to &100000 + what is there
        ld a,&10
        call op
        ex de,hl
        call op16
        ex de,hl
        add hl,de
        ld (ld_done),hl
        push de
        call m4_in
        pop de
        ld hl,M4_REPLY+4
        ld a,e                          ; its odd bytes, then 16 at a time (6 us each)
        and 15
        jr z,lp3
        ld bc,P_DATA
lp2:    inc b
        outi
        dec a
        jr nz,lp2
lp3:    ld a,e
        and &F0
        ld e,a
        ld c,P_DATA and 255
        ld b,P_DATA/256
lp4:    ld a,d
        or e
        jr z,lp5
        repeat 16
        inc b
        outi
        rend
        ld a,e
        sub 16
        ld e,a
        jr nc,lp4
        dec d
        jr lp4
lp5:    call m4_out
        ld hl,(ld_done)
        ld de,(ld_len)
        or a
        sbc hl,de
        ret
UL_WRITE equ &80
;; land_unpack: it is all there: unpacked to C:DE (the card answers 3 bytes: land_len reads them)
land_unpack:
        push bc
        ld a,C_INFLATE
        call cmd
        ld hl,0
        call op16
        ld a,&10
        call op
        ld hl,(ld_len)
        call op16
        xor a
        call op
        ex de,hl
        call op16
        pop bc
        ld a,c
        jp op
land_len:
        call res8
        ld l,a
        call res8
        ld h,a
        call res8
        ret

land_chunk:
        push bc
        push de
        call land_find
        jr z,lc2
lc1:    call land_part
        jr nz,lc1
        pop de
        pop bc
        call land_unpack
        jp land_len
lc2:    pop de
        pop bc
        ret

;; land_done: the last part's answer (its length) taken from the card. First of all, in a picture where the
;; program asks the card things itself: else it would get this answer for its own
land_done:
        ld a,(ld_st)
        cp 3
        ret nz
        call land_len
        xor a
        ld (ld_st),a
        ret
;; land_ask: -> NZ: something is being brought. The card must be idle (it answers at once)
land_ask:
        call land_done
        ld a,(ld_st)
        or a
        ret nz
        ld a,C_WT_NEED
        call cmd
        call res8
        ld (ld_list),a
        ld e,a
        ld bc,P_RES
        in l,(c)
        in h,(c)
        ld (ld_x),hl
        in a,(c)
        ld d,a
        in a,(c)
        ld h,a
        ld l,d
        ld (ld_y),hl
        ld a,e
        cp 255
        jr z,la_ws
        add a,a                         ; y x the level's width + x
        add a,a
        add a,a
        ld e,a
        ld d,0
        push hl
        ld hl,land_head+8+4
        add hl,de
        ld b,(hl)
        pop de
        ld hl,(ld_x)
la1:    add hl,de
        djnz la1
        jr la2
la_ws:  ld a,C_WS_NEED
        call cmd
        call res8
        ld l,a
        ld bc,P_RES
        in h,(c)
        ld a,h
        and l
        inc a
        ret z                           ; nothing at all
        ld a,LAND_BLOCKS
        ld (ld_list),a
la2:    ld (ld_n),hl
        ld a,1
        ld (ld_st),a
        or a
        ret
;; land_step: 1: find it, and its first part; 2: the next; the last: unpacked and filed
land_step:
        ld a,(ld_st)
        cp 2
        jr z,ls_p
        cp 1
        ret nz
        ld a,(ld_list)
        ld hl,(ld_n)
        call land_find
        jr z,ls_sea
        ld a,2
        ld (ld_st),a
ls_p:   call land_part
        ret nz
        ld c,&11
        ld de,0
        call land_unpack
        ld a,3
        ld (ld_st),a
        ld a,(ld_list)
        cp LAND_BLOCKS
        jr nz,ls_t
        ld a,C_WS_PUT
        call cmd
        ld hl,(ld_n)
        call op16
        jr ls_at
ls_sea: xor a
        ld (ld_st),a
        ld a,(ld_list)
        cp LAND_BLOCKS
        ret z
        or &80
ls_t:   push af
        ld a,C_WT_TILE
        call cmd
        pop af
        call op
        ld hl,(ld_x)
        call op16
        ld hl,(ld_y)
        call op16
ls_at:  ld hl,0
        call op16
        ld a,&11
        jp op

land_fill:
        call idle
        call land_ask
        ret z
        call land_step
        ld hl,(land_tick)
        ld a,h
        or l
        ld de,land_fill
        push de
        ret z
        jp (hl)
land_tick: dw 0

lo_name: dw 0
ld_st:  db 0
ld_list: db 0
ld_n:   dw 0
ld_x:   dw 0
ld_y:   dw 0
ld_at:  ds 4
ld_len: dw 0
ld_done: dw 0
m4_rom: db 0
m4_was: dw 0
lo_pack: db 0
        dw M4C_OPEN
        db 1+128                        ; to read, the reply as FatFs gives it
lo_text: ds 40
m4_pseek: db 7
        dw M4C_SEEK
m4_fd:  db 0
        ds 4
m4_pread: db 5
        dw M4C_READ
m4_fd2: db 0
        dw 0
m4_pclose: db 3
        dw M4C_CLOSE
m4_fd3: db 0
land_head: ds 128
