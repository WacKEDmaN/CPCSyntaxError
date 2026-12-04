# Ultraboost (RP2350B)

> **A PREVIEW in CPCSyntaxError 0.20.0.** The Ultraboost card is not built yet. The emulator runs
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
| Test register (reads back the last byte written) | &FF7E |
| Card ID (reads &55) | &FF7F |
| Reserved (reads &FF) | the rest of &FF40-&FF7F |

No sound. No RAM replacement. No level shifter (tested by the user).
The V9990 picture goes out on DVI (HSTX, GPIO 12-19). The CPC keeps its own monitor.

## Pin plan

Building the card (every wire, power, the DVI connector, parts, bring-up):
[hardware/HARDWARE.md](hardware/HARDWARE.md).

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
| 37 | /RESET | in | GPIO |
| 38 | /INT | out, open drain | GPIO (V9990 interrupt) |
| 39 | module LED | out | the module's own red LED (470 ohm, on the module); nothing on the card |
| 40-43 | SPI port J5 (SPI1: MISO, CS, SCK, MOSI) | | 3.3 V only |
| 44-45 | I2C port J4 (I2C0: SDA, SCL) | | 3.3 V only, 4.7 kohm pull-ups |
| 46 | spare GPIO on J5 pin 7 | | 3.3 V only |
| 47 | PSRAM CS | | inside the module, do not connect |

CPC wires: A0-A15, D0-D7, /IORQ, /RD, /WR, /ROMEN, ROMDIS, /RESET, /INT = 31, plus +5 V and GND.
Not used: /MREQ, /M1, RAMDIS, CLK, READY, sound.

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

No CPU core is in any bus cycle. PIO state machines and DMA do it all.

| Block | State machine | Job |
|---|---|---|
| PIO0 (base 0) | `rom_addr` | On /ROMEN low: if a card ROM is selected and ROMDIS is high (upper ROM), push `rom_base \| A0-A13` |
| PIO0 | `data_drive` | Take one byte, drive D0-D7, release on IRQ 2 |
| PIO1 (base 16) | `io_strobe` | I/O cycles with A15 = A14 = 1: find read or write, signal PIO2 and PIO0, push a tag |
| PIO1 | `romdis` | ROMDIS = A15; runs only while a card ROM is selected (stopped with ROMDIS released) |
| PIO1 | `wr_strobe` | Every /WR (memory or I/O): signal PIO2, push A14, A15 and /IORQ |
| PIO2 (base 0) | `io_read_addr` | On a read of &FF40-&FF7F, push `&io_read_table[port]` |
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
- **Core 0** moves the chip's clock (raster, HI/VI interrupts, the command engine) 4 us at a time
  under a spin lock, so core 1 never waits long. If the command engine is slower than a real
  V9990, the chip's clock falls behind real time, not the bus.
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
- **STATUS b6 DATA (new):** result bytes are waiting at &FF42. Version 2.7 (2.6: the I2C and SPI ports; 2.7: the maths engine and perspective-correct textures).
- **Fixed (v7):** the CPC pixel packing. Measured with BASIC's own PLOT: in mode 0 the left
  dot's ink bits 0,1,2,3 are byte bits 7,3,5,1 and the right dot's 6,2,4,0; in mode 1 dot n has
  ink bit 0 in byte bit 7-n and ink bit 1 in bit 3-n. v7 had mode 0 mixed up and mode 1's two
  bits swapped, so inks came out wrong.
- **Not ported:** v7's bouncing-ball demo (`&70`/`&71` are accepted and do nothing),
  `SET_VGA_MODE` (no VGA; accepted and ignored).
- **Queues:** core 1 collects commands into a 4 KB queue and core 0 runs them. Results come back
  through a 1 KB queue. STATUS shows BUSY until the queue is empty.

## Fonts, text, sprites, 3D models, Mandelbrot (coprocessor 2.5)

- **Fonts:** 8x8, 256 characters, the CPC's matrix layout (a row a byte, bit 7 = left).
  - Font 0 is **UB8**, drawn for this card (`firmware/fonts/ub8.txt`; `make_font.py` turns it
    into `src/font_ub8.c`), built into flash.
  - Fonts 1-7 live in card memory: `FONT_WRITE` (&90) sends glyphs, and the ROM's `|FONTGET`
    copies the CPC's own font.
  - `FONT_SAVE` (&91) keeps a font in the card's **flash store** (the last 1 MB of flash; the
    emulator keeps it in `ultraboost_flash.bin`); it is loaded again at power-on.
