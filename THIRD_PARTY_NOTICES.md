# Third-party notices

CPCSyntaxError's own code is MIT-licensed (`LICENSE`). It includes, or links, the
components below, which keep their own licences. Their full licence texts are in the
files named here.

## Included in the source tree

| Component | Version | Author | Licence | Where |
|---|---|---|---|---|
| Dear ImGui (docking branch) | 1.92.9b | Omar Cornut and contributors | MIT | `third_party/imgui/LICENSE.txt` |
| M4 board ROM (`roms/M4ROM.ROM`, v2.0.6) | as released | Duke (spinpoint.org) | redistributed with the author's permission; his copyright | `roms/README.txt` |
| SP0256 (GI Narrator speech processor), from MAME | MAME commit 638224548b67, framework removed | Joseph Zbiciak, Tim Lindner | BSD 3-Clause | `third_party/sp0256/LICENSE` |
| DejaVu Sans Mono (the interface font, embedded) | 2.37 | Bitstream, Inc.; DejaVu changes public domain | Bitstream Vera licence | `third_party/dejavu/LICENSE.txt` |
| minimp3 (MP3 decoder) | upstream 928adbca7950 | lieff | CC0 1.0 | `third_party/minimp3/LICENSE` |
| UnRAR (reads .rar files that are dropped on the window) | 7.3.3 (unrarsrc-7.3.3.tar.gz, rarlab.com) | Alexander Roshal (RARLAB) | UnRAR freeware licence: free use to read RAR archives; it must not be used to make a RAR compatible archiver or to re-create the RAR compression | `third_party/unrar/license.txt`; the licence paragraph is in `src/gui/rar_read.h` and the README |
| SPS Decoder Library / CAPSImage 5.1 (IPF disc images) | github.com/simonowen/capsimage 502015b6e117 | Istvan Fabian, under licence to KryoFlux Products & Services Ltd | SPS licence -- NON-COMMERCIAL use only; modified only to build with GCC on Windows (CAPSImg/stdafx.h) | `third_party/capsimage/LICENCE.txt` |
| Disc drive recordings (`sounds/drive_*.wav`), "Amiga 600 floppy drive sounds" | cut and levelled | asie (opengameart.org) | CC0 1.0 | `sounds/CREDITS.txt` |
| Key press recordings (`sounds/key_press*.wav`), "Single Key Press Sounds" | trimmed and levelled | eklee, qubodup (opengameart.org / freesound.org) | **CC Attribution 3.0** | `sounds/CREDITS.txt` |
| ymfm (OPL family: the YMF278B / OPL4) | upstream 7c148285 | Aaron Giles | BSD 3-Clause | `third_party/ymfm/LICENSE` |
| RASM | 3.4.1 (upstream d6b479c), and one addition of ours | Edouard BERGE | MIT | `third_party/rasm/LICENSE` |
| apultra (RASM cruncher) | as shipped with RASM | Emmanuel Marty | zlib | header of `third_party/rasm/apultra-master/src/*.h` |
| LZSA (RASM cruncher) | as shipped with RASM | Emmanuel Marty | zlib | header of `third_party/rasm/lzsa-master/src/*.h` |
| salvador (RASM cruncher) | as shipped with RASM | Emmanuel Marty | zlib | header of `third_party/rasm/salvador/src/*.h` |
| libdivsufsort | as shipped with RASM | Yuta Mori | MIT | `third_party/rasm/apultra-master/src/libdivsufsort/LICENSE` |
| LZ4 (in `lz4.h`) | as shipped with RASM | Yann Collet | BSD 2-Clause | header of `third_party/rasm/lz4.h` |
| ZX7 (in `zx7.h`) | as shipped with RASM (modified by the RASM author) | Einar Saukas | BSD 3-Clause | header of `third_party/rasm/zx7.h` |
| ZX0 v2.2, ZX1 v1.5 and ZX7b v1.01 compressors (in `src/gui/zx_compress.cpp`) | ported from the sources in CPCtelera's `tools/zx0`, `tools/zx1`, `tools/zx7b` | Einar Saukas; ZX7b by Antonio Villena | BSD 3-Clause | header of `src/gui/zx_compress.cpp` |
| **Exomizer** (in `exomizer.h`) | as shipped with RASM | Magnus Lind | **non-commercial, non-profit use only** | header of `third_party/rasm/exomizer.h` |

**Exomizer's licence restricts the whole assembler build to non-commercial,
non-profit use.** Anyone wanting to use CPCSyntaxError commercially must rebuild
RASM without its third-party crunchers (`NO_3RD_PARTIES`), which removes Exomizer
along with the others.

## Linked into the Windows binary

| Component | Licence | Notes |
|---|---|---|
| SDL2 | zlib | shipped as `SDL2.dll`; licence in `LICENSE-SDL2.txt` beside it |
| GCC runtime (libstdc++, libgcc) | GPL v3 with the GCC Runtime Library Exception | linked statically; the exception allows this without further obligations |
| MinGW-w64 runtime and winpthreads | public domain / MIT-style (mingw-w64 licences) | linked statically |

## Documentation and data

- **"Amstrad CPC CRTC Compendium"** (ACCC) by Longshot, CC BY-NC-ND 4.0. The CRTC,
  Gate Array and monitor code quotes short passages of it in comments, with chapter
  and page references, to show where each rule comes from. Those passages remain
  Longshot's and are under his licence. The compendium itself is not included.
- **CP/M 2.2 system image** (`src/core/cpm22.cpp`): the boot sectors and BDOS of an
  Amstrad CP/M 2.2 system disc. CP/M 2.2 is Digital Research's, later made freely
  redistributable. The Amstrad loader is Amstrad's; Amstrad allows its CPC system
  software to be distributed for emulation and keeps the copyright.
- **Amstrad CPC firmware ROMs and the CPC Plus / GX4000 system cartridge**
  (`roms/`: CPC 464 and 6128 OS and BASIC, AMSDOS, and the "Basic - Burning Rubber"
  system cartridge). Amstrad have kindly given their permission for the redistribution
  of their copyrighted material but retain that copyright; the game Burning Rubber on
  the cartridge remains the copyright of its owners. None of these are covered by
  CPCSyntaxError's MIT licence.
- **The land of COAST FLYER** (`examples/ultraboost/disk_flight`, `examples/ultraboost/asm/flight_data.inc`):
  runways, roads, buildings and places (c) OpenStreetMap contributors, under the Open
  Database License (openstreetmap.org/copyright); this data stays under that licence.
  Kinds of land: (c) ESA WorldCover project 2021 / contains modified Copernicus Sentinel
  data (2021) processed by the ESA WorldCover consortium, CC BY 4.0, changed by us to a
  coarser grid. Heights: the Mapzen / Tilezen terrain tiles (SRTM and others). The race
  tracks of SPEEDWAY are from OpenStreetMap too. `docs/ultraboost/README.md` has the details.
- **The command times of the Ultraboost's V9990** (`src/ultraboost/v9990_core.cpp`, the tables
  `LMMV_T` to `BMLL_T`; `v9990_timing.h`): speeds that the openMSX project (openmsx.org) measured on a
  real V9990. openMSX is under GPL v2; only these numbers are from it, no code.
- **The raytracer's scene** (`src/ultraboost/copro_rt.inc`): after FTB's `raytracer.h`, which credits
  Paul Heckbert's "business card raytracer". The scene and the method are from it, no code.
- No other software is included.
