# Calling the Ultraboost from assembly

Made by `tools/make_jumptable.py` from the ROM: run it again after changing the ROM, don't edit this.

There are two ways in. The **jump table** runs the same routines as the RSX commands. The
**coprocessor's ports** skip the ROM and the firmware: faster, for games.

## The jump table

Each entry is a `JP` in the card's upper ROM, 3 bytes apart from &C006, in the order of the ROM's names. The
ROM is number 5 unless its file was renamed, so look it up once. `asm/ub_jump.inc` has every address and two
routines that do the work:

```
        call ub_find            ; once: carry = the ROM is there
        jr nc,no_card
        ld ix,line              ; the parameters, a word each, the LAST one first
        ld a,5                  ; how many
        ld hl,J_GLINE           ; |GLINE,x1,y1,x2,y2,colour
        call ub_call
        ...
line:   dw &E0, 200, 250, 0, 0  ; colour, y2, x2, y1, x1
        include "ub_jump.inc"
```

- A string or an `@variable` is the address of what BASIC would pass: a string's descriptor (length, then its
  address), an integer variable's 2 bytes, a real's 5.
- Where a command gives a result (`@r`, `@v%`), the ROM checks it is a simple BASIC variable by the two bytes in
  front of it. Give yours the same: `db "R"+&80,1` then `res_i: dw 0` for an integer, `db "R"+&80,4` then
  `res_r: ds 5` for a real; pass `res_i` or `res_r`. The coprocessor's ports give results without any of that.
- AF, BC, DE, HL, IX and IY are changed. The parameters must be below &C000. Don't call from an interrupt.
- The addresses can move when a new version of the ROM adds commands: assemble again with its `ub_jump.inc`, or
  look names up with KL FIND COMMAND (&BCD4), which always works (`rsx` in `asm/ub.inc`).

