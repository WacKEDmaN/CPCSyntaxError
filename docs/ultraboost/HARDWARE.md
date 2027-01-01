# Ultraboost: building the card

Everything needed to wire the card:

- the CPC side;
- the RP2350 module side;
- power;
- the DVI output for the V9990's picture;
- the parts;
- how to bring it up.

The firmware (`firmware/src/pins.h`) and this document must agree. If a pin moves, change both.

> **Status (2026-12-11):** the module runs on its own: PSRAM, the coprocessor and HDMI (every output,
> checked with a capture stick). **The CPC's bus has never been connected:** its PIO/DMA timing is
> still untried. Wire it in two stages: "Bring-up" at the end.

## What the card is

- One **Waveshare Core2350B2** module: RP2350B, 48 GPIO, 16 MB flash, 8 MB PSRAM.
- A **CPC expansion connector**: the 38 signals the card uses, +5 V and GND.
- An **Adafruit DVI Breakout** (product 4984) for the V9990's DVI picture. It plugs into the
  card and is driven straight from GPIO 12-19 (HSTX). It carries the HDMI socket and the series
  resistors.
- A Schottky diode, decoupling, a resistor, two buttons and an SWD header. All of it is on the
  board. There is no LED on the card: the module has its own on GPIO39, and the firmware
  drives that one.

Most CPC signals go straight to a 5 V tolerant RP2350 pin (GPIO 0-11 and 20-38; see "5 V signals" below).
Six slow ones go through an 8-channel **level shifter module**, and RAMDIS through a diode ("The full bus" below). The bus is decoded by the
RP2350's PIO state machines.

## Parts

| Qty | Part | Notes |
|---|---|---|
| 1 | Waveshare **Core2350B2** (RP2350B, 8 MB PSRAM) | 64 pins at 2.54 mm. The B0 (no PSRAM) and B1 (2 MB) will not do: the V9990's VRAM and the coprocessor's memory are in the 8 MB PSRAM |
| 1 | Waveshare **RP-Tiny-Adapter-B** and its 6-pin FFC cable (or buy the "-Kit") | USB-C for flashing the firmware, through the module's 0.5 mm 6-pin FPC connector |
| 1 | CPC expansion connector | 464, 664 and most 6128s (this project's too): a 50-way (2 x 25) 0.1 in card-edge socket, or an MX4 board. Some 6128s and the Plus machines: a 50-way Centronics-type plug. Its moulded contact numbers (1-25, 26-50) are not the CPC's: go by the signals |
| 1 | **Adafruit DVI Breakout Board** (product 4984) | HDMI socket with 220 ohm series resistors on board. Any monitor or TV that takes 640x480 at 60 Hz |
| 1 | 11-pin and 3-pin 2.54 mm headers (come with the breakout) | The breakout plugs into the card on these |
| 1 | Schottky diode 1N5817 (1 A, DO-41, through-hole) | CPC +5 V into the module's VBUS: stops USB power from flowing into the CPC |
| 2 | 10 uF electrolytic (5 mm radial, 2 mm pitch, 10 V or more) + 100 nF ceramic disc (2.5 mm pitch) | On VBUS, by the module. Mind the electrolytic's + lead (square pad) |
| 1 | 1 kohm resistor, 1/4 W axial (R1) | The breakout's 5V pin = HDMI pin 18 (+5 V to the monitor). Monitors only sense this pin (or read their EDID chip from it), so the resistor is plenty and limits a short to 5 mA. No polyfuse needed |
| 2 | Push buttons | RUN (reset the module) and BOOTSEL |
| 4 | 2 x 8 female header, 2.54 mm (J6-J9) | The module's socket: soldered into its 64 holes as a pinwheel (each takes 2 rows of 8 along one side), the module plugs in |
| 1 | 1 x 3 pin header, 2.54 mm (J3) | SWD (for a Pico Probe) |
| 1 | 8-channel level shifter module, BSS138 type | /BUSRQ, /BUSAK, /NMI, READY, /RESET, BUS RESET. One small 3-legged transistor a channel and `103` resistors. Not the one-chip TXS0108E or TXB0108 kind |
| 1 | Schottky diode, BAT85 or 1N5817 | RAMDIS only: leave it off until the card gets RAM expansion |

## The CPC expansion port (50 way)

The numbers are the PCB edge connector's (464, 664, 6128) and an MX4 slot's. Odd pins are on
one row and even pins on the other, with pin 1 (SOUND) and pin 2 (GND) at the same end. Seen from
behind the CPC, the odd pins are on top and pin 1 is at the right, pin 2 below it.

- **The card's header (hand-wired or KiCad), as on real MX4 cards:** parts side up with the edge towards you,
  the odd pins are the joints nearest the edge, pin 1 at the left end; the even pins are behind them. Nine
  cards' board files agree (LambdaSpeak 4, revaldinho's, rabs664's, Rebobinando's). Turned upside down, the
  pins are the CPC's picture: pin 1 top right, pin 2 below it.

The ribbon and the MX4 go straight through, pin to pin. The arrow moulded on an IDC connector is usually at the other end, at CLK (pin 50). Both views are drawn in
`hardware/mx4/wiring_top.png`. Before
wiring, check against the computer itself with a meter: pins 2 and 49 are GND, and pin 27 is +5 V.
(Pin list: the CPC 464 and 6128 manuals, as quoted in the CPC documentation library; three
sources agree.)

The `*` marks an active-low signal. "Module" is the Core2350B2 pad, named as on its
silkscreen and Waveshare's pin picture.

| CPC pin | Signal | Dir (card) | Module | Notes |
|---|---|---|---|---|
| 1 | SOUND | - | - | not used |
| 2 | GND | - | GND | |
| 3 | A15 | in | **GP33** | |
| 4 | A14 | in | **GP32** | |
| 5 | A13 | in | **GP10** | |
| 6 | A12 | in | **GP9** | |
| 7 | A11 | in | **GP8** | |
| 8 | A10 | in | **GP7** | |
| 9 | A9 | in | **GP6** | |
| 10 | A8 | in | **GP5** | |
| 11 | A7 | in | **GP4** | |
| 12 | A6 | in | **GP3** | |
| 13 | A5 | in | **GP2** | |
| 14 | A4 | in | **GP1** | |
| 15 | A3 | in | **GP0** | |
| 16 | A2 | in | **GP31** | |
| 17 | A1 | in | **GP30** | |
| 18 | A0 | in | **GP29** | |
| 19 | D7 | in/out | **GP28** | |
| 20 | D6 | in/out | **GP27** | |
| 21 | D5 | in/out | **GP26** | |
| 22 | D4 | in/out | **GP25** | |
| 23 | D3 | in/out | **GP24** | |
| 24 | D2 | in/out | **GP23** | |
| 25 | D1 | in/out | **GP22** | |
| 26 | D0 | in/out | **GP21** | |
| 27 | +5 V | power | VBUS, **through the Schottky diode** | see "Power" |
| 28 | *MREQ | in, out later | **GP37** | straight, 5 V tolerant pin |
| 29 | *M1 | - | - | not used |
| 30 | *RFSH | - | - | not used |
| 31 | *IORQ | in | **GP34** | |
| 32 | *RD | in | **GP35** | |
| 33 | *WR | in | **GP36** | |
| 34 | *HALT | - | - | not used |
| 35 | *INT | out, open drain | **GP38** | the V9990's interrupt. Devices on /INT must be open-collector |
| 36 | *NMI | out, open drain | **GP42** | through the level shifter, channel 3 |
| 37 | *BUSRQ | out, open drain | **GP40** | through the level shifter, channel 1 |
| 38 | *BUSAK | in | **GP41** | through the level shifter, channel 2 |
| 39 | READY | in | **GP43** | through the level shifter, channel 4 |
| 40 | *BUS RESET | out, open drain | **GP46** | through the level shifter, channel 6: low resets the CPC |
| 41 | *RESET | in | **GP45** | through the level shifter, channel 5: the CPC's reset, out to the card |
| 42 | *ROMEN | in | **GP11** | the Gate Array's ROM read |
| 43 | ROMDIS | out | **GP20** | high = the CPC's own upper ROM off. The CPC has a 1 kohm pull-down on it |
| 44 | *RAMRD | - | - | not used |
| 45 | RAMDIS | out | **GP44** | through a diode, for later: high = the CPC's RAM off |
| 46 | CURSOR | - | - | not used |
| 47 | LPEN | - | - | not used |
| 48 | *EXP | - | - | not used |
| 49 | GND | - | GND | |
| 50 | CLK (4 MHz) | - | - | not used |

That is 38 signals, plus +5 V and both GNDs. **Do not connect** anything marked "not used".
Several of those are outputs of the CPC, and some module pins are already taken.

## The module, pin by pin

| GPIO | Use | Dir | To |
|---|---|---|---|
| GP0-GP10 | A3-A13 | in | CPC 15 ... 5 |
| GP11 | /ROMEN | in | CPC 42 |
| GP12-GP19 | DVI (HSTX) | out | The DVI breakout (below) |
| GP20 | ROMDIS | out | CPC 43 |
| GP21-GP28 | D0-D7 | in/out | CPC 26 ... 19 |
| GP29-GP31 | A0-A2 | in | CPC 18 ... 16 |
| GP32 | A14 | in | CPC 4 |
| GP33 | A15 | in | CPC 3 |
| GP34 | /IORQ | in | CPC 31 |
| GP35 | /RD | in | CPC 32 |
| GP36 | /WR | in | CPC 33 |
| GP37 | /MREQ | in (out later) | CPC 28 |
| GP38 | /INT | out, open drain | CPC 35 |
| GP39 | LED | out | the module's own red LED (LED1 + 470 ohm R10 to GND, on the module): on = running, 3 blinks over and over = no PSRAM. Not wired on the card |
| GP40 | /BUSRQ | out, open drain | level shifter LV1, HV1 to CPC 37 |
| GP41 | /BUSAK | in | LV2, HV2 to CPC 38 |
| GP42 | /NMI | out, open drain | LV3, HV3 to CPC 36 |
| GP43 | READY | in | LV4, HV4 to CPC 39 |
| GP44 | RAMDIS | out | diode (stripe at the CPC) to CPC 45; not fitted yet |
| GP45 | /RESET | in | LV5, HV5 to CPC 41 |
| GP46 | BUS RESET | out, open drain | LV6, HV6 to CPC 40 |
| GP47 | PSRAM CS | | **inside the module: do not connect** |
| VBUS | 5 V in | | from CPC pin 27 through the Schottky diode |
| 3V3 (marked 3V) | 3.3 V out | | the level shifter's LV |
| 3V3_EN | regulator enable | | leave open |
| GND | ground | | every GND pad to the ground plane |
| RUN | module reset | | push button to GND |
| BOOTSEL | boot select | | push button to GND (hold while plugging in USB, or press RUN, to get the UF2 drive) |
| SWCLK, SWDIO | debug | | optional 3-pin header (with GND) for a Pico Probe |
| USB DP, USB DM | USB | | not on the card: USB comes through the FPC adapter |
| ADC_VREF | | | leave open |

### Why the pins are where they are

- **5 V tolerance:** every wire straight to the CPC is on GP0-11 or GP20-38. GP40-47 are the ADC pins, and the
  RP2350 pin table does not mark them 5 V tolerant, so their signals go through the level shifter.
- **The ROM path in one PIO block:** one PIO block sees 32 pins, and the numbering wraps at 32.
  D0-D7, A0-A13, /ROMEN and ROMDIS (24 pins) must all be in one block. The only 24 free,
  5 V tolerant pins in one window are GP20-31 and GP0-11, contiguous mod 32. So A0-A2 are on
  GP29-31 and A3-A13 carry on at GP0. **Do not "tidy" this into address order.** The firmware
  checks the order at compile time (`pins.h`).
- **A14, A15 and the strobes** are on GP32-36, which a second block (GPIOBASE 16) sees.
  **ROMDIS** on GP20 is in both windows.

## Power

- The card runs from the **CPC's +5 V (pin 27)** into the module's **VBUS** pad, through a
  1 A Schottky diode (anode at the CPC, cathode at VBUS). The module's own regulator makes
  3.3 V (an ME6217, 800 mA at most).
- **Why the diode:** the USB adapter also feeds VBUS. Without the diode, a USB cable plugged in
  while flashing would push power back into the CPC's 5 V rail. With it, USB powers only the
  module. About 0.3 V is lost, which the regulator does not mind.
- **Decoupling:** 10 uF and 100 nF from VBUS to GND, right by the module.
- **Current:** not measured yet. The RP2350 runs at 384 MHz (above its rated 150 MHz, with the
  core at 1.30 V: the firmware sets it), with the PSRAM and HSTX, so expect a couple of hundred
  mA. Measure it at bring-up.
- **Ground:** both CPC GND pins (2 and 49) and every module GND pad go to one ground plane.

### 5 V signals and power order

The RP2350's fault-tolerant pins take 5 V **only while the chip is powered**. The module is
powered from the CPC's own 5 V, so both come up and go down together. Because of that:

- **Plug and unplug the card only with the CPC off.**
- Never have the CPC on with the card's supply cut (a diode wired backwards, say).
- USB alone with the CPC off is fine: the CPC drives nothing then.

Outputs: the card drives 3.3 V highs into the CPC's 5 V TTL and NMOS inputs. That is above the
2.0 V a TTL high needs.

## Signals that need care

- **ROMDIS (GP20):** the card drives it **high** while one of its own ROMs is selected and A15
  is high (an upper ROM read). Otherwise it **releases** it (input, with the pad's pull-down on
  as a back-up). It never drives it low, so another ROM board can share the line (wired OR).
  The CPC holds the line low with a 1 kohm pull-down, so GP20 must source about 3.3 mA. The pad
  is at the RP2350's default 4 mA drive, which should hold it above 2.6 V. **Check at bring-up**
  that ROMDIS reaches a clean high. If not, raise the pad's drive strength in `bus.c`.
- **D0-D7 (GP21-28):** driven only during a read of a card ROM or of a card port (&FF40-&FF5F),
  and released at the end of the cycle. They also use the default drive strength (4 mA, slow
  slew). If the data looks marginal on a scope, raise both in `bus.c`.
- **/INT (GP38):** open drain. Low while the V9990's enabled interrupt is pending (`|GINT,1`),
  otherwise an input. Other devices on /INT must also be open-collector.
- **/RESET (GP37):** an input. On the falling edge the card resets its ROM state (and unmaps
  any canvas ROMs), the coprocessor and the V9990, as a real reset would.
- **ROM numbers:** the Ultraboost ROM is built in as ROM 5 (`firmware/roms/05_ultraboost.rom`).
  The 464 scans only ROMs 1-7, and ROM 5 stays clear of an M4 board (ROM 6).
- **Address decode:** the card answers I/O reads only at &FF40-&FF5F. It watches every I/O write
  with A13 = 0 for the ROM select (&DFxx), as the CPC decodes it. A device that decodes &FFxx
  only partly (the Amdrum) clashes with &FF40-&FF5F.

### /WAIT (not built)

The card has no /WAIT: programs poll the V9990's TR flag instead, as the GFX9000 allows. If a
wait state is ever needed, GP39 is the only 5 V tolerant pin not on the bus, but the module's own
LED and its 470 ohm resistor load it to GND. It could only be READY (CPC pin 39, open drain) with
that LED (or its resistor R10) taken off the module, and the firmware's LED code removed.

## DVI out (Adafruit DVI Breakout)

The firmware sends 640x480 at 60 Hz (TMDS at 252 Mbit/s) on GP12-19 through HSTX. The breakout
(Adafruit 4984, 30.48 x 19.05 mm) has the HDMI socket and a 220 ohm series resistor on every
TMDS line, so the card has no resistors of its own.

HSTX can drive any lane from any of GP12-19, so the card does **not** use the Pico DVI Sock's
order. It uses the order the module's pins come out in at its bottom left corner (pairs on
neighbouring GPIOs: 12/13 clock, 14/15 lane 0, 16/17 lane 1, 18/19 lane 2). The eight traces
then never cross. `firmware/src/pins.h` (`PIN_DVI_*`) and `dvi.c` set the same order.

The eight traces are routed by `gen_board.py` itself as **four coupled differential pairs**:

- **Coupled:** each pair's halves run side by side, 0.2 mm wide with a 0.22 mm gap, on the top
  layer over the unbroken GND plane (In1), with no vias. They fan out only for the last 2-3 mm,
  at the breakout's header and at the module's pins. That is close to 100 ohm differential on
  a common 4-layer 1.6 mm board. For an exact figure, put your fab's stack-up into its impedance
  calculator and change `TMDS_W` / `TMDS_S` in the script.
- **Lengths:**
  - within each pair the two halves are the same length (to 0.01 mm): a small bump in the
    shorter half makes up what the fan-outs and turns take;
  - all four pairs are the same length too, 43.10 mm: serpentines of the whole pair.
- **Ground:** a row of GND stitching vias runs between neighbouring pairs and below the last
  (25 in all), and the top layer's GND pour fills the space between the pairs. The breakout's own
  GND pins (3, 6, 9) sit between the pairs at the header.
- **Corners:** every corner is an arc; a pair's two halves turn on the same centre.

**Its 11-pin header** (from Adafruit's board file, github.com/adafruit/Adafruit-DVI-Breakout-Board-PCB):

| Breakout pin | Label | Card |
|---|---|---|
| 1 | TXC- (clock-) | GP12 |
| 2 | TXC+ (clock+) | GP13 |
| 3 | GND | GND |
| 4 | TX0- | GP14 |
| 5 | TX0+ | GP15 |
| 6 | GND | GND |
| 7 | TX1- | GP16 |
| 8 | TX1+ | GP17 |
| 9 | GND | GND |
| 10 | TX2- | GP18 |
| 11 | TX2+ | GP19 |

**Its 3-pin header:**

| Pin | Label | Card |
|---|---|---|
| 5 | 5V (HDMI pin 18) | +5 V through the 1 kohm resistor R1. Some monitors wait for it before they show anything |
| D | SDA (DDC) | not connected (no EDID is read: 640x480 is assumed) |
| C | SCL (DDC) | not connected |

**Fitting it:** solder the breakout's headers in with the pins pointing down, then plug it into J2
face up. It sits at the card's left edge, low down (its bottom edge 4 mm above the CPC
header's pins, so a plug clears them), with its HDMI socket out of the left edge.
Its two 2.5 mm holes line up with the card's J2 holes, for M2.5 standoffs, which take the strain
when a cable goes in. The pin 1 pad on the card is square (the TXC- end, the top one).

The picture is 640x480 with each of 240 lines shown twice. The V9990's visible field (borders
included) is scaled to fit. At 60 Hz (`|GFX`, the default) its 240 lines fit exactly. At 50 Hz
(`|GFX,50`) the middle 240 of PAL's 290 are shown.

## The full bus (GP37, GP40-GP46)

Since 24 December 2026 these pins carry the rest of the CPC's bus, so that the card can take it over
([FULL_BUS_PLAN.md](FULL_BUS_PLAN.md): how, and what it is for). They were the I2C and SPI ports; those, and
their commands, are gone. The firmware pulls /BUSRQ only when a command wants the CPC's memory (`|BPUT`, `|BGET`, `|BFILL`,
`|BUS`, `|CSHOW`, `|SONGPUT`); /NMI, BUS RESET and RAMDIS are not used yet. **Not tried on a real CPC yet**: start with the
USB console's `busrq`, then `cpeek` and `cpoke` (FULL_BUS_PLAN.md, steps 4 and 5).

| Pico side | Module | Module | CPC side |
|---|---|---|---|
| pad 3V (under VBUS) | LV | HV | pin 27, +5 V, **before** the Schottky diode |
| GND | GND | GND | GND |
| GP40 | LV1 | HV1 | 37 /BUSRQ |
| GP41 | LV2 | HV2 | 38 /BUSAK |
| GP42 | LV3 | HV3 | 36 /NMI |
| GP43 | LV4 | HV4 | 39 READY |
| GP45 | LV5 | HV5 | 41 /RESET |
| GP46 | LV6 | HV6 | 40 BUS RESET |

- **LV is 3.3 V, HV is 5 V.** Swapped, they can put 5 V on pins that don't take it.
- **HV before the diode:** then USB power never reaches the CPC through the module.
- **A card without the module** works as before: the seven lines rest at their idle level, /BUSAK never answers, and
  the commands that can do without the bus do.
- **The KiCad board is not changed yet**: it still has the I2C and SPI headers and /RESET on GP37. **Don't order it
  for this firmware.** `PINOUT.html` describes that board too. The hand-wiring sheets in `mx4/` are up to date.

The SWD header (J3: DIO, GND, CLK) is on the board for a Pico Probe; debugging the bus code is
much easier with it.

## The KiCad board

`hardware/kicad/ultraboost/` is a KiCad 10 project made by `hardware/kicad/gen_board.py`:
symbol and footprint libraries, the schematic, and the routed PCB. The script holds every
connection in one table (`NETS`, from this document) and rebuilds the whole project when run
(about 40 s):

```
"C:\Program Files\KiCad\10.0\bin\python.exe" hardware\kicad\gen_board.py
```

- **Routing:** Freerouting 2.5.0 routes the board. The script exports a Specctra `.dsn`, runs
  Freerouting without its window, and reads the `.ses` back. It routes with 0.25 mm clearance; afterwards it widens Freerouting's
  0.15 mm neck-downs to 0.2 mm and pours the zones.
  - Freerouting lives in `hardware/kicad/tools/freerouting-gui/`, unpacked from its Windows
    `.msi` with `msiexec /a` (it brings its own Java).
  - Don't use the `freerouting-cli` native build: its router thread crashes on this board
    and then hangs.
  - `--own-router` uses the script's slower built-in maze router instead; `--no-route` skips
    routing.
- **Silkscreen:** every part's value is printed beside it, and "Ultraboost" is written large in
  the Amstrad CPC 464's own font. `kicad/logo_ultraboost.txt` holds its dots, rendered once
  from `cpc464.ttf`. The script draws them as filled shapes, so no font is needed to build or
  open the board, and KiCad never asks for one.
- **HDMI traces:** routed by the script as coupled pairs (see "DVI out"), locked, before
  Freerouting does the rest. While Freerouting runs, each of their arcs is also given to it as
  short straight pieces (its `.dsn` does not carry arcs), so nothing is routed into them.
- **Keep-outs while routing:** besides a no-track strip along the board's edges, the gaps
  between the DVI breakout's pins are closed to Freerouting, so nothing is routed between them:
  traces go round the pins.
- **Teardrops:** every place a track meets a pad or a via has one (127): a curved fillet of
  copper, saved as KiCad's own teardrops, filled clear of other nets.
- **Rounded corners:** every trace is rounded after routing. Each corner becomes an arc of
  1.0, 0.6, 0.3, 0.2 or 0.12 mm radius: the biggest that keeps 0.2 mm from every other net and
  0.5 mm from the edge. Stubs under 0.1 mm that Freerouting leaves between two bends are merged
  away first. The only square bends left are inside pads of their own net, where the pad's
  copper covers them.
- **Checks** (at the last run): ERC 0, DRC 0 violations, 0 unconnected, 0 schematic parity
  issues.
- **Fab files** in `ultraboost/fab/`:
  - `ultraboost-gerbers.zip` (Gerbers, drill files and drill maps);
  - the BOM (`.csv`; no placement file, as nothing is surface-mount);
  - the schematic PDF;
  - top and bottom renders.

Running the script again overwrites hand edits to the schematic and PCB. Once you start
editing in KiCad, stop running it (or change the script and run it again).

- **Board:** 90 x 59.92 mm, the top corners rounded (3 mm), 4 layers:
  - F.Cu and B.Cu carry the signals (0.2 mm tracks, 0.2 mm clearance, 0.6/0.3 mm vias);
  - power is wider: the CPC's +5 V 0.8 mm (net class `Power5V`), the 3V3 to the I2C/SPI headers
    0.5 mm all the way (`Power3V3`). Freerouting routes 3V3 at 0.4 mm, then the script makes
    every power track full width: in place, or centred in the gap it passes through, whenever
    that keeps 0.2 mm from everything;
  - the module's pads are 1.6 mm (1.0 mm holes), so a 0.5 mm track fits centred between two of
    them;
  - In1 is a GND plane and In2 a VBUS plane;
  - the spare area on F.Cu and B.Cu is poured with GND.
- **MX4 / CPC connector (J1):** a right-angle 2 x 25 male pin header (2.54 mm) on the bottom
  edge. Its pins stick 6.5 mm out of the board. Header pin n = CPC pin n.
  - Seen from the component side with the connector at the bottom, **CPC pin 1 (SOUND) is at
    the left end** (the square pad, marked "1"), and the odd pins (1, 3 ... 49) are on the row
    **nearest the edge**. Pin 50 is at the right end, on the inner row (marked "50").
  - Checked against real MX4-compatible boards: revaldinho's 512K RAM card and six-ROM card,
    and his MX4-compatible backplane (github.com/revaldinho/cpc_ram_expansion, the Eagle
    files). On those cards SOUND is the left-end pad on the edge row and CLK the right-end pad
    on the inner row. Theirs number the footprint the other way round (their pad 1 is CLK); this
    card's pads carry the CPC's own numbers.
  - Still worth a look before ordering: hold a card that works in your MX4 next to this layout.
- **DVI (J2):** sockets for the Adafruit DVI Breakout at the left edge, 4 mm above the CPC
  header's pins (see "DVI out" above). The CPC header is centred on the card; the module sits
  right of centre, balancing the breakout. The breakout sits face up on its headers, about 10-12 mm tall in all; check that
  against the MX4 slot spacing.
- **Hand soldering:** every part is through-hole (no SMD at all).
- **The module's socket:** four 2 x 8 female headers soldered into U1's 64 holes, as a
  pinwheel round the pins (their outlines are on the silkscreen). The module plugs in, so it
  can come out. The sockets add about 8.5 mm to its height: check that against the MX4 slot
  spacing too.
- **Other parts:**
  - SWD header J3 by the module's top edge: DIO, GND, CLK from left to right (pin 1, the square pad, is CLK);
  - RUN and BOOTSEL buttons at the top right;
  - the USB adapter's FFC cable plugs into the module's FPC connector (there is no USB on the
    board itself);
  - the I2C (J4) and SPI (J5) headers down the right-hand edge, with the I2C pull-ups R2 and R3
    beside them;
  - two M3 holes (top left, right edge).

Order with the Gerbers that KiCad's *Fabrication Outputs* make (4 layers, 1.6 mm, HASL).
Check DRC again after any edit.

## Firmware

Build (pico-sdk 2.3.1 and an Arm GCC; the paths as in the main README):

```
set PATH=C:\Program Files\Raspberry Pi\Pico SDK v1.5.1\gcc-arm-none-eabi\bin;%PATH%
cd firmware
cmake -B build -G Ninja -DPICO_SDK_PATH=F:/pico/pico-sdk
cmake --build build
```

Flash: hold **BOOTSEL**, plug in USB (or press **RUN** while holding BOOTSEL), and copy
`build/ultraboost.uf2` to the RP2350 drive that appears.

## Bring-up

Do these in order. Stop at the first thing that is wrong.

### The USB debug console

The firmware has a debug console on its USB serial port (`firmware/src/console.c`). A script on
the PC talks to it (PowerShell 7 or Windows PowerShell; nothing to install):

```
hardware\tools\ubcon.ps1                  # interactive: type commands, 'exit' to leave
hardware\tools\ubcon.ps1 info pins stats  # run commands and print the answers
hardware\tools\ubcon.ps1 -Monitor 10      # just listen for 10 s (a start-up fault is printed there)
hardware\tools\ubcon.ps1 -Flash firmware\build\ultraboost.uf2   # BOOTSEL by itself, then flash
hardware\tools\ubcon.ps1 -List            # the serial ports, and the RP2350 drive if it is up
```

