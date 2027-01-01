<p align="center"><img src="images/logo.png" alt="CPCSyntaxError" width="600"></p>

# CPCSyntaxError

CPCSyntaxError is an emulator for the Amstrad **CPC 464, CPC 664, CPC 6128, CPC Plus and GX4000**.
It runs on Windows, Linux and macOS. It has a cycle-level model of the chips of the machine.

> **This is work in progress.** The video chips, the Z80 and the other chips of the CPC are
> complete. Work continues on the user interface and on some expansions. Refer to
> [Project status](#project-status).

> **New in 0.33.0:** you can select the **type of each disc drive**, swap A and B, and select the side.
> The disc controller is closer to the real chip. **Colour spread** can be off, for exact pixels. The
> **Ultraboost** preview has SymbOS programs, and it runs programs on the card's own processor.

> **New in 0.32.0:** a reset can **read the cartridge's file again**, for people who build cartridges.
> The settings are saved a few seconds after a change, and are not lost in a folder that cannot be
> written. The **PicoGX** has corrected saves, snapshots and size limits.

> **New in 0.31.0:** the emulator **updates itself** from GitHub on Windows and Linux. You can switch the
> check off. This version is the last one that you must download by hand.

> **New in 0.30.0:** the **CPC Dandanator! Mini**, a cartridge with 512 KB of flash memory. Drop its
> `.rom` file on the window and it starts.

> **New in 0.29.0:** the **disc controller** was checked again (DRIFT and FatMag load), **RASM 3.4.0**,
> small **XPR** blocks and the PicoGX firmware 1.2.3, and **COAST FLYER**, a flight simulator for the
> Ultraboost preview.

> **New in 0.28.0:** the Ultraboost preview has its own **OPL4**, a **song player** for MOD and VGM files
> (`music.dsk`) and a sound scope, and it can use the CPC's bus. **CPCtelera cartridge projects** build and run.

> **New in 0.27.0:** the Ultraboost preview has **sound on HDMI**. The **M4 board** loads snapshots, keeps
> game saves and remembers its folder.

> **New in 0.23.0:** the **Albireo's USB mouse** takes your PC's mouse as the other mouse interfaces do
> (for SymbOS, put it in Albireo 1, `&FE80`), and recording to an **animated GIF**.

> **New in 0.22.0:** the Ultraboost preview runs the card's new firmware (a start-up screen, fractals)
> and has new programs: **DARK BASE** (a first-person shooter) and **SPEEDWAY** (`speedway.dsk`). The
> program finds its `roms` folder from any start folder (a macOS app started from the Finder too).

> **New in 0.21.0: debugging for every expansion.** The Expansion port window's **Devices** tab shows
> each fitted device's registers, ports, pointers and memories. The Memory window shows every ROM and
> every RAM bank. You can give any command your own key. `&` is hex in the assembler. The logo has the
> **SHAKER seal of approval**.

> **New in 0.20.0: a preview of the Ultraboost card.** The Ultraboost is a CPC expansion card on an
> RP2350B that is not built yet. CPCSyntaxError runs the card's own firmware code, so you can
> write programs for it now: upper ROMs and a ROM manager, a maths and 3D coprocessor, and its own
> V9990 with an HDMI output on the video monitor. The card's test and demo disc is included
> (`examples/ultraboost/ultraboost.dsk`). Read [the Ultraboost document](docs/ultraboost/README.md).

- [Screenshots](#screenshots)
- [Features](#features)
- [Getting started](#getting-started), [Keys](#keys), [Command line](#command-line)
- [External debugging](#external-debugging), [CSL scripts and SSM screenshots](#csl-scripts-and-ssm-screenshots)
- [Building from source](#building-from-source), [Source layout](#source-layout)
- [The wiki](https://github.com/WacKEDmaN/CPCSyntaxError/wiki): how to use each part of the program
- [Project status](#project-status), [Known issues](#known-issues), [Credits and licence](#credits-and-licence)

## Screenshots

| | |
|---|---|
| ![Batman Forever on a CPC 6128](images/6128-BatmanForever.png) | ![Pinball Dreams on a CPC 6128](images/6128-PinballDreams.png) |
| *Batman Forever on a CPC 6128* | *Pinball Dreams on a CPC 6128* |
| ![Alcon 2020 on a GX4000](images/GX4000-ALCON.png) | ![Sonic the Hedgehog on a GX4000](images/GX4000-SONIC.png) |
| *Alcon 2020 on a GX4000* | *Sonic the Hedgehog on a GX4000* |
| ![The M4 board and its WiFi](images/M4BoardWiFi.png) | ![The dot-matrix printer](images/dotmatrix.png) |
| *The M4 board: the SD card, and `\|NETSTAT` on the network of the PC* | *The dot-matrix printer and the expansion settings* |
| ![SymbOS and the memory map](images/memory%20map.png) | ![The BASIC window](images/basic-editor.png) |
| *SymbOS on a CPC 6128, with the memory map* | *The BASIC window, next to the assembler* |

## Features

### The machine

- **All five CRTC types** are available (and a second UM6845R, the 1-B):
  - Type 0: HD6845S / UM6845
  - Type 1: UM6845R
  - Type 2: MC6845
  - Types 3 and 4: the ASICs of the Plus and the cost-down CPC

  Each type has its own rule set. The rules come from the *Amstrad CPC CRTC Compendium* by
  Longshot. The SHAKER test suite by Longshot and photographs of real machines check them.
- **The Gate Array** models are 40007, 40008, 40010 and the ASICs 40226 and 40489. Each model
  has its own pixel timing. Select the model in **Machine → Gate Array**. The Z80 can
  be the NMOS part of every CPC or a CMOS Z84C00 (**Machine → Z80**).
- **The monitor** models are the CTM 640/644, CM14, GT 64/65 and MM12. The monitor locks to
  the composite sync that the Gate Array makes. It has **H. Hold** and **V. Hold** controls,
  as the pots on a real monitor (**Video → Monitor**). Turn V. Hold too far and the picture
  rolls. Turn H. Hold too far and the picture breaks into diagonal bars. **Centre both** sets
  the default again.
- **The CRT effect** (**Video → CRT effect**) shows the tube's own pattern: the slot mask of
  the colour sets (the CTM's tube is a slot-mask tube), with each red, green or blue phosphor
  slot lit as a whole, and scanlines on the green and grey sets. You can choose the pattern,
  its strength and size, and turn the mask 90 degrees. The **soft slot mask** keeps each
  pixel's colour whole under fine dark lines, as ACE-DL draws a CTM. A bloom adds a glow. A
  blur softens the edges of the pixels, as the round spot of the beam does.
- **Colour spread** (**Video**, on by default): a colour monitor spreads the colour of each pixel a
  little over the pixels beside it. Set it to off for exact pixels, also in screenshots and recordings.
- **The Advanced CRT Filter** (**Video → Advanced CRT Filter**) draws the picture on the
  graphics card in two stages, each of which you can turn off. The signal stage decodes it as
  a PAL signal: the colour spreads over the pixels round it and alternate lines' colour
  shifts, then the scanlines, brightness, contrast and gamma. The screen stage is the tube's
  glass: a bulge, rounded corners, bleed and glow, dark lines every few screen lines, a
  phosphor mask (stripes, slots or dots), a tint and an optional rolling bar. While it is on,
  the CRT effect above is not drawn.
- **The Z80** passes ZEXDOC, ZEXALL and all the tests of z80test 1.2a by Patrik Rak. This
  includes the undocumented flags, MEMPTR, SCF/CCF on a Zilog chip and interrupted block
  instructions.
- **The PSG, the PPI, the disc controller and the tape** agree with their data sheets and
  formats: the AY-3-8912, the 8255, the NEC uPD765A as Amstrad connected it, and TZX 1.20.
- **The CPC Plus ASIC** has sprites, DMA sound, the 4096-colour palette, raster interrupts,
  split screen and soft scroll.
- The machines are the CPC 464, CPC 664, CPC 6128, 464 Plus, 6128 Plus and GX4000. RAM
  expansions go up to 4 MB. On a Plus, a classic RAM board on the expansion port behaves as on
  the real machine (**Machine → RAM**). Joysticks, game controllers and the analogue port of the Plus are available.
- **Machine profiles** (**Machine → Machine profiles**) keep a whole machine in a `.cpcmachine`
  file: the model, RAM, chips, keyboard, monitor, ROMs and every expansion with its settings,
  and if you want, the discs, tape and cartridge. Click a profile to build that machine again.
  An expansion that the profile does not name is removed. Profiles are kept in the `machines`
  folder beside the program. A profile that names other folders for the cards (M4, IDE,
  Albireo, SYMBiFACE III, HD20) asks first: a program on the CPC can write to those folders.

### Discs and tapes

- **Disc images**: DSK, extended DSK, **HFE** (the format of the Gotek) and **IPF**.
- **Writes to the image**: the emulator writes the changes from a program into the image
  file, in the format of that image. An HFE file keeps all unchanged tracks bit for bit. IPF
  images are write-protected. Use Media → "Save disc and tape writes to their files".
- **The disc drive in real time**:
  - The disc turns at 300 rpm under a 250 kbit/s head.
  - The bytes of a sector come when the sector passes the head. HFE and IPF images give the
    real position of each sector.
  - A seek takes the step rate that the program sets.
  - The drive is ready when the disc turns at full speed.
  - A program that is too slow for the bytes gets an overrun, as on a real CPC.
- **Drive types and switches** (Discs window): the 3-inch drives of the CPC (EME-150, EME-155,
  EME-156/157), the external FD-1, a 3.5-inch PC drive with 80 tracks, a 40-track drive with two
  heads, or no drive. The default fits the disc. Each drive has a side switch. **Swap A and B**
  and **Ready always on** (the Ready line of a 3.5-inch PC drive) are also in the Media menu. You
  can change them while a program runs.
- **Fast disc loading** (Discs window, Media menu; both off by default):
  - **Turbo**: while the disc drive works, the full CPC runs faster, up to 20 times or the
    maximum speed of your computer. All loaders work, protected loaders too.
  - **Instant loading**: the files and sectors that AMSDOS reads (`LOAD`, `RUN"`, `CAT`,
    `|CPM`, and loaders that use AMSDOS) go into memory at once, with no motor or seek wait.
    Loaders that use the disc controller themselves get their sectors without a wait for the
    disc to turn. Protected sectors keep the timing of the disc. This works with AMSDOS on the
    464, 664, 6128 and the Plus, and with ParaDOS.
- **The tape deck** is in the Tape window and in Media → Tape. It has a counter with a reset,
  the time and the block of the tape, and a list of the blocks. Its buttons are rewind, back a
  block, play, record, pause, stop, fast forward and eject. It reads CDT, TZX, TAP and WAV.
  - **Record**: the deck records the output of SAVE. It records from the current position,
    or onto a **new blank tape**. The firmware format becomes standard turbo blocks (TZX
    &11). Other signals stay as the raw signal. **Save tape as** writes a CDT file. A
    recording on a CDT file goes back into that file.
  - **Fast loading** (on by default): the blocks that the CPC firmware reads play at a speed
    that you set, from 1000 to 3500 baud (default 3000). Each tape has its own speed, so each
    block gets its own factor. A block plays fast only when it is in the firmware's format and
    the firmware reads it. A block that a custom or protected loader reads plays at its own
    speed. The list of blocks shows the decision for each block.
  - **Instant loading** (off by default): when the firmware reads a block, its bytes go into
    memory at once. There is no wait, and no border stripes or tape sound. Other blocks play
    as they are. This works with the OS ROMs of the 464, 664, 6128 and the Plus.
  - **Turbo**: while the tape moves, the full CPC runs faster. The speed is up to 20 times, or
    the maximum speed of your computer. All loaders work, protected loaders too.
- **Cartridges (CPR, CRO and XPR) and snapshots (SNA)** can be opened by dropping the file on the
  window. A CRO can combine cartridge pages and expansion ROMs. The first group in file
  order starts by default. **Media → Cartridge → CRO group** switches groups during execution.
  **Tools → CRO editor** edits groups, ROMs and target machine hints and imports CPR images.
  Refer to [CRO loading and group selection](#cro-loading-and-group-selection).
  - **XPR** cartridges of up to 4 MB (256 banks) run in the cartridge slot: a program changes the
    block with a read of bank 0 at `&3FFF` minus the block number. A block has 1 to 32 banks
    (512 KB). A snapshot keeps the block. An **extended CPR** of up to 1.5 MB works the same way.
  - **For a new cartridge, use CRO, not XPR.** The XPR switch is not protected (a program that
    reads one of those bytes as data changes all its ROMs); a CRO group changes only after a
    contact sequence. See [docs/cartridge-formats.md](docs/cartridge-formats.md).
- **Drag and drop**: drop a disc, cartridge, snapshot, tape or Dandanator ROM on the window, or a **.zip** or
  **.rar** file that holds one. The emulator loads the first one in the archive and unpacks it
  into the `unzipped` folder beside the program. After a drop, the keyboard goes to the CPC
  screen, so you can type at once. A disc dropped on the DSK editor opens in the editor. The
  last disc that you dropped comes back at the next start.
- **Build your cartridge again, then reset**: with **Media → Cartridge → Reload the file at each
  reset**, Ctrl+R reads the cartridge's file from the disk again. **Reload** does it one time.
- **A cartridge on a classic CPC.** Load a CPR on a 464, 664 or 6128 and the machine stays as it
  is, with its CRTC and its expansions (on a real CPC an M4 Board loads them the same way). Most
  cartridges run. A cartridge that unlocks the Plus ASIC needs a Plus or a GX4000.
- **PicoGX** ([github.com/Neo2003/PicoGX](https://github.com/Neo2003/PicoGX)), the SD-card
  cartridge. In the Cartridge window, select "Use a PicoGX", choose a folder to be its SD card,
  then pick a CPR, BIN, CRO, XPR or DSK file from it. With your own PicoGX firmware file (.uf2), the
  PicoGX's real menu runs on the CPC screen ("Start the PicoGX menu", tested with firmware 1.2.3);
  the firmware is not included. Programs can use its 16 KB save (`saves/<name>.SAV` on the card;
  the save before it stays as `<name>.SAV.bak`) and cartridges up
  to 1.5 MiB. CRO capacity counts physical pages across all groups, including gaps.
  XPR capacity is three blocks of the size specified by NBBK. Open larger CRO or
  XPR files directly with the cartridge loader or `--cart`. From the command line:
  `--picogx <folder> --picogx-launch <file>` or `--picogx <folder> --picogx-menu <file.uf2>`.

### Cheats

- Use **Tools → Cheats** to find where a game keeps a value: lives, ammunition, time or energy.
- **The walkthrough** asks only for what you see on the screen:
  1. Type the number that the game shows now.
  2. Play until the number changes. Type the new number.
  3. Do step 2 again until one or two places stay.
  4. Select the value that you want. The emulator keeps the value there.
  5. Tell the emulator if the cheat works. If it does not, the emulator tries each place
     one at a time.
- For a bar with no number, tell the emulator if the bar went down, went up or did not
  change.
- The search finds all the usual formats at the same time: the value, the value minus one,
  and BCD. It searches all the RAM, the 128K banks too.
- **The Search tab** gives the same search by hand, for 8-bit and 16-bit values, with undo.
- You can type **POKEs** from a magazine.
- The emulator keeps the cheats for a game in a file next to the game, `<game>.pok`. The
  cheats load with the game, switched off.

### Expansions

Select the expansions in the **Expansions** menu or in the Settings window.

- **M4 board**:
  - A folder on your PC is its SD card.
  - The ROM of the M4 (`M4ROM.ROM` by Duke, [spinpoint.org](http://www.spinpoint.org)) is
    included with his permission. It runs without changes.
  - Files and long names work from BASIC: `|CD`, `CAT`, `|LS`, `|ERA`, `|REN`, `|COPYF`.
  - **A DSK image on the card opens as a folder**: type `|CD,"game.dsk"`, then use `CAT`,
    `LOAD` and `RUN`.
  - A launcher on the card can start cartridges (`|CTRUP`) and snapshots (`|SNA`) and keep game
    saves. The board remembers its current folder.
  - **SymbOS** reads and writes the card sector by sector.
  - **The WiFi** uses the internet connection of your PC. CPC programs open TCP sockets, find
    names and run servers. The telnet and TCP examples by Duke work. `|HTTPGET` and `|HTTPMEM`
    download plain HTTP files, as on the real board. `|NETSTAT` shows the network.
- **Multiface II**: F10 is its STOP button. The menu, save and reload work. The ROM is from
  Romantic Robot and is not included. Put a file with "multiface" in its name in `roms/`.
- **CPC Dandanator! Mini** (by Dandare): a cartridge with 512 KB of flash memory, in 32 slots of
  16 KB. A program can show any slot at `&0000` or `&8000`, and one more at `&4000` or `&C000`.
  - Drop a 512 KB `.rom` file on the window, or use **Expansions → Dandanator → ROM file...**.
    It starts at once on a CPC or a Plus. A GX4000 has no expansion port for it.
  - The menu also has a reset with the left button held (slot 31) or the middle button held
    (the BASIC of the CPC).
  - A program can write to the flash. The changes go into the `.rom` file when Media → "Save disc
    and tape writes to their files" is on. Keep a copy of a file that must not change.
  - Snapshots, the timeline and machine profiles keep it. Its USB port is not connected.
- **RS232C serial interface** (from Amstrad and Pace): this card has a Z80 DART and an 8253 at
  `&FADC` and `&FBDC`. Its line can be one of these:
  - a TCP port for other programs (for example `telnet localhost 2323`)
  - a connection to a host (a BBS or a telnet server)
  - a serial port of your PC
  - a loopback plug

  The ROM of the card is not included. Put it in a ROM slot.
- **Symbiface II and III**: the mouse, the clock and the **IDE/CF interface**. The IDE drive
  is a folder on your PC: `symide` next to the program, or a folder that you select. SymbOS
  reads and writes it as one FAT16 partition. The **X-MASS** is the same IDE/CF interface
  alone, at `&FD08`.
- **Albireo** (one or two boards, at `&FE80` and `&FE40`): the CH376 chip with an **SD card**
  and a **USB port**. The SD card is a folder on your PC, as one FAT16 disc. The USB port
  takes a USB stick (a folder) or a USB mouse (your PC's mouse, for SymbOS and FutureOS;
  for SymbOS put it in the board at `&FE80`).
  UniDOS with its Albireo node finds the board, and SAVE and LOAD work on the card.
  Board 1 can be an **Albireo 1.1** with its **serial link**: an SC16C650B UART at `&FEB0`
  with a USB serial link to another computer (up to 1.5 Mbaud). The far end is the same as
  on the RS232C card. The UART can interrupt the CPC on INT or NMI. The DIP switches S1 to
  S4 are in the settings.
- **SYMBiFACE III**, more:
  - **Its sound card** (the SE-ONE at `&FF20`): SymAmp plays MP3 files through it, with
    volume, balance, bass, treble and the spectrum. TMTLOGIC's SE-ONE player, samples, speech
    sounds and MIDI programs work. The **USB stick** and the **SD card** are folders on your PC
    (Expansions → Symbiface).
  - **Its WiFi** uses the network of your PC. **Web radio works**: TMTLOGIC's `WEB-DK.BAS`
    plays its station.
  - **Its other functions**: `|VER`, the clock, the buzzer, the measurements and the **OLED**
    display (Expansions → Symbiface → SF3 OLED display).
  - MP3 and WAV are decoded in the emulator. AAC, AAC+, Ogg, WMA, M4A/MP4, FLAC and Opus need
    [ffmpeg](https://ffmpeg.org) on your PC: on the PATH, or named with `ffmpeg=` in
    `cpcse.ini`.
- **Mouse interfaces** (Input → Mouse interface): the **AMX mouse** on the joystick port, the
  **Kempston mouse** and TotO's **MultiPlay**. They are off while a Symbiface II or III is
  fitted, because the Symbiface has its own mouse.
- **GFX9000** (Yamaha V9990 at `&FF60`): all the screen modes, sprites, cursors and blitter
  commands. The blitter takes its real time, and the **/WAIT** signal stops the Z80 while the
  chip is busy. The picture of the GFX9000 can be next to the CPC picture or in its own
  window. It can also share one monitor, with a switch or through a **Video9000**.
- **The Ultraboost card (a preview).** An expansion card on an RP2350B that is not built yet: the
  emulator runs the card's own firmware code, so programs can be written for it now. Upper ROMs
  and a ROM manager (`&FF50`), a maths and 3D coprocessor (`&FF40`), and its own V9990 (`&FF60`)
  with an HDMI output. The HDMI output is the video monitor, with all the GFX9000 monitor's
  settings (**Video → Ultraboost HDMI monitor**: beside, own window or switched, and the screen
  look). At power-on it shows the card's V9990, black as a real V9990; `|SCREEN,1` shows the CPC's
  screen. The HDMI output has sound: an OPL4 (`&FFC4` and `&FF7E`), a player for MOD and VGM
  songs with a scope, and a copy of the PlayCity. The card can also read and write the CPC's memory itself.
  Its commands take the time they take on the card. It is separate from the GFX9000; both use `&FF60-&FF6F`, so fit one or the other. The same is true for the OPL4 card.
  Three games show its 3D engine: **SPEEDWAY** (a race on three tracks, `speedway.dsk`), **DARK BASE**
  (a first-person shooter, `darkbase.dsk`) and **COAST FLYER** (a flight simulator, the folder
  `disk_flight` on an M4 board). `|GFX` can show 256 or 32768 colours.
  For **SymbOS** there are nine programs (`examples/ultraboost/symbos`), among them a picture viewer, a
  film player and a 32768-colour desktop picture. The emulator also has the card's ARM processor, so
  programs for the card itself run on Windows, Linux and macOS. **DOOM** is one of them: it is in the
  [Ultraboost repository](https://github.com/WacKEDmaN/Ultraboost), and you need your own `DOOM.WAD`.
  Documents: [docs/ultraboost](docs/ultraboost/README.md); the discs and its ROM source:
  `examples/ultraboost`.
- **OPL4 sound card** (YMF278B, on the AMSDAP at `&FFC4` and `&FF7E`): 18 FM channels and 24
  wavetable channels, for the sound daemon of SymbOS and for SymAmp. The General MIDI samples
  need the YRW801 ROM from Yamaha. It is not included. The emulator asks for it.
- **PlayCity** (two YMZ294 and a Z80 CTC at `&F880` to `&F988`): six more AY channels in
  stereo, the clock of the CTC, raster NMIs and IM2 timer interrupts.
- **Dobbertin HD20**: the 21 MB hard disc at `&FBE0`, from an image file. It needs the X-DDOS 2.10
  ROM in a ROM slot.
- **Speech**:
  - The **SSA-1** from Amstrad and the **dk'tronics** speech unit use the SP0256-AL2 (the MAME
    core). Its ROM is not included. The emulator asks for it.
  - **LambdaSpeak 3**: its Epson and DECtalk speech uses the voices of your computer. These are
    the Windows voices, `say` on macOS and `espeak-ng` on Linux. Its serial **MP3 module**
    plays MP3 files from a folder.
- Lightguns (Trojan Light Phazer, Gunstick, West Phaser), a **light pen**, a text or **dot-matrix printer** on
  the printer port, and the DigiBlaster and AmDrum. You can save printer pages as BMP or SVG.
- **Drive and keyboard sounds**: the drive motor, the head steps, disc insert and eject, and
  key clicks. They are recordings in `sounds/`. You can replace them with your own WAV files.
- **A volume for each sound device** (Audio → Sound sources): the CPC, the DACs, speech, the
  LambdaSpeak 3 MP3 module, the SYMBiFACE III, the PlayCity, the OPL4 and the Ultraboost, each from 0 to 200%.

### Tools

- **The debugger** (Debug menu):
  - Run, step into, step over and step out.
  - The registers, flags and stack of the Z80, next to the disassembly with labels.
  - Breakpoints with conditions, and memory watchpoints.
  - **Chips**: live views of the CRTC, the Gate Array, the monitor, the Plus ASIC, the PSG,
    the PPI, the keyboard matrix, the disc controller and the tape. The PSG tab has a scope for
    each channel and a switch to mute each one.
  - **Watches**: addresses or labels (with an offset, such as `table+2`), shown as a byte or a
    word. A value that changes shows in another colour for a second. Type a new value to
    write it.
  - **Export .asm** (in the disassembly): a range of memory as RASM source, with labels for
    its jumps and calls. The export is assembled again: what does not give back the same
    bytes is written as `db`. The 6128's OS and BASIC ROMs come back byte for byte.
  - The **timing** line shows the difference between the NOP count and 19968 NOPs (one frame).
  - **Memory**: a hex editor of the Z80's 64K, all the RAM by 16K bank (with the `&7Fxx` value
    that maps each bank, and where it is mapped now), the ASIC RAM, the lower ROM, any upper ROM
    and any cartridge page. Edit in hex or type text. And a **memory map**. The map shows one pixel for each byte of a
    64K bank. The colour shows what the Z80 did there: opcode fetch, operand, read or write.
    The **Search** tab finds bytes (`??` is any byte), text (in any case) or a word, in the
    Z80's 64K or in all the RAM.
  - **GFX9000**: its picture, registers, palette, command engine and VRAM. The **Ultraboost HDMI**
    window shows the picture of that card.
  - **Logic analyser**: the machine's signals as traces, one sample a microsecond: HSYNC,
    VSYNC, C-SYNC, DISPEN, INT, HALT, the cassette motor and input, the disc controller's
    interrupt, the Gate Array mode, the CRTC counters C0, C4, C9, MA and R52, the Z80's PC and
    the three AY channels. Zoom, two markers that measure time, and a trigger that stops the
    CPC on a VSYNC, HSYNC or INT edge, a mode change, or a PC. It records only while open.
  - **Expansion port**: the 50 pins of the expansion connector, each with a lamp that lights
    while its signal is active (/INT, /NMI, ROMDIS, RAMDIS, LPEN, CURSOR, the address and data
    of the last I/O cycle, and the others). Below them: the boards on the bus with the ports
    they decode and their accesses each second, the ports that two boards both answer, a log
    of the I/O cycles, and a stop on an access to a chosen board. It samples only while open.
    The **Devices** tab shows each fitted expansion as it is now: its registers, its ports and
    what they do, its pointers and counters, and its memories in a hex view (RAM, ROM, buffers,
    VRAM, sector buffers, open files). A RAM byte changed there changes the device. For the M4,
    GFX9000, Ultraboost, OPL4, PlayCity, RS232C, the speech boards, the SYMBiFACE II and III, the
    IDE, the Albireo, the HD20, the mice, the Multiface II, the Dandanator, the printer port and
    the PicoGX.
  - **Profiler**: press Record, let the program run, then press Stop. It shows the time of
    each routine (entered by a CALL, an RST or an interrupt), its own and with what it calls,
    the busiest instructions, and a map of the 64K. The disassembly shows the time of each
    line as a bar. It records only while open.
  - **Raster timing overlay** (Debug menu): a tick on the picture where each OUT to the
    CRTC, the Gate Array, the PPI or the Plus palette was made, as the beam swept it.
  - **Back in time** (with the timeline on): **Back** (Shift+F7) one instruction, **Frame back**, **Run back**
    (Shift+F5) to the last breakpoint hit, and **Last write to** an address: the instruction
    that last wrote it. Running on from there replays the inputs as they came.
- **Quick save slots**: nine slots for each program. **Ctrl+1** to **Ctrl+9** load a slot,
  **Ctrl+Shift+1** to **Ctrl+Shift+9** save it. Each slot is a `.sna` file and a picture in
  `states/<program>/`, so the slots stay from one session to the next. The Snapshot window
  shows them as pictures. **File → Undo the last load** gives back the machine as it was.
- **Recording** (File → Record): video and sound into an AVI as **MJPEG** (most players,
  Windows' own player too), into an MP4 as **H.264** with [ffmpeg](https://ffmpeg.org) (small
  files: 90 seconds is about 3.5 MB), into an **animated GIF** (no sound), or the sound only into a
  WAV. The picture can be the one
  shown, the CPC, the GFX9000, both side by side, or the screen with its CRT effects. Every
  frame is recorded, also at unlimited speed.
- **The timeline** (off by default; switch it on in the Machine window): a snapshot of the machine
  every second and every input since, in 256 MB of memory at most (32 MB to 1 GB). **Ctrl+Left** goes a second back (hold it to go on). The snapshots
  are exact: from one, with the same inputs, the machine runs the same, instruction for
  instruction. A reset, a change of the machine or its media, or an edit in the debugger
  starts it again. The M4, OPL4, IDE, serial and speech cards are not rewound, nor what is
  written to a disc.
- **Input movies** (Machine → Movie): record from power-on, then every key, joystick, mouse
  and tape button. Played back with the same machine and media, it is the same run; a check
  every second shows that it stays in step, or where it went out of step.
- **The graphics finder** (Tools): memory as CPC graphics in mode 0, 1 or 2, or as Plus
  sprite data, to find sprites, fonts and screens. Set the width and the height until the
  graphics line up; select a linear layout or the CPC screen layout. Save a tile as a PNG,
  or copy it as `db` lines.
  - **Draw** on the picture, as in WinAPE, with the pens of the mode shown in their real
    colours: **Pen**, **Line**, **Box**, **Filled box** and **Fill**. A right-click on a pixel
    takes its pen. Ctrl+Z and Ctrl+Y undo and redo each stroke or shape.
  - Right-click a pen to change its ink (the 27 CPC colours, or the Plus's 4096).
  - **Copy tile** and **Paste tile**, and **Import PNG**: each pixel of the picture gets the
    pen with the nearest ink.
- **The DSK editor** (Tools, or Media → Drive → Edit):
  - Make new discs in all the CPC formats: DATA, SYSTEM, IBM, 42 or 80 tracks, ParaDOS,
    ROMDOS, Vortex, Dobbertin, or your own geometry.
  - Open standard and extended images, or edit the disc in a drive while the CPC uses it.
  - Files: import, export, delete, rename, change the user and the flags. View a file as hex,
    BASIC, text or Z80 code.
  - Tracks and sectors: the IDs, the status bytes, the weak copies, and the bytes in a hex
    editor. A map shows the owner of each block.
- **The assembler** is [RASM](https://github.com/EdouardBERGE/rasm), included in the program.
  Press F9 to assemble into the memory of the running machine. Press Ctrl+F9 to assemble and
  run. You can change the colours of the syntax.
  - Several programs can be open, each in its tab with the files it links after it. F9 builds
    the program of the tab on show.
  - RASM is version 3.4.1 from its GitHub. Our one addition tells the
    **Symbols** tab the kind of each name.
  - **A separate RASM program**: choose a `rasm` executable (the button **RASM: built-in**), and
    it assembles instead of the built-in one. A new RASM release then needs no new version of
    this program.
  - **Undo and redo** (Ctrl+Z, Ctrl+Y) for each tab, also after the editor loses the focus.
  - **Find and replace** (Ctrl+F, Ctrl+H, F3), **go to definition** (F12 or Ctrl+click), and
    a **Labels** tab with the names the file defines. Ctrl+/ puts a comment on or off for the
    selected lines; Tab and Shift+Tab move the lines in or out.
  - A column shows the cost of each line in NOPs, also for lines with several instructions
    (`ld a,1 : out (c),a`). The costs were measured on the emulated CPC. A condition shows
    taken / not taken (DJNZ 4/3).
  - Ctrl + mouse wheel makes the text larger or smaller; Ctrl+0 gives the normal size.
  - Drag a `.asm`, `.c` or `.bas` file onto the window to open it.
  - The **Symbols** tab shows each name's kind: label, local label, EQU, variable, or RASM's
    own names (PI, ASSEMBLER_RASM).
  - A program with `BUILDCPR`, `BUILDSNA` or `SAVE` writes its files into the folder of the source,
    as RASM does on the command line. Load a cartridge or snapshot from there.
  - `&` is a hex prefix, as on the CPC (`org &4000`), in the RASM, Maxam and WinAPE syntax
    choices; `#` and `$` are hex too, and AND is `and`. The **WinAPE** choice also makes
    expressions work as in Maxam. RASM knows `brk`, `list`, `nolist`, `let`, `charset` and the `relocate`
    directives itself. A `brk` label sets a debugger breakpoint.
- **C programs** have their own window (Tools → C programs). Open a `.c` file: F9 builds it with
  [SDCC](https://sdcc.sourceforge.net) and, if you name a copy of
  [CPCtelera](https://github.com/Arnaud6128/cpctelera/tree/cpctelera_next) in **C settings...**,
  with CPCtelera's library. Ctrl+F9 builds it and runs it from BASIC, as a real CPC runs a
  binary. You do not need Cygwin, make or bash.
  - The project's `cfg/*.mk` asset steps run first: images, Tiled maps, Arkos Tracker 3 music,
    packed data (zx0, zx1, zx7b, RLE-WB) and `.bin` files. Plus palettes and Plus hardware
    sprites are made too. **Convert assets** runs all of them again.
  - All 61 example projects of the newest CPCtelera_next build and run, and all 60 of release 1.04a.
  - A CPCtelera cartridge project makes a `.cpr` file, and the program starts it on a Plus.
  - The library cache and the build's temporary files are in the `cache` folder next to the
    program.
  - SDCC is not included: install it separately. [z88dk](https://z88dk.org) can be the
    compiler in its place (sccz80 or zsdcc), in **C settings...**.
  - A CPCtelera project's disc and tape images and an SNA snapshot are made too.
  - Step a C line (F10, F11, Shift+F11) and click the gutter to set a breakpoint.
- **Run to cursor** (Ctrl+F10, or the right-click menu) runs to the line under the cursor and
  goes past every breakpoint on the way, in assembly and in C. Put the mouse on a variable or
  a label to see its address and its value.
- **The BASIC window** (next to the assembler) lists the BASIC program in the machine, edits
  it, and puts it back into memory at once, as if it had been typed. It can type RUN for you.
  Its tokenizer is checked byte for byte against Locomotive BASIC itself. It opens ASCII
  `.bas` files and the files BASIC saves (tokenized, with or without an AMSDOS header), also
  protected ones. It has find and replace (Ctrl+F, Ctrl+H).
- **External debugging and code loading**: a **GDB server** for
  [DeZog](https://github.com/maziac/DeZog) in VS Code, a **command API** with the `cpcse-ctl`
  client, an **MCP server** for AI agents, and an **auto-reload** of your build. Refer to
  [External debugging](#external-debugging).
- **CSL scripts and SSM screenshots**: these are the CPC Script Language 1.5 and ScreenShot
  Management 1.1 standards by Longshot. `cpcse.exe --csl <script>` runs a script with no
  window. The SHAKER scripts run in this mode. Refer to
  [CSL scripts and SSM screenshots](#csl-scripts-and-ssm-screenshots).

### The interface

- The windows dock and change size (Dear ImGui, docking branch). You can move each window out
  of the main window.
- At the start, only the screen, the Machine and ROMs windows and the media windows (Discs,
  Tape, Cartridge, Snapshot, as tabs) are open. Open the other windows from the menus. They
  dock with their group.
- **The on-screen CPC keyboard** (Input menu): the keyboard of the 464, 664, 6128 or Plus,
  drawn from photographs of the real machines, with UK, French or Spanish legends. A key
  lights while the CPC sees it pressed. Click a key to press it; right-click to hold it down.
- **The joystick keys**: choose the keys that are the CPC joystick (Input → Joysticks and
  buttons...). The default is the arrow keys, Ctrl and Alt.
- **Joysticks and joypads**: select the controller for each CPC joystick, and redefine each
  button and direction (Input → Joysticks and buttons...). On a Plus or GX4000, a joystick
  can be digital or analogue (the Plus analogue port).
- **Keys**: the CPC layout (each key by its position) or the PC layout (each key types its
  character on the CPC), for a UK, French or Spanish CPC keyboard.
- **File → Recent files**: the last 12 discs, tapes, cartridges and snapshots.
- **Themes** (Window → Settings → Colours and themes): a colour for each part of the interface (all of
  Dear ImGui's colours and the program's own), five themes included, and your own themes as
  `.cpctheme` files.
- **Updates**: once a day at most, at the start, the program asks GitHub for the latest release. It sends
  nothing about you or your machine. When there is a newer version, a window shows what is new and can
  download it. It is installed when you restart or close the emulator.
  - To switch it off: **Window → Settings → Updates → Look for a new version at the start**.
    **Help → Look for updates...** checks at any time.
  - Settings, saved states and your own files stay. The files that an update replaces go to
    `update/previous-<version>`.
  - On macOS, in the Flatpak and in a source folder, it opens the page of the release instead.
- **The command palette** (Ctrl+Shift+P): type part of a command's name and press Enter.
- **Copy the screen** to the clipboard (Ctrl+Shift+C, or the File menu).
- **Help → Keyboard shortcuts** lists every key of the program. You can change the keys there and
  give a key to any command of the command palette. A key that is a shortcut does not go to the CPC.
- Use **Window → Interface size** to make the interface larger (90% to 200%).
- **Window → Windows can leave the main window**: switch it off if windows flash on a Linux desktop.
- A **right-click on a slider** sets the slider back to its default value.
- **Mix frames to the refresh** (Video settings → Scaling, on by default): the CPC's 50 pictures a
  second on a display with a different refresh rate. Each refresh shows the CPC pictures that are
  on during it, mixed by how long each one is on. Refer to [Known issues](#known-issues).
- The file picker shows all the drives (C:, D: and more on Windows). You can type a folder
  name into it. The Save dialog works the same way. Files with all types of names open,
  for example accented, CJK and emoji names (Windows 10 1903 or later).

## Getting started

1. Download the package for your system from the [Releases](../../releases) page:

   | System | Package |
   |---|---|
   | Windows (64-bit) | `CPCSyntaxError-win64-<version>.zip` |
   | Linux (x86_64) | `CPCSyntaxError-linux-x86_64-<version>.tar.gz` |
   | Linux (x86_64), Flatpak | `CPCSyntaxError-linux-x86_64-<version>.flatpak` |
   | macOS 10.15 or later (Apple silicon and Intel) | `CPCSyntaxError-macos-universal-<version>.zip` |

2. Unzip it into a folder.
   - **Windows: do not use `C:\Program Files`.** Windows needs administrator permission to write
     there, and the program writes its settings (the `.ini` files) and its updates in its own
     folder. Use a folder such as `C:\CPCSyntaxError`.
3. Run the program:
   - Windows: run `cpcse.exe`.
   - Linux: install SDL2 from your distribution (for example `sudo apt install libsdl2-2.0-0`),
     then run `./cpcse`.
   - Linux, Flatpak: you do not unzip it. Install it, then start CPCSyntaxError from your
     applications menu. The first install gets the freedesktop runtime from Flathub:
     ```
     flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
     flatpak install --user CPCSyntaxError-linux-x86_64-<version>.flatpak
     ```
     The Flatpak keeps its settings, screenshots and ROM folder in
     `~/.var/app/io.github.wackedman.CPCSyntaxError/data/cpcsyntaxerror`. It can open files
     in your home folder.
   - macOS: the app does not have an Apple Developer ID signature. The first time, right-click
     `CPCSyntaxError.app` and select **Open**, then select **Open** again. Keep the app in a
     folder that you can write to, because it keeps its settings inside the app.

You can also build the program yourself (refer to [Building from source](#building-from-source)).
GitHub Actions builds the packages (`.github/workflows/build.yml`; the Flatpak from `flatpak/`).

The firmware ROMs of the CPC 464, CPC 664, CPC 6128 and CPC Plus, and the system cartridge
of the GX4000, are included in `roms/`. Amstrad gave permission to distribute their copyrighted
material. Amstrad keeps that copyright.

`cpcse.exe` looks for the `roms` folder next to it. To use another folder, use **File → ROM
folder…** or `cpcse.exe --roms <folder>`. The emulator finds each file by its name. Upper and
lower case are the same.

| For | The file name must contain |
|---|---|
| CPC 464 | `464 OS`, `464 BASIC` |
| CPC 664 | `664 OS`, `664 BASIC`, `AMSDOS` |
| CPC 6128 | `6128 OS`, `6128 BASIC`, `AMSDOS` |
| 464 Plus, 6128 Plus | `6128+ OS`, `6128+ BASIC`; the 6128 Plus also `Plus A2` (its AMSDOS 0.7). Without them, the system cartridge. |
| GX4000 | `burning rubber` (the system cartridge, a `.cpr` file) |
| M4 board | `M4ROM` (included) |
| Multiface II | `multiface` (not included) |
| OPL4 General MIDI samples | `yrw801` (not included, the emulator asks for it) |
| SSA-1, dk'tronics, LambdaSpeak 3 speech | `sp0256-al2.bin`, 2 KB (not included, the emulator asks for it) |

The first start uses a CPC 6128. To use another machine, use **Machine → Model**. To load
software, use the **File** or **Media** menu, or drop a file on the window.

The emulator saves the settings in `cpcse.ini` (a few seconds after a change, and when it closes) and
the window layout in `cpcse_layout.ini`.
These files are next to the program (or, if that folder cannot be written, in your own folder: on
Windows `%APPDATA%\CPCSyntaxError`). **Window → Reset layout** sets the default layout again.

## Keys

| Key | Action |
|---|---|
| Ctrl+Shift+P | The command palette |
| Ctrl+Shift+C | Copy the CPC's screen to the clipboard |
| F11 | Fullscreen (or double-click the picture) |
| Ctrl+R | Reset |
| Ctrl+P | Pause or run |
| F10 | The STOP button of the Multiface II |
| F5 | Run or pause (everywhere; change it in Help → Keyboard shortcuts if a program needs the CPC's f5) |
| F7, F8, Shift+F8 | Step into, step over, step out |
| Shift+F7, Shift+F5 | One instruction back, run back to the last breakpoint hit |
| Ctrl+Left | A second back (with the timeline on) |
| Ctrl+1 to Ctrl+9 | Load quick save slot 1 to 9 |
| Ctrl+Shift+1 to Ctrl+Shift+9 | Save quick save slot 1 to 9 |
| Ctrl+O, Ctrl+S, Ctrl+Shift+S | Open, save, save as (in the assembler and C windows) |
| F9, Ctrl+F9 | Assemble, assemble and run (in the assembler window); build, build and run (in the C window) |
| Ctrl+F10 | Run to the cursor's line, past the breakpoints (in the assembler window) |
| F10, F11, Shift+F11 | Step a C line over, into, out (in the C window) |
| Ctrl+F, Ctrl+H, F3 | Find, find and replace, the next match (in the assembler and BASIC windows) |
| F12, Ctrl+click | Go to the definition of the name under the cursor (in the assembler window) |
| F12, middle button | Release the mouse (click the picture to give the mouse to the Symbiface or the mouse interface) |

The keys go to the CPC. The exception is when a debugger or assembler window has the focus.

In the CPC layout, the keys without a PC key in the same place are: CLR (Delete), DEL
(Backspace), COPY (Left Alt), the CPC's `[` key (the key under Esc, left of 1), the CPC's `\` key
(`\`, and on a UK keyboard also the key left of Z), and f0 to f9, f. and the small ENTER (the numeric
keypad, or F1 to F10). With joystick emulation on, the cursor keys, Ctrl and Alt are the
joystick: switch it off to use them as the CPC's cursor keys, CONTROL and COPY.

## Command line

`cpcse.exe --roms <folder>` starts the emulator with another ROM folder.
`cpcse.exe --machine <name or file>` starts it with a machine profile. It keeps your folders
for the cards; add `--machine-folders` to use the folders of the profile.
[External debugging](#external-debugging) shows the options `--gdb`, `--api`, `--load`,
`--watch`, `--run`, `--reset`, `--command` and `--symbols`. It also takes the `-i`, `-o`, `-s`
and `-O` options TRSE passes, so TRSE can run CPC programs in it
([docs/external-debugging.md](docs/external-debugging.md#trse)).

A headless screenshot mode is available for scripts:

```
cpcse.exe --shot out.bmp --model cpc6128 --frames 200 [--disk game.dsk] [--type "RUN\"GAME\n"]
          [--cart file.cpr] [--tape file.cdt] [--sna file.sna] [--savesna out.sna]
          [--crtc 0-5] [--gate-array 40007|40008|40010] [--z80 nmos|cmos] [--beam] [--ram 64-4160]
          [--gx4000-128k] [--plus-expansion classic|internal] [--roms <folder>]
          [--disk-b <file>] [--drive-a <type>] [--drive-b <type>] [--drive-side-a 0|1] [--drive-side-b 0|1] [--drive-swap] [--drive-ready]
          [--disk-writeback] [--record-tape out.cdt] [--tape-fast <baud>|instant|off] [--disc-instant] [--raster-overlay]
          [--monitor-set <id>] [--hhold -79..79] [--vhold -50..50]
          [--brightness 0-100] [--contrast 0-100] [--intensity <R,G,B>]
          [--m4 <folder>] [--m4-limit-256] [--multiface] [--dandanator <file.rom>] [--dandanator-button left|middle] [--sf2] [--sf3] [--xmass] [--ide <folder>] [--xrom <slot>=<rom file>]
          [--hd20 <file.img>] [--sf3-rombank <n>]
          [--picogx <folder>] [--picogx-launch <file>] [--picogx-menu <file.uf2>]
          [--keys <codes>] [--seq <n>] [--dumpram <file>] [--diag]
          [--mouse-interface amx|kempston|multiplay-a|multiplay-b] [--cro-group <n>]
          [--cro-machine auto|ask|keep] [--cro-ignore-hint] [--cro-wide-rom]
          [--ultraboost] [--ultraboost-roms <folder>] [--hdmi-shot hdmi.bmp]
          [--serial tcp:<host>:<port>|listen:<port>|com:<port>|loopback]
          [--gfx9000] [--v9990-shot gfx.bmp] [--video9000-shot mixed.bmp]
          [--opl4] [--playcity] [--speech ssa1|dktronics|lambdaspeak3] [--mp3card <folder>]
          [--dac digiblaster|amdrum] [--wav out.wav] [--record out.avi|out.mp4|out.gif|out.wav]
          [--gif out.gif] [--gif-frames <n>] [--gif-step <n>]
          [--record-format mjpeg|h264|gif] [--record-source shown|cpc|gfx|both]
          [--sf3-usb <folder>] [--sf3-sd <folder>] [--z88dk <folder>] [--sccz80]
          [--gfx9000-monitor beside|window|switch|video9000]
          [--mouse "w120;j5,60;j16,2;tDIR;kEnter;s<file.bmp>"]
```

The [Command line](https://github.com/WacKEDmaN/CPCSyntaxError/wiki/Command-Line) page of the wiki
explains each option. Some of them:

- `--cbuild <main.c>` builds a C project with SDCC and runs it (add `--cpctelera <folder>`,
  `--sdcc <folder>`, `--codeloc <address>` or `--force-assets` as necessary).
- `--type` types its text after the machine starts. `\n` is the Enter key.
- `--disk-writeback` writes the changes from the program into the disc file. This is off in
  headless mode and on in the window.
- `--record-tape` puts a blank tape in the deck and starts to record. At the end, the
  emulator saves the tape in that file.
- `--raster-overlay` draws the raster timing overlay on the picture.
- `--record` records the whole run: an `.avi` with picture and sound (`--record-format`
  `mjpeg`, the default), an `.mp4` (`h264`, with ffmpeg), a `.gif`, or a `.wav` with the sound only.
  `--record-source` picks the picture.
- `--gif out.gif` captures an animated GIF at the end of the run, with or without `--shot`:
  `--gif-frames` CPC frames (100), one of each `--gif-step` (1).
- `--dandanator <file.rom>` fits a Dandanator with that 512 KB file as its flash.
  `--dandanator-button left` or `middle` starts with that button held.
- `--sf3-usb` and `--sf3-sd` fit a SYMBiFACE III with that folder as its USB stick or SD card.
- `--albireo <folder>` fits an Albireo at `&FE80` with that folder as its SD card (`-` for
  none). `--albireo-usb` gives its USB port: a folder (a USB stick), `mouse` or `none`.
  `--albireo2` and `--albireo2-usb` do the same for a second board at `&FE40`.
- `--albireo-serial <line>` makes board 1 an Albireo 1.1 with its serial link to that far
  end (`tcp:host:port`, `listen:port`, `com:COM3`, `loopback`, or `-`).
  `--albireo-switches` sets its DIP switches S1 to S4 (four digits 0 or 1, default `1100`).
- `--tape-fast` sets the fast loading of the tape: a speed in baud, `instant`, or `off`. At
  the end, the emulator prints the decision for each block.
- `--disc-instant` sets instant disc loading on.
- `--mouse` runs a small script after all the other steps. The commands are: `w` (wait
  frames), `m` (move the mouse), `c` (click), `d` (double-click), `j` (hold the joystick,
  `j<bits>,<frames>`), `t` (type text), `k` (tap a key), `n` (the Multiface's STOP), `r` (reset) and
  `s` (save a screenshot). This is
  sufficient to control a desktop such as SymbOS with no window.

The models are `cpc464`, `cpc664`, `cpc6128`, `cpc464plus`, `cpc6128plus` and `gx4000`.

The headless modes write to the Command Prompt that started them. `cpcse.exe` is a windowed
program, thus the prompt does not wait for it. In a batch file that needs the result, use
`start /wait cpcse.exe ...`.

### CRO loading and group selection

On a standard Plus cartridge the active group exposes 32 physical pages of 16 KiB.
In a group containing bankable ROMs, pages 0–31 are placed by `RPHY`, including
`HIGH` pages produced by CROMANAGER. Additional `HIGH` ROMs are fitted at the expansion
slots given by `RLOG`. Programs can use the cartridge and those slots in the same group.
The cartridge address is masked by `GMSK` within the active group. Missing pages read
as zero. Groups of CPC ROMs can supply an OS, upper ROMs and a Multiface II ROM.

**Media → Cartridge → CRO loading options** controls machine selection. Auto honours a
recognised `GTGT` machine hint and asks before switching based on cartridge layout alone.
Choose Ask to confirm a model change, Keep to retain the selected machine, or ignore
the file's hint. The editor uses the proposed `GTGT` bit assignments from the integration
guide. In headless mode, an explicit `--model` keeps that machine unless
`--cro-machine auto` is also given.

```sh
./build/cpcse --shot frame.bmp --cart demo.cro --cro-group 5 --model cpc6128plus
```

CPCSyntaxError also implements the guide's **experimental** PicoGX-style group commands.
Run the sequence from RAM. Read cartridge offsets `&133C`, then `&25C4` consecutively,
then the command offset. For `&10`, the low byte of the next cartridge read address selects
the group. For `&11`, the next two cartridge reads return the group number and status
(0 for success, 1 for an unavailable group, 2 for no CRO on the PicoGX).
The bus protocol uses one-byte group numbers. The menu and `--cro-group` take the full
32-bit `GNUM`. To resume a CRO snapshot, mount the same file using the same interface.

The optional **virtual 256-page ROM board** is an emulator extension. Enable it in the
CRO loading options or pass `--cro-wide-rom` for files with bankable pages above 31.
For those groups, writing page number 0–255 to `&DFxx` selects that physical page at
`&C000` (up to 4 MiB per group). Normal cartridge groups retain their Plus mapping.
The desktop's file reader accepts files up to 1 GiB, subject to available host memory.

The [4 MiB validation cartridge](examples/cro-4mib/Diagnostic-CRO-4Mio.cro) runs
eight groups on a standard 512 KiB window. Its on-screen results cover all 256 pages,
rejected requests and interrupted contact sequences. [Test details](examples/cro-4mib/README.md)

## External debugging

Write your code in VS Code (or another editor), and let the emulator follow your build. These
functions are off until you switch them on. Use *Settings → External debugging* or the
command line. The servers listen on `127.0.0.1` only.

- **GDB server** (`--gdb`, port 12000): the `mame` remote of DeZog connects to it. It gives
  source-level debugging with breakpoints, steps, watchpoints, and views of the memory and
  the registers.
- **Command API** (`--api`, port 6128) and `cpcse-ctl` (next to `cpcse.exe`): load code,
  type, read and write memory, set breakpoints, wait for a stop and take screenshots.
- **MCP server** (`--mcp`, port 6129): AI agents (Claude Code, Claude Desktop, Cursor, VS Code)
  connect to `http://127.0.0.1:6129/mcp`. They can load and run code, type, read and write
  memory and registers, set breakpoints, step and see the screen. For Claude Code:
  `claude mcp add --transport http cpcse http://127.0.0.1:6129/mcp`.
- **Auto-reload** (`--watch build/game.bin@0x4000 --run entry`): the emulator writes each new
  build into memory and starts it again.

```
cpcse.exe --gdb --api --watch build/game.bin@0x4000 --run entry --symbols build/game.sym
cpcse-ctl load build/game.bin 0x4000 entry
```

[docs/external-debugging.md](docs/external-debugging.md) gives the DeZog `launch.json`, a
build task, all the options and all the commands.

## CSL scripts and SSM screenshots

`cpcse.exe --csl <script>` runs a CPC Script Language file with no window. The emulated program
asks for screenshots with SSM codes (the Z80 bytes `ED LL ED HH`). The emulator saves each one
as `CPCSE_<crtc>_<HHLL>.bmp`. This is the name format that the SSM standard gives for the
SHAKER portal. This mode runs only when you give `--csl`.

```
cpcse.exe --csl SHAKE27A-1.CSL --out shots --disk-dir <folder with shaker27.dsk>
```

| Option | Function |
|---|---|
| `--out <dir>` | The folder for screenshots, snapshots and `csl.log` (default `screenshots`) |
| `--roms <dir>` | The firmware and the Plus system cartridge (default `roms`) |
| `--disk-dir`, `--tape-dir <dir>` | The folders for the media that a script names |
| `--model <id>` | The machine for a script with no `cpc_model` (default `cpc6128`) |
| `--crtc <n>` | Use this CRTC type (0 to 4) for each `crtc_select` |
| `--emu-name <name>` | The prefix of the image names (default `CPCSE`) |
| `--csl-log <file>` | The log of the run (default `<out>/csl.log`) |
| `--no-chain` | Do not follow `csl_load` |
| `--no-errata` | Run published scripts exactly as written (refer to the erratum below) |

The player knows all the CSL 1.5 instructions:

- `wait_ssm 0xHHHH`: the script waits until the program sends that SSM code and its
  screenshot is saved.
- Machine configuration: `cpc_model`, `crtc_select` (0, 1, 1A, 1B, 2, 3, 4), `gate_array`,
  `memory_exp`, `rom_dir`, `rom_config`.
- `reset soft` and `reset hard`.
- Disc, tape and snapshot media, and their folders.
- Keys: `\(...)` codes, `{groups}`, `\(KOF)`, `key_from_file`, `keyboard_write`.
- The four wait instructions.
- Screenshots and snapshots (versions 1 to 3), with their names and folders.
- `csl_load`.

`crtc_select 3` with no model makes a 6128 Plus, because CRTC 3 is its ASIC. The player
goes from its menu to BASIC before the script starts. SSM `#0000` ends a `wait_ssm0000`.
`#FFFE` saves the named screenshot and `#FFFF` saves a snapshot. If the machine cannot do an
instruction, the script stops with the report that the standard gives. The report contains the
script, the line, the instruction, the reason, the CSL version of the script and the supported
version.

**Erratum.** SHAKER 2.7 added a ninth sub-test ("R4 & R9 check") to its test U. The
SHAKE27A-*.CSL scripts do not include this change. The test now ends 14.2 s to 14.7 s after
its key, but the script continues after 14 s. Thus the script does not get to the next five
AI screens. The player makes that one wait 16 s long and writes this in the log. `--no-errata`
switches this change off.

## Building from source

### Windows

You need:

- a MinGW-w64 GCC with C++17 (GCC 10 or later)
- CMake 3.16 or later
- Ninja (optional)
- the **SDL2 MinGW development package** (`SDL2-devel-2.x.x-mingw.zip` from
  <https://github.com/libsdl-org/SDL/releases>)

```
cmake -S . -B build -G Ninja -DSDL2_ROOT=C:/path/to/SDL2-2.x.x/x86_64-w64-mingw32
cmake --build build
```

Alternatively, put the `x86_64-w64-mingw32` folder of the SDL2 package into
`third_party/SDL2` and run `build.bat`.

The result is `build/cpcse.exe` and `build/cpcse-ctl.exe`. The build copies `SDL2.dll` and
the `roms` folder next to them. The GCC runtime is linked statically. You do not need more
files to run the program.

### Linux

You need GCC 10 or later (or Clang), CMake 3.16 or later, Ninja (optional), pkg-config, and
the SDL2 and OpenGL development packages. On Debian and Ubuntu:

```
sudo apt install build-essential cmake ninja-build pkg-config libsdl2-dev libgl-dev
cmake -S . -B build -G Ninja
cmake --build build
./build/cpcse
```

The result is `build/cpcse`. The build copies the `roms` and `sounds` folders next to it. Run
the program from that folder, or give `--roms <folder>`. The program looks for the drive and
keyboard sounds in `sounds/` next to the program, then in the working folder.

On Linux, the GUI runs CSL scripts with `fork` and `exec`. It opens folders with `xdg-open`
and downloads ROMs with `curl` (or `wget`). The paths in CSL scripts from Windows are not case
sensitive.

### macOS

You need the command-line tools of Xcode (Apple Clang), CMake 3.16 or later and SDL2, for
example from Homebrew. Macs with Apple silicon and Intel Macs use the same procedure:

```
xcode-select --install
brew install cmake ninja sdl2
cmake -S . -B build -G Ninja
cmake --build build
./build/cpcse
```

The interface uses OpenGL 3.2 (Core Profile). All Macs since 2011 have it. As on Linux, the
build copies the `roms` and `sounds` folders next to `build/cpcse`. Folders open with `open`.
Users report that the macOS build works. We did not test it here.

## Source layout

```
src/core/      The emulation core (a static library with no host dependencies)
src/gui/       The desktop program: SDL2, OpenGL and Dear ImGui, the debugger, the assembler,
               the cheats, the GDB server and the command API
src/ultraboost/  The firmware code of the Ultraboost card, as the emulator runs it
tools/ctl/     cpcse-ctl, the client for the command API
tools/tests/   Headless tests: the M4 board, CRO files and the Ultraboost
docs/          external-debugging.md, cartridge-formats.md, and ultraboost/ (the card)
examples/      The Ultraboost's discs with their sources, and two CRO files
flatpak/       The files that make the Linux Flatpak
roms/          The Amstrad firmware, the Plus system cartridge and the M4 ROM
               (refer to roms/README.txt)
sounds/        The drive and keyboard recordings
third_party/   Dear ImGui (docking branch), RASM, ymfm, the SP0256 core, minimp3, UnRAR, the SPS
               decoder library (for IPF, non-commercial licence) and the DejaVu Sans Mono
               font. SDL2 is not included.
```

## Project status

| Area | Status |
|---|---|
| CRTC types 0 to 4, Gate Array, monitor | Complete. The rule sets come from the Compendium. Independent reference models and SHAKER check them. |
| Z80 | Complete. It passes ZEXDOC, ZEXALL and all of z80test 1.2a. |
| PSG, PPI, disc controller, tape | Complete. They agree with their data sheets and formats. The disc controller passes 95 of 97 tests whose answers come from a real chip. The CPC firmware checks the disc timing and the tape SAVE. |
| CPC Plus ASIC | Working. Its picture uses the same monitor model as the picture of a CPC. |
| Disc images | DSK and extended DSK: read and write. HFE: read and write. IPF: read (with the SPS library). |
| Dobbertin HD20 | Working, with X-DDOS 2.10. |
| PicoGX | Working: the folder list, its save, and its real menu from firmware 1.2.3. |
| Cheats | Working. The walkthrough and the search are tested on a running CPC. |
| CSL and SSM | Complete (CSL 1.5, SSM 1.1). |
| DSK editor | Working. AMSDOS checks its file system (LOAD, SAVE, ERA, read-only). |
| User interface | All options are available, in the menus Machine, Media, Video, Audio, Input, Expansions, Tools and Debug. Work continues. |
| M4 board | Working. Files, DSK images and raw SD sectors use a folder on the PC. The ROM source of the M4 checks them. The WiFi uses the network of your PC. |
| Multiface II | Working: STOP, the menu, save and reload. |
| CPC Dandanator! Mini | Working: the slots, the flash writes and the buttons. The published design of its logic chip and the data sheet of its flash check it, and its author's menu ROM runs. Not emulated: the USB serial port. |
| Symbiface II and III, X-MASS | Working: the mouse, the RTC and the IDE/CF interface. The ATA standard and SymbOS check them. |
| Albireo | Working: the SD card, a USB stick, a USB mouse, and the Albireo 1.1 serial link with its interrupts. The CH376 and SC16C650B datasheets, the Albireo manual, its test program and UniDOS check them. |
| SYMBiFACE III sound card, WiFi and functions | Working: SymAmp's MP3 driver, TMTLOGIC's programs (SEPLAYER, SAMPLER, SE-TALK, SE-SYNTH, EMR, WEB-DK) and ROM, and SF3Monitor. The ROM banks of the SD card work with SF3-RM.BAS. Not emulated: the file functions, DFU, MIDI files, the FM radio's sound. |
| Mouse interfaces (AMX, Kempston, MultiPlay) | Working. Their CPCWiki pages check them. They are not yet tested with AMX Art, OCP Art Studio or Carrier Command. |
| CRO ROM containers | Working. The two example files of the format start on the Plus. The CRO editor writes files byte for byte as Logon-System's CRO manager. The reader follows Longshot's integration guide for emulators. |
| XPR cartridges | Working, up to 4 MB. The layout is the XPR writer of RASM; a test cartridge made by RASM switches all 8 blocks. Blocks of less than 32 banks work as in the PicoGX firmware 1.2.3. |
| Ultraboost (preview) | The card's own firmware code. Its command times were measured on the RP2350. The card is not built yet. |
| GFX9000 (V9990) and Video9000 | Working. The data comes from the application manual from Yamaha and from tests of a real V9990 on a CPC. The blitter speeds are from the measurements of openMSX. |
| OPL4 (YMF278B) | Working (the ymfm core). It needs `yrw801*.rom` for the General MIDI samples. |
| SSA-1 and dk'tronics speech | Working (the SP0256 core from MAME). It needs `sp0256-al2.bin`. |
| LambdaSpeak 3 | Working: the Epson and DECtalk modes (with the voices of your computer), the SSA-1 and dk'tronics modes, the EEPROM, the Amdrum mode, MIDI out (Windows) and the MP3 module. |
| DigiBlaster and AmDrum DACs | Working. |
| Drive and keyboard sounds | Working. They are recordings of an Amiga 600 drive and a PC keyboard. You can put your own recordings in `sounds/`. |
| RS232C serial interface | Working. The data sheets of the chips check it, and a CPC talks through it over TCP. It is not yet tested with the ROM of the card. |
| PlayCity | Working. Its NMI and IM2 timers follow the Z80 CTC manual. They are not yet tested with PlayCity software. |
| Lightguns, light pen, printers | Working. Only some tests are done. |

## Known issues

- **The display's refresh rate (v-sync).** A CPC sends 50 pictures a second. On a display that
  is not a multiple of 50 Hz (60, 75, 85, 120, 144 Hz), the pictures cannot all be on screen for
  the same time. **Mix frames to the refresh** (Video settings, on by default) mixes the pictures
  of each refresh by how long each one is on, so a colour that changes on every picture
  (`BORDER 22,17:INK 0,4,9:SPEED INK 1,1`) stays almost steady. An LCD panel does not show a
  mixed picture exactly as two pictures one after the other, so a small drift can stay. For an
  exact result, set the display to 50 Hz or 100 Hz. Many monitors accept 50 Hz.
- **SymAmp under SymbOS.** SA2 songs for 60 Hz or 70 Hz that set their speed in the pattern
  play approximately 1.4 times too slowly. The cause is the player of SymAmp, not the
  emulator. A real CPC plays them at the same speed. For MP3 playback, fit a SYMBiFACE III.
- **LambdaSpeak 3 in its Amdrum mode** takes all `&FFxx` ports. In that mode, the sound card
  of the SYMBiFACE III does not answer.
- **GFX9000.** Tests on real hardware show that some commands sometimes fail (a command that
  uses DY or NX/NY again can go wrong or stop). The emulator does not do this. The colour order
  of LMMV with DIX=1 is approximate.
- **If the program crashes**, it writes a report `crash-<date>-<time>-<number>.txt` beside
  `cpcse.ini` and shows its name. Please attach that file to an issue.

## Credits and licence

CPCSyntaxError is by **WacKEDmaN** (author and prompter). The code is written with Claude
(Anthropic).

CPCSyntaxError has the MIT licence (refer to `LICENSE`). The third-party parts keep their own
licences. Refer to `THIRD_PARTY_NOTICES.md`. Two licences permit **non-commercial use only**:
the Exomizer cruncher in the assembler, and the SPS decoder library for IPF images. The MIT
licence does not cover the Amstrad firmware and the system cartridge in `roms/` (refer to
`roms/README.txt`).

The CRTC data comes from the **"Amstrad CPC CRTC Compendium" by Longshot** (CC BY-NC-ND 4.0).
His SHAKER test suite checks it. The CSL and SSM formats are also his standards.

- **AndyHOvine**: the Advanced CRT Filter, the TRSE options and the window placement (pull request 2), and the
  UK and other keyboard layouts (pull request 3).
- **Renaud Guérin**: the ROM folder found from any start folder (pull request 5).
- **Julien Cegarra**: the animated GIF recorder (pull request 6), and the disc controller's seek that
  goes on after the end of a cylinder (pull request 15).
- **flibblesan** ([sosborne-godaddy](https://github.com/sosborne-godaddy) on GitHub): the M4 Board's
  short names for long file names (pull request 7), the fast PicoGX folder list (pull request 8),
  the M4 Board's cartridge start, saves, snapshots and file handles (pull request 9), and the
  PicoGX's saves, size limit and snapshots and the padded CPR files (pull requests 10 to 14).
- **TRONIC GPA**: the sound drop-out fix, the Plus's sound output, CRO groups on the cartridge
  bus, the virtual 256-page ROM board and the CRO loading options.
- The assembler is **RASM by Edouard BERGE**.
- Thanks to Fran Gallego for **CPCtelera** and to Arnaud6128 for **CPCtelera_next**.
- The M4 ROM is by **Duke**.
- The CPC Dandanator! Mini is by **Dandare** (dandare.es). Its published design is the source of our emulation.
- The **SPS decoder library** (KryoFlux Products & Services) reads IPF images.
- The user interface uses **Dear ImGui** by Omar Cornut, and **SDL2**.
- RAR archives open with **UnRAR by Alexander Roshal** (RARLAB, freeware). Its licence asks for
  this paragraph:

  > UnRAR source code may be used in any software to handle RAR archives without limitations
  > free of charge, but cannot be used to develop RAR (WinRAR) compatible archiver and to
  > re-create RAR compression algorithm, which is proprietary. Distribution of modified UnRAR
  > source code in separate form or as a part of other software is permitted, provided that
  > full text of this paragraph, starting from "UnRAR source code" words, is included in
  > license, or in documentation if license is not available, and in source code comments of
  > resulting package.

Amstrad CPC, CPC Plus and GX4000 are trademarks of their owners. This project has no
connection with Amstrad.
