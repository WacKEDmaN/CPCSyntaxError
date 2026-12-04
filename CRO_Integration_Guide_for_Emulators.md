# CRO Integration Guide for Amstrad CPC / CPC+ Emulators

Revision 1 — 16 November 2026 (English version)

**Audience**: emulator (and hardware) authors who want to open, load and run **CRO** (*Containers ROMs*) files.

**Reference documents**: `README.md` (overview) and `GuideCRO_ENG.md` (details) of the CRO format.

**Label convention**:

| Label | Meaning |
|---|---|
| **[SPEC]** | Defined by the CRO format specification. |
| **[PROPOSAL]** | Proposed in this guide, non-normative. Must not be presented as part of the format. |
| **[INFO]** | Hardware or background information, with its source. Check it if your emulation depends on fine details. |

The C++17 snippets in this guide were compiled and tested together. They are **reference implementations**, not a library.

---

## 1. Overview: the life of a CRO file

```
.cro file
   │
   ├─ 1. Read and validate the container (RIFF / "CRO ")             → §2
   ├─ 2. Choose the machine (automatic by default, can be disabled)  → §3
   ├─ 3. Check that the emulated ROM interface can address everything → §4
   ├─ 4. Place the ROMs in the interface (RPHY / RLOG / RTYP)        → §4
   ├─ 5. If there are several groups: wire up group selection        → §5
   └─ 6. Reset and start
```

Guiding principle: **the file describes, the emulator places**. A CRO does not say *how* its ROMs will be reached (port, register, command). That interpretation belongs to the emulated machine and access hardware (README, §6 "Hardware Neutrality").

---

## 2. Reading a CRO file

### 2.1 Chunks that matter to an emulator

**[SPEC]**

| Chunk | Level | Role | For the emulator |
|---|---|---|---|
| `GRRO` | root | ROM group | Unit of selection; at least one expected. |
| `GNUM` | `GRRO` | Group number | Parameter of the group command (§5). Default: rank of the group. |
| `GMSK` | `GRRO` | Address mask | `effective address = address & GMSK`. Default: no mask. |
| `GLBL` | `GRRO` | Group label | Informative (display, menus). |
| `ROM ` | `GRRO` | One ROM | Contains the chunks below. |
| `RPHY` | `ROM ` | Physical number | Position in the cartridge (16 KB pages). |
| `RLOG` | `ROM ` | Logical number | Selection number as seen by the CPC (0–255). |
| `RTYP` | `ROM ` | Type | 0 LOW, 1 HIGH, 2 BANKABLE, 3 MF2. |
| `RID ` | `ROM ` | Identifier | Informative. |
| `RDT ` | `ROM ` | Data | Binary content of the ROM. |

In the CPC+ context most of these chunks are **optional**. Only the data (`RDT `) and its position (`RPHY`) are indispensable for a Plus cartridge.

### 2.2 Robustness rules (mandatory)

1. **Signature**: `RIFF` at offset 0, `CRO ` at offset 8. Otherwise it is not a CRO.
2. **Container size**: the field at offset 4 holds *file size − 8*. The real end of the file is therefore `value + 8`. (Classic mistake: comparing the current offset with the raw value.)
3. **Little-endian** for all integers.
4. **Padding**: any chunk with an odd size is followed by a padding byte, **not counted** in its size.
5. **Unknown chunk = skip it, no error**, at every level (root, `GRRO`, `ROM `). This is the extensibility guarantee of RIFF and of the format: new chunks will be added.
6. **Do not assume any order** between sibling chunks (unless a constraint has been verified). An `RDT ` may come before its `RPHY`.
7. **Numeric values are 4 bytes**: a `GNUM`, `GMSK`, `RTYP`, `RLOG` or `RPHY` chunk whose declared size is not 4 is ignored, never read beyond its size.
8. **Bounds**: a chunk size that exceeds its container is a file error (truncated file), not a reason to read out of the buffer.
9. **Strings** (`GLBL`, `RID `): not zero-terminated, length = chunk size; never copy them into a fixed-size buffer without a bound.
10. **No group** in the file: treat it as an explicit error (not a "successful" load that contains nothing).

### 2.3 Reference code

Data model:

```cpp
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

// Identifier of the machine-hint chunk (PROPOSAL, provisional name, non-normative).
static const char* kMachineHintId = "GTGT";

struct CroRom {
    std::string id;                    // RID  (optional)
    std::optional<uint32_t> type;      // RTYP (optional) 0 LOW, 1 HIGH, 2 BANKABLE, 3 MF2
    std::optional<uint32_t> logical;   // RLOG (optional)
    std::optional<uint32_t> physical;  // RPHY (optional)
    std::vector<uint8_t> data;         // RDT
};
struct CroGroup {
    uint32_t number = 0;               // GNUM (default: rank of the group in the file)
    std::string label;                 // GLBL (optional)
    uint32_t mask = 0xFFFFFFFF;        // GMSK (default: no mask)
    uint32_t machineHint = 0;          // machine hint (PROPOSAL), 0 = unspecified
    std::vector<CroRom> roms;
};
struct CroFile { std::vector<CroGroup> groups; };
```

