;; ubworld.inc - a game's data from the card's store (tools/ubworld.py: Store) to where it is used:
;; textures, sprite shapes, whole 3D worlds, maps. It knows no game; include it after ub.inc.
;; A place in the store is a page: 256 bytes each, from &140000.

;; the 3D commands' numbers (the others are in ub.inc)
C_ZBUF_CLEAR equ &02
C_VIEWPORT  equ &03
C_SCREEN    equ &15
C_MEM_WRITE equ &80
C_SPR_PUT   equ &9B
C_TEX_DEF   equ &B4
C_W_VERTS   equ &D5
C_W_FACES   equ &D6
C_W_CAMERA  equ &D7
C_W_DRAW    equ &D8
C_W_SKY     equ &D9
C_W_SPRITE  equ &DE
C_W_PARTS   equ &F4
C_W_LINES   equ &F5
UW_MEM_WRITE equ &80
UW_MEM_READ equ &81

;; ub_ask: BC bytes (1023 at most) of the store's page HL asked for and ready at P_RES (HL kept)
ub_ask: push bc
        call idle
        ld a,UW_MEM_READ
        call cmd
        xor a
        call op
        ld a,l
        call op
        ld a,h
        add a,&14
        call op
        pop bc
        push hl
        ld h,b
        ld l,c
        call op16
        pop hl
        jp idle
;; ub_get: DE = memory, B = pages: from the store's page HL (HL, DE after them)
ub_get: push bc
        ld bc,256
        call ub_ask
        ld bc,P_RES
        push hl
        ld l,0
ug1:    in a,(c)
        ld (de),a
        inc de
        dec l
        jr nz,ug1
        pop hl
        inc hl
        pop bc
        djnz ub_get
        ret
;; ub_copy: B pages from the store's page HL to card memory C:DE (the high byte, the low two)
ub_copy:
        push bc
        push de
        ld bc,256
        call ub_ask
        pop de
        pop bc
        push bc
        push de
        ld a,UW_MEM_WRITE
        push bc
        call cmd
        ld a,e
        call op
        ld a,d
        call op
        pop bc
        ld a,c
        call op
        xor a
        call op
        ld a,1
        call op
        ld e,0
        call ub_move
        pop de
        pop bc
        inc hl
        inc d
        jr nz,uc1
        inc c
uc1:    djnz ub_copy
        ret
;; ub_move: E bytes (0: 256) from P_RES to P_DATA
ub_move:
        ld b,P_RES/256
um1:    ld c,P_RES and 255
        in a,(c)
        ld c,P_DATA and 255
        out (c),a
        dec e
        jr nz,um1
        ret

;; ub_tex: the store's page HL -> texture slot A, B x B texels (64 or 128), with its mipmaps; C = its
;; see-through value (255: none)
ub_tex: push bc
        push af
        push hl
        ld l,a
        ld h,b
        ld a,&B4                        ; TEX_DEF slot w h
        call cmd
        ld a,l
        call op
        ld a,h
        call op
        ld a,h
        call op
        ld b,16
        bit 7,h
        jr z,ut1
        ld b,64
ut1:    ld a,l                          ; &520000 + slot x 16K
        rrca
        rrca
        and &C0
        ld d,a
        ld e,0
        ld a,l
        srl a
        srl a
        add a,&52
        ld c,a
        pop hl
        call ub_copy
        ld a,&B6                        ; TEX_MIP slot key
        call cmd
        pop af
        call op
        pop bc
        ld a,c
        jp op
;; ub_shape: the store's page HL on -> sprite shape A (0-63), B x E dots, C = its see-through value;
;; HL after it
ub_shape:
        ld (us_n),a
        ld (us_p),hl
        ld h,b
        push bc
        ld a,&98                        ; SPR_DEF n w h key
        call cmd
        ld a,(us_n)
        call op
        ld a,h
        call op
        ld a,e
        call op
        pop bc
        push hl
        ld a,c
        call op
        pop bc                          ; B: w. Pages: w x h / 256
        ld hl,0
        ld d,0
