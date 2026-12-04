// copro.h - math / 3D coprocessor, &FF40-&FF4F
//
// Ported from Ultraboost v7 (coprocessor.cpp). Same opcodes and operand layouts, so v7
// code (accel_rom.asm) carries over. What changed:
//   - A command runs when ALL its operand bytes are in (v7 ran it when the opcode came and
//     dropped it when the operands were not there yet).
//   - Drawing goes into the V9990's image space (the colour is a raw V9990 dot value: a
//     palette index / BD8 byte in 8-bit modes, G5R5B5 in BD16). v7 drew into its own VGA
//     framebuffer, which the card no longer has.
//   - The CPC_* commands draw into a "canvas": a card ROM slot in CPC screen layout. The CPC
//     selects that ROM and copies it to its screen with LDIR from &C000 (reads come from the
//     ROM, writes go to the RAM under it). v7 wrote CPC RAM directly (RAM replacement).
//
// Ports (high byte &FF):
//   &FF40 W CMD       opcode: starts a command
//   &FF41 W DATA_IN   operand bytes, little endian
//   &FF42 R DATA_OUT  result bytes (0 when none)
//   &FF43 R STATUS    b0 BUSY, b1 READY, b2 OVF, b3 DIV0, b6 DATA (results waiting), b7 QFULL
//   &FF44-&FF46 W     Z-buffer card-memory address (24 bit, LSB first)
//   &FF47-&FF49 W     texture card-memory address (24 bit, LSB first)
//
// Results: see COPRO_FMT_*. A 16.16 value is a fixed-point number (value * 65536).
//
// Card memory: 8 MB (PSRAM). &000000-&07FFFF is the V9990's VRAM (physical order).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define COPRO_P_CMD      0x0
#define COPRO_P_DATA_IN  0x1
#define COPRO_P_DATA_OUT 0x2
#define COPRO_P_STATUS   0x3
#define COPRO_P_ZBUF0    0x4
#define COPRO_P_TEX0     0x7

#define COPRO_ST_BUSY    0x01
#define COPRO_ST_READY   0x02
#define COPRO_ST_OVF     0x04
#define COPRO_ST_DIV0    0x08
#define COPRO_ST_HIGH    0x10    // the command queue is over 7/8 full: wait before sending a lot more
#define COPRO_ST_DATA    0x40    // result bytes are waiting at &FF42
#define COPRO_ST_QFULL   0x80

// Result formats (CMD_SET_FORMAT). Whatever the format, no value wraps: one that does not
// fit is clamped to the nearest end and the command sets OVF (STATUS b2).
#define COPRO_FMT_RAW    0      // v7's layout: each value 8, 16 or 32 bits, little endian
                                // (16.16 values as 32 bits). The default, after a reset.
#define COPRO_FMT_INT    1      // every value a Locomotive BASIC integer: 2 bytes, signed;
                                // 16.16 values rounded half away from zero, as BASIC does
#define COPRO_FMT_REAL   2      // every value a 5-byte CPC real (BASIC's own format):
                                // mantissa 4 bytes LE with the sign in bit 31, exponent + 128
// MEM_READ data is bytes, not numbers: always raw.

#define COPRO_VERSION_MAJOR 2
#define COPRO_VERSION_MINOR 7

// System
#define CMD_NOP             0x00
#define CMD_VERSION         0x01    // -> major, minor
#define CMD_ZBUF_CLEAR      0x02
#define CMD_SET_VIEWPORT    0x03    // x y w h (2 each); w = 0: the whole V9990 image
#define CMD_TEX_SIZE        0x04    // w h (1 each, powers of 2)
#define CMD_SET_VGA_MODE    0x05    // mode(1): v7 only, ignored
// CPC canvas (a card ROM in CPC screen layout)
#define CMD_CPC_POKE        0x06    // addr(2) val(1)
#define CMD_CPC_FILL        0x07    // addr(2) len(2) val(1)
#define CMD_CPC_PIXEL_M0    0x08    // x(1) y(1) ink(1)
#define CMD_CPC_PIXEL_M1    0x09    // x(1) y(1) ink(1)  (v7 layout: x 0-255 only)
#define CMD_CPC_PIXEL_M2    0x0A    // x(2) y(1) ink(1)
#define CMD_CPC_LINE        0x0B    // mode(1) x1 y1 x2 y2 (2 each) ink(1)
#define CMD_CPC_RECT_FILL   0x0C    // mode(1) x y w h (2 each) ink(1)
#define CMD_CPC_SCROLL_HW   0x0D    // ma(2): the canvas's screen start (CRTC R12/R13 value)
#define CMD_SET_FORMAT      0x0F    // fmt(1): how results come back (COPRO_FMT_*), until changed
#define CMD_CPC_CANVAS      0x0E    // rom(1) width(1): canvas = card ROM `rom` (mapped if
                                    // needed), `width` characters a line (CRTC R1; 0 = 40)
