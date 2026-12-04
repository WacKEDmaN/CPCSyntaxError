; CPC Plus / GX4000 self-test for an eight-group CRO cartridge.
; RASM: rasm diagnostic.asm -o diagnostic
; All protocol code and display routines run from RAM across group changes.

result       equ #9000         ; 00 running, A5 pass, E0 fail
group_id     equ #9001
page_id      equ #9002
page_count   equ #9003         ; little endian, counts fully checked pages
error_code   equ #9005         ; 1 group, 2 status, 3..6 tag, 7 XOR, 8 absent, 9 contact
query_group  equ #9006
query_status equ #9007
column       equ #9008
special_test equ #9009         ; 0 normal, 1 unknown-group test, 2 broken-contact test

display_init   equ #a000
display_cell   equ #a003      ; D group, E column, A state (1 OK, 2 fail, 3 busy)
display_result equ #a006
display_test   equ #a009      ; D test (0 absent, 1 broken contact), A state

    org 0
    di
    ld sp,#bff0
    ld hl,rom_program
    ld de,#8000
    ld bc,program_end-program_start
    ldir
    ld hl,#2000
    ld de,#a000
    ld bc,#1800
    ldir
    jp program_start

rom_program
    org #8000,rom_program
program_start
    xor a
    ld hl,result
    ld (hl),a
    ld de,result+1
    ld bc,special_test-result
    ldir
    call display_init
    call select_and_query

    ; A rejected ID must keep group 0, report 01 and then clear on success.
    ld a,1
    ld (special_test),a
    ld l,#fe
    call send_select
    call query
    ld c,8
    cp 1
    jp nz,failed
    ld a,b
    or a
    jp nz,failed
    call select_and_query
    ld d,0
    ld a,1
    call display_test

    ; A separate read of the cartridge breaks the contact sequence. Complete
    ; the attempted SELECT 1 and confirm the emulator still reports group 0.
    ld a,2
    ld (special_test),a
    ld a,(#133c)
    ld a,(#0038)
    ld a,(#25c4)
    ld a,(#0010)
    ld a,(#0001)
    call query
    ld c,9
    or b
    jp nz,failed
    ld d,1
    ld a,1
    call display_test
    xor a
    ld (special_test),a

next_group
    xor a
    ld (page_id),a
    ld (column),a
    call cell_busy
    call select_and_query
    call cell_ok

    ld a,1
    ld (column),a
    call cell_busy
check_tag
    call select_upper
    ld hl,#ffe0
    ld c,3
    ld a,#43
    cp (hl)
    jp nz,failed
    inc hl
    inc c
    ld a,(group_id)
    cp (hl)
    jp nz,failed
    inc hl
    inc c
    ld a,(page_id)
    cp (hl)
    jp nz,failed
    inc hl
    inc c
    ld b,a
    ld a,(group_id)
    rrca
    rrca
    rrca                      ; group (0..7) times 32
    or b
    xor #a5
    cp (hl)
    jp nz,failed

    ld hl,page_id
    inc (hl)
    ld a,(hl)
    cp 16
    jr nz,second_half
    call cell_ok
    ld a,2
    ld (column),a
    call cell_busy
    jr check_tag
second_half
    cp 32
    jr nz,check_tag
    call cell_ok

    ld a,3
    ld (column),a
    xor a
    ld (page_id),a
    call cell_busy
check_page
    call select_upper
    ld hl,#c000
    ld e,4
    ld b,0
    xor a
xor_block
    ; 16 bytes * 256 iterations * 4 blocks traverse #C000..#FFFF.
    ; The first 15 increments in each block cannot cross a 256-byte boundary.
    repeat 15
        xor (hl)
        inc l
    rend
    xor (hl)
    inc hl
    djnz xor_block
    dec e
    jr nz,xor_block
    or a
    ld c,7
    jp nz,failed
    ld hl,(page_count)
    inc hl
    ld (page_count),hl
    ld hl,page_id
    inc (hl)
    ld a,(hl)
    cp 32
    jr nz,check_page
    call cell_ok
    ld hl,group_id
    inc (hl)
    ld a,(hl)
    cp 8
    jp nz,next_group

    ; Exercise the return from group 7 to group 0 before reporting success.
    xor a
    ld (group_id),a
    ld (page_id),a
    ld (column),a
    call select_and_query
    ld a,#a5
    jr finished
failed
    ld a,c
    ld (error_code),a
    ld a,(special_test)
    or a
    jr z,failed_cell
    dec a
    ld d,a
    ld a,2
    call display_test
    jr report_failure
failed_cell
    ld a,2
    call draw_cell
report_failure
    ld a,#e0
finished
    ld (result),a
    call display_result
stopped
    halt
    jr stopped

select_upper
    ld bc,#df00
    ld a,(page_id)
    or #80
    out (c),a
    ret

select_and_query
    ; Only cartridge reads count toward the contact sequence. Fetch operands,
    ; return addresses and working variables from RAM throughout this routine.
    ld a,(group_id)
    ld l,a
    call send_select
    call query
    or a
    ld c,2
    jp nz,failed
    ld a,(group_id)
    cp b
    ld c,1
    jp nz,failed
    ret

send_select
    ld h,0
    ld a,(#133c)
    ld a,(#25c4)
    ld a,(#0010)
    ld a,(hl)
    ret

query
    ld a,(#133c)
    ld a,(#25c4)
    ld a,(#0011)
    ld a,(#0000)
    ld (query_group),a
    ld b,a
    ld a,(#0000)
    ld (query_status),a
    ret

cell_busy
    ld a,3
    jr draw_cell
cell_ok
    ld a,1
draw_cell
    push af
    ld a,(group_id)
    ld d,a
    ld a,(column)
    ld e,a
    pop af
    jp display_cell

program_end
    assert program_end < result
    assert rom_program+program_end-program_start < #2000
