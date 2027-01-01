;; ubserv.inc - Ultraboost Desktop (UBDESK.EXE) as a service: what a SymbOS program asks it for, by messages.
;;
;; It needs the program's msg (14 bytes in the transfer area), pid and app_bank, and ubsym.inc. No card, no lock: a
;; program that never touches the card itself can use it. Never between ub_lock and ub_unlock: it waits for messages.
;;
;;      call serv_find          ; carry: it is running
;;      jr c,there
;;      ld hl,desk              ; "c:\symbos\ubdesk.exe -s",0 (-s: the service alone, no window, no picture)
;;      call serv_start         ; carry: it is now
;; there: ld hl,picture         ; a path, in the transfer area or anywhere in the program's bank
;;      ld (msg+1),hl
;;      ld a,(app_bank)
;;      ld (msg+3),a
;;      ld a,SERV_WALL
;;      call serv_call          ; carry: answered: A and msg+1 the status, 0 for done
;;
;; A question's answer has its number + 8. (Without waiting: send it with RST #10 to serv_pid, look for the answer in
;; the program's own message loop. UBVIEW does.) The program should ignore a message 240: it only asks if it is there.

SERV_WALL   equ 224             ; path's address (2), bank (1): behind the desktop. -> 0, 1 no file, 2 not a picture
SERV_INFO   equ 225             ; -> 0, 1 the service's version, b0 a picture shown b1 one is there, windows free,
                                ;    the coprocessor's version (2: 2, 12)
SERV_BACK   equ 226             ; 0 the picture off, 1 on, 2 kept for the next time. -> 0, 1 there is none, or not written
SERV_OPEN   equ 227             ; path's address (2), bank (1): in a window of its own: a .UBF by UBFILM, else by UBVIEW.
                                ; -> Program_Run's status (0 started), the new program's application and process
SERV_WINDOW equ 228             ; drawings' mode (ub_surface's), how many (1, 2): a 32768 colour window for the sender.
                                ; -> 0 or 1 (no room), slot, address (3), the second's (3), the key colour
SERV_CLOSE  equ 229             ; slot: that window given back. -> 0, 1 it is not the sender's
SERV_TIDY   equ 230             ; windows of programs that are gone, given back. 1: also those in the sender's own name (it
                                ; has just started, and SymbOS gives an ended program's number out again). -> 0, how many
SERV_SHOW   equ 231             ; UBDESK's own window opened, or brought to the front. -> 0

serv_find:
        ld hl,serv_name
        ld (msg+1),hl
        ld a,(app_bank)
        ld (msg+3),a
        xor a
        ld (msg+4),a
        ld a,30                 ; Program_SharedService: search
        ld (msg),a
        call ub_system
svf_1:  ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ld a,(msg)
        cp 158
        jr nz,svf_1
        ld a,(msg+1)
        or a
        ret nz                  ; (no carry)
        ld a,(msg+9)
        ld (serv_pid),a
        scf
        ret

serv_start:
        ld (msg+1),hl
        ld a,(app_bank)
        ld (msg+3),a
        ld a,16                 ; Program_Run
        ld (msg),a
        call ub_system
svs_1:  ld a,(pid)
        ld ixl,a
        ld ixh,SYSTEM
        call ub_wait
        ld a,(msg)
        cp 144
        jr nz,svs_1
        ld a,(msg+1)
        or a
        ret nz
        ld a,(msg+9)            ; (its process: SymbOS says it at once. What is sent now waits until it looks)
        ld (serv_pid),a
        scf
        ret

serv_call:
        ld (msg),a
        add a,8
        ld (serv_want),a
svc_1:  call svc_send
        jr c,svc_2
        or a
        ret nz                  ; (it is not there: no carry)
        rst #30                 ; its queue is full: later
        jr svc_1
svc_2:  ld hl,500
        ld (serv_wait),hl
svc_3:  ld a,(pid)
        ld ixl,a
        ld a,(serv_pid)
        ld ixh,a
        ld iy,msg
        rst #18
        ld a,ixl
        rra
        jr nc,svc_4
        ld a,(serv_want)
        ld hl,msg
        cp (hl)
        jr nz,svc_3
        ld a,(msg+1)
        scf
        ret
svc_4:  rst #30
        ld hl,(serv_wait)
        dec hl
        ld (serv_wait),hl
        ld a,h
        or l
        jr nz,svc_3
        ld a,240                ; a long time: is it still there?
        ld (msg),a
        call svc_send
        jr c,svc_2
        or a
        jr z,svc_2
        or a
        ret
;; msg to the service: carry, sent; else A 0 its queue is full, 2 there is no such process
svc_send:
        ld a,(pid)
        ld ixl,a
        ld a,(serv_pid)
        ld ixh,a
        ld iy,msg
        rst #10
        ld a,ixl
        cp 1
        scf
        ret z
        or a
        ret

serv_name: db "Ultraboost D"    ; (the first 12 letters of its name)
serv_pid:  db 0
serv_want: db 0
serv_wait: dw 0