| Address | Name | As an RSX |
| --- | --- | --- |
| &C006 | `J_ULTRABOOST` | `\|ULTRABOOST` |
| &C009 | `J_OBJ` | `\|OBJ,n,id,x,y` |
| &C00C | `J_GOBJS` | `\|GOBJS` |
| &C00F | `J_COBJS` | `\|COBJS` |
| &C012 | `J_GMODEL` | `\|GMODEL,id,ax,ay,az,x,y,size,colour[,bg]` |
| &C015 | `J_CMODEL` | `\|CMODEL,id,ax,ay,az,x,y,size,ink[,bg]` |
| &C018 | `J_BMODEL` | `\|BMODEL,id,ax,ay,az,x,y,size,colour,ink` |
| &C01B | `J_SGRAB` | `\|SGRAB,id,x,y,w,h[,screen]` |
| &C01E | `J_KEYS` | `\|KEYS,@k%,key0[,key1...key15]` |
| &C021 | `J_GFLIP` | `\|GFLIP[,0]` |
| &C024 | `J_GWAIT` | `\|GWAIT` |
| &C027 | `J_WAITKEY` | `\|WAITKEY[,@k%]` |
| &C02A | `J_VSYNC` | `\|VSYNC[,n]` |
| &C02D | `J_HIT` | `\|HIT,a,b,@r` |
| &C030 | `J_HHIT` | `\|HHIT,a,b,@r` |
| &C033 | `J_HMOVE` | `\|HMOVE` |
| &C036 | `J_HSPR` | `\|HSPR,n,pattern,x,y[,palette[,behind]]` |
| &C039 | `J_HVEL` | `\|HVEL,n,dx,dy[,x0,y0,x1,y1]` |
| &C03C | `J_GPLOT` | `\|GPLOT,x,y,c` |
| &C03F | `J_GTEST` | `\|GTEST,x,y,@c%` |
| &C042 | `J_CPLOT` | `\|CPLOT,x,y,ink` |
| &C045 | `J_GLINE` | `\|GLINE,x1,y1,x2,y2,c` |
| &C048 | `J_CLINE` | `\|CLINE,x1,y1,x2,y2,ink` |
| &C04B | `J_GBOX` | `\|GBOX,x,y,w,h,c` |
| &C04E | `J_CBOX` | `\|CBOX,x,y,w,h,ink` |
| &C051 | `J_GRECT` | `\|GRECT,x,y,w,h,c` |
| &C054 | `J_GCLS` | `\|GCLS[,c]` |
| &C057 | `J_CCLS` | `\|CCLS` |
| &C05A | `J_GTEXT` | `\|GTEXT,x,y,c,"text"` |
| &C05D | `J_CTEXT` | `\|CTEXT,x,y,ink,"text"` |
| &C060 | `J_TSTYLE` | `\|TSTYLE,font,size[,bg]` |
| &C063 | `J_CSHOW` | `\|CSHOW[,m]` |
| &C066 | `J_BPUT` | `\|BPUT,block,address,n[,bank]` |
| &C069 | `J_BGET` | `\|BGET,block,address,n[,bank]` |
| &C06C | `J_BFILL` | `\|BFILL,address,n,byte[,bank]` |
| &C06F | `J_GLIST` | `\|GLIST,@c%(0),n[,dx,dy[,@x%(0),@y%(0)]]` |
| &C072 | `J_GSCROLL` | `\|GSCROLL,x,y[,layer]` |
| &C075 | `J_GTRI` | `\|GTRI,x1,y1,x2,y2,x3,y3,c` |
| &C078 | `J_GDISC` | `\|GDISC,x,y,r,c` |
| &C07B | `J_GCIRCLE` | `\|GCIRCLE,x,y,r,c` |
| &C07E | `J_GSPR` | `\|GSPR,id,x,y` |
| &C081 | `J_CSPR` | `\|CSPR,id,x,y` |
| &C084 | `J_OVEL` | `\|OVEL,n,dx,dy[,x0,y0,x1,y1]` |
| &C087 | `J_OPOS` | `\|OPOS,n,@x%,@y%` |
| &C08A | `J_GPTRI` | `\|GPTRI,slot,@t%(0)` |
| &C08D | `J_CMUL` | `\|CMUL,a,b,@r` |
| &C090 | `J_CDIV` | `\|CDIV,a,b,@r` |
| &C093 | `J_CSIN` | `\|CSIN,angle,@r` |
| &C096 | `J_CCOS` | `\|CCOS,angle,@r` |
| &C099 | `J_CSQR` | `\|CSQR,n,@r` |
| &C09C | `J_CATN` | `\|CATN,y,x,@r` |
| &C09F | `J_MIDENT` | `\|MIDENT,@m(0)` |
| &C0A2 | `J_MROT` | `\|MROT,axis,@angle,@m(0)` |
| &C0A5 | `J_MMUL` | `\|MMUL,@a(0),@b(0),@r(0)` |
| &C0A8 | `J_MTRANS` | `\|MTRANS,@t(0),@m(0)` |
| &C0AB | `J_MSCALE` | `\|MSCALE,@s(0),@m(0)` |
| &C0AE | `J_MXFORM` | `\|MXFORM,@m(0),@p(0),@r(0)` |
| &C0B1 | `J_MXFORMN` | `\|MXFORMN,@m(0),@src(0),@dst(0),n` |
| &C0B4 | `J_MPROJ` | `\|MPROJ,@m(0),@src(0),n,w,h,@x%(0),@y%(0)` |
| &C0B7 | `J_VADD` | `\|VADD,@a(0),@b(0),@r(0)` |
| &C0BA | `J_VSUB` | `\|VSUB,@a(0),@b(0),@r(0)` |
| &C0BD | `J_VMUL` | `\|VMUL,@a(0),@b(0),@r(0)` |
| &C0C0 | `J_VSCALE` | `\|VSCALE,@a(0),@s,@r(0)` |
| &C0C3 | `J_VDOT` | `\|VDOT,@a(0),@b(0),@d` |
| &C0C6 | `J_VCROSS` | `\|VCROSS,@a(0),@b(0),@r(0)` |
| &C0C9 | `J_VLEN` | `\|VLEN,@a(0),@l` |
| &C0CC | `J_VNORM` | `\|VNORM,@a(0),@r(0)` |
| &C0CF | `J_VLERP` | `\|VLERP,@a(0),@b(0),@t,@r(0)` |
| &C0D2 | `J_VDIST` | `\|VDIST,@a(0),@b(0),@l` |
| &C0D5 | `J_MROTV` | `\|MROTV,@axis(0),@angle,@m(0)` |
| &C0D8 | `J_QROT` | `\|QROT,@q(0),@v(0),@r(0)` |
| &C0DB | `J_QMUL` | `\|QMUL,@a(0),@b(0),@r(0)` |
| &C0DE | `J_QSLERP` | `\|QSLERP,@a(0),@b(0),@t,@r(0)` |
| &C0E1 | `J_QMAT` | `\|QMAT,@q(0),@m(0)` |
| &C0E4 | `J_ATAN2` | `\|ATAN2,@y,@x,@a` |
| &C0E7 | `J_HYPOT` | `\|HYPOT,@x,@y,@h` |
| &C0EA | `J_CLAMP` | `\|CLAMP,@x,@lo,@hi,@r` |
| &C0ED | `J_LERP` | `\|LERP,@a,@b,@t,@r` |
| &C0F0 | `J_SMOOTH` | `\|SMOOTH,@e0,@e1,@x,@r` |
| &C0F3 | `J_FMOD` | `\|FMOD,@x,@y,@r` |
| &C0F6 | `J_WRAP` | `\|WRAP,@x,@lo,@hi,@r` |
| &C0F9 | `J_ASIN` | `\|ASIN,@s,@a` |
| &C0FC | `J_ACOS` | `\|ACOS,@c,@a` |
| &C0FF | `J_VREFL` | `\|VREFL,@i(0),@n(0),@r(0)` |
| &C102 | `J_VANGLE` | `\|VANGLE,@a(0),@b(0),@g` |
| &C105 | `J_VPROJ` | `\|VPROJ,@a(0),@b(0),@r(0)` |
| &C108 | `J_VMIN` | `\|VMIN,@a(0),@b(0),@r(0)` |
| &C10B | `J_VMAX` | `\|VMAX,@a(0),@b(0),@r(0)` |
| &C10E | `J_MLOOK` | `\|MLOOK,@eye(0),@target(0),@up(0),@m(0)` |
| &C111 | `J_MPERSP` | `\|MPERSP,@fov,@aspect,@near,@far,@m(0)` |
| &C114 | `J_MINV` | `\|MINV,@a(0),@r(0)` |
| &C117 | `J_MTRANSP` | `\|MTRANSP,@a(0),@r(0)` |
| &C11A | `J_MORTHO` | `\|MORTHO,@l,@r,@b,@t,@n,@f,@m(0)` |
| &C11D | `J_MDET` | `\|MDET,@a(0),@d` |
| &C120 | `J_MXDIR` | `\|MXDIR,@m(0),@v(0),@r(0)` |
| &C123 | `J_MEULER` | `\|MEULER,@a(0),@m(0)` |
| &C126 | `J_QAXIS` | `\|QAXIS,@axis(0),@angle,@q(0)` |
| &C129 | `J_QCONJ` | `\|QCONJ,@q(0),@r(0)` |
| &C12C | `J_QEULER` | `\|QEULER,@a(0),@q(0)` |
| &C12F | `J_RAYPLANE` | `\|RAYPLANE,@o(0),@d(0),@p(0),@n(0),@t` |
| &C132 | `J_RAYTRI` | `\|RAYTRI,@o(0),@d(0),@a(0),@b(0),@c(0),@r(0)` |
| &C135 | `J_RAYSPH` | `\|RAYSPH,@o(0),@d(0),@c(0),@r,@t` |
| &C138 | `J_PLANE` | `\|PLANE,@a(0),@b(0),@c(0),@p(0)` |
| &C13B | `J_TRINORM` | `\|TRINORM,@a(0),@b(0),@c(0),@n(0)` |
| &C13E | `J_BARY` | `\|BARY,@p(0),@a(0),@b(0),@c(0),@r(0)` |
| &C141 | `J_PDIST` | `\|PDIST,@p(0),@plane(0),@d` |
| &C144 | `J_SPHHIT` | `\|SPHHIT,@c1(0),@r1,@c2(0),@r2,@h%` |
| &C147 | `J_BOXHIT` | `\|BOXHIT,@min1(0),@max1(0),@min2(0),@max2(0),@h%` |
| &C14A | `J_GMANDEL` | `\|GMANDEL[,iter]` |
| &C14D | `J_CMANDEL` | `\|CMANDEL[,iter]` |
| &C150 | `J_MZOOM` | `\|MZOOM,x,y,f` |
| &C153 | `J_MVIEW` | `\|MVIEW,@x!,@y!,@w!` |
| &C156 | `J_PTILE` | `\|PTILE,layer,col,row,pattern` |
| &C159 | `J_PFILL` | `\|PFILL,layer,col,row,w,h,pattern` |
| &C15C | `J_PTEXT` | `\|PTEXT,layer,col,row,"text"` |
| &C15F | `J_PSHAPE` | `\|PSHAPE,layer,first,shape` |
| &C162 | `J_HSHAPE` | `\|HSHAPE,n,shape` |
| &C165 | `J_PPAL` | `\|PPAL,n,r,g,b` |
| &C168 | `J_PMODE` | `\|PMODE[,50\|60]` |
| &C16B | `J_MRESET` | `\|MRESET` |
| &C16E | `J_GFRAMES` | `\|GFRAMES,@n` |
| &C171 | `J_GVIEW` | `\|GVIEW,x,y,w,h` |
| &C174 | `J_GBUF` | `\|GBUF,on` |
| &C177 | `J_TEXGRAB` | `\|TEXGRAB,slot,w,h,x,y` |
| &C17A | `J_MTEX` | `\|MTEX,id,slot,nf,@uv%(0)` |
| &C17D | `J_VSIZE` | `\|VSIZE,n` |
| &C180 | `J_GFX` | `\|GFX[,60\|50\|0]` |
| &C183 | `J_CANVAS` | `\|CANVAS,rom` |
| &C186 | `J_SDEF` | `\|SDEF,id,w,h[,key]` |
| &C189 | `J_SROW` | `\|SROW,id,row,"dots"` |
| &C18C | `J_SMAP` | `\|SMAP,digit,value` |
| &C18F | `J_MDEF` | `\|MDEF,id,nv,ne,@v%(0),@e%(0)` |
| &C192 | `J_MFACES` | `\|MFACES,id,nf,@f%(0)[,shade]` |
| &C195 | `J_GINT` | `\|GINT,on` |
| &C198 | `J_GCON` | `\|GCON,0\|1\|2` |
| &C19B | `J_SCREEN` | `\|SCREEN,n[,o]` |
| &C19E | `J_ASPECT` | `\|ASPECT,s[,1]` |
| &C1A1 | `J_CFG` | `\|CFG,n,v` |
| &C1A4 | `J_CFGGET` | `\|CFGGET,n,@v%` |
| &C1A7 | `J_CFGSAVE` | `\|CFGSAVE` |
| &C1AA | `J_VREG` | `\|VREG,r,v[,v2...]` |
| &C1AD | `J_VGET` | `\|VGET,r,@v%` |
| &C1B0 | `J_VPAL` | `\|VPAL,n,r,g,b` |
| &C1B3 | `J_VPOKE` | `\|VPOKE,bank,offset,v` |
| &C1B6 | `J_VPEEK` | `\|VPEEK,bank,offset,@v%` |
| &C1B9 | `J_ROMNEW` | `\|ROMNEW,n` |
| &C1BC | `J_ROMPOKE` | `\|ROMPOKE,n,offset,v` |
| &C1BF | `J_ROMPEEK` | `\|ROMPEEK,n,offset,@v%` |
| &C1C2 | `J_RTRACE` | `\|RTRACE,where,rays,step` |
| &C1C5 | `J_RTSTAT` | `\|RTSTAT,@rows%,@t!` |
| &C1C8 | `J_INKS` | `\|INKS` |
| &C1CB | `J_RESET` | `\|RESET` |
| &C1CE | `J_MCRUN` | `\|MCRUN,"name"` |
| &C1D1 | `J_TEXLOAD` | `\|TEXLOAD,slot,w,h,address` |
| &C1D4 | `J_FONTGET` | `\|FONTGET,n` |
| &C1D7 | `J_FONTSAVE` | `\|FONTSAVE,n` |
| &C1DA | `J_COPRO` | `\|COPRO` |
| &C1DD | `J_UB` | `\|UB` |
| &C1E0 | `J_ROMS` | `\|ROMS` |
| &C1E3 | `J_ROMLOAD` | `\|ROMLOAD,n,addr` |
| &C1E6 | `J_ROMOFF` | `\|ROMOFF,n` |
| &C1E9 | `J_FRACTAL` | `\|FRACTAL,type[,kr,ki]` |
| &C1EC | `J_HELP` | `\|HELP[,"name"]` |
| &C1EF | `J_OPL` | `\|OPL,register,value` |
| &C1F2 | `J_OPW` | `\|OPW,register,value` |
| &C1F5 | `J_FMINS` | `\|FMINS,channel,@i%(0)` |
| &C1F8 | `J_FMNOTE` | `\|FMNOTE,channel,note` |
| &C1FB | `J_SONGPUT` | `\|SONGPUT,address,n[,1]` |
| &C1FE | `J_SONG` | `\|SONG` |
| &C201 | `J_SONGOFF` | `\|SONGOFF` |
| &C204 | `J_SONGGET` | `\|SONGGET,@s%` |
| &C207 | `J_BUS` | `\|BUS[,@r%]` |
| &C20A | `J_SCOPE` | `\|SCOPE,kind[,x,y,w,h]` |

## The coprocessor's ports

`OUT &FF40` the command, its operands to `&FF41` (little endian), results from `&FF42`; `&FF43` is the status: b0
busy, b1 ready, b2 overflow, b3 divided by 0, b6 results waiting, b7 queue full. `asm/ub.inc` has `cmd`, `op`,
`op16`, `idle` and `res8`. Operands as `firmware/src/copro.h` gives them (a number in brackets: that many bytes).

| Command | Name | Operands -> results |
| --- | --- | --- |
| &00 | NOP |  |
| &01 | VERSION | -> major, minor |
| &02 | ZBUF_CLEAR |  |
| &03 | SET_VIEWPORT | x y w h (2 each); w = 0: the whole V9990 image |
| &04 | TEX_SIZE | w h (1 each, powers of 2) |
| &05 | SET_VGA_MODE | mode(1): v7 only, ignored |
| &06 | CPC_POKE | addr(2) val(1) |
| &07 | CPC_FILL | addr(2) len(2) val(1) |
| &08 | CPC_PIXEL_M0 | x(1) y(1) ink(1) |
| &09 | CPC_PIXEL_M1 | x(1) y(1) ink(1)  (v7 layout: x 0-255 only) |
| &0A | CPC_PIXEL_M2 | x(2) y(1) ink(1) |
| &0B | CPC_LINE | mode(1) x1 y1 x2 y2 (2 each) ink(1) |
| &0C | CPC_RECT_FILL | mode(1) x y w h (2 each) ink(1) |
| &0D | CPC_SCROLL_HW | ma(2): the canvas's screen start (CRTC R12/R13 value) |
| &0E | CPC_CANVAS | rom(1) width(1): canvas = card ROM `rom` (mapped if |
| &0F | SET_FORMAT | fmt(1): how results come back (COPRO_FMT_*), until changed |
| &10 | MUL16 |  |
| &11 | MUL32 |  |
| &12 | DIV16 |  |
| &13 | SQRT32 |  |
| &14 | MUL16S |  |
| &15 | SCREEN | screen(1) output(1): the HDMI output shows 0 the V9990, 1 the CPC's |
| &16 | HELP | part(1) width(1) n(1), then n characters of an RSX name (none: the |
| &17 | RT_STOP | the job stopped |
| &18 | VMATH | fn d n(2), then the inputs -> the results |
| &19 | RT_SPHERE | i(1) x y z r (2 each, units x 256) material(1); r 0: none |
| &1A | RT_MATERIAL | i r g b reflect (1 each, 0-255) |
| &1B | RT_CAMERA | x y z tx ty tz (2 each, x 256) fov(2: x 1000) |
| &1C | RT_LIGHT | x y z (2 each, x 256) soft ambient (1 each, x 256 / x 255) |
| &1D | RT_DEFAULT | the scene of the business-card raytracer |
| &1E | RT_DRAW | x y w h (2 each; w 0: the viewport) rays step (1 each): the job |
| &1F | RT_STATUS | -> rows done (2: 65535 finished) us(4): the time so far |
| &20 | SIN |  |
| &21 | COS |  |
| &22 | ATAN2 |  |
| &23 | FP_MUL |  |
| &24 | FP_DIV |  |
| &25 | FP_SQRT |  |
| &26 | FP_ABS |  |
| &27 | LERP |  |
| &28 | CLAMP16 |  |
| &29 | RT_TARGET | t: 0 the V9990, 1-3 the CPC canvas in mode 0-2, 4-6 both (canvas mode t-4) |
| &2A | RT_PALETTE | mode, then 16 inks (firmware colour numbers 0-26; mode 1 uses 4, mode 2 2) |
| &2B | HDMI | shape(1) keep(1): the picture's shape on the output: 0 4:3, 1 16:9, 2 exact |
| &2C | CONFIG | item(1) value(1): set now; item &FF: all of them kept in flash (OVF: no such setting; not written) |
| &2D | CONFIG_GET | item(1) -> value(1); item 4: 1 when the settings now are the ones kept |
| &2E | GFX_GET | x(2) y(2) -> the V9990's dot there (2; 0 outside the picture) |
| &2F | RT_PROGRESS | -> rows done (2, signed: -1 finished), seconds so far (a BASIC real, 5) |
| &30 | VEC_DOT |  |
| &31 | VEC_CROSS |  |
| &32 | MAT_TRANSFORM |  |
| &33 | PERSPECTIVE |  |
| &34 | VEC_NORMALIZE |  |
| &35 | VEC_LEN |  |
| &36 | VEC_ADD |  |
| &37 | VEC_SCALE |  |
| &38 | MAT_IDENTITY |  |
| &39 | MAT_ROTX |  |
| &3A | MAT_ROTY |  |
| &3B | MAT_ROTZ |  |
| &3C | MAT_MUL |  |
| &3D | MAT_SCALE |  |
| &3E | MAT_TRANSLATE |  |
| &3F | VEC_REFLECT |  |
| &40 | TRI_FLAT |  |
| &41 | TRI_FLAT_Z |  |
| &42 | TRI_TEXTURED |  |
| &43 | TRI_TEXTURED_Z |  |
| &44 | SPAN_DRAW |  |
| &45 | LINE_3D |  |
| &46 | BILLBOARD |  |
| &47 | TRI_OUTLINE |  |
| &48 | TRI_PERSP | slot flags (1 each), then 3 corners x y (2 each, signed) w |
| &50 | GFX_FILL |  |
| &51 | GFX_BLIT |  |
| &52 | GFX_CLS |  |
| &53 | GFX_LINE |  |
| &54 | GFX_SCROLL |  |
| &55 | GFX_PIXEL |  |
| &56 | GFX_RECT |  |
| &57 | GFX_CIRCLE |  |
| &58 | GFX_CIRCLE_FILL |  |
| &59 | GFX_SPRITE |  |
| &5A | GFX_TRIANGLE |  |
| &5B | GFX_HLINE |  |
| &5C | GFX_VLINE |  |
| &5D | WG_DEF | g(1) first n (2 each): those vertices a group, as they are now |
| &5E | WG_GO | g(1) dx dy dz speed (2 each): the group slides to that offset |
| &5F | WG_GET | g -> moving(1) dx dy dz (2 each) |
| &60 | FP_ROUND |  |
| &61 | FP_FLOOR |  |
| &62 | FP_CEIL |  |
| &63 | FP_FRAC |  |
| &64 | FP_FROM_INT |  |
| &65 | FP_MIN |  |
| &66 | FP_MAX |  |
| &80 | MEM_WRITE | addr(3) count(2) then count data bytes |
| &81 | MEM_READ | addr(3) count(2) -> count bytes (up to 1023) |
| &82 | SONG_PLAY | addr(3) len(3) (0: what SONG_SPACE gave room for) -> 1 byte: 0 playing, 1 not a file it knows, 2 damaged, 3 too big |
| &83 | SONG_STOP | - : and the OPL4 silent |
| &84 | SONG_STATUS | - -> 38 bytes: state (0 stopped, 1 playing), kind (1 MOD, 2 VGM), position and length (a MOD's), seconds played (2), the title (32, 0-padded) |
| &85 | INFLATE | from(3) len(3) to(3) -> 3 bytes: a gzip (or deflate) stream in card memory unpacked: its length, 0 if damaged |
| &86 | SONG_SPACE | n(2) more(1) -> 3 bytes: where to put the next n bytes of a song (more 0: a new one), 0 when there is no room |
| &87 | SCOPE | kind(2) x y w h (2 each; w 0: the viewport): the sound drawn by the card each picture, until kind 0: 1 each channel's wave, 2 the spectrum, 3 both (8 or 16 bits a dot; it uses the texture copy's SRAM: textured drawing stops it) |
| &90 | FONT_WRITE | font(1) first(1) count(1, 0 = 256) then count x 8 bytes |
| &91 | FONT_SAVE | font(1): to flash |
| &92 | GTEXT | x y fg bg(&FFFF = clear) (2 each) font scale len (1 each) chars |
| &93 | CTEXT | mode x(2) y(2) ink bg(255 = clear) font scale len chars |
| &98 | SPR_DEF | id w h key(1 each): new shape, all see-through |
| &99 | SPR_ROW | id row len(1 each) then len chars: "." or " " = |
| &9A | SPR_MAP | digit value: what a hex digit in SPR_ROW stands for |
| &9B | SPR_PUT | id(1) x(2) y(2) target(1): 0 = V9990, 1-3 = canvas mode 0-2 |
| &9C | OBJ_SET | n(1) id(1) x(2) y(2): moving object n (0-15); id 255 hides |
| &9D | OBJ_DRAW | target(1): put back what every object hid, draw them again |
| &9E | OBJ_HIT | a(1) b(1) -> 1 when objects a and b overlap, else 0 |
| &9F | OBJ_VEL | n(1) dx dy x0 y0 x1 y1 (2 each, signed): each OBJ_DRAW |
| &A0 | FRACTAL_RESET | the type's whole picture (centre and width) |
| &A1 | FRACTAL_ZOOM | px(2) py(2) f(1): new centre at that dot of the last |
| &A2 | FRACTAL_DRAW | target(1) iterations(2): 0 = V9990, 1-3 = canvas mode 0-2 |
| &A3 | FRACTAL_GET | -> centre x, centre y, width (REAL format: exact) |
| &A4 | OBJ_POS | n(1) -> x, y (2 each, signed): where object n is now |
| &A5 | SPR_GRAB | id x(2) y(2) w h target: shape id (up to 64 x 64) from the |
| &A6 | FRACTAL_SET | type(1: 0 Mandelbrot, 1 Julia, 2 Burning Ship, 3 Tricorn, 4 cubic) |
| &A7 | FRACTAL_VIEW | cx cy w (4 each, 16.16): the centre and width |
| &A8 | CANVAS_DIRTY | buf(1: b0 buffer, b1 compact) -> runs: offset(2) length(2) ..., then 0 0 0 0 (compact: see copro.c) |
| &A9 | CANVAS_TOUCH | all of the canvas counts as changed |
| &AA | FRACTAL_PALETTE | which(1: 0 V9990, 1 canvas) n(1) inside(1), then n colours for |
| &AB | GFX_FLIP | show the page just drawn, draw into the other; then wait |
| &AC | GFX_DBUF | on(1): V9990 double buffer. Two pages of the B1 image: |
| &AD | DRAW_MODE | flags: b0 2D drawing into the page being drawn only (double |
| &AE | DRAW_RESET | a fresh start for a new program (the ROM's \|GFX and \|CANVAS |
| &AF | LIST_BEGIN | id (0-15): the commands after it kept in list id, not run |
| &B0 | MODEL_DEF | id nv ne (1 each; id 0-15, nv <= 64, ne <= 128), then nv |
| &B1 | MODEL_DRAW | id target ax ay az (1 each; angles 0-255 = a full turn, |
| &B2 | MODEL_FACES | id nf shade (1 each; nf <= 64), then nf faces a b c d vcol ink |
| &B3 | MODEL_UV | id slot nf (1 each), then nf faces u0 v0 u1 v1 u2 v2 u3 v3 |
| &B4 | TEX_DEF | slot w h (1 each: 1, 2, 4 ... 128) |
| &B5 | TEX_GRAB | slot x(2) y(2): the texture from the V9990's dots there |
| &B6 | TEX_MIP | slot key(1 each; key 255: none): the slot's mipmaps made from it now |
| &B7 | TEX_ANIM | slot n fps (1 each): the slot shows slots slot..slot+n-1 in turn |
| &B8 | GFX_SCROLL_XY | layer(1) x(2) y(2) |
| &B9 | TEX_SCROLL | slot du dv (du dv 2 each, signed: texels a second x 16): its texels slide |
| &BA | LIST_END | the list kept |
| &BB | LIST_RUN | id: the list's commands run |
| &BC | LIST_POKE | id offset(2) n, then n bytes: the list's bytes changed |
| &C0 | P_SETUP | VRAM cleared, the font as patterns 32-127 of both layers |
| &C1 | P_SHAPE | layer first(2) shape: a shape (SPR_DEF) as patterns first.., |
| &C2 | P_NAMES | layer col row n, then n patterns (2 each) along the row |
| &C3 | P_FILL | layer col row w h pattern(2) |
| &C4 | P_TEXT | layer col row n, then n characters (pattern = character) |
| &C5 | H_SHAPE | sprite pattern (0-255), shape: its top left 16x16 |
| &C6 | H_SPR | n (0-124) pattern x(2) y(2) flags: b0-1 palette (16 colours |
| &C7 | H_HIT | a b -> 1 when hardware sprites a and b (16x16) overlap |
| &C8 | CON_SET | on mode: on 0 off, 1 on (cleared) in CPC mode 0-2 |
| &C9 | CON_CHAR | col row char pen paper |
| &CA | CON_SCROLL | left right top bottom n paper (n signed: >0 up) |
| &CB | CON_CLEAR | left right top bottom paper |
| &CC | CON_CURSOR | col row on |
| &CD | H_VEL | n dx(2) dy(2) x0(2) y0(2) x1(2) y1(2): sprite n moves by itself |
| &CE | H_MOVE | every sprite with a speed moved (the sprite table rewritten) |
| &CF | ACT_SET | n slot nfr fps (1 each) x y z vx vy vz hs (2 each) flags key (1 each) |
| &D0 | ACT_VEL | n(1) vx vy vz (2 each) |
| &D1 | ACT_DRAW | every actor moved by the time since the last, and drawn |
| &D2 | ACT_GET | n -> x y z (2 each) stopped(1) |
| &D3 | PS_EMIT | x y z (2 each) n colour speed life grav size (1 each) |
| &D4 | PS_DRAW | the particles moved and drawn |
| &D5 | W_VERTS | first(2) n(1), then n vertices x y z (2 each, signed); up to 8192 |
| &D6 | W_FACES | first(2) n(1), then n faces (15 bytes each): a b c d (2 each, |
| &D7 | W_CAMERA | x y z (2 each, signed) yaw pitch roll (2 each, 65536 = a turn; |
| &D8 | W_DRAW | first(2) count(2): those faces drawn into the page being drawn |
| &D9 | W_SKY | ns ng sstep gstep (1 each), then ns sky colours (the horizon |
| &DA | W_MODEL | id(1) x y z (2 each, signed) yaw pitch roll (1 each, 256 = a |
| &DB | W_PATH | path(0-3) first(2) n, then n points (10 bytes each): x y z heading |
| &DC | W_PMODEL | id path s(2: 65536 a lap) d up (2 each, signed: across along the |
| &DD | W_PCAMERA | path s(2) d up back (2 each, signed: back = behind, along the path) |
| &DE | W_SPRITE | slot x y z half-size (2 each) key flags (1 each: b0 key texels |
| &DF | W_PSPRITE | slot path s(2) d up half-size (2 each) key flags (b3 not below z 0): |
| &E2 | W_SPRITEX | slot x y z hw hh (2 each) u0 v0 u1 v1 key flags (1 each): a |
| &E3 | W_PLANE | z(2) slot flags(1 each) scale(2: units x 16 a texel) uo vo(2 each, |
| &E4 | W_SKYLAYER | n slot flags(1 each) turn hor vscale drift(2 each) par key(1 each) |
| &E5 | W_SKYTEX | the sky's layers that are on, behind everything |
| &E6 | W_OPTIONS | flags: b0 the haze worked out every 16 dots, not once a face |
| &E7 | W_TINT | colour amount(1 each): the viewport towards the colour |
| &E8 | BUS_PUT | card(3) cpc(2) n(2) bank(1): card memory into the CPC (card &FFxxxx: the canvas, from its byte xxxx) |
| &E9 | BUS_GET | card(3) cpc(2) n(2) bank(1): the CPC's RAM (never a ROM) into card memory (&080000-&37FFFF) |
| &EA | BUS_FILL | cpc(2) n(2) value(1) bank(1) |
| &EB | BUS_LOOK | -> 2 bytes: as above, and 1 when the CPC has banked RAM (a 6128), 0 (a 464 or 664) |
| &EC | BUS_SHOW | how(1: b0 buffer, b1 all 16K), page(1: &C0, &40): the canvas's bytes changed since that buffer was |
| &ED | W_DECAL | x y z (2 each) nx ny nz (1 each, signed) hs(2) slot key: a mark on a wall |
| &EE | W_GRID | first count (2 each): those faces filed by map cell |
| &EF | W_DRAWV | maxd(2): the faces of the cells that can be seen, and the decals |
| &F0 | W_RAY | ox oy oz dx dy dz maxd first count (2 each) ns(1), then ns spheres |
| &F1 | W_PROJECT | n, then n points x y z (2 each) -> n x screen x y (2 each, signed; |
| &F2 | W_MODELS | n, then n models: id x y z (2 each) yaw pitch roll (1 each) scale(2) |
| &F3 | W_RECOLOUR | set (0-7) n, then n pairs from to: set = no change but those |
| &F4 | W_PARTS | n, then n particles x y z (2 each) colour size (1 each: units across): |
| &F5 | W_LINES | n, then n lines x1 y1 z1 x2 y2 z2 (2 each) colour: clipped, Z-tested |
| &F6 | MAP_DEF | w h (1 each, up to 64) cell ox oy (2 each): a grid map |
| &F7 | MAP_WRITE | first(2) n(1), then n cells (codes) |
| &F8 | MAP_KIND | code kind (1 each): b0 solid, b1 opaque |
| &F9 | MAP_MOVE | x y dx dy r (2 each) -> x y (2 each) stopped(1: b0 x, b1 y) |
| &FA | MAP_SIGHT | x0 y0 x1 y1 (2 each) -> 1 nothing opaque between, 0 |
| &FB | MAP_RAY | x y angle maxd (2 each; angle 65536 a turn) -> distance(2, 65535 none) cx cy code side(1 each) |
| &FC | MAP_FLOW | x y (2 each): the way to that cell worked out from every cell |
| &FD | MAP_DIRS | n, then n places x y (2 each) -> n angles (1 each, 256 a turn; 255 none) |
| &FE | MAP_GET | x y (2 each) -> cx cy code (1 each; code 255 off the map) |
