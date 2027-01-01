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
//   &FF4A R/W         a byte kept for programs that share the card (COPRO_P_LOCK)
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
#define COPRO_P_LOCK     0xA    // reads what was last written (0 after a reset), nothing else: programs that take turns
                                // with the card (SymbOS's) keep there whose turn it is (cpc/symbos/ubsym.inc)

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
#define COPRO_VERSION_MINOR 14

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
// Card memory
#define CMD_MEM_WRITE       0x80    // addr(3) count(2) then count data bytes
#define CMD_MEM_READ        0x81    // addr(3) count(2) -> count bytes (up to 1023)
// Song files played by the card itself on its OPL4 (song.h): a MOD (4-8 channels) or a VGM / VGZ (AdLib, OPL3,
// OPL4), put in card memory with MEM_WRITE and left there while it plays. A gzipped one is unpacked after itself.
#define CMD_SONG_PLAY       0x82    // addr(3) len(3) (0: what SONG_SPACE gave room for) -> 1 byte: 0 playing, 1 not a file it knows, 2 damaged, 3 too big
#define CMD_SONG_STOP       0x83    // - : and the OPL4 silent
#define CMD_SONG_STATUS     0x84    // - -> 38 bytes: state (0 stopped, 1 playing), kind (1 MOD, 2 VGM), position and length (a MOD's), seconds played (2), the title (32, 0-padded)
#define CMD_SONG_SPACE      0x86    // n(2) more(1) -> 3 bytes: where to put the next n bytes of a song (more 0: a new one), 0 when there is no room
// The CPC's own memory, the card in control of its bus (cpcbus.h; the Z80 stopped a millisecond at a time).
// bank: 0-7 with the RAM banking &C0+bank, 255 as it is. -> 1 byte: 0 done, 1 the bus was not given (the
// level shifter's wires), 2 a disc or the tape was in use, 3 this CPC has no extra RAM, 4 no such card memory
#define CMD_BUS_PUT         0xE8    // card(3) cpc(2) n(2) bank(1): card memory into the CPC (card &FFxxxx: the canvas, from its byte xxxx)
#define CMD_BUS_GET         0xE9    // card(3) cpc(2) n(2) bank(1): the CPC's RAM (never a ROM) into card memory (&080000-&37FFFF)
#define CMD_BUS_FILL        0xEA    // cpc(2) n(2) value(1) bank(1)
#define CMD_BUS_SHOW        0xEC    // how(1: b0 buffer, b1 all 16K), page(1: &C0, &40): the canvas's bytes changed since that buffer was
                                    // last shown into the CPC's screen there -> as above. Not 0: nothing lost, and at once:
                                    // use CANVAS_DIRTY and the Z80 (a card without the bus, a disc being read)
#define CMD_BUS_LOOK        0xEB    // -> 2 bytes: as above, and 1 when the CPC has banked RAM (a 6128), 0 (a 464 or 664)
#define CMD_SCOPE           0x87    // kind(2) x y w h (2 each; w 0: the viewport): the sound drawn by the card each picture, until kind 0: 1 each channel's wave, 2 the spectrum, 3 both (8 or 16 bits a dot; it uses the texture copy's SRAM: textured drawing stops it)
#define CMD_INFLATE         0x85    // from(3) len(3) to(3) -> 3 bytes: a gzip (or deflate) stream in card memory unpacked: its length, 0 if damaged

// Fonts: 8x8, 256 characters, a row a byte, bit 7 = the left dot (the CPC's matrix layout).
// Font 0 is built in (UB8); fonts 1-7 live in card memory, from FONT_WRITE, and FONT_SAVE keeps
// one in the card's flash (loaded again at power-on). An empty font draws as font 0.
#define CMD_FONT_WRITE      0x90    // font(1) first(1) count(1, 0 = 256) then count x 8 bytes
#define CMD_FONT_SAVE       0x91    // font(1): to flash
#define CMD_GTEXT           0x92    // x y fg bg(&FFFF = clear) (2 each) font scale len (1 each) chars; scale b0-3 1-8, b4-6 the characters that many dots closer than 8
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
// Escape-time fractals, drawn row by row as a job (other commands run between rows)
#define CMD_FRACTAL_RESET   0xA0    // the type's whole picture (centre and width)
#define CMD_FRACTAL_ZOOM    0xA1    // px(2) py(2) f(1): new centre at that dot of the last
                                    // picture; f 32 = 2x in, 16 = same, 8 = 2x out (0: no zoom)