us1:    add hl,de
        djnz us1
        ld b,h
        ld a,(us_n)                     ; to &400000 + n x 4K
        ld c,a
        rlca
        rlca
        rlca
        rlca
        ld e,a
        and &F0
        ld d,a
        ld a,e
        and &0F
        add a,&40
        ld c,a
        ld e,0
        ld hl,(us_p)
        jp ub_copy
us_n:   db 0
us_p:   dw 0

;; ub_world: a world's pages (World.stream), DE of them from the store's page HL, to the card
ub_world:
        push de
        ld bc,256
        call ub_ask
        ld bc,P_RES
        in a,(c)                        ; the command
        in e,(c)                        ; how many bytes
        push de
        call cmd
        pop de
        ld a,e
        push af
        call ub_move
        pop af
        cpl                             ; the page's rest read and forgotten: 254 - that
        dec a
        jr z,uw2
        push af
        call idle                       ; (the card gives no answers while it runs a command)
        pop af
        ld bc,P_RES
uw1:    in e,(c)
        dec a
        jr nz,uw1
uw2:    inc hl
        pop de
        dec de
        ld a,d
        or e
        jr nz,ub_world
        jp idle

;; ub_floor: DE = x, HL = y (512 a cell, a map 32 cells across) -> A = the floor's height there, signed.
;; (ub_hmap) the map of heights and (ub_kinds) the kinds of stair (World's height_bytes). BC, IX, IY kept
ub_floor:
        push bc
        ld a,h                          ; y / 512 x 32 + x / 512
        srl a
        and 31
        rrca
        rrca
        rrca
        ld c,a
        and 3
        ld b,a
        ld a,c
        and &E0
        ld c,a
        ld a,d
        srl a
        and 31
        or c
        ld c,a
        push hl
        ld hl,(ub_hmap)
        add hl,bc
        ld a,(hl)
        pop hl
        pop bc
        bit 7,a
        jr nz,uf_st
        sub 64
        add a,a
        ret
uf_st:  push bc
        and 15
        ld c,a
        add a,a
        add a,c
        ld c,a
        ld b,0
        push hl
        ld hl,(ub_kinds)
        add hl,bc
        ld c,(hl)                       ; the side it climbs to
        inc hl
        ld b,(hl)                       ; its lowest
        inc hl
        ld a,(hl)                       ; its rise
        pop hl
        push af
        bit 0,c
        jr nz,uf_y
        ex de,hl
uf_y:   srl h                           ; how far across the cell: 0-127
        rr l
        srl l
        ld a,l
        bit 1,c
        jr z,uf_1
        cpl
        and 127
uf_1:   ld c,a
        pop af
        ld l,a
        ld h,0
        ld a,c
        push bc
        push de
        call smul16x8
        pop de
        ld a,l
        pop bc
        add a,b
        pop bc
        ret
ub_hmap: dw 0
ub_kinds: dw 0

;; ---- maths the file needs, for the game too
;; mul16x8u: AHL = HL x A (unsigned; 24 bits; DE used)
mul16x8u:
        ex de,hl
        ld hl,0
        ld c,a
        xor a
        ld b,8
m168:   add hl,hl
        rla
        sla c
        jr nc,m168n
        add hl,de
        adc a,0
m168n:  djnz m168
        ret
;; smul16x8: HL = HL x A / 128 (both signed; BC, DE used)
smul16x8:
        ld c,a
        xor h
        ld (sm_sign),a
        bit 7,h
        jr z,sm1
        call neghl
sm1:    ld a,c
        bit 7,a
        jr z,sm2
        neg
sm2:    call mul16x8u
        add hl,hl
        rla
        ld l,h
        ld h,a
        ld a,(sm_sign)
        bit 7,a
        ret z
        jp neghl
neghl:  xor a
        sub l
        ld l,a
        sbc a,a
        sub h
        ld h,a
        ret
sm_sign: db 0
