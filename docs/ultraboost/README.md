# Ultraboost (RP2350B)

> **A PREVIEW in CPCSyntaxError.** The card's module runs on its own, but it has not been
> connected to a CPC yet. The emulator runs
> the card's own firmware code, so you can write programs for the card now. This is the card's
> design document (from its own project); the part for the emulator is
> [Using the card in CPCSyntaxError](#using-the-card-in-cpcsyntaxerror). The demos and the card's
> ROM source are in `examples/ultraboost/`.

An Amstrad CPC expansion card built on a **Waveshare Core2350B2** (RP2350B, 8 MB PSRAM, 16 MB flash).

The card serves **upper ROMs** and **I/O ports**. The RP2350B emulates the devices behind them:

| What | Where |
|---|---|
| Upper ROMs (built in or loaded by the CPC) | any ROM number 0-255, selected with OUT &DFxx |
| Math / 3D coprocessor | &FF40-&FF4F (Ultraboost v7 port map, so `accel_rom.asm` code carries over) |
| ROM manager (load / edit pseudo ROMs) | &FF50-&FF57 |
| V9990, GFX9000 compatible | &FF60-&FF6F |
| Test register (reads back the last byte written) | &FF5E |
| Card ID (reads &55) | &FF5F |
| OPL4 (YMF278B): FM (register, data; the second bank), sample part (register, data) | &FFC4-&FFC7, &FF7E-&FF7F |
| Reserved (reads &FF) | the rest of &FF40-&FF7F |

Its sound goes out on HDMI only. No RAM replacement. No level shifter (tested by the user).
The V9990 picture goes out on DVI (HSTX, GPIO 12-19). The CPC keeps its own monitor.

## What is in this repository

| Folder | What |
|---|---|
| `firmware/` | the RP2350B firmware (see [Build](#build)) |
| `examples/ultraboost/` | the card's CPC ROM, the demos and games, the ready-made discs (`.dsk`), COAST FLYER's folder for an M4 Board (`disk_flight`) and the tools that make them |
| `hardware/` | [HARDWARE.md](HARDWARE.md), the wiring sheets, the KiCad board, the USB console and test scripts |

The emulator and its tests (`emulator/`, `emulator-tests/`), the HDMI capture viewer (`hdmiview/`) and
`retired/`, `scratch/` and `downloads/` are mentioned below but are not in it. To build the CPC side, put
[RASM](https://github.com/EdouardBERGE/rasm) 3.2.4 at `examples/ultraboost/tools/rasm.exe`.

## Pin plan

Building the card (every wire, power, the DVI connector, parts, bring-up):
[hardware/HARDWARE.md](HARDWARE.md).

| GPIO | Signal | Dir | Seen by |
|---|---|---|---|
| 0-10 | A3-A13 | in | PIO0, PIO2 |
| 11 | /ROMEN | in | PIO0 |
| 12-19 | DVI (HSTX) | out | fixed by the chip |
| 20 | ROMDIS | out | driven by PIO1, read back by PIO0 |
| 21-28 | D0-D7 | in/out | PIO0 drives; all blocks can read |
| 29-31 | A0-A2 | in | PIO0, PIO2 |
| 32 | A14 | in | PIO1 |
| 33 | A15 | in | PIO1 |
| 34 | /IORQ | in | PIO1 |
| 35 | /RD | in | PIO1 |
| 36 | /WR | in | PIO1 |
| 37 | /MREQ | in | GPIO |
| 38 | /INT | out, open drain | GPIO (V9990 interrupt) |
| 39 | module LED | out | the module's own red LED (470 ohm, on the module); nothing on the card |
| 40-43 | /BUSRQ, /BUSAK, /NMI, READY | | through the level shifter |
| 44 | RAMDIS | | through a diode, not fitted yet |
| 45, 46 | /RESET, BUS RESET | in, out | through the level shifter |
| 47 | PSRAM CS | | inside the module, do not connect |

CPC wires: A0-A15, D0-D7, /IORQ, /RD, /WR, /MREQ, /ROMEN, ROMDIS, /INT straight; /BUSRQ, /BUSAK, /NMI, READY,
/RESET, BUS RESET through a level shifter; RAMDIS through a diode. Plus +5 V and GND.
Not used: /M1, /RFSH, /HALT, /RAMRD, CLK, sound. The plan: `FULL_BUS_PLAN.md`.

### Why this order

- **5 V tolerance:** every CPC wire is on GPIO 0-11 or 20-39. GPIO 40-47 are the ADC pins, and
  the RP2350 pin table does not mark them 5 V tolerant.
- **One PIO block sees 32 pins** (GPIOBASE 0 = GPIO 0-31, GPIOBASE 16 = GPIO 16-47), and pin
  numbers wrap at 32. The ROM path needs D0-D7, A0-A13, /ROMEN and ROMDIS in one block: 24 pins.
  The only 24 free, 5 V tolerant pins in one window are GPIO 20-31 + 0-11, which are contiguous
  mod 32. So A0-A2 are on 29-31 and A3-A13 continue on 0-10.
- A14, A15 and the strobes then go on 32-36, where a GPIOBASE 16 block sees them.
- **ROMDIS on GPIO20** is in both windows: PIO1 (which sees A15) drives it, PIO0 reads it back.

## Bus engine

No CPU core is in any of the Z80's bus cycles. PIO state machines and DMA do it all. (The card's own cycles, when it
has taken the bus, are made by core 0: `hal_bus.c`.)

| Block | State machine | Job |
|---|---|---|
| PIO0 (base 0) | `rom_addr` | On /ROMEN low: if a card ROM is selected and ROMDIS is high (upper ROM), push `rom_base \| A0-A13` |
| PIO0 | `data_drive` | Take one byte, drive D0-D7, release on IRQ 2 |
| PIO1 (base 16) | `io_strobe` | I/O cycles with A15 = A14 = 1: find read or write, signal PIO2 and PIO0, push a tag |
| PIO1 | `romdis` | ROMDIS = A15; runs only while a card ROM is selected (stopped with ROMDIS released) |
| PIO1 | `wr_strobe` | Every /WR (memory or I/O): signal PIO2, push A14, A15 and /IORQ |
| PIO2 (base 0) | `io_read_addr` | On a read of &FF40-&FF7F or &FFC4-&FFC7, push `&io_read_table[port]` |
| PIO2 | `io_rec` | Raw sample of GPIO 0-31 for every I/O event (address + data) |
| PIO2 | `wr_rec` | Raw sample of GPIO 0-31 for every write (A0-A13, D0-D7) |

```
ROM read: rom_addr --DMA E--> DMA F READ_ADDR (trigger) --DMA F--> slot byte --> data_drive
I/O read: io_read_addr --DMA A--> DMA B READ_ADDR (trigger) --DMA B--> table byte --> data_drive
records:  io_rec --DMA C--> raw ring      io_strobe --DMA D--> tag ring   (entry k = one event)
writes:   wr_rec --DMA G--> write ring    wr_strobe --DMA H--> byte ring  (entry k = one write)
```

PIO1 signals the others with RP2350 cross-block IRQs (`irq prev` to PIO0, `irq next` to PIO2).

Core 1 reads the event rings:

- **Write with A13 = 0:** upper ROM select (&DFxx, decoded the way the CPC decodes it).
  Core 1 gives the new slot address to `rom_addr` and starts or stops `romdis`.
- **Write to &FF40-&FF7F:** the device handler.
- **Read of &FF40-&FF7F:** the device "after read" handler, which does the side effect (for
  example the V9990 VRAM pointer goes up) and puts the next value in `io_read_table`.
  The read record is taken after /IORQ goes high, so the table entry can never change while the
  read is still in progress.

And the write rings: every Z80 write goes to the CPC's screen copy (`cpcvid.c`, below). A write
with /IORQ high is a memory write (/WR is never low in a refresh), so the card needs no /MREQ.

## Upper ROMs

- **Slots:** 3 x 16 KB in SRAM (`ROM_SLOTS` in `src/rom.h`): the Ultraboost ROM and two pseudo
  ROMs (a `|CANVAS` is one of them). More ROMs belong on an external ROM board. Bus reads need SRAM
  speed (flash and PSRAM are too slow on a miss), and a ROM switch must be served within a few
  us, so a ROM cannot be copied in when it is selected (16K takes about 0.4 ms): every card ROM
  stays in SRAM. There were 16 slots; their SRAM now holds the V9990's picture (see "Memory").
- **Built-in ROMs:** put `NN_name.rom` files in `firmware/roms/` (NN = ROM number). They are
  built into flash and copied to slots at start-up. ROM 0 or 7 replaces BASIC or AMSDOS while it
  is selected.
- **Pseudo ROMs:** the CPC can map a new ROM number to a free slot and fill it, or change a
  built-in one, through the ROM manager ports. A change to the selected ROM shows at once.
- **ROMDIS** follows A15 only while a card ROM is selected, so the lower ROM (firmware) is never
  disabled.

ROM manager ports (high byte &FF):

| Port | Dir | Function |
|---|---|---|
| &FF50 | W | ROM number to work on |
| &FF51 / &FF52 | W | Offset low / high (14 bits). Auto-increments on every &FF53 access |
| &FF53 | R/W | Data byte at the offset |
| &FF54 | W | Command: 1 MAP, 2 UNMAP, 3 FILL &FF, 4 RESTORE built-in image |
| &FF55 | R | Status: b0 mapped, b1 last command failed, b2 built in |
| &FF56 | R | Free slots |
| &FF57 | R | Number of slots |

Example: make ROM 12 a pseudo ROM from BASIC.

```
OUT &FF50,12:OUT &FF54,1:OUT &FF51,0:OUT &FF52,0
FOR I=0 TO 16383:OUT &FF53,PEEK(&4000+I):NEXT
```

Not done yet: saving pseudo ROMs to flash (needs the bus core to run fully from RAM while flash is
erased), and a menu ROM.

## V9990 (GFX9000 compatible)

The V9990 is **one shared class**, `firmware/src/v9990_core.{h,cpp}`, moved out of the
CPCSyntaxError emulator. The emulator copy in `emulator/` now builds its GFX9000 from this file
(`UB_V9990_NS=cpcse`, with its field pictures), so every GFX9000 test in the emulator tests the
card's V9990. On the card it builds with `UB_V9990_PICTURE=0` (no full-frame picture) and
`UB_V9990_EXTERNAL_VRAM=1` (VRAM is the first 512 KB of PSRAM).

New in the core: `peekPort()` (what a read would return, with no side effect),
`renderLine()` (one line on demand, for DVI) and `putDotPlain()` (for the coprocessor).

How the card drives it (`v9990_port.cpp`):

- **Core 1** applies every port write, and the side effect of every port read, at the chip's
  current time. Then it stages all 16 read values in the bus read table with `peekPort()`,
  because the bus answers a read before core 1 hears of it.
- **Core 0** moves the chip's clock (raster, HI/VI interrupts) and draws its commands in short slices under a spin lock: LMMV,
  LMMM, CMMM, LMMC, CMMC and LMCM a word or a row at a time (`runEngine`), the rest by the dot. A tiny one (a letter, an icon's edge)
  is drawn by core 1 at once. Every command is faster than a real V9990's ("The V9990's speed", below).
- **Core 1 draws too** when core 0 is away for more than 20 us, at a coprocessor's command (`v9990_core1`). So SymbOS keeps its speed
  while the card renders something else.
- **/INT** follows the chip's interrupt level.
- **No /WAIT.** The card does not hold the Z80. Software must poll TR (P#5 bit 7) before it moves
  LMMC/LMCM/POINT data, as most GFX9000 software does. (READY is free on GPIO39 if needed.)

## Coprocessor (&FF40-&FF4F)

Ported from Ultraboost v7 (`coprocessor.cpp`). The opcodes and operand layouts are the same, so v7
code carries over. Changes:

- **Fixed:** v7 ran a command as soon as the opcode arrived. When the operand bytes were not
  there yet it dropped the command, and the operands then ran as opcodes. Now a command runs only
  when all its operands are in.
- **Fixed:** v7 read two-byte operands with `ring_pop() | ring_pop() << 8`, whose order C does
  not define.
- **Fixed:** v7's CPC plotting used the byte column as the CRTC character, and a CRTC character is
  two bytes, so every other byte went to the wrong place.
- **Drawing target:** the 2D and 3D commands (triangles flat/textured/Z, lines, fills, circles,
  blit, scroll, sprites) draw into the **V9990 image**. The colour is a raw V9990 dot value (a
  palette index or a BD8 byte in 8-bit modes, G5R5B5 in BD16). `SET_VIEWPORT` w = 0 means the
  whole image.
- **CPC canvas:** the CPC_* commands draw into a card ROM slot in CPC screen layout.
  `CMD_CPC_CANVAS (&0E) rom, width` picks the ROM (mapped if needed). The CPC then selects that
  ROM and copies it with LDIR from &C000 to &C000: the reads come from the ROM, and the writes go
  to the screen RAM under it. `CPC_SCROLL_HW` now sets the canvas's screen start (R12/R13), because
  the card cannot reach the CRTC.
- **New:** `MEM_WRITE (&80) addr(3) count(2) data` and `MEM_READ (&81) addr(3) count(2)`, for
  textures in card memory (8 MB; &000000-&07FFFF is the V9990's VRAM).
- **Result formats (new, `SET_FORMAT &0F fmt`):** the format applies to every value a command
  returns:
  - 0 RAW (the default after a reset): v7's layout, 8, 16 or 32 bits little endian, 16.16 as
    32 bits;
  - 1 INT: every value a BASIC integer, 2 bytes signed, 16.16 rounded as BASIC rounds;
  - 2 REAL: every value a 5-byte CPC real, BASIC's own format (10 = `00 00 00 20 84`).
  `MEM_READ` data stays bytes.
- **No wrap-around:** all arithmetic is done in 64 bits. A value that does not fit its field is
  clamped to the nearest end, and the command sets OVF (STATUS b2). v7 wrapped silently in
  FP_MUL, LERP, the vector and matrix sums, PERSPECTIVE and FP_ROUND/FLOOR/CEIL. MUL32 is now
  clamped with OVF (v7 returned the low 32 bits). FP_SQRT is exact to 1/65536 for every input.
- **STATUS b4 HIGH (new):** the command queue is over 7/8 full; a program sending many commands
  without waiting (`|GLIST`) waits for it to clear, since a command that does not fit is dropped
  (QFULL).
- **STATUS b6 DATA (new):** result bytes are waiting at &FF42. Version 2.8 (2.7: the maths engine and perspective-correct textures; 2.8: drawings off the screen and over the desktop, for SymbOS; 2.9: up to seven of those at once, as large as the whole desktop; 2.10: films; 2.11: pictures; 2.12: whose each window is, a scope that stays in its own).
- **Fixed (v7):** the CPC pixel packing. Measured with BASIC's own PLOT: in mode 0 the left
  dot's ink bits 0,1,2,3 are byte bits 7,3,5,1 and the right dot's 6,2,4,0; in mode 1 dot n has
  ink bit 0 in byte bit 7-n and ink bit 1 in bit 3-n. v7 had mode 0 mixed up and mode 1's two
  bits swapped, so inks came out wrong.
- **Not ported:** v7's bouncing-ball demo (its `&70` and `&71` are the films' now),
  `SET_VGA_MODE` (no VGA; accepted and ignored).
- **Queues:** core 1 collects commands into a 4 KB queue and core 0 runs them. Results come back
  through a 1 KB queue. STATUS shows BUSY until the queue is empty.

## Fonts, text, sprites, 3D models, fractals (coprocessor 2.5)

- **Fonts:** 8x8, 256 characters, the CPC's matrix layout (a row a byte, bit 7 = left).
  - Font 0 is **UB8**, drawn for this card (`firmware/fonts/ub8.txt`; `make_font.py` turns it
    into `src/font_ub8.c`), built into flash.
  - Fonts 1-7 live in card memory: `FONT_WRITE` (&90) sends glyphs, and the ROM's `|FONTGET`
    copies the CPC's own font.
  - `FONT_SAVE` (&91) keeps a font in the card's **flash store** (the last 1 MB of flash; the
    emulator keeps it in `ultraboost_flash.bin`); it is loaded again at power-on.
- **Text:** `GTEXT` (&92) on the V9990, `CTEXT` (&93) on the CPC canvas, sizes 1-8, a background
  colour or none, CHR$(13) for a new line. Bits 4-6 of the size byte put the characters closer: &21 is size 1, 6 dots
  apart (8 - 2), for a narrow font. COAST FLYER sends its own 5 x 7 font this way (`examples/ultraboost/tools/make_flightfont.py`).
- **Sprites:** up to 64 shapes of up to 64x64 dots (`SPR_DEF`, `SPR_ROW` from a string, `SPR_MAP`
  for what each hex digit stands for), drawn on the V9990 or the canvas. Each dot has a mask
  byte too (card memory &480000): "." is see-through and a digit is always drawn, whatever its
  colour. (The first version made the `SPR_DEF` key value see-through, 255 by default, so an
  all-white shape such as ASTRO's bullet was invisible.)
- **Moving objects:** 16 of them (`OBJ_SET`, `OBJ_DRAW`). Each keeps what it covers and puts it
  back when it moves, so they move over any background. `OBJ_HIT` tests two for overlap.
  `OBJ_VEL` (&9F) gives an object its own speed and a box to bounce in: each `OBJ_DRAW` moves
  it first, so a BASIC loop of nothing but `|GOBJS` animates them all. `OBJ_POS` (&A4) reads
  where one is.
- **3D wireframe models:** up to 16, each up to 64 vertices and 128 edges, kept in card memory
  (&4C0000). `MODEL_DEF` (&B0) sends one once; `MODEL_DRAW` (&B1) turns it (three angles),
  projects it (perspective, or flat), takes its last drawing away (drawn again in the
  background colour) and draws it, on the V9990 or the canvas, in one command. A spinning cube
  is one RSX call a frame. `MODEL_FACES` (&B2) makes a model solid (see "Solid 3D models").
- **Escape-time fractals:** `FRACTAL_SET` (&A6: type, then kr ki as 16.16) picks the Mandelbrot
  set (0), a Julia set of kr + ki i (1), the Burning Ship (2), the Tricorn (3) or the cubic
  Mandelbrot (4), and moves to that type's whole picture. `FRACTAL_DRAW` (&A2) draws it on the
  V9990 (256x212) or the canvas (mode 0/1/2), as a job a row at a time so the V9990's clock and
  DVI keep running. Single precision while the dots are wider than 1e-6 of the width, then
  double. `FRACTAL_ZOOM` (&A1) centres on a dot and zooms, `FRACTAL_VIEW` (&A7) sets the centre and
  width, `FRACTAL_RESET` (&A0) goes back to the type's whole picture, `FRACTAL_GET` (&A3) gives the
  view as exact CPC reals, `FRACTAL_PALETTE` (&AA) sets the colours (V9990 or canvas) and the
  inside's. The ROM: `|FRACTAL,type[,kr,ki]` (kr, ki in 256ths), then `|GMANDEL`, `|CMANDEL`,
  `|MZOOM`, `|MVIEW`, `|MRESET` as before. Inside the Mandelbrot set's main cardioid and its
  period-2 bulb a dot is known to be inside without iterating (most of the black). On the card
  (`fbench`): 0.31 us a dot and 0.057 us an iteration (0.081 for the Burning Ship and the cubic);
  the whole Mandelbrot set at 64 iterations 35 ms, at 256 48 ms.
- **Variable-length commands:** text, `FONT_WRITE`, `SPR_ROW`, `MODEL_DEF`, `MODEL_FACES`, `P_NAMES`, `P_TEXT` and `MEM_WRITE` say their length in
  their first bytes; the card collects exactly that many.

## Drawing on the V9990 without tearing

In B1 (256 wide, 8 bits a dot) the V9990's image is 2048 lines tall, so it holds two pages:
lines 0-255 and 256-511. `|GBUF,1` (`GFX_DBUF` &AC) turns the double buffer on:

- Moving objects (`|GOBJS`) and 3D models (`|GMODEL`) draw into the hidden page only. Each
  page keeps its own record of what each object hid and of each model's last drawing, so
  what is taken away is what that page holds.
- Everything else (boxes, lines, text, sprites put down, a Mandelbrot, `|GCLS`) goes into both
  pages, so a background or a score line is the same whichever page is shown. An object
  taken away (`|OBJ,n,-1`) is taken away from both.
- `|GFLIP` (`GFX_FLIP` &AB) shows the page just drawn and waits until it is on screen; the
  next frame goes into the other. A program calls it once a frame, after `|GOBJS` /
  `|GMODEL`, and it paces the program to the picture: 60 a second after `|GFX` (or
  `|GFX,60`), 50 after `|GFX,50`.
- `|GFLIP,0` flips without waiting, for a program something else paces (like `|CSHOW,1` on the
  CPC screen). The card still holds everything sent after it until the page is on screen, so
  nothing is drawn into a page being shown.

The flip changes only R#18 (SCAY's high bits), which the chip takes at the start of a field,
so a page never changes mid-picture. On the card the DVI output runs at its own 60 Hz, so it
takes SCAY at row 0 of each of its own frames instead. There the flip waits for both: a new
DVI frame (the page is on screen) and a new V9990 field (the 50 or 60 a second pace). At 50 Hz
the DVI output shows the middle 240 of the PAL field's 290 lines (the 212 drawn are all in it).

## 60 or 50 pictures a second

`|GFX` (and `|PMODE`, `|GCON`) leave R#7's PAL bit clear: NTSC, 262 lines a field, 60 fields a
second. The 240 lines shown (14 + 212 + 14) are exactly the card's 240-row DVI picture, so
nothing is cut off or squeezed. `|GFX,50` (`|PMODE,50`) sets it: PAL, 313 lines, 50 a second,
like the CPC, and the DVI output then shows the middle 240 of its 290. Double-buffered programs
run at the picture's rate.

## The same 3D models on both screens at once

A model keeps three last drawings: one for each V9990 page and one for the canvas. So
`|GMODEL` and `|CMODEL` on the same model each take away only their own screen's old drawing.
`|BMODEL,id,ax,ay,az,x,y,size,colour,ink` draws it on both with one command (`MODEL_DRAW`
target 4-6): on the V9990 at x,y in colour, and on the canvas in the screen mode now, in ink,
at the same place on the CPC's screen. That is x moved by the mode's dot width about the middle
(mode 1: x + 32) and y - 6. DUAL and DUALMC spin three shapes on both screens, each
double buffered. A frame:

1. every shape drawn on both (`|BMODEL`; MC: one `MODEL_DRAW`, target 5, a shape);
2. `|CSHOW,1` (MC: `show_copy`): the canvas bytes changed go into the CPC's hidden screen;
3. `|GFLIP,0` (MC: `gflipq`): the V9990's flip, queued without waiting;
4. the CPC's screens swapped in the flyback (MC: `show_flip`; `|CSHOW,1` does it itself).

The CPC screen sets the pace, 25 frames a second in machine code: copying the changed bytes
takes more than one 20 ms frame. That is the same as CUBEMC on the CPC screen alone, so drawing
on the V9990 as well costs nothing.

Double buffered: CUBE, CUBEMC, SPRITES, BLOBS, ASTRO, ASTROMC, DODGE, DODGEMC, BRICKS,
BRICKSMC. SNAKE and DISCS only add to the picture, so they cannot tear and stay single.

## Solid 3D models

`|MFACES,id,nf,@f%(0)[,shade]` (`MODEL_FACES` &B2) gives a model faces: 6 integers each, the
vertices a, b, c, d (d = -1 for a triangle; up to 64 faces, each flat and convex), its V9990
colour and its CPC ink. A model with faces is drawn solid by `|GMODEL`, `|CMODEL` and
`|BMODEL`:

- The vertices go **clockwise on screen, seen from outside**. A face whose projected corners
  go the other way faces away and is left out (back-face culling). For a convex shape that is
  all the hidden-surface work needed; the rest are filled farthest first anyway.
- Faces are filled as convex polygons, edges included, so two faces that share an edge both
  draw it and no gap shows between them.
- `shade` 1 lights the V9990's faces by their angle (light from the front, up and to the left):
  each BD8 colour's G, R, B scaled 0.3-1. The canvas keeps each face's ink.
- Taking a drawing away fills the faces it showed in the background colour.
- `|MFACES,id,0,@f%(0)` makes it a wireframe again; `|MDEF` does too.

SOLID and SOLIDMC: a cube, a pyramid and an octahedron, solid and lit, on both screens at once
(16 and 25 frames a second).

## The bouncing ball

BOING and BOINGMC bounce a red and white checkered ball in a room with a grid on its walls and
floor. The ball spins on an axis tilted 34 degrees and turns back at the walls. It runs on
the V9990 (key 1) or the CPC screen in mode 1 (key 2).

The ball is a real 3D model, rendered fresh each frame:

1. **The model:** a solid sphere of 50 vertices and 60 faces (12 round, 5 bands), red and white
   by (round + band) odd or even, defined once with `|MDEF` and `|MFACES`.
2. **Drawn out of sight:** `|GVIEW,0,0,256,1024` opens the viewport below the 212 lines shown.
   Each frame `|GMODEL` draws the ball turned at lines 600-663 (with `|GBUF`, each page has its
   own place, 256 lines lower for page 1). The place is cleared to 0 first.
3. **Taken as a shape:** `|SGRAB,1,0,600,64,64` copies it into shape 1; 0 is see-through.
4. **Moved over the room:** moving objects 0 (the shadow, a disc taken the same way) and 1 (the
   ball) put back what they cover, so the grid is never redrawn.

On the CPC screen the V9990 (its display off) is only where the ball is drawn: its faces'
"colours" are the CPC inks, so the shape it gives is drawn on the canvas as it is.

| | Frames a second |
|---|---|
| BOING.BAS: V9990 / CPC screen | 21 / 16 |
| BOINGMC: V9990 / CPC screen | 50 / 50 |

The bounce is on the AY. The floor's thump falls in pitch as it dies away (BASIC `ENV 1` /
`ENT 1`; machine code `SOUND AMPL ENVELOPE` / `SOUND TONE ENVELOPE`), and a wall is a shorter
tap on another channel. Each sound flushes its channel (status +128) so a new bounce cuts the
last, and the program never waits for the sound queue.

## DARK BASE (a first-person shooter on the 3D world)

`DARKBASE` (machine code, `examples/ultraboost/asm/darkbase.asm`) is a first-person shooter in 3D on the V9990: a base on a
dead moon, overrun. It has its own disc now, **`examples/ultraboost/darkbase.dsk`** (`RUN"DARKBASE"`). An original game:
its own maps, enemies, art and sounds. It replaced RACERMC (ULTRA RACER; its sources are in `retired/racermc/`).

- Cursor keys or joystick: walk and turn. **Z, X:** step sideways. **SPACE or fire:** shoot.
- **1 to 4:** a gun you have. The joystick's second button takes the next one.
- **S:** the sound, on the OPL4 or on the CPC's own chip. **Q:** back to the title. **M:** leave.

**The levels** are E1 THE OUTPOST, E2 THE REACTOR, E3 THE HIVE and E4 THE SURFACE. The first three have a red key, a red door
and an exit. They have stairs, ledges, pits, crates, pillars, a floor that burns, and barrels that explode (one can set off
the next). On the surface the Warden waits: 250 health, a fan of plasma balls, a claw, and he calls for help two times.
Kill him to see the end. When you die, the level starts again with what you had when you came in.

**The guns:** you start with the pistol. The others lie in the levels.

| Key | Gun | Damage | Ammo |
|---|---|---|---|
| 1 | pistol | 11 to 20 | bullets |
| 2 | shotgun | 64 to 85 near, less far away | shells |
| 3 | machine gun | 9 to 17, about 9 shots a second | bullets |
| 4 | blaster | 38 to 61 | cells |

**The cheats** (type them while you play):

| Cheat | Does |
|---|---|
| `IDKFA` | every gun, all the ammo, the key |
| `IDDQD` | nothing hurts you |
| `IDINF` | the ammo never runs out |
| `IDCLIP` | you walk through walls |
| `IDCLEV1` to `IDCLEV4` | go to that level |
| `IDEND` | see the end |

### How it is made

- **The data.** `examples/ultraboost/tools/make_darkbase.py` has the levels as short lists of rooms, stairs, doors and things. It makes
  the faces, the textures and the art, and it checks each level: every thing can be reached on foot, and the key comes
  before the red door. `DBART1.BIN` to `DBART5.BIN` send all of it, packed, and the card unpacks it (`INFLATE`).
  `examples/ultraboost/tools/gen/darkbase_maps.png` and `darkbase_art.png` show the result.
- **A level's start.** The card's store gives the textures (`TEX_DEF`, `TEX_MIP`) and the world, 1000 to 1500 faces with
  their own light (`W_VERTS`, `W_FACES`, `W_GRID`). The Z80 keeps the map: a code and a floor's height for each of the 32 x 32
  cells of 2.5 m.
- **Each frame.** `W_CAMERA`, `ZBUF_CLEAR`, the stars and the planet on the surface (`W_SKYTEX`), the faces in view
  (`W_DRAWV`), the enemies (`ACT_DRAW`), the things (`LIST_RUN`), plasma and blood (`W_PARTS`), explosions (`PS_DRAW`), the red
  tint (`W_TINT`), the gun (`SPR_PUT`), the status bar, `GFX_FLIP`.
- **The Z80's part.** It moves the player along walls and up and down stairs, and it runs the doors, the shots, the balls,
  the sounds and the map on the CPC's screen. It also decides what each enemy does. The card moves the enemies on its copy
  of the map (`MAP_FLOW`, `MAP_DIRS`, `ACT_GET`).
- **The sound** (`examples/ultraboost/asm/darkbase_sound.inc`) plays on the card's OPL4: FM, and samples that
  `examples/ultraboost/tools/make_dbsound.py` calculates (nothing recorded). `DBSND.BIN` sends them once. Each sound has a side and a loudness
  from its place. With no OPL4 the game uses the CPC's chip by itself.
- **The rate** is 20 to 39 frames a second in the emulator at the card's pace; the hive (E3) is the slowest.
  Two changes gave about half as much again: the things that stand still are a list on the card, sent again only when one
  is taken, and the Z80 does not ask the card about an enemy that sleeps or is dead.

Tried in the emulator only: each level, each cheat, the Warden, the end, and random play for three minutes, two times on each level.
Not yet tried on the real card.

### The 3D engine for other games

These three files know no game. A race, a shooter or a flight simulator can use them:

| File | What it gives |
|---|---|
| `examples/ultraboost/tools/ubworld.py` | On the PC. `World`: `quad` (any face), `terrain` (ground from a grid of heights), `sectors` (rooms with floors, ceilings, stairs, ledges), `stream` (the commands that build it). `Store`: puts textures, worlds and maps in packed files |
| `examples/ultraboost/asm/ubstore.asm` | A program that sends one packed file; the card unpacks it to &140000 and up |
| `examples/ultraboost/asm/ubworld.inc` | For the game, after `ub.inc`: `ub_world` (a world), `ub_tex` (a texture), `ub_shape` (a sprite), `ub_get` and `ub_copy` (data), `ub_floor` (a floor's height in a map of cells), and the numbers of the 3D commands |

A test with none of DARK BASE's code flew over a `terrain` of 1174 faces, with pitch and roll, at about 30 frames a second in
the emulator (`W_DRAW` of the whole world).

What to know:

- `W_DRAWV` needs a map (`MAP_DEF`, then `W_GRID`) and is for rooms. For open ground use `W_DRAW`.
- `W_GRID` works in the memory of list 0. Keep your own lists in 1 to 15.
- The card gives no answers while it runs a command: wait for STATUS b0 (`idle`), then read all of them.
- With two pages, `GFX_CLS` clears both of them, also the one on the screen: the picture flickers. Clear the hidden page
  with `GFX_FILL` and `DRAW_MODE` 3.

## COAST FLYER (a flight simulator on a streamed world)

`COAST` (machine code, `examples/ultraboost/asm/flight.asm`) is a flight simulator in 3D on the V9990. Its world is real
land: the coast of New South Wales from Port Macquarie to Sydney, and inland to Richmond RAAF, about 245 x 335 km. The land is
14 MB, so it cannot be on a disc. An **M4 Board** reads it from its memory card while you fly.

**To start it**

1. Copy the folder `examples/ultraboost/disk_flight` to the M4's memory card. It holds `COAST.BAS`, `COAST.BIN`, `CHART.SCR` and `LAND.WLD`.
2. Go to that folder on the CPC (`|CD,"disk_flight"`).
3. `RUN"COAST"`.

In CPCSyntaxError, set the M4 Board's folder, or start it with `--m4 examples/ultraboost/disk_flight --ultraboost`.

**The menu**: three aircraft (a light tourer, a four-propeller transport, a jet trainer), 16 airfields to go from and to, and
three starts: on the runway, 5 km from the runway you land on, or in the air.

| Key | Does |
|---|---|
| arrows or joystick | the stick: down (back) lifts the nose |
| `Q` `A` | more and less power |
| `F` `G` `B` | flaps, gear, brakes |
| `V` | the view: behind the aircraft, round it, from the seat |
| `O` | the autopilot: it flies to the place and gives the aircraft back to you 8 km from it |
| `T` | time x 1, x 2, x 4, x 8 |
| `N` | the next place to go to |
| `P` `S` `ESC` | pause, sound (OPL4, the CPC's own chip, off), the menu |

**The instruments.** From outside, the world has all of the HDMI picture, and six dials are on the CPC's own screen beside a
chart of the coast. A box on the chart flashes where you are. From the seat, the HDMI picture is half world and half panel. The
words give the place you go to, the way there, how far it is, and `3° IS`: the height for a 3 degree slope to its runway.

**To land**: be at the `3° IS` height, flaps down, gear down. Lift the nose a little just before the ground, take off the power, then hold `B`.

**The other aircraft**: six of them fly near you, light ones, transports and jets, in other colours than yours. Each one waits
beside its runway until that is free, lines up, takes off, flies round the circuit or to another airfield, comes in on a 3 degree
slope, lands and taxies back. They wait while you use the runway or come in to it, and go around if you stand on it. When you are
within 9 km you read what they do (`MAGPIE 7: ON FINAL`), and `TRAFFIC AT 2 O'CLOCK, HIGH` tells you where to look for a near
one. The chart on the CPC's screen shows each as a dot, and with an OPL4 you hear the nearest. Do not hit one. Far ones are drawn
larger than they are, so that you can see them. All of it is on the CPC (`flight_traffic.inc`): one thinks each picture, all move.

### How it is made

- **The data** is open: heights from the Mapzen / Tilezen terrain tiles (SRTM and others), kinds of land from
  **ESA WorldCover 2021** (CC BY 4.0), and runways, taxiways, roads and buildings from **(c) OpenStreetMap contributors** (ODbL).
  `examples/ultraboost/tools/geo_fetch.txt` says where each part is from. It is not for navigation.
- **The ground** has no flat triangles and no squares: its colours blend. The picture has 32768 colours (BD16). For each ring
  round the eye the card makes a colour map of 64 x 64 dots from the kinds of land, mixed with a smooth curve, with the light on the
  slopes, grain, and roofs and streets in towns. It draws the map blended between its dots. Fine detail near the eye bends the edges,
  so a shore is ragged. Each ring's edge blends into the next ring, and far land goes into the haze. There are six levels: the finest
  has a height each 128 m, and the card makes two finer levels for near the eye.
- **The scenery** is 3229 buildings with their real places and heights, the airfields with their own runway numbers, the
  Harbour Bridge, the Opera House, Sydney Tower and other marks: 518 blocks. Eight facades give the buildings different colours.
- **The stream.** `examples/ultraboost/asm/ubland.inc` asks the card which tile or block it needs (`WT_NEED`, `WS_NEED`), reads it from
  the M4 (2K at most a picture) and sends it, packed. The card unpacks it. The file knows no game: another program can use it.
- **Each picture.** While the card draws, the Z80 works out the next movement and reads the land. The rate is about 20
  pictures a second.
- **Its speed on the card** (the game's own frames replayed there, 2026-12-25, the drawing alone): open country 60 ms a picture,
  Sydney 115 ms, of which the buildings are 55. The same frames in 256 colours with flat ground: 31 and 86 ms. With the
  CPC's own work the game makes about 12 pictures a second in open country and 8 over Sydney; the emulator charges the same.
- **The aircraft, its liveries and its names** are original.

Tried in the emulator only: take-off and landing, the three aircraft, the views, the autopilot, crashes. Not yet tried on the real card.

### A world too large for the card (`WT_*`, `WS_*`)

The eye is in 1/256 units with 32 bits, so a world can be thousands of km across. `W_MODEL` and the other 3D commands work near any place after `W_ORIGIN`.

| Command | Operands | Does |
|---|---|---|
| `WT_DEF` &88 | levels detail(1 each) cell(2) n(1) w h(2 each) | A ground in tiles of 32 x 32 cells. `levels` in the tiles (7 at most), `detail` more made by the card (8 at most with those), a cell of `cell` units, heights x 2^-n, w x h tiles of the finest level |
| `WT_TILE` &89 | level(1; b7: all 0, no data) tx ty(2 each) address(3) | A tile that is in card memory: 32 x 32 heights (2 each), then 128 x 128 kinds of land (4 bits each), 10240 bytes |
| `WT_EYE` &8A | x y z(4 each, x 256), then as `W_CAMERA` from its yaw on | The camera |
| `WT_DRAW` &8B | flags(1) | The ground. b0: blended, from colour maps (in BD16; at 8 bits a dot it is flat shaded). b1: its colour worked out once for two dots (about 5 ms a picture less) |
| `WT_NEED` &8C | - | -> level(1, 255 none) tx ty(2 each): the tile to bring next |
| `WT_HEIGHT` &8D | x y(4 each, x 256) | -> the ground's height(4, x 16) and kind(1) |
| `WT_PALETTE` &97 | address(3) | 16 kinds x 8 lights x 4 grains, a colour each (512 bytes); then for the blended ground 16 kinds x red green blue grain (64 bytes; grain b7: built on) |
| `WS_DEF` &8E | address(3) n(2) | The table of scenery blocks, 16 bytes each: x y(4 each) z radius range/4(2 each) form(2: b0-3 a unit is 1/2^n, b4 behind the other blocks) |
| `WS_NEED` &8F | - | -> the block to bring next (2, 65535 none) |
| `WS_PUT` &94 | block(2) address(3) | A block that is in card memory: vertices, faces(2 each), then them as `W_VERTS` and `W_FACES` |
| `WS_DRAW` &95 | - | The blocks in range |
| `WS_HIT` &96 | dx dy dz(2 each, x 16) | -> 1: a face is between the eye and there |
| `W_ORIGIN` &E0 | x y z(4 each, x 256) n(1) | Until the next `WT_EYE`, places in the 3D commands are from there, in 1/2^n units |

The tiles use card memory &140000 and up, 160K a level, and the ground's colours use 4K at &258000, the blended ground's maps 64K at &2E0000. &260000-&27FFFF is free for the program (COAST FLYER keeps its table of blocks there). `examples/ultraboost/tools/make_flightland.py` (`write`) has the file's format.

## The 3D world (coprocessor commands &D5-&DA)

A real 3D scene kept on the card: up to 8192 vertices and 4096 faces in card memory, sent once,
then drawn each frame through a camera by one command. The CPC sends only the camera, the moving
models and the text, so a machine code game runs its own logic at full speed while the card
draws. SPEEDWAY (below) uses it.

| Command | Operands | Does |
|---|---|---|
| `W_VERTS` &D5 | first(2) n, then n vertices x y z (2 each, signed) | The world's vertices (16-bit units, z up) |
| `W_FACES` &D6 | first(2) n, then n faces of 15 bytes: a b c d (2 each; d 65535 a triangle, a 65535 none) colour slot flags u0 v0 u1 v1 | The faces, anticlockwise seen from the front. Slot 255: a plain BD8 colour; else a texture, a at u0,v0, b u1,v0, c u1,v1, d u0,v1 in texels (they repeat). Flags: b0 lit by the sun, b1 hazed with distance, b2 both sides |
| `W_CAMERA` &D7 | x y z, yaw pitch roll (65536 a turn; yaw 0 looks along +x), focal, near, fog0, fog1 (2 each), haze (1) | The camera, centred in the viewport; things fade into the haze colour from fog0 to fog1 units away (faces wholly past fog1 are left out) |
| `W_DRAW` &D8 | first(2) count(2) | Those faces drawn: turned into the camera's view, clipped at the near plane, back faces left out, lit, hazed, perspective-correct textures, into the page being drawn, through the Z-buffer |
| `W_SKY` &D9 | ns ng sstep gstep, then ns sky colours (the horizon up) and ng ground colours (down) | The whole picture graded by the height of each dot's view above or below the horizon, with the camera's pitch and roll: a sky and a ground for the far distance |
| `W_MODEL` &DA | id x y z (2 each) yaw pitch roll (1 each, 256 a turn) scale(2: units x 256 a model unit) flags | A solid model (`MODEL_DEF` / `MODEL_FACES` / `MODEL_UV`, x forward, y left, z up, its faces anticlockwise from outside) put into the same world, lit and through the same Z-buffer |
| `W_PATH` &DB | path (0-3) first(2) n, then n points of 10 bytes: x y z heading (2 each) roll (1: + the right side up) pad | A closed path of up to 1024 points: a race track, a rail shooter's ride, a flight, a patrol |
| `W_PMODEL` &DC | id path s(2: 65536 a lap) d up (2 each) yaw pitch roll (1 each, added to the path's) scale(2) flags (b3: not below z 0) | A model put on a path: s along it, d across along its banked right, up along its banked up, turned and banked with it. The CPC sends three numbers a model; the card interpolates |
| `W_PCAMERA` &DD | path s(2) d up back (2 each) yaw pitch (2 each) rollmul(1) focal near fog0 fog1 (2 each) haze | The camera on a path (back: behind along it; rollmul x /255 of its banking) |
| `W_SPRITE` &DE | slot x y z half-size (2 each) key flags | A billboard: a texture facing the camera, Z-tested, its key texels see-through (no Z written there); none drawn nearer than twice its size (the camera inside a puff of smoke) |
| `W_PSPRITE` &DF | slot path s(2) d up half-size (2 each) key flags | The same at a place on a path |
| `W_RAY` &F0 | ox oy oz dx dy dz maxd first count (2 each) ns, then ns spheres x y z r | A shot: the nearest hit of those faces and spheres (enemies) within maxd -> kind (0 none, 1 face, 2 sphere), number, distance, point (11 bytes) |
| `W_PROJECT` &F1 | n, then n points x y z | -> screen x, y and depth for each (-32768 behind): crosshairs, lock-on boxes, labels |
| `W_MODELS` &F2 | n, then n x (id x y z yaw pitch roll scale flags set) | Many models in one command; set 0-7 draws it in a `W_RECOLOUR` set |
| `W_RECOLOUR` &F3 | set n, then n pairs from to | A colour set: one model in many liveries or teams |
| `W_PARTS` &F4 | n, then n x (x y z colour size) | Particles: squares facing the camera, hazed, Z-tested |
| `W_LINES` &F5 | n, then n x (x1 y1 z1 x2 y2 z2 colour) | 3D lines, clipped at the near plane, Z-tested: lasers, tracers |

`emulator-tests/shooter_test.py` checks the rays (a wall, a sphere before it, the floor) and the
projections exactly, and draws the rest. The emulator charges them with the world's costs below
(a face, a run, a dot, a texel).

The depth for the Z-buffer and the textures is the units / 8 (so 1 unit = 1/8 m gives the
Z-buffer its finest steps near the eye and a metre's step at a kilometre). Under them is
`tri_persp`, the textured triangle `TRI_PERSP` and the models use; its Z-tested spans now take
the Z values a span at a time in SRAM (as the flat triangles do) and write the dots that pass
as runs, the same pictures as dot by dot (`scratch/t/ztest.py`, `txtest.py`).

Timing, measured on the card (the console's `wbench`: a 32 x 32 textured world seen four ways,
a flat model, the sky; 2026-12-07, 384 MHz): a face looked at 4.9 us (its corners turned, lit,
clipped, its triangles set up), a run of dots written 2.5 us, a Z-tested dot 0.071 us and 0.088
more for its texel, a sky sample 0.50 us. The emulator charges exactly these (within 4% of every
view, the sky within 6%).

| wbench (us) | before | after | |
|---|---|---|---|
| ZBUF_CLEAR | 226 | 4.4 | 51x |
| W_MODEL, the whole screen flat | 18,316 | 4,607 | 4.0x |
| W_MODEL, low view | 11,405 | 2,859 | 4.0x |
| W_DRAW, low view | 21,076 | 11,575 | 1.8x |
| W_DRAW, the far view (1024 small faces) | 11,390 | 6,949 | 1.6x |
| W_DRAW, middle | 33,733 | 21,323 | 1.6x |
| W_DRAW, the whole screen textured from above | 48,707 | 32,490 | 1.5x |
| W_SKY | 1,943-3,472 | 1,987-2,616 | 1.3x |

What made the difference, found with the card's own sampling profiler (`wprof`, below):

- **The Z-buffer cleared lazily.** `ZBUF_CLEAR` writes nothing: each row of the Z-buffer keeps the
  span drawn since the clear (`zv_l`/`zv_r`), the rest is 0xFFFF by definition. A span reads only
  the part already drawn (the first thing drawn on a row reads nothing) and widens the row's part
  as it writes, filling any gap with 0xFFFF, so the part stays one run. Anything else that reaches
  the Z-buffer's memory (`MEM_READ`, a dot drawn on its own, a new Z-buffer or viewport) has the
  rest filled in first (`zv_flush`). Before, the clear filled what the last frame drew by DMA, and
  the next commands waited for it.
- **The Z values stored by DMA.** A span's Z values go back to PSRAM by DMA from one half of the
  span buffer while the next span is worked out in the other.
- **The dot loop with nothing in memory but the dots.** `w_span` (back in SRAM) keeps the Z
  values, the texel run, the key and the counts in registers; a plain colour fills runs with no
  texel buffer; three divides of five a 16-dot step are gone.
- **The faces and vertices read in runs.** `W_DRAW` reads 16 faces at a time and a window of 256
  vertices in one run of words (a PSRAM byte on its own is a transfer of its own, about 180 ns),
  and turns each vertex into the camera's view once, not once a face. `W_MODEL`'s turned vertices
  are in SRAM, not PSRAM.
- **Triangles with no row skipped** before their texture and divides; a row's three divides one;
  no clipping copy when a face is wholly in front; short runs written a byte at a time.
- **The sky's band edges found by halving** (4 samples, not up to 16).

The SRAM these took came from the console's cells (6 KB, now in card memory at &640000: a cell is
touched a character at a time). The world's spans are exact every 16 dots and straight between.
Emulator-only debugging: `CPCSE_W_DBG=n` prints the camera, the first vertices and faces, the
textures, the models and each `W_DRAW`; `CPCSE_W_FLAT=1` draws every face plain.

## The 3D world, more (textures, floors, skies, the grid, things that move)

Added to the 3D world so a game needs less of its own code and less of the Z80's time. All
general commands (`firmware/src/copro_world2.inc`); equates in `examples/ultraboost/asm/ub.inc` (`C_...`).
`emulator-tests/world2_test.py` checks the grid's answers against the same sums in Python and
draws a scene with all of it.

**Textures**

| Command | Operands | Does |
|---|---|---|
| `TEX_MIP` &B6 | slot key | The slot's mipmaps made on the card from its texture now: halved each time down to 4 across, each 2 x 2's colours averaged (key texels left out; see-through where most are; key 255: none). A face, a plane's row or a billboard then takes the copy whose texels are about a dot apart on the screen: no shimmer far away. Make them again after the texture changes (`TEX_DEF` forgets them) |
| `TEX_ANIM` &B7 | slot n fps | The slot shows slots slot..slot+n-1 in turn, fps a second (water, screens, fire), wherever it is used |
| `TEX_SCROLL` &B9 | slot du dv (2 each, signed) | The slot's texels slide, du dv texels a second x 16 (conveyors, flowing water, clouds) |

**Drawing**

| Command | Operands | Does |
|---|---|---|
| `W_PLANE` &E3 | z(2) slot flags scale(2: units x 16 a texel) uo vo(2 each) x0 y0 x1 y1(2 each; x1 <= x0: no bounds) colour | A level floor or ceiling at height z, textured (or colour: slot 255), lit (b0), hazed (b1), through the Z-buffer. Each screen row meets the plane along a line, so a row is one span: cheaper than faces. Bounds cut it to a rectangle (rooms with floors of their own) |
| `W_SKYLAYER` &E4 | n slot flags turn hor vscale drift(2 each) par key | Sky layer n (0-7): the slot's texture wrapped round the eye (`turn` texels a full turn), the row at the horizon `hor`, `vscale` texels from the horizon to 45 degrees up; drifting (`drift` texels a second x 16), sliding `par` texels for each 256 units the camera moves to its right (parallax). Flags b0 on, b1 key texels see-through, b2 the top and bottom rows carried on past the texture, b3 blended between texels (BD16) |
| `W_SKYTEX` &E5 | - | The layers that are on, 0 first (mountains behind hills behind clouds), over the viewport, no Z: before the world |
| `W_SPRITEX` &E2 | slot x y z hw hh(2 each) u0 v0 u1 v1 key flags | A billboard from part of a texture (a sprite sheet: many frames in one slot), any width and height; u1 < u0 mirrors it |
| `W_OPTIONS` &E6 | flags | b0: the haze worked out along each span (a table picked every 16 dots by the depth) instead of once a face: long walls and floors darken smoothly. b1: in BD16, the colours in commands and textures are BD8 numbers, and the 3D world draws in BD16 (`gfx16_on` in `ub.inc` sets the mode) |
| `W_TINT` &E7 | colour amount | The viewport of the page being drawn towards the colour by amount/255 (a hit's red flash, fades) |
| `W_DECAL` &ED | x y z(2 each) nx ny nz(1 each, signed) hs(2) slot key | A square of the slot's texture stuck on a wall (normal n), a unit off it, key see-through: bullet holes, scorch marks. 32 kept (the oldest replaced) as the world's faces 4064-4095 on vertices 8064-8191 (`W_DRAWV` draws them; or `W_DRAW 4064,32`) |
| `DRAW_MODE` &AD | flags | b0: 2D drawing (text, boxes, sprites) into the page being drawn only, when double buffered (else into both, so a moving HUD smears); b1: 2D drawing not clipped to the 3D viewport (a status bar beside the 3D view) |

`W_FACES` flags gained b3 (the colour byte is the face's light level, 255 full: a dark corridor,
a lit room) and b4 (the colour byte is a see-through texel value: grilles, fences).

**The grid map** (up to 64 x 64 cells, kept in the card's SRAM)

| Command | Operands | Does |
|---|---|---|
| `MAP_DEF` &F6 | w h(1 each) cell ox oy(2 each) | A grid of w x h cells of `cell` units, cell 0,0's corner at ox oy (any units: DARK BASE's would be its 1/8-units). All cells 0; code 0 open, every other code solid and opaque |
| `MAP_WRITE` &F7 | first(2) n, then n codes | Cells first.. (row by row) |
| `MAP_KIND` &F8 | code kind | b0 solid (stops moving), b1 opaque (stops sight and rays): an open door, glass, a pit |
| `MAP_MOVE` &F9 | x y dx dy r(2 each) | -> x y (2 each) stopped(1: b0 x, b1 y): a square of half-size r moved, each axis on its own, sliding along walls, in steps of under half a cell |
| `MAP_SIGHT` &FA | x0 y0 x1 y1 | -> 1 when no opaque cell is between (an exact walk of the cells) |
| `MAP_RAY` &FB | x y angle(65536 a turn) maxd | -> distance(2, 65535 none) cx cy code side(1 each): the first opaque cell (hitscan, a wall's place for a decal) |
| `MAP_FLOW` &FC | x y | The steps from every open cell to that one, worked out on the card (a breadth-first search) |
| `MAP_DIRS` &FD | n, then n places x y | -> n angles (256 a turn; 255 none): for each, the way towards the next cell on the way (corners not cut). A whole level's enemies steered by one command |
| `MAP_GET` &FE | x y | -> cx cy code |

**Things that move by themselves**

| Command | Operands | Does |
|---|---|---|
| `ACT_SET` &CF | n slot nfr fps(1 each) x y z vx vy vz hs(2 each) flags key | Actor n (0-63): a billboard (frames slot..slot+nfr-1, fps a second), feet at x y z, moving at vx vy vz units a second; flags b0 on, b1 key see-through, b2 hazed, b3 slides on the grid map, b4 animated only while it moves |
| `ACT_VEL` &D0 | n vx vy vz | Its velocity |
| `ACT_DRAW` &D1 | - | Every actor moved by the time since the last `ACT_DRAW` (0.1 s at most), animated and drawn |
| `ACT_GET` &D2 | n | -> x y z (2 each) stopped(1) |
| `PS_EMIT` &D3 | x y z(2 each) n colour speed life grav size(1 each) | n particles thrown every way (more upwards) at about speed x 2 units a second, living life/50 s, falling grav x 4 units a second each second, bouncing off the floor |
| `PS_DRAW` &D4 | - | The particles (96) moved and drawn |
| `WG_DEF` &5D | g first n | Vertices first..first+n-1 (up to 680) a group (0-15), as they are now |
| `WG_GO` &5E | g dx dy dz speed | The group slides to that offset from where it was defined at `speed` units a second (doors, lifts, platforms), moved at each `W_DRAW`/`W_DRAWV` |
| `WG_GET` &5F | g | -> moving(1) dx dy dz (2 each) |

**Drawing less, sending less**

| Command | Operands | Does |
|---|---|---|
| `W_GRID` &EE | first count | Those faces filed by the map cell in front of each (its middle, a quarter cell along its normal) |
| `W_DRAWV` &EF | maxd | The cells seen from the eye (rays every 4 dots across the view, through the map, stopped by opaque cells or at maxd) and their neighbours: only their faces drawn, then the decals. A big level costs what the part in view costs |
| `LIST_BEGIN` &AF | id | The commands after it kept in list id (0-15, 8K each), not run |
| `LIST_END` &BA | - | The list kept |
| `LIST_RUN` &BB | id | Its commands run, as if sent again: a frame's fixed part sent once |
| `LIST_POKE` &BC | id offset(2) n, then n bytes | Bytes of the list changed (the camera's place, a sprite's frame) |

**Queries and the frame.** A command's answer comes when the card gets to it, after everything
queued before it: a game that asks at the start of a frame waits for the last frame's drawing.
Send the questions (`MAP_MOVE`, `MAP_DIRS`, `ACT_GET`...) after the frame's drawing and read the
answers at the start of the next: the Z80 and the card stay busy at the same time, the answers a
frame old.

**The SRAM.** The maths engine's interpreter (`vmath_run`, 26K) now runs from flash, which made room
for the grid map (4K), its flow (4K), the haze tables (2K), the actors and particles (6K) and the
mipmap cache (64 x 64 textures' copies; a bigger slot's are read from card memory). The heap keeps
7K. Card memory: mipmaps &560000 (8K a slot), vertex groups &5B0000, the face index &5D0000, lists
&5E0000.

## 32768 colours on HDMI (BD16)

`|GFX,16` puts the V9990 in B1 at two bytes a dot (BD16: G5 R5 B5, 256 x 212): a real V9990's
32768-colour mode. Before, the card's HDMI output turned every V9990 dot into RGB332 (256
colours); now a picture of 320 dots or fewer in BD16 (or YJK / YUV) is drawn at 16 bits a dot
(RGB565): the frame buffer's 153,600 bytes then hold 320 x 240 x 2 instead of 640 x 240 x 1, the
HSTX encoder takes RGB565 two dots a word, and each dot is sent twice across as the scan-out
copies a row (`dvi.c`; the V9990's side: `renderLine565`, `v9990_render_row16`). The switch
happens at the start of a picture, as the CPC screen's does. BD8 and the palette modes stay at 8
bits (RGB332 shows BD8 exactly) and cost what they did. On the card: the scan-out interrupt
0.42 us a line (1.2 % of core 0); a whole picture drawn about 24 us a line. Colours in BD16 are
16-bit numbers (`|GCLS,&7FFF` white, `&7C00` green, `&03E0` red, `&001F` blue); the coprocessor's
dots and lines draw in it. The 3D world draws in it after `W_OPTIONS` b1 (COAST FLYER does this): textures and
colours stay BD8 numbers, light and haze are smooth, with a light dither.

**`|GFX` in 256 or 32768 colours.** Setting 8 (`|CFG,8,1`, or "Colours" in SETUP; `|CFGSAVE` keeps it) makes plain `|GFX` start in BD16.
The resolution is the same, 256 x 212. Programs need no change: their colour numbers stay 0-255, and the card turns them into BD16
(and back, when a program reads a dot). The 3D games get smooth light and haze. It is slower, because a dot is two bytes and one of
the two pages is in slow memory. The image has 1024 lines then, not 2048. A program that writes V9990 memory itself, not through the card's
commands, needs the setting off. The setting is off from the factory. `|GFX,16` is still the mode with 16-bit colour numbers.

## The raytracer (RAYTRACE: drawn as it is traced, timed)

`RAYTRACE` (BASIC) has the card trace Paul Heckbert's "business card raytracer", as FTB made it
readable and coloured it (`raytracer.h` of WacKEDmaN's STM32-LCD-demo-mandelbrot-raytrace): four
spheres (two mirrors, a green and a cyan one) over a red and white chequered floor under a purple
sky, one light with soft shadows, Lambert and specular light, reflections three deep, 1, 4 or 8
rays a dot (jittered: antialiased), or a 4 x 4 preview. The card runs it as a job, a band of rows
at a time (`firmware/src/copro_rt.inc`): the picture grows on the V9990 while the CPC shows the
rows done and the time, which the card measures with its own clock. Each dot is dithered (4 x 4,
ordered) into the V9990's 256 colours, or (`RAYTRACE` does this: `|GFX,16`) written as one of
BD16's 32768 with a light dither at the 5-bit level: smooth shading, and the antialiasing and
soft shadows of 4 and 8 rays a dot show (at 256 colours the dither hid them). It can draw on the CPC's own screen instead (mode 0, its 16
inks set for the scene) or on both at once: `RAYTRACE` asks which. The CPC's picture is a canvas
(a card ROM, `|CANVAS`); `|CSHOW` would wait for the job, so the program copies it to the screen
itself as it goes (select the ROM, `LDIR` &C000 to &C000: reading a ROM the card serves goes on
while the card traces).

| Command | Operands | Does |
|---|---|---|
| `RT_SPHERE` &19 | i x y z r(2 each, units x 256) material | Sphere i (0-15); r 0: none |
| `RT_MATERIAL` &1A | i r g b reflect (0-255 each) | Material i (0-7) |
| `RT_CAMERA` &1B | x y z tx ty tz (x 256) fov(x 1000) | Where it looks from and at |
| `RT_LIGHT` &1C | x y z (x 256) soft ambient | The light (soft: the shadows' spread x 256; ambient x 255) |
| `RT_DEFAULT` &1D | - | The business card scene (as at a reset) |
| `RT_DRAW` &1E | x y w h(2 each; w 0: the viewport) rays step | The job started (step 1-8: blocks, a preview) |
| `RT_STATUS` &1F | - | -> rows done (2; 65535 finished), the time in us (4). Answered between bands while the job runs (BUSY stays on: wait for DATA, not for BUSY) |
| `RT_STOP` &17 | - | The job stopped |
| `RT_TARGET` &29 | t | Where it draws: 0 the V9990, 1-3 the CPC canvas in mode 0-2 (its own dots: 160, 320 or 640 across, wide or narrow), 4-6 both (traced once at the V9990's size; each canvas dot the colour nearest it) |
| `RT_PALETTE` &2A | mode, then 16 inks | The canvas's inks for that mode (the firmware's colour numbers 0-26; mode 1 uses 4, mode 2 two): each canvas dot is the nearest of them after a 4 x 4 ordered dither. Mode 0's start as 16 picked for the scene (purples, reds, greys, greens, cyans) |
| `RT_SCENE` &49 | address(3) length(2) clock(2, x 256) -> error, line(2), place(2), objects, lights, n, its words | A scene as text in card memory, drawn by `RT_DRAW` until `RT_DEFAULT` |
| `RT_VIEW` &4A | dot's shape(2, x 256) yaw pitch(2 each, degrees) zoom(2, x 256) bounces | That scene from somewhere else, without reading it again |
| `RT_PART` &4B | w h ox oy(2 each) | The next `RT_DRAW` is the part at ox, oy of a w x h picture, of any size |
| `RT_PICK` &4C | V dx dy plane(2 each) -> object, x y z on it, x y z on the plane (2 each) | What is under a dot of view V |
| `RT_WIRE` &4D | V flags picked, 3 colours(2 each) | The scene's edges in view V: a plan, or a cage round the picked object |

**A scene as text** is a part of POV-Ray's language, read by the card's own code (`copro_scene.inc`; its head lists all
of it): camera, lights with soft shadows, sky and fog; spheres, boxes, planes, cylinders, cones, tori, discs and
triangles, turned and moved; checker, gradient, marble, wood and bozo; reflection, glass, bumps; `#declare`, `#if`,
`#while`, `#for` and `clock`. 32 objects, 4 lights. `examples/ultraboost/symbos/scenes` has five. On the card, 248 x 124 dots at one ray
take 0.3 s (balls) to 1.2 s (water), at four-dot blocks 35 to 90 ms. `V` is view(1: 0 the camera's, 1 from above, 2 in
front, 3 the right) x y w h, the middle (2 each) and dots a unit(2, x 16); places are in hundredths.

On the card (384 MHz, the console's `rt`): **0.24 s** at one ray a dot (256 x 212, 556,000 sphere
tests), **1.82 s** at eight (antialiased). The STM32 the scene came from took 30 s for 320 x 240 at
128 MHz. The emulator charges the card's time (0.405 us a sphere test, 0.238 a dot written).

## SPEEDWAY 500 (the 3D world in a game)

`SPEEDWAY` (machine code, `examples/ultraboost/asm/speedway.asm`) is an open-wheel race of eight cars round
the Indianapolis Motor Speedway's oval, in 3D on the V9990. The track is the real one: its
centreline from OpenStreetMap ((c) OpenStreetMap contributors, ODbL; `examples/ultraboost/tools/indy_oval.json`,
4055 m a lap against the official 4023), resampled by `examples/ultraboost/tools/make_speedway.py` to 256 points
from the start/finish line (2 x 1 km straights, two short chutes, four turns of about 256 m
radius banked 9.2 degrees). Everything else is made by the Z80 at the start:

A full race since 2026-12-08: **1-5** at the title choose 5, 10, 50, 100 or 200 laps, and the
longer the race the faster the rivals (their top speed up by 0, 8, 16, 22 or 28). A catch-up
works both ways: a rival over 1/16 of a lap behind the player gets up to 40 more top speed, one
that far ahead up to 28 less, and the player up to 30 more while that far behind the leader
(nothing taken away for leading: a good drive still wins). The CPC's screen shows the order, the
race's time (H:MM:SS.T: the clock is 24 bits now, 200 laps take over two hours), the best lap and
the last ten laps (the newest in red), all drawn straight into the screen a line a frame. At the
end: YOU WIN! (flashing) or the place, the race's time and the best lap, the order turning to the
result as the others finish (finished cars keep their places), until SPACE.

### Its own disc: three tracks, pit stops, the logo (2026-12-08)

SPEEDWAY has left `ultraboost.dsk` for its own disc, **`examples/ultraboost/speedway.dsk`** (`RUN"SPEEDWAY"`),
built by `examples/ultraboost/make_disk.py` beside the test disc:

| File | What |
|------|------|
| `SPEEDWAY.BAS` | the menu (`examples/ultraboost/disk_speedway/`): sends the logo, then 1, 2 or 3 picks the track; the game's M comes back to it |
| `SWART.BIN` | the title's logo (`examples/ultraboost/asm/swart.asm` sends `swart_stream.bin`, made by `examples/ultraboost/tools/make_swlogo.py`) |
| `SWSND.BIN` | the sampled sounds (`examples/ultraboost/asm/swsnd.asm` sends `swsnd_data.bin`, made by `examples/ultraboost/tools/make_swsound.py`) |
| `SWINDY.BIN` | Indianapolis, IndyCars (`swindy.asm`: `TRACK equ 0`, then `include "speedway.asm"`) |
| `SWDAYT.BIN` | Daytona, NASCAR stock cars (`swdayt.asm`: TRACK 1) |
| `SWBATH.BIN` | Bathurst, V8 Supercars (`swbath.asm`: TRACK 2) |

- **The logo**: "SPEEDWAY" over "500" (the game's name, on every track) in its own lettering
  (`make_swlogo.py`: each letter a few thick strokes on a 4 x 6 grid with cut corners, leaned like
  a racing number), filled with a gradient (yellow to red; the number white to blue), a black
  outline, a thin white rim and a drop shadow. 256 x 96, sent as sprite shapes 20-27 (64 x 48
  each) and drawn over the attract mode with `SPR_PUT`. `SWART.BIN` also sends Bathurst's two
  trees (a gum and a pine: texture slots 12 and 13).
- **The banking** on both ovals is eased in and out over 150-250 m (three passes of a 17-point
  average). It changed over three points before, which made hills and valleys at each turn's entry
  and exit (worst at Daytona, where the tri-oval's radius flickers about the limits).
- **Daytona** (`examples/ultraboost/tools/daytona_oval.json`: OpenStreetMap, 4006 m, turned so its tri-oval faces
  west like Indianapolis): the turns banked 31 degrees (9.6 m up across the road), the tri-oval
  18, the stands along the front stretch, a tower by the line. Stock cars (a loft: bumper, hood,
  windscreen, roof, rear window, boot and a spoiler: 36 vertices, 25 faces), 195 mph at the most,
  about 190 through the turns on the line.
- **Bathurst** (`examples/ultraboost/tools/bathurst.json`: Mount Panorama from the OpenStreetMap circuit relation,
  6175 m; its heights from SRTM 30 m through OpenTopoData: 177 m from Murray's Corner to the top
  of the mountain, 19 % at the steepest after smoothing). A road course: turns both ways and
  up and down, so its build adds a height for each point (`trk_z`: the mesh, the card's path and
  the scenery stand on it), a slope (`trk_pitch`: the cars and the camera tilt with it), its
  tightness as 2048 / the radius (down to 24 m: the ovals' scale stopped at 128) and, for the
  rivals, a speed for each point (`trk_vt`: their grip of 15.5 m/s/s, then braking at 11 for what
  comes, so they brake for the Chase and Murray's). Its lap is longer, so the units differ: 290
  km/h at the most, the HUD in km/h. V8 Supercars: a four-door sedan, lower than a stock car, a
  wing on the boot. 5, 10, 50, 100 or 161 laps (161: the 1000 km).
  Its 256 points are not evenly spaced: 4.5 m apart in the hairpins up to 37 m on the straights
  (the closer the tighter the bend, and closer along the pit straight for its boxes). Evenly, 24 m
  apart, a hairpin had three or four points and looked like a stop sign. A car moves on by its
  speed x the lap units a metre at its point (`trk_step`: 32 the average), and its length and the
  passing distances are scaled the same way (`gaps_at`), so speeds stay true. A lap on autopilot:
  2:14.6 from a standing start.
  Turns both ways: the push outwards when a car is too fast goes to the left in a right-hand
  turn (`trk_sgn`; at first it pushed every car right, into the wall, on the right-handers),
  the road's left edge is grass a metre over (`GRASS_D`), the rivals' line stays within 6 m of the
  middle and the passing move can't take it past the left kerb either (on the kerb, not the
  grass), and the turns have red and white kerbs (`trk_kerb`: b0 the left edge, b1 the right):
  on the inside through each turn (tightness 12 and up: the apex) and on the outside from the apex
  to 35 m past the turn's end (the exit). They are the mesh's own strips, a metre wide all round:
  Bathurst's cross-section has two more vertices (a metre in from each edge: 12 a point) and two
  more faces (10 a point), each the kerb (texture slot 11: red, then white) or the road's edge.
  The texture repeats along a kerb by its length (v1 = 64 x the point's length / 3 m), so the
  blocks are 1.5 m wherever the points are close or far apart. (Painted into the road's
  texture at first, they stretched with the faces from the edge to the groove, which follows the
  racing line: a different width at every point.)
  Inside the road: the kerb, a metre of dirt, 17 m of grass, then a 1.5 m fence; along the pit
  straight: the road, a pit wall (1.1 m, from 4 points into the lane to 4 before its end, so the
  way in and out stay open), the pit lane, its fence 55 m in, then grass (4 more vertices and 3
  more faces a point: 16 and 13). Cars are held by them (`far_lim`: the fence, the pit wall while
  racing, the lane's fence while in it). 260 trees (gums and pines, `SWART.BIN`'s textures) stand
  beyond the fences and the outside wall, clear of every part of the track: `make_speedway.py`
  places them and the game records them on the card as eight command lists (`LIST_BEGIN` ..
  `LIST_END`, a `W_SPRITEX` each, a list for each 32 points), and each frame runs only the four
  lists about the camera (`LIST_RUN`): a few bytes from the Z80.
- **Fuel and tyres**: a full tank lasts 32 laps, tyres about 26. Worn tyres hold less in the turns
  (the grip less (wear / 256)^2 / 1024: up to 63 of Indianapolis's 225; the rivals up to 20 mph
  slower), an empty tank leaves 50 mph (60 km/h). The HUD shows "F nn% T nn%" and warns.
- **The pits**: the straight through the line has a pit lane on the inside (the paved infield;
  `make_speedway.py` gives where it starts and how long, `PIT_IN` / `PIT_LEN`, and the boxes). P
  asks for a stop next time by (or drive in on the inside at its start): the car is taken down the
  lane at 60 mph (60 km/h at Bathurst), stops in its box (5 s for the tyres, then the fuel: up to
  3.4 s more), and is sent out at the lane's end. The rivals (and the autopilot) stop when the fuel
  is down to 2 or 3 laps with more to go, or the tyres nearly gone. A stop at Daytona costs about
  34 s against a racing lap.
- **The CPC's screen** is mode 2 now (80 columns, one ink): the order with each driver, laps,
  fuel, tyres, stops and what it is doing (PIT?, PITS, STOP, OUT, HOME, EMPTY), the player's
  fuel and tyres as bars with laps of fuel left, the pits' message, the race's time, the best lap
  and the last ten laps, and the map, scaled to fit each track (`MAP_M`). The dots are XORed
  (the player a ring, the rivals small blocks), so the empty map no longer has to be kept
  (5.6K back). The text goes straight into the screen (a byte a character row); the player's
  lines and the newest lap are inverted.
- **The rivals have names**: racing's legends, each track its own (Indianapolis: A.J. Foyt, Rick
  Mears, Al Unser, Mario Andretti, Helio Castroneves, Scott Dixon, Will Power; Daytona: Richard
  Petty, Dale Earnhardt, Jeff Gordon, Jimmie Johnson, Darrell Waltrip, Cale Yarborough, David
  Pearson; Bathurst: Peter Brock, Craig Lowndes, Jamie Whincup, Mark Skaife, Allan Moffat, Dick
  Johnson, Greg Murphy).
- **Memory**: the car models are now the last thing in each file and the textures are made over
  them once they are sent; Bathurst's file is 22.2K (to &969C; the textures made over its models end at &9796, under the &A600 limit).

Tested in the emulator: each track's title and a race on autopilot (`test_disk.py` runs all three
from `speedway.dsk`); a pit stop asked for with P (the lane, the box, out); a 10-lap Daytona race
with the tanks nearly empty (a test build: `FUEL_TEST`) where every car stopped once; 31 laps of
a 50-lap race at Daytona (the fuel and tyres going down, the last ten laps listed); Bathurst's
climb up Mountain Straight (the slope's sign checked against a build with it turned over).

### Its sound on the OPL4 (2026-12-24)

Before, the game had one engine and one noise, on the CPC's sound chip. Now it plays on the card's OPL4 (HDMI sound;
`examples/ultraboost/asm/speedway_sound.inc`). **S** changes to the CPC's own chip and back, for a CPC heard through its own
speaker. With no OPL4 the game uses the CPC's chip by itself.

- **All eight engines are FM** (18 channels: two for each car, left and right, and two for the low part of the engine of
  the car on screen). Each engine has its pitch from its own speed and gear (90 to 332 Hz; an IndyCar's twice that). A V8's
  first operator is at half its pitch: that gives the uneven beat.
- **Distance**: 4.5 dB less each time a car is twice as far away, silent at 250 m (Bathurst: about 390 m). The side comes
  from how far across the road the car is.
- **Passing**: the Doppler shift, from the speed between the two cars. It is about twice as deep as it really is, because
  the true shift between two cars that race is hard to hear. A stopped car hears the full effect.
- **The crashes are samples**: the hit (four layers), glass, a knock when two cars touch, the scrape along the wall and the
  tyres of a car that spins. Each comes from the place of the car that makes it. The tyres are also heard when the car
  slides or brakes hard. There are the wind, the grass, a pop when the throttle closes at speed, and the crowd by the line
  (louder at the finish). On the grid the engines rev, and the start's lights beep.
- **The samples** are calculated by `examples/ultraboost/tools/make_swsound.py` (nothing recorded, 25K). `SWSND.BIN` sends them to the
  OPL4's memory. `SPEEDWAY.BAS` loads it only when they are not there yet.
- **What it costs**: 3 to 5% of the frames (measured alone on the line: Indianapolis 595 frames against 617 before, Bathurst
  506 against 532). A car over 20 steps (15 dB) down is worked out every second frame, a car out of hearing not at all.
- **Memory**: Bathurst's build had 1.2K left. The cars, the smoke and the lap times now lie over the code that sets up
  the track, which runs once.

Tried in the emulator only: the wave files of a pass, a crash, each surface and a whole race on each track. Not yet
heard on the real card.

### Faster, and a gearbox (2026-12-08)

Measured first (a Bathurst race on autopilot: the Z80's PC sampled every 64 instructions,
`CPCSE_PC_LOG`, read by symbol; the card's time by command, `CPCSE_UB_COUNT`): 14.7 frames a
second, the card 51 ms a frame (W_DRAW 26, the trees 13), the Z80 busy all of it (the CPC's text
13 %, multiplies 14 %, the firmware and its interrupts 16 %, one-bit shift calls 3 %). Then:

- **The Z80**: the shifts fall through (4 us a bit, not a call); `mul16x8u` skips the multiplier's
  leading 0s; Bathurst's car lengths come from a table (`trk_clen`), not two multiplies for every
  car in each pair loop; the pair loops (knocks, passing) test a pair in about 18 us (the counter
  in B, the car's point in C); the CPC's text keeps what it last drew in text rows 3-14 (`scr_sh`)
  and draws only the characters that changed, and draws a character with its address worked out
  once (mode 2: &800 a row down); the AY is written straight through the PPI (`ay_reg`, about
  20 us), not through the firmware's `MC_SOUND_REGISTER`.
- **What the card is asked to draw**: `make_speedway.py` works out, for each 8 points, the
  other groups that can be seen looking along the track (within 1750 m and 80 degrees, or
  160 m any way: `trk_vis`), and the game sends a `W_DRAW` for each run of them and each kind of
  face (`draw_track`): the card looks at about half the faces (Bathurst's W_DRAW 26 ms to 20.6).
  The pit wall's face where there is no wall is sent empty.
- **The card** (generic, every program's): a face all off one side of the picture is passed over
  before its lighting, clipping and set-up; a `W_SPRITEX` behind the eye, past the haze or off the
  picture is passed over at once (the emulator's estimate charges such a one 2 us, not 95). And a
  bug fixed: the sky panoramas' runs (`fd_run8`) wrote straight into the V9990's bitmap without
  checking there was one (a null pointer when the V9990 was not in a bitmap mode: the emulator
  crashed, the card would have faulted); they now go a dot at a time then.
- **Memory**: HIMEM with the card fitted is &A50D (its ROM takes 362 bytes below &A67B), not the
  &A600 the games assumed: SPEEDWAY and DARK BASE now check against it. Bathurst's trees moved out
  of the game into `SWART.BIN`, which records the eight lists on the card with the logo.

Now about 20 frames a second at Indianapolis and Daytona and 18 at Bathurst (was 14.7), the
card about 36 ms of Bathurst's frame.

**The gearbox**: every car has one: six gears (NASCAR's stock cars four), each with its top
speed (a share of the top: 40, 54, 66, 78, 89, 100 %; the stock cars 52, 70, 86, 100) and its
pull (lower gears pull harder: an IndyCar from rest to 236 mph in about 8 s); too high a gear for
the speed hardly pulls, and over a gear's top the car only rolls (engine braking). Automatic for
the rivals and, unless you choose manual, for you: up at 97 % of the gear's top, down under
72 % of the one below's. **G** switches automatic / manual (on the title too), **Z** and **X**
change down and up in manual. The HUD shows the gear and the mode (`3A`, `3M`); the engine's note
follows the gear and the revs (60 + speed x 160 / the gear's top).

Its sky has panoramas since "The 3D world, more": puffs of cloud drifting across (a 128 x 32
texture the Z80 paints at the start: ellipses, white on top, grey-blue below, the rest
see-through) and a line of green hills on the horizon before them (two waves), each a
`W_SKYLAYER`, drawn by one `W_SKYTEX` between `W_SKY` and the track: about 2.4 ms of the card's frame.

- **The mesh** (2048 vertices, 1536 faces): from each point a cross-section of the infield's
  grass, the apron and warm-up lane, the track (banked in the turns: its outer edge 2.9 m up),
  the SAFER wall, the concourse behind it and grandstands 19 m high (open grass by turn 2 and
  the backstretch), the infield paved for the pits along the main straight, sent with
  `W_VERTS` / `W_FACES`. The Pagoda and the scoring pylon stand inside the pits.
- **Textures** (`MEM_WRITE` into the slots, `TEX_DEF`): the yard of bricks and the start line,
  the wall's panels, a crowd in every colour, a wheel, and three see-through billboards (light
  and dark smoke, a spark), asphalt with its white lines on the road and striped grass in the
  infield. The apron and the pits are plain colours (the pits in bands 32 m long, two shades).
  With the road and grass textured the card takes about 16.5 ms a frame for the world (12.7 with
  them plain): the game still runs at about 29 frames a second in the emulator.
- **The path:** the track's middle as path 0 (`W_PATH`: 256 points, heading and banking): the
  cars (`W_PMODEL`), the camera (`W_PCAMERA`) and the smoke (`W_PSPRITE`) are put on it by
  where along and across the track they are; the card works out their places and their
  banking (the Z80 spent 12.5 ms a frame on that).
- **The models**: the cars (an open-wheel single-seater: nose and front wing, cockpit with its
  aeroscreen, sidepods, engine cover, rear wing; 56 vertices, 33 faces, lit) in eight
  liveries, their wheels (textured), the Pagoda, the scoring pylon, and smoke (light and dark)
  and sparks.

Each frame: `W_CAMERA` (10 m behind the car and 3 m up, or the cockpit; rolled with the
banking), `ZBUF_CLEAR`, `W_SKY`, one `W_DRAW` of the whole track, `W_MODEL` for the Pagoda, the
pylon and every car and its wheels, the dashboard in `GTEXT` (lap, place, speed, the lap's time,
the best), `GFX_FLIP`. About 300 bytes from the CPC a frame. The card took about 34 ms a frame
(the world 23, the models 6, the sky 3.5, the Z-buffer 1.5); after the speed-ups of 2026-12-07
the emulator's model of it (fitted to the card's bench) charges about 19 ms (the world 12.5, the
cars on the path 2, the sky 3.5, the Z-buffer nothing). The Z80 was the limit: 16 frames a second (the CPC screen shows it). It was 7 at first:
the physics went from a step each 1/300 s tick to one step a frame, the pair checks got a
one-byte early test, the order is worked out every 4th frame, and the map's dots go straight into
the screen (the firmware's graphics took a third of a frame), and the cars are put on the track
by the card (paths) instead of 12.5 ms of Z80 multiplies. The race runs in real time whatever
the rate.

The race: up to 235 mph; through the turns the car is pushed outwards by (speed / 16)^2 x the
turn's tightness, held by the grip up to about 220 mph (less on the inside line, more on the
outside), so faster than that it slides up towards the wall and must be steered down or lifted;
the wall slows it (a scrape throws sparks), the grass more. Into the wall hard (over 7.8 m/s
across), or into another car over 23 mph faster, is a crash: the car (and the one it hit) spins
round about twice as it slides to a stop, pouring smoke. The rivals drive a racing line
(outside on the straights, inside through the turns), each slower through the turns by its
own amount (so the field spreads and the order changes), move over to pass a slower car and
brake behind one they can't get by; cars that touch push apart.
Laps of 3, 5 or 10; a rolling count from the grid; lap times, the best lap, the result. The AY
plays the engine through six gears and a knock or a scrape. The CPC's own screen shows a map of
the track with every car on it (the player a big round dot in red, each rival a disc half
that size in cyan: mode 1 has four inks, so the rivals share one), the order, and the frames a
second. Keys: cursor keys or joystick, C the camera, A an autopilot, Q give up, M the menu.

The steering is a wheel, not a switch: holding left or right turns it a step further each
moment, to full lock in about 0.4 s (16 steps each way), and letting go (or turning the other
way) brings it back to the middle about three times as fast. The push it gives is in proportion,
so a tap is a small correction and holding the key takes a tight line. It goes by the time gone,
not the frames, so it feels the same at any frame rate.

Tested in the emulator only: a 3-lap race on autopilot to the result (best lap 44.2 s), the
cockpit view, the start and the title's attract mode, steering (left held: down to the
infield), a crash into the wall at 235 mph (spin, smoke, stop), the field's order changing
(headless: `--keys` and `--mouse`'s `g` shots). `CPCSE_UB_COUNT=from,to,step` now also prints the
card time charged to each command.

A trap found on the way: RASM reads `ld de,-X` as `+X` when X is an `equ` further down the
file. The game's grip, car length and passing distances were all the wrong sign that way
(the car could not be steered against the push outwards, and cars never touched); its
constants now come before the code.

### SPEEDWAY's frames: the pause found, and the real card's time

The race paused for a moment every second or so. Recording the commands with their emulated
times (`CPCSE_UB_RECORD`, read by `emulator-tests/ub_stream.py`) and sampling the Z80's PC
(`CPCSE_PC_LOG`: the PC every 64 instructions, named with the program's symbols) showed it was
the game's own Z80 work on the CPC screen, not the card or the emulator:

- the map's dots were set pixel by pixel (about 60 instructions a pixel) and all eight redrawn
  every 4th frame (about 100 ms; 190 ms once the rivals' dots were discs);
- the order, eight lines through the firmware's text (a few ms a character here), every 32nd
  frame, and the frames a second through it once a second.

Now each frame looks at one rival's dot and the player's, and draws one only if it moved on the
map, a byte at a time from tables of masks (`examples/ultraboost/tools/gen_discs.py`: each row's bytes for each
place of the dot in its byte); the player's is drawn again only when a rival's near it changed.
The order is written a line every 4th frame, only when another car is in that place, and the
race's text is drawn straight into the screen from a copy of the font (`fchar`). The race now runs
at a steady 24 frames a second in the emulator with no stall (it was 34 ms frames with a 100 ms one
every few frames). The start still has one 0.8 s pause: the track map drawn through the firmware,
before the countdown.

**On the real card**: 300 race frames of the same commands (with the world, textures and models
sent first: `ub_stream.py --setup --out`) were put into card memory (`hardware/tools/ubsend.ps1`,
the console's `wr`) and run there one at a time (the console's `replay`, a frame up to each
`GFX_FLIP`, the flip's wait for the picture left out). The card took 27.5 ms a frame (24 to 38), no
stalls; the emulator had charged 23.8, 16 % less. By command the world and the sky matched (5 %
and 10 %), but the cars put on the path, the billboards and the big HUD text cost more than the
bench's simpler cases (a cube, size 1 text). `tm_cost` now has their measured costs (a model on a
path 170 us more, a billboard on a path 190 us more, size-3 text 1.45 x, the sky's samples 0.60
us, the world 6 % more), and charges within 2 % of the card for each of SPEEDWAY's commands (the
cars 12 %) and 26.5 ms a frame against the card's 27.5.
`replay <address> <length> 16` runs it in 32768 colours, and 17 with the profiler round the frames. `vdump 256` then sends the
picture it drew, and `hardware/tools/vdump.py` makes a PNG of it. Card memory stays through a flash, so a recording is
sent once for many builds.

So on the card SPEEDWAY's drawing takes about 27 ms a frame, and the game (the Z80) about 42: the
real card is fast enough for it, with room to spare. Not yet measured: the CPC's bus on the first
board.

## Hardware scroll

`|GSCROLL,x,y[,layer]` (`GFX_SCROLL_XY` &B8) sets R#17-24. The V9990 moves the picture itself,
with nothing redrawn.

- In B1 the picture is 256 x 256 and rolls at its edges (R#18's R256). With `|GBUF` on, a new
  scroll takes effect at the next `|GFLIP`, together with the page.
- In P1, layer 0 is A (in front) and layer 1 is B (behind), each 512 x 512.
- The card queues R#17-24 as one set. They change between pictures: at the start of a field,
  or on the card at its DVI renderer's row 0. So neither a scroll nor a flip ever lands
  mid-picture.

SCROLL rolls a 256 x 256 picture with one `|GSCROLL` a frame, at the V9990's own rate.

## The V9990's frame interrupt on the CPC

`|GINT,1` turns on the V9990's VI interrupt (R#9 IEV) and puts a handler at &003B, the
firmware's external interrupt entry. The V9990 holds /INT low until the flag is cleared. The
firmware deals with the Gate Array's interrupt; finding /INT still low, it calls &003B (the
Firmware Guide, EXT INTERRUPT).

The handler lives in the ROM's workspace. If P#6 VI is set, it clears it and counts a frame
(32 bits). If not, it passes the interrupt on to whatever was at &003B before. `|GINT,0` puts
&003B back, and so do `|GFX`, `|PMODE` and `|GCON`.

- `|GWAIT` waits for the V9990's next picture: the count, or without `|GINT` the VI flag itself.
- `|GFRAMES,@n` gives the count, in an integer or a real variable (through the card's `MUL32`:
  clamped, with Overflow, never wrapped).

Measured (at 50 Hz): 101 `|GWAIT`s take 2.2 s and count 102 pictures.

## P1: tiles and hardware sprites

`|PMODE[,50|60]` puts the V9990 in P1, with the card's `P_SETUP` (&C0):

- Two layers of 64 x 64 patterns of 8 x 8 dots, 16 colours each: A in front (palette 0-15)
  and B behind (16-31). Pattern 0 is see-through.
- Patterns 32-127 of both layers are the font, in colour 15.
- 125 hardware sprites of 16 x 16 (the V9990's own, at most 16 on a line), all hidden at the
  start.
- The palettes start as 16 colours each; `|PPAL,n,r,g,b` sets entry n (0-63), 0-31 a channel.

| RSX | Does |
|---|---|
| `\|PSHAPE,layer,first,shape` | A shape (`\|SDEF`/`\|SROW`) as patterns first.., 8 x 8 each, row by row (`P_SHAPE` &C1) |
| `\|PTILE,layer,col,row,pattern` / `\|PFILL,layer,col,row,w,h,pattern` | One cell / a box of cells (`P_NAMES` &C2, `P_FILL` &C3) |
| `\|PTEXT,layer,col,row,"text"` | Text as the font's patterns (`P_TEXT` &C4) |
| `\|HSHAPE,n,shape` | Sprite pattern n (0-255) from a shape's top left 16 x 16 (`H_SHAPE` &C5) |
| `\|HSPR,n,pattern,x,y[,palette[,behind]]` | Sprite n (0-124); pattern -1 hides it (`H_SPR` &C6) |
| `\|HVEL,n,dx,dy[,x0,y0,x1,y1]` / `\|HMOVE` | Sprite n moves by itself, bouncing in the box / every sprite moved, one call a frame (`H_VEL` &CD, `H_MOVE` &CE) |
| `\|HHIT,a,b,@r` | r = 1 when sprites a and b overlap (`H_HIT` &C7) |
| `\|GSCROLL,x,y,layer` | Scroll layer 0 (A) or 1 (B) |

TILES and TILESMC scroll two layers at different speeds, with the ship and balls as hardware
sprites. The CPC screen keeps the hits and the frame rate.

| | Frames a second |
|---|---|
| TILES.BAS: 8 balls (`\|HVEL`/`\|HMOVE`) and a ship | 15 (5 when BASIC moved 4 balls itself) |
| TILESMC: 64 balls and a ship, moved by the Z80 | 48 |

## SymbOS: 32768 colours over its desktop (coprocessor 2.9; films 2.10; pictures 2.11; the service 2.12; DOOM and other card programs 2.14)

`examples/ultraboost/symbos` has nine programs for [SymbOS](https://www.symbos.org) (made by `make_symbos.py` with RASM) and
the include file they share. SymbOS itself is not here. Run it from the M4 board: `run"symg9k"` is the V9990
version, whose desktop is on the card's HDMI; `run"sym"` keeps the CPC's own screen.

| | |
|---|---|
| `FRACTAL.EXE` | Fractal Explorer: click zooms in, right click out, arrows (or W A S D) move, 1-5 the type, J the Julia set of the middle, C the colours, R the whole picture. With `symg9k` its window can be any size, up to the whole desktop |
| `CARDWIN.EXE` | Card Window: 1 a turning model, 2 the sound, 3 the desktop's own 4 or 16 colours beside the card's 32768, O the window in 32768 colours or in SymbOS's 16, P stop. Any size too |
| `UBVIEW.EXE` | Ultraboost Pictures: JPEG, PNG, GIF (moving ones too) and BMP in a 32768-colour window, straight from the M4's card (below) |
| `UBDESK.EXE` | Ultraboost Desktop: a 32768-colour picture behind the desktop: any JPEG, PNG, GIF or BMP, or a `.UBW` (`make_wallpaper.py picture.jpg OUT.UBW`). File, Open; or named after the program; or `UBDESK.UBW` beside it. *Keep for the next time* (File) writes the picture's path to `UBDESK.CFG` beside the program. Closing its window leaves it running as an icon in the task bar (a click opens it again); File, Quit ends it. It is also a service for other programs (below) |
| `ASKDESK.EXE` | Ask Desktop: asks UBDESK everything it answers and shows the bytes; its source is the example to start from |
| `RAYSTUDI.EXE` | Ray Studio: a scene editor for the raytracer, with films (below) |
| `UBFILM.EXE` | Ultraboost Film: video with sound in a window, read from the M4's card as it plays (below) |
| `UBDOOM.EXE` | DOOM, the real one, in a window or on the whole screen: the card runs it, from your own `DOOM.WAD` (below) |
| `UBVOL.EXE` | Ultraboost Volume: how loud the CPC's AY, PlayCity, the OPL4's FM, its wavetable, and samples and films each are on HDMI. *Keep* writes it into the card's flash |

- **With `symg9k`** SymbOS draws 16 colours and no more: its V9990 desktops and its picture format have 16. The
  card lays its own drawing over that on HDMI, wherever the desktop has a chosen *key* colour, so what SymbOS puts
  in front of a window (another window, a menu, the pointer) stays in front. Menus, text and icons stay at 16
  colours. A real GFX9000's own output shows the key colour.
- **With `sym`** the windows are drawn by the card, dithered to the desktop's 4 colours and copied in, and the
  fractal is on HDMI in 32768 colours at the same time. UBDESK needs `symg9k`.
- **Several programs at once.** Port &FF4A reads back what was last written: b7 held, the rest who. `ub_lock` and
  `ub_unlock` take turns with it; `ub_mine` = 0 says another program has drawn since, so the settings are sent again.
  Seven windows can have an overlay at once, and UBDESK's picture is behind them all (key colour 11). They share three
  key colours (14, 10, 9), so where two of the same colour overlap the card must know which is in front: a program calls
  `ub_focus` with every message, and the window that comes to the front takes its overlay with it. A program ended from the Task Manager leaves
  its slot behind; it is given back when another program finds no room, or when one starts with the same process number (coprocessor 2.12:
  `OVERLAY_OWNERS` says whose each slot is, and SymbOS whether there is such a process).
- **For your own program**, include `ubsym.inc` (its head says how): `ub_check` (is there a card with 2.9),
  `ub_desktop`, `ub_colours`, `ub_surface` (any drawing command then goes to card memory), then `ub_picture` for
  SymbOS's own colours on any desktop, or `ub_slot`, `ub_overlay`, `ub_show`, `ub_follow` and `ub_focus` for all of them. For a window wider than 256 dots
  `ub_fit` says which mode holds it and `ub_slot_as` gets the room. `cardwin.asm` and `fractal.asm` show a window whose size
  the user changes.
- **Things to know** when writing one: a control of 0 dots across or down makes SymbOS fill "0" dots, which the V9990 takes as
  all, and the desktop is gone, so give the parts their sizes before the window opens. RASM reads a label such as `ch` as the number &0C (`make_symbos.py`
  refuses those). `rst #08` can miss a message that comes as the program falls asleep: `ub_wait` does not.
- **How many, how large.** There is room for seven windows of up to 256 dots across, or four of 512, or one of 1024 and two
  of 512, each with two drawings (one shown, one being made). With one drawing it is seven of 512, or three of 1024.

**UBDESK as a service.** Any program can send it a message, also one that knows nothing of the card. `ubserv.inc` has the
three calls: `serv_find` (carry: it runs), `serv_start` (starts it: `ubdesk.exe -s`) and `serv_call` (asks, waits, A = the status).
`askdesk.asm` uses them all. In any other language: look for the program "Ultraboost D" (Program_SharedService, type 0), send the
message to the process it names, and wait for the one that comes back, whose number is 8 higher.

| Message | Bytes from 1 on | The answer's, from 1 on |
|---|---|---|
| 224 Wallpaper | path's address (2), its bank | 0 done, 1 no such file, 2 not a picture (the one before stays) |
| 225 What is there | | 0, service version (1), b0 a picture is shown b1 there is one, windows free, coprocessor's version (2) |
| 226 The picture | 0 off, 1 on, 2 kept for the next time | 0, or 1 there is none (or it could not be written) |
| 227 Open in a window | path's address (2), its bank | Program_Run's status (0 started), application, process. A `.UBF` opens in UBFILM, the rest in UBVIEW; both must be beside UBDESK |
| 228 A 32768-colour window | `SURFACE`'s mode (2: 256 dots of 16 bits, 4: 512), drawings (1 or 2) | 0 or 1 (no room), slot, address (3), the second's (3), the key colour to fill the window with |
| 229 Window given back | slot | 0, or 1 it is not the sender's |
| 230 Leftovers | 0; 1 also those in the sender's own number | 0, how many windows of ended programs were given back |
| 231 UBDESK's own window | | 0 |

- A path is a whole one (`c:\pics\boat.jpg`), up to 250 letters with a 0 behind them. Bytes 1-13 of an answer that are not named are 0.
- It does one thing at a time, in the order asked. A large photo as wallpaper takes some seconds; the answer comes after it.
- **Drawing stays direct to the card**: with the slot and the addresses a program sends `SURFACE`, its drawing commands and `OVERLAY` itself,
  taking turns by port &FF4A. Messages would be far too slow for that. `ubsym.inc` still gets a slot without UBDESK.
- It asks programs that own a window now and then whether they are there, with a message 240. Ignore it.
- `ubdesk.exe -b [picture]` starts it with no window, `-s` with no picture either. Started twice, the second hands over to the first and ends.
- It needs `symg9k`; under `sym` it ends at once, and `serv_call` comes back without carry.
- An ended program's process number is given to the next one that starts. If that one never opens a card window, the old slot stays taken
  until it ends too.

**Card Window's sound view** (key 2) is drawn by the card on its own since 2027-01-01: the CPC only says once where. Before, the program turned
it on and off for every picture. With a MOD playing in SymAmp, in the emulator: with `symg9k` 50 new pictures a second (10 before),
with `sym` 9 (3 before), where each must be copied in. There the window also moves by a dot or two so that it starts on a whole
byte of the screen (`ub_align`): SymbOS then copies a bitmap about five times as fast.

**Ray Studio.** The camera's picture is traced beside plans from above and in front. The buttons put in a ball, box,
cylinder, cone, ring or light. Click one and drag it: Move, Size or Turn is what a drag does, the right button moves it
up and down (in the camera's picture), and a drag that starts on nothing turns the camera. Material, colours and three
numbers are below; floor, sky, plans and 1, 4 or 16 rays a dot are in the menus. The picture is coarse while something
moves and then gets finer. Keys: M S T, C copy, X delete, N the next, Z undo, arrows and U D a tenth of a unit, R record,
Space play. *Rec* records what the mouse does; *Play* does it again **in the tracer**, and a film may be recorded over
with another object's movement (420 places in all). It is as coarse as it must be to keep up: 8 pictures a second in the
emulator on `symg9k`, 2 on the CPC's desktop, where each must be copied in. *Make its pictures first* (Film) makes up to
30 and plays those smoothly. *Render* is the finished picture over the whole desktop (with `sym`, on HDMI), or a .BMP of
320 x 240 or 640 x 480. A scene is saved as such a text with the editor's own numbers behind it in lines that begin `//:`,
so it opens only its own files, not the ones in `scenes`. 20 objects, 4 of them lights.

**Ultraboost Pictures** shows pictures as they are on a PC: nothing is converted first. The program passes the file on as it is and
the card decodes it, so the picture grows from the top as it comes. It can be named in the Run box (`ubview.exe holiday.jpg`).

| Key | |
|---|---|
| O | Open |
| N, P | The folder's next, the one before (after the last, the first) |
| F, 1 | All of it; dot for dot (right click: all of it) |
| + - | Larger, smaller (double click: larger) |
| Arrows, dragging | Another part of it |
| S | A slide show of the folder, 8 seconds each |
| Space | A moving GIF stops and goes on; else the next picture |
| W | Behind the desktop (UBDESK, which is started if it does not run) |
| R | From the file again |

- **What it reads:** JPEG, baseline and progressive, grey, colour and CMYK, turned as its EXIF says; PNG of every depth, interlaced
  too, with transparency over white; GIF; BMP without packing. A picture is *kept* smaller when it does not fit
  the card's megabyte (a 4032 x 3024 photo as 504 x 378, a 1200 x 900 one as 600 x 450), and dot for dot is then of what was kept.
- **A GIF moves** if its file and picture fit in that megabyte together; otherwise its first picture is shown.
- **On the CPC's own desktop** (`sym`) the picture is the whole of HDMI and the window has its name and size.
- **How long** (on the card, 720x576, without the time the M4 takes to bring the file): 640 x 360 JPEG 0.3 to 0.7 s, progressive
  0.7 to 1.4 s; a 12-megapixel photo 1.8 to 2.1 s; 400 x 225 PNG 0.1 to 0.4 s. Drawing it in a 320 x 160 window 0.03 to 0.14 s.
- A picture and a film use the same memory: opening one closes the other, and the program it was taken from says so or loads again.

**Ultraboost Film** plays `.UBF` files in 32768 or 4096 colours, with sound on HDMI. Nothing is loaded first: the program
reads the file from the M4 and passes it on, and the card keeps up to 512 KB of it ahead (12 to 16 seconds), so
other programs can have the CPC meanwhile. The film can be named in SymbOS's Run box (`ubfilm.exe holiday.ubf`) or
picked with File, Open.

| Key | |
|---|---|
| Space | Play or pause |
| Left, right | 10 seconds back or on (or click the line) |
| R, L | From the start; again and again |
| + - | Louder, softer |
| C | 32768 or 4096 colours |
| O | Open another |

The window can be any size, up to the whole desktop, and the film keeps its shape. On the CPC's own desktop (`sym`) the film is the
whole picture on HDMI and the window has the controls. One film plays at a time: a second player takes over and the first says so.

*Making one:* `examples/ultraboost/symbos/makefilm.c` turns anything ffmpeg reads into a `.UBF` (its head says how to build it):
`makefilm holiday.mp4 HOLIDAY.UBF --rate 36 --colours 4096 --name "Holiday"`. `--rate` is KB a second with the sound, which is what the CPC
has to carry. It takes 15 pictures a second or fewer (half of a 24 or 25 a second film's) unless `--fps` says: more of them move better, fewer are each better. Pictures are 256 dots across. The coding (`filmcodec.h`) is this project's own:
16 x 16 squares moved from the picture before, 8 x 8 cosine transforms and a range coder; sound at 4 bits a sample.

*On the card* (2026-12-31, 720x576, a film of 256 x 144 at 24 pictures a second and 32 KB/s, SymbOS engine). One core decodes a
picture (13 to 26 ms) while the other draws the one before at the window's size (8 to 29 ms) and makes the sound:

| Desktop, window | Shown, of 24 |
|---|---|
| 384 x 240: 384 x 190 | 24 |
| 384 x 240: 232 x 176 | 21 |
| 512 x 212: 432 x 176 or 512 x 190, or with 2 more windows of the card's | 24 |
| 768 x 240: 768 x 200 | 24 |
| 1024 x 212: 640 x 176, 1024 x 200 | 24 |
| 1024 x 212: 640 x 176 with 2 more windows | 12 |
| The CPC's desktop, the film as the whole picture | 24 |
| 512 x 212 with the normal engine (the player asks for SymbOS's) | 3 |

Pictures it has no time for are left out and the sound goes on. No HDMI row was late in any of these. **Not yet
known:** how fast a real M4 and CPC carry the file under SymbOS; the emulated M4 answers at once. If a film stops to load, make it with a lower `--rate`.

| Command | Operands | |
|---|---|---|
| `SURFACE` &67 | address(3) mode | Drawing goes to card memory: 1 256 dots at 8 bits, 2 256 at 16, 3 512 at 8, 4 512 at 16, 5 1024 at 8, 6 1024 at 16; 0 the V9990 again |
| `PACK_COLOURS` &68 | n, n colours(2 each) | What `IMAGE_PACK`'s numbers look like |
| `IMAGE_PACK` &69 | x y w h(2 each) address(3) format dither | Part of a drawing in those colours, packed for the CPC (format 3: 24 bits a dot, as in a .BMP); `MEM_READ` fetches it |
| `OVERLAY` &6A | slot key flags x y w h(2 each) address(3) | A drawing over the V9990's 4-bit picture where it has colour `key`. Flags b0 each dot twice, b1 16 bits, b2 512 dots a line, b3 wait until shown, b4 x y in the V9990's image, scrolling with it, b5 1024 dots a line (then not b2), b6 in front of the other slots from now on, b7 the V9990's cursors (SymbOS's pointer) are not shown while it is on (2.14). Slots 0-7; key 255 off, slot 255 all |
| `OVERLAY_NEW` &6B | -> slot, address(3) | A slot (0-2, 255 none) and room for two drawings |
| `OVERLAY_OPEN` &6E | mode drawings | -> slot, address(3), address(3): a slot (0-2, 4-7) with room for 1 or 2 drawings of `SURFACE`'s mode, in front of the others; 255: no slot or no room |
| `OVERLAY_FREE` &6C | slot | Given back (255 all) |
| `OVERLAY_GET` &6D | -> 1 | They show |
| `OVERLAY_OWNERS` &6F | -> 8 | Whose each slot is: what port &FF4A's b6-0 said when it was given out (0: a program that writes nothing there), 255 nobody's (2.12) |
| `ENGINE` &4E | which | -> wanted, now, KB free: the firmware's engine, 0 the normal one, 1 SymbOS's, 255 only ask (below) |
| `FILM_OPEN` &70 | -> number | A new film; one that was open is gone. 0: it cannot |
| `FILM_DATA` &71 | n(2, up to 4000), n bytes | The next bytes of the file, from its start on; `FILM_STATUS` says how much room there is |
| `FILM_SHOW` &72 | slot mode w h(2 each) address address(3 each) | Where its pictures go: two drawings of w x h dots in `SURFACE`'s mode 2, 4 or 6, used in turn (the same twice: one). `slot` is the overlay that shows them (255 none); the card changes it at each picture. Addresses below &10000 at the start of a row, mode 2: the V9990's own 256-dot picture, black around the film; the second &10000 more: two pictures, changed by its scroll registers R#17 and R#18 |
| `FILM_CTRL` &73 | what value(3) | 0 close; 1 play (it does from the start); 2 pause; 3 the whole file has been sent; 4 loudness 0-256; 5 go to key picture `value` (`FILM_DATA` then goes on from its place in the file); 6 colours: 1 32768, 2 4096, 0 the file's |
| `FILM_STATUS` &74 | -> 20 bytes | number, state (0 none, 1 no picture yet, 2 filling up, 3 playing, 4 paused, 5 ended, 6 not a film; b7: a new size not drawn yet), room(2, x 256 bytes), picture(3), pictures(3), width, height, shape x 1000, pictures in 100 s, pictures left out(2 each) |
| `PICTURE_OPEN` &75 | size(3) | -> number. A new picture file of so many bytes (0: not known); a picture or film that was open is gone. 0: it cannot |
| `PICTURE_DATA` &76 | n(2), n bytes | The next bytes of the file; `PICTURE_STATUS` says how much room there is |
| `PICTURE_DRAW` &77 | mode address(3) w h dx dy dw dh sx sy sw sh colour(2 each) | A drawing of w x h dots in `SURFACE`'s mode 2, 4 or 6: `colour`, and in it, at dx dy, dw x dh dots with the part sx sy sw sh of the picture, made smoothly larger or smaller. May be asked for while the file still comes |
| `PICTURE_CTRL` &78 | what value(3) | 0 close; 1 go; 2 stop (a moving GIF); 3 the whole file has been sent |
| `PICTURE_STATUS` &79 | -> 20 bytes | number, state (0 none, 1 not known yet, 2 coming, 3 there, 4 cut short, 5 moving, 6 cannot; b6 stopped, b7 being drawn), room(2, x 256 bytes), the file's w h, the kept picture's w h(2 each), sort (1 JPEG, 2 progressive, 3 PNG, 4 GIF, 5 BMP), a number that changes with the picture, per cent, why not (1 not a picture, 2 a sort it does not know, 3 too large, 4 the file is damaged), pictures shown(2), 2 spare |
| `PROG_OPEN` &7A | n, n letters | -> 1. The program in the card's flash starts and is told the letters (up to 63); 0: there is none. Films and pictures are closed. It asks for engine 1 (2.14) |
| `PROG_SHOW` &7B | as `FILM_SHOW` | Where its pictures go, scaled to that size. With a slot, 16 bits, two drawings and 200 rows or more the card keeps them as the program made them and gives them size and colours as HDMI's lines are drawn: much faster, and the drawings are then only the program's (nothing to draw into or read) |
| `PROG_KEY` &7C | key, down | A key pressed (1) or let go (0); the numbers are the program's own |
| `PROG_STATUS` &7D | -> 12 bytes | state (0 none, 1 starting, 2 running, 3 ended, 4 it went wrong), what is in the flash (b0 a program, b1 data), pictures(4), milliseconds(4), 0(2) |
| `PROG_CTRL` &7E | what | 0 close it |
| `PROG_PUT` &7F | what n(2), n bytes | -> 1 done, 0 it cannot. A program or its data into the flash: 0 a program begins, 1 its data begins (n 4: how many bytes, up to 768K and 11008K), 2 the next bytes (up to 4000), 3 that was all (n 0). What is the same already is not written again; one cut off half way does not count |
| `FRACTAL_IMAGE` &BD | address(3) w h aspect(2 each) iterations(2) format | The fractal into card memory (format 3: `FRACTAL_SMOOTH`'s colours at 16 bits, up to 1024 dots across, laid out as `SURFACE`'s) |
| `FRACTAL_SMOOTH` &BE | n cycle(2), n colours(2 each) | Colours blended from one to the next |

Card memory: the slots' drawings &080000-&0BFFFF, &120000-&13FFFF, &180000-&1BFFFF, &200000-&21FFFF and &300000-&33FFFF
(the last also holds textures, so it is given out last), UBDESK's picture &100000-&11FFFF, each with
as much again 256K higher; the packed picture &270000. A film has the last megabyte, &700000-&7FFFFF, which is also
the end of the OPL4's sample RAM. A picture has the same megabyte and &670000-&67FFFF. A song put at &100000 (`|SONGPUT`) and UBDESK's picture
write over each other.

**Card programs** (2.14) are code of their own in the card's flash, apart from the firmware: `firmware/src/card_prog.h` is all that
the two know of each other (a picture of 256 colours, 8 sounds, the OPL4, keys, a place for what it saves). One runs on core 0
between the firmware's own work, with SRAM lent by the 3D part and the film player and the last 1.4 MB of card memory; its pictures are
copied by both cores and changed over while HDMI is outside the window; those of 200 rows and more are not blown up first but kept in
256 colours, and change at the start of an HDMI picture. If it crashes or hangs, it alone is ended: the desktop goes on.

### DOOM

`doom/` in the [Ultraboost repository](https://github.com/WacKEDmaN/Ultraboost) (not in CPCSyntaxError) holds the game's engine (doomgeneric, from id Software's source) as a card program. It is under the GPL, and apart from the
rest for that reason. **The game's data is not here**: `DOOM.WAD` is yours, from your own copy of the game (the shareware `DOOM1.WAD`
under that name does too). Up to 11 MB fits: DOOM's 1.9 does (11.2 million bytes); The Ultimate DOOM's and DOOM II's are too large.

1. Put `UBDOOM.EXE`, `doom/DOOM.UBP` and your `DOOM.WAD` into one folder on the M4's card.
2. Start `UBDOOM.EXE` with `symg9k` (Start, Run). The first time it copies both into the card's flash, some minutes, with HDMI's
   picture unsteady meanwhile; from then on it starts at once, and the two files are not needed any more. *File* puts another WAD or engine there.

| Keys | |
|---|---|
| Arrows, Shift, Copy | walk and turn, run, sideways while held |
| Z X | a step left, right |
| Ctrl, Space | shoot, open |
| The mouse | a click in the picture gives it to the game: left and right turn, the left button shoots, the right one opens. Esc gives it back. On the whole screen the game has it |
| 1-7, Tab | the weapons, the map |
| Esc, Return | the menu |
| f0 | the whole screen, and the window again (*Game* has it too) |
| f. | pictures a second, top right: off and on (`-nofps`: off from the start) |
| f2 f3 f6 f9 | save, load, quick save, quick load |

DOOM and a film or a picture cannot use the card at the same time: to open a film or a picture ends the game. While the game plays its music the OPL4 is its own, and SymbOS's own sounds from that chip are silent; when the game closes, SymbOS has the chip back as it was.

Saved games and the settings stay in the card's flash (248 KB: a game takes some 10 to 60). The music comes from the OPL4's wave ROM if
you have put it on the card ([the OPL4](#the-opl4-and-songs)), else from its FM part with the WAD's own instruments; `ubdoom.exe -fm` asks for FM.
The card adds a chorus, a reverb and more low end to it: `-room 0` leaves that out, `-room 16` is the most (9 without it).
With `run"sym"` the game has HDMI to itself, and the window on the CPC's screen only its menus.
What follows the name goes to the game: `ubdoom.exe -warp 1 3 -skill 4`.

The emulator runs the same `DOOM.UBP`, on Windows, Linux and macOS: it has the card's ARM processor too (`m33.c`). Its copy of the card's
flash is the file `ultraboost_prog.bin`, with the saved games.

Without a CPC: `prog store 0 <bytes>` and `prog store 1 <bytes>` on the USB console take the two files, `prog run` starts it.

**SymbOS's four V9990 sizes** (its Control Panel's; its modes 8 to 11) all work, on every HDMI output, with the windows and
the wallpaper over them, in the emulator and on the card:

| SymbOS | On HDMI |
|---|---|
| 384 x 240 | each dot twice across, then fitted |
| 512 x 212 (its standard) | its own dots, fitted once |
| 768 x 240 | its own dots; at 640x480 five for six |
| 1024 x 212 | dot for dot at 1280x720 (`\|ASPECT,1`: five for four). The other outputs have fewer than 1024 dots across: pairs are made one, spread evenly, so small text can be read but is thin. For this size use 1280x720 |

SymbOS's *virtual desktop* (wider than the screen) works with each. Set to 1024 it is 1000 dots wide, so at 1024 x 212 the
last 24 stay black but for a thin column of SymbOS's own, and at 768 x 240 a strip of the desktop's far end shows at the left.
That is what is in the V9990's memory; a television hides it behind its edge.

Tested in the emulator on every V9990 desktop size. On the real card (2026-12-30, driven over USB with the
same commands: there is no CPC on it yet) an overlay's rows are made as they are shown. Measured on 2026-12-31 at 720x576, seven windows of 248 x 96 with a
wallpaper, and one as large as the desktop with nothing behind it (time for a row, of the 83 us there are):

| Desktop | Normal engine: 7 windows, 1 large | SymbOS engine |
|---|---|---|
| 384 x 240 | 31, 27 us, every 2nd row | 49, 33 us |
| 512 x 212 | 43, 30 us | 36, 25 us |
| 768 x 240 | 30, 19 us, every 2nd row | 48, 31 us |
| 1024 x 212 | 41, 25 us, every 2nd row | 29 us, every 2nd row; 34 us |

(With the flash at 96 MHz, as it is now; the tables further down are from before, at 128: rows took some 2 % less.) No row was late in any of them. What a row needs looked up comes on top, 12 to 17% of the processor. Where it is too much
the windows stay, with every 2nd row shown twice. Drawing takes longer meanwhile: the rows go first, but never more than
85% of the time.

**The SymbOS engine** (`engine.c`, 2026-12-31; every program that opens a window through `ubsym.inc` asks for it, and UBDESK). Part of the card's fast memory is no longer always the
same: an *engine* is code and data copied from flash, while the card runs, into the last 66 KB of the HDMI frame buffer.
With SymbOS's there is no frame buffer: every V9990 mode's rows are made just before they are sent, in a ring of 84 KB
(52 rows of 640 dots), by code in SRAM. A mode too heavy for that shows every 2nd row twice (up to every 32nd). It takes
19 KB and 29 KB for the rows' bytes on their way from PSRAM and their interrupt's stack, so 18 KB are free there for commands made for SymbOS, and 76 KB
more in the second place (below). `ENGINE` gives the sum. A change takes a few pictures, black. The CPC's reset, and the
CPC's own screen on HDMI (it needs the frame buffer), bring the normal engine back. On the real card before 2.9, three windows,
a wallpaper and a scene being traced (248 x 124):

| Output | Before: a row, the trace | Normal engine now | SymbOS engine |
|---|---|---|---|
| 720x576 50 Hz | 44 us, 2.9 s | 42 us, 2.5 s | 43 us, 2.2 s |
| 640x480 60 Hz | 44 us, 5.5 s | 42 us, 3.8 s | 41 us, 3.3 s |
| 800x600 60 Hz | 47 us, 12.2 s | 45 us, 6.2 s | every 2nd row, 1.9 s |
| 1280x720 50 Hz | 52 us, 6.8 s | 50 us, 4.6 s | 47 us, 4.1 s |
| 1280x720 60 Hz | overlays given up | overlays given up | every 2nd row, 3.3 s |

No row was late in any of them. The normal engine gained because its row code is now one block in flash (`UB_ROWS`).

**The V9990's speed** (2027-01-01). SymbOS draws only through the V9990's commands, so these had to be quick. The card, with a 16-colour
desktop on HDMI at 720x576 (the console's `vbench`), against the times of a real V9990, as the emulator's GFX9000 has them:

| | before | now | a real V9990 | |
|---|---|---|---|---|
| Fill 200 x 150 | 190 ms | 0.63 ms | 4.2 ms | 6.7x its speed |
| Fill 512 x 212 | | 1.20 ms | 15.2 ms | 13x |
| Copy 244 x 118 (a window moved) | 239 ms | 1.50 ms | 6.0 ms | 4.0x |
| Scroll 512 x 204 | | 2.86 ms | 21.9 ms | 7.6x |
| Copy with a transparent colour, 32 x 32 | | 132 us | 215 us | 1.6x |
| Letter or icon by CMMM, 8 x 64 | | 156 us | 286 us | 1.8x |
| Copies by bytes (BMXL, BMLX, BMLL) | | 0.89-1.4 ms | 1.7 ms | 1.2-1.9x |
| Line, 300 dots | | 137 us | 168 us | 1.2x |

At the other HDMI sizes they take from 3 % less (640x480) to 21 % more (1280x720 at 60 Hz). On average they take 17 % longer with three 32768-colour windows on the desktop, and 24 % longer with the CPC's own screen on HDMI. A coprocessor's
command running at the same time (a fractal) changes them by no more than -18 to +19 %, but for the smallest.

SymbOS itself was tested by its own traffic: 74 seconds of `symg9k` (windows opened, moved, scrolled; 383,692 port accesses) recorded in
the emulator and played to the V9990 on the real card at a CPC's pace (`vreplay`). The picture in VRAM was right to the bit
in every run: alone, with three 32768-colour windows, PlayCity music, OPL4 music, and the coprocessor 90 % busy. No HDMI
row was late, at 1280x720 with the windows and music neither. (`vbench` itself, one command back to back, can make some 60-200 rows late
there, once in a run. There, with three windows, lines and copies with a transparent colour only equal the real chip; fills and copies
are still 3 to 9 times faster.) An access takes the card 1.0-1.1 us. Of 3,526 bytes read back (LMCM) 1 to 6 were on the bus too late: a CPC would have had
the byte before again, two wrong dots each. Limit found: with the OPL4 at its most (43 % of core 1) some sound samples come late in the densest picture transfers; an
ordinary tune loses none.

What that cannot show: the Z80's own time. It is most of what one waits for in SymbOS (next).

**Next for SymbOS** (plans, nothing written of them):

1. *Done:* the V9990's own fills and copies made faster ("The V9990's speed", above).
2. **A screen driver of our own**, which hands the card whole jobs (text, windows, icons). SymbOS has its screen code built in and loads no
   screen drivers, so this needs its author. It is worth it: nearly all of the drawing time is the Z80's (635 us a letter, 33 of them the
   V9990's). Figures and details: `firmware/RESTRUCTURE_PLAN.md`. `symg9k` itself stays as it is.
3. *Done:* UBDESK is a service other programs send messages to ("UBDESK as a service", above).

Dropped: copying a drawing into SymbOS's own 16 colours. Windows in 32768 colours do it better, and a copy would go over the windows in front.

**The second place** (`place_lend` in `engine.c`, 2026-12-31). The 3D world with the matrix maths (15.5 KB of code, 49 KB of
data) and the OPL4's sound (6.6 and 6 KB) are no longer mixed with the rest of the firmware's SRAM. They have 76 KB side by
side, just under the picture's memory. Both are there from the start. A film borrows the place while it
is drawn (18 KB of it), and other commands made for SymbOS can:

- **The 3D part** goes to card memory (&660000, 64 KB) and comes back by itself, as it was, before the next command that needs
  it. About half of the commands never do (lines, fills, text, sprites, fractals, overlays, card memory, songs, the CPC's bus):
  `is_quick` in `copro.c` marks them. So every command still works under SymbOS.
- **The OPL4** is lent only while nothing has been written to it since the CPC's reset. Its registers stay. A program that starts to
  play has it back at once, with the notes written meanwhile.
- **What it costs** (on the card): 0.9 to 1.3 ms to lend, 1.3 to 1.9 ms to bring the 3D part back, 0.8 to 2 ms for the OPL4 (once 13, with
  three windows at 60 Hz). A program that never uses 3D pays it once. Speed otherwise (194 cases of `bench`): 3D, fills and
  triangles as before (a hundred-face model 5 % slower), the other commands 1.6 % slower on average, the smallest 0.1 us, and the
  maths engine's 1 us each, as the code lies differently in flash.
- **How it is checked:** the console's `place 1` lends both after every command and leaves rubbish there. In the emulator
  `CPCSE_UB_PLACE=1` does it and makes that memory no one's, so a use without asking stops it at once.
  The commands of all the discs' programs were replayed on the card with the part there and with it swapped out after every command
  (up to 213,883 swaps a program): the V9990's memory and card memory came out the same for all 54 that send any.

## The V9990 as a text screen

`|GCON,1` puts the V9990 in B3 (512 x 212, 16 colours) and mirrors the CPC's text on it, in 80,
40 or 20 columns as the mode.

- **Colours:** palette entries 0-15 are the CPC's inks. `|GCON,2` takes the inks again after
  `INK`.
- **Characters:** the font's glyphs are 7 dots wide, so for 6-dot cells columns 3 and 4 are
  merged (12 and 24 dots in modes 1 and 0).
- **Hooks:** four, each a stub in the workspace that far-calls (RST 3) a ROM routine before and
  after the original:
  - TXT WRITE CHAR (&BDD3): every character, at its physical place, in its pen and paper.
  - TXT OUT ACTION (&BDD9): the control codes that clear, followed with their parameter counts
    (12 CLS, 16 DLE, 17-20 clear to the cursor or from it).
  - SCR MODE CLEAR (&BDEB): MODE.
  - TXT CLEAR WINDOW (&BB6C): BASIC's CLS.

  A half with nothing to do has no far call (TXT WRITE CHAR's after, the before of the last
  two), and TXT OUT ACTION has a prefix: a character with no control code parameters pending
  goes straight to the original. Its scroll comes before its write, so TXT WRITE CHAR's hook
  catches it. In the emulator the console adds 1.56 ms a character (2.50 before those) to the
  firmware's own 1.67.
- **Scrolling:** the firmware scrolls inside itself, not through the jumpblock. A scroll shows
  as a change in TXT GET CURSOR's roll count: down one at a roll up, up one at a roll down. The
  hooks compare it with the last one seen in the same window, so the line editor's scrolls are
  caught too.
- `|GCON,0` puts the four entries back. `|GFX` and `|PMODE` do as well.
- **Not mirrored:** the text cursor (the firmware gives no way to tell whether it is shown),
  graphics, and a change of `INK` (`|GCON,2`).

CONSOLE shows PRINT, PEN and PAPER, a window of its own, scrolling, and modes 2, 1 and 0.

## The maths engine and textures (coprocessor 2.7)

A vector, matrix and geometry engine for 3D work, in double precision on the card. It takes
and gives BASIC's own 5-byte reals, so a BASIC array goes to the card and comes back as it is,
with no conversion on the Z80.

**How the parameters work.** A vector, matrix or quaternion is a REAL array, given by its
first element: `DIM a(2):|VLEN,@a(0),@l`. A number that may have a fraction is given in a
variable with `@`, real or integer (`@x` or `@x%`). Counts, axes and sizes are typed as they
are. The result comes last. Every variable must exist before the call (`l=0` first); `@` of a
new variable is BASIC's "Improper argument". A one-number result put into an integer
variable is rounded as BASIC rounds.

- **Vectors** are `|VSIZE` numbers long: 2, 3 (the default) or 4, so `x y`, `x y z` or `x y z w`.
- **Matrices** are 16 reals, row by row (`m(r*4+c)`), for column vectors (`p' = M p`, the move
  in `m(3)`, `m(7)` and `m(11)`), as OpenGL does it.
- **Quaternions** are 4 reals: `x y z w`.
- **Angles** are in degrees.

| RSX | Result |
|---|---|
| `\|VSIZE,n` | Vectors are n numbers (2-4) from now on |
| `\|VADD,@a(0),@b(0),@r(0)` / `\|VSUB` / `\|VMUL` / `\|VMIN` / `\|VMAX` | a+b / a-b / each times each / the smaller / the bigger of each |
| `\|VSCALE,@a(0),@s,@r(0)` | a x s |
| `\|VDOT,@a(0),@b(0),@d` | a.b |
| `\|VCROSS,@a(0),@b(0),@r(0)` | a x b. With `\|VSIZE,2`: one number (`a.x b.y - a.y b.x`) into a variable |
| `\|VLEN,@a(0),@l` / `\|VDIST,@a(0),@b(0),@l` | length / distance |
| `\|VNORM,@a(0),@r(0)` | a at length 1 ("Division by zero" for 0 0 0) |
| `\|VLERP,@a(0),@b(0),@t,@r(0)` | a + (b - a) t |
| `\|VREFL,@i(0),@n(0),@r(0)` | i bounced off a surface across n (n of length 1) |
| `\|VANGLE,@a(0),@b(0),@g` | the angle between them, 0-180 |
| `\|VPROJ,@a(0),@b(0),@r(0)` | a's part along b |
| `\|MIDENT,@m(0)` | the identity |
| `\|MROT,axis,@angle,@m(0)` | a turn about x (0), y (1) or z (2) |
| `\|MROTV,@axis(0),@angle,@m(0)` | a turn about any axis (3 numbers) |
| `\|MEULER,@a(0),@m(0)` | turned about x, then y, then z (3 angles) |
| `\|MTRANS,@t(0),@m(0)` / `\|MSCALE,@s(0),@m(0)` | a move / a scale (3 numbers) |
| `\|MMUL,@a(0),@b(0),@r(0)` | a b: b first, then a (r may be a or b) |
| `\|MINV,@a(0),@r(0)` / `\|MTRANSP` / `\|MDET,@a(0),@d` | inverse ("Division by zero" when there is none) / rows into columns / determinant |
| `\|MPERSP,@fov,@aspect,@near,@far,@m(0)` | a perspective, looking down -z |
| `\|MORTHO,@l,@r,@b,@t,@n,@f,@m(0)` | a flat projection |
| `\|MLOOK,@eye(0),@target(0),@up(0),@m(0)` | a camera at eye, looking at target |
| `\|MXFORM,@m(0),@p(0),@r(0)` | M p. A 2- or 3-number point has w = 1 and is divided by w after; 4 numbers as they are |
| `\|MXDIR,@m(0),@v(0),@r(0)` | M v without the move (a direction, 3 numbers) |
| `\|MXFORMN,@m(0),@src(0),@dst(0),n` | n points of `\|VSIZE` numbers through M in one call (dst may be src) |
| `\|MPROJ,@m(0),@src(0),n,w,h,@x%(0),@y%(0)` | n 3D points through M (camera and perspective), onto a w x h screen, y down, into integer arrays. A point behind the eye gives -32768 |
| `\|QAXIS,@axis(0),@angle,@q(0)` / `\|QEULER,@a(0),@q(0)` | the quaternion of a turn |
| `\|QMUL,@a(0),@b(0),@r(0)` / `\|QCONJ,@q(0),@r(0)` | b, then a / the opposite turn |
| `\|QSLERP,@a(0),@b(0),@t,@r(0)` | a smooth turn from a (t 0) to b (t 1) |
| `\|QMAT,@q(0),@m(0)` / `\|QROT,@q(0),@v(0),@r(0)` | as a matrix / v turned by q |
| `\|RAYPLANE,@o(0),@d(0),@p(0),@n(0),@t` | where the ray o + t d meets the plane through p across n |
| `\|RAYTRI,@o(0),@d(0),@a(0),@b(0),@c(0),@r(0)` | t u v of the hit (at a + u(b-a) + v(c-a)); a miss gives t = -1 |
| `\|RAYSPH,@o(0),@d(0),@c(0),@r,@t` | t of the first hit on a sphere, -1 for a miss |
| `\|PLANE,@a(0),@b(0),@c(0),@p(0)` | the plane through three points: nx ny nz d (n of length 1, n.p = d on it) |
| `\|TRINORM,@a(0),@b(0),@c(0),@n(0)` | the triangle's normal, length 1 |
| `\|BARY,@p(0),@a(0),@b(0),@c(0),@r(0)` | u v w, with p = u a + v b + w c |
| `\|PDIST,@p(0),@plane(0),@d` | how far p is from a plane (signed) |
| `\|SPHHIT,@c1(0),@r1,@c2(0),@r2,@h%` / `\|BOXHIT,@min1(0),@max1(0),@min2(0),@max2(0),@h%` | 1 when the two spheres / boxes touch, else 0 |
| `\|ATAN2,@y,@x,@a` / `\|ASIN,@s,@a` / `\|ACOS,@c,@a` | angles BASIC has no function for |
| `\|HYPOT,@x,@y,@h` | sqrt(x x + y y) |
| `\|CLAMP,@x,@lo,@hi,@r` / `\|LERP,@a,@b,@t,@r` / `\|SMOOTH,@e0,@e1,@x,@r` | x kept in lo..hi / a + (b - a) t / 0 to 1 along a smooth S |
| `\|FMOD,@x,@y,@r` / `\|WRAP,@x,@lo,@hi,@r` | the remainder / x brought into lo..hi (an angle: -180, 180) |

- **Errors:** "Overflow" (a result past a CPC real, or a whole number past an integer) and
  "Division by zero" (a zero vector made length 1, a matrix with no inverse, a ray along a
  plane). Then nothing is stored.
- **Speed:** a call costs the Z80 its parameters and the bytes over the port (a 4 x 4 matrix
  multiply moves 240 bytes). Batches are where the card wins: `|MXFORMN` and `|MPROJ` do a
  whole array in one call, sent in parts the queues hold (200 numbers out, 250 points).
- **Machine code:** `VMATH` &18, then fn d n(2) and the inputs as 5-byte reals; the results come
  back as 5-byte reals (fn b7: a one-number result as a 2-byte integer). The functions are
  `VM_*` in `copro.h`.

**Textures, perspective correct.** 16 texture slots of up to 128 x 128 dots, a byte a dot (a
V9990 dot value: in `|GFX`'s mode a colour, G3 R3 B2). They go on solid models, drawn with
1/w, u/w and v/w across the face and divided at every dot, so a texture stays straight in
depth. (`TRI_TEXTURED`, v7's, interpolates straight across the screen.)

| RSX | Does |
|---|---|
| `\|TEXLOAD,slot,w,h,address` | Texture `slot` (0-15), w x h dots (1, 2, 4 ... 128 each), from CPC memory (below &C000) |
| `\|TEXGRAB,slot,w,h,x,y` | The texture from the V9990's picture at x, y: draw it with the G commands, then grab it |
| `\|MTEX,id,slot,nf,@uv%(0)` | Solid model id's first nf faces textured from `slot`, each face's corners at u0,v0 ... u3,v3 in texels (8 numbers a face). `\|MFACES`'s shading lights them. Slot 255: plain colours again |
| `\|GPTRI,slot,@t%(0)` | One textured triangle: x, y, w (its depth, more than 0), u, v for each corner (15 integers) |

`|MTEX` after `|MFACES` (a new `|MFACES` or `|MDEF` takes the texture away). Textured faces
are drawn on the V9990; on the CPC canvas a model keeps its plain inks. Coprocessor commands:
`TEX_DEF` &B4 slot w h; `TEX_GRAB` &B5 slot x(2) y(2); `MODEL_UV` &B3 id slot nf, then 8 bytes
a face; `TRI_PERSP` &48 slot flags, then three corners x y w u v (2 bytes each, u v in texels x
256; flags b0 Z-tested).

## Drawing on the CPC screen without flicker

The CPC canvas is a card ROM in CPC screen layout. The Z80 copies it to the screen, reading the
ROM at &C000 and writing the RAM under it. Into &C000 that is a stack copy: POPs read the ROM
and PUSHes write the RAM under it, 16 bytes at a time, with a window for an interrupt every 256
bytes (into &4000, or with interrupts off, LDIR). A full 16K copy still takes **91 ms** (LDIR:
113 ms), over four frames, so a picture drawn and copied that way flickers and tears. Two
fixes, both in `|CSHOW`:

- **Only the changed bytes.** The card marks every canvas byte it changes (a bit a byte, two
  maps: one per screen buffer). `CANVAS_DIRTY` (&A8) lists them, and the copy routine copies
  only those. Its compact list (buffer + 2) costs the Z80 the least. High byte first: a lone
  byte comes as its screen address and value and is written straight into the screen (about
  20 us), a stretch comes as a run that LDIR copies from the canvas ROM (about 49 us + 6 a
  byte); the card picks whichever is cheaper for each stretch, joining gaps of up to 8 bytes.
  300 entries a list; the CPC asks again until the card says it is done. A steep line changes one byte a raster line, so line
  drawings (cubes, QIX) copy about twice as fast as with runs alone.
- **Double buffer.** `|CSHOW,1` copies the changes into the screen that is NOT shown (&4000 or
  &C000), waits for the frame flyback (MC WAIT FLYBACK) and then points the CRTC at it (R12/R13).
  The picture never shows a half-drawn frame. It needs `MEMORY &3FFF`.

Measured in the emulator (BASIC's TIME, 1/300 s):

| One diagonal line over the whole screen | Time |
|---|---|
| `\|CSHOW` (all 16K) | 91 ms (113 with LDIR) |
| `\|CSHOW,2` (changed bytes, to the screen shown) | 27 ms |
| `\|CSHOW,1` (changed bytes to the hidden screen + flip, including the wait for the flyback) | 43 ms |
| QIX frame: erase one line, draw one, `\|CSHOW,1` | 30 ms |

(Before the compact list. With it, CCUBE.BAS's cube runs at 24 frames a second and QIXMC's two
sets of 20 lines at 38.)

### The card writes the screen itself (/BUSRQ)

With the level shifter wired (`hardware/HARDWARE.md`, "The full bus") the card stops the Z80 for up to 1 ms at a time and
reads or writes the CPC's memory on its own, 2.6 us a byte. The Z80 runs for 250 us at least in between, so its
interrupts, music and `TIME` go on. How, and the rules it keeps: `FULL_BUS_PLAN.md`.

`|CSHOW` uses it without being asked (`BUS_SHOW`, &EC; the MC programs' `show_copy` in `asm/ub.inc` too). When the bus
doesn't answer, or a disc is being read, the Z80 copies as described above. CPC screens a second, in the emulator at
the card's measured speeds (`emulator-tests/rate_test.py`):

| Program | Z80 copies | Card copies |
|---|---|---|
| QIX | 16.6 | 16.6 |
| QIXMC | 46.8 | 50.0 |
| CCUBE | 24.5 | 25.0 |
| CUBEMC | 25.0 | 50.0 |
| BOING | 16.3 | 16.6 |
| BOINGMC | 49.9 | 50.0 |
| BLOBS | 25.0 | 50.0 |
| DUAL | 16.4 | 24.4 |
| DUALMC | 24.9 | 50.0 |
| SOLID | 16.4 | 17.8 |
| SOLIDMC | 24.1 | 44.7 |
| SPRITES | 50.0 | 50.0 |

(Programs already at one or two CPC frames a picture, or waiting for BASIC, gain little.)

| RSX | Does |
|---|---|
| `\|BPUT,block,address,n[,bank]` | n bytes of the card's memory into the CPC's. block 0-191: 16K of card memory each (32 on are `\|SONGPUT`'s too, 128 on the Z buffer and textures); 255 the canvas |
| `\|BGET,block,address,n[,bank]` | n bytes of the CPC's RAM into a block: always the RAM, whatever ROM is over it |
| `\|BFILL,address,n,byte[,bank]` | n bytes of the CPC's memory filled |
| `\|BUS[,@r%]` | Can the card take the bus? r% = 0 no, 1 a 64K CPC (464, 664), 2 one with banked RAM (6128) |

bank 0-7: with the RAM banking `&C0+bank`, put back afterwards (a 464 or 664 says "This CPC has no banked RAM"); without
it, memory as the program has it. 16K takes 55 to 67 ms, depending on the V9990 picture shown (113 ms with
the CPC's picture on HDMI). `|SONGPUT` reads its file this way too, and `RUN"BUS"` plays a film of 12 whole screens.

## HDMI out (DVI)

- **720x576 at 50 Hz** (CEA-861's PAL mode: 27 MHz, every TV takes it, 4:3 like a CPC monitor, 50
  pictures a second like the CPC), or 640x480 at 60 Hz for a monitor that won't take 576 lines
  (`|SCREEN,n,1`), or 800x600 at 60 Hz (VESA, positive syncs: `|SCREEN,n,2`). Through HSTX on GPIO 12-19 (`pins.h`'s order, each through about 270 ohms).
  Based on Raspberry Pi's `dvi_out_hstx_encoder` example.
- **1280x720 at 50 Hz** (2026-12-11, `|SCREEN,n,3`; CEA-861 VIC 19 at 74.4 MHz for 74.25): the
  V9990's 640 x 240 frame buffer twice across and three times down fills all of it, from the same
  150 KB (a dot doubled as its row is copied to the line buffer; a 320-dot picture's 16-bit dot is
  sent four times by the encoder's own repeat, so the line buffers are no longer than before). That is
  shape 1 now; 4:3 and the CPC's screen: below. clk_hstx is 372 MHz, 2.5 times its rating; output 4 is
  the same picture with a reduced blanking at 267 MHz, for wiring that won't carry 3 (not every
  monitor takes it). Both use 8 mA pads with fast edges. A clean picture on a real monitor (2026-12-11). On the card, no step lost in either: the
  scan-out interrupt is 8.7% of core 0 (the CPC's screen 40.9%: 26.6 us a line).
  The `SCREEN` command's output &FF keeps the one in use (as `|SCREEN,n` with no o): SPEEDWAY and
  DARK BASE send that. Output 5 is the same at 60 Hz (CEA-861 VIC 4).
- **60 Hz, for a monitor that won't take 50** (2026-12-12): every size has one: 640x480 (1), 800x600
  (2), 1280x720 (5; 7 with the reduced blanking, 64 MHz) and 720x576 (6; the usual PC timing, 32.7 MHz,
  as no TV standard has it). `|GFX,60` (or `|PMODE,60`) puts both the V9990 and the HDMI output at 60,
  the resolution as it is, and `|GFX,50` both at 50 (`dvi_at_rate`; 640x480 and 800x600 have 60 only);
  plain `|GFX` leaves the output alone, so a program doesn't make the monitor start again. They are in
  `|SCREEN`'s and `|CFG`'s numbers and SETUP's list too, and `|CFGSAVE` keeps the one in use. The CPC makes 50 a second always: each HDMI picture
  shows the newest whole one, so at 60 Hz one in five is shown twice, and none is torn (`cpctest 3` on
  the console moves a bar a byte each CPC frame, to see that).
- **The V9990's wide desktop modes keep their own dots** (2026-12-30; `dvi_even` in `dvi.h`: 384, 512 and 768 dots
  at 2 or 4 bits, SymbOS's among them). A monitor takes only the standard sizes, so the signal stays 720x576 or
  whatever `|SCREEN` says and the picture is fitted into it. That was done twice (568 dots to 640, then 720), which
  made letters uneven, and at 768 one dot in six was lost. Now the V9990's dots are kept as they are (palette
  entries, 6 bits each: 768 x 240 is 138K) and fitted once: 720 is five for four of 576 or 15 for 16 of 768, 960 five
  for three or five for four, 800 five for four or 768 dot for dot, 640 dot for dot or five for six. Each row is
  exactly two lines at 720x576 and 800x600, the shape a 50 Hz television gives it (so black above and below), and
  three at 1280x720. `|ASPECT,1` keeps its 16:9 band. 1024 dots (2026-12-31) are too many for the frame buffer, so
  their rows are made as they are sent: dot for dot or five for four at 1280x720, and on the smaller outputs some pairs
  made one, evenly (`dvi_fit1024`).
  `emulator-tests/test_even.cpp` checks every output, shape and width dot by dot.
- **The picture's shape** (`|ASPECT,s[,1]`, `CMD_HDMI` &2B; `dvi_picture` in `dvi.h` has the sizes):
  0, 4:3 at the output's full height (the default): the V9990 at 960x720 on 1280x720, black at the
  sides, 720x576 and 800x600 all filled; 1, 16:9 at its full width: all of 1280x720, a band across a
  4:3 output; 2, every dot the same size, 640x480. Across, 960 is three dots for two (the middle one
  their mean; a 320-dot picture's dots are 3 x 3), 720 and 800 one more every 8 or 4. The CPC's screen
  keeps its border and all of its overscan (768 x 288: 48 characters across) on every output: at 1280x720
  it fills the height, 960 or 1280 wide, and 800x600 has room for it dot for dot. 720x576 and 640x480
  are too small, so they show the middle of it dot for dot (720 x 288, 640 x 240: the usual screen and
  some border), and as soon as a program's screen goes past that, all of it made to fit (at 720x576 two
  dots in 16 made one, at 640x480 two in six and five lines for three; `dvi_cpc_fit`). Two seconds
  after the last such frame it is dot for dot again. With shape 2 it stays dot for dot, cut.
  With `,1` the shape and the output are kept in flash and used from every start. The flash is written
  with the picture still running (about 55 ms; 240 saves in a row with no step lost): core 1 waits in
  SRAM, and the scan-out interrupt and everything it reads are in SRAM.
- **No DMA to or from the PSRAM** (2026-12-11). The DMA controller has one way out: while a transfer
  waits for the PSRAM the HDMI's channel waits too, and its 8-word queue ran dry. Clearing the Z-buffer
  broke up the picture (the queue seen nearly empty 300 to 185,000 times in one `bench`, on every
  output). The CPU does those now: none, at up to 10% more for a full-screen Z-buffered triangle.
- **A change of mode** shows black until the new picture has been drawn once. Before, it showed the old
  picture's bytes in the new colours; the rows drawn in the interrupt and in the main loop could spoil
  each other's tables (half a picture); a scroll register written in mid field, or a mode changed there,
  could be drawn once and stay. Found frame by frame with `hdmiview` (a USB HDMI stick).
- **clk_hstx from the USB PLL:** 135 MHz (720x576), 126 MHz (640x480) or 200 MHz (800x600: the
  PLL at 1200 MHz / 6; past clk_hstx's rated 150 MHz, measured on the card at exactly 200 MHz and
  60 pictures a second with no lost step), five clocks a dot (TMDS at 400 Mbit/s a lane). USB
  and the ADC take 48 MHz from the system PLL instead, so the system clock no longer has to suit
  the picture: it is 384 MHz (x8 of 48).
- **What it shows** (`|SCREEN`): the CPC's own screen (below: from power-on and after each CPC
  reset), or the V9990's picture.
- **The V9990's picture:** the 640x240 RGB332 frame buffer (150 KB of SRAM), each line shown twice,
  centred with a black border (720x576: 40 dots each side, 48 lines above and below; 800x600: 80
  and 60). There is no 800x600 picture mode: 800x600 at 8 bits is 469 KB, more than the SRAM. Core 0 redraws it a line at a time, only while it
  changes, so a fast change can tear. 8-bit colour, and 240 lines (the 424/480-line modes lose
  every other line).
- **The CPC's screen:** no frame buffer. Each line is drawn into one of two line buffers in
  24-bit colour (they borrow the start of the frame buffer) in the scan-out interrupt, a pair of
  output lines ahead, and each is sent twice (800x600: 16 dots of black each side, 12 lines above and
  below). Made to fit 640x480 a CPC line can have one output line only, so there are three buffers
  then. Measured (2026-12-12), core 0's share with the usual screen / an overscan one: 720x576 39% /
  51%, 640x480 37% / 64%, 800x600 51% / 53%, 1280x720 at 50 Hz 57% / 59%, at 60 Hz 69% / 71%.
- **Each output line is one DMA transfer** from a line buffer that carries its own blanking and
  syncs (the V9990's row copied in, the CPC's drawn in place), and the whole vertical blank is one
  more; two channels in ping-pong, the interrupt queuing each next one. A picture change takes
  effect at the start of a picture; an output change stops the stream, sets the USB PLL again and
  starts it from the top (the monitor finds the picture anew).
- **Found on the card:** the scan-out ran 3.4 times too fast and was not a picture at all, from
  the first DVI build on (the same as the pico-examples' code). The HSTX's command expander had
  lost step: with ping-pong, when channel A finishes the interrupt must set it up again before B
  finishes, and the short transfers (a 9-word line head, a 3-word border) went into the HSTX's
  8-word FIFO within a microsecond; a late interrupt left B's chain starting A on spent settings,
  the expander then read dots as commands and never fell back in step (measured by the console's
  `dvistat`: pictures a second, and its own hand-fed and DMA-fed streams timing right). Now every
  transfer takes a line or more to go in (about 30 us for the interrupt), the V9990 lock keeps
  interrupts on (it no longer blocks them for a 25 us line), the DMA interrupt goes first, and a
  picture far too quick restarts the stream (`dvistat` counts those: none seen). Measured: exactly
  50.0 and 60.0 pictures a second, from every start.
- **Core 0's share** (`dvistat`, measured 2026-11-29; with sound in the stream since, 10.6% at 720x576): the V9990's picture 1.2% (720x576) / 2.2%
  (640x480) / 2.5% (800x600), the CPC's 38.5% / 35.8% / 47.2%. The emulator's timing model charges
  every command the difference, so coprocessor work runs slower while the CPC's screen is shown.

## Sound on HDMI

With setting 6 on (`|CFG,6,1`, or SETUP), the card sends HDMI, not plain DVI: the picture is the same, and the
horizontal blanking carries the sound too, 48 kHz stereo 16-bit PCM, in data islands, with the audio clock (ACR),
AVI and audio InfoFrames a monitor needs. What it plays:

- **The CPC's own sound chip (AY-3-8912)**: the card watches the CPC's writes to the PPI (&F4xx, &F6xx, &F7xx)
  and plays an emulated AY with them, at the CPC's 1 MHz, stereo as on the CPC's socket (A left, B both, C right).
  The CPC's speaker and socket still play as always; HDMI gets its own copy.
- **PlayCity**: two more AYs at &F884/&F984 (right) and &F888/&F988 (left), clocked by the CTC's channel 0
  (&F880; 2 MHz at the start), as the real card. Programs written for the PlayCity play on HDMI without one.
- **An OPL4** (Yamaha's YMF278B, as on the MoonSound and the CPC's AMSDAP): see the next section.
- **The start-up jingle** with the logo (setting 7; `jingle` on the USB console plays it again).

The writes reach the sound 300 us late, in time order (each one keeps the bus time it was made at), so a program's
sample tricks (digi-drums, fast volume changes) come through. Off (`|CFG,6,0`), the card sends DVI as before, for
a monitor that won't take HDMI's packets. On the USB console: `sound` (what it is doing, and the sample maker's share
of core 0), `sound 0|1`, `tone [hz]`, and `pctest 1|2|3` (0 off), which writes PlayCity and the PSG through the same
path the bus does: 1 a tune, 2 the heaviest load, 3 the tune with PlayCity at 1 MHz (the CTC's time constant 1).

Where the work is done: core 0 draws (the V9990, the coprocessor), so the sound is made on core 1, which only
follows the bus. Core 1 makes the samples (eight at a time, when due) and also encodes the audio packets as data
islands ready to send (a few ahead: on picture lines the island's sync levels never change); the scan-out interrupt
on core 0 only copies one into a line's blanking. What it costs (measured 2026-12-22, `wbench`'s 3D world drawn with
the V9990's picture on HDMI): the drawing takes 2.8% longer with HDMI sound on than with plain DVI, the same with
nothing playing, a PlayCity tune or all nine channels at their busiest (it was 13%, 28% and 38% with it all on core 0).
On core 1 it takes about 9% with nothing playing, 19% with the PlayCity tune, and the OPL4's work on top
while it plays (the console's `sound`); core
1's stack held 508 of its 1024 bytes at the most. No sample was short and no line late in any of them; at start-up
about 30 ms go out silent while the ring fills. `|CFG,6,0` gives all of it back. (`sound core 0` makes the samples on
core 0 again, by an interrupt every 16 lines, to compare.)

**A flash of the picture, found and removed** (2026-12-31). With a PC talking to the card over USB, the OPL4 switched on and a
desktop size of SymbOS shown, HDMI lost its step and started again about every 12 seconds. TinyUSB turns all interrupts off for a
moment while its code comes from flash; under the picture the scan-out had only 5 us to spare, as a black line is one command and
its transfer ended at once. Those lines are 12 commands now (`SPLIT_N` in `dvi.c`), so there are about 20 us. Since then: none in
250 s where there were 17 in 200 s, and none in 12 s each of 32 combinations of output and mode with the OPL4 at its busiest.

The emulator plays the same sound (the card's own `sound.c`), as the "Ultraboost HDMI" source in its sound
levels: the jingle, the card's chip, PlayCity's two chips and the OPL4. It leaves out what the machine already plays: the
CPC's AY always, and PlayCity when a PlayCity card is fitted too (then that card is what you hear). With only the
Ultraboost fitted, a PlayCity program plays through the card, as on a CPC without a PlayCity. `|CFG,6,0` silences it
there as on the card.

## Calling the card from assembly

[examples/ultraboost/JUMPTABLE.md](../../examples/ultraboost/JUMPTABLE.md) lists every entry point: the ROM's jump table (the 181 RSX routines, 3 bytes
apart from &C006, each with its parameters) and every coprocessor command with its operands, for programs that use
the ports straight. `examples/ultraboost/asm/ub_jump.inc` has the addresses to include, with `ub_find` and `ub_call`. Both are made
from the ROM and its help by `examples/ultraboost/tools/make_jumptable.py`: run it after changing the ROM.

## The OPL4, and songs

The card has an OPL4 made in software (`opl4.c`): the FM of an OPL3 (18 channels, 36 operators, 8 waveforms, 4-operator
voices, the drums) and 24 sample channels (8, 12 and 16 bits). It sits at the ports SymbOS and the AMSDAP use:

| Port | |
|---|---|
| &FFC4, &FFC5 | FM register, data (an AdLib's; read &FFC4: the status and timers) |
| &FFC6, &FFC7 | the second bank of FM registers |
| &FF7E, &FF7F | sample part: register, data (after bit 1 of FM register &105 is set) |

Its sample memory is 1.5 MB of the card's PSRAM (&200000-&37FFFF as the OPL4 counts it). **Don't fit a real OPL4 card
as well: both would answer.** It makes no interrupts: a program reads the timers in the status port.

**SymbOS**: its Sound Daemon finds the OPL4 by itself, and SymAmp plays MOD (Amiga) and SA2 (AdLib Tracker 2) files
through it. Tried in the emulator with SymbOS 4.0 on an M4 board, the Ultraboost fitted and no other OPL4.

**The General MIDI instruments** are in Yamaha's 2 MB YRW801 ROM, which is not here. With your own copy:

```
python firmware/yrw801_uf2.py yrw801.rom
```

then copy the `.uf2` it makes to the module in BOOTSEL mode, once. It goes to 12 MB in the flash, apart from the firmware,
so new firmware leaves it alone. The console's `song` says whether it is there. Without it all the rest works.

**From BASIC**: `|FMINS` gives a channel an instrument (11 numbers, an SBI file's order), `|FMNOTE` plays a MIDI note on
it, `|OPL` and `|OPW` write any register. `|HELP,"FMINS"` has an example.

**Songs**: the card plays a whole file by itself while the CPC does something else: an Amiga **MOD** (4 to 8 channels), or
a **VGM** (YM3812, two of them, YM3526, YMF262, YMF278B), gzipped or not. Not S3M, XM or MP3 (an OPL4 has no MP3
decoder).

```
LOAD"THEME.S01",&3000:|SONGPUT,&3000,2275:|SONG
```

| Command | |
|---|---|
| `\|SONGPUT,address,n[,1]` | n bytes of a file into the card (,1: after what was put before) |
| `\|SONG`, `\|SONGOFF` | play it from the start; stop |
| `\|SONGGET,@s%` | seconds played, or -1 when nothing plays |
| `\|SCOPE,kind[,x,y,w,h]` | the sound drawn on the V9990: 1 waves, 2 spectrum, 3 both, 0 off (below) |

| Coprocessor command | Operands | Result |
| --- | --- | --- |
| &82 SONG_PLAY | address (3), length (3; 0: what SONG_SPACE gave room for) | 1 byte: 0 playing, 1 not a file it knows |
| &83 SONG_STOP | | |
| &84 SONG_STATUS | | 38 bytes: playing, kind, position, length, seconds (2), title (32) |
| &85 INFLATE | from (3), length (3), to (3) | 3 bytes: the size unpacked (0: not a gzip file). Its tables use the 1.6K below &380000 |
| &86 SONG_SPACE | n (2), more (1) | 3 bytes: where to MEM_WRITE the next n bytes (0: no room) |
| &87 SCOPE | kind, x, y, w, h (2 each; w 0: the viewport) | |

A song's file is in card memory from &100000 and must stay there while it plays: a program that puts its own things
there (the 3D Z-buffer at &280000, say) and a big song can meet.

**The scope** (`|GFX:|SCOPE,3`): the card draws the sound on the HDMI screen by itself, at every picture, and the CPC has nothing
to do. Kind 1 is the wave of each channel that plays, in a grid that follows them (FM blue, the OPL4's samples orange, the
CPC's own three yellow, PlayCity's six pink); a channel goes after three seconds of silence. Kind 2 is the spectrum of it
all, 40 Hz to 11 kHz; kind 3 both. A song's name and time are on top. It works with any music the card can hear, not just songs, at 8 or 16
bits a dot. It takes 3-4 ms of core 0 a picture (measured on the card) and 1% of core 1 (up to 24 channels at once). Its
samples are kept in the texture copy's SRAM, so a textured drawing stops it, as `|GFX` and `|SCOPE,0` do. It stays in the picture it was
turned on in: after `SURFACE` that is card memory, and it goes on there whatever is drawn elsewhere, `DRAW_RESET` included, until kind 0 or until that
window's slot is given back (2.12). The same `SCOPE` sent again changes nothing, so a program can repeat it to be sure.

`music.dsk` (`RUN"MUSIC"`) is the player with one original tune (`examples/ultraboost/tools/opltune.py`); keys 1, 2, 3 and 0 choose what HDMI shows. Each folder of `examples/ultraboost/songs/` with
your own MOD, VGM or VGZ files makes a disc `music_<folder>.dsk`; the folder does not go in the repository. Two such
discs are here, `music_adlib.dsk` and `music_elekfunk.dsk`: their tunes belong to their authors (THIRD_PARTY.md).

What it costs on core 1 (measured on the card): a MOD 14-15%, an AdLib tune 14%, the wave ROM's instruments 15%, all 36
operators 20%, all 24 sample channels 28-33%, everything at once 41%. With everything at its busiest, a PlayCity
tune and the 3D world together, some samples come out late.

## The start-up screen on HDMI

From power-on the HDMI output shows the ULTRABOOST start-up screen instead of the V9990's (still
empty) picture: black; after 1.2 s the mascot runs across from the left at the
logo's height (six frames, 70 ms each, speed streaks trailing), the ULTRABOOST logo appearing
behind him, and out at the right, leaving the logo and "V9990 · COPROCESSOR · HDMI". It stays
through the CPC's start-up and BASIC; the first write to the V9990's ports or the first
coprocessor command (`|GFX`, a game, `|SCREEN`...) ends it, and the V9990's own picture is shown
from then on.

It is drawn a row at a time in place of the V9990's rows (`splash.c`, called from
`v9990_render_row`), so the card's DVI and the emulator's HDMI view (`--hdmi-shot`) show the
same; its time is the card's clock from power-on. The art (`splash_art.c`, 250 KB in flash, none
in SRAM) is made by `firmware/splash/make_splash.py`: the run cut from the run sheet in
`downloads/` (its black background taken away by a flood fill from the edges, so the black
outlines stay), the logo drawn in Impact, slanted, in solid bands yellow to orange with a dark rim and
shadow, the line under it in Segoe UI Bold, all drawn four times the size and shrunk by averaging
(smooth edges, blended into the black by a 4 x 4 ordered dither), both halved in height (each frame-buffer row is shown twice) and turned into RGB332 (red 3
bits at the top, green 3, blue 2), magenta the see-through key. There are two sets of it, picked by
the picture's shape (`|ASPECT`, setting 1): 16:9 as drawn, and for 4:3 (and exact dots) a third
wider, then all of it 0.9 to fit, since a 4:3 screen shows the frame buffer's dots a quarter
narrower than 16:9 does. A start-up jingle plays with it on HDMI sound (see "Sound on HDMI").

## The CPC's own screen on HDMI

The card's HDMI output shows the CPC's own screen from power-on, and again after each CPC reset.
`|SCREEN,0` puts the V9990's picture there, `|SCREEN,1` the CPC's again (`|SCREEN,1,1` at
640x480, `|SCREEN,1,2` at 800x600; the output chosen is kept through a reset): one monitor for both, switched from BASIC
or machine code. In the emulator the GFX9000 monitor is the card's HDMI output, so it shows the
card's picture of the CPC's screen until `|SCREEN,0` (beside, in its window, or on the main screen
with the monitor on "switch"). `--hdmi-shot` saves what the HDMI shows; `--v9990-shot` saves the
V9990's own picture, whichever is shown.

The expansion port carries no video and no syncs, so the card runs its own CRTC and Gate Array
(`cpcvid.c`), a microsecond (one character) at a time, in step with the CPC's, and records each
line as the CPC's monitor would show it. Rasters, mode splits, split screens ("rupture": several
CRTC frames to a picture), hardware scrolling, R1/R2/R6 tricks and overscan come out where the CPC
made them.

- **What it is fed, each with its time** (TIMER1, 12 MHz from the crystal, copied by DMA as each
  bus record lands: `bus.c`'s rings have a time ring beside them):
  - every Z80 write: memory writes into a copy of the CPC's 64K in PSRAM (&580000), as the 6128's
    banking places them (&7Fxx %11xxxccc; a 464 has no banking, and a 464 program that writes
    those is rare); the Gate Array (&7Fxx: pen, ink, border, mode), the CRTC (&BCxx, &BDxx) and the
    Plus's ASIC (unlock, RMR2, its palette at &6400-&643F: 12-bit colours, exact);
  - each /INT the Gate Array raises (a falling edge on GPIO 38 the card didn't make: a GPIO
    interrupt on core 1). The Gate Array raises it a microsecond after an HSYNC ends, so it says
    where the CRTC is in the line;
  - each read of the PPI's port B (&F5xx, in the event ring): bit 0 is the VSYNC. The firmware's
    interrupt handler reads it at every interrupt, and programs that wait for the frame poll it,
    so it says where the CRTC is in the frame.
- **Keeping in step:** the Z80's bus cycles keep a fixed place in the CPC's microsecond (the Gate
  Array's wait states), so the memory writes hold the card's clock to the CPC's between interrupts
  and measure the two crystals' difference (the console's `cpcvid` shows it in ppm). The first /INT
  puts the model's line timing where the CPC's is, and each one after checks it (a difference of a
  microsecond or two is put right); the first PPI read in the VSYNC puts its frame timing there
  (the interrupt two HSYNCs into the VSYNC says which line). An /INT edge counts only within
  100 ms of a CPC write (a running CPC writes all the time; with no CPC the /INT pin floats, and on
  the card it caught about 50 edges a second). Core 1 takes the three streams in time
  order 100 us behind the bus (by then each has what came before), and runs the model up to there.
- **The model:** the CRTC's counters (C0, C4, C9, the adjust lines), the next row's address latched
  at C0 = R1, the start address at each frame (and on every line of row 0: the UM6845R, type 1),
  HSYNC and VSYNC widths for the CRTC type (`crtc n` on the console; 1 to start with), an R7 write
  that equals C4 starting the VSYNC at once; the Gate Array's mode taken 6 us into the HSYNC (or at
  its end if sooner), its 26 black lines from the VSYNC, black during the HSYNC; an ink change from
  dot 7 of the character before the one the CRTC is on (the Gate Array shows a character a
  microsecond after the CRTC addresses it). The monitor: a line from each HSYNC, the picture 768 x
  288 CPC dots from 14 characters after the HSYNC starts (the usual HSYNC's end) and 28 lines after the
  VSYNC starts (the usual screen in the middle, 64 dots and 44 lines of border). After the frame's last line, the
  next VSYNC's lines are black.
- **The frame store:** each line is 48 characters (the two screen bytes, or border, or black) and
  the colour and mode changes made in it, to the dot; 3 frames (one being recorded, the newest,
  the one on the output: no tearing; the HDMI's 50.00 Hz against the CPC's 50.08 shows a frame
  twice every 12 s), in the V9990's frame buffer, which is lent while the CPC's screen is shown
  (the V9990's picture is drawn again after). The DVI interrupt draws each line from them.
- **Not done:** Plus sprites, the Plus's split screen and soft scroll; interlace (R8); R8's
  display skew; a mode change landing on the Gate Array's own microsecond. A program that keeps
  interrupts off and never reads the VSYNC keeps the timing it had (the clocks stay together to
  well under a microsecond a second). If the card restarts on its own (a USB flash), the screen
  copy fills in as the CPC redraws it.
- **Tested in the emulator** (its hooks give each write, /INT edge and port B read with the
  microsecond it happened; `CPCSE_UB_PPM`, `CPCSE_UB_JITTER`, `CPCSE_UB_PHASE` and
  `CPCSE_UB_OFFSET` make the card's clock run fast or slow, wander and start out of step, as the
  card's crystal and latencies would): `scratch/t/cv.py` puts the emulator's own picture beside
  the card's and compares them dot for dot (colours to the CPC's three levels, the emulator's
  blurred edges left out). A raster bar program (a border colour every line), a rupture (two
  CRTC frames a picture, two screen addresses), a 32K overscan screen, BASIC, and two real
  programs (Return Home's overscan title, Starion's split-mode screen): 0 dots different, also at
  150 ppm, 3 ticks of jitter and 5 ms out of step (it finds the line from the first /INT and the
  frame from the first PPI read). A test that changes the mode every 24 lines differs on two
  lines (a mode change at a character row's start). `scratch/t/cpcab.py` (the 64K copy byte for
  byte, the picture against `refcpc.py`'s from the CRTC's rules) and `plustest.py` (the Plus's
  palette) pass. Not yet run on the card with a CPC (core 1's share is the console's `cpcvid`).
  The console's `cpctest` draws a test picture through the same path on a bare module, and
  `screen` switches the output.

## Memory

| SRAM (512 KB) | |
|---|---|
| ROM slots (2) | 32 KB |
| the second place (`engine.h`): the 3D world and the matrix maths, with the texture being drawn (`texv`, 16 KB); then the OPL4's code, tables and channels | 76 KB |
| the V9990's VRAM, the first 64K of each half (VRAM0 and VRAM1): both B1 pages, page 0 of the 512-wide modes | 128 KB |
| DVI frame buffer (the CPC's line buffers borrow its start; its last 66 KB are the engine's place, `engine.h`) | 150 KB |
| bus rings, read table, queues, line buffers, the console's cells, code run from SRAM (the drawing loops, the maths engine, the double and float routines, every command's start): the rest of .data and .bss | about 108 KB |
| the record rings with their times: events 512, writes 512 (the CPC's screen copy) | 7 KB |
| heap (V9990 object, USB) | 6 KB, 4.5 KB of it used (the console's `info` shows it; under about 4.5 KB the card never comes up on USB) |

The V9990's VRAM is split (`V9990Vram` in `v9990_core.h`): physical addresses 0-&FFFF and
&40000-&4FFFF (the first 64K of each half) are in SRAM, the rest in PSRAM. Every access goes through
the one mapping (the V9990 core, the coprocessor's `fd_at`, card memory's `mem_ptr`), and a picture
row never crosses the 64K line, so runs stay runs. `emulator-tests/test_vramsplit.cpp` checks the
split against one block (3.4 million reads, dots and DVI lines).

PSRAM (8 MB): V9990 VRAM at 0 (the rest of it, above), then the coprocessor's Z-buffer (&280000) and textures (&300000)
by default, fonts 1-7 (&380000), sprite shapes (&400000), what each moving object hides
(&440000 for V9990 page 0, &450000 for page 1), the sprite masks (&480000) and the 3D
models (&4C0000), their faces' texture corners (&4C8000), the texture slots (&520000, 16K each),
the copy of the CPC's 64K (&580000), the 3D world's vertices (&600000), faces (&610000), sky
colours and colour sets (&620000) and paths (&630000), the console's cells (&640000), what the 3D part holds while its SRAM is lent (&660000), and while the
console's `wprof` / `bprof` run, the profiler's samples (&700000). The OPL4's
sample RAM (1.5 MB) is at &680000-&7FFFFF: the profilers write over its samples.

## Timing

At 252 MHz (4 ns a cycle), estimated. Measure /ROMEN to D0 and /IORQ to D0 on the first board.

| Path | Card | Z80 budget |
|---|---|---|
| ROM read (opcode fetch, the worst case) | about 23 cycles, **about 95 ns** from /ROMEN low | about 240 ns (/MREQ low to the T3 sample, less GA and setup delays) |
| I/O read | about 38 cycles, **about 150 ns** from /IORQ low | about 490 ns |
| ROMDIS after A15 changes | 2 sync + loop of 5, under 30 ns | A15 is valid at T1; /ROMEN falls about 150 ns later |
| Release D0-D7 after /ROMEN or /IORQ high | about 30 ns | |

At the rated 150 MHz the ROM path is about 155 ns, which still fits. The clock must be a whole
multiple of 48 MHz (USB divides from it; the DVI has the USB PLL): 384 MHz (the core at 1.30 V)
is the default now. The estimates above are for 252 MHz; at 384 the PIO paths take two thirds of
the time. (Until the HDMI change it was 378 MHz, a multiple of 126 for the DVI: the measured
figures below are at 378.)

Core 1 must handle a ROM select before the first read of the new ROM. CPC firmware switches ROMs
from RAM code (`KL ROM SELECT` and the far-call code), so there are several us. The handlers on
core 1 must stay short; long work goes to core 0.

### Measured on the RP2350 (the Waveshare module on USB, 2026-11-26)

The USB console's `bench` times every kind of coprocessor command on the card itself, with the
work each did; `load` shows how core 0 shares its time; `memspeed` times the memories. The full
table is `emulator-tests/ref/bench_rp2350.txt`. The first figures, then after the speed-ups at
252 MHz, then at 378 MHz (the clock now):

| | First | Faster, 252 MHz | 378 MHz |
|---|---|---|---|
| NOP / MUL16S (a command's own cost) | 0.7 / 1.0 us | 0.9 / 2.3 us | 1.3 / 1.5 us |
| Maths engine: VADD / MMUL / MINV | 8 / 66 / 103 us | 6 / 36 / 59 us | **4.0 / 24 / 39 us** |
| `\|MXFORMN` / `\|MPROJ` | 10.7 / 8.0 us a point | 7.7 / 7.5 us | **5.0 / 4.9 us** |
| `\|GCLS` (256 x 212) | 74 ms | 1.4 ms | **1.2 ms** |
| A 100 x 100 box / a big flat triangle | 13.5 / 28 ms | 0.36 / 0.75 ms | **0.29 / 0.60 ms** |
| A line of 100 dots | 139 us | 59 us | **41 us** |
| A lit solid cube 100 dots across: V9990 / CPC canvas | 10.9 / 6.0 ms | 1.1 / 2.4 ms | **0.82 / 1.6 ms** |
| The same, textured (perspective correct) | 14.3 ms | 4.3 ms | **2.9 ms** |
| A big perspective-textured triangle | 22.6 ms | 5.6 ms | **3.7 ms** |
| Z-buffer clear (256 x 212) | 23.6 ms | 2.2 ms | **2.0 ms** |
| A DVI line with `\|GFX`'s picture on / off | 251 / 59 us | 50 / 4 us | **36 / 2.9 us** |

How (all on the card, the results the same to the byte: see below):

- **Dots straight into VRAM.** In a bit-map mode with all 512K, the coprocessor works out the
  VRAM address itself (`fd_resolve`, once a command) instead of going through the V9990 core a dot
  at a time, and needs no lock (everything that draws there runs on core 0). An 8-bit span is two
  runs, the even dots in VRAM0 and the odd in VRAM1, written a word at a time; a textured span is
  built in SRAM, then written the same way.
- **PSRAM uncached.** Measured (`memspeed`): the XIP cache hardly helps the PSRAM (each 8-byte
  line is its own transfer; a write reads its line first) and every PSRAM byte through it pushes
  code out. Through the uncached alias with 32-bit words: reads 23 ns a byte, writes 22. So all
  PSRAM use goes through that one alias (`psram_base()`), and nothing can see a stale copy.
- **The flash at 96 MHz** (a quarter of 384): every code fetch the cache misses is a flash read. It ran at 128 until 2026-12-31,
  inside its data sheet's 133, but about once in 100 MB of short reads mixed with PSRAM traffic one bit came wrong, always the same
  column. At 96 none came in 1.7 GB, and commands take 0.6 % longer. The console's `soak 3` tests it.
- **The texture being drawn copied to SRAM** (up to 64 x 64; a texel read at random from PSRAM is
  about 200 ns), the Z-buffer read 16 bits at a time, the CPC canvas a byte at a time per span,
  the maths engine's reals put together from the IEEE bits (not frexp/ldexp), and the hot loops in
  SRAM.
- **384 MHz at 1.30 V** (378 until the HDMI change; the same voltage, measured stable: the bench, the
  PSRAM test, restarts). 1.30 V is also the least that works: lowered live to 1.25 V (console
  `vcore 1250`), core 1 hard-faults within about 3 s, twice out of twice. Chip temperature 50-56 C
  on the bare board. `vstress s` checks core 0's own integer, PSRAM and double work against a
  reference taken at the start-up voltage.
- **336 MHz** (cmake `-DUB_SYS_CLOCK_KHZ=336000 -DUB_VCORE_MV=1250`, in its own build folder):
  clean at 1.25 and 1.20 V, a hard fault on core 0 at 1.15 V, so 1.25 V keeps a 50 mV step in
  hand that 384 MHz does not have. Measured after 2 minutes of `vstress`: 52 C against 56 C at
  384 MHz / 1.30 V, and 13% less work done. Kept as the fallback for a card (or a hot case) that
  is not stable at 384. Earlier:
- **378 MHz at 1.30 V**, the most the RP2350's regulator gives without unlocking its limit (the
  chip is rated 150 MHz: this is an overclock). The clock must be a whole multiple of 126 MHz for
  DVI; 504 MHz (x4) would need the limit unlocked and more voltage. Measured: 47 C under the
  bench, the PSRAM test clean, 5 of 5 warm restarts fine. The clock goes up with the flash slowed
  first (/4), then the flash and PSRAM get their own timing for it.

**Core 0 when the picture is still.** The DVI drawer draws only while the picture changes: every
write that can change it (the CPC's V9990 ports on core 1, the coprocessor's drawing and register
or palette changes, the V9990's own command engine while it runs, a queued scroll or flip) bumps a
counter, and when it has not moved since the last picture started, the frame buffer is already
right and the drawer stops (interlaced modes keep drawing: their fields differ). The V9990's
clock is stepped every 16 us rather than every pass (more often while one of its commands runs).
Measured with a still picture: the main loop goes round about 930,000 times a second, so a
coprocessor command starts within about a microsecond (it waited for the line being drawn: up
to 36 us, 18 on average). While the picture changes nothing is different. The emulator's timing
model does the same. (On the bare module, with nothing on the expansion port, the /RESET input
floated and caught 50 Hz hum: 50 "resets" a second, each clearing the V9990. Since 2026-12-11
/RESET, /INT, /ROMEN, /IORQ, /RD and /WR have the pads' weak pull-ups, and /RESET must be low for
20 us on end: on the card /IORQ, /RD, /WR and /INT, which toggled 100 times a second with no CPC,
are steady.)

**The start-up logo's flicker** (2026-12-11, the first time the card drove a real monitor): each
row of the start-up screen was painted straight into the frame buffer being shown, the background
first and then the logo, over and over even once the logo was at rest (90 % of core 0), so the
scan-out caught rows with no logo yet. A row is now made apart and put in whole, and the finished
logo is not drawn again (a drawer step 15.3 us -> 0.35). Confirmed on the monitor. The console's
`dvitest` shows a still picture nothing redraws, to tell the firmware's flicker from the signal's.

**The picture in SRAM.** Both B1 pages now live in SRAM (the ROM slots went from 16 to 3 for it, and to 2 for the OPL4),
so drawing and the DVI lines no longer wait on the PSRAM. At 378 MHz: `|GCLS` 1.2 ms -> **0.30 ms**,
a 100 x 100 box 0.29 -> **0.12 ms**, a big flat triangle 0.60 -> **0.25 ms**, the lit solid cube 0.82
-> **0.59 ms**, a BLIT 3.6 -> **2.3 ms**, a B1 picture's DVI line 36 -> **24.6 us** (a whole picture
5.9 ms: about 170 a second; the console's `dvitime`). Textured drawing is mostly arithmetic now
(the cube 2.6 ms).

**DMA for the PSRAM.** Measured (`memspeed`): a DMA channel fills PSRAM at 17.7 ns a byte and
copies it to SRAM at 19.9 (the CPU: 21.8 and 22.9). Hardly faster -- the PSRAM's QSPI bus is the
limit, a transfer a word whoever asks -- but the CPU can go on meanwhile. So (`hal_dma_*`, one
low-priority channel, the CPC bus engine's channels first):
- the Z-buffer clear is started by DMA and the command returns (2.0 -> 1.8 ms, and nothing
  waits for it); anything that then looks at that card memory waits for it first (`mem_ptr`, which
  every card memory access outside VRAM goes through). The bench checks it: a Z-tested triangle
  straight after the clear draws all of its 20,823 dots;
- the texture copy into SRAM is a DMA.

**The Z-buffer cleared where it was written.** The Z-tested drawing (dot by dot or a span at a
time) keeps the rectangle of the Z-buffer it wrote since the last clear, and `ZBUF_CLEAR` clears
just that: whole rows by one DMA, or each row's part by a DMA of its own when that writes less.
The rest still holds 0xFFFF. It clears all of it as before the first time, after the Z-buffer's
address or the viewport changes, after card memory over it is written any other way
(`MEM_WRITE`, the CPC), and for a Z-buffer in VRAM, in the coprocessor's own areas or under the
v7 texture. The emulator checks it against its slow dots (every clear a full one): frames of
near then far triangles over the same place come out the same (and differ with the partial
clear turned off). On the card (the bench's "Z frame" cases, a clear then one Z-tested
triangle): a 60x60 triangle 2.57 -> 0.92 ms a frame, a triangle over most of the screen
10.95 -> 10.17 ms (its rows are most of the Z-buffer anyway).

**The Z-buffer a span at a time.** A Z-tested span reads its Z values from PSRAM once, as words,
tests them in SRAM (dot by dot, as before) and writes back the part that changed: a Z-tested
triangle 9.6 -> **3.0 ms**. The same pictures as before, to the byte (`scratch/t/ztest.py`: two
triangles through each other and a textured one, both ways).

**v7's textured triangles** (`TRI_TEXTURED`, `TRI_TEXTURED_Z`, `SPAN_DRAW`, `BILLBOARD`). The
texture at the CPC's texture address is copied to 16 KB of SRAM (`texv`, shared with the slot textures' copy) the first time a
span reads it, and kept while its address and size (`TEX_SIZE`) stay the same. It is dropped when
anything writes there: `MEM_WRITE`, `ZBUF_CLEAR`, any other coprocessor write into it, or the
console's memory tests. It isn't copied when it's bigger than 16 KB (128 x 64 texels), when it's in
VRAM, when it overlaps the coprocessor's own areas (&380000-&55FFFF) or when it overlaps the
Z-buffer; then it's read from PSRAM as before. Each span is built in SRAM and written as runs (a
Z-hidden dot ends a run), with the divide each dot needed replaced by an exact stepped one. A big
textured triangle went from 15.1 to **2.2 ms**. The pictures are the same to the byte
(`scratch/t/txtest.py`: the first copy, a write into the texture, a new size, a new address, a write
elsewhere, back to the first; triangles with and without Z, `SPAN_DRAW` and `BILLBOARD`, both ways).

**The maths from SRAM.** Adding the texture buffer moved the code in flash about, and some maths
commands got slower (VM_VNORM 4.8 -> 11.2 us, VM_MEULER 32 -> 39): the bench now counts the flash
cache's misses for each command (the last column), and they showed it -- 6 to 83 misses a call in
a tight loop, cache conflicts that come and go with where the linker happens to put things. So
what every maths command runs is in SRAM now, where layout can't matter: the maths engine
(`vmath_run` and its helpers), the SDK's double and float routines (`PICO_DOUBLE_IN_RAM`,
`PICO_FLOAT_IN_RAM`), v7's integer and 16.16 commands with the small frequent ones (`exec_quick`,
out of the 41K `execute`), and every command's start (`execute`, `resolve_viewport` and what it
asks the V9990 and the card memory). `floor` became `floor_x` (from the bits, in SRAM; the same as
`floor` on 25 million values, `scratch/t/floortest.c`). The room came from the two texture copies
sharing one buffer and the rarely used buffers borrowing it (`copro_scratch`: saving a font, the
console's memory tests). Against the bench before the texture work: every maths command the same
or quicker, VM_MINV 51.7 -> **34.6 us**, VM_QSLERP 25.5 -> **15.4**, VM_MPERSP 12.4 -> **10.7**,
VM_VLEN 7.0 -> **3.4**; about 0 misses a call on all of them.

**And the drawing commands.** Moving code to SRAM has its own trap: a call from flash to SRAM goes
through a long-jump stub, and a function given its own SRAM section usually isn't inlined. So
`mem_ptr` (every card memory access) and the operand and result readers (`a8`... `res8`...) are
inlined everywhere again, the card memory's place is read once, a table (`is_quick`) sends each
command straight to `exec_quick` or the big switch, and the dot-at-a-time shapes' loops (`vline`,
the rectangle's sides, `circle`) and `span_flat` run from SRAM, so each dot is a direct call.
Against the bench before the texture work: no command more than 3% slower in two runs, and VLINE,
RECT and CIRCLE about 2% quicker.

**Timings that stay put.** The same commands' times moved up to 3% from build to build with no
change to their code. Two causes, both fixed:
- The SDK served the USB console from a 1 ms interrupt (TinyUSB, in flash), which landed in the
  middle of commands and pushed their code out of the flash cache. Now the main loop calls
  `tud_task()` between commands (every 1 ms when idle, every 10 ms at worst;
  `PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=0`; safe mode and the start-up fault blinker call it
  themselves). The background misses went (MODEL solid on the canvas 8.1 -> 1.2 a call), though
  that was worth only about 0.1% of time.
- The real one: where the hot loops sit in SRAM. A test build with 56 bytes of padding in front of
  the coprocessor's code (`UB_LAYOUT_PAD`, in `v9990_port.cpp`) and nothing else moved fills and
  lines by up to 1.9%, against 0.36% between two runs of one build. With every function in the
  hot files on a 32-byte boundary and every loop on 16 (`-falign-functions=32 -falign-loops=16`,
  `firmware/CMakeLists.txt`), the same test moves nothing more than 0.19% (mean 0.03%). Of the
  settings tried (functions on 32 or 64; loops on none, 16 or 32) this one was best: fills,
  TRI_PERSP and TRI_FLAT up to 3% quicker than before, CPC_RECT +2.8% and the canvas solid model
  +2.6% the dearest, VM_MPROJ and VM_MEULER +2% under every setting.

Found on the way, a start-up hang: `psram_init` set the PSRAM's timing while the QMI was in direct
mode, and that asks `clock_get_hz`, which is in flash. Nothing may run from flash then; it worked
only while that code happened to be in the XIP cache. A build where it wasn't hung at the PSRAM
stage (safe mode caught it) and left the chip mid-command. The timing is now set after direct mode.

A fix found on the way: `TRI_TEXTURED_Z` waited for 30 operand bytes, but its format is 24 (x, y, z
as words and u, v as bytes, for each of three corners). A CPC sending 24 bytes had the command
dropped by the next opcode.

**Proved the same.** The emulator can draw the old way (`CPCSE_ULTRABOOST_SLOWDOTS=1`); every disc
program run both ways gives the same screenshots to the byte (106 of them,
`scratch/ab.sh`). `emulator-tests/test_reals.c` checks the reals (6 million values) and
`test_fastline.cpp` the DVI line drawer (261,120 lines).

**The DVI picture.** Core 0 draws the picture a line at a time from the V9990's VRAM (in
PSRAM). At first that took **251 us a line** with `|GFX`'s B1 picture on: core 0 managed about
3,900 lines a second, so the picture changed only about 16 times a second. The line drawer for
the bit-map modes (`V9990::renderLine332`) now reads the image row once, as two runs (VRAM0's
even bytes, VRAM1's odd), looks each dot up in an RGB332 colour table kept between lines, and
writes each visible dot over the 2-3 output dots it covers. It runs from SRAM: the XIP cache is
shared with the PSRAM, so code in flash kept being pushed out by the very VRAM it read, and GCC
had turned its little fill loops into calls to the library's memset, in flash. Now **49.8 us a
line** (about 18,600 a second: the full 60 pictures a second, with time over), and 4 us a line
with the display off. It gives exactly what the old path gave (`emulator-tests/test_fastline.cpp`:
261,120 lines over every bit-map mode, depth, colour mode, scroll, adjust and interlace, 0 dots
different); P1/P2, YJK/YUV, 16 bits a dot and the cursors still take the old path.

**The emulator runs the card at this pace.** `copro.c`'s timing model (`UB_TIMING_MODEL`, on in
the emulator's build) charges each command the time `copro_timing.h` gives it. That file is
fitted from the bench by `emulator-tests/fit_timing.py` (every command the card has, 141 of them,
measured on the card again on 2027-01-01; base cost + cost a dot of each kind, a
canvas byte, a memory byte, a texel; within 11 % of every bench case). The coprocessor stays BUSY,
with its results held back, until the card would have finished. A command that finds the card
idle first waits half a DVI line, and pictures finish only as fast as the lines core 0 has left
make them. HDMI's share of core 0 is the one measured for the picture shown (`tm_dvi_share`: 11 % for 256 colours, 25 % SymbOS's desktop,
31 % with 32768-colour windows, 43 % the CPC's screen).

The card's **V9990** has the real card's time too (2027-01-01; before, the emulator gave its commands a real V9990's, and hid that the
card was slow). `v9990_timing.h` holds what each command costs, how much longer it takes under each picture, and how long core 1 takes
over an access: a byte read by the CPC too early is the old one, as on the card. It is within 1 % of `vbench` on the desktop for most
commands and 20 % at worst with other pictures. `emulator-tests/bench_v9990.py` measures the card, `emulator-tests/fit_v9990.py` writes the file. The
emulator's own GFX9000 (`--gfx9000`) keeps a real V9990's times.
`CPCSE_ULTRABOOST_FAST=1` gives the old instant card. The 3D world's commands and the
fractal rows have costs of their own in `copro.c` (`tm_cost`, `TM_FRACTAL_ROW_US`), fitted from
`wbench` and `fbench`.

**The 3D code in flash is one block** (`UB_NEAR` in copro.c, `ld/default_text_excludes.incl`). The flash cache is two ways of
8K, so functions 8K apart share its lines. In one build `w_poly`, `w_lut`, `w_draw_fc` and `texs_fast` did, and `W_DRAW` was 9 to
75 % slower with no change in its code (measured 2026-12-25). Run `wbench` after a change to the firmware.

**Benching and profiling on the card** (the USB console, `hardware/tools/ubcon.ps1`):
`bench` (every command, the timing model's source: save it as `emulator-tests/ref/bench_rp2350.txt`
and run `fit_timing.py`), `wbench` (the 3D world, four views), `fbench` (the five fractals at 64 and
256 iterations). `bprof` and `wprof` run `bench` / `wbench` under a sampling profiler: SysTick on
core 0 every 19,200 cycles (20 kHz) keeps the interrupted PC, and the PCs are counted and printed
(`P address count`); `wprof 1`-`4` profiles `W_DRAW` alone in one view, 40 times.
`hardware/tools/prof.py profile.txt [elf] [func|line]` names them by function or source line
(`arm-none-eabi-addr2line`). The 2026-12-07 speed-ups were found this way:

| bench (us) | before | after | |
|---|---|---|---|
| GFX_VLINE 200 | 47.8 | 5.2 | 9.2x |
| GFX_RECT 100x100 | 50.6 | 7.8 | 6.5x |
| GFX_BLIT 64x64 | 1,481 | 246 | 6.0x |
| TEX_GRAB 64x64 | 796 | 240 | 3.3x |
| a frame of ZBUF_CLEAR + a big TRI_FLAT_Z | 10,192 | 3,455 | 2.9x |
| a frame of ZBUF_CLEAR + a 60x60 TRI_FLAT_Z | 923 | 360 | 2.6x |
| GFX_TRI big | 117.7 | 94.2 | 1.25x |
| GFX_LINE 250 | 51.1 | 41.2 | 1.24x |
| MODEL wire 100 | 216 | 182 | 1.19x |
| the Mandelbrot set, 64 iterations (fbench) | 67,855 | 35,361 | 1.9x |
| GFX_SPRITE 32x32 | 696 | 161 | 4.3x |
| CON_SET on (the console's screen cleared) | 34,537 | 7,639 | 4.5x |
| CON_CHAR | 20.3 | 9.2 | 2.2x |
| CON_SCROLL 40x25 | 19,057 | 7,495 | 2.5x |
| CANVAS_DIRTY, the whole 16K changed | 1,165 | 51 | 23x |
| W_RAY against 1024 faces | 3,878 | 1,652 | 2.3x |
| W_LINES 8, mostly off the picture | 3,465 | (only the part in view is stepped) | |

**Every command is measured.** `bench` (212 cases, about 7 minutes; `hardware/tools/ubstream.ps1 -Cmd bench -Out bench.txt` keeps all of it) times every command the
card has: the second part (`bench_rest`, `bench_world_rest`; `bench2` runs just those) covers the
small maths, the canvas, `GFX_SCROLL`/`SPRITE`/`DBUF`, the v7 3D commands, fonts (`FONT_SAVE` once:
a flash erase and write, 49 ms), sprites and moving objects, the fractals' commands, the models' set-up,
P1's tiles and hardware sprites (the V9990 put in P1 as `|PMODE` does), the
text console (B3, as `|GCON`), and the 3D world's set-up, paths, billboards, rays, projections,
batches, particles and lines. Each case prints its name first (`~name`, also kept in card memory:
after a hang `lastcase` names it). Not benched: `SCREEN` and `GFX_FLIP` (they switch the HDMI output
and wait for the next picture, which only the main loop steps; the emulator models the wait).

Where a command's time is not dots and bytes, `copro.c`'s `tm_cost` has its own formula from the
bench: `W_RAY` (1.6 us a face), `W_LINES` (1.36 us a
dot), `W_PARTS` (3.9 us a particle more) and `W_MODELS` (70 us a model more). The table fits every
other case within 12.5 %.

How: a column steps straight through VRAM (`col_out`), a block is read and written a row at a time
(`row_get`, `row_put`; `GFX_SPRITE` too), the console's cells are written two dots a byte and its
screen cleared a line at a time, `CANVAS_DIRTY` goes through its map a word (32 bytes) at a time,
`GFX_DBUF`'s page copy a line at a time, `W_RAY` reads faces and vertices as `W_DRAW` does, `W_LINES`
is clipped to the picture before it is stepped, a Z-tested flat span steps its Z values exactly (no divide a dot) and
writes runs, the drawing state every dot reads is one struct (`ub_hs`: the build puts each
global in a section of its own, an address to load for each), and the lazy Z-buffer clear (see
"The 3D world"). One case got slower: a Z-tested triangle drawn over itself, where every dot
fails, 3,086 -> 3,571 us. The pictures are the same as before (the disc's 53 programs, the Z,
texture, list, canvas and screen tests: identical, or only animated further on at the faster
pace).

### Found on the first hardware run

- **PSRAM after a warm reset:** a reset that keeps the power (the watchdog, BOOTSEL, a flash) left
  the PSRAM in QPI mode, and at 252 MHz no command brought it back (at 150 MHz every one did).
  The PSRAM is now found and set up at the start-up clock, then retimed for 252 MHz; its select
  (GPIO47) is driven high first thing, so it never floats. 10 of 10 warm restarts find it.
- **Core 0's stack:** 2 KB overran into core 1's stack when drawing solid models (about 2.5 KB of
  arrays), and core 1 crashed. Those arrays are now static (core 0 only), and core 0 has 4 KB.
- **Safe mode:** each start-up stage is noted in a watchdog scratch register. A hard fault
  (either core) or a hang (a 4 s watchdog) restarts into a USB-only console that says where it
  stopped (with the fault's PC, LR and fault registers) and takes `boot` (BOOTSEL) or `run`. So a
  crashing firmware never needs the BOOTSEL button.

## Firmware layout

```
firmware/
  CMakeLists.txt, pico_sdk_import.cmake
  boards/ultraboost_core2350b.h   RP2350B board file (48 GPIO, LED 39, PSRAM CS 47)
  cmake/embed_roms.cmake          roms/*.rom -> roms_builtin.c
  roms/                           built-in ROM images (NN_name.rom)
  src/pins.h                      the pin plan
  src/bus.pio                     the six state machines
  src/bus.c / .h                  PIO + DMA set-up, event rings, read table, ROM switch
  src/rom.c / .h                  slots, ROM map, ROM manager ports
  src/devices.c / .h              event dispatch, test/ID ports, /RESET, /INT
  src/v9990_core.cpp / .h         the V9990 (shared with the emulator)
  src/v9990_port.cpp / .h         the V9990 behind the bus (staging, lock, render)
  src/copro.c / .h                the coprocessor
  src/psram.c / .h                PSRAM init (QMI CS1)
  src/dvi.c / .h                  HSTX DVI out, frame buffer, HDMI's sound packets
  src/engine.c / .h               the engines: loads one from flash into the frame buffer's end; the 3D part's and the OPL4's place, lent and brought back
  src/sound.c / .h                the CPC's AY, PlayCity, the mix (core 1)
  src/opl4.c / .h, opl4io.c / .h  the OPL4: its sound; its ports, timers and write queue
  src/song.c / .h                 the song player (MOD, VGM, gzip)
  src/scope.c / .h, copro_scope.inc  the scope: each channel's samples copied; the waves and the spectrum drawn
  yrw801_uf2.py                   puts your own YRW801 sample ROM on the card
  src/cpcbus.c / .h               the card in control of the CPC's bus: jobs, holds, their rules
  src/hal_bus.c                   the same, the pins
  src/hal.h, hal_pico.c           pins, clock, lock, card memory (the emulator has its own)
  src/ub_port.h                   builds on the card or the PC
  src/main.c                      clocks; core 0 = V9990 clock, coprocessor, DVI; core 1 = bus
```

## Build

pico-sdk 2.3.1 is in `F:\pico\pico-sdk`. The Arm GCC 10.3 from the old Pico installer works.

```
set PATH=C:\Program Files\Raspberry Pi\Pico SDK v1.5.1\gcc-arm-none-eabi\bin;%PATH%
cd firmware
cmake -B build -G Ninja -DPICO_SDK_PATH=F:/pico/pico-sdk
cmake --build build
```

Copy `build/ultraboost.uf2` to the module in BOOTSEL mode.

## The Ultraboost ROM (CPC side)

`examples/ultraboost/ultraboost_rom.asm` is the card's own background ROM, built into the firmware as ROM 5
(`firmware/roms/05_ultraboost.rom`). ROM 5 works on every model, and stays clear of the M4 board (ROM 6): the 464 only looks for
background ROMs 1-7, and 7 is AMSDOS. At boot it prints `Ultraboost v0.1 (1 free ROM slots)`.

| RSX | Does |
|---|---|
| `\|HELP[,"name"]` | Every command by topic, or one command's help: its syntax, what it does, its parameters, an example (see "Help on the CPC") |
| `\|UB` | Card ID, ROM slots, free slots, its own ROM number |
| `\|ROMS` | The ROM numbers the card serves (`*` = built in) |
| `\|ROMLOAD,n,addr` | Copies 16K from RAM (`addr` = &4000-&8000) into card ROM n. Refuses its own number |
| `\|ROMOFF,n` | The card stops serving ROM n |

BASIC looks an RSX's name up every time it runs it (KL FIND COMMAND walks every ROM's name
table), at about 30 us a name passed over. So the names a game loop calls most (`OBJ`, `GOBJS`,
`HIT`, `GSPR`, `GPLOT` ...) come first in the table: `|OBJ` went from 5.0 to 2.6 ms a call,
`|HIT` from 6.4 to 4.1 ms.

Coprocessor RSXs. On the V9990 (GFX9000) screen, colours are V9990 dot values. `|GFX` sets
B1, 256x212, 8 bits a dot as G3 R3 B2: &E0 green, &1C red, &03 blue, &FF white.

| RSX | Does |
|---|---|
| `\|GFX[,0\|60\|50]` | A fresh start at 60 pictures a second (`\|GFX,60` and `\|GFX,50`: the V9990 and the HDMI output both at that rate): the V9990 reset (P#7 SRS: every register, the command engine), then B1 with the cursors off, palette 0 black, cleared; the card's drawing state reset too (objects forgotten and stopped, models' last drawings, `\|SMAP`, viewport, a Mandelbrot being drawn; shapes, models and fonts stay defined) and the text style. `\|GFX,0` turns its display off |
| `\|GBUF,on` / `\|GFLIP[,0]` | V9990 double buffer on (1; 2: all drawing into the hidden page only, else plain drawing goes into both) or off (0) / show the page just drawn and wait until it is on screen (`,0`: do not wait; see "Drawing on the V9990 without tearing") |
| `\|GCLS,c` | Clear to colour c |
| `\|SCREEN,n[,o]` | What the card's HDMI output shows: n = 0 the V9990's picture, 1 the CPC's own screen (shown from power-on and after a reset); o = 0 720x576 at 50 Hz, 1 640x480 at 60 Hz, 2 800x600 at 60 Hz, 3 1280x720 at 50 Hz, 4 the same with a short blanking (a slower signal), 5 1280x720 at 60 Hz, 6 720x576 at 60 Hz, 7 is 4 at 60 Hz; none: as it is |
| `\|ASPECT,s[,1]` | The HDMI picture's shape: s = 0 4:3 at the full height, 1 16:9 at the full width, 2 every dot the same size; with `,1` the shape and the output are kept in the card's flash for every start |
| `\|CFG,n,v` / `\|CFGGET,n,@v%` / `\|CFGSAVE` | The card's settings: n = 0 the HDMI output (0-7), 1 the shape, 2 what HDMI shows after power-on and a reset (0 the V9990, 1 the CPC, 2 the CPC but the V9990 while a program has it on), 3 the start-up logo, 6 sound on HDMI (the CPC's chip plus an emulated PlayCity), 7 the start-up jingle, 8 the colours of `\|GFX` (0: 256, 1: 32768), 9-13 how loud on HDMI, 0-200 per cent (2.14): 9 the CPC's AY, 10 PlayCity, 11 the OPL4's FM, 12 its wavetable, 13 the samples of films and card programs. `\|CFGSAVE` keeps them in flash; `\|CFGGET,4` says 1 when they all are (`CMD_CONFIG` &2C, `CMD_CONFIG_GET` &2D) |
| `\|WAITKEY[,@k%]` | Wait for a key (was `CALL &BB18`) |
| `\|VSYNC[,n]` | Wait for the CPC screen's flyback, n times (was `CALL &BD19`) |
| `\|INKS` / `\|RESET` | The CPC's usual colours (was `CALL &BC02`) / start the CPC again (was `CALL 0`) |
| `\|MCRUN,"name"` | Load a machine code file where it was saved from, run it with the ROMs off (as `CALL` does: it can read the screen), and come back; `MEMORY` below it first. On a 464 `A$="NAME":\|MCRUN,@A$` |
| `\|VREG,r,v[,v2...]` / `\|VGET,r,@v%` | V9990 registers from r on / what one holds (were `OUT &FF64`, `OUT &FF63`, `INP(&FF63)`); 32 and up wait for its command running |
| `\|VPAL,n,r,g,b` | A V9990 palette entry, 0-31 each (was `OUT &FF61`) |
| `\|VPOKE,bank,offset,v` / `\|VPEEK,bank,offset,@v%` | A byte of the V9990's memory, at bank x 65536 + offset (was `&FF60`) |
| `\|GTEST,x,y,@c%` | The V9990's dot at x,y once all is drawn (`CMD_GFX_GET` &2E) |
| `\|ROMNEW,n` / `\|ROMPOKE,n,offset,v` / `\|ROMPEEK,n,offset,@v%` | An empty card ROM / a byte in / a byte out, the canvas too (were `&FF50`-`&FF54`) |
| `\|RTRACE,where,rays,step` / `\|RTSTAT,@rows%,@t!` | The raytraced scene on the V9990 (1), the canvas (2) or both (3), drawn while the program goes on / rows done (-1: finished) and seconds (`CMD_RT_PROGRESS` &2F) |
| `\|GPLOT,x,y,c` / `\|GLINE,x1,y1,x2,y2,c` | A dot / a line |
| `\|GBOX,x,y,w,h,c` / `\|GRECT,x,y,w,h,c` | Filled box / outline |
| `\|GCIRCLE,x,y,r,c` / `\|GDISC,x,y,r,c` | Circle / filled circle |
| `\|GTRI,x1,y1,x2,y2,x3,y3,c` | Filled triangle |
| `\|GLIST,@c%(0),n[,dx,dy[,@x%(0),@y%(0)]]` | n drawings from an integer array in one call (see below), dx and dy added to every x and y |

**`|GLIST`: many drawings in one call.** BASIC spends about 3-5 ms on each RSX call (finding the
name, then each parameter), and the card's own work for a line or a box is microseconds. In
`|GLIST`'s array each drawing is a kind, then the parameters the RSX of that kind takes:

| Kind | As | Kind | As |
|---|---|---|---|
| 1 | `\|GPLOT,x,y,c` | 7 | `\|GTRI,x1,y1,x2,y2,x3,y3,c` |
| 2 | `\|GLINE,x1,y1,x2,y2,c` | 8 | `\|GCLS,c` |
| 3 | `\|GBOX,x,y,w,h,c` | 9 | `\|CPLOT,x,y,ink` |
| 4 | `\|GRECT,x,y,w,h,c` | 10 | `\|CLINE,x1,y1,x2,y2,ink` |
| 5 | `\|GCIRCLE,x,y,r,c` | 11 | `\|CBOX,x,y,w,h,ink` |
| 6 | `\|GDISC,x,y,r,c` | 12 | a GLINE from point i to point j: i, j, c |
| | | 13 | a CLINE from point i to point j: i, j, ink |

Kinds 12 and 13 take the points from x%() and y%() (the six-parameter form): a wireframe's edges
listed once, its points moved every frame (`|MPROJ` writes them straight into those arrays).

```
10 DIM S%(17):FOR I=0 TO 17:READ S%(I):NEXT   ' a ship: three lines
20 |GLIST,@S%(0),3,X,Y                          ' drawn at X,Y in one call
30 DATA 2,0,0,10,5,255, 2,10,5,0,10,255, 2,0,10,0,0,255
```

About 0.25 ms a drawing on the Z80 (it waits only if the card's queue is nearly full: STATUS b4).
A grid of 30 lines a frame: 191 ms as 30 `|GLINE`s, 16 ms as one `|GLIST` (the emulator; the
same pictures, byte for byte). It pays for drawings kept in an array: setting an array element
in BASIC costs about 1.3 ms, so a list rebuilt from new numbers every frame gains little, but a
shape moved as a whole (dx, dy), a background redrawn each frame, or a list of edges between
points that move (kinds 12, 13) gains the most. A kind not in the table, or 12/13 without the
point arrays, stops it there ("Improper argument").

VECTORS.BAS uses it: the surface's 84 lines are one `|GLIST` of kind 12 into the V9990's hidden
page (`|GBUF,2`, `|GCLS`, `|GFLIP`), against 168 `|GLINE`s (each line rubbed out, then drawn) before:
0.36 -> 6.6 frames a second at the card's speed (the emulator). The demos that draw only once
(a level's bricks, the scroll's board) gain nothing from it: filling the array in BASIC costs
more than the calls it saves.

For the CPC's own screen, in the current mode, pixels count from the top left (mode 1: 320x200).
The drawing goes into a card ROM, the "canvas". `|CSHOW` copies it to the screen.

| RSX | Does |
|---|---|
| `\|CANVAS,rom` | Use card ROM `rom` as the canvas (mapped if needed), with the card's drawing state reset as `\|GFX` does. Takes the screen offset now, so call it again after the screen scrolls (or after MODE). A ROM mapped for a canvas is dropped at the CPC's reset (see below) |
| `\|CCLS` | Clear the canvas |
| `\|CPLOT,x,y,ink` / `\|CLINE,x1,y1,x2,y2,ink` / `\|CBOX,x,y,w,h,ink` | A dot / a line / a filled box |
| `\|CSHOW` | Wait for the coprocessor, then LDIR the canvas ROM to the screen |
| `\|CSHOW,3` | All 16K at once, without waiting: a job still drawing in the canvas (`\|RTRACE`) shown as it goes |

Maths RSXs. The result goes into a **simple** integer or real variable (`@r%` or `@r!`, not an
array element), in BASIC's own format for that type:
- **Integer:** 2 bytes, signed. A fraction is rounded half away from zero, as BASIC does
  (`|CDIV,7,2,@r%` gives 4, the same as `r%=7/2`).
- **Real:** 5 bytes, byte-identical to the value BASIC would store (3.5, -90000 and so on are
  checked against BASIC itself).
- **Overflow:** a result that does not fit an integer prints "Overflow". Dividing by zero prints
  "Division by zero". In both cases the variable is left as it was.
- **Wrong variable:** an array element, or a string, prints "Use a simple variable".
- **How the type is found:** from the variable's type byte (1 = integer, 4 = real). The byte
  before that is the last letter of its name with bit 7 set; an array element fails that check.

Text, fonts, sprites, objects and Mandelbrot RSXs:

| RSX | Does |
|---|---|
| `\|TSTYLE,font,size[,bg]` | Text style: font 0-7, size 1-8, background (or none) |
| `\|GTEXT,x,y,c,"text"` / `\|CTEXT,x,y,ink,"text"` | Text on the V9990 / the canvas. On a 464 `A$="text"` first, then `@A$` (every command that takes text) |
| `\|FONTGET,n` / `\|FONTSAVE,n` | The CPC's font into card font n / keep font n in flash |
| `\|SDEF,id,w,h[,key]` | A new shape (up to 64x64), all see-through |
| `\|SROW,id,row,"..12.."` | A row: "." see-through, a hex digit = what `\|SMAP` says (when the row is set) |
| `\|SMAP,digit,value` | What a hex digit stands for (at the start, itself: CPC inks) |
| `\|GSPR,id,x,y` / `\|CSPR,id,x,y` | Put a shape on the V9990 / the canvas |
| `\|OBJ,n,id,x,y` | Moving object n (0-15) is shape id at x,y (id -1: none) |
| `\|GOBJS` / `\|COBJS` | Move all the objects on the V9990 / the canvas |
| `\|HIT,a,b,@r` | r = 1 when objects a and b overlap |
| `\|FRACTAL,type[,kr,ki]` | The fractal the M commands draw: 0 Mandelbrot, 1 Julia set of kr + ki i (kr, ki in 256ths), 2 Burning Ship, 3 Tricorn, 4 cubic; its whole picture |
| `\|MRESET` / `\|MZOOM,x,y,f` | The whole picture / centre on dot x,y, f 32 = 2x in, 8 = 2x out |
| `\|GMANDEL[,iter]` / `\|CMANDEL[,iter]` | Draw it on the V9990 / the canvas (64 iterations) |
| `\|MVIEW,@x!,@y!,@w!` | The centre and width now, as reals |
| `\|OVEL,n,dx,dy[,x0,y0,x1,y1]` | Object n moves by itself each `\|GOBJS`/`\|COBJS`, bouncing in the box; 0,0 stops it |
| `\|OPOS,n,@x%,@y%` | Where object n is now |
| `\|MDEF,id,nv,ne,@v%(0),@e%(0)` | 3D model id (0-15): nv vertices x,y,z (-128..127) from integer array v%, ne edges (vertex pairs) from e% |
| `\|GMODEL,id,ax,ay,az,x,y,size,colour[,bg]` | Turn (0-255 = a full turn), take the last drawing away, draw on the V9990 at x,y; 128 model units = size dots |
| `\|CMODEL,id,ax,ay,az,x,y,size,ink[,bg]` | The same on the canvas, in the screen mode now |
| `\|BMODEL,id,ax,ay,az,x,y,size,colour,ink` | Both screens in one call: the V9990 at x,y in colour, the canvas at the same place on the CPC screen in ink (see "The same 3D models on both screens at once") |
| `\|CSHOW[,m]` | 0: all 16K; 2: changed bytes; 1: double buffer (needs MEMORY &3FFF) |
| `\|MFACES,id,nf,@f%(0)[,shade]` | Solid faces for model id (see "Solid 3D models") |
| `\|SGRAB,id,x,y,w,h[,screen]` | Shape id (up to 64 x 64) from the dots there: the V9990 (the page being drawn) or, screen 1, the canvas; 0 is see-through (`SPR_GRAB` &A5) |
| `\|GVIEW,x,y,w,h` | Where V9990 drawing goes (`\|GFX`: 0,0,256,212). Lines below 212 are not shown: a place to draw out of sight |
| `\|GSCROLL,x,y[,layer]` | Hardware scroll (see "Hardware scroll") |
| `\|GINT,on` / `\|GWAIT` / `\|GFRAMES,@n` | The V9990's frame interrupt on /INT / wait for its next picture / pictures counted (see "The V9990's frame interrupt on the CPC") |
| `\|PMODE[,50\|60]` and the P1 RSXs | Tiles and hardware sprites (see "P1: tiles and hardware sprites") |
| `\|GCON,0\|1\|2` | The V9990 as a text screen (see "The V9990 as a text screen") |

Maths RSXs:

| RSX | Does |
|---|---|
| `\|CSIN,angle,@r` / `\|CCOS,angle,@r` | Sine / cosine x 255; angle 0-255 = a full turn |
| `\|CATN,y,x,@r` | The angle of (x, y), 0-255 |
| `\|CMUL,a,b,@r` | a * b (up to 1073741824: use a real variable) |
| `\|CDIV,a,b,@r` | a / b (exact to 1/65536) |
| `\|CSQR,n,@r` | Square root of n (n >= 0, else "Improper argument") |
| `\|COPRO` | Coprocessor version and status |

Example:

```
10 |GFX:|GCLS,3:|GTRI,20,190,128,20,236,190,&E0:|GDISC,128,120,40,&1C
20 MODE 1:|CANVAS,13:|CCLS:|CBOX,40,40,100,60,3:|CLINE,0,0,319,199,1:|CSHOW
```

**A canvas does not outlive a reset.** A ROM slot that `|CANVAS` mapped holds screen bytes, not
a ROM. The CPC firmware's ROM scan at a reset reads its first byte (the screen's top left) as a
ROM type. A 1 (background ROM) or 2 (extension) made it call into the picture and hang, partway
through the sign-on (found after RACERMC on the CPC screen: its score is in that corner). The
card marks the slots it makes for a canvas and unmaps them at /RESET, and its coprocessor
forgets the canvas and the rest of its drawing state there too. A ROM loaded into such a slot
afterwards (`|ROMLOAD`) is kept. A restart by the firmware alone (CTRL+SHIFT+ESC) does not reach
the card's /RESET, so the canvas is still mapped then.

How the ROM does it:
- **Workspace:** init takes 362 bytes below HIMEM (the Firmware Guide's "upper data area"), and
  the Kernel passes its address in IY. It holds:
  - the canvas ROM, the screen page shown and the text style;
  - `|CSHOW`'s copy routine (the full one or the changed-bytes one, copied there when the
    other was there last);
  - `|GINT`'s handler;
  - `|GCON`'s state, its four hook stubs and TXT OUT ACTION's prefix (a character with no
    control code parameters pending goes straight to the original, with no FAR CALL).

  Every field read as `(iy+d)` sits below offset 128, because d is signed. (The first try put
  some at 128 and up, which read below the workspace.)
- **`|CSHOW`'s copy:** it runs from the workspace, because selecting the canvas ROM takes the
  Ultraboost ROM out of &C000-&FFFF.
- **The name table's order:** BASIC looks an RSX's name up on every call, and each name before
  it in the table costs about 65 us (measured: `|VSIZE` took 8.6 ms a call 94th, 2.6 ms
  first). So the names a loop calls come first (the objects, the drawing, `|CSHOW`, then the
  maths) and setup last (fonts, ROMs).
- **Bulk transfers:** `OUTI`/`INI` in blocks of 8, B set to &00/&FF each time (OUTI takes B down
  before its write, INI after its read): 7 us a byte against 15 for a LD/OUT/INC/DEC DE loop.
  `|TEXLOAD` 128x128 324 -> 152 ms, `|MXFORMN` 100 points 78 -> 44 ms.
- **Coordinates:** each RSX sends its parameters as the 16-bit operands the coprocessor commands
  take.

Load a ROM image from disc into the card:

```
MEMORY &3FFF:LOAD"MAXAM.ROM",&4000:|ROMLOAD,12,&4000
```

Then reset, and a background ROM starts. A pseudo ROM lasts until the card loses power
(saving to flash is not done yet).

Build the ROM (RASM is in `examples/ultraboost/tools`):

```
cd cpc
tools\rasm.exe ultraboost_rom.asm -amper -ob ..\firmware\roms\05_ultraboost.rom -s -sq -os ultraboost_rom.sym
```

## Help on the CPC

`|HELP` lists every command by topic; `|HELP,"GLINE"` (a bar and any case allowed: `"|gline"`;
on a 464 give a string variable, `|HELP,@N$`) shows that command's help: its syntax, what it
does, its parameters and their ranges, and often an example. It is shown a window at a time (a
key for more, ESC stops). A name it does not know gets "No command |X here".

The text is on the card, not in the ROM: 168 entries, about 23 KB, in the firmware's flash
(`firmware/help/help.txt`, turned into `src/help_text.c` by `help/make_help.py`, which stops if
any RSX in the ROM's name table has no entry). The ROM sends `CMD_HELP` (&16: part, the window's
width, the name) and prints what comes back; the card wraps the words to the window (breaking a
syntax line after its commas) and sends it 512 bytes a request. `|HELP` itself is 260 bytes of
the ROM, which is now 10,349 of its 16,384.

## The test disc (examples/ultraboost/ultraboost.dsk)

`RUN"DISC"` gives a menu (it puts the CPC's inks back to the firmware's and resets the V9990, so nothing a program left behind reaches the next one). The BASIC programs are plain ASCII in `examples/ultraboost/disk/` (AMSDOS loads an
ASCII file as if it were typed); the machine code is in `examples/ultraboost/asm/`. `python -I examples/ultraboost/make_disk.py`
assembles the machine code and builds the disc.

| Program | What it shows |
|---|---|
| SELFTEST | Every command, PASS, FAIL or SKIP, each checked by reading the result back (79 checks; 78 on a 464 or 664, 77 and one SKIP without the bus wires). Two programs: SELFTEST runs the first half and then SELFTST2 (the whole was too big for the 16K below &4000 that `MEMORY &3FFF` leaves: "Memory full" once failures added their names). Each half starts clean (`MEMORY &3FFF`, ROM 20 unmapped, `\|GFX`); the counts go from one to the other at &9000 (fails), &9001 (passes), &9003 (skips), the failed names from &9400; &9002 = 170 when it finished |
| SETUP | The card's settings: the HDMI resolution (it goes back after 10 seconds unless ENTER says you can see it), the shape, what HDMI starts as, the logo; V the volume levels; S keeps them |
| INFO | `\|UB`, `\|ROMS`, `\|COPRO`, the HDMI settings |
| GFXTEST | The V9990 drawing commands, a key a step |
| CANVAS | The CPC canvas in modes 0, 1, 2 |
| MATHS | The maths RSXs against BASIC's own |
| V9990 | The V9990 itself: palette, VRAM, its LMMV and LINE commands |
| BUS | The card on the CPC's bus: 16K filled, read and put, timed; then 12 whole CPC screens kept on the card and shown as a film (`\|BPUT`) |
| ROMDEMO | HELLO.ROM into card ROM 4, a reset, then `\|HELLO` |
| TEXT | Both fonts and sizes 1-4, on both screens |
| MANDEL | A Mandelbrot explorer, V9990 or CPC mode 0 (cursor keys, SPACE zooms) |

Demos and games come in pairs, BASIC and machine code (MC):

| BASIC | MC | What |
|---|---|---|
| CUBE (V9990), CCUBE (CPC) | CUBEMC | A spinning 3D cube (`\|MDEF`, `\|GMODEL`, `\|CMODEL`); the MC one spins and bounces a cube, a pyramid and an octahedron, on either screen |
| DUAL | DUALMC | Three 3D shapes on BOTH screens at once, each double buffered (`\|BMODEL`); MC: spinning and bouncing |
| SOLID | SOLIDMC | The same, solid and lit (`\|MFACES`) |
| TEXCUBE | - | A textured cube: the texture drawn with the G commands, grabbed (`\|TEXGRAB`) and put on the faces (`\|MTEX`), perspective correct and lit |
| VECTORS | - | The maths engine: a wavy surface of 49 points turned (`\|MEULER`), seen by a camera (`\|MLOOK`, `\|MPERSP`, `\|MMUL`) and projected in one `\|MPROJ` a frame |
| BOING | BOINGMC | A red and white ball bouncing in a room, on the V9990 or the CPC screen, its bounce on the AY (see "The bouncing ball") |
| - | SPEEDWAY | on its own disc now (`examples/ultraboost/speedway.dsk`): SPEEDWAY at Indianapolis, Daytona or Bathurst in 3D, with pit stops (see "SPEEDWAY 500") |
| - | DARKBASE | on its own disc now (`examples/ultraboost/darkbase.dsk`): DARK BASE, a first-person shooter in 3D with four levels, four guns, a boss and an end (see "DARK BASE") |
| - | COAST | in its own folder for an M4 Board (`examples/ultraboost/disk_flight`): COAST FLYER, a flight simulator over the real coast from Port Macquarie to Sydney (see "COAST FLYER") |
| RAYTRACE | - | The card's raytracer: the business card raytracer's scene traced on the V9990 as a job, drawn as it goes and timed by the card (1, 4 or 8 rays a dot; see "The raytracer") |
| TILES | TILESMC | P1: two tile layers scrolled by the chip, hardware sprites, the frame interrupt (BASIC 8 balls moved by the card, MC 64 moved by the Z80) |
| SCROLL | - | A 256 x 256 picture rolled by `\|GSCROLL`, one call a frame (machine code would add nothing) |
| CONSOLE | - | `\|GCON`: the V9990 as a text screen (the hooks are in the ROM, so there is nothing for machine code to do) |
| QIX | QIXMC | Bouncing lines on the CPC screen, double buffered (MC: two sets of 20, mode 0) |
| DISCS | DISCSMC | Random discs, boxes and triangles on the V9990, with the count a second |
| SPRITES | BLOBS | Moving objects over a Mandelbrot, both screens (BASIC: `\|OVEL` moves them) |
| ASTRO | ASTROMC | Shoot the aliens (MC adds bombs and lives) |
| SNAKE | SNAKEMC | Snake |
| DODGE | DODGEMC | Dodge the falling blocks |
| BRICKS | BRICKSMC | Break the wall of 96 bricks with a ball and a bat |

### Machine code against BASIC

The machine-code programs are in `examples/ultraboost/asm/` (RASM; `make_disk.py` assembles them). They load at
&8000 after `MEMORY &3FFF` (a small BASIC loader of the same name does it, so the menu runs them
like the rest) and talk to the card's ports directly: no RSX lookups, no BASIC parsing.
`asm/ub.inc` has the helpers: send a command, wait, read a result, sprites, objects, text, call
a card RSX by name once (`|GFX`), wait for the flyback.

Measured in the emulator:

| | Time |
|---|---|
| ASTRO.BAS, one game loop (8 aliens) | 289 ms |
| ASTROMC, one frame (8 aliens, 3 bombs, collisions) | 4.9 ms |
| The old CUBE.BAS (maths in BASIC, 24 `\|GLINE`s), a frame | 898 ms |
| CUBE.BAS now (`\|GMODEL`), a frame | 20 ms (49 a second) |
| CUBEMC, three shapes on the V9990 / the CPC screen | 50 / 25 frames a second |
| DUALMC, three shapes on both screens at once | 25 frames a second (both) |
| DUAL.BAS, three shapes on both: 6 `\|GMODEL`/`\|CMODEL` calls / 3 `\|BMODEL` | 12 / 16 frames a second |
| A BASIC `\|GMODEL` / `\|CMODEL` call (8 parameters) | 6 ms each |
| `A=(A+3) AND 255` / `A=A+3` | 2.4 / 1.6 ms |
| DISCS.BAS / DISCSMC | 27 / 784 shapes a second |
| A BASIC `\|OBJ` / `\|HIT` call | 2.6 / 4.1 ms |
| One array element read in BASIC | about 2 ms |

BASIC is the limit, not the card: an empty `FOR`/`NEXT` takes about 1 ms, and most of ASTRO's
loop is array reads and `IF`s. The card's commands themselves take microseconds.

`python -I emulator-tests/test_disk.py` runs every program from the disc in the emulator and
saves both screens.

### The demos at the card's speed

Measured in the emulator with the card's timing model on (`emulator-tests/fit_timing.py` from the
card's own bench): the commands each demo runs over 10 s once started, counted per frame
(`CPCSE_UB_COUNT=from,to[,step]` prints them). The V9990 shows 60 pictures a second, the CPC 50.
The BASIC demos that show their own FPS agree (CUBE 41, SOLID 16, CCUBE 24, TEXCUBE 38). Pictures:
`demos_basic.png`, `demos_mc.png`, `demos_vectors_before_after.png`.

| BASIC | Rate | Machine code | Rate |
|---|---|---|---|
| ASTRO (BASIC game) | 4.3 fps | ASTRO (MC) | 59.8 fps |
| BOING, V9990 (BASIC) | 19.6 fps | BLOBS, V9990 (MC) | 59.8 fps |
| BOING, CPC screen (BASIC) | 16.4 fps | BLOBS, CPC screen (MC) | 25.0 fps |
| BRICKS (BASIC game) | 29.9 fps | BOING, V9990 (MC) | 59.9 fps |
| CUBE, V9990 (BASIC) | 40.8 fps | BOING, CPC screen (MC) | 49.9 fps |
| CCUBE, CPC screen (BASIC) | 24.5 fps | BRICKS (MC game) | 59.8 fps |
| RANDOM SHAPES (BASIC) | 26 shapes/s | 3 SHAPES, V9990 (MC) | 59.8 fps |
| DODGE (BASIC game) | 11.9 fps | 3 SHAPES, CPC screen (MC) | 25.0 fps |
| DUAL: both screens (BASIC) | 16.5 fps | RANDOM SHAPES (MC) | 810 shapes/s |
| QIX lines, CPC screen (BASIC) | 16.7 fps | DODGE (MC game) | 59.8 fps |
| HARDWARE SCROLL (BASIC) | 53.9 fps | DUAL: both screens (MC) | 23.8 fps |
| SNAKE (BASIC game) | paced: 6 steps/s | QIX lines, CPC screen (MC) | 47.4 fps |
| SOLID 3D, both screens (BASIC) | 16.4 fps | DARK BASE, V9990 (MC) | 20-39 fps |
| SPRITES, V9990 (BASIC) | 59.8 fps | SPEEDWAY, V9990 (MC) | 24-28 fps |
| SPRITES, CPC screen (BASIC) | 50.0 fps | SNAKE (MC game) | paced: 6 steps/s |
| TEXTURED CUBE (BASIC) | 38.8 fps | SOLID 3D, both screens (MC) | 22.8 fps |
| TILES + hw sprites (BASIC) | 17 fps | TILES + hw sprites (MC) | 57 fps |
| 3D MATHS surface (BASIC, \|GLIST) | 6.6 fps | COAST FLYER, V9990 (MC) | 15-27 fps |

SNAKE moves at its own pace (a step every few frames), so it gets steps a second, not frames.

## Testing in the emulator

`emulator/` is CPCSyntaxError v0.32 from GitHub, with the card added. The emulator compiles
the firmware's own `rom.c`, `devices.c`, `copro.c`, `v9990_port.cpp` and `v9990_core.cpp`, with a
PC version of the bus and the HAL (`emulator/src/core/ultraboost.cpp`). So the device code it
tests is the code on the card. Only the PIO + DMA bus engine and the two-core timing are replaced:
- the card sees only I/O cycles with A15 = A14 = 1;
- ROM select is decoded on A13 = 0;
- an I/O read returns the staged table value, then the "after read" handler runs;
- core 0's work runs right after each event.

With the card fitted, the emulator's GFX9000 is driven through the firmware's glue (staged reads,
no /WAIT), not through its own port code.

The card's commands take the time they take on the RP2350 (the timing model: see "Measured on
the RP2350"); `CPCSE_ULTRABOOST_FAST=1` in the environment makes the card instant again.

- **Build:** `cd emulator && build.bat` (MinGW + SDL2 2.32.10, downloaded from libsdl-org).
- **Run:** `build\cpcse.exe --ultraboost` (ROMs from `firmware/roms`), or
  `--ultraboost-roms <folder>`. In the GUI: the expansion menu, "Ultraboost (RP2350B)".
  The GUI saves it in `cpcse.ini` (`ultraboost=1`). Turned on while running, the card's ROMs
  start at the next reset (Machine > Reset). The card fits its V9990 too: with the GFX9000
  monitor on "switch" (the default) the screen shows the GFX9000 as soon as a program turns
  its display on (`|GFX`).
- **Tests:** `python -I emulator-tests/run_test.py` runs eleven headless tests (no window), these among them:
  1. ports, the ROM manager, and a pseudo ROM read back through `KL ROM SELECT`;
  2. the same with the card not fitted;
  3. the ROM's RSXs, including the error cases;
  4. coprocessor maths (MUL16, DIV16 and divide by zero, SIN/COS, FP_MUL, SQRT32, VERSION,
     a 64-byte matrix), with STATUS;
  5. coprocessor drawing into the V9990 (CLS, triangle, filled circle, line);
  6. the CPC canvas: a rectangle and a line drawn in ROM 13, copied to the screen with LDIR;
  7. the coprocessor RSXs: every `|G` command on the V9990, `|CSIN` (+255 and -255), and
     `|CANVAS`/`|CCLS`/`|CBOX`/`|CLINE`/`|CPLOT`/`|CSHOW` checked byte for byte in screen RAM;
  8. `|COPRO` and `|UB` print;
  9. maths results in BASIC's number formats, checked against BASIC itself: exact reals,
     integer rounding (positive and negative), Overflow, Division by zero, array elements and
     strings refused, 300 random `|CMUL` (exactly a*b) and 300 random `|CDIV` (within 1/65536
     of a/b);
  10. machine code through the ports: RAW clamps with OVF, and REAL equals BASIC's value.
  All pass on the 6128. The ROM also boots on a 464, and `|COPRO` works there.
- **464 and 664:** set `UB_MODEL` to `cpc464` (with an M4 board, as it has no drive) or `cpc664`, then run
  `python -I emulator-tests/test_disk.py`. Look at the pictures too: a program that stopped with an error still exits 0.
  Programs of your own for a 464 (BASIC 1.0; the same lines run on a 6128 and 664 too):
  - no text directly in a card command: `A$="FPS":|GTEXT,0,0,&FF,@A$`;
  - no `|` in a comment: BASIC 1.0 takes it for a command and skips past the end of the line. `make_disk.py` refuses it.
- **The scope:** `python -I emulator-tests/scope_test.py` (a minute and a half): every chip, both colour depths, a box, what stops it,
  and the player on a 464, 664 and 6128.
- **The card on the bus:** `python -I emulator-tests/bus_test.py` (464, 664 and 6128 at once, about two minutes) copies, fills,
  banks, and saves and loads files while the card fills memory. A referee in the emulator counts every broken rule:
  a hold too long, an interrupt lost, a hold in a disc or tape transfer, banking or ROMs not put back.
  `CPCSE_UB_NOBUS=1` is a card without the wires, `CPCSE_UB_BUSLOG=1` prints the referee's counts.
- **V9990 A/B:** `python -I emulator-tests/compare_v9990.py` runs one GFX9000 program three ways:
  - the emulator's original V9990 (`emulator-tests/ref/cpcse_ref.exe`);
  - the shared core;
  - the shared core through the card.
  The picture and the read-back bytes are byte-identical in all three.
- A rewind of the emulator's timeline does not restore the card (the firmware keeps its state
  in C globals).

## Using the card in CPCSyntaxError

CPCSyntaxError has the card as a preview (since 0.20.0). It compiles the card firmware's own device code
(`src/ultraboost`: `rom.c`, `devices.c`, `copro.c`, `cpcvid.c`, `v9990_port.cpp`,
`v9990_core.cpp`, `sound.c`, `opl4.c`, `song.c`, `scope.c`, `cpcbus.c`, `engine.c`, `film.c`, `pict.c`, `prog.c`, `splash.c`, `help_text.c`) with a PC version of the bus and the HAL (`src/core/ultraboost.cpp`). So the
device code that runs is the code on the card. Only the PIO + DMA bus engine and the two cores
are replaced:
- the card sees only I/O cycles with A15 = A14 = 1;
- ROM select is decoded on A13 = 0;
- an I/O read gives the staged byte, then the "after read" handler runs;
- core 0's work starts at the card's own time (see "Timing" below).

**Fit the card:** the expansion menu, **Ultraboost (RP2350B, preview)**, or `--ultraboost` on the
command line. The card's ROMs show after the next reset. Its ROM files are `NN_name.rom` in
`roms/ultraboost` (NN is the ROM number); `--ultraboost-roms <folder>` gives another folder.

**The card's V9990 is its own.** The card has its own V9990 (the firmware's core), and its picture
goes to the card's HDMI output. With no GFX9000 fitted, the HDMI output is the **video monitor**,
with all the GFX9000 monitor's settings: **Video → Ultraboost HDMI monitor** puts it beside the CPC's
screen, in its own screen window (full screen), or on the one monitor (switched); the screen look
(CRT effect, filter, scaling) is in the same menu under "Ultraboost HDMI". The **Ultraboost HDMI**
window (Window menu) shows it too. The colours are those of a V9990 (a test compares them with a
GFX9000's). The GFX9000 is a
separate device with its own V9990 and its own window. Both use `&FF60-&FF6F`, as the real boards
do, so fit one or the other.

**HDMI:** at power-on and after each reset the card's HDMI output shows its start-up screen
(`splash.c`) until the CPC first writes to the V9990 or sends a coprocessor command; then it shows
its V9990, as a real V9990 does: black until a program turns the V9990's display on. `|SCREEN,1` (or the coprocessor
command `&15` with 1, 0) shows the CPC's screen; `|SCREEN,0` the V9990 again.

`|SCREEN`'s output number (0 to 7) sets the size of the picture here too: 720x576, 640x480, 800x600
or 1280x720. A 1280x720 picture shows as 16:9, the others as 4:3. The emulator does not copy the
HDMI output's own 50 or 60 pictures a second: the window shows the newest picture. The settings
that `|CFGSAVE` (or the SETUP program) keeps go into `ultraboost_flash.bin`, in the folder of the
emulator's settings, and they are there at the next start.

The sound of the HDMI output plays with the CPC's sound: the start-up jingle, the card's
OPL4 and its song player (`examples/ultraboost/music.dsk`, `RUN"MUSIC"`). The card also copies the
CPC's sound chip and the PlayCity. The emulator plays those chips itself, so it leaves out the CPC's chip, and it leaves
out the copy of the PlayCity when a PlayCity is fitted. **Audio -> Ultraboost HDMI** sets the level.

**The OPL4 is the card's own**, as its V9990 is. The OPL4 card of the emulator is a separate device
at the same ports, so fit one or the other. The General MIDI instruments need your own copy of
Yamaha's sample ROM: `yrw801.rom` in the `roms` folder, the same file that the OPL4 card uses.

**The CPC's bus:** the emulator does the card's bus cycles too (`|BPUT`, `|BGET`, `|BFILL`). The Z80
stops, and the video, the sound and the interrupts go on. `CPCSE_UB_NOBUS=1` in the environment gives
a card without the bus wires.

**SymbOS, films and pictures:** the SymbOS programs are in `examples/ultraboost/symbos`. Put them in the
folder of the M4 Board and start them from SymbOS.

**Card programs (DOOM):** the emulator has the card's ARM processor (a Cortex-M33, `src/ultraboost/m33.c`), so it
runs the same program file as the card, on Windows, Linux and macOS. Put `UBDOOM.EXE`, `DOOM.UBP` and
the `DOOM.WAD` of your own copy in one folder of the M4 Board, and start `UBDOOM.EXE` from SymbOS. The
first start copies the two files to the card's flash, which takes about three minutes. The emulator
keeps that flash, with the saved games, in `ultraboost_prog.bin` beside its settings. `DOOM.UBP` and its
source (GPL v2) are in the [Ultraboost repository](https://github.com/WacKEDmaN/Ultraboost), folder
`doom`; they are not part of CPCSyntaxError. The speed is that of the card: each instruction and each
cache miss has its time, and HDMI takes its share of the processor as measured on the card.

**Timing:** each coprocessor command takes the time that the card's bench measured on the RP2350
(`copro_timing.h`, measured at 378 MHz and scaled to the card's 384 MHz). A command starts when
the card would start it, so the command queue fills (STATUS bits QFULL and HIGH) as on the card.
A Mandelbrot row takes 1 ms; this value is not measured yet. `CPCSE_ULTRABOOST_FAST=1` in the
environment gives an instant card.

**Headless (no window):**
- `--hdmi-shot file.bmp`: the HDMI picture at the end of the run.
- `--cpc-copy-shot file.bmp` and `--cpc-copy-dump file.bin`: the card's copy of the CPC's screen
  and of its 64 KB.

**Tests:** `python -I tools/tests/ultraboost_ports.py` runs the headless tests (no window):
1. the ports, the ROM manager, and a pseudo ROM read back through `KL ROM SELECT`;
2. the same with the card not fitted;
3. the ROM's RSXs, with the error cases;
4. coprocessor maths (MUL16, DIV16 and divide by zero, SIN/COS, FP_MUL, SQRT32, VERSION, a
   64-byte matrix), with STATUS;
5. coprocessor drawing on the card's own V9990 (CLS, triangle, filled circle, line), seen on its
   HDMI output; and with a GFX9000 and no card, nothing is drawn;
6. the CPC canvas: a rectangle and a line drawn in ROM 13, copied to the screen with LDIR;
7. the coprocessor RSXs, checked byte for byte in screen RAM;
8. `|COPRO` and `|UB` print;
9. maths results in BASIC's number formats, checked against BASIC itself;
10. machine code through the ports: RAW clamps with OVF, and REAL equals BASIC's value.

`python -I tools/tests/ultraboost_disc.py` runs every program of `examples/ultraboost/ultraboost.dsk`
(both screens of each are saved). `ultraboost_sound.py` measures the HDMI sound, `ultraboost_bus.py`
tests the card on the CPC's bus (464, 664 and 6128), and `ultraboost_scope.py` tests `|SCOPE` and the
song player.

A rewind of the emulator's timeline does not restore the card (the firmware keeps its state in
C globals).

## Bring-up tests on the real card

```
OUT &FF5E,170:PRINT INP(&FF5E)     ' 170 = I/O writes and reads work
PRINT HEX$(INP(&FF5F))             ' 55  = card ID
PRINT INP(&FF57)                   ' 2   = ROM slots
|UB                                ' the ROM path works too
```

Then the card on the bus, from the USB console: `busrq` (asks and gives back, drives nothing), `cpeek 4000`,
`cpoke 4000 1 2 3`; then `|BUS` in BASIC. With no CPC connected, `bustest` tries the pins by themselves.

## Status

- **Builds** with no warnings (pico-sdk 2.3.1). **The module runs on its own**: its PSRAM, its HDMI
  output and the speed of its commands are tested and measured there (see [Timing](#timing)). **It has
  not been connected to a CPC yet**, so the timing of the bus (PIO and DMA) is not tested. The device
  code (ROMs, ports, coprocessor, V9990 and its staging) is also tested in the emulator.
- Done: pin plan, ROM path, ROMDIS, ROM select, ROM slots and manager ports, built-in ROMs, I/O
  decode, event rings, test/ID ports, /RESET, /INT (the V9990's frame interrupt, `|GINT`), the
  Ultraboost ROM, CPC number formats, the V9990 (shared with the emulator; B1 double buffer,
  hardware scroll, P1 tiles and sprites, B3 text console), the coprocessor (solid 3D models),
  PSRAM, DVI.
- Next:
  - connect the card to a CPC and test the bus;
  - a faster per-line renderer for DVI;
  - save pseudo ROMs to flash.
- Known clash: the Amdrum decodes &FFxx only partly, so it clashes with &FF40-&FF7F.
- ROMDIS: the card drives it high and releases it (no drive low), so another ROM board can share
  the line. GPIO20 also has its pull-down on, as a back-up for the CPC's own pull-down.

## Licence

BSD 3-Clause: see [LICENSE](https://github.com/WacKEDmaN/Ultraboost/blob/main/LICENSE). Use it, change it, build it and sell it, as long as the copyright notice stays with it.
The parts that follow other people's work, and the track and map data (OpenStreetMap, ODbL; ESA WorldCover, CC BY 4.0), are listed in
[THIRD_PARTY.md](https://github.com/WacKEDmaN/Ultraboost/blob/main/THIRD_PARTY.md).