#define CMD_FRACTAL_DRAW    0xA2    // target(1) iterations(2): 0 = V9990, 1-3 = canvas mode 0-2
#define CMD_FRACTAL_GET     0xA3    // -> centre x, centre y, width (REAL format: exact)
#define CMD_FRACTAL_SET     0xA6    // type(1: 0 Mandelbrot, 1 Julia, 2 Burning Ship, 3 Tricorn, 4 cubic)
                                    // kr ki (4 each, 16.16: Julia's constant): its whole picture
#define CMD_FRACTAL_VIEW    0xA7    // cx cy w (4 each, 16.16): the centre and width
#define CMD_FRACTAL_PALETTE 0xAA    // which(1: 0 V9990, 1 canvas) n(1) inside(1), then n colours for
                                    // the escape counts (cycled)
#define CMD_FRACTAL_IMAGE   0xBD    // address(3) w h(2 each) aspect(2: a dot's height over its width x 256)
                                    // iterations(2) format(1): the picture into card memory (FRACTAL_PALETTE
                                    // 1's colours, all of them): 0 a byte a dot, 1 two dots a byte (the left
                                    // one high), 2 four dots a byte as the CPC's mode 1. MEM_READ fetches it.
                                    // 3: FRACTAL_SMOOTH's colours at 16 bits, laid out as SURFACE's (256 dots a line, 512 or 1024: the
                                    // first it fits in)
// Drawing off the screen, for a picture that belongs in a window (SymbOS: the V9990 is its desktop)
#define CMD_SURFACE         0x67    // address(3) mode(1): everything drawn from now on goes into card memory and
                                    // the V9990 is left alone. 1: 256 dots a line at 8 bits (as |GFX), 2: 256 at 16
                                    // (as |GFX,16), 3: 512 at 8, 4: 512 at 16, 5: 1024 at 8, 6: 1024 at 16; 256 lines. 0: the V9990 again (so does
                                    // DRAW_RESET). The even bytes are at the address, the odd ones 256K after it (as
                                    // in the V9990), 32K to 256K each, twice that with GFX_DBUF. The viewport: all of it
#define CMD_PACK_COLOURS    0x68    // n(1, 1-16) then n colours (2 each, G5 R5 B5): what IMAGE_PACK's numbers look like
#define CMD_IMAGE_PACK      0x69    // x y w h(2 each) address(3) format(1, FRACTAL_IMAGE's) dither(1): that part of the
                                    // drawing into card memory, each dot the nearest of PACK_COLOURS' (dither: how far
                                    // it may be pushed to mix two of them, 0 none, 64 usual). A 2 or 4 bit drawing's
                                    // dots go as they are. Format 3: 24 bits a dot, B G R, as a .BMP file has them (up to 340
                                    // dots wide a time). MEM_READ fetches it
#define CMD_OVERLAY         0x6A    // slot(1) key(1) flags(1) x y w h(2 each) address(3): a drawing in card memory (laid
                                    // out as SURFACE's) shown on HDMI over a V9990 picture of 4 bits a dot (SymbOS's
                                    // desktop), with all its colours, wherever that picture has colour `key` (0-15)
                                    // inside x y w h (dots of its display): what is in front of a window stays in
                                    // front. flags b4: x and y are places in the V9990's image, not its display: it scrolls
                                    // with it. b0: each dot twice across, b1: 16 bits a dot (else 8), b2: 512 dots a
                                    // line (else 256), b3: the next commands wait until it is on screen (as GFX_FLIP).
                                    // b5: 1024 dots a line (then not b2), b6: in front of the other slots from now on. Slots 0 to 7; two may
                                    // have the same key: where both lie over one place the one in front shows (as the
                                    // window over the other's: send b6 when a window comes to the front). Until b6: 0 in
                                    // front, then 1 2 4 5 6 7, 3 at the back. key 255: that slot off; slot 255: all of them
#define CMD_OVERLAY_NEW     0x6B    // -> slot(1), address(3): a slot of 0-2 for a program's window, the program's until
                                    // OVERLAY_FREE, and 128K of each half of card memory for its drawings (two of 256 x 256
                                    // at 16 bits: at the address and 64K after it); slot 255: none left. (Slot 3 is the
                                    // desktop's: a picture behind everything, at &100000)