File parser (in-memory buffer):

```cpp
static uint32_t rd32(const uint8_t* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}
struct Chunk { char id[5]; const uint8_t* data; uint32_t size; };

// Reads the chunk header at 'pos' inside [buf, buf+end). 'next' = next chunk (padding included).
static bool nextChunk(const uint8_t* buf, size_t end, size_t pos, Chunk& c, size_t& next) {
    if (pos + 8 > end) return false;
    memcpy(c.id, buf + pos, 4); c.id[4] = 0;
    c.size = rd32(buf + pos + 4);
    if (c.size > end - pos - 8) return false;           // declared size exceeds the container
    c.data = buf + pos + 8;
    next = pos + 8 + c.size + (c.size & 1);              // RIFF padding
    return true;
}
// Numeric value: the specification requires 4 bytes (little-endian uint32).
static bool value32(const Chunk& c, uint32_t& v) {
    if (c.size != 4) return false;                       // unexpected size: chunk ignored
    v = rd32(c.data); return true;
}

bool parseCro(const uint8_t* buf, size_t len, CroFile& out, std::string& err) {
    if (len < 12 || memcmp(buf, "RIFF", 4) || memcmp(buf + 8, "CRO ", 4)) { err = "not a CRO file"; return false; }
    size_t end = std::min<size_t>(len, size_t(rd32(buf + 4)) + 8);   // the field holds "file size - 8"
    Chunk c, s, r; size_t next, sn, rn;
    for (size_t pos = 12; pos < end; pos = next) {
        if (!nextChunk(buf, end, pos, c, next)) { err = "truncated top-level chunk"; return false; }
        if (strcmp(c.id, "GRRO")) continue;                          // unknown top-level chunk: ignored
        CroGroup g; g.number = uint32_t(out.groups.size());
        for (size_t sp = 0; sp < c.size; sp = sn) {
            if (!nextChunk(c.data, c.size, sp, s, sn)) { err = "truncated GRRO sub-chunk"; return false; }
            uint32_t v;
            if      (!strcmp(s.id, "GNUM")) { if (value32(s, v)) g.number = v; }
            else if (!strcmp(s.id, "GMSK")) { if (value32(s, v)) g.mask = v; }
            else if (!strcmp(s.id, "GLBL")) g.label.assign((const char*)s.data, s.size);
            else if (!strcmp(s.id, kMachineHintId)) { if (value32(s, v)) g.machineHint = v; }
            else if (!strcmp(s.id, "ROM ")) {
                CroRom rom;
                for (size_t rp = 0; rp < s.size; rp = rn) {
                    if (!nextChunk(s.data, s.size, rp, r, rn)) { err = "truncated ROM sub-chunk"; return false; }
                    if      (!strcmp(r.id, "RID ")) rom.id.assign((const char*)r.data, r.size);
                    else if (!strcmp(r.id, "RTYP")) { if (value32(r, v)) rom.type = v; }
                    else if (!strcmp(r.id, "RLOG")) { if (value32(r, v)) rom.logical = v; }
                    else if (!strcmp(r.id, "RPHY")) { if (value32(r, v)) rom.physical = v; }
                    else if (!strcmp(r.id, "RDT ")) rom.data.assign(r.data, r.data + r.size);
                    // any other sub-chunk: ignored
                }
                g.roms.push_back(std::move(rom));
            }
            // any other GRRO sub-chunk: ignored
        }
        out.groups.push_back(std::move(g));
    }
    if (out.groups.empty()) { err = "no group (GRRO) in the file"; return false; }
    return true;
}
```

**Policy for a missing `RPHY`** — **[PROPOSAL]**: use the ROM's rank in its group (0, 1, 2…). This is what the placement code in §4 does. A hardware implementation may choose to reject the ROM, but it must **not** then succeed silently: tell the user that a ROM was not loaded.

---

## 3. Choosing the machine before execution

A CRO is deliberately **hardware-neutral**. Unlike a `.cpr` (which implies a CPC+), the `.cro` extension says nothing about the target machine. The emulator must therefore decide, or ask.

### 3.1 Why automatic selection should be on by default

