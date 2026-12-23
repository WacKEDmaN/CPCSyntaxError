;; sidplay.asm - the SID player's machine code (SIDPLAY.BIN at &A000; SIDPLAY.BAS is the menu)
;;
;; A C64 tune (.sid) is loaded from the disc into card memory (&700000) and the card plays it itself:
;; it runs the tune's own 6502 code and its SID (Speak&SID's, &FAC0) makes the sound on HDMI. So once
;; it plays, the CPC is free.
;;
;;   CALL &A000,@f$[,n] load file f$ into the card (n not 0: on after the last, a part of a bigger one); &A00C: 0 loaded, 1 not found, 2 too big (28K); the file's first 124
;;                      bytes (its PSID header: name &A036, author &A056, released &A076) at &A020
;;   CALL &A003,s       play its song s (0: its own start song); &A00C: 0 playing, 1 not a .sid,
;;                      2 no such song, 3 too big (the card's SID_PLAY)
;;   CALL &A006         stop
;;   CALL &A009         &A010: 0 stopped, 1 playing, 2 failed; &A011 why; &A012-&A013 seconds played

        org &A000

CAS_IN_OPEN     equ &BC77               ; B = name's length, HL -> name, DE -> 2K buffer -> carry ok
CAS_IN_CLOSE    equ &BC7A
CAS_IN_ABANDON  equ &BC7D
CAS_IN_DIRECT   equ &BC83               ; HL -> where: the whole file there -> carry ok
C_MEM_WRITE     equ &80
C_SID_PLAY      equ &82
C_SID_STOP      equ &83
C_SID_STATUS    equ &84
CARD_HI         equ &70                 ; card memory &700000 (bits 16-23)
BUF2K           equ &2800               ; AMSDOS's 2K buffer (MEMORY &27FF: BASIC below; its LOAD wants 2K under HIMEM)
FILEBUF         equ &3000               ; the file, all of it, before it goes to the card
FILE_MAX        equ &A000 - FILEBUF     ; (28K: up to this code)

        jp sp_load                         ; &A000
        jp sp_play                         ; &A003
        jp sp_stop                         ; &A006
        jp sp_stat                         ; &A009
status: db 0                            ; &A00C
flen:   db 0,0,0                        ; &A00D the file's length
st:     db 0,0,0,0                      ; &A010 SID_STATUS
        ds &A020 - $
hdr:    ds 124                          ; &A020 the file's first 124 bytes
        assert hdr == &A020

;; ---------------------------------------------------------------- load
;; (a binary file can't be read a byte at a time, CAS IN CHAR gives 0s: so all of it at once, then on)
sp_load:
        ld c,0                          ; a part: on from the last (CALL's last parameter is IX+0)
        cp 2
        jr c,ld_one
        ld c,(ix+0)
        inc ix
        inc ix
ld_one: ld a,c
        ld (part),a
        ld a,1
        ld (status),a
        ld l,(ix+0)                     ; the string's descriptor: length, address
        ld h,(ix+1)
        ld b,(hl)
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        ld de,BUF2K
        call CAS_IN_OPEN                ; -> BC = the file's length
        ret nc
        ld (plen),bc
        ld hl,FILE_MAX
        or a
        sbc hl,bc
        jr nc,ld_fits
        call CAS_IN_ABANDON
        ld a,2                          ; too big for the CPC's memory
        ld (status),a
        ret
ld_fits:
        ld hl,FILEBUF
        call CAS_IN_DIRECT
        push af
        call CAS_IN_CLOSE
        pop af
        ret nc
        ld a,(part)
        or a
        jr nz,ld_more
        ld hl,FILEBUF                   ; the first: its header, for SIDPLAY.BAS
        ld de,hdr
        ld bc,124
        ldir
        xor a                           ; and from the card's &700000, the length from 0
        ld (cmid),a
        ld (flen),a
        ld (flen+1),a
        ld (flen+2),a
        ld a,CARD_HI
        ld (chi),a
ld_more:
        ld hl,(flen)                    ; the length: this part's more
        ld bc,(plen)
        add hl,bc
        ld (flen),hl
        jr nc,ld_m1
        ld hl,flen+2
        inc (hl)
ld_m1:  ld hl,FILEBUF                   ; then to the card, 256 bytes at a time
        ld (cptr),hl
        ld bc,(plen)
ld_send:
        ld a,b
        or c
        jr z,ld_done
        ld de,256
        ld a,b                          ; DE = the smaller of BC and 256
        or a
        jr nz,ld_s1
        ld e,c
        ld d,0
ld_s1:  push bc
        push de
        call send
        pop de
        pop bc
        ld a,c                          ; BC -= DE
        sub e
        ld c,a
        ld a,b
        sbc a,d
        ld b,a
        jr ld_send
ld_done:
        xor a
        ld (status),a
        ret

;; send: DE bytes (1-256) from (cptr) to card memory at chi:cmid:00; then both on
send:   call idle
        ld a,C_MEM_WRITE
        call cmd
        ld bc,P_DATA
        xor a
        out (c),a                       ; addr bits 0-7 (always 0: whole pages)
        ld a,(cmid)
        out (c),a
        ld a,(chi)
        out (c),a
        out (c),e                       ; count
        out (c),d
        ld hl,(cptr)
sd1:    ld a,(hl)
        out (c),a
        inc hl
        dec de
        ld a,d
        or e
        jr nz,sd1
        ld (cptr),hl
        ld hl,(cmid)                    ; a page on
        inc hl
        ld (cmid),hl
        ret

;; ---------------------------------------------------------------- play, stop, status
sp_play:   xor a
        ld e,a
        ld a,(ix+0)                     ; the song (0 if none given)
        ld e,a
        call idle
        ld a,C_SID_PLAY
        call cmd
        xor a                           ; addr &700000
        call op
        xor a
        call op
        ld a,CARD_HI
        call op
        ld a,(flen)                     ; len (3)
        call op
        ld a,(flen+1)
        call op
        ld a,(flen+2)
        call op
        ld a,e                          ; song
        call op
        call res8
        ld (status),a
        ret

sp_stop:   call idle
        ld a,C_SID_STOP
        jp cmd

sp_stat:   call idle
        ld a,C_SID_STATUS
        call cmd
        ld hl,st
        ld e,4
spst1:  push hl
        call res8
        pop hl
        ld (hl),a
        inc hl
        dec e
        jr nz,spst1
        ret

cptr:   dw FILEBUF
plen:   dw 0                            ; this file's length
part:   db 0
cmid:   db 0                            ; the card address's bits 8-15, then 16-23 (a word: inc hl)
chi:    db CARD_HI

        include "ub.inc"