#define CMD_OVERLAY_OPEN    0x6E    // mode(1, SURFACE's 1-6) drawings(1: 1 or 2) -> slot(1), address, address(3 each): as
                                    // OVERLAY_NEW, with room for drawings of any size: a slot of 0-2, 4-7 (put in front of the
                                    // others) and where its two drawings go (the same twice for one). 255: no slot, or not
                                    // the room. At the most, two drawings each: 7 slots of 256 x 256 at 16 bits, 4 of 512
                                    // or 1 of 1024 (and two of 512)
#define CMD_OVERLAY_FREE    0x6C    // slot(1): given back, and off (255: all)
#define CMD_OVERLAY_OWNERS  0x6F    // -> 8 bytes, slots 0 to 7: who has it, 255 nobody. Who is what port &FF4A's b6-0 said when
                                    // OVERLAY_NEW or OVERLAY_OPEN gave it out (programs that take turns write their number there;
                                    // 0: one that does not). For giving back the slots of a program that is gone. Slot 3: 255
#define CMD_OVERLAY_GET     0x6D    // -> 1: they show (0: off, another mode, or the output cannot keep up)
// Films (film.h; cpc/symbos/makefilm makes the files): the program sends the file's bytes, the card decodes the pictures, scales
// them, shows each at its time and plays the sound. One at a time; the last megabyte of card memory (the OPL4's samples) is its
#define CMD_FILM_OPEN       0x70    // -> number(1): a new film (one that was open is gone); 0: it cannot. Then FILM_DATA with the file from its start
#define CMD_FILM_DATA       0x71    // count(2, up to 4000), then that many bytes of the file. Room for them: FILM_STATUS
#define CMD_FILM_SHOW       0x72    // slot(1) mode(1, SURFACE's 2, 4 or 6) w h (2 each) address address (3 each): where its
                                    // pictures go: w x h dots of two drawings (the same twice: one, drawn in as it is seen), in turn. slot: the
                                    // overlay the program shows them with (255 none): it always has the finished one, whatever
                                    // of the two OVERLAY is told. Addresses below 0x10000, the start
                                    // of a row: the V9990's own picture, 256 dots across, 16 bits (mode 2), black around the film;
                                    // the second the same, or 0x10000 more: two pictures, changed by its scroll registers
#define CMD_FILM_CTRL       0x73    // what(1) value(3): 0 close it; 1 play (from the start it does); 2 pause; 3 the file has been
                                    // sent to its end; 4 loudness 0-256; 5 go to picture `value`, a key picture: FILM_DATA goes on from its place;
                                    // 6 its colours: 1 32768, 2 4096 (both dithered), 0 what the file says
#define CMD_FILM_STATUS     0x74    // -> number(1) state(1: 0 none, 1 no picture yet, 2 filling up, 3 playing, 4 paused, 5 ended, 6 not a
                                    // film; b7: FILM_SHOW's new size not drawn yet) room(2: x 256 bytes) picture pictures (3 each) width height, shape (x 1000), pictures
                                    // in 100 s, pictures left out (2 each)
// Pictures (pict.h): JPEG (progressive too), PNG, GIF (moving ones too), BMP. The program sends the file's bytes, the card decodes
// them and draws any part at any size. One at a time, in the film's memory: opening one closes the film, and the other way round
#define CMD_PICTURE_OPEN    0x75    // size(3, the file's; 0: not known, then a GIF does not move) -> number(1): 0 it cannot. Then PICTURE_DATA with the file from its start
#define CMD_PICTURE_DATA    0x76    // count(2, up to 4000), then that many bytes. Room for them: PICTURE_STATUS
#define CMD_PICTURE_DRAW    0x77    // mode(1, SURFACE's 2, 4 or 6) address(3) w h, x y w h, x y w h (2 each) colour(2): the
                                    // drawing's first w x h dots are its (a line as long as the mode's); in it the second x y w h gets
                                    // the third, a part of the picture (in its dots as they are kept: STATUS), smoothed and dithered to
                                    // 15 bits; the rest is the colour. Done when STATUS's b7 is 0. Address below 0x10000: the V9990's
                                    // own picture (mode 2). While there is no picture yet all of it is the colour
