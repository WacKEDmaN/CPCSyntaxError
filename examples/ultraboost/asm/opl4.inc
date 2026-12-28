;; opl4.inc - the sound chips straight from the Z80: the AY, and an OPL4 at the Ultraboost's ports
;; (&FFC4-&FFC7 its FM, &FF7E-&FF7F its samples). SPEEDWAY and DARK BASE include it.

;; opl_find: A = 0 and Z when there is an OPL4; then its own modes are on and its mix full
opl_find:
        ld bc,&FFC6
        ld a,5
        out (c),a
        inc c
        ld a,3                          ; OPL3 and OPL4 modes on
        out (c),a
        ld de,&F800                     ; the mix: all in full
        call pcm
        inc d
        call pcm
        ld bc,&FF7E
        ld a,2
        out (c),a
        inc c
        ld a,&10                        ; sample headers in RAM, the RAM for the chip
        out (c),a
        in a,(c)                        ; (register 2 reads 001 in its top bits)
        and &E0
        sub &20
        ret

;; ---------------------------------------------------------------- the chips
;; ay_reg: AY register A = C, straight through the PPI (not the firmware's MC_SOUND_REGISTER:
;; about 20 us, not over 100); A, DE, HL kept
ay_reg: di
        push de
        ld e,c
        ld b,&F4
        out (c),a                       ; the register's number on port A
        ld bc,&F6C0
        out (c),c                       ; select it
        ld c,0
        out (c),c
        ld b,&F4
        out (c),e                       ; the value
        ld bc,&F680
        out (c),c                       ; write it
        ld c,0
        out (c),c
        pop de
        ei
        ret
;; fm2: FM register D = E in both banks (all but the flags kept). fm: in BC's (&FFC4, &FFC6)
fm2:    push bc
        ld bc,&FFC4
        call fm
        ld c,&C6
        call fm
        pop bc
        ret
fm:     out (c),d
        inc c
        out (c),e
        dec c
        ret
;; pcm: the sample part's register D = E (all kept)
pcm:    push bc
        ld bc,&FF7E
        out (c),d
        inc c
        out (c),e
        pop bc
        ret

;; ---------------------------------------------------------------- one-shot effects
;; fx_key: the effect at HL (channel, wave, pitch 2, level) started, fx_att quieter, from fx_pan's
;; side -> HL after it. Nothing when that is too quiet to hear, but for a loop (at 127)
fx_key: ld a,(hl)
fx_ch:  inc hl                          ; (fx_ch: on channel A instead)
        ld c,a
        add a,&68
        ld d,a
        ld e,&40                        ; the key up, at once
        call pcm
        ld a,c
        add a,&20
        ld d,a
        inc hl
        ld e,(hl)                       ; the pitch's low bits, and the wave's bit 8
        call pcm
        dec hl
        ld a,c
        add a,&08
        ld d,a
        ld e,(hl)
        call pcm
        inc hl
        inc hl
        ld a,c
        add a,&38
        ld d,a
        ld e,(hl)
        call pcm
        inc hl
        ld a,(fx_att)
        add a,(hl)
        inc hl
        cp 127
        jr c,fxk1
        ld a,127
fxk1:   ld b,&80
;; fx_lev: sample channel C's level A, pan fx_pan, key B
fx_lev: scf
        rla                             ; (b0: at once)
        ld e,a
        ld a,c
        add a,&50
        ld d,a
        call pcm
        add a,&18
        ld d,a
        ld a,(fx_pan)
        and 15
        or b
        ld e,a
        jp pcm

fx_att: db 0                            ; how much quieter the next effect is
fx_pan: db 0                            ; and its side: -7 left .. 7 right
