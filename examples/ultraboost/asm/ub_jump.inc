;; ub_jump.inc - the Ultraboost ROM's entry points (made by tools/make_jumptable.py: don't edit)
;;
;; call ub_find once (carry: the ROM is there). Then, for each command:
;;     ld ix,params    ; a word each, the LAST parameter first (as BASIC leaves them)
;;     ld a,count
;;     ld hl,J_GLINE
;;     call ub_call
;; AF BC DE HL IX IY are changed. Not from an interrupt.

J_ULTRABOOST   equ &C006
J_OBJ          equ &C009
J_GOBJS        equ &C00C
J_COBJS        equ &C00F
J_GMODEL       equ &C012
J_CMODEL       equ &C015
J_BMODEL       equ &C018
J_SGRAB        equ &C01B
J_KEYS         equ &C01E
J_GFLIP        equ &C021
J_GWAIT        equ &C024
J_WAITKEY      equ &C027
J_VSYNC        equ &C02A
J_HIT          equ &C02D
J_HHIT         equ &C030
J_HMOVE        equ &C033
J_HSPR         equ &C036
J_HVEL         equ &C039
J_GPLOT        equ &C03C
J_GTEST        equ &C03F
J_CPLOT        equ &C042
J_GLINE        equ &C045
J_CLINE        equ &C048
J_GBOX         equ &C04B
J_CBOX         equ &C04E
J_GRECT        equ &C051
J_GCLS         equ &C054
J_CCLS         equ &C057
J_GTEXT        equ &C05A
J_CTEXT        equ &C05D
J_TSTYLE       equ &C060
J_CSHOW        equ &C063
J_BPUT         equ &C066
J_BGET         equ &C069
J_BFILL        equ &C06C
J_GLIST        equ &C06F
J_GSCROLL      equ &C072
J_GTRI         equ &C075
J_GDISC        equ &C078
J_GCIRCLE      equ &C07B
J_GSPR         equ &C07E
J_CSPR         equ &C081
J_OVEL         equ &C084
J_OPOS         equ &C087
J_GPTRI        equ &C08A
J_CMUL         equ &C08D
J_CDIV         equ &C090
J_CSIN         equ &C093
J_CCOS         equ &C096
J_CSQR         equ &C099
J_CATN         equ &C09C
J_MIDENT       equ &C09F
J_MROT         equ &C0A2
J_MMUL         equ &C0A5
J_MTRANS       equ &C0A8
J_MSCALE       equ &C0AB
J_MXFORM       equ &C0AE
J_MXFORMN      equ &C0B1
J_MPROJ        equ &C0B4
J_VADD         equ &C0B7
J_VSUB         equ &C0BA
J_VMUL         equ &C0BD
J_VSCALE       equ &C0C0
J_VDOT         equ &C0C3
J_VCROSS       equ &C0C6
J_VLEN         equ &C0C9
J_VNORM        equ &C0CC
J_VLERP        equ &C0CF
J_VDIST        equ &C0D2
J_MROTV        equ &C0D5
J_QROT         equ &C0D8
J_QMUL         equ &C0DB
J_QSLERP       equ &C0DE
J_QMAT         equ &C0E1
J_ATAN2        equ &C0E4
J_HYPOT        equ &C0E7
J_CLAMP        equ &C0EA
J_LERP         equ &C0ED
J_SMOOTH       equ &C0F0
J_FMOD         equ &C0F3
J_WRAP         equ &C0F6
J_ASIN         equ &C0F9
J_ACOS         equ &C0FC
J_VREFL        equ &C0FF
J_VANGLE       equ &C102
J_VPROJ        equ &C105
J_VMIN         equ &C108
J_VMAX         equ &C10B
J_MLOOK        equ &C10E
J_MPERSP       equ &C111
J_MINV         equ &C114
J_MTRANSP      equ &C117
J_MORTHO       equ &C11A
J_MDET         equ &C11D
J_MXDIR        equ &C120
J_MEULER       equ &C123
J_QAXIS        equ &C126
J_QCONJ        equ &C129
J_QEULER       equ &C12C
J_RAYPLANE     equ &C12F
J_RAYTRI       equ &C132
J_RAYSPH       equ &C135
J_PLANE        equ &C138
J_TRINORM      equ &C13B
J_BARY         equ &C13E
J_PDIST        equ &C141
J_SPHHIT       equ &C144
J_BOXHIT       equ &C147
J_GMANDEL      equ &C14A
J_CMANDEL      equ &C14D
J_MZOOM        equ &C150
J_MVIEW        equ &C153
J_PTILE        equ &C156
J_PFILL        equ &C159
J_PTEXT        equ &C15C
J_PSHAPE       equ &C15F
J_HSHAPE       equ &C162
J_PPAL         equ &C165
J_PMODE        equ &C168
J_MRESET       equ &C16B
J_GFRAMES      equ &C16E
J_GVIEW        equ &C171
J_GBUF         equ &C174
J_TEXGRAB      equ &C177
J_MTEX         equ &C17A
J_VSIZE        equ &C17D
J_GFX          equ &C180
J_CANVAS       equ &C183
J_SDEF         equ &C186
J_SROW         equ &C189
J_SMAP         equ &C18C
J_MDEF         equ &C18F
J_MFACES       equ &C192
J_GINT         equ &C195
J_GCON         equ &C198
J_SCREEN       equ &C19B
J_ASPECT       equ &C19E
J_CFG          equ &C1A1
J_CFGGET       equ &C1A4
J_CFGSAVE      equ &C1A7
J_VREG         equ &C1AA
J_VGET         equ &C1AD
J_VPAL         equ &C1B0
J_VPOKE        equ &C1B3
J_VPEEK        equ &C1B6
J_ROMNEW       equ &C1B9
J_ROMPOKE      equ &C1BC
J_ROMPEEK      equ &C1BF
J_RTRACE       equ &C1C2
J_RTSTAT       equ &C1C5
J_INKS         equ &C1C8
J_RESET        equ &C1CB
J_MCRUN        equ &C1CE
J_TEXLOAD      equ &C1D1
J_FONTGET      equ &C1D4
J_FONTSAVE     equ &C1D7
J_COPRO        equ &C1DA
J_UB           equ &C1DD
J_ROMS         equ &C1E0
J_ROMLOAD      equ &C1E3
J_ROMOFF       equ &C1E6
J_FRACTAL      equ &C1E9
J_HELP         equ &C1EC
J_OPL          equ &C1EF
J_OPW          equ &C1F2
J_FMINS        equ &C1F5
J_FMNOTE       equ &C1F8
J_SONGPUT      equ &C1FB
J_SONG         equ &C1FE
J_SONGOFF      equ &C201
J_SONGGET      equ &C204
J_BUS          equ &C207
J_SCOPE        equ &C20A

;; ub_find: the ROM's number (it can be moved) -> carry: found
ub_find:ld hl,ub_name
        call &BCD4              ; KL FIND COMMAND -> carry, HL = its address, C = the ROM
        ret nc
        ld a,c
        ld (ub_rom),a
        ret
;; ub_call: HL = a J_ address, A = how many parameters, IX -> them
ub_call:push af
        ld a,(ub_rom)
        ld c,a
        pop af
        jp &001B                ; KL FAR PCHL: HL in ROM C (the Kernel gives it its IY)
ub_name:db "U","B"+&80
ub_rom: db 5