- **Text:** `GTEXT` (&92) on the V9990, `CTEXT` (&93) on the CPC canvas, sizes 1-8, a background
  colour or none, CHR$(13) for a new line.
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
- **Mandelbrot:** `MANDEL_DRAW` on the V9990 (256x212) or the canvas (mode 0/1/2), as a job a
  row at a time so the V9990's clock and DVI keep running. Single precision while the dots are
  wider than 1e-6, then double. `MANDEL_ZOOM` centres on a dot and zooms; `MANDEL_GET` gives the
  view as exact CPC reals.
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

## The racing game (pseudo-3D, solid meshes)

RACERMC (machine code) is ULTRA RACER: three laps of a 400-segment track
with curves and hills, against the clock and six rival cars. Trees, rocks and bend signs stand
by the road. The cars, trees, rocks and signs are solid 3D models (`|MDEF`/`|MFACES`): a car is
48 vertices and 26 faces.

- **1:** race on the V9990, double buffered. The CPC screen shows the track map with your car
  moving on it, and the score, the clock, the lap, the speed and the frame rate.
- **2:** race on the CPC screen, mode 0, 16 colours, with the score along the top.
- **3, 4:** the same, with the car driving itself (an attract mode; the tests use it too).

Up (or fire) to go, down to brake, left and right to steer. Off the road the car slows. A tree,
rock or sign stops it, and touching a rival slows it and pushes it aside. Passing a car scores
50 (being passed costs 50), a lap 500 and 25 s more, and the finish 100 for each second left.
The AY gives the engine's pitch, crashes, bumps and the lap chime. Moves go by the time gone,
not by frames, so the race runs at the same speed at any frame rate.

The card does the drawing and the rivals, with commands any program can use for a road:

| RSX | Command | Does |
|---|---|---|
| `\|TRACK,first,n,@t%(0)` | `TRACK_SET` &D0 | n segments (up to 255 a call, 1024 in all): curve, hill, object (model + 1), its place across (16 = the road's edge) |
| `\|RSTYLE,screen,sky,haze,grass1,grass2,rumble1,rumble2,road1,road2,lane` | `ROAD_STYLE` &D3 | The colours: V9990 values (screen 0) or CPC inks (1) |
| `\|RCARS,n,@c%(0)` | `ROAD_CARS` &D1 | The cars: segment, frac, across (64 = the edge), model, speed |
| `\|RMOVE,dt,seg,frac,px,@hit%,@pass%` | `ROAD_MOVE` &D4 | Every car on by speed x dt; the car the player touches (-1 none) and the cars passed since |
| `\|RDRAW,screen,seg,frac,px,model,steer` | `ROAD_DRAW` &D2 | The whole picture from seg + frac/256, px across (256 = the edge), with the player's car |
| `\|KEYS,@k%,key0[,...key15]` | (the ROM) | Up to 16 keys or joystick directions read at once: bit n of k% for key n, down now |

How `ROAD_DRAW` draws:

1. **The road:** the classic segment road, 120 segments ahead (80 on the canvas). Each
   segment's near edge is projected with the road's curve added up so far (x, dx) and its
   height. Segments are drawn nearest first: the grass band, the rumble strip, the road, and
   the lane lines on every other band of three. Each is clipped below the last one drawn, so
   a crest hides the road behind it.
2. **What stands by the road:** objects and cars are drawn farthest first, each clipped to its
   own segment's crest. They are solid models drawn flat (`model_put`: no last drawing kept),
   sized by distance, the cars between segments by their frac.
3. **The player's car** is drawn last, seen from behind and above, turned a little as it steers.
4. **On the V9990** it all goes into the hidden page (with `|GBUF`), shown by the next flip.
   **On the canvas** it is drawn into a scratch copy and only the bytes that differ are written
   and marked. So `|CSHOW,1` copies just what moved, not the whole road.

The models (as card commands), the track (4 bytes a segment) and the map are assembled in
(`asm/racer_data.inc`, made by `examples/ultraboost/tools/gen`). The track is a closed spline resampled into
400 segments: each segment's curve is its change of heading, so the map closes exactly.

On the V9990, RACERMC runs at 58-60 frames a second. On the CPC screen it runs at 15, where
copying the changed bytes onto the screen sets the pace.

There was a BASIC version too. Even with every key in one `|KEYS` and integer-only sums it
managed only 9 frames a second on the V9990 and 5 on the CPC screen: Locomotive BASIC spends
about a millisecond an operator, and the game's own loop is some 80 ms of BASIC. It was taken
off the disc; `make_disk.py` keeps its `.DAT` support (binary data a BASIC program loads).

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

## The I2C and SPI ports

The card brings its spare pins out on two headers (3.3 V devices only; wiring in
`hardware/HARDWARE.md`): J4, I2C (I2C0: SDA GP44, SCL GP45, 4.7 kohm pull-ups) and J5, SPI
(SPI1: MISO GP40, SCK GP42, MOSI GP43, chip selects GP41 and GP46). The ROM drives them:

| RSX | Does |
|---|---|
| `\|I2C,khz` | The I2C speed (100 or 400; 0 = off). The first I2C command turns it on at 100 kHz |
| `\|I2CW,addr,b1[,b2...]` | Write up to 32 bytes to the device at 7-bit address `addr`, in one transaction |
| `\|I2CR,addr,@v%` | Read a byte |
| `\|I2CREG,addr,reg,@v%` | Read register `reg` (written, then a repeated start, then read) |
| `\|I2CWM,addr,mem,n` | Write n bytes (up to 2048) from CPC memory, in one transaction |
| `\|I2CRM,addr,mem,n[,reg]` | Read n bytes (up to 1000) into memory, from register `reg` if given |
| `\|I2CSCAN` | List the addresses that answer (8-119) |
| `\|SPI,khz[,mode]` | The SPI speed and mode 0-3 (0 khz = off). The first SPI command turns it on at 1000 kHz, mode 0 |
| `\|SPICS,level[,cs]` | Chip select `cs` (0 = GP41, the default; 1 = GP46) low (0, selected) or high |
| `\|SPIW,b1[,b2...]` | Send up to 32 bytes |
| `\|SPIX,out,@in%` | Send a byte, and read the one that came back |
| `\|SPIWM,mem,n` / `\|SPIRM,mem,n[,fill]` | Send n bytes from memory / read n bytes into memory (`fill`, &FF if not given, is sent for each). Any length, in pieces |

- **Errors:** "No I2C answer" (nobody acknowledged: the variable is left as it was) or "I2C
  timeout". Memory that is sent must be below &C000 (this ROM covers &C000-&FFFF while an RSX
  runs); memory read into can be anywhere.
- **Chip selects** are plain outputs, set only by `|SPICS`, so one selection can cover several
  commands. Both go high (not selected) at the CPC's reset.
- **Coprocessor commands** (for machine code; raw bytes whatever the format): `I2C_SETUP` &E0
  khz(2); `I2C_XFER` &E1 addr nw(2) nr(2), then nw bytes -> status (0 done, 1 not acknowledged,
  2 timeout) and nr bytes; `SPI_SETUP` &E8 khz(2) mode; `SPI_CS` &E9 cs level; `SPI_WRITE` &EA
  n(2) bytes; `SPI_READ` &EB n(2) fill -> n bytes; `SPI_XFER` &EC n(2) bytes -> n bytes. One
  command reads at most 1000 bytes.
- **Timing:** a command runs to the end on core 0, which also runs the V9990 and the DVI
  picture, so a long transfer holds those up for its length (1 KB over I2C at 400 kHz: about
  25 ms).
- **In the emulator:** a 256-byte EEPROM (24C02 style) answers at I2C address &50, and the SPI
  port is looped back (each byte read is the byte sent). SELFTEST checks both. On a card with
  nothing fitted those tests show SKIP, not FAIL (nothing answers at &50; SPI not looped back:
  wire MOSI to MISO to test it). `CPCSE_UB_BARE=1` makes the emulator such a card.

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
| `|CSHOW` (all 16K) | 91 ms (113 with LDIR) |
| `|CSHOW,2` (changed bytes, to the screen shown) | 27 ms |
| `|CSHOW,1` (changed bytes to the hidden screen + flip, including the wait for the flyback) | 43 ms |
| QIX frame: erase one line, draw one, `|CSHOW,1` | 30 ms |

