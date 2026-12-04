; Display for the 4 MiB CRO test. Called from RAM with both ROMs enabled.
; Writes at #C000 go to video RAM even when a cartridge page supplies reads.
    org #a000
    jp init_screen
    jp matrix_cell
    jp final_result
    jp protocol_cell

    macro save_registers
        push af
        push bc
        push de
        push hl
    endm
    macro restore_registers
        pop hl
        pop de
        pop bc
        pop af
        ret
    endm

init_screen
    save_registers
    ld hl,crtc_registers
    ld bc,#bc00
    ld d,0
init_crtc
    ld b,#bc
    out (c),d
    ld b,#bd
    ld a,(hl)
    out (c),a
    inc hl
    inc d
    ld a,d
    cp 14
    jr nz,init_crtc

    ld bc,#7f00
    out (c),c                 ; pen 0, black
    ld a,#54
    out (c),a
    ld c,1
    out (c),c                 ; pen 1, bright white
    ld a,#4b
    out (c),a
    ld c,16
    out (c),c                 ; border, black
    ld a,#54
    out (c),a
    ld a,#82                  ; mode 2, both ROM windows active
    out (c),a
    ld bc,#df00
    ld a,#81                  ; background in cartridge page 1
    out (c),a
    ld hl,#c000
    ld de,#c000
    ld bc,#4000
    ldir
    restore_registers

; D = group (0..7), E = column (0..3), A = OK / failure / running (1..3).
matrix_cell
    save_registers
    push af
    ld l,e
    ld h,0
    ld bc,column_positions
    add hl,bc
    ld e,(hl)
    ld a,d
    add a,a
    add a,a
    ld d,a
    add a,a
    add a,d                   ; y = 67 + 12 * group
    add a,67
    ld d,a
    pop af
    call draw_status
    restore_registers

; D = 0 for absent ID or 1 for broken contact. A = status (1..3).
protocol_cell
    save_registers
    ld e,30
    bit 0,d
    jr z,protocol_positioned
    ld e,67
protocol_positioned
    ld d,162
    call draw_status
    restore_registers

draw_status
    dec a
    ld l,a
    ld h,0
    repeat 6
        add hl,hl
    rend
    ld bc,cells
    add hl,bc
    ld bc,#0808               ; each indicator is 8 bytes by 8 scanlines
    jp draw_bitmap

final_result
    save_registers
    ld hl,result_images
    ld a,(#9000)
    cp #a5
    jr z,draw_banner
    ld hl,result_images+64*9
draw_banner
    ld d,174
    ld e,4
    ld bc,#4009
    call draw_bitmap
    ld a,(#9000)
    cp #e0
    jr nz,result_done
    ld a,(#9001)
    ld d,174
    ld e,48
    call draw_hex
    ld a,(#9002)
    ld d,174
    ld e,60
    call draw_hex
result_done
    restore_registers

; Write a two-digit hex byte over the reserved space in the failure banner.
draw_hex
    push af
    push de
    repeat 4
        rrca
    rend
    call draw_digit
    pop de
    inc e
    pop af
draw_digit
    and 15
    ld l,a
    ld h,0
    add hl,hl
    add hl,hl
    add hl,hl
    ld bc,hex_digits
    add hl,bc
    ld bc,#0108
    jp draw_bitmap

; HL = packed source, D = y, E = x (bytes), B = width, C = lines.
; Screen address = #C000 + (y & 7) * #800 + (y >> 3) * 80 + x.
draw_bitmap
    push bc
    push hl
    ld a,d
    and 7
    add a,a
    add a,a
    add a,a
    or #c0
    ld h,a
    ld l,e
    ld a,d
    rrca
    rrca
    rrca
    and 31
    jr z,bitmap_positioned
    ld b,a
    ld de,80
bitmap_character_row
    add hl,de
    djnz bitmap_character_row
bitmap_positioned
    ex de,hl
    pop hl
    pop bc
bitmap_line
    push bc
    push de
    ld c,b
    ld b,0
    ldir
    pop de
    ld a,d
    add a,8
    ld d,a
    jr nc,bitmap_next_line
    ; The eighth scanline wraps to the next 80-byte character row.
    ex de,hl
    ld bc,#c050
    add hl,bc
    ex de,hl
bitmap_next_line
    pop bc
    dec c
    jr nz,bitmap_line
    ret

crtc_registers
    db 63,40,46,#8e,38,0,25,30,0,7,0,0,#30,0
column_positions
    db 15,33,49,65
cells
    incbin 'cells.bin'
    assert $-cells == 3*8*8
result_images
    incbin 'result.bin'
    assert $-result_images == 2*64*9
hex_digits
    incbin 'digits.bin'
    assert $-hex_digits == 16*8
    assert $ <= #b800
