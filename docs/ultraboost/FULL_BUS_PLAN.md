# Full bus plan: the card in control of the CPC

**Agreed 24 December 2026. Steps 0, 1 and 2 are done** (464 fixes; pins, wiring sheets, I2C and SPI out; the bus
takeover, its commands and tests), but for the KiCad board. The takeover is tested in the emulator (464, 664, 6128) and
on the card's own pins with no CPC attached. **It has not been on a real CPC yet**: that is steps 3 to 5. Points marked
**(check)** are not confirmed by a schematic or a measurement.

## In short

- GP40-GP46 (now the I2C and SPI ports) go to the CPC bus. The card can then stop the Z80 and read and write the
  CPC's memory and I/O itself, reset it, and freeze it.
- The same card and wiring suit the 464, 664 and 6128. The firmware finds out which kind it is on.
- Extra parts: one 8-channel level shifter module (BSS138 type, the user has one), and a Schottky diode for RAMDIS (can wait).
- It costs the I2C and SPI ports, with their `|I2C...` and `|SPI...` commands.
- Extra RAM for a 464 is wired for, but not promised: see "RAM for a 464".

## 464, 664 and 6128

| | 464 | 664 | 6128 |
|---|---|---|---|
| RAM | 64K | 64K | 128K |
| Banking PAL (`OUT &7Fxx,&C0-&C7`) | none: does nothing | none | yes |
| RAMDIS high stops internal RAM **reads** | yes | yes | yes |
| RAMDIS high stops internal RAM **writes** | **no** | **no** | yes |
| BASIC | 1.0 | 1.1 | 1.1 |
| ROMs looked for at start-up | 1-7 | more | more |
| Disc drive | only with an add-on (DDI-1, M4) | built in | built in |
| Tape motor to look out for | built in | external | external |

What that means:

- **Taking over the bus works the same on all three.** It doesn't involve the PAL. On a 6128 the card sees memory
  through the banking in force, as the Z80 does, and must put the banking back as it was.
- **RAMDIS is where they differ.** On a 6128 it goes to the PAL, which cuts the RAM off completely. On a 464 or 664
  it only reaches the gate on the read latch (IC112/IC114), and the Gate Array drives the RAM's write directly.
  So a write meant for extra RAM also lands in the internal RAM, perhaps on the screen.
- **The way round it** is what existing 464 RAM cards do: pull /RD low during such a write, so the Gate Array takes
  it for a read, with RAMDIS and ROMDIS high so nothing else drives the data lines. The card already has /RD on a
  pin that can drive.
- **Mode &C3** also needs A15 forced high against the Z80. That is a real fight between two outputs, so it is left out.
- **Telling them apart:** the card selects bank &C4, writes a test byte at &4000 and looks whether the main RAM
  changed, then restores it. This tests what matters (is there banking?), so a 464 with a RAM card is also right.

## Pins

| Module pin | Now | Proposed | CPC pin | Through |
|---|---|---|---|---|
| GP34, 35, 36 | /IORQ, /RD, /WR in | the same, also **out** while the card has the bus | 31, 32, 33 | direct |
| GP0-10, 29-33 | A0-A15 in | the same, also **out** | 3-18 | direct |
| **GP37** | /RESET in | **/MREQ** in and out | 28 | direct (5 V tolerant pin) |
| **GP40** | SPI MISO | **/BUSRQ** out | 37 | level shifter |
| **GP41** | SPI CS | **/BUSAK** in | 38 | level shifter |
| **GP42** | SPI SCK | **/NMI** out | 36 | level shifter |
| **GP43** | SPI MOSI | **READY** in | 39 | level shifter |
| **GP44** | I2C SDA | **RAMDIS** out | 45 | Schottky diode |
| **GP45** | I2C SCL | **/RESET** in | 41 | level shifter |
| **GP46** | spare | **BUS RESET** out | 40 | level shifter |

/IORQ, /RD, /WR and /MREQ end up on four pins in a row (GP34-37). GP47 stays the PSRAM's: never use it.

**Why /RESET moves:** GP40-47 are not 5 V tolerant, and /MREQ has to be driven as well as read. It needs a tolerant
pin, and /RESET is only read, so it can go through the level shifter.

### The parts

- **Level shifter module:** eight small transistors and 10 kohm (`103`) resistors, holes marked HV1-8, HV, GND and
  LV1-8, LV, GND. Each line is only ever pulled low, and the resistors bring it high again, so at start-up and while
  the card is being flashed it leaves the CPC's lines alone.

| Pico side | Module | Module | CPC side |
|---|---|---|---|
| 3V3 | LV | HV | +5 V, pin 27, **before** the Schottky diode |
| GND | GND | GND | GND, pin 2 or 49 |
| GP40 | LV1 | HV1 | 37 /BUSRQ |
| GP41 | LV2 | HV2 | 38 /BUSAK |
| GP42 | LV3 | HV3 | 36 /NMI |
| GP43 | LV4 | HV4 | 39 READY |
| GP45 | LV5 | HV5 | 41 /RESET |
| GP46 | LV6 | HV6 | 40 BUS RESET |
| - | LV7, LV8 | HV7, HV8 | spare, leave open |

  The firmware drives GP40, GP42 and GP46 as open drain (low, or let go). READY may rise too slowly through 10 kohm for
  copying in step with it **(check on a scope)**; the first version doesn't use it. If it matters, READY alone gets
  a 74LVC245 or 74LVC1G17 later. A0-A15, D0-D7, /IORQ, /RD, /WR and /MREQ stay **direct**: the module is too slow.
- **Diode** for RAMDIS: BAT85 or 1N5817, anode at GP44, cathode at CPC pin 45. The card can raise the line, and 5 V
  from another card can't come back. It needs a pull-down on the CPC side, as ROMDIS has **(check with a meter)**.

### Left out, and why

| Signal | Why |
|---|---|
| /M1 | An interrupt acknowledge shows anyway as /IORQ low with neither /RD nor /WR. For tracing Z80 code it could go through a fast buffer to GP39, giving up the status LED |
| /RAMRD | /MREQ and /RD low with /ROMEN high says the same |
| READY **out** | The card answers in about 0.12 us and has no need to slow the Z80. How the Gate Array drives READY is unknown, so driving it is a risk |
| /RFSH, /HALT, CLK, CURSOR, LPEN, SOUND, /EXP | Nothing here needs them, and there are no pins left |

## Taking the bus

1. Pull /BUSRQ. The Z80 finishes its machine cycle, lets go of the lines and pulls /BUSAK low. If that hasn't
   happened in 50 us, let go and report it.
2. For each byte: address and data out; /MREQ low, then /RD or /WR; hold; release in the opposite order.
3. Card's lines back to inputs **first**, then release /BUSRQ.

**Speed.** The Gate Array gives the processor one memory slot a microsecond.

| Copying 16K to the screen | Time |
|---|---|
| The card, holding each byte 2 us (as it is now, no timing to get right; measured on the card) | 55 ms, 45 of them with the Z80 stopped |
| The same with the CPC's picture on HDMI, which takes half of that core | 113 ms |
| The card in step with READY **(check on a scope)** | about 17-20 ms |
| Z80 now, reading from the card | 113 ms |

**In the firmware:** a plain CPU loop, in SRAM, switching the pins from PIO for as long as it holds the bus. Holding a
byte too long only writes the same byte again, so an interrupt in the middle does no harm to memory. That needs no PIO
space (4-13 instructions free per block) and no DMA channel (all 16 are used). I expect 1-2K of SRAM, of about 8K spare.
The bus recorder keeps running, so the card's copy of the CPC screen follows its own writes.

### Rules the firmware keeps

- **Off until asked for.** The card starts as a listener, exactly as now.
- **1 ms at most per hold**, then the Z80 runs for 250 us at least (with less, the firmware's interrupts pile up and
  `TIME` runs slow: tried in the emulator). The Gate Array's interrupts come every 3.3 ms and one that waits
  too long is lost. (The display refreshes the RAM, not the Z80, so refresh is not the limit **(check)**.)
- **Never during a disc transfer:** the disc controller wants a byte serviced about every 26-32 us. The card sees the
  &FBxx accesses and waits.
- **Only the display's scan-out may interrupt a hold.** Making a V9990 picture's rows takes over 1 ms at a time; it is
  done well ahead, and catches up between two holds.
- **Never while the tape motor runs** (&F6xx, bit 4; the keyboard scan lets it go for some us, so off counts after 500): tape loading is timed by the program. This matters most on a 464.
- **Reads get ROM where a ROM is on.** To read the RAM under it, the card switches the ROM off with its own OUT, and
  back afterwards. It already knows the current setting.
- **I/O writes** only where a repeated write is harmless (Gate Array, CRTC). Not the disc controller.
- **Never two drivers:** with /BUSAK high, the card drives nothing but what it drives today.

### As built (step 2)

- `firmware/src/cpcbus.c`: jobs, holds and the rules above (the emulator runs the same file). `hal_bus.c`: the pins.
- Commands: `|BPUT`, `|BGET`, `|BFILL`, `|BUS`; `|CSHOW` and `|SONGPUT` use the bus by themselves. When the bus doesn't
  answer, or a disc is being read, they fall back to the Z80 as before, so a card without the level shifter still works.
- Tests: `emulator-tests/bus_test.py` (every rule counted by a referee in the emulator), `rate_test.py` (screens a
  second with and without the bus); on the card, the console's `bustest` with **no CPC connected**.

## What it gives

- Screens, sprites and loaded files put straight into the CPC's RAM, with no Z80 code.
- Programs sent from the PC over USB and started. Snapshots saved and restored (the Z80's registers need the /NMI step).
- Reset and freeze from the PC. A look at any memory while the CPC runs.
- On a 464: 16K blocks kept in the card's 8 MB and swapped in and out at 17-40 ms each.

### RAM for a 464

Real banked RAM (6128 software on a 464) is a separate and harder job. The card would have to answer **every** memory
read in a few hundred ns. 64K doesn't fit in the SRAM that is left (about 8K), and the PSRAM is shared with the V9990,
the CPC screen and the sound. I would measure the PSRAM's worst answer time on the module first, with everything
running, and only then say yes or no. If no: an ordinary 464 RAM card next to the Ultraboost. The block swapping
above works either way.

## 464 power

The documentation says to take no more than about 100 mA from a 464's +5 V. The card may well need more: the figure for
the module must be measured. If it does, power the MX4 board or the card from its own 5 V supply, never both at once.

## Order of work

| Step | What | Needs |
|---|---|---|
| 0 | **464 fixes to the disc programs** (below) | nothing: emulator only |
| 1 | `pins.h`, HARDWARE.md, PINOUT.html, KiCad, wiring sheets, phone pages, wiretest. I2C/SPI commands and their tests out | your yes |
| 2 | Bus master added to the emulator; firmware engine and commands; tests on 464, 664 and 6128 | step 1 |
| 3 | Real CPC, listening only: the existing bring-up, now also /MREQ, /BUSAK, READY | wiring |
| 4 | /BUSRQ alone: does /BUSAK answer, does the CPC carry on? USB console: `busrq` (it drives nothing else) | step 3 |
| 5 | Read a few bytes (`cpeek 4000`), write some (`cpoke 4000 1 2 3`), then `\|BUS`, SELFTEST and `RUN"BUS"`; then in step with READY | step 4 |
| 6 | RAMDIS and /NMI; PSRAM measurement for 464 RAM | step 5 |

Do step 1 **before** soldering: /RESET changes pins. The present wiring still works for a card without the full bus,
and the new parts can be added to it later if /RESET is moved.

## Step 0: what the 464 test showed (emulator, 24 December 2026; fixed)

- **664:** all disc programs ran; nothing depends on the PAL.
- **464** (with an M4 board, as it has no drive), two things in the BASIC programs, both fixed for every model:
  - BASIC 1.0 doesn't take text directly in a command: `|GTEXT,0,0,&FF,"FPS"` gives "Type mismatch". It needs
    `A$="FPS":|GTEXT,0,0,&FF,@A$`. 17 programs.
  - A `|` in a comment is taken for a command: at RUN, BASIC runs on past the end of that line. Some programs then
    stopped with "Syntax error in 8365", others only lost the lines after it. 15 programs; `make_disk.py` now
    refuses it.
- To repeat it: `set UB_MODEL=cpc464` (or `cpc664`), then `python -I emulator-tests/test_disk.py`, and **look at the
  pictures**: a program that stopped with an error still exits 0.

## Sources

- D. Thomson, *The Ins and Outs of the Amstrad CPC464*, p. 98-99: /BUSRQ, READY, RAMDIS, the 100 mA. It says the Z80 lets
  go after the *instruction*; it is after the machine cycle.
- Trevennor, *Expanding your Amstrad CPC*, p. 293-294: reset lines. It gives RAMDIS as active low; *Amstrad Action* 96
  p. 21, Thomson and the working card below all say high.
- Service manual circuit diagrams, as noted in the emulator's `memory.h`: RAMDIS with and without the PAL.
- [revaldinho's universal RAM card](https://github.com/revaldinho/cpc_ram_expansion/wiki/Universal-Amstrad-CPC-RAM-Card)
  (`cpld_ram1m.v`): how a RAM card drives /RD and A15 on a 464. GPL: read for the method, no code taken.
- [CPCWiki, Gate Array](https://www.cpcwiki.eu/index.php/Gate_Array): memory slots, refresh.
