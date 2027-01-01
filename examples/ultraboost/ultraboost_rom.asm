;; ultraboost_rom.asm - the Ultraboost card's own background ROM
;;
;; Built into the card (firmware/roms/05_ultraboost.rom). ROM 5, because the 464's
;; firmware only looks for background ROMs 1-7 (Firmware Guide, KL ROM WALK &BCCB), 7 is
;; AMSDOS and the M4 board uses 6. Rename the .rom file to move it.
;;
;; RSXs:
;;   |HELP[,"name"]     every command, or one's help (the text is on the card)
;;   |UB                 card information
;;   |ROMS               list the ROM numbers the card serves (* = built in)
;;   |ROMLOAD,n,addr     copy 16K from RAM at addr (&4000-&8000) into card ROM n
;;   |ROMOFF,n           the card stops serving ROM n
;;
;; Coprocessor, drawing on the V9990 (GFX9000) screen. Colours are V9990 dot values; |GFX
;; sets B1, 256x212, 8 bits a dot as G3 R3 B2 (e.g. &E0 green, &1C red, &03 blue, &FF white):
;;   |GFX[,0]            V9990 on in B1 (and clear it); |GFX,0 turns its display off;
;;                       |GFX,16: B1 at 16 bits a dot (BD16: G5 R5 B5, 32768 colours; HDMI shows them all)
;;   |GBUF,1             double buffer: moving objects and models draw into the hidden page,
;;                       everything else into both; |GBUF,2: everything into the hidden page;
;;                       |GBUF,0 back to one page
;;   |GFLIP              show the page just drawn (double buffered), and wait until it is on
;;                       screen: once a frame, after |GOBJS / |GMODEL. One page: just the wait
;;   |GCLS,c             clear to colour c
;;   |SCREEN,n[,o]       the HDMI output shows n: 0 the V9990 (from power-on and each reset), 1 the CPC's screen; o: 0 720x576 50 Hz, 1 640x480 60 Hz, 2 800x600 60 Hz, 3 1280x720 50 Hz, 4 the same, a slower signal
;;   |ASPECT,s[,1]       the HDMI picture's shape: 0 4:3 (all the height), 1 16:9, 2 exact dots; ,1: kept in flash, with the output
;;   |GPLOT,x,y,c        |GLINE,x1,y1,x2,y2,c
;;   |GBOX,x,y,w,h,c     filled box          |GRECT,x,y,w,h,c   outline
;;   |GCIRCLE,x,y,r,c    |GDISC,x,y,r,c (filled)
;;   |GTRI,x1,y1,x2,y2,x3,y3,c   filled triangle
;; Coprocessor, drawing for the CPC's own screen, in the current mode. Pixels count from the
;; top left (mode 1: 320x200). The drawing goes into a card ROM ("canvas"); |CSHOW copies it
;; to the screen (LDIR from the ROM at &C000 to the RAM under it):
;;   |CANVAS,rom         use card ROM `rom` as the canvas (mapped if needed). Call it again
;;                       after the screen scrolls (it takes the screen offset now)
;;   |CCLS               clear the canvas
;;   |CPLOT,x,y,ink      |CLINE,x1,y1,x2,y2,ink      |CBOX,x,y,w,h,ink (filled)
;;   |CSHOW[,m]          copy the canvas to the screen. m = 0 (or none): all 16K to the screen
;;                       shown; 2: only the bytes changed since the last |CSHOW,2; 1: double
;;                       buffer - the changed bytes into the hidden screen (&4000 or &C000),
;;                       then the CRTC switches to it in the frame flyback: no flicker.
;;                       |CSHOW,1 needs MEMORY &3FFF (the screen at &4000)
;; Text, on either screen, in the style |TSTYLE sets (font 0-7, size 1-8, background or -1
;; for none; at the start font 0, size 1, no background):
;;   |TSTYLE,font,size[,bg]
;;   |GTEXT,x,y,colour,"text"   |CTEXT,x,y,ink,"text"   (CHR$(13) starts a new line)
;;   |FONTGET,n          copy the CPC's own characters into card font n (1-7)
;;   |FONTSAVE,n         keep card font n in the card's flash (it is back at power-on)
;; Sprites (up to 64 shapes, 64x64 dots) and moving objects (0-15) that put back what they hid:
;;   |SDEF,id,w,h[,key]  a new shape, all see-through (key = the see-through value, 255)
;;   |SROW,id,row,"..12.." a row: "." see-through, a hex digit = the value |SMAP gave it
;;   |SMAP,digit,value   (at the start each digit stands for itself: CPC inks 0-15)
;;   |GSPR,id,x,y        |CSPR,id,x,y      put a shape on the V9990 / the canvas
;;   |OBJ,n,id,x,y       object n is shape id at x,y (id -1 takes it away)
;;   |GOBJS              |COBJS            move all the objects on the V9990 / the canvas
;;   |HIT,a,b,@r         r = 1 when objects a and b overlap, else 0
;;   |OVEL,n,dx,dy[,x0,y0,x1,y1]  object n moves by itself: dx,dy each |GOBJS / |COBJS,
;;                       bouncing inside x0..x1, y0..y1 (no box: it goes on). 0,0 stops it
;;   |OPOS,n,@x%,@y%     where object n is now
;; Escape-time fractals (Mandelbrot to start with), computed on the card while the CPC goes on:
;;   |MRESET             the whole set
;;   |GMANDEL[,iter]     |CMANDEL[,iter]   draw it on the V9990 / the canvas (64 iterations)
;;   |MZOOM,x,y,f        centre on dot x,y of the last picture; f 32 = 2x in, 8 = 2x out
;;   |MVIEW,@x!,@y!,@w!  the centre and the width now (real variables)
;;   |FRACTAL,type[,kr,ki]  the formula: 0 Mandelbrot, 1 Julia (constant kr + ki i, 1/256ths),
;;                       2 Burning Ship, 3 Tricorn, 4 cubic; then its whole picture
;; 3D wireframe models, kept and drawn by the card (one call a frame turns, projects and
;; draws a model, and takes its last drawing away first):
;;   |MDEF,id,nv,ne,@v%(0),@e%(0)  model id (0-15): nv vertices x,y,z (-128..127) from the
;;                       integer array v%, ne edges (two vertex numbers each) from e%
;;   |GMODEL,id,ax,ay,az,x,y,size,colour[,bg]   on the V9990: turned by ax, ay, az (0-255 =
;;                       a full turn), centred at x,y, 128 model units = size dots; the last
;;                       drawing is drawn again in bg (0) first
;;   |CMODEL,id,ax,ay,az,x,y,size,ink[,bg]      the same on the canvas, in the screen mode now
;; Coprocessor maths. The result goes into a SIMPLE integer or real variable (@r% or @r!,
;; not an array element), in BASIC's own format for that type. A result that does not fit an
;; integer gives "Overflow"; the variable is then left as it was.
;;   |CSIN,angle,@r      sine x 255, angle 0-255 = a full turn (-255..255)
;;   |CCOS,angle,@r      cosine x 255
;;   |CATN,y,x,@r        the angle of (x, y), 0-255
;;   |CMUL,a,b,@r        a * b (up to 1073741824: use a real)
;;   |CDIV,a,b,@r        a / b (a real gives the fraction; an integer is rounded as BASIC rounds)
;;   |CSQR,n,@r          the square root of n (n >= 0)
;;   |COPRO              coprocessor version and status
;; Card ports (firmware/src/rom.h): &FF50 ROM number, &FF51/&FF52 offset, &FF53 data
;; (auto-increments), &FF54 command (1 MAP, 2 UNMAP), &FF55 status (b0 mapped,
;; b1 failed, b2 built in), &FF56 free slots, &FF57 slots, &FF5F card ID (&55).
;; Coprocessor (firmware/src/copro.h): &FF40 command, &FF41 operands, &FF42 results,
;; &FF43 status (b0 BUSY, b1 READY). V9990: &FF63 register data, &FF64 register select.
;;
;; Workspace: init takes WS_SIZE bytes below HIMEM; the Kernel gives its address in IY to
;; every RSX (Firmware Guide: a background ROM's upper data area).
;;   IY+0          canvas ROM number (&FF = none)
;;   IY+1          maths: how the inputs are sent;  IY+2: the result format;  IY+3/4: @r
;;   IY+5          the screen page shown (&C0 or &40);  IY+6: |CSHOW's target page
;;   IY+7          text font;  IY+8: text size;  IY+9/10: text background (&FFFF = none)
;;   IY+16..       |CSHOW's copy routine, run from RAM (it pages the canvas ROM over this one)
;;
;; Build: tools/rasm.exe ultraboost_rom.asm -amper -ob ../firmware/roms/05_ultraboost.rom

TXT_OUTPUT        equ &BB5A     ; A = character; all registers kept
KM_WAIT_CHAR      equ &BB06     ; out A = the next character (ESC &FC)
KL_CURR_SELECTION equ &B912     ; A = ROM number of the current upper ROM
KM_TEST_KEY       equ &BB1E     ; A = key number -> NZ while it is down
TXT_GET_WINDOW    equ &BB69     ; out H, D = left, right column; L, E = top, bottom row (physical)
TXT_CLEAR_WINDOW  equ &BB6C
TXT_GET_CURSOR    equ &BB78     ; out H, L = column, row (logical, from 1); A = the roll count
TXT_GET_PEN       equ &BB93     ; out A = ink
TXT_GET_PAPER     equ &BB99     ; out A = ink
SCR_GET_INK       equ &BC35     ; A = ink -> B, C = its two firmware colours
IND_WRITE_CHAR    equ &BDD3     ; indirections: TXT WRITE CHAR (A = char, H, L = column, row)
IND_OUT_ACTION    equ &BDD9     ;   TXT OUT ACTION (A = a character or control code)
IND_MODE_CLEAR    equ &BDEB     ;   SCR MODE CLEAR
KL_ROM_SELECT     equ &B90F     ; C = ROM: select and enable it; out C = old ROM, B = old state
KL_ROM_DESELECT   equ &B918     ; C, B as KL ROM SELECT returned them
SCR_GET_LOCATION  equ &BC0B     ; out A = screen base (high byte), HL = screen offset
KM_WAIT_KEY       equ &BB18     ; out A = the key
SCR_RESET         equ &BC02     ; the default colours, mode 1's
CAS_IN_OPEN       equ &BC77
CAS_IN_CLOSE      equ &BC7A
CAS_IN_DIRECT     equ &BC83
SCR_GET_MODE      equ &BC11     ; out A = screen mode

WS_SIZE     equ 362
WS_CANVAS   equ 0
WS_KIND     equ 1
WS_FMT      equ 2
WS_VAR      equ 3
WS_PAGE     equ 5
WS_DEST     equ 6
WS_FONT     equ 7
WS_SCALE    equ 8
WS_BG       equ 9
;; (iy+d) takes d as signed: every field read that way sits below 128
WS_INTON    equ 11              ; 1: |GINT's handler is at &003B
WS_CONON    equ 12              ; 1: |GCON's hooks are in
WS_ROLL     equ 13              ; the console: the roll count before the text action
WS_INACT    equ 14              ; 1: inside TXT OUT ACTION
WS_PEND     equ 15              ; control code parameters still to come
WS_CTL      equ 16              ; the control code they are for
WS_DONE     equ 17              ; the control code this action completed (&FF none)
WS_TMP      equ 18
WS_ROMNO    equ 19              ; this ROM's number (the hooks' far calls)
WS_WIN      equ 20              ; the window: left, right, top, bottom (physical)
WS_INT      equ 28              ; |GINT's interrupt handler (int_tmpl, patched): 38 bytes
WS_VSIZE    equ 66              ; |VSIZE: the vectors' size (0 = 3)
WS_VD       equ 67              ; the maths RSXs: the vector size now
WS_FN       equ 68              ;   the function (b7: a one-number result as an integer)
WS_VMT      equ 69              ;   the descriptor (2 bytes)
WS_N        equ 71              ;   the parameter count
WS_BS       equ 72              ;   parts: where the next ones come from (2)
WS_BD       equ 74              ;   where they go (2)
WS_BN       equ 76              ;   how many are left (2)
WS_BY       equ 78              ;   MPROJ's y%; TEXLOAD's part (2)
WS_K        equ 80              ;   this part's count; TEXLOAD's address top byte
WS_CODEK    equ 82              ; the routine at WS_CODE: 0 none, 1 show_dirty, 2 show_full
WS_CODE     equ 83              ; |CSHOW's copy routine (show_full or show_dirty)
WS_HOOKS    equ 202             ; |GCON's 4 hook stubs, HOOK_SIZE bytes each (reached by IX)
HOOK_SIZE   equ 35
        assert WS_INT+38 <= WS_CODE
WS_PFX      equ WS_HOOKS+4*HOOK_SIZE    ; IND OUT ACTION's prefix (pfx_tmpl)
        assert WS_PFX+20 <= WS_SIZE
MC_WAIT_FLYBACK equ &BD19
TXT_GET_MATRIX  equ &BBA5       ; A = character -> HL = its 8 bytes (maybe in the lower ROM)
KL_L_ROM_ENABLE equ &B906       ; out A = the ROM state before
KL_ROM_RESTORE  equ &B90C       ; A = a ROM state
KL_FAR_PCHL     equ &001B       ; calls HL with the ROMs as C says (&FF: both off), then as they were

P_ROM_NUM   equ &FF50
P_ROM_LO    equ &FF51
P_ROM_DATA  equ &FF53
P_ROM_CMD   equ &FF54
P_ROM_STAT  equ &FF55
P_ROM_FREE  equ &FF56
P_ROM_SLOTS equ &FF57
P_CARD_ID   equ &FF5F

CMD_MAP     equ 1
CMD_UNMAP   equ 2

P_COPRO_CMD  equ &FF40
P_COPRO_DATA equ &FF41
P_COPRO_RES  equ &FF42
P_COPRO_STAT equ &FF43
P_V9990_DATA equ &FF63
P_V9990_VRAM equ &FF60
P_V9990_STAT equ &FF65
P_V9990_PAL  equ &FF61
P_V9990_SEL  equ &FF64
P_V9990_SYS  equ &FF67

;; coprocessor opcodes (firmware/src/copro.h)
C_VERSION   equ &01
C_VIEWPORT  equ &03
C_CPC_FILL  equ &07
C_CPC_LINE  equ &0B
C_CPC_BOX   equ &0C
C_CPC_MA    equ &0D
C_CPC_CANVAS equ &0E
C_FORMAT    equ &0F
C_MUL16S    equ &14
C_SIN       equ &20
C_FONT_WRITE equ &90
C_FONT_SAVE equ &91
C_GTEXT     equ &92
C_CTEXT     equ &93
C_SPR_DEF   equ &98
C_SPR_ROW   equ &99
C_SPR_MAP   equ &9A
C_SPR_PUT   equ &9B
C_OBJ_SET   equ &9C
C_OBJ_DRAW  equ &9D
C_OBJ_HIT   equ &9E
C_OBJ_VEL   equ &9F
C_OBJ_POS   equ &A4
C_M_RESET   equ &A0
C_FRACTAL_SET equ &A6             ; type kr ki: the fractal |GMANDEL draws
C_HELP      equ &16             ; part width n name -> len(2), len bytes of help (the card's flash)
C_M_ZOOM    equ &A1
C_M_DRAW    equ &A2
C_M_GET     equ &A3
C_DIRTY     equ &A8
C_MODEL_DEF equ &B0
C_DRAW_RESET equ &AE
C_DRAW_MODE equ &AD
C_GFX_FLIP  equ &AB
C_GFX_DBUF  equ &AC
C_MODEL_DRAW equ &B1
C_MUL32     equ &11
C_MODEL_FACES equ &B2
C_SCROLL    equ &B8
C_P_SETUP   equ &C0
C_P_SHAPE   equ &C1
C_P_NAMES   equ &C2
C_P_FILL    equ &C3
C_P_TEXT    equ &C4
C_H_SHAPE   equ &C5
C_H_SPR     equ &C6
C_H_HIT     equ &C7
C_H_VEL     equ &CD
C_SPR_GRAB  equ &A5
C_H_MOVE    equ &CE
C_CON_SET   equ &C8
C_CON_CHAR  equ &C9
C_CON_SCROLL equ &CA
C_CON_CLEAR equ &CB
P_V9990_IRQ equ &FF66
C_COS       equ &21
C_ATAN2     equ &22
C_FP_DIV    equ &24
C_FP_SQRT   equ &25

ST_OVF      equ &04             ; STATUS bits
ST_DIV0     equ &08
ST_DATA     equ &40
ST_HIGH     equ &10             ; the command queue over 7/8 full
FMT_RAW     equ 0               ; result formats (copro.h COPRO_FMT_*)
FMT_INT     equ 1
FMT_REAL    equ 2
C_TRI_FLAT  equ &40
C_GFX_FILL  equ &50
C_GFX_CLS   equ &52
C_GFX_LINE  equ &53
C_GFX_PIXEL equ &55
C_GFX_RECT  equ &56
C_GFX_CIRCLE equ &57
C_GFX_DISC  equ &58
C_VMATH     equ &18             ; the maths engine
C_CONFIG    equ &2C             ; the card's settings
C_CONFIG_GET equ &2D
C_GFX_GET   equ &2E
C_RT_PROG   equ &2F             ; the raytracer
C_RT_TARGET equ &29
C_RT_SCENE  equ &1D
C_RT_DRAW   equ &1E
C_HDMI      equ &2B             ; shape keep: the HDMI picture's shape
C_SCREEN    equ &15             ; screen output: what the HDMI output shows
C_MEM_WRITE equ &80
C_SONG_PLAY equ &82
C_SONG_STOP equ &83
C_SONG_STAT equ &84
C_SONG_SPACE equ &86
C_SCOPE     equ &87             ; kind x y w h (2 each): the sound drawn on the V9990
C_BUS_PUT   equ &E8             ; card(3) cpc(2) n(2) bank -> 1 byte, 0 done
C_BUS_GET   equ &E9
C_BUS_FILL  equ &EA             ; cpc(2) n(2) value bank -> 1 byte
C_BUS_SHOW  equ &EC             ; how page -> 1 byte: 0 done, else the Z80 does it
C_BUS_LOOK  equ &EB             ; -> 1 byte, then 1: banked RAM
P_OPL4_FM   equ &FFC4           ; the OPL4: register (+1 its data); +2, +3 the second bank
P_OPL4_WAVE equ &FF7E           ; its sample part: register (+1 its data)
C_TEX_DEF   equ &B4             ; textures
C_TEX_GRAB  equ &B5
C_MODEL_UV  equ &B3
C_TRI_PERSP equ &48

        org &C000

;; ---------------------------------------------------------------- header
        db 1                    ; background ROM
        db 0, 1, 0              ; mark 0, version 1, modification 0
        dw name_table
        jp init                 ; one jump per name, in the same order
        jp rsx_obj
        jp rsx_gobjs
        jp rsx_cobjs
        jp rsx_gmodel
        jp rsx_cmodel
        jp rsx_bmodel
        jp rsx_sgrab
        jp rsx_keys
        jp rsx_gflip
        jp rsx_gwait
        jp rsx_waitkey
        jp rsx_vsync
        jp rsx_hit
        jp rsx_hhit
        jp rsx_hmove
        jp rsx_hspr
        jp rsx_hvel
        jp rsx_gplot
        jp rsx_gtest
        jp rsx_cplot
        jp rsx_gline
        jp rsx_cline
        jp rsx_gbox
        jp rsx_cbox
        jp rsx_grect
        jp rsx_gcls
        jp rsx_ccls
        jp rsx_gtext
        jp rsx_ctext
        jp rsx_tstyle
        jp rsx_cshow
        jp rsx_bput
        jp rsx_bget
        jp rsx_bfill
        jp rsx_glist
        jp rsx_gscroll
        jp rsx_gtri
        jp rsx_gdisc
        jp rsx_gcircle
        jp rsx_gspr
        jp rsx_cspr
        jp rsx_ovel
        jp rsx_opos
        jp rsx_gptri
        jp rsx_cmul
        jp rsx_cdiv
        jp rsx_csin
        jp rsx_ccos
        jp rsx_csqr
        jp rsx_catn
        jp rsx_mident
        jp rsx_mrot
        jp rsx_mmul
        jp rsx_mtrans
        jp rsx_mscale
        jp rsx_mxform
        jp rsx_mxformn
        jp rsx_mproj
        jp rsx_vadd
        jp rsx_vsub
        jp rsx_vmul
        jp rsx_vscale
        jp rsx_vdot
        jp rsx_vcross
        jp rsx_vlen
        jp rsx_vnorm
        jp rsx_vlerp
        jp rsx_vdist
        jp rsx_mrotv
        jp rsx_qrot
        jp rsx_qmul
        jp rsx_qslerp
        jp rsx_qmat
        jp rsx_atan2
        jp rsx_hypot
        jp rsx_clamp
        jp rsx_lerp
        jp rsx_smooth
        jp rsx_fmod
        jp rsx_wrap
        jp rsx_asin
        jp rsx_acos
        jp rsx_vrefl
        jp rsx_vangle
        jp rsx_vproj
        jp rsx_vmin
        jp rsx_vmax
        jp rsx_mlook
        jp rsx_mpersp
        jp rsx_minv
        jp rsx_mtransp
        jp rsx_mortho
        jp rsx_mdet
        jp rsx_mxdir
        jp rsx_meuler
        jp rsx_qaxis
        jp rsx_qconj
        jp rsx_qeuler
        jp rsx_rayplane
        jp rsx_raytri
        jp rsx_raysph
        jp rsx_plane
        jp rsx_trinorm
        jp rsx_bary
        jp rsx_pdist
        jp rsx_sphhit
        jp rsx_boxhit
        jp rsx_gmandel
        jp rsx_cmandel
        jp rsx_mzoom
        jp rsx_mview
        jp rsx_ptile
        jp rsx_pfill
        jp rsx_ptext
        jp rsx_pshape
        jp rsx_hshape
        jp rsx_ppal
        jp rsx_pmode
        jp rsx_mreset
        jp rsx_gframes
        jp rsx_gview
        jp rsx_gbuf
        jp rsx_texgrab
        jp rsx_mtex
        jp rsx_vsize
        jp rsx_gfx
        jp rsx_canvas
        jp rsx_sdef
        jp rsx_srow
        jp rsx_smap
        jp rsx_mdef
        jp rsx_mfaces
        jp rsx_gint
        jp rsx_gcon
        jp rsx_screen
        jp rsx_aspect
        jp rsx_cfg
        jp rsx_cfgget
        jp rsx_cfgsave
        jp rsx_vreg
        jp rsx_vget
        jp rsx_vpal
        jp rsx_vpoke
        jp rsx_vpeek
        jp rsx_romnew
        jp rsx_rompoke
        jp rsx_rompeek
        jp rsx_rtrace
        jp rsx_rtstat
        jp rsx_inks
        jp rsx_reset
        jp rsx_mcrun
        jp rsx_texload
        jp rsx_fontget
        jp rsx_fontsave
        jp rsx_copro
        jp rsx_ub
        jp rsx_roms
        jp rsx_romload
        jp rsx_romoff
        jp rsx_fractal
        jp rsx_help
        jp rsx_opl
        jp rsx_opw
        jp rsx_fmins
        jp rsx_fmnote
        jp rsx_songput
        jp rsx_song
        jp rsx_songoff
        jp rsx_songget
        jp rsx_bus
        jp rsx_scope

name_table:
        str "ULTRABOOST"        ; str: bit 7 set on the last character
        ;; BASIC looks a name up on every call, about 65 us for each name before it: the ones
        ;; a loop calls most come first (the drawing, the objects, then the maths), setup last
        str "OBJ"
        str "GOBJS"
        str "COBJS"
        str "GMODEL"
        str "CMODEL"
        str "BMODEL"
        str "SGRAB"
        str "KEYS"
        str "GFLIP"
        str "GWAIT"
        str "WAITKEY"
        str "VSYNC"
        str "HIT"
        str "HHIT"
        str "HMOVE"
        str "HSPR"
        str "HVEL"
        str "GPLOT"
        str "GTEST"
        str "CPLOT"
        str "GLINE"
        str "CLINE"
        str "GBOX"
        str "CBOX"
        str "GRECT"
        str "GCLS"
        str "CCLS"
        str "GTEXT"
        str "CTEXT"
        str "TSTYLE"
        str "CSHOW"
        str "BPUT"
        str "BGET"
        str "BFILL"
        str "GLIST"
        str "GSCROLL"
        str "GTRI"
        str "GDISC"
        str "GCIRCLE"
        str "GSPR"
        str "CSPR"
        str "OVEL"
        str "OPOS"
        str "GPTRI"
        str "CMUL"
        str "CDIV"
        str "CSIN"
        str "CCOS"
        str "CSQR"
        str "CATN"
        str "MIDENT"
        str "MROT"
        str "MMUL"
        str "MTRANS"
        str "MSCALE"
        str "MXFORM"
        str "MXFORMN"
        str "MPROJ"
        str "VADD"
        str "VSUB"
        str "VMUL"
        str "VSCALE"
        str "VDOT"
        str "VCROSS"
        str "VLEN"
        str "VNORM"
        str "VLERP"
        str "VDIST"
        str "MROTV"
        str "QROT"
        str "QMUL"
        str "QSLERP"
        str "QMAT"
        str "ATAN2"
        str "HYPOT"
        str "CLAMP"
        str "LERP"
        str "SMOOTH"
        str "FMOD"
        str "WRAP"
        str "ASIN"
        str "ACOS"
        str "VREFL"
        str "VANGLE"
        str "VPROJ"
        str "VMIN"
        str "VMAX"
        str "MLOOK"
        str "MPERSP"
        str "MINV"
        str "MTRANSP"
        str "MORTHO"
        str "MDET"
        str "MXDIR"
        str "MEULER"
        str "QAXIS"
        str "QCONJ"
        str "QEULER"
        str "RAYPLANE"
        str "RAYTRI"
        str "RAYSPH"
        str "PLANE"
        str "TRINORM"
        str "BARY"
        str "PDIST"
        str "SPHHIT"
        str "BOXHIT"
        str "GMANDEL"
        str "CMANDEL"
        str "MZOOM"
        str "MVIEW"
        str "PTILE"
        str "PFILL"
        str "PTEXT"
        str "PSHAPE"
        str "HSHAPE"
        str "PPAL"
        str "PMODE"
        str "MRESET"
        str "GFRAMES"
        str "GVIEW"
        str "GBUF"
        str "TEXGRAB"
        str "MTEX"
        str "VSIZE"
        str "GFX"
        str "CANVAS"
        str "SDEF"
        str "SROW"
        str "SMAP"
        str "MDEF"
        str "MFACES"
        str "GINT"
        str "GCON"
        str "SCREEN"
        str "ASPECT"
        str "CFG"
        str "CFGGET"
        str "CFGSAVE"
        str "VREG"
        str "VGET"
        str "VPAL"
        str "VPOKE"
        str "VPEEK"
        str "ROMNEW"
        str "ROMPOKE"
        str "ROMPEEK"
        str "RTRACE"
        str "RTSTAT"
        str "INKS"
        str "RESET"
        str "MCRUN"
        str "TEXLOAD"
        str "FONTGET"
        str "FONTSAVE"
        str "COPRO"
        str "UB"
        str "ROMS"
        str "ROMLOAD"
        str "ROMOFF"
        str "FRACTAL"
        str "HELP"
        str "OPL"
        str "OPW"
        str "FMINS"
        str "FMNOTE"
        str "SONGPUT"
        str "SONG"
        str "SONGOFF"
        str "SONGGET"
        str "BUS"
        str "SCOPE"
        db 0

;; ---------------------------------------------------------------- |HELP[,"name"]
;; The help is on the card, in its flash (CMD_HELP): with no name every command by topic, with a
;; name (a bar and any case allowed; on a 464 @n$) that command's: what it does, its parameters,
;; an example. The card wraps it to the window and sends it 512 bytes a request; it is shown a
;; window at a time (a key for more, ESC stops: the rest of the part is read and dropped).
;; The maths RSXs' workspace is used: WS_BS the name, WS_BD its length, WS_BD+1 the part,
;; WS_BN the width, WS_BN+1 lines shown, WS_BY+1 lines a window, WS_K this part's length.
rsx_help:
        ld hl,0
        ld c,0
        or a
        jr z,hp_go
        cp 1
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)             ; the string's descriptor
        ld c,(hl)               ; its length
        inc hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = its characters