#define CMD_PICTURE_CTRL    0x78    // what(1) value(3): 0 close it; 1 a moving one goes on; 2 it stops; 3 the file has been sent to its end
#define CMD_PICTURE_STATUS  0x79    // -> 20 bytes: number, state (0 none, 1 no picture yet, 2 coming, 3 all there, 4 the file was
                                    // cut short, 5 a moving one: DATA to its end all the same, 6 it cannot; b6 stopped, b7 a drawing is being
                                    // made), room(2, x 256 bytes), width height (the file's, 2 each, the way up it is
                                    // seen), width height (as it is kept: one too large is made smaller, 2 each), sort (1 JPEG, 2 progressive, 3 PNG, 4 GIF, 5 BMP),
                                    // changes (counts up when there is more or something else to see: draw it again), per cent
                                    // there, why it cannot (1 not a picture, 2 a sort it does not know, 3 too large, 4 damaged), pictures shown(2), 0(2)
// Card programs (card_prog.h): code of its own in the card's flash, apart from the firmware, run by the card beside everything else
#define CMD_PROG_OPEN       0x7A    // n(1), then n letters it is told -> 1; 0: none there (the one that ran is gone). It asks for engine 1
#define CMD_PROG_SHOW       0x7B    // where its pictures go, scaled: as FILM_SHOW
#define CMD_PROG_KEY        0x7C    // key down(1 each): a key pressed (1) or let go (0). The codes are the program's own
#define CMD_PROG_STATUS     0x7D    // -> state(1: 0 none, 1 starting, 2 running, 3 it has ended, 4 it cannot, or went wrong) what is in the flash(1: b0 a program, b1 data)
                                    // pictures(4) milliseconds since it was opened(4) 0(2)
#define CMD_PROG_CTRL       0x7E    // what(1): 0 close it
#define CMD_PROG_PUT        0x7F    // what(1) n(2), then n bytes: a program, or the data it reads, into the flash (over the one there)
                                    // -> 1; 0: it cannot. 0 a program (n 4: its size), 1 the data (n 4: its size, up to 11008K): the one
                                    // running is closed. 2: the next n bytes (up to 4000; every 4096 take some 60 ms, HDMI's picture
                                    // is held meanwhile; what is there already is not written again). 3 (n 0): that was all -> 1 if
                                    // every byte is there. Until then the old one is gone and the new one does not count
// The firmware's engines: what the card has in the part of its fast memory that is not always the same
#define CMD_ENGINE          0x4E    // which(1) -> wanted(1) now(1) room(1, KB of it left): 0 the normal one (everything the card does),
                                    // 1 SymbOS's: every V9990 mode's rows are made as they are sent (HDMI's frame buffer
                                    // is given up), by code in SRAM. 255: only ask. The change takes a few pictures: ask until now
                                    // is what is wanted. Back to 0 by itself at the CPC's reset and when its own screen is asked for
                                    // on HDMI (that needs the frame buffer: with it on, 1 is refused, wanted stays 0)
#define CMD_FRACTAL_SMOOTH  0xBE    // n(1) cycle(2) then n colours (2 each, G5 R5 B5): on the V9990 in BD16,
                                    // blended from one to the next, once round in `cycle` iterations; n 0: off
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
// The maths engine: vectors, matrices, quaternions and geometry on BASIC's own numbers.
// Every input and result is a 5-byte CPC real (fn b7: a one-number result as a BASIC integer
// instead), worked in double precision. A result too big for its format is clamped and sets
// OVF; a zero length, a matrix that cannot be inverted or a ray parallel to a plane sets DIV0.
// d: the vectors' size, 2-4 (x y [z [w]]). A matrix is 16 numbers, row by row (m(r*4+c)),
// for column vectors: p' = M p, the move in m(3), m(7), m(11). A quaternion is x y z w.
// Angles in degrees. "-> 1" is one number, "-> d" a vector.
#define CMD_VMATH           0x18    // fn d n(2), then the inputs -> the results
#define CMD_HELP            0x16    // part(1) width(1) n(1), then n characters of an RSX name (none: the
                                    // list) -> len(2), then len bytes of its help, wrapped to width (from 512 x part)
#define CMD_HDMI            0x2B    // shape(1) keep(1): the picture's shape on the output: 0 4:3, 1 16:9, 2 exact
                                    // dots (dvi.h), &FF as it is; keep 1: this shape and the output now are
                                    // kept in flash, for every start from now on (OVF: not written)
