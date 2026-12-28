;; swsnd.asm - SPEEDWAY's sampled sounds, sent to the OPL4's sample memory (SWSND.BIN: CALL &4000
;; once; SPEEDWAY.BAS does it when they are not there yet)
;;
;; swsnd_data.bin (tools/make_swsound.py): six sample headers, the mark "SWS1" at &60, the samples.
;; It goes to &200000, the start of the OPL4's RAM, where waves 384 and up have their headers when
;; register 2 says &10. Load at &4000 after MEMORY &3FFF. Returns to BASIC; with no OPL4, at once.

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
        ld hl,data
        ld de,data_end-data
send:   ld a,(hl)
        out (c),a
        inc hl
        dec de
        ld a,d
        or e
        jr nz,send
        ld de,&0210                     ; the memory back to the chip
;; reg: the sample part's register D = E; BC = its data port
reg:    ld bc,&FF7E
        out (c),d
        inc c
        out (c),e
        ret

data:   incbin "swsnd_data.bin"
data_end:
        assert data_end < &A50D