hp_go:  ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        ld (iy+WS_BD),c
        ld (iy+WS_BD+1),0       ; part 0
        call TXT_GET_WINDOW
        ld a,d
        sub h
        inc a
        ld (iy+WS_BN),a         ; the window's width
        ld a,e
        sub l
        ld (iy+WS_BY+1),a       ; its height - 1: a pause after that many lines
        ld (iy+WS_BN+1),0
hp_part:
        ld a,C_HELP
        call command
        ld a,(iy+WS_BD+1)
        call operand            ; the part
        ld a,(iy+WS_BN)
        call operand            ; the width
        ld a,(iy+WS_BD)
        call operand            ; the name's length
        ld e,a
        ld l,(iy+WS_BS)
        ld h,(iy+WS_BS+1)
hp_name:
        ld a,e
        or a
        jr z,hp_wait
        ld a,(hl)
        call operand
        inc hl
        dec e
        jr hp_name
hp_wait:
        call wait_idle
        ld bc,P_COPRO_RES
        in e,(c)
        in d,(c)                ; DE = this part's length
        ld (iy+WS_K),e
        ld (iy+WS_K+1),d
        ld a,d
        or e
        ret z                   ; no more
hp_char:
        in a,(c)
        call TXT_OUTPUT
        cp 10
        jr nz,hp_next
        inc (iy+WS_BN+1)
        ld a,(iy+WS_BN+1)
        cp (iy+WS_BY+1)
        jr c,hp_next
        ld (iy+WS_BN+1),0       ; a window full: wait for a key
        push bc
        push de
        ld hl,msg_more
        call print_str
        call KM_WAIT_CHAR
        push af
        ld hl,msg_unmore
        call print_str
        pop af
        pop de
        pop bc
        cp &FC
        jr z,hp_esc
hp_next:
        dec de
        ld a,d
        or e
        jr nz,hp_char
        ld a,(iy+WS_K+1)        ; a whole part (512): there may be more
        cp 2
        ret nz
        inc (iy+WS_BD+1)
        jr hp_part
hp_esc: dec de                  ; ESC: the rest of this part read and dropped
hp_drop:
        ld a,d
        or e
        ret z
        in a,(c)
        dec de
        jr hp_drop
msg_more:   db "-- more (a key; ESC stops) --",0
msg_unmore: db 13,"                             ",13,0

;; ---------------------------------------------------------------- init
;; KL ROM WALK: DE = first usable byte, HL = last usable byte. WS_SIZE bytes are taken
;; from the top (the upper data area, HL+1 after the move); DE goes back unchanged.
init:
        push de
        push hl
        ld bc,P_CARD_ID         ; the CPC booted (a hard or a soft reset): the card's V9990,
        ld a,&A5                ; coprocessor and HDMI start again, the start-up screen plays
        out (c),a
        ld hl,msg_sign
        call print_str
        ld bc,P_ROM_FREE
        in a,(c)
        call print_dec
        ld hl,msg_sign2
        call print_str
        pop hl
        pop de
        ld bc,WS_SIZE
        or a
        sbc hl,bc               ; the data area is HL+1 .. HL+WS_SIZE
        push de
        push hl
        inc hl
        ex de,hl                ; DE = the data area
        push de
        ld h,d
        ld l,e
        inc de
        ld (hl),0
        ld bc,WS_SIZE-1
        ldir                    ; all 0
        pop de
        ld hl,ws_start
        ld bc,ws_start_end-ws_start
        ldir
        pop hl
        pop de
        scf
        ret
;; the workspace's first bytes after a reset
ws_start:
        db &FF                  ; WS_CANVAS: none
        db 0, 0, 0, 0           ; maths
        db &C0, &C0             ; WS_PAGE, WS_DEST: the firmware's screen at &C000
        db 0, 1                 ; WS_FONT 0, WS_SCALE 1
        dw &FFFF                ; WS_BG: no background
ws_start_end:

;; ---------------------------------------------------------------- |UB
rsx_ub:
        ld hl,msg_ub1
        call print_str
        ld bc,P_CARD_ID
        in a,(c)
        call print_hex
        ld hl,msg_ub2
        call print_str
        ld bc,P_ROM_SLOTS
        in a,(c)
        call print_dec
        ld hl,msg_ub3
        call print_str
        ld bc,P_ROM_FREE
        in a,(c)
        call print_dec
        ld hl,msg_ub4
        call print_str
        call KL_CURR_SELECTION
        call print_dec
        ld hl,msg_crlf
        jp print_str

;; ---------------------------------------------------------------- |ROMS
;; Asks the card about every ROM number 0-255. D = the number (print_dec keeps DE).
rsx_roms:
        ld hl,msg_roms
        call print_str
        ld d,0
roms_loop:
        ld bc,P_ROM_NUM
        out (c),d
        ld bc,P_ROM_STAT
        in a,(c)
        bit 0,a
        jr z,roms_next
        push af
        ld a,d
        call print_dec
        pop af
        bit 2,a
        jr z,roms_space
        ld a,"*"
        call TXT_OUTPUT
roms_space:
        ld a," "
        call TXT_OUTPUT
roms_next:
        inc d
        jr nz,roms_loop
        ld hl,msg_roms_end
        jp print_str

;; ---------------------------------------------------------------- |ROMLOAD,n,addr
;; IX+0 = addr (the last parameter), IX+2 = n. The 16K is read from RAM, so it must be
;; below &C000 (this ROM is paged in over &C000-&FFFF): addr = &4000..&8000.
rsx_romload:
        cp 2
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        ld a,h
        cp &40
        jp c,err_addr           ; below &4000
        cp &80
        jr c,rl_addr_ok         ; &4000-&7FFF
        jp nz,err_addr          ; &8100 and up
        ld a,l
        or a
        jp nz,err_addr          ; &8001-&80FF
rl_addr_ok:
        ld e,(ix+2)             ; ROM number
        call KL_CURR_SELECTION
        cp e
        jp z,err_self           ; would overwrite the code that is running
        ld bc,P_ROM_NUM
        out (c),e
        ld bc,P_ROM_CMD
        ld a,CMD_MAP
        out (c),a
        ld bc,P_ROM_STAT
        in a,(c)
        bit 1,a
        jp nz,err_full
        ld bc,P_ROM_LO          ; offset 0
        xor a
        out (c),a
        inc c                   ; &FF52
        out (c),a
        inc c                   ; &FF53, data
        ld de,16384
        call out_block
        ld hl,msg_loaded
        jp print_str

;; ---------------------------------------------------------------- |ROMOFF,n
rsx_romoff:
        cp 1
        jp nz,err_params
        ld a,(ix+0)
        ld bc,P_ROM_NUM
        out (c),a
        ld bc,P_ROM_CMD
        ld a,CMD_UNMAP
        out (c),a
        ld hl,msg_off
        jp print_str

;; ================================================================ coprocessor
;; first_param: A = the number of parameters. Out: HL = the first one typed (IX+2*(A-1)).
first_param:
        push ix
        pop hl
        or a
        ret z
        dec a
        add a,a
        ld c,a
        ld b,0
        add hl,bc
        ret

;; send_words: HL = a parameter (as first_param gives), E = how many to send, in the
;; order they were typed, as 16-bit operands. Out: HL = the next parameter.
send_words:
        ld bc,P_COPRO_DATA
sw_loop:
        ld a,(hl)
        out (c),a               ; low byte
        inc hl
        ld a,(hl)
        out (c),a               ; high byte
        dec hl
        dec hl
        dec hl                  ; the parameter typed after it
        dec e
        jr nz,sw_loop
        ret

;; command: A = opcode
command:
        ld bc,P_COPRO_CMD
        out (c),a
        ret

;; operand: A = one operand byte
operand:
        ld bc,P_COPRO_DATA
        out (c),a
        ret

;; wait_idle: until the coprocessor has run everything queued (STATUS b0 BUSY clear)
wait_idle:
        ld bc,P_COPRO_STAT
wi_loop:
        in a,(c)
        rra
        jr c,wi_loop
        ret

;; words_cmd: D = opcode, E = the parameter count it needs; A = the count given.
;; Sends the opcode and every parameter as a 16-bit operand.
words_cmd:
        cp e
        jp nz,err_params
        call first_param
        ld a,d
        call command
        jr send_words

rsx_gcls:    ld de,C_GFX_CLS*256+1
             jr words_cmd
rsx_gplot:   ld de,C_GFX_PIXEL*256+3
             jr words_cmd
rsx_gline:   ld de,C_GFX_LINE*256+5
             jr words_cmd
rsx_gbox:    ld de,C_GFX_FILL*256+5
             jr words_cmd
rsx_grect:   ld de,C_GFX_RECT*256+5
             jr words_cmd
rsx_gcircle: ld de,C_GFX_CIRCLE*256+4
             jr words_cmd
rsx_gdisc:   ld de,C_GFX_DISC*256+4
             jr words_cmd
rsx_gtri:    ld de,C_TRI_FLAT*256+7
             jr words_cmd

