;; ub.inc - talking to the Ultraboost card from machine code (no RSX lookups)
;;
;; The coprocessor takes a command byte at &FF40 and its operands at &FF41; results come
;; back at &FF42 (raw format: the card's default, and what the ROM leaves it in).
;; Every routine here keeps DE, HL, IX, IY unless it says otherwise; BC and AF are used.

P_CMD       equ &FF40
P_DATA      equ &FF41
P_RES       equ &FF42
P_STAT      equ &FF43

C_FORMAT    equ &0F
C_CPC_MA    equ &0D
C_CPC_CANVAS equ &0E
C_CPC_BOX   equ &0C
C_CPC_FILL  equ &07
C_CPC_LINE  equ &0B
C_GFX_CLS   equ &52
C_GFX_LINE  equ &53
C_GFX_DISC  equ &58
C_GFX_TRI   equ &5A
C_OBJ_VEL   equ &9F
C_OBJ_POS   equ &A4
C_MODEL_DEF equ &B0
C_DRAW_RESET equ &AE
C_GFX_FLIP  equ &AB
C_GFX_DBUF  equ &AC
C_MODEL_DRAW equ &B1
C_GFX_PIXEL equ &55
C_GFX_BOX   equ &50
C_GFX_FILL  equ &50
C_GTEXT     equ &92
C_CTEXT     equ &93
C_SPR_DEF   equ &98
C_SPR_ROW   equ &99
C_SPR_MAP   equ &9A
C_OBJ_SET   equ &9C
C_OBJ_DRAW  equ &9D
C_OBJ_HIT   equ &9E
C_M_RESET   equ &A0
C_M_DRAW    equ &A2
C_DIRTY     equ &A8
C_BUS_SHOW  equ &EC
C_MODEL_FACES equ &B2
C_SCROLL    equ &B8
C_P_SHAPE   equ &C1
C_P_NAMES   equ &C2
C_P_FILL    equ &C3
C_P_TEXT    equ &C4
C_H_SHAPE   equ &C5
C_H_SPR     equ &C6
C_H_HIT     equ &C7
C_H_VEL     equ &CD
C_H_MOVE    equ &CE
C_TEX_MIP   equ &B6             ; the 3D world, more (README: "The 3D world, more")
C_TEX_ANIM  equ &B7
C_TEX_SCROLL equ &B9
C_DRAW_MODE equ &AD
C_LIST_BEGIN equ &AF
C_LIST_END  equ &BA
C_LIST_RUN  equ &BB
C_LIST_POKE equ &BC
C_W_SPRITEX equ &E2
C_W_PLANE   equ &E3
C_W_SKYLAYER equ &E4
C_W_SKYTEX  equ &E5
C_W_COLOURS equ &E1
C_PROG_OPEN equ &7A
C_PROG_SHOW equ &7B
C_PROG_KEY equ &7C
C_PROG_STATUS equ &7D
C_PROG_CTRL equ &7E
C_PROG_PUT equ &7F
C_W_OPTIONS equ &E6
C_W_TINT    equ &E7
C_W_DECAL   equ &ED
C_W_GRID    equ &EE
C_W_DRAWV   equ &EF
C_MAP_DEF   equ &F6
C_MAP_WRITE equ &F7
C_MAP_KIND  equ &F8
C_MAP_MOVE  equ &F9
C_MAP_SIGHT equ &FA
C_MAP_RAY   equ &FB
C_MAP_FLOW  equ &FC
C_MAP_DIRS  equ &FD
C_MAP_GET   equ &FE
C_ACT_SET   equ &CF
C_ACT_VEL   equ &D0
C_ACT_DRAW  equ &D1
C_ACT_GET   equ &D2
C_PS_EMIT   equ &D3
C_PS_DRAW   equ &D4
C_WG_DEF    equ &5D
C_WG_GO     equ &5E
C_WG_GET    equ &5F
C_RT_STOP   equ &17             ; the raytracer
C_RT_SPHERE equ &19
C_RT_MATERIAL equ &1A
C_RT_CAMERA equ &1B
C_RT_LIGHT  equ &1C
C_RT_DEFAULT equ &1D
C_RT_DRAW   equ &1E
C_RT_STATUS equ &1F
C_RT_TARGET equ &29
C_RT_PALETTE equ &2A
P_V9990_IRQ equ &FF66             ; V9990 P#6: b0 VI (a picture's display period over); 1 clears

;; firmware
KM_WAIT_CHAR    equ &BB06
KM_READ_CHAR    equ &BB09       ; -> carry and A = a character, or no carry
KM_TEST_KEY     equ &BB1E       ; A = key number -> NZ when it is down
TXT_OUTPUT      equ &BB5A
SCR_SET_MODE    equ &BC0E
SCR_SET_INK     equ &BC32       ; A = ink, B = C = colour
SCR_SET_BORDER  equ &BC38
KL_FIND_COMMAND equ &BCD4       ; HL -> name -> carry, HL = address, C = ROM
KL_FAR_PCHL     equ &001B
KL_TIME_PLEASE  equ &BD0D       ; -> DEHL = 1/300 s since power-on
KL_ROM_SELECT   equ &B90F
KL_ROM_DESELECT equ &B918

;; key numbers
K_UP    equ 0
K_DOWN  equ 2
K_RIGHT equ 1
K_LEFT  equ 8
K_SPACE equ 47
K_M     equ 38
K_Q     equ 67
K_1     equ 64
K_2     equ 65
J_UP    equ 72
J_DOWN  equ 73
J_LEFT  equ 74
J_RIGHT equ 75
J_FIRE2 equ 76
J_FIRE1 equ 77

;; cmd: A = a command byte
cmd:    ld bc,P_CMD
        out (c),a
        ret
;; op: A = an operand byte
op:     ld bc,P_DATA
        out (c),a
        ret
;; op16: HL = a 16-bit operand
op16:   ld bc,P_DATA
        out (c),l
        out (c),h
        ret
;; opblk: E bytes from HL (HL moves on, E = 0 after)
opblk:  ld bc,P_DATA
opblk1: ld a,(hl)
        out (c),a
        inc hl
        dec e
        jr nz,opblk1
        ret
;; idle: wait until the card has run everything sent (STATUS b0 BUSY clear)
idle:   ld bc,P_STAT
idle1:  in a,(c)
        rra
        jr c,idle1
        ret
;; res8: A = the next result byte (after the command has run)
res8:   call idle
        ld bc,P_RES
        in a,(c)
        ret

;; key: A = key number -> NZ when it is down (DE, HL kept)
key:    push hl
        push de
        call KM_TEST_KEY
        pop de
        pop hl
        ret

;; vsync: wait for the start of the next frame flyback (the PPI's VSYNC bit)
vsync:  ld b,&F5
vs1:    in a,(c)
        rra
        jr c,vs1
vs2:    in a,(c)
        rra
        jr nc,vs2
        ret

;; rsx: run a card ROM RSX by name once (HL -> name, last char + &80; A = parameter
;; count, IX -> parameters). Not found: nothing happens.
rsx:    push af
        call KL_FIND_COMMAND
        jr nc,rsx_no
        pop af
        jp KL_FAR_PCHL
rsx_no: pop af
        ret

;; prints: HL -> text ending 0, on the CPC screen
prints: ld a,(hl)
        or a
        ret z
        call TXT_OUTPUT
        inc hl
        jr prints

;; rand: HL = the next pseudo-random number (xorshift 16), A = L
rand:   ld hl,(seed)
        ld a,h
        rra
        ld a,l
        rra
        xor h
        ld h,a
        ld a,l
        rra
        ld a,h
        rra
        xor l
        ld l,a
        xor h
        ld h,a
        ld (seed),hl
        ld a,l
        ret
seed:   dw &ACE1

;; num5: HL as 5 decimal digits at DE (DE moves on)
num5:   push bc
        ld bc,-10000
        call nd
        ld bc,-1000
        call nd
        ld bc,-100
        call nd
        ld bc,-10
        call nd
        ld bc,-1
        call nd
        pop bc
        ret
nd:     ld a,'0'-1
nd1:    inc a
        add hl,bc
        jr c,nd1
        sbc hl,bc
        ld (de),a
        inc de
        ret

;; defshapes: HL -> shape table: id, w, h, then h rows of w characters; &FF ends it.
;; Uses the digit meanings SPR_MAP has now.
defshapes:
        ld a,(hl)
        cp &FF
        ret z
        ld (ds_id),a
        inc hl
        ld d,(hl)               ; w
        inc hl
        ld e,(hl)               ; h
        inc hl
        ld a,C_SPR_DEF
        call cmd
        ld a,(ds_id)
        call op
        ld a,d
        call op
        ld a,e
        call op
        xor a                   ; key 0 (only "." is see-through)
        call op
        xor a
        ld (ds_row),a
ds_rows:
        push de
        ld a,C_SPR_ROW
        call cmd
        ld a,(ds_id)
        call op
        ld a,(ds_row)
        call op
        ld a,d
        call op
        ld e,d
        call opblk
        pop de
        ld a,(ds_row)
        inc a
        ld (ds_row),a
        cp e
        jr nz,ds_rows
        jr defshapes
ds_id:  db 0
ds_row: db 0

;; sprmap: HL -> pairs digit, value; &FF ends
sprmap: ld a,(hl)
        cp &FF
        ret z
        ld a,C_SPR_MAP
        call cmd
        ld e,2
        call opblk
        jr sprmap

;; objset: A = object, D = shape (255 = none), HL = x, E = y
objset: push af
        ld a,C_OBJ_SET
        call cmd
        pop af
        call op
        ld a,d
        call op
        call op16
        push hl
        ld l,e
        ld h,0
        call op16
        pop hl
        ret

;; hit: A, E = two objects -> A = 1 when they overlap (Z when they do not)
hit:    push af
        ld a,C_OBJ_HIT
        call cmd
        pop af
        call op
        ld a,e
        call op
        call res8
        or a
        ret

;; gtext: HL -> x(2) y(2) fg(2) bg(2) font scale, DE -> length then characters
gtext:  push hl
        push de
        ld a,C_GTEXT
        call cmd
        ld e,10
        call opblk
        pop hl
        ld a,(hl)
        inc hl
        ld e,a
        call op
        call opblk
        pop hl
        ret

;; ctext: HL -> mode x(2) y(2) ink bg font scale, DE -> length then characters
ctext:  push hl
        push de
        ld a,C_CTEXT
        call cmd
        ld e,9
        call opblk
        pop hl
        ld a,(hl)
        inc hl
        ld e,a
        call op
        call opblk
        pop hl
        ret

;; flushkeys: wait until no key is down, then empty the key buffer (so a key used in
;; machine code is not typed into BASIC afterwards)
flushkeys:
        ld b,80
fk1:    push bc
        ld a,b
        dec a
        call KM_TEST_KEY
        pop bc
        jr nz,flushkeys
        djnz fk1
fk2:    call KM_READ_CHAR
        jr c,fk2
        ret

;; ticks: HL = the low 16 bits of the 300 Hz clock
ticks:  push de
        call KL_TIME_PLEASE
        pop de
        ret

name_gfx: db "GF","X"+&80
;; gbuf: A = 1: the V9990 double buffered (objects and models into the hidden page,
;; the rest into both); 0: one page
gbuf:   push af
        ld a,C_GFX_DBUF
        call cmd
        pop af
        call op
        jp idle
;; gflip: show the page just drawn, and wait until it is on screen (once a frame)
gflip:  call gflipq
        jp idle
;; gflipq: the same, without the wait: the card holds what is sent next until the page is
;; on screen (for a program paced by something else, like the CPC screen's show)
gflipq: ld a,C_GFX_FLIP
        jp cmd

;; gfx_on: the V9990 on, 256x212 at 8 bits a dot (the ROM's |GFX does it)
gfx_on: ld hl,name_gfx
        xor a
        jp rsx
;; gfx16_on: the same at 16 bits a dot (BD16, |GFX,16)
gfx16_on:
        ld hl,name_gfx
        ld ix,gfx16_p
        ld a,1
        jp rsx
gfx16_p: dw 16

;; pmode_on: the V9990 in P1 (the ROM's |PMODE): two 64x64 layers of 8x8 patterns, the font
;; as patterns 32-127, 125 hardware sprites, all hidden
pmode_on:
        ld hl,name_pmode
        xor a
        jp rsx
name_pmode: db "PMOD","E"+&80

;; vwait: until the V9990 ends its next display period (P#6 VI; 50 or 60 a second)
vwait:  ld bc,P_V9990_IRQ
        ld a,1
        out (c),a
vw1:    in a,(c)
        rra
        jr nc,vw1
        ret

;; hspr: hardware sprite A (0-124) = pattern D at HL, E (flags: b0-1 palette, b2 behind
;; layer A, b7 hidden); y in the C register. Keeps DE, HL.
hspr:   push bc
        push af
        ld a,C_H_SPR
        call cmd
        pop af
        call op
        ld a,d
        call op
        call op16
        pop bc
        ld a,c
        call op
        xor a
        call op
        ld a,e
        jp op

;; gscroll: layer A (0: A / the B1 picture, 1: B) to x HL, y DE
gscroll:
        push af
        ld a,C_SCROLL
        call cmd
        pop af
        call op
        call op16
        ex de,hl
        call op16
        ex de,hl
        ret

;; ---------------------------------------------------------------- the CPC canvas, double buffered
CANVAS_ROM  equ 13

;; canvas_setup: a fresh drawing state (DRAW_RESET); card ROM 13 is the canvas, 40 characters a line, laid out like the screen at
;; offset 0 (after SCR SET MODE); the screen at &C000 is shown
canvas_setup:
        ld a,C_DRAW_RESET       ; nothing left over from the last program (objects, models)
        call cmd
        ld a,&C0
        ld (shown),a
        ld a,C_CPC_CANVAS
        call cmd
        ld a,CANVAS_ROM
        call op
        ld a,40
        call op
        ld a,C_CPC_MA
        call cmd
        push hl
        ld hl,&3000
        call op16
        pop hl
        ret

;; show: the canvas bytes changed since the hidden screen was last brought up to date go into
;; it (the card's compact CANVAS_DIRTY list, as the ROM's show_dirty reads it: a lone byte is
;; written straight in, a run is copied with LDIR from the canvas ROM), then the CRTC shows it from the next frame flyback.
;; Buffer 0 is the screen at &C000, buffer 1 the one at &4000. All registers but IX, IY used.
;; A card with the CPC's whole bus writes them itself (BUS_SHOW), about 3 us a byte: the list is
;; for one without.
;; show_copy and show_flip are its two halves, for a program with something to do between.
show:   call show_copy
show_flip:
        call vsync              ; flip in the frame flyback
        ld a,(sh_page)
        ld (shown),a
        rrca
        rrca
        and &30                 ; &C0 -> R12 &30, &40 -> R12 &10
        ld bc,&BC0C
        out (c),c
        ld b,&BD
        out (c),a
        ld bc,&BC0D
        out (c),c
        ld bc,&BD00
        out (c),c
        ret
show_copy:
        ld a,(shown)
        xor &80                 ; &C0 <-> &40: the hidden one
        ld (sh_page),a
        ld (shr_page+1),a       ; patched into the loop below
        rlca
        and 1
        xor 1                   ; &C0 -> 0, &40 -> 1
        ld d,a
        or 2                    ; the compact list
        ld (sh_buf+1),a
        call idle               ; all the drawing done
        ld a,C_BUS_SHOW
        call cmd
        ld a,d
        call op
        ld a,(sh_page)
        call op
        call idle
        ld bc,P_RES
        in a,(c)
        or a
        ret z                   ; the card has done it
        ld c,CANVAS_ROM
        call KL_ROM_SELECT      ; the canvas at &C000 for reading; writes go to the RAM
        push bc
sh_list:
        ld bc,P_CMD
        ld a,C_DIRTY
        out (c),a
        inc c
sh_buf: ld a,0
        out (c),a
        call idle
        ld bc,P_RES
sh_next:
        in h,(c)                ; high byte first: b6 set, a lone byte's screen address
        bit 6,h
        jr z,sh_other
        in l,(c)
        in a,(c)                ; its value: straight into the hidden screen
        ld (hl),a
        in h,(c)                ; (twice in the loop: a JR fewer)
        bit 6,h
        jr z,sh_other
        in l,(c)
        in a,(c)
        ld (hl),a
        jr sh_next
sh_other:
        bit 7,h
        jr nz,sh_stop           ; &80, &81: the end
        in l,(c)                ; a run: H = its offset's high byte (0-&3F)
        ld e,l
        ld a,h
shr_page:
        add a,0
        ld d,a                  ; DE = the hidden screen + offset
        ld a,h
        or &C0
        ld h,a                  ; HL = the canvas + offset
        in a,(c)                ; the length, 1-255
        ld c,a
        ld b,0
        ldir
        ld bc,P_RES
        jr sh_next
sh_stop:
        bit 0,h
        jr z,sh_list            ; &80: the list was full, ask for the rest
        pop bc
        jp KL_ROM_DESELECT
sh_page: db &40                 ; the page show_copy wrote
shown:  db &C0

;; set_inks: HL -> 16 firmware colours (inks 0-15), then the border
set_inks:
        xor a
si1:    push af
        push hl
        ld b,(hl)
        ld c,b
        call SCR_SET_INK
        pop hl
        pop af
        inc hl
        inc a
        cp 16
        jr nz,si1
        ld b,(hl)
        ld c,b
        jp SCR_SET_BORDER

;; bounce: A = position, B = step (signed), C = least, D = most -> A = new, B = new step (E used)
bounce: ld e,a
        add a,b
        bit 7,b
        jr nz,bo_neg
        jr c,bo_turn            ; past 255
        cp d
        ret c
        ret z
        jr bo_turn
bo_neg: jr nc,bo_turn           ; below 0
        cp c
        ret nc
bo_turn:
        ld a,b
        neg
        ld b,a
        ld a,e
        add a,b
        ret

;; ---------------------------------------------------------------- frames a second
fps_reset:
        call ticks
        ld (fps_last),hl
        xor a
        ld (fps_n),a
        ret
;; fps_count: one more frame; carry (and txt_fps updated) when a second has gone by
fps_count:
        ld hl,fps_n
        inc (hl)
        call ticks
        ld de,(fps_last)
        or a
        sbc hl,de
        ld de,300
        or a
        sbc hl,de
        ccf
        ret nc                  ; under a second
        ld hl,(fps_last)
        add hl,de
        ld (fps_last),hl
        ld a,(fps_n)
        ld l,a
        ld h,0
        ld de,num_tmp
        call num5
        ld hl,(num_tmp+3)
        ld (txt_fps+5),hl
        xor a
        ld (fps_n),a
        scf
        ret
fps_last: dw 0
fps_n:  db 0
num_tmp: ds 5
txt_fps: db 7,"FPS 00 "

;; ---------------------------------------------------------------- more drawing helpers
;; box: a filled box on the V9990. HL = x, DE = y, B = w, C = h, A = colour (DE, HL kept)
box:    ld (bx_blk+8),a
        ld (bx_blk),hl
        ld (bx_blk+2),de
        ld a,b
        ld (bx_blk+4),a
        ld a,c
        ld (bx_blk+6),a
        push hl
        push de
        ld a,C_GFX_FILL
        call cmd
        ld hl,bx_blk
        ld e,10
        call opblk
        pop de
        pop hl
        ret
bx_blk: dw 0,0,0,0,0

;; cline: a line on the canvas. HL -> x1, y1, x2, y2 (a byte each), A = ink; (cl_mode) = mode
cline:  ld (cl_blk+9),a
        ld a,(hl)
        ld (cl_blk+1),a
        inc hl
        ld a,(hl)
        ld (cl_blk+3),a
        inc hl
        ld a,(hl)
        ld (cl_blk+5),a
        inc hl
        ld a,(hl)
        ld (cl_blk+7),a
        ld a,C_CPC_LINE
        call cmd
        ld hl,cl_blk
        ld e,10
        jp opblk
cl_blk:
cl_mode: db 0
        dw 0,0,0,0
        db 0

;; rand_below: C = n (1-255) -> A = a random number 0..n-1 (BC used; DE, HL kept)
rand_below:
        push hl
        push de
        call rand
        ld e,a
        ld d,0
        ld hl,0
        ld a,c
        ld b,8
rb1:    add hl,hl
        rla
        jr nc,rb2
        add hl,de
rb2:    djnz rb1
        ld a,h
        pop de
        pop hl
        ret