// Integer
#define CMD_MUL16           0x10
#define CMD_MUL32           0x11
#define CMD_DIV16           0x12
#define CMD_SQRT32          0x13
#define CMD_MUL16S          0x14
// Trig and 16.16 fixed point
#define CMD_SIN             0x20
#define CMD_COS             0x21
#define CMD_ATAN2           0x22
#define CMD_FP_MUL          0x23
#define CMD_FP_DIV          0x24
#define CMD_FP_SQRT         0x25
#define CMD_FP_ABS          0x26
#define CMD_LERP            0x27
#define CMD_CLAMP16         0x28
// Vectors and matrices (16.16)
#define CMD_VEC_DOT         0x30
#define CMD_VEC_CROSS       0x31
#define CMD_MAT_TRANSFORM   0x32
#define CMD_PERSPECTIVE     0x33
#define CMD_VEC_NORMALIZE   0x34
#define CMD_VEC_LEN         0x35
#define CMD_VEC_ADD         0x36
#define CMD_VEC_SCALE       0x37
#define CMD_MAT_IDENTITY    0x38
#define CMD_MAT_ROTX        0x39
#define CMD_MAT_ROTY        0x3A
#define CMD_MAT_ROTZ        0x3B
#define CMD_MAT_MUL         0x3C
#define CMD_MAT_SCALE       0x3D
#define CMD_MAT_TRANSLATE   0x3E
#define CMD_VEC_REFLECT     0x3F
// 3D rasteriser (into the V9990 image)
#define CMD_TRI_FLAT        0x40
#define CMD_TRI_FLAT_Z      0x41
#define CMD_TRI_TEXTURED    0x42
#define CMD_TRI_TEXTURED_Z  0x43
#define CMD_SPAN_DRAW       0x44
#define CMD_LINE_3D         0x45
#define CMD_BILLBOARD       0x46
#define CMD_TRI_OUTLINE     0x47
// 2D (into the V9990 image)
#define CMD_GFX_FILL        0x50
#define CMD_GFX_BLIT        0x51
#define CMD_GFX_CLS         0x52
#define CMD_GFX_LINE        0x53
#define CMD_GFX_SCROLL      0x54
#define CMD_GFX_PIXEL       0x55
#define CMD_GFX_RECT        0x56
#define CMD_GFX_CIRCLE      0x57
#define CMD_GFX_CIRCLE_FILL 0x58
#define CMD_GFX_SPRITE      0x59
#define CMD_GFX_TRIANGLE    0x5A
#define CMD_GFX_HLINE       0x5B
#define CMD_GFX_VLINE       0x5C
// More fixed point
#define CMD_FP_ROUND        0x60
#define CMD_FP_FLOOR        0x61
#define CMD_FP_CEIL         0x62
#define CMD_FP_FRAC         0x63
#define CMD_FP_FROM_INT     0x64
#define CMD_FP_MIN          0x65
#define CMD_FP_MAX          0x66
// v7 demo: not ported (accepted, does nothing)
#define CMD_DEMO_BALL       0x70
#define CMD_DEMO_STOP       0x71
// Card memory
#define CMD_MEM_WRITE       0x80    // addr(3) count(2) then count data bytes
#define CMD_MEM_READ        0x81    // addr(3) count(2) -> count bytes (up to 1023)

// Fonts: 8x8, 256 characters, a row a byte, bit 7 = the left dot (the CPC's matrix layout).
// Font 0 is built in (UB8); fonts 1-7 live in card memory, from FONT_WRITE, and FONT_SAVE keeps
// one in the card's flash (loaded again at power-on). An empty font draws as font 0.
#define CMD_FONT_WRITE      0x90    // font(1) first(1) count(1, 0 = 256) then count x 8 bytes
#define CMD_FONT_SAVE       0x91    // font(1): to flash
#define CMD_GTEXT           0x92    // x y fg bg(&FFFF = clear) (2 each) font scale len (1 each) chars
#define CMD_CTEXT           0x93    // mode x(2) y(2) ink bg(255 = clear) font scale len chars
// Sprites: up to 64 shapes of up to 64x64 dots, a byte a dot (a V9990 dot value, or a CPC ink)
#define CMD_SPR_DEF         0x98    // id w h key(1 each): new shape, all see-through
#define CMD_SPR_ROW         0x99    // id row len(1 each) then len chars: "." or " " =
                                    // see-through, a hex digit = SPR_MAP[digit], always drawn
                                    // (even when that value is the key). A dot written into
                                    // card memory directly is drawn when it is not the key.
#define CMD_SPR_MAP         0x9A    // digit value: what a hex digit in SPR_ROW stands for
#define CMD_SPR_PUT         0x9B    // id(1) x(2) y(2) target(1): 0 = V9990, 1-3 = canvas mode 0-2
#define CMD_OBJ_SET         0x9C    // n(1) id(1) x(2) y(2): moving object n (0-15); id 255 hides
#define CMD_OBJ_DRAW        0x9D    // target(1): put back what every object hid, draw them again
#define CMD_OBJ_HIT         0x9E    // a(1) b(1) -> 1 when objects a and b overlap, else 0
#define CMD_OBJ_VEL         0x9F    // n(1) dx dy x0 y0 x1 y1 (2 each, signed): each OBJ_DRAW
                                    // first moves object n by dx,dy, bouncing inside x0..x1,
                                    // y0..y1 (x1 < x0: no box). dx = dy = 0 stops it
#define CMD_OBJ_POS         0xA4    // n(1) -> x, y (2 each, signed): where object n is now
// Mandelbrot, computed here (a slice at a time, so the V9990 and DVI keep running)
#define CMD_MANDEL_RESET    0xA0    // the whole set: centre -0.5, 0, width 3
#define CMD_MANDEL_ZOOM     0xA1    // px(2) py(2) f(1): new centre at that dot of the last
                                    // picture; width x 16 / f (f 32 = 2x in, 8 = 2x out)
#define CMD_MANDEL_DRAW     0xA2    // target(1) iterations(2): 0 = V9990, 1-3 = canvas mode 0-2
#define CMD_MANDEL_GET      0xA3    // -> centre x, centre y, width (REAL format: exact)
// The canvas, copied to the CPC screen
#define CMD_CANVAS_DIRTY    0xA8    // buf(1: b0 buffer, b1 compact) -> runs: offset(2) length(2) ..., then 0 0 0 0 (compact: see copro.c)
                                    // buf + 2: the compact list (copro.c canvas_dirty_compact):
                                    // lo hi|&80 value (a lone byte) or lo hi length, then 0 &FF
                                    // (done) or 0 &FE (full: ask again)
                                    // The bytes changed since buffer `buf` was last brought up to
                                    // date (raw bytes, whatever the format)
#define CMD_CANVAS_TOUCH    0xA9    // all of the canvas counts as changed
#define CMD_GFX_FLIP        0xAB    // show the page just drawn, draw into the other; then wait
                                    // (BUSY) until the picture shows it. Single buffered: just
                                    // the wait for the next picture (a frame sync)
#define CMD_GFX_DBUF        0xAC    // on(1): V9990 double buffer. Two pages of the B1 image:
                                    // lines 0-255 and 256-511. Moving objects and models draw
                                    // into the hidden page only (each page keeps its own); every
                                    // other drawing goes into both. GFX_FLIP swaps them. Off:
                                    // page 0 shown and drawn, as before
#define CMD_DRAW_RESET      0xAE    // a fresh start for a new program (the ROM's |GFX and |CANVAS
                                    // send it): every object forgotten (not put back: its screen
                                    // is gone) and stopped, every model's last drawing forgotten,
                                    // SPR_MAP back to digit = value, the viewport the whole image,
                                    // a Mandelbrot being drawn stopped. Shapes, models and fonts
                                    // stay defined.