;; ---------------------------------------------------------------- |SCREEN,n[,o]
;; What the card's HDMI output shows: n = 0 the V9990's picture, 1 the CPC's own screen (rebuilt
;; from the CPC's writes: modes 0-2, overscan, the Plus's 4096 colours). o = 0 720x576 at 50 Hz
;; (the default), 1 640x480 at 60 Hz (for a monitor that won't take 576 lines), 2 800x600 at 60 Hz,
;; 3 1280x720 at 50 Hz (the V9990's picture fills it), 4 the same with a short blanking,
;; 5 1280x720 and 6 720x576 at 60 Hz (for a monitor that won't take 50), 7 is 4 at 60 Hz.
rsx_screen:
        ld e,&FF                ; o: none given, the one in use stays
        cp 2
        jr z,scr_two
        cp 1
        jp nz,err_params
        jr scr_n
scr_two:
        ld a,(ix+1)
        or a
        jp nz,err_arg
        ld e,(ix+0)             ; o (the last parameter)
        inc ix
        inc ix
scr_n:  ld a,(ix+1)
        or a
        jp nz,err_arg
        ld d,(ix+0)             ; n
        ld a,d
        cp 2
        jp nc,err_arg
        ld a,e
        inc a
        jr z,scr_send
        cp 9                    ; o: 0-7
        jp nc,err_arg
scr_send:
        ld a,C_SCREEN
hd_send:
        call command
        ld a,d
        call operand
        ld a,e
        jp operand

;; ---------------------------------------------------------------- |ASPECT,s[,1]
;; The picture's shape on the HDMI output: s = 0 4:3, all the height (black at the sides of a wide
;; screen), 1 16:9, all the width (a band across a 4:3 output), 2 every dot the same size.
;; With ,1 the shape and the output now (|SCREEN's o) are kept in the card's flash, for every start.
rsx_aspect:
        ld e,0
        cp 2
        jr z,asp_two
        cp 1
        jp nz,err_params
        jr asp_s
asp_two:
        ld a,(ix+1)
        or a
        jp nz,err_arg
        ld e,(ix+0)
        ld a,e
        cp 2
        jp nc,err_arg
        inc ix
        inc ix
asp_s:  ld a,(ix+1)
        or a
        jp nz,err_arg
        ld d,(ix+0)
        ld a,d
        cp 3
        jp nc,err_arg
        ld a,C_HDMI
        jr hd_send

;; ---------------------------------------------------------------- the card's settings
;; |CFG,n,v: setting n now v: 0 the HDMI output (0-7), 1 its shape (|ASPECT), 2 what it shows after
;; power-on and a reset (0 the V9990, 1 the CPC, 2 the CPC but the V9990 while it is on), 3 the start-up logo (0, 1),
;; 9-13 volume levels in per cent (0-200)
;; |CFGGET,n,@v%: what it is (n = 4: 1 when all are as kept). |CFGSAVE: keep them all in flash
rsx_cfg:
        cp 2
        jp nz,err_params
        ld a,(ix+1)
        or (ix+3)
        jp nz,err_arg
        ld d,(ix+2)
        ld a,d
        cp 14                           ; (0-3, 5-13: the card turns down 4, which is only read)
        jp nc,err_arg
        ld e,(ix+0)
        ld a,C_CONFIG
        call hd_send
        jp ovf_check
rsx_cfgget:
        ld de,C_CONFIG_GET*256+1
        ld c,0
        jp math_rsx
rsx_cfgsave:
        or a
        jp nz,err_params
        ld de,&FF00
        ld a,C_CONFIG
        call hd_send
        call wait_idle
        ld bc,P_COPRO_STAT
        in a,(c)
        and ST_OVF
        ret z
        ld hl,msg_err_save
        jp print_str

;; ---------------------------------------------------------------- what took CALLs and OUTs
;; store_int: HL -> a parameter (@v%), DE = the value for it
store_int:
        push de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call num_target
        pop de
        ret nc
        cp FMT_INT
        jp nz,err_intvar
        ld (hl),e
        inc hl
        ld (hl),d
        ret
;; param_ix: HL = IX
param_ix:
        push ix
        pop hl
        ret

;; |WAITKEY[,@k%]: wait for a key (k% = its code)
rsx_waitkey:
        cp 2
        jp nc,err_params
        push af
        call KM_WAIT_KEY
        ld e,a
        ld d,0
        pop af
        or a
        ret z
        call param_ix
        jp store_int

;; |VSYNC[,n]: wait for the CPC screen's flyback, n times (1)
rsx_vsync:
        ld e,1
        or a
        jr z,vs_lp
        cp 2
        jp nc,err_params
        ld a,(ix+0)
        or a
        ret z
        ld e,a
vs_lp:  push de
        call MC_WAIT_FLYBACK
        pop de
        dec e
        ret z
        halt                    ; (out of this flyback first: the next interrupt is 2 ms on or more)
        halt
        jr vs_lp

;; |VREG,r,v[,v2...]: V9990 register r = v, the next ones v2 ... (32 on, its commands': waits for the
;; one running).  |VGET,r,@v%: what it holds
rsx_vreg:
        cp 2
        jp c,err_params
        ld e,a
        dec e                   ; the values
        call first_param
        ld a,(hl)
        cp 32                   ; its commands' registers: once the last one is done
        jr c,vr_go
        ld bc,P_V9990_STAT
vr_ce:  in a,(c)
        rra
        jr c,vr_ce
vr_go:  ld bc,P_V9990_SEL
        ld a,(hl)
        and 63                  ; (b7 b6 0: on to the next register after each)
        out (c),a
        dec c
vr_lp:  dec hl
        dec hl
        ld a,(hl)
        out (c),a
        dec e
        jr nz,vr_lp
        ret
rsx_vget:
        cp 2
        jp nz,err_params
        ld bc,P_V9990_SEL
        ld a,(ix+2)
        out (c),a
        dec c
        in e,(c)
        ld d,0
        call param_ix
        jp store_int

;; |VPOKE,bank,offset,v and |VPEEK,bank,offset,@v%: a byte of the V9990's memory, at bank x 65536 +
;; offset (bank 0-7), once the drawing asked for is done
v_at:   cp 3                    ; IX = the parameters, E = the write (0) or read (3) address register
        jr nz,va_bad
        push de
        call wait_idle
        pop de
        ld bc,P_V9990_STAT
va_ce:  in a,(c)
        rra
        jr c,va_ce
        ld bc,P_V9990_SEL
        out (c),e
        dec c
        ld a,(ix+2)
        out (c),a
        ld a,(ix+3)
        out (c),a
        ld a,(ix+4)
        and 7
        out (c),a
        ld bc,P_V9990_VRAM
        ret
va_bad: pop hl
        jp err_params
rsx_vpoke:
        ld e,0
        call v_at
        ld a,(ix+0)
        out (c),a
        ret
rsx_vpeek:
        ld e,3
        call v_at
        in e,(c)
        ld d,0
        call param_ix
        jp store_int

;; |VPAL,n,r,g,b: palette entry n (0-63), r g b 0-31
rsx_vpal:
        cp 4
        jp nz,err_params
        ld bc,P_V9990_SEL
        ld a,14
        out (c),a
        dec c
        ld a,(ix+6)
        add a,a
        add a,a
        out (c),a
        ld bc,P_V9990_PAL
        ld a,(ix+4)
        out (c),a
        ld a,(ix+2)
        out (c),a
        ld a,(ix+0)
        out (c),a
        ret

;; |GTEST,x,y,@c%: the V9990's dot at x,y, once all that was asked for is drawn
rsx_gtest:
        ld de,C_GFX_GET*256+2
        ld c,1
        push af
        push de
        push bc
        call wait_idle
        ld bc,P_V9990_STAT
gt_ce:  in a,(c)                ; (and its own commands)
        rra
        jr c,gt_ce
        pop bc
        pop de
        pop af
        jp math_rsx

;; |ROMNEW,n: card ROM n, empty, to be filled (|ROMLOAD fills one from memory).
;; |ROMPOKE,n,offset,v and |ROMPEEK,n,offset,@v%: a byte of it
rsx_romnew:
        cp 1
        jp nz,err_params
        ld e,(ix+0)
        call KL_CURR_SELECTION
        cp e
        jp z,err_self
        ld bc,P_ROM_NUM
        out (c),e
        ld bc,P_ROM_CMD
        ld a,CMD_MAP
        out (c),a
        ld bc,P_ROM_STAT
        in a,(c)
        bit 1,a
        ret z
        jp err_full
rom_at: cp 3                    ; the ROM and the offset sent: BC = the data port after
        jr nz,rom_bad
        ld bc,P_ROM_NUM
        ld a,(ix+4)
        out (c),a
        inc c
        ld a,(ix+2)
        out (c),a
        inc c
        ld a,(ix+3)
        out (c),a
        inc c
        ret
rom_bad:
        pop hl
        jp err_params
rsx_rompoke:
        call rom_at
        ld a,(ix+0)
        out (c),a
        ret
rsx_rompeek:
        push af
        call wait_idle          ; (it may be the canvas)
        pop af
        call rom_at
        in e,(c)
        ld d,0
        call param_ix
        jp store_int

;; |INKS: the colours a CPC starts with.  |RESET: the CPC starts again
rsx_inks:
        jp SCR_RESET
rsx_reset:
        jp 0

;; |MCRUN,"name": a machine code file loaded where it was saved from, and run; back here when it
;; returns. MEMORY below it first
rsx_mcrun:
        cp 1
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        ld b,(hl)               ; its length
        inc hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = its characters
        push iy
        ld de,&C000             ; (a 2K buffer: only a tape would use it, and that is the screen)
        call CAS_IN_OPEN
        jr nc,mc_bad            ; (the filing system has said why)
        ex de,hl                ; HL = where it goes
        push hl
        call CAS_IN_DIRECT
        push hl                 ; its entry
        push af
        call CAS_IN_CLOSE
        pop af
        pop hl
        pop de
        jr nc,mc_bad
        ld a,h
        or l
        jr nz,mc_go
        ex de,hl                ; (no entry: its start)
mc_go:  ld c,&FF                ; both ROMs off while it runs, as BASIC's CALL has them: a program that
        xor a                   ; reads the screen (XOR) must not find this ROM there
        call KL_FAR_PCHL
mc_bad: pop iy
        ret

;; |RTRACE,w,rays,step: the raytraced scene drawn on 1 the V9990, 2 the canvas, 3 both; rays a dot
;; (1-8); step 1 each dot, 4 a quick look. It draws while the program goes on.
;; |RTSTAT,@rows%,@t!: rows done (-1: finished) and the seconds it has taken
rsx_rtrace:
        cp 3
        jp nz,err_params
        ld a,(ix+4)
        dec a
        ld d,a                  ; 0 the V9990
        jr z,rt_go
        cp 3
        jp nc,err_arg
        push af
        call screen_target      ; 1-3: the canvas in this mode
        ld d,a
        pop af
        dec a
        jr z,rt_go
        ld a,d                  ; 4-6: both
        add a,3
        ld d,a
rt_go:  ld a,C_RT_TARGET
        call command
        ld a,d
        call operand
        ld a,C_RT_SCENE
        call command
        ld a,C_RT_DRAW
        call command
        ld e,8
rt_all: xor a                   ; x y w h: all of it
        call operand
        dec e
        jr nz,rt_all
        ld a,(ix+2)
        call operand
        ld a,(ix+0)
        jp operand
rsx_rtstat:
        cp 2
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        call num_target
        ret nc
        cp FMT_REAL
        jp nz,err_real
        push hl
        ld l,(ix+2)
        ld h,(ix+3)
        call num_target
        pop de                  ; DE = t!
        ret nc
        cp FMT_INT
        jp nz,err_intvar
        push de
        push hl
        call drain
        ld a,C_RT_PROG
        call command
        pop hl
        ld e,2
        call rt_read
        pop hl
        ld e,5
rt_read:                        ; E bytes to HL, each as it comes (the job keeps the card busy)
        ld bc,P_COPRO_STAT
        in a,(c)
        and ST_DATA
        jr z,rt_read
        ld bc,P_COPRO_RES
        in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,rt_read
        ret

;; ---------------------------------------------------------------- |GFX[,0|50|60]
;; |GFX or |GFX,60: on at 60 pictures a second (R#7 NTSC: 240 lines, all on the screen);
;; |GFX,50: 50 (PAL, like the CPC);
;; |GFX,0: the display off
rsx_gfx:
        ld d,0                  ; R#7: NTSC, 60 a second (240 lines: all of them on the screen)
        or a
        jr z,gfx_on
        cp 1
        jp nz,err_params
        ld a,(ix+1)
        or a
        jp nz,err_arg
        ld a,(ix+0)
        cp 60
        jr z,gfx_rate
        cp 16                   ; |GFX,16: B1 at 16 bits a dot (BD16: 32768 colours)
        jr z,gfx_on16
        ld d,&08                ; |GFX,50: PAL
        cp 50
        jr z,gfx_rate
        or a
        jp nz,err_arg
        ld hl,gfx_off_regs      ; |GFX,0: display off
        jp gfx_regs_out
gfx_on16:
        ld d,0
        ld hl,gfx16_regs
        jr gfx_on_hl
gfx_rate:                       ; a rate asked for: the HDMI output's too
        call set_rate
gfx_on:                         ; D = R#7 (&08 50 Hz, 0 60 Hz)
        ld hl,gfx_on_regs
gfx_on_hl:
        call v_start
        ld (iy+WS_FONT),0       ; and the text style
        ld (iy+WS_SCALE),1
        ld (iy+WS_BG),&FF
        ld (iy+WS_BG+1),&FF
        ld a,C_VIEWPORT         ; the image is 256 x 2048: draw in the 256 x 212 shown
        call command
        ld hl,gfx_viewport
        ld e,4
        call send_words_table
        ld a,C_GFX_CLS
        call command
        xor a
        call operand
        jp operand

;; v_start: HL = the mode's registers (pairs, &FF ends), D = R#7. A fresh V9990 whatever the
;; last program left: |GCON's hooks and |GINT's handler out, P#7 SRS pulses a reset (every
;; register back to 0, a command running stopped), the mode set from scratch, palette 0
;; (the back drop) black, and the card's drawing state reset (DRAW_RESET)
v_start:
        push hl
        push de
        call con_off
        call gint_off
        ld bc,P_V9990_SYS
        ld a,2
        out (c),a               ; P#7: SRS
        xor a
        out (c),a               ; P#7: MCS 0, running again
        pop de
        pop hl
        push de
        call gfx_regs_out
        pop de
        ld bc,P_V9990_SEL       ; R#7: 50 or 60 pictures a second
        ld a,7
        out (c),a
        dec c
        out (c),d
        ld bc,P_V9990_SEL       ; R#14 = 0: palette 0, then R G B
        ld a,14
        out (c),a
        dec c
        xor a
        out (c),a
        ld bc,P_V9990_PAL
        out (c),a
        out (c),a
        out (c),a
        jp draw_reset

;; hz_param: A = the parameter count (0 or 1: 50 or 60). Out: D = R#7. Else an error, and
;; the caller's return address dropped
hz_param:
        ld d,0                  ; 60 a second
        or a
        ret z
        cp 1
        jr nz,hz_bad
        ld a,(ix+1)
        or a
        jr nz,hz_arg
        ld a,(ix+0)
        cp 60
        jr z,set_rate
        ld d,&08                ; 50
        cp 50
        jr z,set_rate
hz_arg: pop hl
        jp err_arg
hz_bad: pop hl
        jp err_params

;; set_rate: the HDMI output at A = 50 or 60 pictures a second too, its size as it is. Keeps DE
set_rate:
        push de
        ld d,5                  ; (the setting: the rate)
        ld e,a
        ld a,C_CONFIG
        call hd_send
        pop de
        ret

;; |GFLIP: the hidden page shown, and wait (BUSY) until the picture has it. |GFLIP,0: the
;; same, but back at once (the card still holds what follows until the page is shown; for a
;; program paced by something else, like |CSHOW,1)
rsx_gflip:
        cp 2
        jp nc,err_params
        or a
        jr z,gf_wait
        ld a,(ix+0)
        or (ix+1)
        jr nz,gf_wait
        ld a,C_GFX_FLIP
        jp command
gf_wait:
        ld a,C_GFX_FLIP
        call command
        jp wait_idle

;; |GBUF,on
rsx_gbuf:
        cp 1
        jp nz,err_params
        ld a,C_GFX_DBUF
        call command
        ld a,(ix+0)
        or (ix+1)
        jr z,gb_op
        ld a,1
gb_op:  call operand
        ld a,C_DRAW_MODE        ; 2: plain drawing into the hidden page only (else into both)
        call command
        ld a,(ix+0)
        and 2
        rrca
        call operand
        jp wait_idle

;; draw_reset: the card forgets the last program's objects, models' drawings, SPR_MAP,
;; viewport and Mandelbrot (DRAW_RESET); shapes, models and fonts stay defined
draw_reset:
        ld a,C_DRAW_RESET
        jp command

;; gfx_regs_out: HL = register, value pairs, &FF ends
gfx_regs_out:
        ld a,(hl)
        cp &FF
        ret z
        inc hl
        ld bc,P_V9990_SEL
        out (c),a
        ld a,(hl)
        inc hl
        dec c                   ; &FF63
        out (c),a
        jr gfx_regs_out

;; send_words_table: HL = a table of words, E = how many
send_words_table:
        ld bc,P_COPRO_DATA
swt_loop:
        ld b,0                  ; OUTI: B goes to &FF before the write
        outi
        ld b,0
        outi
        dec e
        jr nz,swt_loop
        ret

;; B1 (256 wide, MCS 0), 8 bits a dot, display on, cursors off, 512K VRAM, BD8 colours,
;; back drop 0, no interrupts (V9990 manual: R#6 DSPM/DCKM/XIMM/CLRM, R#8 DISP/SPD/VSL,
;; R#13 PLTM, R#14 palette pointer). The SRS before it has put every other register at 0
;; (scroll, priority, the command registers).
gfx_on_regs:  db 6,&82, 7,&00, 8,&C2, 9,&00, 13,&40, 14,&00, 15,&00, 16,&00, &FF
gfx_off_regs: db 8,&02, &FF
gfx16_regs:   db 6,&83, 7,&00, 8,&C2, 9,&00, 13,&00, 14,&00, 15,&00, 16,&00, &FF
gfx_viewport: dw 0, 0, 256, 212

;; ---------------------------------------------------------------- the CPC canvas
;; |CANVAS,rom
rsx_canvas:
        cp 1
        jp nz,err_params
        call draw_reset         ; nothing left over from the last program
        ld a,(ix+0)
        ld (iy+WS_CANVAS),a
        ld (iy+WS_PAGE),&C0     ; MODE put the screen back at &C000
        ld a,C_CPC_CANVAS
        call command
        ld a,(iy+WS_CANVAS)
        call operand
        ld a,40                 ; R1: 40 characters a line, the firmware's
        call operand
        ;; the screen start the CRTC uses now: MA = page (base b7-6) << 12 | offset / 2
        call SCR_GET_LOCATION
        ld d,a
        srl h
        rr l
        ld a,h
        and 3
        ld h,a
        ld a,d
        rlca
        rlca
        and 3
        rlca
        rlca
        rlca
        rlca
        or h
        ld h,a
        ld a,C_CPC_MA
        call command
        ld a,l
        call operand
        ld a,h
        jp operand

;; |CCLS: fill the canvas with 0 (ink 0 in every mode)
rsx_ccls:
        or a
        jp nz,err_params
        ld a,C_CPC_FILL
        call command
        ld hl,ccls_args
        ld e,2
        call send_words_table
        xor a
        jp operand
ccls_args: dw 0, &4000

;; |CPLOT,x,y,ink: a one-dot CPC_LINE (CPC_PIXEL_M1 takes x 0-255 only, as v7 did)
rsx_cplot:
        cp 3
        jp nz,err_params
        call cpc_head           ; opcode CPC_LINE, the mode
        ld a,3
        call first_param        ; HL = x
        push hl
        ld e,2
        call send_words         ; x, y
        pop hl
        ld e,2
        call send_words         ; x, y again: a line one dot long
        ld a,(ix+0)
        jp operand

;; |CLINE,x1,y1,x2,y2,ink and |CBOX,x,y,w,h,ink: opcode, mode, four words, ink byte
rsx_cline:
        ld d,C_CPC_LINE
        jr cpc_four
rsx_cbox:
        ld d,C_CPC_BOX
cpc_four:
        cp 5
        jp nz,err_params
        ld a,d
        call command
        call SCR_GET_MODE
        call operand
        ld a,5
        call first_param
        ld e,4
        call send_words
        ld a,(ix+0)
        jp operand

;; cpc_head: sends CPC_LINE and the screen mode
cpc_head:
        ld a,C_CPC_LINE
        call command
        call SCR_GET_MODE
        jp operand

;; ---------------------------------------------------------------- |GLIST
;; |GLIST,@c%(0),n[,dx,dy[,@x%(0),@y%(0)]]: n drawings from an integer array, each a kind, then
;; the parameters the RSX of that kind takes (dx, dy added to each x and y): 1 GPLOT, 2 GLINE,
;; 3 GBOX, 4 GRECT, 5 GCIRCLE, 6 GDISC, 7 GTRI, 8 GCLS, 9 CPLOT, 10 CLINE, 11 CBOX; and 12 a
;; GLINE, 13 a CLINE, from point i to point j of the arrays x%(), y%() (i, j, colour). One BASIC
;; call for them all: BASIC takes 3 ms and more a call, this about 0.2 ms a drawing
GR_DX       equ WS_VMT          ; (the maths RSXs' fields: |GLIST's while it runs)
GR_DY       equ WS_N            ; (2: 71, 72)
GR_FL       equ WS_BD           ; the kind's flags: b7 canvas, b6 a dot
GR_K        equ WS_BD+1         ; x, y pairs still to send
GR_PL       equ WS_BN           ; plain words still to send
GR_MODE     equ WS_BS+1         ; the screen mode (the canvas kinds)
GR_PX       equ WS_BN+1         ; the points' x array (kinds 12, 13; 0: none) (2: 77, 78)
GR_PY       equ WS_BY+1         ; their y array (2: 79, 80)
GR_KINDS    equ 13

rsx_glist:
        ld (iy+GR_PX),0
        ld (iy+GR_PX+1),0
        cp 2
        jr z,gl_two
        cp 6
        jr nz,gl_four
        ld a,(ix+2)             ; the points' arrays
        ld (iy+GR_PX),a
        ld a,(ix+3)
        ld (iy+GR_PX+1),a
        ld a,(ix+0)
        ld (iy+GR_PY),a
        ld a,(ix+1)
        ld (iy+GR_PY+1),a
        inc ix                  ; the rest as the four-parameter form
        inc ix
        inc ix
        inc ix
        ld a,4
        call gl_four
        dec ix
        dec ix
        dec ix
        dec ix
        ret
gl_four:
        cp 4
        jp nz,err_params
        ld a,(ix+2)
        ld (iy+GR_DX),a
        ld a,(ix+3)
        ld (iy+GR_DX+1),a
        ld a,(ix+0)
        ld (iy+GR_DY),a
        ld a,(ix+1)
        ld (iy+GR_DY+1),a
        ld e,(ix+4)
        ld d,(ix+5)             ; n
        ld l,(ix+6)
        ld h,(ix+7)             ; the array
        jr gl_go
gl_two: xor a
        ld (iy+GR_DX),a
        ld (iy+GR_DX+1),a
        ld (iy+GR_DY),a
        ld (iy+GR_DY+1),a
        ld e,(ix+0)
        ld d,(ix+1)
        ld l,(ix+2)
        ld h,(ix+3)
gl_go:  ld a,d
        or e
        ret z
        push hl
        push de
        call SCR_GET_MODE
        ld (iy+GR_MODE),a
        pop de
        pop hl
gl_loop:
        push de
        call gl_one
        pop de
        jp c,err_arg            ; a kind not in the table: stop there
        dec de
        ld a,d
        or e
        jr nz,gl_loop
        ret

;; gl_one: HL -> a drawing (its kind, then its parameters). Out: HL -> the next one, Carry
;; set: no such kind (nothing sent). Each kind is x, y pairs (dx, dy added), then plain words,
;; then (the canvas kinds) the colour as a byte; the dot (CPLOT) sends its pair twice.
gl_one: ld a,(hl)
        inc hl
        inc hl
        dec a
        cp GR_KINDS
        ccf
        ret c
        ex de,hl                ; DE -> the parameters
        add a,a
        add a,a
        ld l,a
        ld h,0
        ld bc,gl_tab
        add hl,bc
        ld a,(hl)               ; the opcode
        inc hl
        ld b,(hl)
        ld (iy+GR_K),b          ; the pairs
        inc hl
        ld b,(hl)
        ld (iy+GR_PL),b         ; the plain words
        inc hl
        ld b,(hl)
        ld (iy+GR_FL),b         ; b7 canvas (the mode first, the colour a byte), b6 a dot
        ex de,hl                ; HL -> the parameters
        ld e,a
        bit 5,(iy+GR_FL)
        jr z,gl_ok
        ld a,(iy+GR_PX)         ; a line between points: the arrays given?
        or (iy+GR_PX+1)
        jr nz,gl_ok
        scf
        ret
gl_ok:  ld bc,P_COPRO_STAT
gl_room:
        in a,(c)                ; room in the card's queue
        and ST_HIGH
        jr nz,gl_room
        dec c
        dec c
        dec c                   ; &FF40
        out (c),e               ; the opcode
        inc c                   ; &FF41: the operands (B stays &FF)
        bit 7,(iy+GR_FL)
        jr z,gl_dxy
        ld a,(iy+GR_MODE)
        out (c),a
gl_dxy: ld e,(iy+GR_DX)
        ld d,(iy+GR_DX+1)       ; DE = dx
        bit 5,(iy+GR_FL)
        jr z,gl_dot
        call gl_pt              ; a line between two points
        call gl_pt
        jr gl_plain
gl_dot: bit 6,(iy+GR_FL)
        jr z,gl_pairs
        push hl                 ; a dot: its pair first on its own (a line one dot long)
        call gl_pair
        pop hl
gl_pairs:
        ld a,(iy+GR_K)
        or a
        jr z,gl_plain
gl_pl:  call gl_pair
        dec (iy+GR_K)
        jr nz,gl_pl
gl_plain:
        ld a,(iy+GR_PL)
        or a
        jr z,gl_byte
gl_w:   ld a,(hl)
        inc hl
        out (c),a
        ld a,(hl)
        inc hl
        out (c),a
        dec (iy+GR_PL)
        jr nz,gl_w
gl_byte:
        bit 7,(iy+GR_FL)
        jr z,gl_done
        ld a,(hl)               ; the canvas colour: a byte
        inc hl
        inc hl
        out (c),a
gl_done:
        or a                    ; Carry clear
        ret

;; gl_pt: HL -> a point's index i: x%(i) + DE (dx), y%(i) + dy out to port BC. HL moves on
gl_pt:  ld a,(hl)
        inc hl
        push hl
        ld h,(hl)
        ld l,a
        add hl,hl               ; 2i
        push hl
        ld a,(iy+GR_PX)
        add a,l
        ld l,a
        ld a,(iy+GR_PX+1)
        adc a,h
        ld h,a
        ld a,(hl)
        add a,e
        out (c),a
        inc hl
        ld a,(hl)
        adc a,d
        out (c),a
        pop hl
        ld a,(iy+GR_PY)
        add a,l
        ld l,a
        ld a,(iy+GR_PY+1)
        adc a,h
        ld h,a
        ld a,(hl)
        add a,(iy+GR_DY)
        out (c),a
        inc hl
        ld a,(hl)
        adc a,(iy+GR_DY+1)
        out (c),a
        pop hl
        inc hl
        ret

;; gl_pair: from HL, x + DE (dx) and y + dy out to port BC
gl_pair:
        ld a,(hl)
        inc hl
        add a,e
        out (c),a
        ld a,(hl)
        inc hl
        adc a,d
        out (c),a
        ld a,(hl)
        inc hl
        add a,(iy+GR_DY)
        out (c),a
        ld a,(hl)
        inc hl
        adc a,(iy+GR_DY+1)
        out (c),a
        ret

;; the kinds: opcode, x y pairs, plain words, flags (b7 canvas, b6 a dot, b5 two points' indices)
gl_tab: db C_GFX_PIXEL, 1, 1, 0                     ; 1 GPLOT x,y,c
        db C_GFX_LINE, 2, 1, 0                      ; 2 GLINE x1,y1,x2,y2,c
        db C_GFX_FILL, 1, 3, 0                      ; 3 GBOX x,y,w,h,c
        db C_GFX_RECT, 1, 3, 0                      ; 4 GRECT x,y,w,h,c
        db C_GFX_CIRCLE, 1, 2, 0                    ; 5 GCIRCLE x,y,r,c
        db C_GFX_DISC, 1, 2, 0                      ; 6 GDISC x,y,r,c
        db C_TRI_FLAT, 3, 1, 0                      ; 7 GTRI x1,y1,x2,y2,x3,y3,c
        db C_GFX_CLS, 0, 1, 0                       ; 8 GCLS c
        db C_CPC_LINE, 1, 0, &C0                    ; 9 CPLOT x,y,c
        db C_CPC_LINE, 2, 0, &80                    ; 10 CLINE x1,y1,x2,y2,c
        db C_CPC_BOX, 1, 2, &80                     ; 11 CBOX x,y,w,h,c
        db C_GFX_LINE, 0, 1, &20                    ; 12 GLINE from point i to point j, c
        db C_CPC_LINE, 0, 0, &A0                    ; 13 CLINE from point i to point j, c
        assert $-gl_tab == 4*GR_KINDS

;; |CSHOW[,m]: copy the canvas ROM to the screen. The copy runs from the workspace in RAM,
;; because selecting the canvas ROM takes this ROM out of &C000-&FFFF.
;;   m = 0: all 16K to the screen shown
;;   m = 2: the bytes changed since the shown screen was last brought up to date
;;   m = 1: the same into the hidden screen, then the CRTC shows it (in the flyback)
rsx_cshow:
        ld e,0
        or a
        jr z,cs_mode
        cp 1
        jp nz,err_params
        ld e,(ix+0)
cs_mode:
        ld a,(iy+WS_CANVAS)
        cp &FF
        jp z,err_canvas
        ld a,e
        cp 3                    ; m = 3: all of it, as it is now (a job still drawing in it)
        ld e,0
        jr z,cs_now
        ld e,a
        push de
        call wait_idle          ; every drawing command done
        pop de
cs_now:
        ld a,(iy+WS_PAGE)
        ld (iy+WS_DEST),a       ; m = 0, 2: into the screen shown
        ld a,e
        cp 1
        jr nz,cs_go
        ld a,(iy+WS_PAGE)       ; m = 1: into the other one
        xor &80                 ; &C0 <-> &40
        ld (iy+WS_DEST),a
cs_go:
        ;; E = the dirty buffer (0 for &C000, 1 for &4000) or &FF for everything
        ld a,e
        or a
        ld e,&FF
        jr z,cs_copy
        ld e,0
        ld a,(iy+WS_DEST)
        cp &C0
        jr z,cs_copy
        ld e,1
cs_copy:
        push de
        call drain
        ld a,C_BUS_SHOW         ; the card writes it into the screen itself, if it can
        call command
        ld a,e
        inc a
        ld a,2                  ; everything
        jr z,cs_how
        ld a,e
cs_how: call operand
        ld a,(iy+WS_DEST)
        call operand
        ld bc,P_COPRO_STAT
cs_wait: in a,(c)               ; (its answer, not BUSY: the raytracer may be at work)
        and ST_DATA
        jr z,cs_wait
        pop de
        ld bc,P_COPRO_RES
        in a,(c)
        or a
        jr z,cs_back
        push iy
        pop hl
        ld bc,WS_CODE
        add hl,bc               ; HL = the copy routine's place in the workspace
        push hl
        push de
        ld a,e
        inc a                   ; Z: everything
        ld a,2
        ld bc,show_full
        jr z,cs_kind
        dec a
        ld bc,show_dirty
cs_kind:
        cp (iy+WS_CODEK)
        jr z,cs_have            ; there already
        ld (iy+WS_CODEK),a
        ex de,hl
        ld h,b
        ld l,c
        ld bc,SHOW_MAX
        ldir
cs_have:
        pop de
        pop hl
        ld bc,cs_back           ; it returns here (through KL ROM DESELECT)
        push bc
        ld c,(iy+WS_CANVAS)
        jp (hl)
cs_back:
        ld a,(iy+WS_DEST)
        cp (iy+WS_PAGE)
        ret z                   ; m = 0 or 2: done
        ;; m = 1: show the screen just written, in the frame flyback
        ld (iy+WS_PAGE),a
        call MC_WAIT_FLYBACK
        rrca
        rrca
        and &30                 ; &C0 -> R12 &30, &40 -> R12 &10 (offset 0)
        ld bc,&BC0C
        out (c),c
        ld b,&BD
        out (c),a
        ld bc,&BC0D
        out (c),c
        ld bc,&BD00
        out (c),c
        ret

;; In RAM, at WS_CODE (cs_copy puts one of these two there). C = the canvas ROM,
;; (IY+WS_DEST) = the target page. Position independent: firmware calls only. Each ends with
;; KL ROM DESELECT, whose RET returns to cs_back with this ROM back at &C000.

;; show_full: all 16K. Into &C000 it is a stack copy: POPs read the canvas ROM and PUSHes write
;; the RAM under it, 16 bytes at a time (about 4.3 us a byte against LDIR's 6). Interrupts are
;; off in it, but every 256 bytes the stack and F' (the firmware's interrupt flag) go back and
;; an interrupt may come in. With interrupts off to start with, or into &4000: LDIR.
show_full:
        call KL_ROM_SELECT      ; the canvas ROM at &C000 (this ROM goes)
        push bc
        ld a,(iy+WS_DEST)
        cp &C0
        jr nz,sf_ldir
        ld a,i                  ; P/V: interrupts on
        push af
        pop hl
        bit 2,l
        jr z,sf_ldir
        di
        push ix
        push iy
        exx
        push de
        push hl
        exx
        ex af,af'
        push af                 ; F' on top: the windows put it back
        ex af,af'
        ld iy,0
        add iy,sp               ; IY = this stack
        ld hl,&C000
sf_win: ld sp,hl
sf_chunk:
        pop af
        pop bc
        pop de
        pop hl
        exx
        ex af,af'
        pop af
        pop de
        pop hl
        pop ix
        push ix
        push hl
        push de
        push af
        ex af,af'
        exx
        push hl
        push de
        push bc
        push af
        ld hl,16
        add hl,sp
        jr c,sf_end             ; past &FFFF: all done
        ld sp,hl
        ld a,l
        or a
        jr nz,sf_chunk
        ld sp,iy                ; a window for an interrupt
        ex af,af'
        pop af
        push af
        ex af,af'
        ei
        nop
        di
        jr sf_win
sf_end: ld sp,iy
        ex af,af'
        pop af
        ex af,af'
        exx
        pop hl
        pop de
        exx
        pop iy
        pop ix
        ei
        jr sf_done
sf_ldir:
        ld hl,&C000
        ld d,(iy+WS_DEST)
        ld e,l
        ld bc,&4000
        ldir                    ; reads: the canvas ROM; writes: the RAM screen
sf_done:
        pop bc
        jp KL_ROM_DESELECT
show_full_end:

;; show_dirty: E = the dirty buffer. The card's compact list (CANVAS_DIRTY b1, 300 entries at
;; most), high byte first: b6 set, a lone byte (its screen address, then its value: 18-21 us);
;; 0-&3F, a run (its offset, low byte, length: LDIR from the canvas ROM); &80 the list was
;; full (ask again), &81 all done.
show_dirty:
        push de
        call KL_ROM_SELECT      ; the canvas ROM at &C000 (this ROM goes)
        pop de
        push bc
        ld d,(iy+WS_DEST)       ; D = the page written, E = the buffer
sd_list:
        ld bc,P_COPRO_CMD
        ld a,C_DIRTY
        out (c),a
        inc c
        ld a,e
        or 2
        out (c),a
sd_wait:
        ld bc,P_COPRO_STAT
        in a,(c)
        rra
        jr c,sd_wait
        ld c,P_COPRO_RES and &FF
sd_next:
        in h,(c)
        bit 6,h
        jr z,sd_other
        in l,(c)
        in a,(c)                ; a lone byte: straight into the screen
        ld (hl),a
        in h,(c)                ; (twice in the loop: a JR fewer)
        bit 6,h
        jr z,sd_other
        in l,(c)
        in a,(c)
        ld (hl),a
        jr sd_next
sd_other:
        bit 7,h
        jr nz,sd_stop
        push de                 ; a run
        in l,(c)
        ld a,h
        or d
        ld d,a
        ld e,l                  ; DE = the screen + offset
        ld a,h
        or &C0
        ld h,a                  ; HL = the canvas ROM + offset
        in a,(c)                ; the length
        ld c,a
        ld b,0
        ldir
        pop de
        ld bc,P_COPRO_RES
        jr sd_next
sd_stop:
        bit 0,h
        jr z,sd_list            ; &80: ask again
        pop bc
        jp KL_ROM_DESELECT
show_dirty_end:
SHOW_MAX equ show_full_end-show_full
        assert show_dirty_end-show_dirty <= SHOW_MAX
        assert SHOW_MAX <= WS_HOOKS-WS_CODE

;; ---------------------------------------------------------------- send helpers
;; string_at: HL -> a string parameter (the address of its descriptor: length, address).
;; Sends the length, then the characters.
string_at:
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = the descriptor
        ld a,(hl)               ; length
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = the characters
        ld bc,P_COPRO_DATA
        out (c),a
        or a
        ret z
        ex de,hl
        ld e,a
st_loop:
        ld b,0                  ; OUTI: B goes to &FF before the write
        outi
        dec e
        jr nz,st_loop
        ret

;; screen_target: A = the canvas target for the screen mode now (1-3)
screen_target:
        call SCR_GET_MODE
        inc a
        ret

;; ---------------------------------------------------------------- text
;; |TSTYLE,font,size[,bg]
rsx_tstyle:
        cp 2
        jr z,ts_two
        cp 3
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        ld (iy+WS_BG),l
        ld (iy+WS_BG+1),h
        ld a,(ix+4)
        ld (iy+WS_FONT),a
        ld a,(ix+2)
        ld (iy+WS_SCALE),a
        ret
ts_two:
        ld (iy+WS_BG),&FF
        ld (iy+WS_BG+1),&FF
        ld a,(ix+2)
        ld (iy+WS_FONT),a
        ld a,(ix+0)
        ld (iy+WS_SCALE),a
        ret

;; |GTEXT,x,y,colour,"text"
rsx_gtext:
        cp 4
        jp nz,err_params
        ld a,C_GTEXT
        call command
        ld a,4
        call first_param        ; HL = x
        ld e,3
        call send_words         ; x, y, colour
        ld a,(iy+WS_BG)
        call operand
        ld a,(iy+WS_BG+1)
        call operand
        call style_bytes
        push ix
        pop hl
        jp string_at

;; style_bytes: the font and the size
style_bytes:
        ld a,(iy+WS_FONT)
        call operand
        ld a,(iy+WS_SCALE)
        jp operand

;; |CTEXT,x,y,ink,"text"
rsx_ctext:
        cp 4
        jp nz,err_params
        ld a,C_CTEXT
        call command
        call SCR_GET_MODE
        call operand
        ld a,4
        call first_param        ; HL = x
        ld e,2
        call send_words         ; x, y
        ld a,(hl)               ; ink
        call operand
        ld a,(iy+WS_BG+1)       ; background ink, or 255 = none
        inc a
        ld a,255
        jr z,ct_bg
        ld a,(iy+WS_BG)
ct_bg:
        call operand
        call style_bytes
        push ix
        pop hl
        jp string_at

;; |FONTGET,n: the CPC's 256 characters (TXT GET MATRIX) into card font n.
;; The matrices may be in the lower ROM: it is paged in while they are read.
rsx_fontget:
        cp 1
        jp nz,err_params
        call wait_idle
        ld a,C_FONT_WRITE
        call command
        ld a,(ix+0)
        call operand
        xor a
        call operand            ; first character 0
        call operand            ; count 0 = 256
        call KL_L_ROM_ENABLE
        push af
        ld e,0                  ; the character
fg_char:
        ld a,e
        push de
        call TXT_GET_MATRIX
        ld c,P_COPRO_DATA and &FF
        ld b,0                  ; the 8 rows (OUTI: B goes to &FF before the write)
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        pop de
        inc e
        jr nz,fg_char
        pop af
        jp KL_ROM_RESTORE

;; |FONTSAVE,n
rsx_fontsave:
        cp 1
        jp nz,err_params
        ld a,C_FONT_SAVE
        call command
        ld a,(ix+0)
        call operand
        call wait_idle          ; the flash is written before the CPC goes on
        ld bc,P_COPRO_STAT
        in a,(c)
        and ST_OVF
        ret z
        ld hl,msg_err_font
        jp print_str

;; ---------------------------------------------------------------- sprites
;; |SDEF,id,w,h[,key]
rsx_sdef:
        ld d,255                ; key
        cp 3
        jr z,sd_go
        cp 4
        jp nz,err_params
        ld d,(ix+0)
        inc ix
        inc ix                  ; the rest as if 3 parameters
sd_go:
        ld a,C_SPR_DEF
        call command
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        ld a,(ix+0)
        call operand
        ld a,d
        jp operand

;; |SROW,id,row,"dots"
rsx_srow:
        cp 3
        jp nz,err_params
        ld a,C_SPR_ROW
        call command
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        push ix
        pop hl
        jp string_at

;; |SMAP,digit,value
rsx_smap:
        cp 2
        jp nz,err_params
        ld a,C_SPR_MAP
        call command
        ld a,(ix+2)
        call operand
        ld a,(ix+0)
        jp operand

;; |GSPR,id,x,y and |CSPR,id,x,y
rsx_gspr:
        ld d,0
        jr spr_put
rsx_cspr:
        push af
        call screen_target
        ld d,a
        pop af
spr_put:
        cp 3
        jp nz,err_params
        ld a,C_SPR_PUT
        call command
        ld a,(ix+4)
        call operand
        ld a,3
        call first_param
        dec hl
        dec hl                  ; HL = x
        ld e,2
        call send_words
        ld a,d
        jp operand

;; |OBJ,n,id,x,y (id -1: none)
rsx_obj:
        cp 4
        jp nz,err_params
        ld a,C_OBJ_SET
        call command
        ld a,(ix+6)
        call operand
        ld a,(ix+4)
        call operand
        ld a,4
        call first_param
        dec hl
        dec hl
        dec hl
        dec hl                  ; HL = x
        ld e,2
        jp send_words

;; |GOBJS and |COBJS
rsx_gobjs:
        xor a
        jr objs
rsx_cobjs:
        call screen_target
objs:
        ld d,a
        ld a,C_OBJ_DRAW
        call command
        ld a,d
        jp operand

;; |HIT,a,b,@r (a maths RSX: the result in the variable's own format)
rsx_hit:
        ld de,C_OBJ_HIT*256+2
        ld c,0
        jp math_rsx

;; ---------------------------------------------------------------- 3D models
;; |MDEF,id,nv,ne,@v%(0),@e%(0)
rsx_mdef:
        cp 5
        jp nz,err_params
        ld a,C_MODEL_DEF
        call command
        ld a,(ix+8)
        call operand            ; id
        ld a,(ix+6)
        call operand            ; vertices
        ld a,(ix+4)
        call operand            ; edges
        ld l,(ix+2)
        ld h,(ix+3)             ; v%: x, y, z for each vertex
        ld e,(ix+6)
        ld d,0
        push hl
        ld h,d
        ld l,e
        add hl,hl
        add hl,de
        ex de,hl                ; DE = vertices * 3
        pop hl
        call send_lows
        ld l,(ix+0)
        ld h,(ix+1)             ; e%: two vertex numbers for each edge
        ld e,(ix+4)
        ld d,0
        ex de,hl
        add hl,hl
        ex de,hl                ; DE = edges * 2
;; send_lows: HL -> integers, DE = how many: their low bytes as operands
send_lows:
        ld a,d
        or e
        ret z
        ld c,P_COPRO_DATA and &FF
        ld a,e
        or a
        jr z,sl_loop
        inc d                   ; E, then D-1 rounds of 256
sl_loop:
        ld b,0                  ; OUTI: B goes to &FF before the write
        outi
        inc hl
        dec e
        jr nz,sl_loop
        dec d
        jr nz,sl_loop
        ret

;; |GMODEL,id,ax,ay,az,x,y,size,colour[,bg] and |CMODEL (the canvas, the screen mode now)
rsx_gmodel:
        ld d,0
        jr model
rsx_cmodel:
        push af
        call screen_target
        ld d,a
        pop af
        jr model
;; |BMODEL,id,ax,ay,az,x,y,size,colour,ink: both screens in one command (target 4-6): the
;; V9990 at x,y in colour, the canvas (the screen mode now) at the same place in ink
rsx_bmodel:
        cp 9
        jp nz,err_params
        call screen_target
        add a,3
        ld d,a
        ld a,(ix+0)             ; the ink: the colour's high byte
        ld (ix+3),a
        inc ix
        inc ix                  ; the rest as if 8 parameters
        ld hl,0                 ; bg: 0 on both
        jr mo_go
model:  ld hl,0                 ; bg
        cp 9
        jr z,mo_bg
        cp 8
        jp nz,err_params
        jr mo_go
mo_bg:  ld l,(ix+0)
        ld h,(ix+1)
        inc ix
        inc ix                  ; the rest as if 8 parameters
mo_go:  push hl
        ld a,C_MODEL_DRAW
        call command
        ld a,(ix+14)
        call operand            ; id
        ld a,d
        call operand            ; target
        ld a,(ix+12)
        call operand            ; ax
        ld a,(ix+10)
        call operand            ; ay
        ld a,(ix+8)
        call operand            ; az
        push ix
        pop hl
        ld bc,6
        add hl,bc               ; x, y, size, colour
        ld e,4
        call send_words
        ld a,1                  ; flags: the last drawing taken away first
        call operand
        pop hl
        ld a,l
        call operand
        ld a,h
        jp operand

;; |OVEL,n,dx,dy[,x0,y0,x1,y1]
rsx_ovel:
        ld d,a
        cp 3
        jr z,ov_go
        cp 7
        jp nz,err_params
ov_go:  ld a,C_OBJ_VEL
vel_go: call command
        ld a,d
        call first_param        ; HL -> n
        ld a,(hl)
        call operand
        dec hl
        dec hl                  ; dx
        ld a,d
        dec a
        ld e,a                  ; dx dy, and the box if given
        call send_words
        ld a,d
        cp 7
        ret z
        ld d,4                  ; no box: 0, 0, -1, -1
ov_zero:
        xor a
        call operand
        dec d
        jr nz,ov_zero
        ld d,4
ov_ff:  ld a,&FF
        call operand
        dec d
        jr nz,ov_ff
        ret

;; |OPOS,n,@x%,@y%
rsx_opos:
        cp 3
        jp nz,err_params
        ld l,(ix+2)
        ld h,(ix+3)
        call num_target
        ret nc
        cp FMT_INT
        jp nz,err_intvar
        ld l,(ix+0)
        ld h,(ix+1)
        call num_target
        ret nc
        cp FMT_INT
        jp nz,err_intvar
        call wait_idle
        call drain
        ld a,C_FORMAT           ; raw: two 16-bit values
        call command
        xor a
        call operand
        ld a,C_OBJ_POS
        call command
        ld a,(ix+4)
        call operand
        call wait_idle
        ld l,(ix+2)
        ld h,(ix+3)
        call op_read2
        ld l,(ix+0)
        ld h,(ix+1)
op_read2:
        ld bc,P_COPRO_RES
        in a,(c)
        ld (hl),a
        inc hl
        in a,(c)
        ld (hl),a
        ret
err_intvar:
        ld hl,msg_err_intvar
        jp print_str

;; ---------------------------------------------------------------- Mandelbrot
;; |FRACTAL,type[,kr,ki]: the formula |GMANDEL / |CMANDEL draw (0 Mandelbrot, 1 Julia, 2 Burning
;; Ship, 3 Tricorn, 4 cubic) and Julia's constant kr + ki i in 1/256ths; then its whole picture
rsx_fractal:
        cp 1
        jr z,fr_1
        cp 3
        jp nz,err_params
        ld l,(ix+2)
        ld h,(ix+3)                     ; kr
        ld e,(ix+0)
        ld d,(ix+1)                     ; ki
        ld a,(ix+4)                     ; the type
        jr fr_go
fr_1:   ld hl,0
        ld de,0
        ld a,(ix+0)
fr_go:  push de
        push hl
        push af
        ld a,C_FRACTAL_SET
        call command
        pop af
        call operand
        pop hl
        call fr_fix                     ; kr
        pop hl                          ; ki
fr_fix: xor a                           ; as 16.16: 0, low, high, its sign
        call operand
        ld a,l
        call operand
        ld a,h
        call operand
        ld a,h
        rla
        sbc a,a
        jp operand

rsx_mreset:
        ld a,C_M_RESET
        jp command

;; |GMANDEL[,iter] and |CMANDEL[,iter]
rsx_gmandel:
        ld d,0
        jr mandel
rsx_cmandel:
        push af
        call screen_target
        ld d,a
        pop af
mandel:
        ld hl,64                ; iterations
        or a
        jr z,md_go
        cp 1
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
md_go:
        ld a,C_M_DRAW
        call command
        ld a,d
        call operand
        ld a,l
        call operand
        ld a,h
        jp operand

;; |MZOOM,x,y,f
rsx_mzoom:
        cp 3
        jp nz,err_params
        ld a,C_M_ZOOM
        call command
        ld a,3
        call first_param
        ld e,2
        call send_words         ; x, y
        ld a,(ix+0)
        jp operand

;; |MVIEW,@x!,@y!,@w!: three REAL variables
rsx_mview:
        cp 3
        jp nz,err_params
        ld b,3
        push ix
        pop hl
mv_check:                       ; all three must be simple real variables
        push bc
        push hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call num_target
        pop hl
        pop bc
        ret nc
        cp FMT_REAL
        jp nz,err_real
        inc hl
        inc hl
        djnz mv_check
        call wait_idle
        call drain
        ld a,C_FORMAT
        call command
        ld a,FMT_REAL
        call operand
        ld a,C_M_GET
        call command
        call wait_idle
        ld d,4                  ; x is parameter 0 from the start: IX+4
mv_var:
        ld a,d
        push ix
        pop hl
        ld c,a
        ld b,0
        add hl,bc
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = the variable
        ld e,5
        ld bc,P_COPRO_RES
mv_read:
        in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,mv_read
        dec d
        dec d
        jp p,mv_var             ; IX+4, +2, +0
        ld a,C_FORMAT
        call command
        xor a
        jp operand

;; ---------------------------------------------------------------- maths;; ---------------------------------------------------------------- maths
;; Each maths RSX: D = opcode, E = the number of inputs, C = how they are sent (0 a byte,
;; 1 a 16-bit integer, 2 an integer as 16.16), then math_rsx.
rsx_csin: ld de,C_SIN*256+1
          ld c,0
          jr math_rsx
rsx_ccos: ld de,C_COS*256+1
          ld c,0
          jr math_rsx
rsx_catn: ld de,C_ATAN2*256+2
          ld c,1
          jr math_rsx
rsx_cmul: ld de,C_MUL16S*256+2
          ld c,1
          jr math_rsx
rsx_cdiv: ld de,C_FP_DIV*256+2
          ld c,2
          jr math_rsx
rsx_csqr: cp 2
          jp nz,err_params
          bit 7,(ix+3)           ; n < 0
          jp nz,err_arg
          ld de,C_FP_SQRT*256+1
          ld c,2
          ;; fall into math_rsx

;; math_rsx: A = the parameter count given (the inputs, then @result).
;; The coprocessor is asked for the result in the variable's own format, so it arrives as a
;; BASIC integer (2 bytes) or a BASIC real (5 bytes). It is stored only when the command set
;; neither OVF nor DIV0. The format goes back to raw for machine code afterwards.
math_rsx:
        ld (iy+WS_KIND),c
        ld b,a
        ld a,e
        inc a
        cp b
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        ld (iy+WS_VAR),l
        ld (iy+WS_VAR+1),h
        call num_target         ; A = the format
        ret nc                  ; not a simple integer or real variable (message printed)
        ld (iy+WS_FMT),a
        call wait_idle
        call drain              ; old results (machine code) out of the way
        ld a,C_FORMAT
        call command
        ld a,(iy+WS_FMT)
        call operand
        ld a,d
        call command
        ;; the inputs: the first typed is at IX + 2*E (@result is at IX+0)
        ld a,e
        add a,a
        ld c,a
        ld b,0
        push ix
        pop hl
        add hl,bc
mr_in:
        ld a,(iy+WS_KIND)
        or a
        jr z,mr_byte
        dec a
        jr z,mr_word
        xor a                   ; 16.16: a fraction of 0, then the integer
        call operand
        call operand
mr_word:
        ld a,(hl)
        call operand
        inc hl
        ld a,(hl)
        call operand
        dec hl
        jr mr_next
mr_byte:
        ld a,(hl)
        call operand
mr_next:
        dec hl
        dec hl
        dec e
        jr nz,mr_in
mr_result:
        call wait_idle
        ld bc,P_COPRO_STAT
        in a,(c)
        ld d,a                  ; this command's OVF and DIV0
        and ST_OVF+ST_DIV0
        jr nz,mr_done           ; nothing stored
        ld e,2                  ; an integer: 2 bytes
        ld a,(iy+WS_FMT)
        cp FMT_INT
        jr z,mr_count
        ld e,5                  ; a real: 5 bytes
mr_count:
        ld l,(iy+WS_VAR)
        ld h,(iy+WS_VAR+1)
        ld bc,P_COPRO_RES
mr_read:
        in a,(c)
        ld (hl),a
        inc hl
        dec e
        jr nz,mr_read
mr_done:
        call drain
        ld a,C_FORMAT           ; raw again, for machine code
        call command
        xor a
        call operand
        ld a,d
        and ST_DIV0
        jp nz,err_div0
        ld a,d
        and ST_OVF
        jp nz,err_overflow
        ret

;; num_target: HL = the address @var gave. Out: Carry set, A = the result format
;; (FMT_INT or FMT_REAL) for a simple integer or real variable. Otherwise Carry clear
;; and a message printed. Locomotive BASIC (464 and 6128, checked in the emulator) keeps a
;; simple variable as ... name (last letter + &80), type (1 integer, 2 string, 4 real),
;; value. An array element has no type byte before it, so it is refused when the byte before
;; that is not a name letter.
num_target:
        dec hl
        dec hl
        ld a,(hl)               ; the name's last character, with bit 7 set. BASIC keeps a
        inc hl                  ; name ANDed with &DF: A-Z &C1-&DA, 0-9 &90-&99, "." &8E
        cp &8E
        jr c,nt_bad
        cp &DB
        jr nc,nt_bad
        ld a,(hl)               ; the type
        inc hl
        cp 1
        jr z,nt_int
        cp 4
        jr z,nt_real
nt_bad:
        ld hl,msg_err_var
        call print_str
        or a                    ; Carry clear
        ret
nt_int:
        ld a,FMT_INT
        scf
        ret
nt_real:
        ld a,FMT_REAL
        scf
        ret

;; drain: read and drop any result bytes waiting (STATUS b6)
drain:
        ld bc,P_COPRO_STAT
        in a,(c)
        and ST_DATA
        ret z
        ld bc,P_COPRO_RES
        in a,(c)
        jr drain

;; |COPRO
rsx_copro:
        call wait_idle
        call drain
        ld a,C_FORMAT
        call command
        xor a                   ; raw: VERSION is two bytes
        call operand
        ld a,C_VERSION
        call command
        call wait_idle
        ld hl,msg_copro1
        call print_str
        ld bc,P_COPRO_RES
        in a,(c)
        push af
        in a,(c)
        ld d,a
        pop af
        call print_dec
        ld a,"."
        call TXT_OUTPUT
        ld a,d
        call print_dec
        ld hl,msg_copro2
        call print_str
        ld bc,P_COPRO_STAT
        in a,(c)
        call print_hex
        ld hl,msg_crlf
        jp print_str

;; ---------------------------------------------------------------- solid models
;; |MFACES,id,nf,@f%(0)[,shade]: nf faces, 6 integers each: a, b, c, d (-1: a triangle; the
;; vertices clockwise on screen seen from outside), V9990 colour, CPC ink. nf 0: wireframe
rsx_mfaces:
        ld e,0
        cp 4
        jr nz,mf3
        ld e,(ix+0)             ; shade
        inc ix
        inc ix
        jr mf_go
mf3:    cp 3
        jp nz,err_params
mf_go:  ld a,(ix+2)
        cp 65
        jp nc,err_arg
        ld a,C_MODEL_FACES
        call command
        ld a,(ix+4)
        call operand            ; id
        ld a,(ix+2)
        call operand            ; faces
        ld a,e
        call operand            ; shade
        ld l,(ix+0)
        ld h,(ix+1)
        ld e,(ix+2)
        ld d,0
        push hl
        ld h,d
        ld l,e
        add hl,hl
        add hl,de
        add hl,hl
        ex de,hl                ; DE = faces * 6
        pop hl
        jp send_lows

;; ---------------------------------------------------------------- hardware scroll
;; |GSCROLL,x,y[,layer]
rsx_gscroll:
        ld e,0
        cp 3
        jr nz,gs2
        ld e,(ix+0)
        inc ix
        inc ix
        jr gs_go
gs2:    cp 2
        jp nz,err_params
gs_go:  ld a,C_SCROLL
        call command
        ld a,e
        call operand
        ld a,(ix+2)
        call operand
        ld a,(ix+3)
        call operand
        ld a,(ix+0)
        call operand
        ld a,(ix+1)
        jp operand

;; ---------------------------------------------------------------- P1: tiles and sprites
;; |PMODE[,50|60]: the V9990 in P1: two 64 x 64 layers of 8 x 8 patterns, 125 hardware sprites
rsx_pmode:
        call hz_param
        ld hl,p1_regs
        call v_start
        ld a,C_P_SETUP
        call command
        jp wait_idle
;; P1, 4 bits a dot (R#6), display and sprites on (R#8), palettes: A 0-15, B 16-31 (R#13),
;; sprite patterns from &20000 (R#25)
p1_regs: db 6,&05, 8,&82, 9,&00, 13,&04, 14,&00, 15,&00, 16,&00, 25,&08, &FF

;; |PPAL,n,r,g,b: palette entry n (0-63), 0-31 each
rsx_ppal:
        cp 4
        jp nz,err_params
        ld a,(ix+7)
        or a
        jp nz,err_arg
        ld a,(ix+6)
        cp 64
        jp nc,err_arg
        add a,a
        add a,a
        ld e,a
        ld bc,P_V9990_SEL
        ld a,14
        out (c),a
        dec c
        out (c),e
        ld bc,P_V9990_PAL
        ld a,(ix+4)
        and 31
        out (c),a
        ld a,(ix+2)
        and 31
        out (c),a
        ld a,(ix+0)
        and 31
        out (c),a
        ret

;; |PSHAPE,layer,first,shape: a shape as patterns first.., row by row
rsx_pshape:
        cp 3
        jp nz,err_params
        ld a,C_P_SHAPE
        call command
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        ld a,(ix+3)
        call operand
        ld a,(ix+0)
        jp operand

;; |PTILE,layer,col,row,pattern
rsx_ptile:
        cp 4
        jp nz,err_params
        ld a,C_P_NAMES
        call command
        ld a,(ix+6)
        call operand
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        ld a,1
        call operand
        ld a,(ix+0)
        call operand
        ld a,(ix+1)
        jp operand

;; |PFILL,layer,col,row,w,h,pattern
rsx_pfill:
        cp 6
        jp nz,err_params
        ld a,C_P_FILL
        call command
        ld a,(ix+10)
        call operand
        ld a,(ix+8)
        call operand
        ld a,(ix+6)
        call operand
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        ld a,(ix+0)
        call operand
        ld a,(ix+1)
        jp operand

;; |PTEXT,layer,col,row,"text": the font's patterns (32-127)
rsx_ptext:
        cp 4
        jp nz,err_params
        ld a,C_P_TEXT
        call command
        ld a,(ix+6)
        call operand
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        push ix
        pop hl
        jp string_at

;; |HSHAPE,n,shape: hardware sprite pattern n (0-255) from a shape's top left 16 x 16
rsx_hshape:
        cp 2
        jp nz,err_params
        ld a,C_H_SHAPE
        call command
        ld a,(ix+2)
        call operand
        ld a,(ix+0)
        jp operand

;; |HSPR,n,pattern,x,y[,palette[,behind]]: hardware sprite n (0-124); pattern -1 hides it
rsx_hspr:
        ld e,0                  ; flags: b0-1 palette, b2 behind, b7 hidden
        cp 6
        jr z,hs6
        cp 5
        jr z,hs5
        cp 4
        jp nz,err_params
        jr hs_go
hs6:    ld a,(ix+0)
        or (ix+1)
        jr z,hs6b
        set 2,e
hs6b:   inc ix
        inc ix
hs5:    ld a,(ix+0)
        and 3
        or e
        ld e,a
        inc ix
        inc ix
hs_go:  bit 7,(ix+5)
        jr z,hs_on
        set 7,e
hs_on:  ld a,C_H_SPR
        call command
        ld a,(ix+6)
        call operand
        ld a,(ix+4)
        call operand
        ld a,(ix+2)
        call operand
        ld a,(ix+3)
        call operand
        ld a,(ix+0)
        call operand
        ld a,(ix+1)
        call operand
        ld a,e
        jp operand

;; |HVEL,n,dx,dy[,x0,y0,x1,y1]: hardware sprite n moves by itself at each |HMOVE, bouncing
;; in the box (as |OVEL)
rsx_hvel:
        ld d,a
        cp 3
        jr z,hv_go
        cp 7
        jp nz,err_params
hv_go:  ld a,C_H_VEL
        jp vel_go
;; |HMOVE: every hardware sprite with a speed moved
rsx_hmove:
        ld a,C_H_MOVE
        jp command

;; |SGRAB,id,x,y,w,h[,screen]: shape id from the dots at x,y (screen 0: the V9990, the page
;; being drawn; 1: the canvas, in the screen mode now). 0 is see-through
rsx_sgrab:
        ld d,0
        cp 6
        jr nz,sg5
        ld a,(ix+0)
        or (ix+1)
        jr z,sg_v
        call screen_target
        ld d,a
sg_v:   inc ix
        inc ix
        jr sg_go
sg5:    cp 5
        jp nz,err_params
sg_go:  ld a,C_SPR_GRAB
        call command
        ld a,(ix+8)
        call operand            ; id
        ld a,(ix+6)
        call operand
        ld a,(ix+7)
        call operand            ; x
        ld a,(ix+4)
        call operand
        ld a,(ix+5)
        call operand            ; y
        ld a,(ix+2)
        call operand            ; w
        ld a,(ix+0)
        call operand            ; h
        ld a,d
        jp operand

;; ---------------------------------------------------------------- keys, a V9990 view, sprites' touch
;; |KEYS,@k%,key0[,key1...key15]: k% = a bit for each key (or joystick direction) down now,
;; bit n for key n: many keys read in one call
rsx_keys:
        cp 2
        jp c,err_params
        cp 18
        jp nc,err_params
        push af
        call first_param        ; HL -> @k% (BC changed)
        pop af
        ld c,a                  ; the parameters
        push hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        call num_target         ; a simple integer variable?
        pop hl
        ret nc
        cp FMT_INT
        jp nz,err_intvar
        push hl                 ; -> @k%
        ld (iy+WS_VAR),0
        ld (iy+WS_VAR+1),0
        ld b,c
        dec b                   ; the keys
        ld de,1                 ; the bit for this one
ky_loop:
        dec hl
        dec hl                  ; the next parameter
        ld a,(hl)
        push hl
        push de
        push bc
        call KM_TEST_KEY
        pop bc
        pop de
        pop hl
        jr z,ky_up
        ld a,(iy+WS_VAR)
        or e
        ld (iy+WS_VAR),a
        ld a,(iy+WS_VAR+1)
        or d
        ld (iy+WS_VAR+1),a
ky_up:  sla e
        rl d
        djnz ky_loop
        pop hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = k%
        ld a,(iy+WS_VAR)
        ld (hl),a
        inc hl
        ld a,(iy+WS_VAR+1)
        ld (hl),a
        ret

;; |GVIEW,x,y,w,h: where V9990 drawing goes (|GFX: 0,0,256,212); lines below 212 are not
;; shown, a place to draw out of sight
rsx_gview:   ld de,C_VIEWPORT*256+4
             jp words_cmd

;; |HHIT,a,b,@r: 1 when hardware sprites a and b overlap
rsx_hhit:
        ld de,C_H_HIT*256+2
        ld c,0
        jp math_rsx

;; ---------------------------------------------------------------- the V9990's interrupt
;; |GINT,1: the V9990's frame interrupt (R#9 IEV) on the CPC's /INT. The firmware calls
;; &003B for an interrupt that is still held once its own is dealt with; the handler put
;; there (in the workspace) clears the V9990's VI, counts the frame, or passes the interrupt
;; on to what was at &003B. |GINT,0: off, &003B as it was.
rsx_gint:
        cp 1
        jp nz,err_params
        ld a,(ix+0)
        or (ix+1)
        jr z,gint_off
        ld a,(iy+WS_INTON)
        or a
        jr nz,gi_regs
        push iy
        pop hl
        ld de,WS_INT
        add hl,de               ; HL = the handler
        push hl
        ex de,hl
        ld hl,int_tmpl
        ld bc,29
        ldir                    ; DE = the copy of &003B's 5 bytes
        ld hl,&003B
        ld b,5
gi_old: rst &20                 ; RAM LAM: A = (HL) in RAM
        ld (de),a
        inc hl
        inc de
        djnz gi_old             ; DE = the count
        pop hl                  ; HL = the handler
        push hl
        ld (iy+WS_INT+12),e     ; ld hl,(count)
        ld (iy+WS_INT+13),d
        ld (iy+WS_INT+16),e     ; ld (count),hl
        ld (iy+WS_INT+17),d
        inc de
        inc de
        ld (iy+WS_INT+22),e     ; ld hl,(count+2)
        ld (iy+WS_INT+23),d
        ld (iy+WS_INT+26),e
        ld (iy+WS_INT+27),d
        xor a
        ld (iy+WS_INT+34),a
        ld (iy+WS_INT+35),a
        ld (iy+WS_INT+36),a
        ld (iy+WS_INT+37),a
        pop hl
        di
        ld a,&C3                ; JP the handler
        ld (&003B),a
        ld (&003C),hl
        ei
        ld (iy+WS_INTON),1
gi_regs:
        ld bc,P_V9990_IRQ
        ld a,7
        out (c),a               ; old flags away
        ld bc,P_V9990_SEL
        ld a,9
        out (c),a
        dec c
        ld a,1
        out (c),a               ; R#9: IEV
        ret
;; gint_off: R#9 0, &003B as it was
gint_off:
        ld bc,P_V9990_SEL
        ld a,9
        out (c),a
        dec c
        xor a
        out (c),a
        ld a,(iy+WS_INTON)
        or a
        ret z
        push iy
        pop hl
        ld de,WS_INT+29
        add hl,de
        ld de,&003B
        ld bc,5
        di
        ldir
        ei
        ld (iy+WS_INTON),0
        ret
;; the handler: AF, BC, DE, HL may be changed (Firmware Guide, EXT INTERRUPT)
int_tmpl:
        ld bc,P_V9990_IRQ       ; +0
        in a,(c)                ; +3
        and 1                   ; +5: VI?
        jr z,int_tmpl+29        ; +7: not ours: what was at &003B
        out (c),a               ; +9: VI cleared
        ld hl,(0)               ; +11 (+12: the count)
        inc hl                  ; +14
        ld (0),hl               ; +15 (+16)
        ld a,h                  ; +18
        or l                    ; +19
        ret nz                  ; +20
        ld hl,(0)               ; +21 (+22: the count's high word)
        inc hl                  ; +24
        ld (0),hl               ; +25 (+26)
        ret                     ; +28
        assert $-int_tmpl == 29

;; |GWAIT: until the V9990 starts its next picture (the handler's count, or else its VI flag)
rsx_gwait:
        ld a,(iy+WS_INTON)
        or a
        jr z,gw_poll
        ld b,(iy+WS_INT+34)
gw1:    ld a,(iy+WS_INT+34)
        cp b
        jr z,gw1
        ret
gw_poll:
        ld bc,P_V9990_IRQ
        ld a,1
        out (c),a               ; VI cleared
gw2:    in a,(c)
        rra
        jr nc,gw2
        ret

;; |GFRAMES,@r: the V9990 pictures counted since |GINT,1 (an integer or a real variable; the
;; card's MUL32 by 1 puts the 32-bit count into the variable's format, clamped with OVF)
rsx_gframes:
        cp 1
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        ld (iy+WS_VAR),l
        ld (iy+WS_VAR+1),h
        call num_target
        ret nc
        ld (iy+WS_FMT),a
        call wait_idle
        call drain
        ld a,C_FORMAT
        call command
        ld a,(iy+WS_FMT)
        call operand
        ld a,C_MUL32
        call command
        ld a,(iy+WS_INTON)
        or a
        jr z,gf_none
        di
        ld l,(iy+WS_INT+34)
        ld h,(iy+WS_INT+35)
        ld e,(iy+WS_INT+36)
        ld d,(iy+WS_INT+37)
        ei
        jr gf_send
gf_none:
        ld hl,0
        ld d,h
        ld e,l
gf_send:
        ld a,l
        call operand
        ld a,h
        call operand
        ld a,e
        call operand
        ld a,d
        call operand
        ld a,1
        call operand
        xor a
        call operand
        call operand
        call operand
        jp mr_result

;; ---------------------------------------------------------------- the V9990 as a console
;; |GCON,1: the V9990 in B3 (512 x 212, 16 colours: the CPC's inks), showing what the
;; firmware writes on the screen, 80, 40 or 20 columns as the mode. Four hooks, each a
;; stub in the workspace that far-calls a routine here before and after the original:
;;   TXT WRITE CHAR (a character at a place), TXT OUT ACTION (the control codes that clear;
;;   a scroll seen as a change of the roll count), SCR MODE CLEAR (MODE), TXT CLEAR WINDOW
;;   (BASIC's CLS). |GCON,2: the inks again. |GCON,0: the hooks out.
rsx_gcon:
        cp 1
        jp nz,err_params
        ld a,(ix+0)
        or a
        jp z,con_off
        cp 2
        jp z,con_inks
        cp 1
        jp nz,err_arg
        ld hl,con_regs
        ld d,0                  ; 60 a second
        call v_start
        call con_inks
        ld a,C_CON_SET
        call command
        ld a,1
        call operand
        call SCR_GET_MODE
        call operand
        ld (iy+WS_INACT),0
        ld (iy+WS_PEND),0
        ld (iy+WS_WIN),&FF      ; no window kept: the first action keeps it
        ;; the hooks
        push ix
        call KL_CURR_SELECTION
        ld (iy+WS_ROMNO),a
        push iy
        pop ix
        ld de,WS_HOOKS
        add ix,de               ; IX = the first stub
        ld hl,hook_tab
        ld b,4
hk_loop:
        push bc
        push hl                 ; -> target, pre, post
        push ix
        pop de
        ld hl,stub_tmpl
        ld bc,26
        ldir                    ; the stub's code
        push iy
        pop bc
        ld (ix+4),c             ; ld iy,workspace (twice)
        ld (ix+5),b
        ld (ix+18),c
        ld (ix+19),b
        push ix
        pop hl
        ld de,26
        add hl,de
        ld (ix+12),l            ; call the original's copy
        ld (ix+13),h
        ld de,3
        add hl,de
        ld (ix+7),l             ; rst 3: the pre block
        ld (ix+8),h
        add hl,de
        ld (ix+21),l            ; rst 3: the post block
        ld (ix+22),h
        pop hl
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = the target
        inc hl
        push de
        ld a,(de)
        ld (ix+26),a            ; the original's 3 bytes
        inc de
        ld a,(de)
        ld (ix+27),a
        inc de
        ld a,(de)
        ld (ix+28),a
        ld a,(hl)
        ld (ix+29),a            ; pre: address, this ROM
        inc hl
        ld a,(hl)
        ld (ix+30),a
        inc hl
        ld a,(iy+WS_ROMNO)
        ld (ix+31),a
        ld a,(hl)
        ld (ix+32),a            ; post
        inc hl
        ld a,(hl)
        ld (ix+33),a
        inc hl
        ld a,(iy+WS_ROMNO)
        ld (ix+34),a
        ;; a half that is con_nop needs no FAR CALL: before, JR to the call of the original;
        ;; after, JP to the original instead of calling it
        ld a,(ix+29)
        cp con_nop and &FF
        jr nz,hk_pre
        ld a,(ix+30)
        cp con_nop/256
        jr nz,hk_pre
        ld (ix+0),&18           ; jr +9 (to +11)
        ld (ix+1),9
hk_pre: ld a,(ix+32)
        cp con_nop and &FF
        jr nz,hk_post
        ld a,(ix+33)
        cp con_nop/256
        jr nz,hk_post
        ld (ix+11),&C3          ; jp the original's copy
hk_post:
        pop de                  ; the target
        push hl
        push ix
        pop hl
        di
        ld a,&C3                ; JP the stub
        ld (de),a
        inc de
        ld a,l
        ld (de),a
        inc de
        ld a,h
        ld (de),a
        ei
        ld de,HOOK_SIZE
        add ix,de
        pop hl
        pop bc
        dec b
        jp nz,hk_loop
        ;; IND OUT ACTION goes through a prefix: a character (32 and up) with no control code
        ;; parameters pending needs neither half (con_pre, con_post), so straight to the original
        push iy
        pop hl
        ld de,WS_PFX
        add hl,de
        push hl
        ex de,hl
        ld hl,pfx_tmpl
        ld bc,PFX_SIZE
        ldir
        pop ix                  ; IX = the prefix
        push iy
        pop hl
        ld de,WS_HOOKS+HOOK_SIZE
        add hl,de               ; HL = IND OUT ACTION's stub
        ld (ix+3),l
        ld (ix+4),h
        ld (ix+18),l
        ld (ix+19),h
        ld de,26
        add hl,de               ; the original's copy
        ld (ix+14),l
        ld (ix+15),h
        push iy
        pop hl
        ld de,WS_PEND
        add hl,de
        ld (ix+7),l
        ld (ix+8),h
        push ix
        pop hl
        di
        ld (IND_OUT_ACTION+1),hl
        ei
        pop ix
        ld (iy+WS_CONON),1
        ret

;; con_off: the hooks out (the originals back), the card's console off
con_off:
        ld a,(iy+WS_CONON)
        or a
        ret z
        push iy
        pop hl
        ld de,WS_HOOKS+26
        add hl,de               ; HL = the first original's copy
        ld de,hook_tab
        ld b,4
co_loop:
        push bc
        ld a,(de)
        ld c,a
        inc de
        ld a,(de)
        ld b,a                  ; BC = the target
        inc de
        inc de
        inc de
        inc de
        inc de
        push de
        ld d,b
        ld e,c
        push hl
        ld bc,3
        di
        ldir
        ei
        pop hl
        ld de,HOOK_SIZE
        add hl,de
        pop de
        pop bc
        djnz co_loop
        ld (iy+WS_CONON),0
        ld a,C_CON_SET
        call command
        xor a
        call operand
        jp operand

;; con_inks: V9990 palette 0-15 = the CPC's inks 0-15 (firmware colour = 9 G + 3 R + B)
con_inks:
        ld e,0
ci_loop:
        push de
        ld a,e
        call SCR_GET_INK        ; B = the colour
        pop de
        ld a,b
        ld d,0
ci_g:   sub 9
        jr c,ci_g1
        inc d
        jr ci_g
ci_g1:  add a,9
        ld h,0
ci_r:   sub 3
        jr c,ci_r1
        inc h
        jr ci_r
ci_r1:  add a,3
        ld l,a                  ; L = blue, H = red, D = green: 0-2
        ld bc,P_V9990_SEL
        ld a,14
        out (c),a
        dec c
        ld a,e
        add a,a
        add a,a
        out (c),a               ; R#14 = ink * 4
        ld bc,P_V9990_PAL
        ld a,h
        call ci_level
        out (c),a
        ld a,d
        call ci_level
        out (c),a
        ld a,l
        call ci_level
        out (c),a
        inc e
        ld a,e
        cp 16
        jr nz,ci_loop
        ret
ci_level:                       ; 0, 1, 2 -> 0, 15, 31
        or a
        ret z
        dec a
        ld a,15
        ret z
        ld a,31
        ret

;; B3 (R#6: bit map, 512 wide, 4 bits a dot), display on, cursors off, palette mode
con_regs: db 6,&95, 8,&C2, 9,&00, 13,&00, 14,&00, 15,&00, 16,&00, &FF

;; the hooked addresses and their routines: target, before, after
hook_tab:
        dw IND_WRITE_CHAR, con_char, con_nop
        dw IND_OUT_ACTION, con_pre, con_post
        dw IND_MODE_CLEAR, con_nop, con_mode
        dw TXT_CLEAR_WINDOW, con_nop, con_cls
;; IND OUT ACTION's prefix (PFX_SIZE bytes; the addresses are filled in)
pfx_tmpl:
        cp 32                   ; +0
        jp c,0                  ; +2 (+3: the stub)
        push af                 ; +5
        ld a,(0)                ; +6 (+7: WS_PEND)
        or a                    ; +9
        jr nz,pfx_full          ; +10
        pop af                  ; +12
        jp 0                    ; +13 (+14: the original's copy)
pfx_full:
        pop af                  ; +16
        jp 0                    ; +17 (+18: the stub)
PFX_SIZE equ $-pfx_tmpl
        assert PFX_SIZE == 20

;; a hook's stub (HOOK_SIZE bytes): the original's 3 bytes at +26, far blocks at +29, +32
stub_tmpl:
        push iy                 ; +0
        ld iy,0                 ; +2 (+4: the workspace)
        rst &18                 ; +6 FAR CALL (+7: the pre block)
        dw 0
        pop iy                  ; +9
        call 0                  ; +11 (+12: the original's copy)
        push iy                 ; +14
        ld iy,0                 ; +16 (+18)
        rst &18                 ; +20 (+21: the post block)
        dw 0
        pop iy                  ; +23
        ret                     ; +25
        assert $-stub_tmpl == 26

con_nop:
        ret

;; con_char (before TXT WRITE CHAR): A = character, H, L = physical column, row
con_char:
        push af
        push bc
        push de
        push hl
        ld c,a
        push bc
        push hl
        call sync_roll          ; a scroll first (the cursor's check comes before the write)
        pop hl
        pop bc
        push hl
        push bc
        call TXT_GET_PEN
        ld (iy+WS_TMP),a
        call TXT_GET_PAPER
        ld e,a
        ld a,C_CON_CHAR
        call command
        pop bc
        pop hl
        ld d,c                  ; (operand changes BC)
        ld a,h
        call operand
        ld a,l
        call operand
        ld a,d
        call operand
        ld a,(iy+WS_TMP)
        call operand
        ld a,e
        call operand
        jr con_ret

;; con_pre (before TXT OUT ACTION): A = a character or control code; follows the control
;; codes' parameters (ctl_params), keeps the window and the roll count
con_pre:
        push af
        push bc
        push de
        push hl
        ld c,a
        ld a,(iy+WS_PEND)
        or a
        jr z,cp_new
        dec a
        ld (iy+WS_PEND),a
        ld a,&FF
        jr nz,cp_set            ; more to come
        ld a,(iy+WS_CTL)        ; its last parameter: the code is done
        jr cp_set
cp_new: ld a,c
        cp 32
        ld a,&FF
        jr nc,cp_set            ; a character
        ld b,0
        ld hl,ctl_params
        add hl,bc
        ld a,(hl)
        ld (iy+WS_PEND),a
        ld (iy+WS_CTL),c
        or a
        ld a,&FF
        jr nz,cp_set
        ld a,c
cp_set: ld (iy+WS_DONE),a
        inc a                   ; &FF: a character, or a parameter with more to come. A
        call nz,sync_roll       ; character's con_char syncs before its write; a code done
        ld (iy+WS_INACT),1      ; now: the window, and a scroll made since (the line editor's)
con_ret:
        pop hl
        pop de
        pop bc
        pop af
        ret
;; the parameters each control code 0-31 takes
ctl_params:
        db 0,1,0,0,1,1,0,0, 0,0,0,0,0,0,1,1, 0,0,0,0,0,0,1,1, 0,9,4,0,3,2,0,2

;; con_post (after TXT OUT ACTION): a scroll, then a clear the code did
con_post:
        push af
        push bc
        push de
        push hl
        ld (iy+WS_INACT),0
        ld a,(iy+WS_DONE)
        inc a
        jr z,con_ret            ; no code done: a character scrolls only before its write
        call check_roll
        ld a,(iy+WS_DONE)
        cp 12
        jr z,cq_cls
        cp 16
        jr c,con_ret
        cp 21
        jr nc,con_ret
        push af
        call cur_phys           ; H, L = the cursor
        pop af
        cp 16
        jr nz,cq_17
        ld d,h                  ; 16: the character at the cursor
        ld e,l
        jr cq_clear
cq_17:  cp 17
        jr nz,cq_18
cq_left:                        ; the line from the left to the cursor
        ld d,h
        ld e,l
        ld h,(iy+WS_WIN)
        jr cq_clear
cq_18:  cp 18
        jr nz,cq_19
cq_right:                       ; the line from the cursor to the right
        ld d,(iy+WS_WIN+1)
        ld e,l
        jr cq_clear
cq_19:  cp 19
        jr nz,cq_20
        ld a,l                  ; the rows above, then the line to the cursor
        cp (iy+WS_WIN+2)
        jr z,cq_left
        push hl
        dec a
        ld e,a
        ld h,(iy+WS_WIN)
        ld d,(iy+WS_WIN+1)
        ld l,(iy+WS_WIN+2)
        call con_clear
        pop hl
        jr cq_left
cq_20:  ld a,l                  ; the line from the cursor, then the rows below
        cp (iy+WS_WIN+3)
        jr z,cq_right
        push hl
        inc a
        ld l,a
        ld h,(iy+WS_WIN)
        ld d,(iy+WS_WIN+1)
        ld e,(iy+WS_WIN+3)
        call con_clear
        pop hl
        jr cq_right
cq_cls: ld h,(iy+WS_WIN)
        ld d,(iy+WS_WIN+1)
        ld l,(iy+WS_WIN+2)
        ld e,(iy+WS_WIN+3)
cq_clear:
        call con_clear
        jp con_ret

;; con_mode (after SCR MODE CLEAR): the console cleared, in the new mode
con_mode:
        push af
        push bc
        push de
        push hl
        ld a,C_CON_SET
        call command
        ld a,1
        call operand
        call SCR_GET_MODE
        call operand
        jp con_ret

;; con_cls (after TXT CLEAR WINDOW): the window cleared
con_cls:
        push af
        push bc
        push de
        push hl
        call TXT_GET_WINDOW
        jr cq_clear

;; sync_roll: in the window kept, a scroll since is sent (check_roll); in another (a stream
;; with its own window), the window and its roll count are kept instead
sync_roll:
        call TXT_GET_WINDOW
        ld a,h
        cp (iy+WS_WIN)
        jr nz,sr_new
        ld a,d
        cp (iy+WS_WIN+1)
        jr nz,sr_new
        ld a,l
        cp (iy+WS_WIN+2)
        jr nz,sr_new
        ld a,e
        cp (iy+WS_WIN+3)
        jr z,check_roll
sr_new: ld (iy+WS_WIN),h
        ld (iy+WS_WIN+1),d
        ld (iy+WS_WIN+2),l
        ld (iy+WS_WIN+3),e
        call TXT_GET_CURSOR
        ld (iy+WS_ROLL),a
        ret

;; check_roll: the roll count against the one kept: the window scrolled (it goes down one
;; at a roll up)
check_roll:
        call TXT_GET_CURSOR
        ld b,a
        ld a,(iy+WS_ROLL)
        sub b
        ret z
        ld (iy+WS_ROLL),b
        ld (iy+WS_TMP),a        ; rows up (negative: down)
        call TXT_GET_PAPER
        ld e,a
        ld a,C_CON_SCROLL
        call command
        ld a,(iy+WS_WIN)
        call operand
        ld a,(iy+WS_WIN+1)
        call operand
        ld a,(iy+WS_WIN+2)
        call operand
        ld a,(iy+WS_WIN+3)
        call operand
        ld a,(iy+WS_TMP)
        call operand
        ld a,e
        jp operand

;; cur_phys: H, L = the cursor's physical column, row, kept inside the window kept
cur_phys:
        call TXT_GET_CURSOR
        ld a,h
        add a,(iy+WS_WIN)
        dec a
        cp (iy+WS_WIN+1)
        jr c,cph1
        ld a,(iy+WS_WIN+1)
cph1:   ld h,a
        ld a,l
        add a,(iy+WS_WIN+2)
        dec a
        cp (iy+WS_WIN+3)
        jr c,cph2
        ld a,(iy+WS_WIN+3)
cph2:   ld l,a
        ret

;; con_clear: H, D = left, right column; L, E = top, bottom row: cleared in the paper
con_clear:
        push hl
        push de
        call TXT_GET_PAPER
        ld (iy+WS_TMP),a
        ld a,C_CON_CLEAR
        call command
        pop de
        pop hl
        ld a,h
        call operand
        ld a,d
        call operand
        ld a,l
        call operand
        ld a,e
        call operand
        ld a,(iy+WS_TMP)
        jp operand

;; out_block: DE bytes (0: none) from HL to port &FF00+C. Out: HL moves on, DE = 0.
;; OUTI takes B down before it writes, so B = 0 makes the port &FFxx: 7 us a byte in
;; blocks of 8 (a LD/OUT/INC/DEC DE loop takes 15).
out_block:
        ld a,e
        and 7
        jr z,ob_8
ob_1:   ld b,0
        outi
        dec a
        jr nz,ob_1
ob_8:   ld a,e
        srl d
        rra
        srl d
        rra
        srl d
        rra
        ld e,a                  ; DE = the blocks of 8
        or d
        ret z
        ld a,e
        or a
        jr z,ob_l
        inc d                   ; E blocks, then D-1 rounds of 256
ob_l:   ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        ld b,0
        outi
        dec e
        jr nz,ob_l
        dec d
        jr nz,ob_l
        ret

;; in_block: DE bytes (0: none) from port &FF00+C into HL... Out: HL moves on, DE = 0.
;; INI takes B down after it reads, so B = &FF each time.
in_block:
        ld a,e
        and 7
        jr z,ib_8
ib_1:   ld b,&FF
        ini
        dec a
        jr nz,ib_1
ib_8:   ld a,e
        srl d
        rra
        srl d
        rra
        srl d
        rra
        ld e,a
        or d
        ret z
        ld a,e
        or a
        jr z,ib_l
        inc d
ib_l:   ld b,&FF
        ini
        ld b,&FF
        ini
        ld b,&FF
        ini
        ld b,&FF
        ini
        ld b,&FF
        ini
        ld b,&FF
        ini
        ld b,&FF
        ini
        ld b,&FF
        ini
        dec e
        jr nz,ib_l
        dec d
        jr nz,ib_l
        ret

;; wm_check: HL..HL+DE-1 is all below &C000 (this ROM covers &C000-&FFFF while an RSX runs,
;; so memory there cannot be read): Carry set. Otherwise a message, Carry clear. Keeps HL, DE
wm_check:
        push hl
        add hl,de               ; the end (exclusive)
        jr c,wc_bad
        ld a,h
        cp &C0
        jr c,wc_ok
        jr nz,wc_bad
        ld a,l
        or a
        jr nz,wc_bad            ; past &C000
wc_ok:  pop hl
        scf
        ret
wc_bad: pop hl
        push hl
        ld hl,msg_err_mem
        call print_str
        pop hl
        or a
        ret

;; ================================================================ the maths engine
;; Vectors, matrices, quaternions and geometry on BASIC's own reals (copro.h CMD_VMATH).
;; Table driven: each RSX is a descriptor -- the coprocessor's function, then a kind for each
;; parameter in the order they are typed, the last one the result -- run by vm_rsx:
;;   V v  a vector of |VSIZE (2-4) reals, in an array (@a(0))
;;   T t  3 reals;  F f  4 reals (a quaternion, a plane);  M m  16 reals (a matrix)
;;   S    a number in a variable, real or integer (@x or @x%)
;;   I    a number typed as it is (a whole number)
;;   s    the one-number result, into a variable (@r, or @r% rounded as BASIC rounds)
;;   x    VCROSS's result: a vector, or with |VSIZE,2 one number (as s)
;; Upper case: inputs; lower case: the result. Nothing is stored when the coprocessor sets
;; OVF or DIV0 (the message says which).
VM_VADD equ 1
VM_VSUB equ 2
VM_VMUL equ 3
VM_VSCALE equ 4
VM_VDOT equ 5
VM_VCROSS equ 6
VM_VLEN equ 7
VM_VNORM equ 8
VM_VLERP equ 9
VM_VREFL equ 10
VM_VDIST equ 11
VM_VANGLE equ 12
VM_VPROJ equ 13
VM_VMIN equ 14
VM_VMAX equ 15
VM_MIDENT equ 16
VM_MROT equ 17
VM_MMUL equ 18
VM_MTRANS equ 19
VM_MSCALE equ 20
VM_MPERSP equ 21
VM_MLOOK equ 22
VM_MINV equ 23
VM_MXFORM equ 24
VM_MXFORMN equ 25
VM_MPROJ equ 26
VM_MTRANSP equ 27
VM_MROTV equ 28
VM_MORTHO equ 29
VM_MDET equ 30
VM_MXDIR equ 31
VM_MEULER equ 32
VM_QAXIS equ 40
VM_QMUL equ 41
VM_QSLERP equ 42
VM_QMAT equ 43
VM_QROT equ 44
VM_QCONJ equ 45
VM_QEULER equ 46
VM_RAYPLANE equ 50
VM_RAYTRI equ 51
VM_RAYSPH equ 52
VM_PLANE equ 53
VM_TRINORM equ 54
VM_BARY equ 55
VM_PDIST equ 56
VM_SPHHIT equ 57
VM_BOXHIT equ 58
VM_ATAN2 equ 60
VM_ASIN equ 61
VM_ACOS equ 62
VM_HYPOT equ 63
VM_CLAMP equ 64
VM_SMOOTH equ 65
VM_LERP equ 66
VM_FMOD equ 67
VM_WRAP equ 68

rsx_vadd:    ld hl,vd_vadd
             jp vm_rsx
rsx_vsub:    ld hl,vd_vsub
             jp vm_rsx
rsx_vmul:    ld hl,vd_vmul
             jp vm_rsx
rsx_vscale:  ld hl,vd_vscale
             jp vm_rsx
rsx_vdot:    ld hl,vd_vdot
             jp vm_rsx
rsx_vcross:  ld hl,vd_vcross
             jp vm_rsx
rsx_vlen:    ld hl,vd_vlen
             jp vm_rsx
rsx_vnorm:   ld hl,vd_vnorm
             jp vm_rsx
rsx_vlerp:   ld hl,vd_vlerp
             jp vm_rsx
rsx_vrefl:   ld hl,vd_vrefl
             jp vm_rsx
rsx_vdist:   ld hl,vd_vdist
             jp vm_rsx
rsx_vangle:  ld hl,vd_vangle
             jp vm_rsx
rsx_vproj:   ld hl,vd_vproj
             jp vm_rsx
rsx_vmin:    ld hl,vd_vmin
             jp vm_rsx
rsx_vmax:    ld hl,vd_vmax
             jp vm_rsx
rsx_mident:  ld hl,vd_mident
             jp vm_rsx
rsx_mrot:    ld hl,vd_mrot
             jp vm_rsx
rsx_mmul:    ld hl,vd_mmul
             jp vm_rsx
rsx_mtrans:  ld hl,vd_mtrans
             jp vm_rsx
rsx_mscale:  ld hl,vd_mscale
             jp vm_rsx
rsx_mpersp:  ld hl,vd_mpersp
             jp vm_rsx
rsx_mlook:   ld hl,vd_mlook
             jp vm_rsx
rsx_minv:    ld hl,vd_minv
             jp vm_rsx
rsx_mxform:  ld hl,vd_mxform
             jp vm_rsx
rsx_mtransp: ld hl,vd_mtransp
             jp vm_rsx
rsx_mrotv:   ld hl,vd_mrotv
             jp vm_rsx
rsx_mortho:  ld hl,vd_mortho
             jp vm_rsx
rsx_mdet:    ld hl,vd_mdet
             jp vm_rsx
rsx_mxdir:   ld hl,vd_mxdir
             jp vm_rsx
rsx_meuler:  ld hl,vd_meuler
             jp vm_rsx
rsx_qaxis:   ld hl,vd_qaxis
             jp vm_rsx
rsx_qmul:    ld hl,vd_qmul
             jp vm_rsx
rsx_qslerp:  ld hl,vd_qslerp
             jp vm_rsx
rsx_qmat:    ld hl,vd_qmat
             jp vm_rsx
rsx_qrot:    ld hl,vd_qrot
             jp vm_rsx
rsx_qconj:   ld hl,vd_qconj
             jp vm_rsx
rsx_qeuler:  ld hl,vd_qeuler
             jp vm_rsx
rsx_rayplane: ld hl,vd_rayplane
             jp vm_rsx
rsx_raytri:  ld hl,vd_raytri
             jp vm_rsx
rsx_raysph:  ld hl,vd_raysph
             jp vm_rsx
rsx_plane:   ld hl,vd_plane
             jp vm_rsx
rsx_trinorm: ld hl,vd_trinorm
             jp vm_rsx
rsx_bary:    ld hl,vd_bary
             jp vm_rsx
rsx_pdist:   ld hl,vd_pdist
             jp vm_rsx
rsx_sphhit:  ld hl,vd_sphhit
             jp vm_rsx
rsx_boxhit:  ld hl,vd_boxhit
             jp vm_rsx
rsx_atan2:   ld hl,vd_atan2
             jp vm_rsx
rsx_asin:    ld hl,vd_asin
             jp vm_rsx
rsx_acos:    ld hl,vd_acos
             jp vm_rsx
rsx_hypot:   ld hl,vd_hypot
             jp vm_rsx
rsx_clamp:   ld hl,vd_clamp
             jp vm_rsx
rsx_smooth:  ld hl,vd_smooth
             jp vm_rsx
rsx_lerp:    ld hl,vd_lerp
             jp vm_rsx
rsx_fmod:    ld hl,vd_fmod
             jp vm_rsx
rsx_wrap:    ld hl,vd_wrap
             jp vm_rsx

vd_vadd:     db VM_VADD,"VVv",0
vd_vsub:     db VM_VSUB,"VVv",0
vd_vmul:     db VM_VMUL,"VVv",0
vd_vscale:   db VM_VSCALE,"VSv",0
vd_vdot:     db VM_VDOT,"VVs",0
vd_vcross:   db VM_VCROSS,"VVx",0
vd_vlen:     db VM_VLEN,"Vs",0
vd_vnorm:    db VM_VNORM,"Vv",0
vd_vlerp:    db VM_VLERP,"VVSv",0
vd_vrefl:    db VM_VREFL,"VVv",0
vd_vdist:    db VM_VDIST,"VVs",0
vd_vangle:   db VM_VANGLE,"VVs",0
vd_vproj:    db VM_VPROJ,"VVv",0
vd_vmin:     db VM_VMIN,"VVv",0
vd_vmax:     db VM_VMAX,"VVv",0
vd_mident:   db VM_MIDENT,"m",0
vd_mrot:     db VM_MROT,"ISm",0
vd_mmul:     db VM_MMUL,"MMm",0
vd_mtrans:   db VM_MTRANS,"Tm",0
vd_mscale:   db VM_MSCALE,"Tm",0
vd_mpersp:   db VM_MPERSP,"SSSSm",0
vd_mlook:    db VM_MLOOK,"TTTm",0
vd_minv:     db VM_MINV,"Mm",0
vd_mxform:   db VM_MXFORM,"MVv",0
vd_mtransp:  db VM_MTRANSP,"Mm",0
vd_mrotv:    db VM_MROTV,"TSm",0
vd_mortho:   db VM_MORTHO,"SSSSSSm",0
vd_mdet:     db VM_MDET,"Ms",0
vd_mxdir:    db VM_MXDIR,"MTt",0
vd_meuler:   db VM_MEULER,"Tm",0
vd_qaxis:    db VM_QAXIS,"TSf",0
vd_qmul:     db VM_QMUL,"FFf",0
vd_qslerp:   db VM_QSLERP,"FFSf",0
vd_qmat:     db VM_QMAT,"Fm",0
vd_qrot:     db VM_QROT,"FTt",0
vd_qconj:    db VM_QCONJ,"Ff",0
vd_qeuler:   db VM_QEULER,"Tf",0
vd_rayplane: db VM_RAYPLANE,"TTTTs",0
vd_raytri:   db VM_RAYTRI,"TTTTTt",0
vd_raysph:   db VM_RAYSPH,"TTTSs",0
vd_plane:    db VM_PLANE,"TTTf",0
vd_trinorm:  db VM_TRINORM,"TTTt",0
vd_bary:     db VM_BARY,"TTTTt",0
vd_pdist:    db VM_PDIST,"TFs",0
vd_sphhit:   db VM_SPHHIT,"TSTSs",0
vd_boxhit:   db VM_BOXHIT,"VVVVs",0
vd_atan2:    db VM_ATAN2,"SSs",0
vd_asin:     db VM_ASIN,"Ss",0
vd_acos:     db VM_ACOS,"Ss",0
vd_hypot:    db VM_HYPOT,"SSs",0
vd_clamp:    db VM_CLAMP,"SSSs",0
vd_smooth:   db VM_SMOOTH,"SSSs",0
vd_lerp:     db VM_LERP,"SSSs",0
vd_fmod:     db VM_FMOD,"SSs",0
vd_wrap:     db VM_WRAP,"SSSs",0

;; vm_rsx: HL = the descriptor, A = the parameter count, IX = the parameters
vm_rsx:
        ld (iy+WS_VMT),l
        ld (iy+WS_VMT+1),h
        ld (iy+WS_N),a
        call vm_size
        ld a,(hl)
        ld (iy+WS_FN),a
        inc hl
        ld b,0                  ; the kinds: one a parameter
vr_cnt: ld a,(hl)
        or a
        jr z,vr_cnt2
        inc b
        inc hl
        jr vr_cnt
vr_cnt2:
        ld a,(iy+WS_N)
        cp b
        jp nz,err_params
        ;; first every variable is checked (nothing sent yet): each S, and the result
        call vm_first
vr_chk: ld a,(hl)
        or a
        jr z,vr_send
        push hl
        push de
        call vm_param           ; HL = the parameter's value
        cp "S"
        jr z,vr_cs
        cp "s"
        jr z,vr_cr
        cp "x"
        jr nz,vr_cn
        ld a,(iy+WS_VD)
        cp 2
        jr nz,vr_cn
vr_cr:  call num_target         ; the result's variable: A = its format
        jr nc,vr_bad
        cp FMT_INT
        jr nz,vr_cn
        set 7,(iy+WS_FN)        ; the one number as a BASIC integer
        jr vr_cn
vr_cs:  call num_target
        jr nc,vr_bad
vr_cn:  pop de
        pop hl
        dec de
        dec de
        inc hl
        jr vr_chk
vr_bad: pop de
        pop hl
        ret
vr_send:
        ld hl,0
        call vm_header          ; fn d, n = 0
        call vm_first
vr_in:  ld a,(hl)
        inc hl
        ld c,a
        ld a,(hl)               ; the next kind: none, so C is the result's
        or a
        jr z,vr_out
        push hl
        push de
        call vm_param
        ld a,c
        call vm_put
        pop de
        pop hl
        dec de
        dec de
        jr vr_in
vr_out: call vm_param           ; HL = where the result goes
        call vm_done
        ret nc                  ; OVF or DIV0: the message, nothing stored
        ld a,c
        cp "s"
        jr z,vr_sc
        cp "x"
        jr nz,vr_arr
        ld a,(iy+WS_VD)
        cp 2
        jr z,vr_sc
        ld a,"v"
vr_arr: call kind_len           ; DE = its bytes
        jr vm_read
vr_sc:  ld de,5
        bit 7,(iy+WS_FN)
        jr z,vm_read
        ld e,2
        ;; fall into vm_read

;; vm_read: DE bytes of results into HL..
vm_read:
        ld c,P_COPRO_RES and &FF
        jp in_block

;; vm_send: DE bytes from HL.. as operands
vm_send:
        ld c,P_COPRO_DATA and &FF
        jp out_block

;; vm_size: (IY+WS_VD) = |VSIZE's vector size (3 until set)
vm_size:
        ld a,(iy+WS_VSIZE)
        or a
        jr nz,vs_set
        ld a,3
vs_set: ld (iy+WS_VD),a
        ret

;; vm_header: HL = n. The command, after everything before it has run: VMATH fn d n
vm_header:
        push hl
        call wait_idle
        call drain
        ld a,C_VMATH
        call command
        ld a,(iy+WS_FN)
        call operand
        ld a,(iy+WS_VD)
        call operand
        pop hl
        ld a,l
        call operand
        ld a,h
        jp operand

;; vm_done: wait for the result. Carry set: fine; else OVF or DIV0 (results dropped, the
;; message printed), Carry clear. Keeps BC, DE, HL.
vm_done:
        push bc
        push hl
        call wait_idle
        ld bc,P_COPRO_STAT
        in a,(c)
        and ST_OVF+ST_DIV0
        jr nz,vdn_bad
        pop hl
        pop bc
        scf
        ret
vdn_bad:
        push af
        call drain
        pop af
        and ST_DIV0
        ld hl,msg_err_div0
        jr nz,vdn_msg
        ld hl,msg_err_ovf
vdn_msg:
        call print_str
        pop hl
        pop bc
        or a
        ret

;; vm_first: HL = the descriptor's kinds, DE -> the first parameter typed (IX + 2(n-1))
vm_first:
        ld a,(iy+WS_N)
        dec a
        add a,a
        ld e,a
        ld d,0
        push ix
        pop hl
        add hl,de
        ex de,hl
        ld l,(iy+WS_VMT)
        ld h,(iy+WS_VMT+1)
        inc hl
        ret

;; vm_param: DE -> a parameter: HL = its value (A kept)
vm_param:
        ex de,hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ex de,hl
        ret

;; kind_len: A = a kind (either case) -> DE = its bytes: M 80, F 20, T 15, V the vector size x 5
kind_len:
        and &DF
        ld de,80
        cp "M"
        ret z
        ld e,20
        cp "F"
        ret z
        ld e,15
        cp "T"
        ret z
        ld a,(iy+WS_VD)
        ld e,a
        add a,a
        add a,a
        add a,e
        ld e,a
        ret

;; vm_put: A = an input's kind, HL = the parameter: its numbers as operands
vm_put:
        push bc
        cp "I"
        jr z,vp_int
        cp "S"
        jr nz,vp_arr
        dec hl
        ld a,(hl)               ; the variable's type: 4 real, 1 integer
        inc hl
        cp 4
        ld de,5
        jr z,vp_send
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; the integer's value
vp_int: call int_real
        pop bc
        ret
vp_arr: call kind_len
vp_send:
        call vm_send
        pop bc
        ret

;; int_real: HL = a signed integer, sent as a 5-byte CPC real
int_real:
        ld bc,P_COPRO_DATA
        ld a,h
        or l
        jr z,ir_zero
        ld a,h
        and &80
        ld d,a                  ; D = the sign
        jr z,ir_pos
        xor a
        sub l
        ld l,a
        sbc a,a
        sub h
        ld h,a                  ; HL = -HL (-32768 stays &8000: its size)
ir_pos: ld e,128+16             ; 0.1xxx x 2^16 once bit 15 is set
ir_norm:
        bit 7,h
        jr nz,ir_done
        add hl,hl
        dec e
        jr ir_norm
ir_done:
        ld a,h
        and &7F
        or d
        ld h,a
        xor a
        out (c),a
        out (c),a
        out (c),l
        out (c),h
        out (c),e
        ret
ir_zero:
        out (c),a
        out (c),a
        out (c),a
        out (c),a
        out (c),a
        ret

;; |VSIZE,n: vectors are n numbers (2-4) from now on (3 to start with)
rsx_vsize:
        cp 1
        jp nz,err_params
        ld a,(ix+1)
        or a
        jp nz,err_arg
        ld a,(ix+0)
        cp 2
        jp c,err_arg
        cp 5
        jp nc,err_arg
        ld (iy+WS_VSIZE),a
        ret

;; vm_mul: A x DE -> HL (A small)
vm_mul: ld hl,0
        or a
        ret z
vml_l:  add hl,de
        dec a
        jr nz,vml_l
        ret

;; |MXFORMN,@m(0),@src(0),@dst(0),n: n points of |VSIZE numbers through matrix m (as
;; |MXFORM), src to dst (they may be the same array). Sent in parts of 200 numbers at most.
rsx_mxformn:
        cp 4
        jp nz,err_params
        call vm_size
        ld (iy+WS_FN),VM_MXFORMN
        ld l,(ix+4)
        ld h,(ix+5)
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        ld l,(ix+2)
        ld h,(ix+3)
        ld (iy+WS_BD),l
        ld (iy+WS_BD+1),h
        ld l,(ix+0)
        ld h,(ix+1)
        bit 7,h
        jp nz,err_arg
mxn_lp: ld a,h
        or l
        ret z
        ld (iy+WS_BN),l
        ld (iy+WS_BN+1),h
        ;; this part: k = min(n, 200 / size) points
        ld a,(iy+WS_VD)
        ld c,100
        cp 2
        jr z,mxn_k
        ld c,66
        cp 3
        jr z,mxn_k
        ld c,50
mxn_k:  ld a,h
        or a
        jr nz,mxn_big
        ld a,l
        cp c
        jr c,mxn_small
mxn_big:
        ld l,c
        ld h,0
mxn_small:
        ld (iy+WS_K),l          ; k
        call vm_header          ; fn d k
        ld l,(ix+6)
        ld h,(ix+7)
        ld de,80
        call vm_send            ; the matrix
        call mxn_bytes          ; DE = k x size x 5
        ld l,(iy+WS_BS)
        ld h,(iy+WS_BS+1)
        call vm_send
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        call vm_done
        ret nc
        call mxn_bytes
        ld l,(iy+WS_BD)
        ld h,(iy+WS_BD+1)
        call vm_read
        ld (iy+WS_BD),l
        ld (iy+WS_BD+1),h
        ld l,(iy+WS_BN)
        ld h,(iy+WS_BN+1)
        ld e,(iy+WS_K)
        ld d,0
        or a
        sbc hl,de
        jr mxn_lp
mxn_bytes:
        ld a,(iy+WS_VD)
        ld e,a
        add a,a
        add a,a
        add a,e                 ; size x 5
        ld e,a
        ld d,0
        ld a,(iy+WS_K)
        call vm_mul
        ex de,hl
        ret

;; |MPROJ,@m(0),@src(0),n,w,h,@x%(0),@y%(0): n 3D points through matrix m (a camera and a
;; perspective), divided by w, onto a w x h screen (y down): into the integer arrays x% and
;; y%. A point behind the eye gives -32768. Parts of 250 points at most.
rsx_mproj:
        cp 7
        jp nz,err_params
        ld (iy+WS_VD),3
        ld (iy+WS_FN),VM_MPROJ
        ld l,(ix+10)
        ld h,(ix+11)
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        ld l,(ix+2)
        ld h,(ix+3)
        ld (iy+WS_BD),l
        ld (iy+WS_BD+1),h       ; x%
        ld l,(ix+0)
        ld h,(ix+1)
        ld (iy+WS_BY),l
        ld (iy+WS_BY+1),h       ; y%
        ld l,(ix+8)
        ld h,(ix+9)
        bit 7,h
        jp nz,err_arg
mpj_lp: ld a,h
        or l
        ret z
        ld (iy+WS_BN),l
        ld (iy+WS_BN+1),h
        ld a,h
        or a
        jr nz,mpj_big
        ld a,l
        cp 250
        jr c,mpj_small
mpj_big:
        ld l,250
        ld h,0
mpj_small:
        ld (iy+WS_K),l
        call vm_header
        ld l,(ix+12)
        ld h,(ix+13)
        ld de,80
        call vm_send            ; the matrix
        ld l,(ix+6)
        ld h,(ix+7)
        call int_real           ; w
        ld l,(ix+4)
        ld h,(ix+5)
        call int_real           ; h
        ld de,15
        ld a,(iy+WS_K)
        call vm_mul
        ex de,hl                ; DE = k x 15
        ld l,(iy+WS_BS)
        ld h,(iy+WS_BS+1)
        call vm_send
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        call vm_done
        ret nc
        ld e,(iy+WS_K)          ; each point: x then y, 2 bytes each
mpj_rd: ld l,(iy+WS_BD)
        ld h,(iy+WS_BD+1)
        push de
        ld de,2
        call vm_read
        pop de
        ld (iy+WS_BD),l
        ld (iy+WS_BD+1),h
        ld l,(iy+WS_BY)
        ld h,(iy+WS_BY+1)
        push de
        ld de,2
        call vm_read
        pop de
        ld (iy+WS_BY),l
        ld (iy+WS_BY+1),h
        dec e
        jr nz,mpj_rd
        ld l,(iy+WS_BN)
        ld h,(iy+WS_BN+1)
        ld e,(iy+WS_K)
        ld d,0
        or a
        sbc hl,de
        jp mpj_lp

;; ---------------------------------------------------------------- textures
;; |TEXLOAD,slot,w,h,address: texture slot (0-15), w x h dots (1, 2, 4 ... 128 each), from the
;; CPC's memory there: a byte a dot (a V9990 dot value: in |GFX's mode a colour, G3 R3 B2),
;; row by row. Card memory &520000 + slot x &4000, sent in parts of 2048.
rsx_texload:
        cp 4
        jp nz,err_params
        ld b,(ix+6)
        ld d,(ix+4)
        ld e,(ix+2)
        call tex_def
        ret nc
        ld a,(ix+4)
        ld e,(ix+2)
        ld d,0
        call vm_mul             ; HL = w x h
        ld (iy+WS_BN),l
        ld (iy+WS_BN+1),h
        ex de,hl
        ld l,(ix+0)
        ld h,(ix+1)             ; the CPC's address
        call wm_check
        ret nc
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        ld a,(ix+6)
        and 3
        rrca
        rrca                    ; (slot AND 3) x &40: the address's middle byte
        ld (iy+WS_BD+1),a
        ld (iy+WS_BD),0
        ld a,(ix+6)
        srl a
        srl a
        add a,&52
        ld (iy+WS_K),a          ; its top byte
tl_lp:  ld l,(iy+WS_BN)
        ld h,(iy+WS_BN+1)
        ld a,h
        or l
        ret z
        ld de,2048
        or a
        sbc hl,de
        jr nc,tl_go             ; 2048 or more left: a part of 2048
        add hl,de
        ex de,hl                ; DE = what is left
tl_go:  ld (iy+WS_BY),e
        ld (iy+WS_BY+1),d
        call wait_idle
        ld a,C_MEM_WRITE
        call command
        ld a,(iy+WS_BD)
        call operand
        ld a,(iy+WS_BD+1)
        call operand
        ld a,(iy+WS_K)
        call operand
        ld a,(iy+WS_BY)
        call operand
        ld a,(iy+WS_BY+1)
        call operand
        ld e,(iy+WS_BY)
        ld d,(iy+WS_BY+1)
        ld l,(iy+WS_BS)
        ld h,(iy+WS_BS+1)
        call vm_send
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        ld e,(iy+WS_BY)
        ld d,(iy+WS_BY+1)
        ld l,(iy+WS_BD)
        ld h,(iy+WS_BD+1)
        add hl,de
        ld (iy+WS_BD),l
        ld (iy+WS_BD+1),h
        ld l,(iy+WS_BN)
        ld h,(iy+WS_BN+1)
        or a
        sbc hl,de
        ld (iy+WS_BN),l
        ld (iy+WS_BN+1),h
        jr tl_lp

;; ---------------------------------------------------------------- the OPL4 and songs
;; |OPL,reg,value: an FM register (0-511: &100 on is the second bank)
rsx_opl:
        cp 2
        jp nz,err_params
        ld l,(ix+2)
        ld h,(ix+3)
        ld a,(ix+0)
;; fm_out: FM register HL = A (BC changed)
fm_out: push af
        ld bc,P_OPL4_FM
        bit 0,h
        jr z,fo_1
        ld c,(P_OPL4_FM + 2) and &FF
fo_1:   out (c),l
        inc c
        pop af
        out (c),a
        ret
;; |OPW,reg,value: a register of its sample part (0-255)
rsx_opw:
        cp 2
        jp nz,err_params
        ld hl,&105              ; an OPL4 now, not an OPL3
        ld a,3
        call fm_out
        ld bc,P_OPL4_WAVE
        ld a,(ix+2)
        out (c),a
        inc c
        ld a,(ix+0)
        out (c),a
        ret

;; fm_chan: A = a channel 0-17 -> HL = its register offset (&000-&008, &100-&108), carry clear;
;; else "Improper argument" printed and carry set
fm_chan:
        ld h,0
        cp 9
        jr c,fc_1
        inc h
        sub 9
        cp 9
        jr c,fc_1
        call err_arg
        scf
        ret
fc_1:   ld l,a
        or a
        ret
;; |FMINS,channel,@i%(0): 11 numbers, an AdLib instrument (an SBI file's order): &20 &40 &60 &80 &E0, each
;; the modulator's then the carrier's, then &C0
rsx_fmins:
        cp 2
        jp nz,err_params
        ld a,(ix+2)
        call fm_chan
        ret c
        push hl
        ld hl,&105              ; an OPL3's 18 channels and 8 waveforms
        ld a,1
        call fm_out
        pop hl
        ld e,(ix+0)
        ld d,(ix+1)             ; DE -> the numbers
        push hl
        ld a,l                  ; the channel's operators: 0 1 2 8 9 10 16 17 18
        ld c,0
fi_1:   cp 3
        jr c,fi_2
        sub 3
        ld b,a
        ld a,c
        add a,8
        ld c,a
        ld a,b
        jr fi_1
fi_2:   add a,c
        ld l,a
        ld c,&20                ; the register group
fi_3:   push bc
        push hl
        ld a,l
        add a,c
        ld l,a
        ld a,(de)
        inc de
        inc de
        call fm_out             ; the modulator's
        inc l
        inc l
        inc l
        ld a,(de)
        inc de
        inc de
        call fm_out             ; the carrier's
        pop hl
        pop bc
        ld a,c
        add a,&20
        ld c,a
        cp &A0
        jr nz,fi_4
        ld c,&E0
fi_4:   or a                    ; (&E0 + &20: done)
        jr nz,fi_3
        pop hl
        ld a,l
        add a,&C0
        ld l,a
        ld a,(de)
        and 15
        or &30                  ; both sides
        jp fm_out

;; |FMNOTE,channel,note: a MIDI note (12-107, 60 middle C), or -1: the key up
rsx_fmnote:
        cp 2
        jp nz,err_params
        ld a,(ix+2)
        call fm_chan
        ret c
        ld a,l
        add a,&B0
        ld l,a
        xor a
        call fm_out             ; the key up
        ld a,(ix+1)
        rla
        ret c
        ld a,(ix+0)
        cp 108
        jp nc,err_arg
        sub 12
        jp c,err_arg
        ld d,0                  ; D = octave (the block), A = the note in it
fn_1:   cp 12
        jr c,fn_2
        sub 12
        inc d
        jr fn_1
fn_2:   push hl
        add a,a
        ld l,a
        ld h,0
        ld bc,fn_table
        add hl,bc
        ld e,(hl)
        inc hl
        ld a,(hl)               ; AE = the F-number
        pop hl
        ld b,a
        ld a,d
        add a,a
        add a,a
        or b
        or &20                  ; the key down
        ld d,a
        ld a,l
        sub &10
        ld l,a
        ld a,e
        call fm_out
        ld a,l
        add a,&10
        ld l,a
        ld a,d
        jp fm_out
fn_table:
        dw 346,367,389,412,436,462,490,519,550,582,617,654

;; ================================================================ the CPC's memory by the bus
;; The card stops the Z80 for a millisecond at a time and reads or writes the CPC's memory itself
;; (firmware/src/cpcbus.c). A block is 16K of card memory, 0-191, from &080000; block 255 the canvas.
;; |BPUT,block,address,n[,bank]     card -> CPC
;; |BGET,block,address,n[,bank]     CPC -> card (the RAM, whatever ROM is over it)
rsx_bput:
        ld d,C_BUS_PUT
        jr bu_two
rsx_bget:
        ld d,C_BUS_GET
bu_two: call bus_bank           ; E = the bank, IX -> the last of the three
        ret nc
        ld a,(ix+5)
        or a
        jp nz,err_arg
        ld a,(ix+4)             ; block: &080000 + 16K * block
        ld l,a
        inc a
        jr z,bu_canvas
        ld a,l
        cp 192
        jp nc,err_arg
        rrca
        rrca
        and &C0
        ld h,a                  ; the address's middle byte
        ld a,l
        rrca
        rrca
        and &3F
        add a,8
        ld l,a                  ; and its high one
        jr bu_go
bu_canvas:
        ld a,d
        cp C_BUS_PUT
        jp nz,err_arg
        ld a,(iy+WS_CANVAS)
        cp &FF
        jp z,err_canvas
        ld hl,&00FF
bu_go:  push de
        push hl
        call wait_idle
        call drain
        pop hl
        pop de
        ld a,d
        call command
        xor a
        call operand
        ld a,h
        call operand
        ld a,l
        call operand
        call bus_words          ; the address and the length
bu_end: ld a,e
        call operand            ; the bank
;; bus_done: the job's result; 0 done, or why not
bus_done:
        call wait_idle
        ld bc,P_COPRO_RES
        in a,(c)
bus_say:
        or a
        ret z
        ld hl,msg_err_bus
        dec a
        jr z,bu_msg
        ld hl,msg_err_inuse
        dec a
        jr z,bu_msg
        ld hl,msg_err_bank
        dec a
        jr z,bu_msg
        ld hl,msg_err_arg
bu_msg: jp print_str

;; |BFILL,address,n,byte[,bank]
rsx_bfill:
        ld d,C_BUS_FILL
        call bus_bank
        ret nc
        push de
        call wait_idle
        call drain
        pop de
        ld a,d
        call command
        inc ix
        inc ix
        call bus_words
        dec ix
        dec ix
        ld a,(ix+0)
        call operand
        jr bu_end

;; bus_words: (IX+2) then (IX+0) as operands
bus_words:
        ld a,(ix+2)
        call operand
        ld a,(ix+3)
        call operand
        ld a,(ix+0)
        call operand
        ld a,(ix+1)
        jp operand

;; bus_bank: A = 3 parameters: E = 255 (the banking as it is); 4: the last, 0-7, taken off.
;; Carry clear: neither (said so). Keeps D
bus_bank:
        ld e,255
        cp 3
        jr z,bb_ok
        cp 4
        jr nz,bb_n
        ld e,(ix+0)
        ld a,(ix+1)
        or a
        jr nz,bb_bad
        ld a,e
        cp 8
        jr nc,bb_bad
        inc ix
        inc ix
bb_ok:  scf
        ret
bb_n:   call err_params
        or a
        ret
bb_bad: call err_arg
        or a
        ret

;; |BUS[,@r%]: can the card take the bus, and what CPC is it on?
;; r% = 0: no answer (or in use), 1: 64K, 2: with banked RAM (a 6128)
rsx_bus:
        cp 2
        jp nc,err_params
        push af
        call wait_idle
        call drain
        ld a,C_BUS_LOOK
        call command
        call wait_idle
        ld bc,P_COPRO_RES
        in e,(c)
        in d,(c)
        pop af
        or a
        jr z,bs_say
        ld a,e
        or a
        ld a,0
        jr nz,bs_put
        ld a,d
        inc a
bs_put: ld e,a
        ld d,0
        push ix
        pop hl
        jp store_int
bs_say: ld a,e
        or a
        jp nz,bus_say
        ld hl,msg_bus_64
        dec d
        jp nz,print_str
        ld hl,msg_bus_bank
        jp print_str

;; |SONGPUT,address,n[,1]: n bytes of a song file (MOD, VGM, VGZ or gzipped) from CPC memory (below &C000)
;; into the card; with ,1 on after what was put before
rsx_songput:
        ld (iy+WS_K),0
        cp 2
        jr z,sgp_1
        cp 3
        jp nz,err_params
        ld a,(ix+0)
        ld (iy+WS_K),a
        inc ix
        inc ix
sgp_1:   ld e,(ix+0)
        ld d,(ix+1)
        ld l,(ix+2)
        ld h,(ix+3)
        call wm_check
        ret nc
        ld a,d
        or e
        ret z
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        ld (iy+WS_BN),e
        ld (iy+WS_BN+1),d
        call wait_idle
        ld a,C_SONG_SPACE       ; -> where in the card's memory
        call command
        ld a,e
        call operand
        ld a,d
        call operand
        ld a,(iy+WS_K)
        call operand
        call wait_idle
        ld bc,P_COPRO_RES
        in a,(c)
        ld (iy+WS_BD),a
        in a,(c)
        ld (iy+WS_BD+1),a
        in a,(c)
        ld (iy+WS_K),a
        or a
        jp z,err_full           ; no room
        call sgp_bus
        ret z
sgp_lp:  ld l,(iy+WS_BN)
        ld h,(iy+WS_BN+1)
        ld a,h
        or l
        ret z
        ld de,2048
        or a
        sbc hl,de
        jr nc,sgp_go
        add hl,de
        ex de,hl
        ld hl,0
sgp_go:  ld (iy+WS_BN),l         ; left after this part
        ld (iy+WS_BN+1),h
        push de
        call wait_idle
        ld a,C_MEM_WRITE
        call command
        ld a,(iy+WS_BD)
        call operand
        ld a,(iy+WS_BD+1)
        call operand
        ld a,(iy+WS_K)
        call operand
        pop de
        push de
        ld a,e
        call operand
        ld a,d
        call operand
        ld l,(iy+WS_BS)
        ld h,(iy+WS_BS+1)
        call vm_send
        ld (iy+WS_BS),l
        ld (iy+WS_BS+1),h
        pop de
        ld l,(iy+WS_BD)
        ld h,(iy+WS_BD+1)
        add hl,de
        ld (iy+WS_BD),l
        ld (iy+WS_BD+1),h
        jr nc,sgp_lp
        inc (iy+WS_K)
        jr sgp_lp

;; sgp_bus: all of it read by the card itself (BUS_GET). Zero: done; not: the Z80 sends it
sgp_bus: call drain
        ld a,C_BUS_GET
        call command
        push iy
        pop hl
        ld de,WS_BD
        add hl,de
        ld a,(hl)
        call operand
        inc hl
        ld a,(hl)
        call operand
        ld a,(iy+WS_K)
        call operand
        ld a,(iy+WS_BS)
        call operand
        ld a,(iy+WS_BS+1)
        call operand
        ld a,(iy+WS_BN)
        call operand
        ld a,(iy+WS_BN+1)
        call operand
        ld a,255
        call operand
        call wait_idle
        ld bc,P_COPRO_RES
        in a,(c)
        or a
        ret

;; |SONG: play what |SONGPUT put; it goes on by itself
rsx_song:
        or a
        jp nz,err_params
        call wait_idle
        ld a,C_SONG_PLAY
        call command
        ld e,6
sg_1:   xor a                   ; (length 0: what was put)
        call operand
        dec e
        jr nz,sg_1
        call wait_idle
        ld bc,P_COPRO_RES
        in a,(c)
        or a
        ret z
        ld hl,msg_song
        jp print_str
msg_song: db "Not a song this card can play",13,10,0
rsx_songoff:
        call wait_idle
        ld a,C_SONG_STOP
        jp command

;; |SONGGET,@s%: seconds played, -1 when nothing plays
rsx_songget:
        cp 1
        jp nz,err_params
        ld l,(ix+0)
        ld h,(ix+1)
        push hl
        call num_target
        pop hl
        ret nc
        cp FMT_INT
        jp nz,err_intvar
        push hl
        call wait_idle
        ld a,C_SONG_STAT
        call command
        call wait_idle
        ld bc,P_COPRO_RES
        in d,(c)                ; playing
        in a,(c)
        in a,(c)
        in a,(c)
        in l,(c)
        in h,(c)
        ld e,32                 ; (its title: not wanted)
sgt_1:  in a,(c)
        dec e
        jr nz,sgt_1
        ex de,hl
        ld a,h
        or a
        jr nz,sgt_2
        ld de,-1
sgt_2:  pop hl
        ld (hl),e
        inc hl
        ld (hl),d
        ret

;; |SCOPE,kind[,x,y,w,h]: the card draws the sound on the V9990 by itself, each picture: 1 the wave of
;; each channel that plays, 2 the spectrum, 3 both, 0 no more. In the box, or the whole screen
rsx_scope:
        ld de,C_SCOPE*256+5
        cp e
        jp z,words_cmd
        ld e,1
        cp e
        jp nz,err_params
        call words_cmd
        ld e,8
sco_1:  xor a                   ; (w 0: the viewport)
        call operand
        dec e
        jr nz,sco_1
        ret

;; tex_def: B = slot, D = w, E = h: TEX_DEF. Carry set: fine; else "Improper argument"
tex_def:
        push de
        push bc
        call wait_idle
        ld a,C_TEX_DEF
        call command
        pop bc
        ld a,b
        call operand
        pop de
        ld a,d
        call operand
        ld a,e
        call operand
;; ovf_check: after the command has run, Carry set when it set neither OVF nor DIV0; else
;; "Improper argument" and Carry clear
ovf_check:
        call wait_idle
        ld bc,P_COPRO_STAT
        in a,(c)
        and ST_OVF+ST_DIV0
        scf
        ret z
        call drain
        ld hl,msg_err_arg
        call print_str
        or a
        ret

;; |TEXGRAB,slot,w,h,x,y: texture slot w x h from the V9990's picture at x, y (the page being
;; drawn when double buffered): draw it with the G commands, then grab it
rsx_texgrab:
        cp 5
        jp nz,err_params
        ld b,(ix+8)
        ld d,(ix+6)
        ld e,(ix+4)
        call tex_def
        ret nc
        ld a,C_TEX_GRAB
        call command
        ld a,(ix+8)
        call operand
        ld a,2
        call first_param        ; HL = x
        ld e,2
        jp send_words           ; x, y

;; |MTEX,id,slot,nf,@uv%(0): solid model id's first nf faces (as |MFACES gave them) textured
;; from slot, each face's corners at u0,v0, u1,v1, u2,v2, u3,v3 (texels, 8 numbers a face,
;; from integer array uv%); slot 255: plain colours again. Perspective correct, lit when
;; |MFACES asked for shading.
rsx_mtex:
        cp 4
        jp nz,err_params
        call wait_idle
        ld a,C_MODEL_UV
        call command
        ld a,(ix+6)
        call operand            ; id
        ld a,(ix+4)
        call operand            ; slot
        ld a,(ix+2)
        call operand            ; faces
        ld de,8
        call vm_mul
        ex de,hl                ; DE = faces x 8
        ld l,(ix+0)
        ld h,(ix+1)
        call send_lows
        call ovf_check
        ret

;; |GPTRI,slot,@t%(0): one textured triangle on the V9990, perspective correct. t%: for each
;; corner x, y, w (its depth, more than 0), u, v (texels): 15 integers
rsx_gptri:
        cp 2
        jp nz,err_params
        call wait_idle
        ld a,C_TRI_PERSP
        call command
        ld a,(ix+2)
        call operand            ; slot
        xor a
        call operand            ; flags
        ld l,(ix+0)
        ld h,(ix+1)
        ld b,3
gp_lp:  push bc
        ld de,6
        call vm_send            ; x, y, w
        call gp_tex             ; u
        call gp_tex             ; v
        pop bc
        djnz gp_lp
        call ovf_check
        ret
gp_tex: xor a                   ; texels x 256
        call operand
        ld a,(hl)
        call operand
        inc hl
        inc hl
        ret

;; ---------------------------------------------------------------- errors
err_params:
        ld hl,msg_err_params
        jp print_str
err_addr:
        ld hl,msg_err_addr
        jp print_str
err_self:
        ld hl,msg_err_self
        jp print_str
err_full:
        ld hl,msg_err_full
        jp print_str
err_canvas:
        ld hl,msg_err_canvas
        jp print_str
err_real:
        ld hl,msg_err_real
        jp print_str
err_arg:
        ld hl,msg_err_arg
        jp print_str
err_div0:
        ld hl,msg_err_div0
        jp print_str
err_overflow:
        ld hl,msg_err_ovf
        jp print_str

;; ---------------------------------------------------------------- print helpers
;; print_str: HL = text, 0 terminated. Corrupts AF, HL.
print_str:
        ld a,(hl)
        inc hl
        or a
        ret z
        call TXT_OUTPUT
        jr print_str

;; print_hex: A as two hex digits. Corrupts AF.
print_hex:
        push af
        rrca
        rrca
        rrca
        rrca
        call ph_nibble
        pop af
ph_nibble:
        and &0F
        add a,"0"
        cp "9"+1
        jr c,ph_out
        add a,"A"-"9"-1
ph_out:
        jp TXT_OUTPUT

;; print_dec: A (0-255) in decimal, no leading zeros. Keeps DE and HL; corrupts AF, BC.
print_dec:
        push de
        ld e,0                  ; e = 1 once a digit has been printed
        ld d,100
        call pd_digit
        ld d,10
        call pd_digit
        add a,"0"               ; the units digit, always printed
        call TXT_OUTPUT
        pop de
        ret
;; A = value, D = divisor, E = printed flag. Out: A = remainder.
pd_digit:
        ld b,"0"-1
pd_loop:
        inc b
        sub d
        jr nc,pd_loop
        add a,d                 ; undo the subtraction that went below zero
        ld c,a                  ; the remainder
        ld a,b
        cp "0"
        jr nz,pd_print          ; not a zero: print it
        ld a,e
        or a
        jr z,pd_skip            ; a leading zero: skip it
        ld a,"0"
pd_print:
        call TXT_OUTPUT
        ld e,1
pd_skip:
        ld a,c
        ret

;; ---------------------------------------------------------------- text
msg_sign:       db " Ultraboost v0.1 (",0
msg_sign2:      db " free ROM slots)",13,10,13,10,0
msg_ub1:        db "Ultraboost card ID &",0
msg_ub2:        db ", ROM slots ",0
msg_ub3:        db ", free ",0
msg_ub4:        db ", this ROM ",0
msg_roms:       db "Card ROMs: ",0
msg_roms_end:   db 13,10,"(* = built in)",13,10,0
msg_loaded:     db "ROM loaded. Reset to start a background ROM.",13,10,0
msg_off:        db "Done. Reset to take it out.",13,10,0
msg_err_params: db "Wrong number of parameters",13,10,0
msg_err_addr:   db "Address must be &4000-&8000",13,10,0
msg_err_self:   db "That is the Ultraboost ROM",13,10,0
msg_err_full:   db "No free ROM slot",13,10,0
msg_err_canvas: db "No canvas: use |CANVAS first",13,10,0
msg_err_real:   db "Use real variables: @x!",13,10,0
msg_err_font:   db "Font not saved (font 1-7, written?)",13,10,0
msg_err_save:   db "Not saved: the card's flash",13,10,0
msg_err_var:    db "Use a simple variable: @r% or @r!",13,10,0
msg_err_intvar: db "Use integer variables: @x%",13,10,0
msg_err_arg:    db "Improper argument",13,10,0
msg_err_div0:   db "Division by zero",13,10,0
msg_err_ovf:    db "Overflow",13,10,0
msg_err_bus:    db "The CPC's bus did not answer",13,10,0
msg_err_inuse:  db "Disc or tape in use",13,10,0
msg_err_bank:   db "This CPC has no banked RAM",13,10,0
msg_bus_64:     db "The card can take the bus. 64K CPC",13,10,0
msg_bus_bank:   db "The card can take the bus. 128K CPC",13,10,0
msg_err_mem:    db "Memory to send must be below &C000",13,10,0
msg_copro1:     db "Coprocessor v",0
msg_copro2:     db ", status &",0
msg_crlf:       db 13,10,0

        assert $ <= &10000      ; fits in 16K
end_of_rom:
