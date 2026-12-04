;; hello_rom.asm - a tiny background ROM for the pseudo ROM demo (ROMDEMO.BAS)
;;
;; Loaded from disc into a card ROM slot with |ROMLOAD. After a reset it signs on and
;; adds |HELLO.
;;
;; Build: tools/rasm.exe hello_rom.asm -amper -ob disk/HELLO.ROM

TXT_OUTPUT equ &BB5A

        org &C000
        db 1                    ; background ROM
        db 0, 1, 0
        dw names
        jp init
        jp hello
names:
        str "HELLO ROM"
        str "HELLO"
        db 0

init:                           ; DE, HL (memory limits) go back unchanged
        push de
        push hl
        ld hl,msg_init
        call print_str
        pop hl
        pop de
        scf
        ret

hello:
        ld hl,msg_hello
print_str:
        ld a,(hl)
        inc hl
        or a
        ret z
        call TXT_OUTPUT
        jr print_str

msg_init:  db " Hello ROM (an Ultraboost pseudo ROM)",13,10,13,10,0
msg_hello: db "Hello from a pseudo ROM in card RAM!",13,10,0

        ds &10000-$,&FF         ; a full 16K image