// 3D wireframe models, kept on the card: defined once, then turned, projected and drawn by one
// command a frame (the old drawing taken away first), on the V9990 or the canvas
#define CMD_MODEL_DEF       0xB0    // id nv ne (1 each; id 0-15, nv <= 64, ne <= 128), then nv
                                    // vertices x y z (1 each, signed -128..127), then ne edges a b
#define CMD_MODEL_DRAW      0xB1    // id target ax ay az (1 each; angles 0-255 = a full turn,
                                    // turned about x, then y, then z) cx cy size colour (2 each;
                                    // size: dots for 128 model units at the centre's depth)
                                    // flags(1) bg(2). flags b0: take the last drawing away first
                                    // (drawn again in bg), b1: no perspective, b2: take away only
                                    // (b2 alone: from both V9990 pages; b2+b0: the page drawn)
                                    // target: 0 the V9990, 1-3 the canvas in mode 0-2, 4-6 BOTH
                                    // (the V9990 and the canvas in mode 0-2): colour and bg low
                                    // byte for the V9990, high byte the CPC ink; on the canvas
                                    // at ((cx - 128) * the mode's dot aspect + its middle, cy - 6),
                                    // the same place on the CPC's screen as on the V9990's
                                    // A model keeps a last drawing for each V9990 page and one
                                    // for the canvas, so one model can be on both screens.

#define CMD_MODEL_FACES     0xB2    // id nf shade (1 each; nf <= 64), then nf faces a b c d vcol ink
                                    // (1 each): a solid model. a-d: vertices, clockwise on screen
                                    // seen from outside (d = 255: a triangle); vcol: its V9990
                                    // colour, ink: its CPC ink. Back faces are left out; shade 1:
                                    // V9990 colours lit by the face's angle. nf 0: wireframe again.
// Hardware scroll (R#17-24). B1: layer 0 is the picture (x 0-255, y 0-255, rolling within the
// page; with GFX_DBUF it takes effect at the next GFX_FLIP). P1: layer 0 = A, 1 = B (0-511).
#define CMD_GFX_SCROLL_XY   0xB8    // layer(1) x(2) y(2)
// P1: two 64x64 layers of 8x8 patterns (A in front, B behind), 125 hardware 16x16 sprites
// (the V9990's own). The ROM's |PMODE sets the registers, then P_SETUP.
#define CMD_P_SETUP         0xC0    // VRAM cleared, the font as patterns 32-127 of both layers
                                    // (colour 15), every sprite hidden, the palettes set
#define CMD_P_SHAPE         0xC1    // layer first(2) shape: a shape (SPR_DEF) as patterns first..,
                                    // row by row; 0 = see-through, a dot's value & 15 its colour
#define CMD_P_NAMES         0xC2    // layer col row n, then n patterns (2 each) along the row
#define CMD_P_FILL          0xC3    // layer col row w h pattern(2)
#define CMD_P_TEXT          0xC4    // layer col row n, then n characters (pattern = character)
#define CMD_H_SHAPE         0xC5    // sprite pattern (0-255), shape: its top left 16x16
#define CMD_H_SPR           0xC6    // n (0-124) pattern x(2) y(2) flags: b0-1 palette (16 colours
                                    // each), b2 behind layer A, b7 hidden
#define CMD_H_HIT           0xC7    // a b -> 1 when hardware sprites a and b (16x16) overlap
#define CMD_SPR_GRAB        0xA5    // id x(2) y(2) w h target: shape id (up to 64 x 64) from the
                                    // dots there (target 0: the V9990, the page being drawn when
                                    // double buffered; 1-3: the canvas in mode 0-2); 0 see-through
// The pseudo-3D road: a track of segments, drawn whole each frame with solid models by it
#define CMD_TRACK_SET       0xD0    // first(2) n, then n segments: curve hill object objx (1 each:
                                    // curve and hill signed; object = model + 1, 0 none; objx
                                    // its place, signed, 16 = the road's edge)
#define CMD_ROAD_CARS       0xD1    // n, then n cars: seg(2) frac x model speed (x signed, 64 = the
                                    // edge; speed: 256ths of a segment each dt of ROAD_MOVE)
#define CMD_ROAD_MOVE       0xD4    // dt seg(2) frac px(2): every car on by speed x dt -> the car
                                    // the player at seg+frac, px touches (255 none), and the cars
                                    // passed since (signed: those that passed the player count -1)
