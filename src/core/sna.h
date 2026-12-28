// CPCSyntaxError — CPC SNA snapshot codec.
// Reads/writes V1-V3, RASM supersnapshot ROMs and REMU debug metadata.
#pragma once
#include "common.h"
#include "debug_symbols.h"

namespace cpcse {

class GX4000;

struct Snapshot {
    Bytes header;
    Bytes ram;
    Bytes plus;
    bool hasPlus = false;
    Bytes picoState;          // PGXS extension: ordinary PicoGX cartridge session
    Bytes croState;           // CRGS extension: group bus state of the mounted CRO
    Bytes dandanator;         // DAND extension: the Dandanator's registers (empty: none)
    int xprBlock = -1;        // XPRB extension: the 512 KB block of an XPR of more than 512 KB (-1: none)
    DebugMetadata debugMetadata;
    int version = 0;
    int cpcType = 0;
};

Snapshot parseSna(const Bytes& input);
Bytes m4SnapshotRam(const Bytes& input);
Bytes createSna(GX4000* emulator, bool compressed = false);
void applySna(GX4000* emulator, const Snapshot& snapshot);

} // namespace cpcse