(Before the compact list. With it, CCUBE.BAS's cube runs at 24 frames a second and QIXMC's two
sets of 20 lines at 38.)

### DMA through /BUSRQ: possible, at a hardware cost

The card could write the CPC's RAM itself: pull /BUSRQ, wait for the Z80 to let go of the bus
(/BUSAK, at the end of its current machine cycle), then drive A0-A15, D0-D7, /MREQ and /WR, and
the Gate Array does each write in its CPU slot.

- **Gain:** about 1-1.25 us a byte (the Gate Array takes a CPU access once a microsecond, and
  with no CLOCK pin the card has to hold each write for a full slot). A full 16K in about 20 ms
  (one frame) instead of 113 ms, and changed bytes faster still, with no Z80 code at all.
- **Pins:** /BUSRQ (out, open drain), /MREQ (in and out) and, best, /BUSAK (in). All three see
  5 V, so they need 5 V tolerant pins, and **none is free**: GPIO39, the only one off the bus,
  carries the module's own LED (470 ohm to GND, on the module). The card would need a board
  change: for example /MREQ on GPIO39 with that LED taken off the module, /BUSRQ on a 3.3 V pin through a
  series resistor or a small open-drain buffer, and /BUSAK replaced by a fixed wait of about
  10 us.
- **Side effects:** the Z80 stops while the card holds the bus; the Gate Array's interrupt
  waits until it is let go (taken late, not lost), so the firmware's 300 Hz ticker and the
  keyboard scan pause for the transfer.
- **Not testable yet:** the timing against the Gate Array has to be tried on a real CPC, and
  the emulator does not model a bus master (it can be added).

Recommendation: the changed-bytes copy and the double buffer get most of the benefit now, with
no hardware change. If the next board revision can give two more 5 V pins, add /BUSRQ and /MREQ
and DMA becomes a firmware feature.

## HDMI out (DVI)

- **720x576 at 50 Hz** (CEA-861's PAL mode: 27 MHz, every TV takes it, 4:3 like a CPC monitor, 50
  pictures a second like the CPC), or 640x480 at 60 Hz for a monitor that won't take 576 lines
  (`|SCREEN,n,1`), or 800x600 at 60 Hz (VESA, positive syncs: `|SCREEN,n,2`). Through HSTX on GPIO 12-19 (`pins.h`'s order, each through about 270 ohms).
  Based on Raspberry Pi's `dvi_out_hstx_encoder` example.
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
- **The CPC's screen:** no frame buffer. Each line is drawn into one of two 720-dot line buffers in
  24-bit colour (they borrow the start of the frame buffer) in the scan-out interrupt, a pair of
  output lines ahead, and each is sent twice: all 720 x 288 at 720x576, centred at 800x600 (40
  dots each side, 12 lines above and below), the middle 640 x 240 at 640x480. Measured: 26 us a
  CPC line, 14,400 a second (17,400 at 800x600).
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
- **Core 0's share** (`dvistat`, measured 2026-11-29): the V9990's picture 1.2% (720x576) / 2.2%
  (640x480) / 2.5% (800x600), the CPC's 38.5% / 35.8% / 47.2%. The emulator's timing model charges
  every command the difference, so coprocessor work runs slower while the CPC's screen is shown.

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
  microsecond after the CRTC addresses it). The monitor: a line from each HSYNC, the picture 720 x
  288 CPC dots from 15.5 characters after the HSYNC starts and 28 lines after the VSYNC starts (the
  usual screen in the middle, 40 dots and 44 lines of border). After the frame's last line, the
  next VSYNC's lines are black.