#define CMD_ROAD_DRAW       0xD2    // target seg(2) frac px(2) model steer: the road seen from
                                    // seg + frac/256, px across (256 = the edge), the player's car
                                    // model (255 none) turned by steer. The V9990: the hidden page
                                    // (double buffered); the canvas: only the bytes that change
#define CMD_ROAD_STYLE      0xD3    // screen (0 V9990, 1 canvas) sky haze grass1 grass2 rumble1
                                    // rumble2 road1 road2 lane
#define CMD_H_VEL           0xCD    // n dx(2) dy(2) x0(2) y0(2) x1(2) y1(2): sprite n moves by itself
                                    // at each H_MOVE, bouncing in the box (x1 < x0: no box)
#define CMD_H_MOVE          0xCE    // every sprite with a speed moved (the sprite table rewritten)
// The V9990 as a text console (B3, 512 x 212, 16 colours): the ROM's |GCON hooks the
// firmware's text output and sends what it does
#define CMD_CON_SET         0xC8    // on mode: on 0 off, 1 on (cleared) in CPC mode 0-2
#define CMD_CON_CHAR        0xC9    // col row char pen paper
#define CMD_CON_SCROLL      0xCA    // left right top bottom n paper (n signed: >0 up)
#define CMD_CON_CLEAR       0xCB    // left right top bottom paper
#define CMD_CON_CURSOR      0xCC    // col row on
// The card's I2C and SPI ports (3.3 V only: hal.h, pins.h). Data is raw bytes whatever the
// format. A command runs to the end on core 0, so a long transfer holds up the V9990 and the
// DVI picture for that long (1 KB over I2C at 400 kHz: about 25 ms).
#define CMD_I2C_SETUP       0xE0    // khz(2): the I2C port's speed, 0 = off. Off at power-on: the
                                    // first I2C_XFER turns it on at 100 kHz
#define CMD_I2C_XFER        0xE1    // addr nw(2) nr(2), then nw bytes: one transaction to the
                                    // 7-bit address: nw bytes written, then (a repeated start) nr
                                    // read, then a stop -> status (0 done, 1 not acknowledged,
                                    // 2 timeout), then nr bytes (&FF when it failed). nw = nr = 0:
                                    // the address alone (is anybody there?). nw <= 2048, nr <= 1000
#define CMD_SPI_SETUP       0xE8    // khz(2) mode(1, 0-3): the SPI port, 0 = off. The first SPI
                                    // command turns it on at 1000 kHz, mode 0
#define CMD_SPI_CS          0xE9    // cs level: chip select cs (0 = GP41, 1 = GP46) set to level
#define CMD_SPI_WRITE       0xEA    // n(2), then n bytes: sent; what comes back is dropped
#define CMD_SPI_READ        0xEB    // n(2) fill(1) -> n bytes, fill sent for each (n <= 1000)
#define CMD_SPI_XFER        0xEC    // n(2), then n bytes -> the n bytes read meanwhile (n <= 1000)
#define COPRO_IO_READ_MAX   1000    // the most bytes one I2C or SPI command reads

// The maths engine: vectors, matrices, quaternions and geometry on BASIC's own numbers.
// Every input and result is a 5-byte CPC real (fn b7: a one-number result as a BASIC integer
// instead), worked in double precision. A result too big for its format is clamped and sets
// OVF; a zero length, a matrix that cannot be inverted or a ray parallel to a plane sets DIV0.
// d: the vectors' size, 2-4 (x y [z [w]]). A matrix is 16 numbers, row by row (m(r*4+c)),
// for column vectors: p' = M p, the move in m(3), m(7), m(11). A quaternion is x y z w.
// Angles in degrees. "-> 1" is one number, "-> d" a vector.
#define CMD_VMATH           0x18    // fn d n(2), then the inputs -> the results
#define CMD_SCREEN          0x15    // screen(1) output(1): the HDMI output shows 0 the V9990, 1 the CPC's
                                    // own screen; output 0 720x576 50 Hz, 1 640x480 60 Hz (cpcvid.h)