// The card's settings: item 0 the HDMI output (0-7), 1 the picture's shape (0-2), 2 what it shows after
// power-on and a reset (0 the V9990, 1 the CPC's screen, 2 the CPC's but the V9990 while its display is on), 3 the start-up logo (0 off, 1 on),
// 5 the output's rate (50 or 60: the same picture at that rate, where there is one: |GFX,60)
#define CMD_CONFIG          0x2C    // item(1) value(1): set now; item &FF: all of them kept in flash (OVF: no such setting; not written)
#define CMD_CONFIG_GET      0x2D    // item(1) -> value(1); item 4: 1 when the settings now are the ones kept
#define CMD_GFX_GET         0x2E    // x(2) y(2) -> the V9990's dot there (2; 0 outside the picture)
#define CMD_RT_PROGRESS     0x2F    // -> rows done (2, signed: -1 finished), seconds so far (a BASIC real, 5)
#define CMD_SCREEN          0x15    // screen(1) output(1): the HDMI output shows 0 the V9990, 1 the CPC's
                                    // own screen; output 0-7 (dvi.h: 0 720x576 50 Hz ... 3 1280x720),
                                    // &FF the one in use (a game leaves the monitor's choice alone)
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

// The 3D world (copro.c "the 3D world"): faces kept on the card, drawn through a camera, Z-tested.
// World units are 16-bit, z up; the depth for the Z-buffer and textures is units / 8.
#define CMD_W_VERTS         0xD5    // first(2) n(1), then n vertices x y z (2 each, signed); up to 8192
#define CMD_W_FACES         0xD6    // first(2) n(1), then n faces (15 bytes each): a b c d (2 each,
                                    // d = 65535 a triangle; a = 65535 an empty face) colour slot
                                    // flags u0 v0 u1 v1 (1 each). Corners anticlockwise seen from the
                                    // front; a quad's texels: a u0,v0 b u1,v0 c u1,v1 d u0,v1 (they
                                    // repeat), slot 255: colour. flags b0 lit by the sun, b1 hazed
                                    // with distance, b2 both sides. Up to 4096
#define WF_SIZE_BYTES       15u
#define CMD_W_CAMERA        0xD7    // x y z (2 each, signed) yaw pitch roll (2 each, 65536 = a turn;
                                    // yaw 0 looks along +x, 16384 along +y) focal (2: dots for 1 at
                                    // depth 1) near fog0 fog1 (2 each, units) haze (1: the colour far
                                    // things fade to); the picture's centre is the viewport's
#define CMD_W_DRAW          0xD8    // first(2) count(2): those faces drawn into the page being drawn
#define CMD_W_SKY           0xD9    // ns ng sstep gstep (1 each), then ns sky colours (the horizon
                                    // up), ng ground colours (the horizon down): the whole picture,
                                    // a band each step/1024 of height (sine), seen from the camera
#define CMD_W_MODEL         0xDA    // id(1) x y z (2 each, signed) yaw pitch roll (1 each, 256 = a
                                    // turn) scale(2: units x 256 a model unit) flags(1: W_FACES's b1
                                    // haze, b2 both sides): a solid model in the world
#define CMD_W_PATH          0xDB    // path(0-3) first(2) n, then n points (10 bytes each): x y z heading
                                    // (2 each; heading 65536 a turn) roll(1, 256 a turn: + the right side
                                    // up) pad(1). A closed loop of up to 1024 points
#define CMD_W_PMODEL        0xDC    // id path s(2: 65536 a lap) d up (2 each, signed: across along the
                                    // banked right, up along the banked up) yaw pitch roll (1 each, added
                                    // to the path's) scale(2) flags (b1 haze, b2 both sides, b3 not below
                                    // z 0): W_MODEL at that place on the path, turned with it
#define CMD_W_PCAMERA       0xDD    // path s(2) d up back (2 each, signed: back = behind, along the path)
                                    // yaw pitch (2 each, yaw added to the path's) rollmul(1: the path's
                                    // roll x /255) focal near fog0 fog1 (2 each) haze(1)
#define CMD_W_SPRITE        0xDE    // slot x y z half-size (2 each) key flags (1 each: b0 key texels
                                    // see-through, b1 haze): a billboard facing the camera, Z-tested
#define CMD_W_PSPRITE       0xDF    // slot path s(2) d up half-size (2 each) key flags (b3 not below z 0):
                                    // W_SPRITE at a place on a path
// Queries and batches. Results come back as the other commands' do (RESULT, &FF42).
#define CMD_W_RAY           0xF0    // ox oy oz dx dy dz maxd first count (2 each) ns(1), then ns spheres
                                    // x y z r (2 each) -> kind(1: 0 nothing, 1 a face, 2 a sphere)
                                    // number(2) t(2: units along it) x y z (2 each): the nearest hit
                                    // of faces first..first+count-1 and the spheres within maxd