- **The frame store:** each line is 46 characters (the two screen bytes, or border, or black) and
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
| ROM slots (3) | 48 KB |
| the V9990's VRAM, the first 64K of each half (VRAM0 and VRAM1): both B1 pages, page 0 of the 512-wide modes | 128 KB |
| DVI frame buffer (the CPC's line buffers borrow its start) | 150 KB |
| the texture being drawn: a slot texture or v7's (`texv`, one buffer for both), up to 16 KB | 16 KB |
| bus rings, read table, queues, line buffers, the console's cells, code run from SRAM (the drawing loops, the maths engine, the double and float routines, every command's start): the rest of .data and .bss | about 120 KB |
| the record rings with their times: events 512, writes 512 (the CPC's screen copy) | 7 KB |
| heap (V9990 object, USB) | 8.3 KB, 4.4 KB of it used (the console's `info` shows it) |

The V9990's VRAM is split (`V9990Vram` in `v9990_core.h`): physical addresses 0-&FFFF and
&40000-&4FFFF (the first 64K of each half) are in SRAM, the rest in PSRAM. Every access goes through
the one mapping (the V9990 core, the coprocessor's `fd_at`, card memory's `mem_ptr`), and a picture
row never crosses the 64K line, so runs stay runs. `emulator-tests/test_vramsplit.cpp` checks the
split against one block (3.4 million reads, dots and DVI lines).

PSRAM (8 MB): V9990 VRAM at 0 (the rest of it, above), then the coprocessor's Z-buffer (&280000) and textures (&300000)
by default, fonts 1-7 (&380000), sprite shapes (&400000), what each moving object hides
(&440000 for V9990 page 0, &450000 for page 1), the sprite masks (&480000) and the 3D
models (&4C0000), their faces' texture corners (&4C8000), the texture slots (&520000, 16K each)
and the copy of the CPC's 64K (&580000).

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
- **The flash at 126 MHz** (the boot set clk_sys / 3: 84 MHz at 252): every code fetch the cache
  misses is a flash read.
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
floats and catches 50 Hz hum: 50 "resets" a second, each clearing the V9990, so there it keeps
drawing; on the card the CPC drives /RESET.)

**The picture in SRAM.** Both B1 pages now live in SRAM (the ROM slots went from 16 to 3 for it),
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
fitted from the bench by `emulator-tests/fit_timing.py` (base cost + cost a dot of each kind, a
canvas byte, a memory byte, a texel; within 6 % of every bench case). The coprocessor stays BUSY,
with its results held back, until the card would have finished. A command that finds the card
idle first waits half a DVI line, and pictures finish only as fast as the lines core 0 has left
make them. `CPCSE_ULTRABOOST_FAST=1` gives the old instant card.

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
  src/dvi.c / .h                  HSTX DVI out, frame buffer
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
background ROMs 1-7, and 7 is AMSDOS. At boot it prints `Ultraboost v0.1 (2 free ROM slots)`.

| RSX | Does |
|---|---|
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
| `\|GFX[,0\|60\|50]` | A fresh start at 60 pictures a second (`\|GFX,50`: 50): the V9990 reset (P#7 SRS: every register, the command engine), then B1 with the cursors off, palette 0 black, cleared; the card's drawing state reset too (objects forgotten and stopped, models' last drawings, `\|SMAP`, viewport, a Mandelbrot being drawn; shapes, models and fonts stay defined) and the text style. `\|GFX,0` turns its display off |
| `\|GBUF,on` / `\|GFLIP[,0]` | V9990 double buffer on (1) or off (0) / show the page just drawn and wait until it is on screen (`,0`: do not wait; see "Drawing on the V9990 without tearing") |
| `\|GCLS,c` | Clear to colour c |
| `\|SCREEN,n[,o]` | What the card's HDMI output shows: n = 0 the V9990's picture, 1 the CPC's own screen (shown from power-on and after a reset); o = 0 720x576 at 50 Hz (the default), 1 640x480 at 60 Hz, 2 800x600 at 60 Hz |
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
page (`|GBUF`, `|GCLS`, `|GFLIP`), against 168 `|GLINE`s (each line rubbed out, then drawn) before:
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
| `\|GTEXT,x,y,c,"text"` / `\|CTEXT,x,y,ink,"text"` | Text on the V9990 / the canvas |
| `\|FONTGET,n` / `\|FONTSAVE,n` | The CPC's font into card font n / keep font n in flash |
| `\|SDEF,id,w,h[,key]` | A new shape (up to 64x64), all see-through |
| `\|SROW,id,row,"..12.."` | A row: "." see-through, a hex digit = what `\|SMAP` says (when the row is set) |
| `\|SMAP,digit,value` | What a hex digit stands for (at the start, itself: CPC inks) |
| `\|GSPR,id,x,y` / `\|CSPR,id,x,y` | Put a shape on the V9990 / the canvas |
| `\|OBJ,n,id,x,y` | Moving object n (0-15) is shape id at x,y (id -1: none) |
| `\|GOBJS` / `\|COBJS` | Move all the objects on the V9990 / the canvas |
| `\|HIT,a,b,@r` | r = 1 when objects a and b overlap |
| `\|MRESET` / `\|MZOOM,x,y,f` | The whole set / centre on dot x,y, f 32 = 2x in, 8 = 2x out |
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
  maths) and setup last (fonts, ROMs, I2C, SPI).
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

## The test disc (examples/ultraboost/ultraboost.dsk)

`RUN"DISC"` gives a menu (it puts the CPC's inks back to the firmware's and resets the V9990, so nothing a program left behind reaches the next one). The BASIC programs are plain ASCII in `examples/ultraboost/disk/` (AMSDOS loads an
ASCII file as if it were typed); the machine code is in `examples/ultraboost/asm/`. `python -I examples/ultraboost/make_disk.py`
assembles the machine code and builds the disc.

| Program | What it shows |
|---|---|
| SELFTEST | Every command, PASS, FAIL or SKIP, each checked by reading the result back (82 checks). Two programs: SELFTEST runs the first half and then SELFTST2 (the whole was too big for the 16K below &4000 that `MEMORY &3FFF` leaves: "Memory full" once failures added their names). Each half starts clean (`MEMORY &3FFF`, ROM 20 unmapped, `|GFX`); the counts go from one to the other at &9000 (fails), &9001 (passes), &9003 (skips), the failed names from &9400; &9002 = 170 when it finished |
| INFO | `|UB`, `|ROMS`, `|COPRO`, the test and ID ports |
| GFXTEST | The V9990 drawing commands, a key a step |
| CANVAS | The CPC canvas in modes 0, 1, 2 |
| MATHS | The maths RSXs against BASIC's own |
| V9990 | The V9990 itself: palette, VRAM, its LMMV and LINE commands |
| ROMDEMO | HELLO.ROM into card ROM 4, a reset, then `|HELLO` |
| TEXT | Both fonts and sizes 1-4, on both screens |
| MANDEL | A Mandelbrot explorer, V9990 or CPC mode 0 (cursor keys, SPACE zooms) |

Demos and games come in pairs, BASIC and machine code (MC):

| BASIC | MC | What |
|---|---|---|
| CUBE (V9990), CCUBE (CPC) | CUBEMC | A spinning 3D cube (`|MDEF`, `|GMODEL`, `|CMODEL`); the MC one spins and bounces a cube, a pyramid and an octahedron, on either screen |
| DUAL | DUALMC | Three 3D shapes on BOTH screens at once, each double buffered (`|BMODEL`); MC: spinning and bouncing |
| SOLID | SOLIDMC | The same, solid and lit (`|MFACES`) |
| TEXCUBE | - | A textured cube: the texture drawn with the G commands, grabbed (`|TEXGRAB`) and put on the faces (`|MTEX`), perspective correct and lit |
| VECTORS | - | The maths engine: a wavy surface of 49 points turned (`|MEULER`), seen by a camera (`|MLOOK`, `|MPERSP`, `|MMUL`) and projected in one `|MPROJ` a frame |
| BOING | BOINGMC | A red and white ball bouncing in a room, on the V9990 or the CPC screen, its bounce on the AY (see "The bouncing ball") |
| - | RACERMC | ULTRA RACER: a pseudo-3D racing game of solid 3D models, on the V9990 (map and score on the CPC) or the CPC screen (see "The racing game"); machine code only (BASIC was too slow) |
| TILES | TILESMC | P1: two tile layers scrolled by the chip, hardware sprites, the frame interrupt (BASIC 8 balls moved by the card, MC 64 moved by the Z80) |
| SCROLL | - | A 256 x 256 picture rolled by `|GSCROLL`, one call a frame (machine code would add nothing) |
| CONSOLE | - | `|GCON`: the V9990 as a text screen (the hooks are in the ROM, so there is nothing for machine code to do) |
| QIX | QIXMC | Bouncing lines on the CPC screen, double buffered (MC: two sets of 20, mode 0) |
| DISCS | DISCSMC | Random discs, boxes and triangles on the V9990, with the count a second |
| SPRITES | BLOBS | Moving objects over a Mandelbrot, both screens (BASIC: `|OVEL` moves them) |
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
| The old CUBE.BAS (maths in BASIC, 24 `|GLINE`s), a frame | 898 ms |
| CUBE.BAS now (`|GMODEL`), a frame | 20 ms (49 a second) |
| CUBEMC, three shapes on the V9990 / the CPC screen | 50 / 25 frames a second |
| DUALMC, three shapes on both screens at once | 25 frames a second (both) |
| DUAL.BAS, three shapes on both: 6 `|GMODEL`/`|CMODEL` calls / 3 `|BMODEL` | 12 / 16 frames a second |
| A BASIC `|GMODEL` / `|CMODEL` call (8 parameters) | 6 ms each |
| `A=(A+3) AND 255` / `A=A+3` | 2.4 / 1.6 ms |
| DISCS.BAS / DISCSMC | 27 / 784 shapes a second |
| A BASIC `|OBJ` / `|HIT` call | 2.6 / 4.1 ms |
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
| SOLID 3D, both screens (BASIC) | 16.4 fps | RACER, V9990 (MC) | 31.4 fps |
| SPRITES, V9990 (BASIC) | 59.8 fps | RACER, CPC screen (MC) | 14.4 fps |
| SPRITES, CPC screen (BASIC) | 50.0 fps | SNAKE (MC game) | paced: 6 steps/s |
| TEXTURED CUBE (BASIC) | 38.8 fps | SOLID 3D, both screens (MC) | 22.8 fps |
| TILES + hw sprites (BASIC) | 17 fps | TILES + hw sprites (MC) | 57 fps |
| 3D MATHS surface (BASIC, \|GLIST) | 6.6 fps |  |  |

SNAKE moves at its own pace (a step every few frames), so it gets steps a second, not frames.

## Using the card in CPCSyntaxError

CPCSyntaxError 0.20.0 has the card as a preview. It compiles the card firmware's own device code
(`src/ultraboost`: `rom.c`, `devices.c`, `copro.c`, `cpcvid.c`, `v9990_port.cpp`,
`v9990_core.cpp`) with a PC version of the bus and the HAL (`src/core/ultraboost.cpp`). So the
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

**HDMI:** at power-on and after each reset the card's HDMI output shows its V9990, as a real
V9990 does: black until a program turns the V9990's display on. `|SCREEN,1` (or the coprocessor
command `&15` with 1, 0) shows the CPC's screen; `|SCREEN,0` the V9990 again.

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
(both screens of each are saved).