#define VM_VADD     1               // a b -> d: a + b
#define VM_VSUB     2               // a b -> d: a - b
#define VM_VMUL     3               // a b -> d: each by each
#define VM_VSCALE   4               // a s -> d: a * s
#define VM_VDOT     5               // a b -> 1
#define VM_VCROSS   6               // a b -> d: x y z (d 4: w 0); d 2: -> 1, a.x b.y - a.y b.x
#define VM_VLEN     7               // a -> 1
#define VM_VNORM    8               // a -> d: length 1 (DIV0 for a zero vector)
#define VM_VLERP    9               // a b t -> d: a + (b - a) t
#define VM_VREFL    10              // i n -> d: i - 2 (i.n) n, n of length 1
#define VM_VDIST    11              // a b -> 1: |a - b|
#define VM_VANGLE   12              // a b -> 1: the angle between them, 0-180
#define VM_VPROJ    13              // a b -> d: a's part along b
#define VM_VMIN     14              // a b -> d: the smaller of each
#define VM_VMAX     15              // a b -> d: the bigger of each
#define VM_MIDENT   16              // -> 16: the identity
#define VM_MROT     17              // axis(0 x, 1 y, 2 z) angle -> 16: a turn about that axis
#define VM_MMUL     18              // a b -> 16: a b (b first, then a)
#define VM_MTRANS   19              // x y z -> 16: a move
#define VM_MSCALE   20              // x y z -> 16: a scale
#define VM_MPERSP   21              // fov aspect near far -> 16: a perspective (looking down -z)
#define VM_MLOOK    22              // eye target up (3 each) -> 16: a camera at eye looking at target
#define VM_MINV     23              // a -> 16: a's inverse (DIV0 when there is none)
#define VM_MXFORM   24              // m p -> d: M p. d 3: w = 1, divided by w; d 2: z 0, w 1
#define VM_MXFORMN  25              // m, then n points of d -> n points (as MXFORM; n * d <= 200)
#define VM_MPROJ    26              // m w h, then n points of 3 -> n x, y as BASIC integers (n <= 250):
                                    // M p divided by w, -1..1 to 0..w-1 across and h-1..0 up;
                                    // a point behind the eye gives -32768, -32768
#define VM_MTRANSP  27              // a -> 16: rows become columns
#define VM_MROTV    28              // axis (3) angle -> 16: a turn about any axis
#define VM_MORTHO   29              // left right bottom top near far -> 16: a flat projection
#define VM_MDET     30              // a -> 1: the determinant
#define VM_MXDIR    31              // m v (3) -> 3: M v without the move (a direction)
#define VM_MEULER   32              // ax ay az -> 16: turned about x, then y, then z
#define VM_QAXIS    40              // axis (3) angle -> 4: the quaternion of that turn
#define VM_QMUL     41              // a b -> 4: a b (b first, then a)
#define VM_QSLERP   42              // a b t -> 4: smoothly from a (t 0) to b (t 1)
#define VM_QMAT     43              // q -> 16: its turn as a matrix
#define VM_QROT     44              // q v (3) -> 3: v turned by q
#define VM_QCONJ    45              // q -> 4: the opposite turn
#define VM_QEULER   46              // ax ay az -> 4: as MEULER
#define VM_RAYPLANE 50              // o dir p n (3 each) -> 1: t, where o + t dir meets the plane
                                    // through p across n (DIV0: parallel)
#define VM_RAYTRI   51              // o dir a b c (3 each) -> 3: t u v (a hit at a + u(b-a) + v(c-a));
                                    // a miss: t -1
#define VM_RAYSPH   52              // o dir c (3 each) r -> 1: t of the first hit, a miss -1
#define VM_PLANE    53              // a b c (3 each) -> 4: nx ny nz d, n of length 1, n.p = d on it
#define VM_TRINORM  54              // a b c (3 each) -> 3: the triangle's normal, length 1
#define VM_BARY     55              // p a b c (3 each) -> 3: u v w, p = u a + v b + w c
#define VM_PDIST    56              // p (3) nx ny nz d -> 1: how far p is from the plane (signed)
#define VM_SPHHIT   57              // c1 (3) r1 c2 (3) r2 -> 1: 1 when the spheres touch, else 0
#define VM_BOXHIT   58              // min1 max1 min2 max2 (d each) -> 1: 1 when the boxes touch
#define VM_ATAN2    60              // y x -> 1: the angle, -180..180
#define VM_ASIN     61              // s -> 1: -90..90
#define VM_ACOS     62              // c -> 1: 0..180
#define VM_HYPOT    63              // x y -> 1: sqrt(x x + y y)
#define VM_CLAMP    64              // x lo hi -> 1
#define VM_SMOOTH   65              // e0 e1 x -> 1: 0 below e0, 1 above e1, a smooth S between
#define VM_LERP     66              // a b t -> 1: a + (b - a) t
#define VM_FMOD     67              // x y -> 1: x - y * INT(x / y) towards 0 (DIV0 for y 0)
#define VM_WRAP     68              // x lo hi -> 1: x brought into lo..hi (angles: -180 180)
#define VM_SCALAR_INT 0x80          // fn b7: a one-number result as a BASIC integer