#define CMD_W_PROJECT       0xF1    // n, then n points x y z (2 each) -> n x screen x y (2 each, signed;
                                    // -32768 behind the camera) depth (2)
#define CMD_W_MODELS        0xF2    // n, then n models: id x y z (2 each) yaw pitch roll (1 each) scale(2)
                                    // flags set (1 each: set 0-7 a W_RECOLOUR set, 255 its own colours)
#define CMD_W_RECOLOUR      0xF3    // set (0-7) n, then n pairs from to: set = no change but those
#define CMD_W_PARTS         0xF4    // n, then n particles x y z (2 each) colour size (1 each: units across):
                                    // squares facing the camera, hazed, Z-tested
#define CMD_W_LINES         0xF5    // n, then n lines x1 y1 z1 x2 y2 z2 (2 each) colour: clipped, Z-tested


// The 3D world, more (copro_world2.inc): textures, floors and skies, the grid map, things that
// move by themselves, frame lists. All general.
#define CMD_TEX_MIP         0xB6    // slot key(1 each; key 255: none): the slot's mipmaps made from it now
#define CMD_TEX_ANIM        0xB7    // slot n fps (1 each): the slot shows slots slot..slot+n-1 in turn
#define CMD_TEX_SCROLL      0xB9    // slot du dv (du dv 2 each, signed: texels a second x 16): its texels slide
#define CMD_DRAW_MODE       0xAD    // flags: b0 2D drawing into the page being drawn only (double
                                    // buffered), b1 2D drawing not clipped to the viewport
#define CMD_LIST_BEGIN      0xAF    // id (0-15): the commands after it kept in list id, not run
#define CMD_LIST_END        0xBA    // the list kept
#define CMD_LIST_RUN        0xBB    // id: the list's commands run
#define CMD_LIST_POKE       0xBC    // id offset(2) n, then n bytes: the list's bytes changed
#define CMD_W_SPRITEX       0xE2    // slot x y z hw hh (2 each) u0 v0 u1 v1 key flags (1 each): a
                                    // billboard from part of a texture, any width and height
#define CMD_W_PLANE         0xE3    // z(2) slot flags(1 each) scale(2: units x 16 a texel) uo vo(2 each,
                                    // texels) x0 y0 x1 y1 (2 each; x1 <= x0: no bounds) colour: a level
                                    // floor or ceiling, textured, Z-tested
#define CMD_W_SKYLAYER      0xE4    // n slot flags(1 each) turn hor vscale drift(2 each) par key(1 each)
#define CMD_W_SKYTEX        0xE5    // the sky's layers that are on, behind everything
#define CMD_W_OPTIONS       0xE6    // flags: b0 the haze worked out every 16 dots, not once a face; b1 BD16: the colours in commands are BD8 numbers
#define CMD_W_COLOURS       0xE1    // first n(1 each), then n x BD16 colour(2: G5 R5 B5): what the 256 numbers of W_OPTIONS b1 are from now on,
                                    // in textures and in every command that draws at 16 bits; n 0: the BD8 colours again (also DRAW_RESET). Before TEX_MIP