A rewind of the emulator's timeline does not restore the card (the firmware keeps its state in
C globals).

## Bring-up tests on the real card

```
OUT &FF7E,170:PRINT INP(&FF7E)     ' 170 = I/O writes and reads work
PRINT HEX$(INP(&FF7F))             ' 55  = card ID
PRINT INP(&FF57)                   ' 3   = ROM slots
|UB                                ' the ROM path works too
```

## Status

- **Builds** with no warnings (pico-sdk 2.3.1). **Not tested on hardware.** The device code
  (ROMs, ports, coprocessor, V9990 and its staging) is tested in the emulator. These can only be
  tested on the board:
  - the PIO/DMA timing;
  - the PSRAM init;
  - the DVI output;
  - core 0's speed (V9990 clock + coprocessor + rendering).
- Done: pin plan, ROM path, ROMDIS, ROM select, ROM slots and manager ports, built-in ROMs, I/O
  decode, event rings, test/ID ports, /RESET, /INT (the V9990's frame interrupt, `|GINT`), the
  Ultraboost ROM, CPC number formats, the V9990 (shared with the emulator; B1 double buffer,
  hardware scroll, P1 tiles and sprites, B3 text console), the coprocessor (solid 3D models),
  PSRAM, DVI.
- Next:
  - measure on the board;
  - a faster per-line renderer for DVI;
  - save pseudo ROMs to flash.
- Known clash: the Amdrum decodes &FFxx only partly, so it clashes with &FF40-&FF7F.
- ROMDIS: the card drives it high and releases it (no drive low), so another ROM board can share
  the line. GPIO20 also has its pull-down on, as a back-up for the CPC's own pull-down.