// Textures and perspective-correct drawing (the V9990, 8 bits a dot). A texture slot (0-15)
// is up to 128 x 128 dots, a byte each (the dot value: in |GFX's BD8 a colour), at card
// memory &520000 + slot * 16K, filled with MEM_WRITE or TEX_GRAB.
#define CMD_TEX_DEF         0xB4    // slot w h (1 each: 1, 2, 4 ... 128)
#define CMD_TEX_GRAB        0xB5    // slot x(2) y(2): the texture from the V9990's dots there
#define CMD_MODEL_UV        0xB3    // id slot nf (1 each), then nf faces u0 v0 u1 v1 u2 v2 u3 v3
                                    // (1 each, in texels): a solid model's faces textured from
                                    // slot (255: plain colours again). Its faces as MODEL_FACES.
#define CMD_TRI_PERSP       0x48    // slot flags (1 each), then 3 corners x y (2 each, signed) w
                                    // (2: the depth, > 0) u v (2 each: texels x 256): a textured
                                    // triangle, perspective correct. flags b0: Z-tested (16-bit
                                    // Z-buffer as TRI_TEXTURED_Z, Z = 65535 * w / (w + 16))


void copro_reset(void);                         // core 1
bool copro_idle(void);                          // no command queued or running
void copro_mem_changed(void);                   // card memory written outside the copro: its SRAM copies dropped
uint8_t *copro_scratch(void);                   // 16K of SRAM to borrow between commands (the texture copy, dropped)
void copro_write(uint8_t p, uint8_t data);      // core 1, OUT to &FF4p
void copro_after_read(uint8_t p);               // core 1, after IN from &FF4p
void copro_poll(void);                          // core 1, often: results and status to the bus
void copro_task(void);                          // core 0: runs the queued commands
void copro_init(void);                          // core 1 at power-on: fonts from flash

// For the USB console (core 0)
typedef struct {
    uint32_t queued, results;           // command bytes waiting, result bytes waiting
    uint8_t  status;                    // STATUS as the CPC reads it now
    uint8_t  format;                    // CMD_SET_FORMAT
    bool     executing, i2c_on, spi_on;
} copro_debug_t;
void copro_debug(copro_debug_t *d);

// The timing model: what the commands have done since it was zeroed. The card's bench measures
// what each costs; the emulator charges the same counts as card time.
typedef struct {
    uint32_t cmds;          // commands run
    uint32_t dots;          // V9990 dots written
    uint32_t reads;         // V9990 dots read
    uint32_t mem;           // card memory bytes read or written one at a time (Z-buffer, fonts...)
    uint32_t texels;        // texels read
    uint32_t canvas;        // canvas bytes written
    uint32_t reals;         // CPC reals in and out of the maths engine
    uint32_t pdots;         // dots drawn one at a time (pix: a lock each), of dots
    uint32_t spans;         // runs written at once (fills, spans, canvas spans): a set-up each
} copro_work_t;
extern copro_work_t copro_work;
long long copro_bench(const uint8_t *cmd, uint32_t len, uint32_t n);   // -> 1/4 us
extern uint32_t copro_op_count[256];   // (the emulator only: each command run)
extern bool copro_zbuf_full;   // the bench: ZBUF_CLEAR clears it all every time (not just the part drawn in)
void copro_bench_canvas(uint8_t rom);
// the timing model (UB_TIMING_MODEL, the emulator): the DVI pictures core 0 would have finished
uint32_t copro_tm_display_frame(void);
bool copro_tm_active(void);
int  copro_i2c_scan(uint8_t *found, int max);   // the addresses 8-119 that answer

UB_EXTERN_C_END
