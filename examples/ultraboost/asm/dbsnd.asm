;; dbsnd.asm - DARK BASE's sampled sounds, unpacked into the OPL4's sample memory (DBSND.BIN: CALL
;; &4000 once; DARKBASE.BAS does it when they are not there yet)
;;
;; dbsnd_data.bin (tools/make_dbsound.py): the unpacking tables (512 bytes: what each 4-bit code
;; adds, and the step after it), 128 bytes sent as they are (the sample headers and the mark
;; "DBS1"), then the samples, two to a byte. All of it goes to &200000, the start of the OPL4's RAM.
;; Load at &4000 after MEMORY &3FFF. Returns to BASIC; with no OPL4, at once.

        org &4000

start:  ld bc,&FFC6                     ; the OPL3's and the OPL4's own modes on
        ld a,5
        out (c),a
        inc c
        ld a,3
        out (c),a
        ld de,&0211                     ; register 2: the memory for the CPC
        call reg
        in a,(c)
        and &E0
        cp &20                          ; (001 in its top bits: an OPL4)
        ret nz
        ld de,&0320                     ; the address: &200000
        call reg
        ld de,&0400
        call reg
        ld de,&0500
        call reg
        ld a,6                          ; then register 6 for each byte
        ld bc,&FF7E
        out (c),a
        inc c
        ld hl,data+512
        ld e,128
head:   ld a,(hl)
        out (c),a
        inc hl
        dec e
        jr nz,head
        ;; the samples: IX the packed bytes, D the sample, E the step x 16
        push ix
        push hl
        pop ix
        ld de,0
        ld hl,data_end-data-640
unp:    push hl
        ld a,(ix+0)
        rrca
        rrca
        rrca
        rrca
        call nib
        ld a,(ix+0)
        call nib
        inc ix
        pop hl
        dec hl
        ld a,h
        or l
        jr nz,unp
        pop ix
        ld de,&0210                     ; the memory back to the chip
;; reg: the sample part's register D = E; BC = its data port
reg:    ld bc,&FF7E
        out (c),d
        inc c
        out (c),e
        ret
;; nib: A's low four bits unpacked and sent
nib:    and 15
        or e
        ld l,a
        ld h,data/256
        ld a,(hl)
        add a,d
        ld d,a
        out (c),a
        inc h
        ld e,(hl)
        ret

        align 256
data:   incbin "dbsnd_data.bin"
data_end:
        assert data_end < &A50D
