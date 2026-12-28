;; ubstore.asm - a packed file of a game's data (tools/ubworld.py's Store) into the card's memory: sent
;; as it is to &100000, unpacked there by the card (INFLATE). For any game: a source of its own
;; defines nothing but the file:
;;         include "ubstore.asm"
;;         incbin "mydata1.bin"
;; Load at &4000 after MEMORY &3FFF, CALL &4000. Returns to BASIC.

        org &4000

UBS_CMD  equ &FF40
UBS_DATA equ &FF41
UBS_RES  equ &FF42
UBS_STAT equ &FF43

start:  ld hl,file+5
        ld de,(file+3)                  ; bytes left
sn1:    ld a,d
        or e
        jr z,unpack
        ld bc,512                       ; at most that many at a time
        ld a,d
        cp 2
        jr nc,sn2
        ld b,d
        ld c,e
sn2:    ex de,hl
        or a
        sbc hl,bc
        ld (left),hl
        ex de,hl
        ld d,b
        ld e,c
        call idle
        ld bc,UBS_CMD
        ld a,&80                        ; MEM_WRITE addr(3) count(2)
        out (c),a
        ld bc,UBS_DATA
        xor a
        out (c),a
        ld a,(place)
        out (c),a
        add a,2
        ld (place),a
        ld a,&10
        out (c),a
        out (c),e
        out (c),d
sn3:    ld a,(hl)
        out (c),a
        inc hl
        dec de
        ld a,d
        or e
        jr nz,sn3
        ld de,(left)
        jr sn1
unpack:
        ;; unpacked: INFLATE from(3) length(3) to(3)
        call idle
        ld bc,UBS_CMD
        ld a,&85
        out (c),a
        ld bc,UBS_DATA
        xor a
        out (c),a
        out (c),a
        ld a,&10
        out (c),a
        ld hl,(file+3)
        out (c),l
        out (c),h
        xor a
        out (c),a
        ld hl,(file)
        out (c),l
        out (c),h
        ld a,(file+2)
        out (c),a
        call idle
        ld bc,UBS_RES                   ; (its size: not needed)
        in a,(c)
        in a,(c)
        in a,(c)
        ret
idle:   ld bc,UBS_STAT
id1:    in a,(c)
        rra
        jr c,id1
        ret
left:   dw 0
place:  db 0
file:
