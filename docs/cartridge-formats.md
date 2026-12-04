# Cartridge formats: CPR, CRO and XPR

CPCSyntaxError loads three cartridge formats for the CPC Plus and the GX4000 (and for a
classic CPC with a cartridge on its expansion port). This page tells you which one to use.

**Use CRO for a cartridge of more than 512 KB.** Use XPR only to run files that exist already.

## The three formats

| Format | Container | Largest size | How a program gets more than 512 KB |
|---|---|---|---|
| CPR | RIFF, form `AMS!`, chunks `cb00` to `cb31` | 512 KB (32 banks) | It cannot. |
| XPR | RIFF, form `CXME`, an `NBBK` chunk, chunks `CX` + bank number | 4 MB (256 banks) | A read of bank 0 at `&3FF8` to `&3FFF` |
| CRO | RIFF, form `CRO `, groups (`GRRO`) of ROMs | No fixed limit | A group command, after a contact sequence |

A Plus cartridge port has 19 address lines. Thus the Plus itself sees only 512 KB at one time.
Both XPR and CRO hold more than that, and both need a way to change which 512 KB the Plus sees.

## Why CRO is better

### 1. The CRO switch is protected. The XPR switch is not.

An XPR program changes the 512 KB block with one read of cartridge bank 0, at an address from
`&3FF8` to `&3FFF`. Nothing else is necessary. Thus a program that reads one of these bytes as
data (a table, a checksum, a copy of the bank) changes the block, and all the ROMs change at once.
Longshot (the author of the CRTC Compendium) does not recommend this protocol for that reason.
The last 8 bytes of bank 0 are also not usable as data.

A CRO group changes only after a sequence that no normal program reads by accident:

1. A read of `&133C`, then a read of `&25C4`, with no other cartridge read between them.
2. A read of the command address (`&0010` = select a group, `&0011` = ask for the group).
3. For "select", one more read: the low byte of its address is the group number.

A group number that is not in the file changes nothing, and the status byte tells the program.

### 2. A CRO is documented. An XPR is not.

The CRO format has a specification and an integration guide for emulators
(`CRO_Integration_Guide_for_Emulators.md`). The XPR format has no public description. The
layout that CPCSyntaxError uses comes from the XPR writer in RASM's own source code
(`BUILDCPR EXTENDED`), and the block switch comes from the code of an XPR program.

### 3. A CRO keeps information that an XPR loses.

A CRO can hold, for each group:

- a number and a label (for the menu);
- an address mask (`GMSK`), so that a small ROM repeats as its chip does;
- ROMs of four types: the lower ROM (the OS), upper ROMs, cartridge pages and a Multiface II ROM;
- a hint for the machine that the group is for (`GTGT`, a proposal).

An XPR holds only a list of 16 KB banks.

### 4. A CRO can use groups of any size.

An XPR block is always 32 banks (512 KB), and the switch can reach only 8 blocks. A CRO group
can be smaller (for example 4 groups of 256 KB). Only the first 8 pages of the 512 KB window can
be the lower ROM, so groups of 8 pages let a program use every page as the lower ROM.

## What CPCSyntaxError does with each format

| Format | In the cartridge slot | On a PicoGX |
|---|---|---|
| CPR | Up to 512 KB | Up to 1.5 MB (the PicoGX's 3 blocks) |
| XPR | Up to 4 MB (8 blocks of 512 KB) | Up to 1.5 MB (firmware 1.2.2: NBBK 32 only) |
| CRO | All groups, with the group commands | All groups, with the group commands |

- After a reset, an XPR starts again from its first block.
- A snapshot (SNA) keeps the XPR block in an `XPRB` chunk, and the CRO group in a `CRGS` chunk.
  To load such a snapshot, first load the same cartridge.
- The **CRO editor** (Tools menu) makes a CRO from CPR files. To change an XPR into a CRO,
  make one group for each 512 KB block. Then change the program's block switch into the group
  commands.

## References

- CRO format and its integration guide: `CRO_Integration_Guide_for_Emulators.md`.
- PicoGX protocol and 512 KB blocks: github.com/Neo2003/PicoGX, `Programming.md`.
- The XPR writer: `third_party/rasm/rasm.c`, `BUILDCPR EXTENDED` (form `CXME`).