#define CMD_W_TINT          0xE7    // colour amount(1 each): the viewport towards the colour
#define CMD_W_DECAL         0xED    // x y z (2 each) nx ny nz (1 each, signed) hs(2) slot key: a mark on a wall
#define CMD_W_GRID          0xEE    // first count (2 each): those faces filed by map cell
#define CMD_W_DRAWV         0xEF    // maxd(2): the faces of the cells that can be seen, and the decals
#define CMD_MAP_DEF         0xF6    // w h (1 each, up to 64) cell ox oy (2 each): a grid map
#define CMD_MAP_WRITE       0xF7    // first(2) n(1), then n cells (codes)
#define CMD_MAP_KIND        0xF8    // code kind (1 each): b0 solid, b1 opaque
#define CMD_MAP_MOVE        0xF9    // x y dx dy r (2 each) -> x y (2 each) stopped(1: b0 x, b1 y)
#define CMD_MAP_SIGHT       0xFA    // x0 y0 x1 y1 (2 each) -> 1 nothing opaque between, 0
#define CMD_MAP_RAY         0xFB    // x y angle maxd (2 each; angle 65536 a turn) -> distance(2, 65535 none) cx cy code side(1 each)
#define CMD_MAP_FLOW        0xFC    // x y (2 each): the way to that cell worked out from every cell
#define CMD_MAP_DIRS        0xFD    // n, then n places x y (2 each) -> n angles (1 each, 256 a turn; 255 none)
#define CMD_MAP_GET         0xFE    // x y (2 each) -> cx cy code (1 each; code 255 off the map)
#define CMD_ACT_SET         0xCF    // n slot nfr fps (1 each) x y z vx vy vz hs (2 each) flags key (1 each)
#define CMD_ACT_VEL         0xD0    // n(1) vx vy vz (2 each)
#define CMD_ACT_DRAW        0xD1    // every actor moved by the time since the last, and drawn
#define CMD_ACT_GET         0xD2    // n -> x y z (2 each) stopped(1)
#define CMD_PS_EMIT         0xD3    // x y z (2 each) n colour speed life grav size (1 each)
#define CMD_PS_DRAW         0xD4    // the particles moved and drawn
#define CMD_WG_DEF          0x5D    // g(1) first n (2 each): those vertices a group, as they are now
#define CMD_WG_GO           0x5E    // g(1) dx dy dz speed (2 each): the group slides to that offset
#define CMD_WG_GET          0x5F    // g -> moving(1) dx dy dz (2 each)
// A world too large for the card (copro_terrain.inc): its ground in tiles and its scenery in blocks,
// brought by the CPC as the eye moves. xyz here: 32 bits
#define CMD_WT_DEF          0x88    // levels detail(1 each) cell(2) heights x 2^-n(1) w h(2 each, tiles of the finest level)
#define CMD_WT_TILE         0x89    // level(1; b7: all 0, no data) tx ty(2 each) address(3): a tile, 10240 bytes there
#define CMD_WT_EYE          0x8A    // x y z (4 each, x 256), then as W_CAMERA from its yaw on
#define CMD_WT_DRAW         0x8B    // flags(1): the ground; b0 blended (BD16 only); b1 its colour once for two dots, quicker
#define CMD_W_ORIGIN        0xE0    // x y z (4 each, x 256) n(1): until the next WT_EYE the W_ places are from there, in 1/2^n units
#define CMD_WT_NEED         0x8C    // -> level(1, 255: none) tx ty(2 each): the tile to bring next
#define CMD_WT_HEIGHT       0x8D    // x y (4 each, x 256) -> the ground's height (4, x 16) and kind(1)
#define CMD_WT_PALETTE      0x97    // address(3): 16 kinds x 8 lights x 4 grains, a colour each; then 16 x r g b grain (b7: built on)
#define CMD_WS_DEF          0x8E    // address(3) n(2): the table of blocks, 16 bytes each
#define CMD_WS_NEED         0x8F    // -> the block to bring next (2, 65535: none)
#define CMD_WS_PUT          0x94    // block(2) address(3): it is there: vertices faces(2 each), then them
#define CMD_WS_DRAW         0x95    // the blocks in range
#define CMD_WS_HIT          0x96    // dx dy dz (2 each, x 16) -> 1: a face between the eye and there
// The raytracer (copro_rt.inc): a scene of spheres over a chequered floor, drawn as a job a row
// at a time while the CPC goes on (RT_STATUS is answered between rows)
#define CMD_RT_STOP         0x17    // the job stopped
#define CMD_RT_SPHERE       0x19    // i(1) x y z r (2 each, units x 256) material(1); r 0: none
#define CMD_RT_MATERIAL     0x1A    // i r g b reflect (1 each, 0-255)
#define CMD_RT_CAMERA       0x1B    // x y z tx ty tz (2 each, x 256) fov(2: x 1000)
#define CMD_RT_LIGHT        0x1C    // x y z (2 each, x 256) soft ambient (1 each, x 256 / x 255)
#define CMD_RT_DEFAULT      0x1D    // the scene of the business-card raytracer
#define CMD_RT_DRAW         0x1E    // x y w h (2 each; w 0: the viewport) rays step (1 each): the job
#define CMD_RT_STATUS       0x1F    // -> rows done (2: 65535 finished) us(4): the time so far
#define CMD_RT_TARGET       0x29    // t: 0 the V9990, 1-3 the CPC canvas in mode 0-2, 4-6 both (canvas mode t-4)
#define CMD_RT_PALETTE      0x2A    // mode, then 16 inks (firmware colour numbers 0-26; mode 1 uses 4, mode 2 2)
// and scenes written as text, in the way of POV-Ray's language (copro_scene.inc): drawn by RT_DRAW from then on
#define CMD_RT_SCENE        0x49    // address(3) length(2) clock(2: x 256) -> error(1: 0 none) line(2) place(2) objects(1) lights(1) n(1), n characters: the error in words
#define CMD_RT_VIEW         0x4A    // aspect(2: a dot's height / its width x 256; 0: 256) yaw pitch (2 each, degrees, about what the camera looks at) zoom(2: x 256) bounces(1: 1-9)
#define CMD_RT_PART         0x4B    // w h ox oy (2 each): the next RT_DRAW draws its x y w h as the part at ox, oy of a picture w x h dots large (any size)
// and to edit one: what is where, in a view of it: V = view(1: 0 the camera's, 1 from above (x, z), 2 from in front (x, y), 3 from
// the right (z, y)) x y w h (2 each: where it is drawn), and of the views 1-3 the middle cu cv (2 each) and dots a unit (2: x 16).
// Lengths and places in hundredths. RT_VIEW's dots' shape
#define CMD_RT_PICK         0x4C    // V dx dy (2 each: a dot of it, from its corner) plane(2) -> object(1: 0 on in the text's order, 128 on a light, 255 none), the
                                    //   place on it x y z (2 each), and the dot's place x y z where the view 0 meets y = plane (the others: plane is what they do not show)