- **Users drop a file without looking at the configuration.** If the current machine does not fit, the result (invisible ROM, ignored cartridge, crash) is perceived as an emulator or file failure.
- **The extension cannot serve as a clue.** Only the content and, if present, the machine-hint chunk (§3.4) provide information.
- **Asymmetry of costs**: a wrong automatic switch is fixed with one click (and a notification explains it); not switching when the content needs another machine leaves the user with no lead.
- **It is existing practice**: emulators already switch to a CPC+ when given a `.cpr`.

Automatic selection is therefore the default. It must nevertheless remain **disable-able** (§3.2).

### 3.2 Options to expose to the user

| Option | Values | Default |
|---|---|---|
| **Machine selection when loading a CRO** | **Auto** (switch and inform) · **Ask** (propose, confirmation) · **Keep the current machine** | **Auto** |
| **Ignore the file's machine hint** | yes / no | no |

"Ignore the hint" is useful when the hint is wrong, outdated or untrusted: the emulator then falls back on the no-hint behaviour (§3.5, steps 3 and 4).

### 3.3 Why one may want to stay on a given machine

A machine imposed by the user must **never** be overridden against their will. Legitimate cases:

- **Testing under real constraints**: a 464+ or a GX4000 has only 64 KB of RAM, whereas a 6128+ has 128 KB. A developer targeting the 464+ wants to see their program fail or restrict itself like on the real machine. The GX4000 also has neither keyboard nor disc drive.
- **Checking compatibility**: running the same content on several models, one at a time.
- **Configured expansion hardware**: the user has set up their emulation (ROM board, dedicated expansion); switching would destroy it.
- **Session in progress**: a machine change implies a **reset**. An automatic switch wipes the current state.
- **Imposed conditions**: demos, tournaments, reference recordings.
- **Wrong hint** in a third-party file.

### 3.4 Machine-hint chunk — **[PROPOSAL]**

> This chunk **does not exist yet** in the CRO specification. The name is provisional. It is described here so that emulators can anticipate it. A reader that ignores it remains compliant.

| Property | Proposed value |
|---|---|
| Identifier | `GTGT` (provisional) |
| Location | Inside `GRRO`, next to `GLBL` / `GMSK` |
| Size | 4 bytes, little-endian uint32 |
| Content | **Bit mask**: "machines this group is intended for or validated on" |
| Bit numbers | Those of the "CPC type" field of SNA snapshots: 0 = 464, 1 = 664, 2 = 6128, 4 = 6128+, 5 = 464+, 6 = GX4000 (bit 3 and bits ≥ 7 reserved) |
| Value 0 / chunk absent | Unspecified |
| Unknown bits | Ignored |

**Rules**:

1. **Purely informative.** A reader must **never refuse** a CRO because of this chunk.
2. It expresses an **author's preference** ("intended or validated on"), not a technical requirement: a program may perfectly well detect the machine and adapt.
3. It describes a **machine model**, never the access hardware (ROM board, expansion, cartridge). Access hardware is part of the emulation configuration (§4).
4. If several groups carry different hints, the emulator follows the one of the group it activates first (the first in the file).

### 3.5 Resolution order

| Step | Source | Behaviour |
|---|---|---|
| 1 | "Keep the current machine" setting | Nothing changes. |
| 2 | Machine hint from the file (unless "ignore" is set) | If the current machine is in the mask: nothing changes. Otherwise, switch (or ask) to the **most capable** model in the mask. |
| 3 | Heuristic on the content | **Suggestion with confirmation**, never a silent switch. |
| 4 | Nothing usable | Current machine kept. |

**Choosing a model within the mask: "who can do more can do less".** Recommended order: 6128+, 6128, 464+, 664, 464, GX4000. The 6128+ (128 KB of RAM, disc drive, ASIC) runs everything a 464+ or a GX4000 runs: the emulator therefore avoids those two when the choice is free. This order applies **inside what the author declared**: if the mask contains only the 464+, take the 464+.

**Heuristic (step 3)**: groups of 32 pages or fewer, `GMSK` ≤ `0x7FFFF`, `RPHY` ≤ 31 and at least one `BANKABLE` ROM suggest a Plus cartridge. This is a **weak clue** (bankable also works on classic CPCs); it must only trigger a proposal.

### 3.6 Reference code

```cpp
enum Model { CPC464 = 0, CPC664 = 1, CPC6128 = 2, CPC6128Plus = 4, CPC464Plus = 5, GX4000 = 6 };  // numbering of the SNA "CPC type" field
constexpr uint32_t bit(Model m) { return 1u << m; }
constexpr uint32_t kKnownModels = bit(CPC464) | bit(CPC664) | bit(CPC6128) | bit(CPC6128Plus) | bit(CPC464Plus) | bit(GX4000);
constexpr bool isPlus(Model m) { return m == CPC6128Plus || m == CPC464Plus || m == GX4000; }

enum class AutoMode { Auto, Ask, Keep };           // Auto = default
struct MachineOptions {
    AutoMode mode = AutoMode::Auto;                // "Keep the current machine" = Keep
    bool ignoreHint = false;                       // ignore the machine-hint chunk
};
struct Decision { std::optional<Model> target; bool needConfirm = false; std::string why; };

// WEAK clue: typical content of a Plus cartridge (never switch silently on this alone).
static bool looksLikePlusCartridge(const CroFile& f) {
    bool bankable = false;
    for (const CroGroup& g : f.groups) {
        if (g.mask > 0x7FFFF) return false;
        for (size_t i = 0; i < g.roms.size(); ++i) {
            if (g.roms[i].physical.value_or(uint32_t(i)) > 31) return false;
            if (g.roms[i].type == 2u) bankable = true;
        }
    }
    return bankable;
}

Decision chooseMachine(const CroFile& f, Model cur, const MachineOptions& o) {
    Decision d;
    if (o.mode == AutoMode::Keep) { d.why = "mode \"keep the current machine\""; return d; }
    uint32_t hint = (!o.ignoreHint && !f.groups.empty()) ? (f.groups.front().machineHint & kKnownModels) : 0;
    if (hint == 0) {
        if (!isPlus(cur) && looksLikePlusCartridge(f)) {
            d.target = CPC6128Plus; d.needConfirm = true; d.why = "typical content of a Plus cartridge (heuristic)";
        } else d.why = "no usable hint: machine unchanged";
        return d;
    }
    if (hint & bit(cur)) { d.why = "the current machine is among the targeted machines"; return d; }
    static const Model preference[] = { CPC6128Plus, CPC6128, CPC464Plus, CPC664, CPC464, GX4000 };  // "who can do more can do less"
    for (Model m : preference) if (hint & bit(m)) { d.target = m; break; }
    d.needConfirm = (o.mode == AutoMode::Ask);
    d.why = "machine targeted by the file's hint";
    return d;
}
```

### 3.7 User experience

- In **Auto** mode: switch, then show a non-blocking notification ("Machine changed: CPC 6128+ — indicated by the file. Undo?").
- Make the **reset** explicit: changing machine restarts the emulation.
- Remember the user's choice at the setting level, not per file.
- Never modify the file.

---

## 4. Integrating the ROMs: ROM interfaces, hardware limits, dedicated expansion

### 4.1 The model: an emulated "ROM interface"

A real machine reaches its ROMs through a **mechanism** (selection register, cartridge pages, expansion board). To stay neutral, do not hard-code "the CPC+": model the **ROM interface** and its capabilities. The CRO provides the numbers; the interface says what it can do with them.

### 4.2 ROM interfaces to know

| Interface | Capacity | Notes |
|---|---|---|
| Machine internal ROMs | Lower (system) ROM and built-in upper ROM(s) | The CRO may replace or complete them. |
| **CPC+ / GX4000 cartridge** | **32 pages of 16 KB (512 KB)**: 19-bit address = 14 page bits + 5 selection bits | Beyond that: groups (§5). **[INFO]** CRO Guide. |
| **Classic expansion ROM board** | Up to 256 numbers (selection port `&DFxx`) | Decoding depends on the board (§4.4). |
| **Dedicated expansion (hypothesis)** | Chosen by the designer: for example 256 ROMs or more, redefined selection port | May **bypass** the cartridge system and make RLOG and RPHY equivalent. |

An emulator supporting every generation carries several interfaces; **the emulated machine activates one or several of them**.

### 4.3 Interpretation of RTYP / RLOG / RPHY per interface

| Field | CPC+ cartridge | Classic ROM board | Dedicated expansion |
|---|---|---|---|
| **RPHY** | Page in the 32-page window (0–31). **Decisive placement field.** | Ignored. | Designer's choice (often merged with RLOG). |
| **RLOG** | Logical number subject to the ASIC conversion (§4.4) | ROM number on the selection port (0–255) | ROM number on the redefined port |
| **RTYP** | LOW / BANKABLE: candidates for the lower ROM (via RMR2); HIGH: upper area | LOW: lower ROM; HIGH: upper ROM | Designer's choice |

The exact interpretation of the types is an emulation matter. The fields are **made to be interpreted by the hardware** (README §6). A single file must be able to serve several interfaces.

As an example, CROMANAGER's CPR import produces: the first 8 pages as `BANKABLE`, the following ones as `HIGH`, `RPHY` = page number, and `RLOG` = 7 for page 3 (AMSDOS equivalent).

### 4.4 Integration limits to model

- **Bit 7 conversion on CPC+** — **[INFO]** *CRO Guide; to be confirmed in the Arnold V specifications*: ROM-number bit 7 set to 1 → directly addresses the cartridge page (bits 0–4); bit 7 at 0 → compatibility conversion: logical ROM 7 → page 3, other values → page 1. An "old generation" program therefore only sees two pages through logical numbers.
- **Lower ROM positions** — **[INFO]**: RMR2 can place the lower ROM at `&0000`, `&4000` or `&8000`; the `&C000` area is that of the upper ROM. The first 8 pages are the ones that can serve as lower ROM.
- **Initialisation by the firmware** — **[INFO]** *CRO Guide*: the system only initialises a small number of ROMs at start-up (for example up to 15 on a 6128, while 256 numbers are addressable). A high-numbered ROM is not initialised by the system: the program must call it explicitly.
- **Decoding of the selection port** — **[INFO]** *CPCWiki, SYMBiFACE II*: some expansions only decode the 5 low-order bits and/or a partial address; numbers "wrap around" (n ≡ n mod 32) and may hide cartridge pages. The emulation must therefore **carry the decoding mask of the emulated hardware**, not assume full decoding.
- **Absent ROM ("norom")**: reads `0` at every address. The "holes" left by missing `RPHY` values behave this way.
- **Duplicate RLOG**: two ROMs with the same logical number in different groups cannot coexist. Only one group is active at a time (§5); inside a single group, report the conflict.
- **Capacity**: if the CRO exceeds what the interface can hold, never truncate silently.

### 4.5 Hypothesis: dedicated expansion hardware

In emulation, the user does not always know whether they (virtually) own the required hardware. A 256-ROM CRO launched on a standard CPC+ requires an expansion that redefines the selection. Two principles:

1. **The file does not embed this information.** The CRO stays neutral.
2. **The emulator performs a mechanical check**: it compares the numbers in the file with the capabilities of the emulated interface. If they do not fit, it says so and offers to enable a suitable interface.

Declaring the capabilities of each interface:

```cpp
// What the emulated ROM interface is able to address (see section 4 of the guide).
struct RomInterface {
    const char* name;
    uint32_t romNumbers;     // selectable ROM numbers (32: Plus cartridge; 256: dedicated expansion...)
    uint32_t windowPages;    // 16 KB pages visible at once (32 = 512 KB window)
    bool     groupSwitch;    // is a group-switch command available?
};
struct FitReport { bool ok = true; std::vector<std::string> problems; };

// MECHANICAL check: can the interface address the numbers found in the file?
FitReport checkFit(const CroFile& f, const RomInterface& hw) {
    FitReport rep;
    if (f.groups.size() > 1 && !hw.groupSwitch)
        rep.problems.push_back("several groups, but the interface has no group command: only the first one is reachable");
    for (const CroGroup& g : f.groups)
        for (size_t i = 0; i < g.roms.size(); ++i) {
            const CroRom& r = g.roms[i];
            uint32_t phys = r.physical.value_or(uint32_t(i));
            if (phys >= hw.windowPages)
                rep.problems.push_back("group " + std::to_string(g.number) + ": RPHY " + std::to_string(phys) + " outside the " + std::to_string(hw.windowPages) + "-page window");
            if (r.logical && *r.logical >= hw.romNumbers)
                rep.problems.push_back("group " + std::to_string(g.number) + ": RLOG " + std::to_string(*r.logical) + " not addressable (" + hw.name + ": " + std::to_string(hw.romNumbers) + " numbers)");
        }
    rep.ok = rep.problems.empty();
    return rep;
}
```

What to do when `checkFit` reports problems:

| Situation | Proposal to the user |
|---|---|
| Numbers beyond capacity (`RLOG` 200 on a 32-number interface) | "This file requires a 256-ROM expansion. Enable it?" |
| Several groups without a group command | "Only the first group is reachable. Pick a group in the menu, or enable group selection?" |
| User declines | Load what fits **and say so**, or cancel. Never silent truncation. |

This check does not detect a program that would expect a particular interface while staying within the limits (for example 32 ROMs). That is an accepted limitation.

---

## 5. Several groups: group selection

### 5.1 The model: a window of 32 ROMs (512 KB)

A `GRRO` group appears to the CPC+ as a **window of 32 ROMs** (512 KB, 19 address bits). Group selection **moves this window** within the ROM memory, like segmentation. "Who can do more can do less": a group of fewer than 32 ROMs is the same object, with a shorter useful part; the `GMSK` mask limits or repeats its content.

For each group the emulator keeps three values:

- `Id` = `GNUM`;
- `Base` = address (in ROM space) of page 0 of the group;
- `Mask` = `GMSK`.

**Effective address = `(address & Mask) + Base`.**

The **group active at start-up** is the first group of the file (not necessarily `GNUM` = 0).

Why groups of 8 ROMs rather than a single one of 32: only the first 8 pages can serve as lower ROM; several small groups make it possible to exploit this flexibility **[INFO]** *CRO Guide*.

### 5.2 Computing the bases (worked example)

The example file from the CRO Guide, plus a third group with a mask:

| Group | `GNUM` | `RPHY` present | `GMSK` | Pages occupied | `Base` |
|---|---|---|---|---|---|
| 1st | 0 | 0, 1, 4, 6 | `0x7FFFF` | 7 (up to `RPHY` 6) | `0x00000` |
| 2nd | 1 | 0, 2, 4 | `0x7FFFF` | 5 (up to `RPHY` 4) | `0x1C000` |
| 3rd | 5 | 0, 1 | `0x07FFF` | 2 | `0x30000` |

Rule: `Base` of the next group = `Base` + (max `RPHY` + 1) × 16 KB. Missing `RPHY` values leave holes that read as 0.

Reads in this file (cartridge addresses):

| Active group | Read at | Result |
|---|---|---|
| 0 | `0x04000` | ROM `RPHY` 1 of group 0 |
| 0 | `0x08000` | Hole (`RPHY` 2 absent) → `0` |
| 1 | `0x08000` | ROM `RPHY` 2 of group 1 (flash `0x1C000 + 0x8000`) |
| 5 | `0x08000` | `0x08000 & 0x7FFF = 0` → **wrap-around** onto ROM `RPHY` 0 of group 5 |

The placement code:

```cpp
constexpr uint32_t kPage = 16384;

struct PlacedGroup { uint32_t number, base, mask; };
struct Layout { std::vector<PlacedGroup> groups; std::vector<uint8_t> flash; };

// Places each ROM at: group base + RPHY * 16 KB.
// Next group base: base + (max RPHY + 1) * 16 KB  (missing RPHY values leave 16 KB "holes").
// Missing RPHY: use the ROM's rank in the group (RECOMMENDATION, to be validated by the format author).
bool layoutCro(const CroFile& f, uint32_t capacityBytes, Layout& L, std::string& err) {
    uint32_t base = 0;
    for (const CroGroup& g : f.groups) {
        uint32_t maxPhys = 0; bool any = false;
        for (size_t i = 0; i < g.roms.size(); ++i) {
            const CroRom& r = g.roms[i];
            if (r.data.empty()) continue;
            uint32_t phys = r.physical.value_or(uint32_t(i));
            uint64_t end = uint64_t(base) + uint64_t(phys) * kPage + r.data.size();
            if (end > capacityBytes) { err = "the CRO exceeds the capacity of the emulated ROM interface"; return false; }
            if (L.flash.size() < end) L.flash.resize(end, 0x00);   // hole = "norom" = reads 0 everywhere
            std::copy(r.data.begin(), r.data.end(), L.flash.begin() + base + phys * kPage);
            maxPhys = std::max(maxPhys, phys); any = true;
        }
        L.groups.push_back({g.number, base, g.mask});
        if (any) base += (maxPhys + 1) * kPage;
    }
    return true;
}
```

### 5.3 Switching protocol (PicoGX system) — **[PROPOSAL]**

> The PicoGX's 512 KB block selector, which is already documented, offers only 3 fixed positions. The commands below generalise that principle to the groups of a CRO. At the time of writing they are **proposed** to the card's designer and are **not part** of its public documentation. They are used here as a **reference protocol** for an emulation.

**Communication principle (documented)**: a cartridge has no write line. Everything goes through **address reads**:

1. read `&133C`, then `&25C4`, **consecutive, with no other cartridge read between them**;
2. the address read **next** is the **command number**;
3. the code that issues the sequence must run **from RAM**, otherwise instruction fetches get in between.

If cartridge bank 0 is mapped at `&4000` or `&8000`, add that offset to **all** addresses (for example `&533C` and `&65C4` for `&4000`).

**Proposed commands**:

| Command | No. | Parameter | Effect |
|---|---|---|---|
| `CMD_GROUPSELECT` | `0x10` | Next read: **low byte of the address = `GNUM`** (0–255) | Activates the group with that `GNUM`. Immediate switch. |
| `CMD_GROUPQUERY` | `0x11` | none | The **next 2 cartridge reads** return: the active `GNUM`, then the status. After that, normal reads. |

**Status codes** (last group command):

| Code | Name | Meaning |
|---|---|---|
| `0x00` | OK | Executed (initial value). |
| `0x01` | UNKNOWN_ID | `GNUM` absent from the file; **the active group does not change**. |
| `0x02` | NO_CRO | No group loaded. |

**Properties**:

- No switch on an **isolated read**: the full arming sequence, the command, then the parameter are all required.
- An unknown `GNUM` never alters the state.
- Limit: `GNUM` from 0 to 255.
- Numbers `0x10` and `0x11` must be confirmed with the card's designer (decoding width of the command number, numbers that are actually free).

**Interactions to handle**:

- **PicoGX 512 KB block selector** (reads of `&3FFC..&3FFF` in bank 0, cartridges > 512 KB): on a CRO, **disable it**. Otherwise the last 4 bytes of ROM 0 become unreadable as data.
- **Save sessions** (commands 5/6/7: bank 0 is replaced by the save data): ignore `0x10` and `0x11` while a session is open.
- **Save states**: include the active group, the status, the arming state machine and the reply counter.

**For the emulator**, two points of attention:

- Count **every** read that reaches the cartridge as a "cartridge read", including the instruction fetch at `&0038` on an interrupt when bank 0 is mapped at `&0000`. Reproduce faithfully, do not filter.
- No group interface? Offer a **group selector in the emulator's UI** (equivalent to `select(i)` below).

### 5.4 Reference code, emulator side

```cpp
constexpr uint32_t kArm1 = 0x133C, kArm2 = 0x25C4;          // arming sequence (cartridge addresses)
constexpr uint8_t  kCmdGroupSelect = 0x10, kCmdGroupQuery = 0x11;   // PROPOSAL
enum GroupStatus : uint8_t { StOk = 0x00, StUnknownId = 0x01, StNoCro = 0x02 };

class CroCartridge {
public:
    explicit CroCartridge(Layout l) : L(std::move(l)) { if (!L.groups.empty()) select(0); else status = StNoCro; }

    // 'a' = CARTRIDGE address: CPU address minus the offset where bank 0 is mapped (0, &4000 or &8000).
    uint8_t read(uint32_t a) {
        switch (st) {
        case WaitGroup: st = Idle; onGroup(uint8_t(a)); return data(a);   // parameter: low byte = GNUM
        case WaitCmd:   onCommand(uint8_t(a));          return data(a);   // command: the address is the number
        case Got1:      st = (a == kArm2) ? WaitCmd : (a == kArm1 ? Got1 : Idle); return data(a);
        case Idle:      if (a == kArm1) st = Got1; break;
        }
        if (queryPending) { --queryPending; return queryPending ? curId : status; }   // GROUPQUERY reply
        return data(a);
    }
private:
    enum State { Idle, Got1, WaitCmd, WaitGroup } st = Idle;
    Layout L; uint32_t curBase = 0, curMask = 0xFFFFFFFF; uint8_t curId = 0, status = StOk, queryPending = 0;

    uint8_t data(uint32_t a) const {                          // effective address = (a & GMSK) + base
        uint64_t off = uint64_t(a & curMask) + curBase;
        return off < L.flash.size() ? L.flash[off] : 0x00;    // "norom": reads 0 at every address
    }
    void select(size_t i) { curBase = L.groups[i].base; curMask = L.groups[i].mask; curId = uint8_t(L.groups[i].number); }
    void onCommand(uint8_t cmd) {
        switch (cmd) {
        case kCmdGroupSelect: st = WaitGroup; break;
        case kCmdGroupQuery:  queryPending = 2; st = Idle; break;
        default:              st = Idle; break;               // any other command: outside this module
        }
    }
    void onGroup(uint8_t n) {
        if (L.groups.empty()) { status = StNoCro; return; }
        for (size_t i = 0; i < L.groups.size(); ++i)
            if (L.groups[i].number == n) { select(i); status = StOk; return; }
        status = StUnknownId;                                 // unknown GNUM: state unchanged
    }
};
```

### 5.5 Example, Z80 program side

Code executed **from RAM**, bank 0 mapped at `&0000` in this example. If it is mapped at `&4000` or `&8000`, add that offset to every address (`&533C`, `&65C4`, `&4010`, and `B` = `&40` for the parameter).

```z80
Contact_Addr1  equ &133C
Contact_Addr2  equ &25C4
CmdGroupSelect equ &10
CmdGroupQuery  equ &11

; Switch to a group.  Input: A = GNUM (0..255)
SelectGroup:
        di
        ld   e,a                 ; save the GNUM
        ld   bc,CmdGroupSelect
        ld   a,(Contact_Addr1)
        ld   a,(Contact_Addr2)
        ld   a,(bc)              ; GROUPSELECT command
        ld   b,0                 ; B = 0: bank 0 at &0000
        ld   c,e                 ; C = GNUM
        ld   a,(bc)              ; parameter: the switch is immediate
        ei
        ret

; Query the active group.  Output: D = active GNUM, E = status
QueryGroup:
        di
        ld   bc,CmdGroupQuery
        ld   a,(Contact_Addr1)
        ld   a,(Contact_Addr2)
        ld   a,(bc)              ; GROUPQUERY command
        ld   hl,&0000            ; any address of bank 0
        ld   d,(hl)              ; 1st read: active GNUM
        ld   e,(hl)              ; 2nd read: status
        ei
        ret
```

