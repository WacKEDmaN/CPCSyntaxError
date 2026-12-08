;; swart.asm - SPEEDWAY's title logo, sent to the card (SWART.BIN: CALL &4000 once, then the game)
;;
;; The data (swart_stream.bin, made by tools/make_swlogo.py) is records:
;;   1 n, then n card commands: the command, its operand count, the operands (TEX_DEF, SPR_DEF)
;;   2 addr(3) palette(16) chunks(1), then the image: packbits of two dots a byte (16 colours),
;;     each dot sent as its palette's value; 1024 dots a MEM_WRITE at addr, addr + 1K, ...
;;   0 the end
;; Load at &4000 after MEMORY &3FFF (SPEEDWAY.BAS). Returns to BASIC.

        org &4000

P_CMD   equ &FF40
P_DATA  equ &FF41
P_STAT  equ &FF43
C_MEM_WRITE equ &80

start:  ld hl,stream
rec:    ld a,(hl)
        inc hl
        or a
        ret z
        cp 1
        jp z,raw
        ;; an image
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        ld (img_a),de
        ld a,(hl)
        inc hl
        ld (img_b),a
        ld de,pal
        ld bc,16
        ldir
        ld a,(hl)
        inc hl
        ld (chunks),a
chunk:  push hl
        call idle
        ld a,C_MEM_WRITE                ; MEM_WRITE addr(3) 1024
        ld bc,P_CMD
        out (c),a
        ld bc,P_DATA
        ld hl,(img_a)
        out (c),l
        out (c),h
        ld a,(img_b)
        out (c),a
        xor a
        out (c),a
        ld a,4
        out (c),a
        pop hl
        ld de,1024                      ; dots left in this chunk
pk:     ld a,(hl)
        inc hl
        cp 128
        jr nc,pk_run
        inc a                           ; 0-127: that many + 1 bytes as they are
        ld b,a
lit:    ld a,(hl)
        inc hl
        push bc
        call two
        pop bc
        djnz lit
        jr pk_e
pk_run:    sub 126                         ; 129-255: one byte, that many - 126 times
        ld b,a
        ld a,(hl)
        inc hl
rn:     push bc
        push af
        call two
        pop af
        pop bc
        djnz rn
pk_e:   ld a,d
        or e
        jr nz,pk
        push hl                         ; the next 1K
        ld hl,(img_a)
        ld de,1024
        add hl,de
        ld (img_a),hl
        jr nc,ck1
        ld a,(img_b)
        inc a
        ld (img_b),a
ck1:    pop hl
        ld a,(chunks)
        dec a
        ld (chunks),a
        jp nz,chunk
        jp rec

;; raw: n commands, each the command, its operand count, its operands
raw:    ld b,(hl)
        inc hl
rw:     push bc
        call idle
        ld a,(hl)
        inc hl
        ld bc,P_CMD
        out (c),a
        ld b,(hl)
        inc hl
        ld a,b
        or a
        jr z,rw_e
rw1:    ld a,(hl)
        inc hl
        push bc
        ld bc,P_DATA
        out (c),a
        pop bc
        djnz rw1
rw_e:   pop bc
        djnz rw
        jp rec

;; two: A = two dots (the high four bits first) -> the card through the palette; DE counts them
two:    push af
        rrca
        rrca
        rrca
        rrca
        call one
        pop af
one:    and 15
        push hl
        ld hl,pal
        add a,l
        ld l,a
        jr nc,on1
        inc h
on1:    ld a,(hl)
        ld bc,P_DATA
        out (c),a
        pop hl
        dec de
        ret

idle:   ld bc,P_STAT
id1:    in a,(c)
        rra
        jr c,id1
        ret

img_a:  dw 0
img_b:  db 0
chunks: db 0
pal:    ds 16

stream:
        incbin "swart_stream.bin"
