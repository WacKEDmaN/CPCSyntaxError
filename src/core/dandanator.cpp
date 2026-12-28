// CPCSyntaxError — the CPC Dandanator! Mini (dandanator.h has the sources).
#include "dandanator.h"
#include "debug_report.h"

namespace cpcse {

bool Dandanator::setImage(const Bytes& image) {
    if (image.empty() || image.size() > IMAGE_SIZE) return false;
    flash = std::make_shared<Bytes>(image);
    flash->resize(IMAGE_SIZE, 0xff);
    fingerprint = UINT64_C(14695981039346656037);        // FNV-1a
    for (uint8_t b : *flash) fingerprint = (fingerprint ^ b) * UINT64_C(1099511628211);
    followSlot = 0;
    unlock = 0; mode = Flash::Read; busyUntil = 0; toggle = false;
    reset();
    return true;
}

void Dandanator::reset(int held) {
    slot = { (uint8_t)(held & Left ? 31 : 0), 0 };
    off = { (held & Middle) != 0, true };
    high = { false, false };
    followRomEn = commandsOff = serialIn = flashWrites = waitRet = false;
    serialOut = true;
    delayed = 0;
    prefixes = 0; armed = false; opcode = 0; inM1 = false;
    // (the flash has no reset pin: an erase that runs goes on)
}

void Dandanator::m1End(int value) {
    inM1 = false;
    opcode = (uint8_t)value;
    if (opcode == 0xfd) { if (prefixes < 3) prefixes++; armed = false; }
    else { armed = prefixes > 2; prefixes = 0; }
    if (opcode == 0xc9 && waitRet) {                     // the delayed action
        waitRet = false;
        off = { (delayed & 1) != 0, (delayed & 2) != 0 };
        high = { (delayed & 4) != 0, (delayed & 8) != 0 };
        followRomEn = (delayed & 0x10) != 0;
        commandsOff = (delayed & 0x20) != 0;
        if (followRomEn) slot[0] = (uint8_t)(28 | followSlot);
    }
}

void Dandanator::busWrite(int address, int value) {
    // The flash sees the write on the mapping of the moment, before the command changes it.
    // (/ROMEN is only active on a read, so FollowRomEn keeps writes at &0000 and &C000 out.)
    if (flashWrites) if (const int z = zoneAt(address, false); z >= 0) flashWrite(flashAddress(z, address), value & 0xff);
    if (!armed || commandsOff) return;
    waitRet = false;                                     // any command ends a delayed action that waits
    switch (opcode) {
        case 0x77:
            if (!(value & 0x80)) {
                serialIn = (value & 1) != 0;
                flashWrites = (value & 2) != 0;
                serialOut = (value & 4) != 0;
                followSlot = (uint8_t)(value >> 3 & 3);
            } else if (value & 0x40) {
                waitRet = true;
                delayed = (uint8_t)(value & 0x3f);
            } else {
                off = { (value & 1) != 0, (value & 2) != 0 };
                high = { (value & 4) != 0, (value & 8) != 0 };
                commandsOff = (value & 0x20) != 0;
            }
            break;
        case 0x70: off[0] = (value & 0x20) != 0; slot[0] = (uint8_t)(value & 31); break;
        case 0x71: off[1] = (value & 0x20) != 0; slot[1] = (uint8_t)(value & 31); break;
        default: break;
    }
}

int Dandanator::cpuRead(int address, bool romEnabled) {
    if (serialIn && opcode == 0x7e && !inM1) return 1;   // the idle line in bit 0, the other bits 0
    const int z = zoneAt(address, romEnabled);
    return z < 0 ? -1 : flashRead(flashAddress(z, address));
}

// ---------------------------------------------------------------- the SST39SF040
Bytes& Dandanator::writable() {
    if (flash.use_count() > 1) flash = std::make_shared<Bytes>(*flash);
    return *flash;
}

void Dandanator::settle() {
    if ((mode == Flash::ProgramBusy || mode == Flash::EraseBusy) && now() >= busyUntil) mode = Flash::Read;
}

void Dandanator::flashWrite(size_t at, int value) {
    settle();
    if (mode == Flash::ProgramBusy || mode == Flash::EraseBusy) return;   // commands are ignored while it is busy
    const int command = (int)(at & 0x7fff);
    const auto busy = [&](Flash what, long long cycles, uint8_t data) { mode = what; busyUntil = now() + cycles; busyData = data; toggle = false; unlock = 0; };
    if (mode == Flash::Program) {
        uint8_t& cell = writable()[at];
        cell = (uint8_t)(cell & value);
        busy(Flash::ProgramBusy, 14 * 4, (uint8_t)value);
        return;
    }
    if (unlock == 0 && command == 0x5555 && value == 0xaa) { unlock = 1; return; }
    if (unlock == 1 && command == 0x2aaa && value == 0x55) { unlock = 2; return; }
    if (unlock == 2) {
        unlock = 0;
        if (mode == Flash::Erase) {
            if (value == 0x30) {
                Bytes& f = writable();
                const size_t sector = at & ~(size_t)0xfff;
                std::fill(f.begin() + (std::ptrdiff_t)sector, f.begin() + (std::ptrdiff_t)(sector + 0x1000), (uint8_t)0xff);
                busy(Flash::EraseBusy, 18 * 4000, 0xff);
                return;
            }
            if (value == 0x10 && command == 0x5555) {
                Bytes& f = writable();
                std::fill(f.begin(), f.end(), (uint8_t)0xff);
                busy(Flash::EraseBusy, 70 * 4000, 0xff);
                return;
            }
        } else if (command == 0x5555) {
            if (value == 0xa0) { mode = Flash::Program; return; }
            if (value == 0x80) { mode = Flash::Erase; return; }
            if (value == 0x90) { mode = Flash::Id; return; }
        }
        mode = Flash::Read;                              // &F0, or a command it does not know
        return;
    }
    unlock = 0;
    if (mode != Flash::Id || value == 0xf0) mode = Flash::Read;
}

int Dandanator::flashRead(size_t at) {
    settle();
    if (mode == Flash::ProgramBusy || mode == Flash::EraseBusy) {
        toggle = !toggle;                                // DQ6; DQ7 is the opposite of the data
        return ((busyData ^ 0x80) & 0x80) | (toggle ? 0x40 : 0);
    }
    if (mode == Flash::Id) return (at & 1) ? 0xb7 : 0xbf;
    return (*flash)[at];
}

// ---------------------------------------------------------------- snapshots
// Version 1, the zones' slots, a byte of zone flags, a byte of the other flags, followSlot,
// delayed, 2 bytes spare, the image's fingerprint (8 bytes, low first).
Bytes Dandanator::saveState() const {
    Bytes s(16, 0);
    s[0] = 1; s[1] = slot[0]; s[2] = slot[1];
    s[3] = (uint8_t)((off[0] ? 1 : 0) | (off[1] ? 2 : 0) | (high[0] ? 4 : 0) | (high[1] ? 8 : 0));
    s[4] = (uint8_t)((followRomEn ? 1 : 0) | (commandsOff ? 2 : 0) | (serialIn ? 4 : 0) | (flashWrites ? 8 : 0) | (serialOut ? 16 : 0) | (waitRet ? 32 : 0));
    s[5] = followSlot; s[6] = delayed;
    for (int i = 0; i < 8; i++) s[(size_t)(8 + i)] = (uint8_t)(fingerprint >> (8 * i));
    return s;
}
bool Dandanator::validState(const Bytes& s) {
    return s.size() >= 16 && s[0] == 1 && s[1] < 32 && s[2] < 32 && s[3] < 16 && s[4] < 64 && s[5] < 4 && s[6] < 64;
}
uint64_t Dandanator::stateFingerprint(const Bytes& s) {
    uint64_t f = 0;
    for (int i = 0; i < 8; i++) f |= (uint64_t)s[(size_t)(8 + i)] << (8 * i);
    return f;
}
bool Dandanator::stateActive(const Bytes& s) { return (s[3] & 3) != 3 || (s[4] & 32) != 0; }
void Dandanator::restoreState(const Bytes& s) {
    reset();
    slot = { s[1], s[2] };
    off = { (s[3] & 1) != 0, (s[3] & 2) != 0 };
    high = { (s[3] & 4) != 0, (s[3] & 8) != 0 };
    followRomEn = (s[4] & 1) != 0; commandsOff = (s[4] & 2) != 0; serialIn = (s[4] & 4) != 0;
    flashWrites = (s[4] & 8) != 0; serialOut = (s[4] & 16) != 0; waitRet = (s[4] & 32) != 0;
    followSlot = s[5]; delayed = s[6];
}
void Dandanator::standDown() { reset(Middle); }

void Dandanator::debugReport(DebugReport& r) {
    r.group("Zones");
    for (int z = 0; z < 2; z++)
        r.row(z ? "zone 1" : "zone 0", "slot %d at &%04X%s", slot[(size_t)z], (z ? 0x4000 : 0) + (high[(size_t)z] ? 0x8000 : 0), off[(size_t)z] ? " (off)" : "");
    r.flag("only where the CPC reads a ROM (FollowRomEn)", followRomEn);
    r.flag("commands off until a reset", commandsOff);
    r.flag("waits for a RET", waitRet);
    r.group("Flash (SST39SF040)");
    r.flag("writes on", flashWrites);
    r.flag("busy", (mode == Flash::ProgramBusy || mode == Flash::EraseBusy) && now() < busyUntil);
    r.group("USB serial (not connected)");
    r.flag("input on (after LD A,(HL))", serialIn);
    r.flag("output line", serialOut);
    if (flash) r.rom("Flash", flash->data(), flash->size(), 0x0000);
}

} // namespace cpcse