| Command | Shows |
|---|---|
| `info` | firmware build, clock, PSRAM size, uptime, temperature, the heap (size, in use) |
| `pins` | every CPC signal's level now  |
| `wires` | the wiring test's levels (`wiretest.ps1`): every line pulled up; `wires 1` finds shorts (the CPC's end loose), `wires 0` off |
| `watch [ms]` | how often each signal changed in that time: a line that never changes while the CPC runs is open or shorted |
| `stats` | bus records, ROM selects, card port reads and writes, resets, and the rates since the last `stats` |
| `log [n]` | the last n bus records (port, data, what it is: PPI, ROM select, the card's ports ...) |
| `pio` | the six PIO state machines (running, where, FIFOs, overflow flags), the DMA channels, the record rings |
| `roms` | the card's ROMs and the one selected now |
| `ports` | what the CPC reads from &FF40-&FF5F now |
| `copro` | the coprocessor's queues and status |
| `v9990` | the V9990's registers |
| `busbench` | made-up CPC I/O cycles, each byte written and read back 4 us later: wrong reads (should be 0) and how fast the card answers. Only with no CPC connected |
| `psram` | tests the top 1 MB of the PSRAM (put back afterwards) |
| `soak <0-3> <ms> <seed>` | long memory tests, up to 3 s each (run it again and again with another seed): 0 the flash, 1 the PSRAM read, 2 written and read, 3 short pieces of the flash copied to the PSRAM. Uses the last megabyte of card memory and what lies behind the first 8 MB of the flash |
| `screen n [o]` | what the HDMI output shows: 0 the V9990, 1 the CPC's screen; o: 0 720x576 at 50 Hz, 1 640x480 at 60 Hz, 2 800x600 at 60 Hz, 3 1280x720 at 50 Hz, 4 the same with a short blanking (267 MHz, not 372), 5 1280x720 at 60 Hz, 6 720x576 at 60 Hz, 7 is 4 at 60 Hz; no o: as it is |
| `aspect s [save]` | the picture's shape: 0 4:3 at the full height, 1 16:9 at the full width, 2 exact dots; `save` keeps it and the output in flash for every start |
| `cfg [n v]` / `cfg save` | the card's settings (`\|CFG`): 0 output, 1 shape, 2 starts as, 3 the logo, 6 HDMI sound, 7 the jingle; `save` keeps them |
| `sound [0\|1\|9]` | HDMI sound off (plain DVI) or on; without a number: packets and samples sent, the ring, under-runs, writes late, core 1's share making the samples and the packets (9: those counts from 0) |
| `sound core 0\|1` | where the samples are made: core 1 (the default, in its loop) or core 0 (an interrupt every 16 lines), to compare |
| `tone [hz]` | a steady tone on HDMI from the card's own sound chip (`tone 0`: off) |
| `jingle` | the start-up jingle now |
| `song <hex address> <length>` / `song stop` / `song` | play a MOD, VGM or VGZ already in card memory (`wr` puts one there), stop it, or how it goes (the OPL4's share of core 1, and whether the YRW801 sample ROM is in the flash) |
| `opl [0-8]` | the OPL4's cost with made-up loads |
| `pctest [0-3]` | PlayCity and the PSG written through the bus's own path (the bus need not be wired): 1 a tune, 2 the heaviest load, 3 the tune at 1 MHz; 0 off |
| `gfxtest n` | the V9990 with a colour picture, 1-6 (`hardware/test_screens/test_screens.png`); 7, 8, 9 and 5 are SymbOS's four sizes: 384, 512, 768 and 1024 across |
| `dviwatch` | since the last `dviwatch`: how low the HDMI's queue got (under 3 words: the picture is about to break up) and the pictures' times |
| `cpctest` | draws a test picture through the CPC screen copy, as a CPC's writes would (inks, mode 1, four bars and a grid), for a bare module; ignores /RESET from then. `cpctest 2`: a full overscan screen (48 x 34 characters) with a red frame on its outermost dots. `cpctest 3` (after `cpctest`): a bar that moves a byte each CPC frame |
| `cpctime` | how long the CPC picture's lines take to draw, in each mode (and how much of it is reading the copy in PSRAM) |
| `dvistat` | the HDMI scan-out over a second: pictures a second, the last one's time, restarts after losing step, the interrupt's share of core 0 and the CPC lines drawn in it |
| `live [0\|1\|2 [rows]]` | the V9990's rows made as they are sent: 0 where the mode needs it, given up if too slow (the default), 1 never given up, 2 in every mode, with a ring of no more than `rows` |
| `engine [0\|1]` | the firmware's engine: 0 the normal one, 1 SymbOS's (README); without a number: which it is |
| `place [0\|1]` | 1: the 3D part and the OPL4 swapped out after every command, with rubbish in their place, to show that each command brings back what it needs (slow); 0: as usual. Without a number: what is there, and how long a swap takes |
| `film` | the film being shown: pictures, times, what was left out |
| `pict` / `pict <place> <bytes>` | the picture (`PICTURE_*`): its size, times, longest piece of work and a sum of its dots; with numbers: decode a file that lies so many bytes behind the first 8 MB of the flash |
| `prog` | the card program (README, card programs): pictures and times since the last `prog`, its stack, and where it went wrong if it did |
| `prog run <what it is told>` / `prog stop` / `prog key <number> <0\|1>` | start it, end it, press and let go a key |
| `vol` / `vol <ay\|pc\|fm\|wave\|pcm> <0-200>` / `vol save` | how loud each kind of sound is on HDMI, in per cent (settings 9 to 13); `save` keeps them in flash |
| `prog store <0\|1> <bytes>` | then the bytes as they are: a program (0) or its data (1) into the flash, as `PROG_PUT` |
| `crc` | a sum of the V9990's memory and one of card memory, to compare two runs |
| `creset` | the coprocessor and the OPL4 as after the CPC's reset, with nothing on the bus |
| `dvitest [n]` | a still test picture written once that nothing redraws: 1 bars, steps and fine stripes, 2 plain grey, 0 off. What still flickers or sparkles in it is the signal (wiring, cable, power), not the firmware |
| `dvidrive m [f]` | the eight HDMI pads' drive (2, 4, 8 or 12 mA) and edges (f 1 = fast), until the next reset; 4 mA slow at start-up |
| `bench` | times every kind of coprocessor command on the card, with the work each did (the emulator's timing model is fitted from it: `emulator-tests/fit_timing.py`); the last column is the flash cache's misses a call |
| `load [ms]` | how core 0 shares its time: V9990, coprocessor, DVI lines |
| `vbench [1\|2]` | the V9990's commands timed against a real one's, each checked; 16-colour desktop first (1: with the picture shown now, 2: and the coprocessor busy with a fractal). Changes the picture |
| `vreplay <place> <words> [1]` | a recording of a CPC's V9990 accesses in the flash (its data area) played at the CPC's pace: wrong and late bytes, sound short, the VRAM's checksum (1: the coprocessor busy meanwhile) |
| `dvitime` | one whole B1 picture drawn now (the V9990 set up as `\|GFX` does), and its time |
| `memspeed` | the memories timed: PSRAM cached and uncached, SRAM, flash |
| `boot` | restart into BOOTSEL, to flash new firmware |
| `reboot` | restart the firmware |

A command that takes time (`watch`, `psram`) pauses the V9990 and the picture while it runs.

If the firmware crashes (a hard fault on either core) or hangs (the watchdog, 4 s), the card
restarts into **safe mode**: the USB console only, saying which start-up stage it stopped at
(or "running"), with the fault's registers. `ubcon.ps1 boot` (or `-Flash`) still works from
there, so new firmware never needs the BOOTSEL button.
The CPC's bus does not notice: core 1, the PIO and the DMA go on.

With a CPC running, every bus record is logged, not only the card's: the keyboard scan alone
(PPI writes at &F4xx-&F7xx) gives hundreds a second. So `stats` and `log` show at once whether
the card hears the bus, even before any card port is used.

### The steps

1. **Bare board, no module, no CPC:**
   - No short from +5 V to GND.
   - Pin 27 reaches VBUS through the diode, the right way round.
   - Every CPC pin in the table reaches its GPIO pad, and the "not used" pins reach nothing.
2. **Module on USB only, the CPC not connected:**
   - 3V3 measures 3.3 V.
   - Flash the UF2. The module's red LED (GP39) comes on once the firmware runs. Three blinks over and over
     means the PSRAM was not found.
   - `ubcon.ps1 info psram` shows the firmware, 8192 KB PSRAM, and no bad words in the PSRAM
     test.
   - Plug in a monitor: a picture (the V9990 starts in stand-by, so expect black or the back
     drop) shows that DVI works.
3. **The bus, stage 1: listening.** CPC off. Wire everything in the table except **/ROMEN (CPC 42)** and
   **ROMDIS (CPC 43)**. Without /ROMEN the card never drives ROM data (`bus.pio`, rom_addr): it drives
   D0-D7 only when a program reads &FF40-&FF5F. Meter first: no short between neighbouring pins, nor
   from any to GND or +5 V, and the diode the right way round.
   - A hand-wired MX4 card: `hardware/mx4/wiring_top.png` and `wiring_back.png` show both ends, the module and the header (the back is
     mirrored). Find +5 V on the MX4 socket with a meter before the card goes in: it must be at pin 27.
   - Wired by hand: `hardware/tools/wiretest.ps1 -Stage 1 -Say` first, the Pico on USB and the CPC's connector
     **not plugged in**. It finds shorts, then names each contact to touch with a GND wire and says whether it is
     the right signal.
   - USB in first, then the CPC on. It must start as it does without the card (no Ultraboost line yet).
   - `ubcon.ps1 "watch 500"`: A0-A15, D0-D7, /IORQ, /RD, /WR and /INT changing, /RESET always 1. (/ROMEN isn't
     wired: always 1.) One that never changes is open or shorted.
   - `ubcon.ps1 stats log`: hundreds of records a second, the keyboard scan's PPI writes (&F4xx-&F7xx).
   - `ubcon.ps1 "screen 1 0"`: the CPC's own screen on HDMI, rebuilt from its writes alone. Right letters
     and colours mean the address and data lines are all in order.
   - From BASIC: the first three lines of step 4. They are the first time the card drives the bus.
4. **Stage 2: the ROM.** CPC off, then USB out. Add /ROMEN and ROMDIS, **both together**: with /ROMEN alone the
   card and the CPC's own ROM would drive the data lines against each other. USB in, CPC on: the banner shows
   "Ultraboost v0.1 (1 free ROM slots)". If the CPC hangs, switch off and look at those two and D0-D7.
   From BASIC:

   ```
   OUT &FF5E,170:PRINT INP(&FF5E)     ' 170 = I/O writes and reads work
   PRINT HEX$(INP(&FF5F))             ' 55  = the card's ID
   PRINT INP(&FF57)                   ' 2   = ROM slots
   |UB                                ' the card's ROM answers
   |COPRO                             ' the coprocessor: version 2.14
   |SCREEN,0:|GFX:|GBOX,20,20,100,60,&FC   ' the V9990 on HDMI, a yellow box
   ```

5. **The test disc:** `RUN"DISC"`, then SELFTEST (77 checks, each read back), then the demos and
   games.
6. **Measure:**
   - the card's current;
   - ROMDIS and D0-D7 on a scope during ROM reads (levels and timing against /ROMEN and /RD);
   - that ROM reads still work with the CPC warm.

Things the emulator could not tell us, so watch for them first:

- the PIO/DMA bus timing on a real 4 MHz Z80 bus;
- the PSRAM start-up;
- the DVI picture itself;
- whether core 0 keeps up with the V9990's clock, the coprocessor and the DVI lines all at once.