#define CMD_RT_WIRE         0x4D    // V flags(1: 1 a grid of units, 2 only the picked, 4 lights and the camera) picked(1: as RT_PICK's, 255 none) colour, the picked's, the grid's (2 each): in lines

void copro_reset(void);                         // core 1
void copro_reset_3d(void);                      // core 0: the 3D part's share of it (engine.c)
bool copro_idle_3d(void);                       // core 0: may the 3D part be swapped out now?
bool copro_idle(void);                          // no command queued or running
uint32_t copro_console_cmd(const uint8_t *c, uint32_t len, uint8_t *out, uint32_t max, uint32_t *n, void (*step)(void));   // the console's "cmd"
void copro_mem_changed(void);                   // card memory written outside the copro: its SRAM copies dropped
uint32_t copro_scope_us(void);                  // the scope's last picture: core 0's time
void copro_scope(int kind);                     // (the console, core 0)
void *copro_small_scratch(void);                // 4.7K of SRAM to borrow between commands, at no cost (the 3D world's)
uint8_t *copro_scratch(void);                   // 16K of SRAM to borrow between commands (the texture copy, dropped)
void copro_write(uint8_t p, uint8_t data);      // core 1, OUT to &FF4p
void copro_after_read(uint8_t p);               // core 1, after IN from &FF4p
void copro_poll(void);                          // core 1, often: results and status to the bus
void copro_task(void);                          // core 0: runs the queued commands
bool copro_setting_set(int item, uint8_t v);   // CMD_CONFIG's items -> false: no such item or value
int copro_setting_get(int item);
void copro_settings_load(void);         // power-on: the HDMI output and shape kept in flash
bool copro_settings_save(void);         // those now into flash (core 0; CMD_HDMI, the console)
void copro_init(void);                          // core 1 at power-on: fonts from flash

// For the USB console (core 0)
typedef struct {
    uint32_t queued, results;           // command bytes waiting, result bytes waiting
    uint8_t  status;                    // STATUS as the CPC reads it now
    uint8_t  format;                    // CMD_SET_FORMAT
    bool     executing;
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
extern double copro_op_us[256];        // (the emulator only: the card time charged to each)
extern bool copro_zbuf_full;   // the bench: ZBUF_CLEAR clears it all every time (not just the part drawn in)
void copro_bench_canvas(uint8_t rom);
void copro_w_counts(uint32_t c[3]);
int copro_tex_log2w(int slot);
uint32_t copro_rt_bench(int rays, int step, uint32_t *tests);   // the console's "rt": the default scene traced, us
int copro_fractal_row(void);          // the fractal being drawn: its next row, -1 when done
uint32_t copro_fractal_iters(void);   // iterations done so far (all fractals)                   // a texture slot's log2 width (255: none)             // the 3D world's counts (faces, triangles, sky samples)
// the timing model (UB_TIMING_MODEL, the emulator): the DVI pictures core 0 would have finished
uint32_t copro_tm_display_frame(void);
bool copro_tm_active(void);
bool copro_tm_core0_busy(void);

UB_EXTERN_C_END