Usage: go from group 0 to group 1, then check.

```z80
        ld   a,1
        call SelectGroup
        call QueryGroup          ; D = 1 expected
        ld   a,e
        or   a
        jr   nz,UnknownGroup     ; status ≠ 0: the requested group does not exist
```

`di` / `ei` protects the sequence from an interrupt that would insert a cartridge read between the two arming addresses; restore the previous interrupt state if your program had already disabled them.

---

## 6. Practical drag-and-drop cases

| Situation | Auto mode (default) | Ask mode | Keep mode |
|---|---|---|---|
| CRO with a "Plus" hint, current machine 464 | Switches to 6128+, notification | Proposes the switch | Loads, warns on capacity problems |
| CRO with a "464+"-only hint, current machine 6128+ | Switches to 464+ (choice within the mask) | Proposes | Loads |
| CRO whose hint contains the current machine | Nothing changes | Nothing changes | Nothing changes |
| CRO without hint, typical Plus-cartridge content, classic machine | Proposes the 6128+ (confirmation) | Proposes | Loads |
| CRO without hint or clue | Current machine | Current machine | Current machine |
| "Ignore the hint" option enabled | Falls back on the heuristic (confirmation) | Same | Nothing |
| CRO whose numbers exceed the interface | Proposes enabling the expansion or a partial load, **never silently** | Same | Same |
| Multi-group CRO on an interface without a group command | First group active, group selector offered | Same | Same |

---

## 7. Conformance checklist

Your implementation must, at a minimum:

- [ ] Reject a file without `RIFF` + `CRO `; reject a file without any `GRRO`.
- [ ] Use `size + 8` as the end of the file.
- [ ] Handle the padding of odd-sized chunks.
- [ ] Skip unknown chunks at the root, inside `GRRO` and inside `ROM `, including odd-sized ones.
- [ ] Load a CRO whose optional chunks (`GNUM`, `GMSK`, `GLBL`, `RID `, `RTYP`, `RLOG`) are absent.
- [ ] Load a CRO whose `RDT ` precedes `RPHY`.
- [ ] Ignore a value whose size is ≠ 4 without losing synchronisation.
- [ ] Fail cleanly on a truncated file.
- [ ] Never lose a ROM silently (report any rejection or truncation).
- [ ] Apply `(address & GMSK) + Base` to every cartridge read.
- [ ] Read holes and absent ROMs as `0`.
- [ ] Expose the options of §3.2; never change machine without informing the user.
- [ ] If group selection is implemented: strict arming (`&133C` then `&25C4`, consecutive), unknown `GNUM` with no effect on the state, consistent status.

---

## 8. Status of the items and open points

| Item | Status |
|---|---|
| CRO format, chunks, reading rules | **[SPEC]** |
| Machine-hint chunk (`GTGT`, SNA bits) | **[PROPOSAL]**, provisional name, to be validated by the format author |
| Policy for missing `RPHY` → rank in the group | **[PROPOSAL]** |
| Commands `0x10` / `0x11`, status codes | **[PROPOSAL]**, numbers to be confirmed with the PicoGX designer |
| ROM interfaces, bit 7 conversion, RMR2, decoding | **[INFO]**, to be confirmed in the hardware specifications |

Open points:

1. Decoding width of the command number on the PicoGX side (risk of `0x10` wrapping onto `0x00`).
2. `Base` computation rule: max `RPHY` + 1 (this guide) or the number of ROMs in the group. The two coincide when the `RPHY` values are contiguous from 0.
3. `GNUM` limited to 0–255 by the one-byte parameter.
4. Final name and value of the machine-hint chunk.

---

## 9. References

- CRO format: `README.md` and `GuideCRO_ENG.md` (format author).
- PicoGX, communication protocol and block selector: `https://github.com/Neo2003/PicoGX` (`Programming.md`).
- Snapshots ("CPC type" field): `https://www.cpcwiki.eu/index.php/Snapshot`.
- ROMs and selection: `https://www.cpcwiki.eu/index.php/ROM`.
- ASIC / Arnold V specifications: `https://www.cpcwiki.eu/index.php/Arnold_V_Specs_Revised`.
- Partial decoding of the selection port (example): `https://oldwiki.cpcwiki.eu/index.php/SYMBiFACE_II:Rewriteable_roms`.
