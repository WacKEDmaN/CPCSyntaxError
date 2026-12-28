// CPCSyntaxError — the CPC Dandanator! Mini (Daniel Leon, "Dandare"): a 512 KB flash cartridge
// for the expansion port.
//
// Sources: CPCDandanator.vhd (the design of its CPLD, revision 1.5) and "CPC Dandanator mini -
// Development & Emulation documentation" v1.0, both public domain, from dandare.es. Where the
// two differ, the VHDL is followed: it is what the chip does.
//   - 32 slots of 16K. Two "zones" each show a slot: zone 0 at &0000 or &8000, zone 1 at &4000
//     or &C000. A read there comes from the flash (ROMDIS and RAMDIS), whatever the Gate Array
//     maps; a write always goes to the CPC's RAM.
//   - It has no I/O ports. It watches the opcodes the Z80 fetches (M1). Three or more &FD in a
//     row and then another opcode arm it; the byte that instruction WRITES TO MEMORY is the data:
//       LD (IY+n),B  zone 0: bits 0-4 the slot, bit 5 = 1 the zone is off
//       LD (IY+n),C  zone 1: the same
//       LD (IY+n),A  bit 7 = 0: bit 0 serial input on, bit 1 flash writes on, bit 2 the serial
//                    output line, bits 3-4 the slot (28-31) FollowRomEn gives zone 0
//                    bit 7 = 1: bits 0-1 zone 0/1 off, bits 2-3 zone 0/1 at &8000/&C000, bit 5 no
//                    more commands until a reset; with bit 6 = 1 all that waits for the next
//                    opcode &C9 (RET), and bit 4 is FollowRomEn
//   - FollowRomEn: at &0000 and &C000 a zone shows only where the CPC reads a ROM.
//   - Serial input on: after an opcode &7E, memory reads give the line in bit 0. Nothing is
//     connected to the USB port here, so the line is idle (1).
//   - The left button held during a reset starts slot 31, the middle one the CPC's own firmware.
//
// The flash is an SST39SF040 (its data sheet): the commands at &5555 / &2AAA on A0-A14, byte
// program (20 us at most, 14 typical), 4K sector erase (18 ms typical) and chip erase (70 ms
// typical), the ID (&BF, &B7), and DQ7 / DQ6 while it is busy. A program only clears bits.
#pragma once
#include "common.h"
#include "z80.h"
#include <memory>

namespace cpcse {

class Dandanator : public M1Watcher {
public:
    static constexpr size_t IMAGE_SIZE = 512 * 1024;
    enum Button { None = 0, Left = 1, Middle = 2 };

    bool enabled = false;
    // Shared with the timeline's snapshots and the host's saved copy; a write makes its own
    // copy first, so another pointer than the host's means "changed since it was saved".
    std::shared_ptr<Bytes> flash;
    uint64_t fingerprint = 0;             // of the image as it was put in
    const long long* clock = nullptr;     // the machine's 4 MHz count (the flash's busy times)

    bool setImage(const Bytes& image);    // up to 512K, the rest blank (&FF); then a power-on
    void reset(int buttonsHeld = None);

    // the CPLD's registers
    std::array<uint8_t, 2> slot{};        // ZoneSlotN
    std::array<bool, 2> off{};            // ZoneSlotCE (1: off)
    std::array<bool, 2> high{};           // ZoneAlloc (A15)
    bool followRomEn = false, commandsOff = false, serialIn = false, flashWrites = false, serialOut = true;
    uint8_t followSlot = 0;               // FRZone; a reset does not change it
    bool waitRet = false;                 // the delayed action, and what it will do
    uint8_t delayed = 0;                  // (the configuration byte's bits 0-5)

    // the bus
    void m1Begin() override { inM1 = true; }
    void m1End(int opcode) override;
    void busWrite(int address, int value);
    // The zone at an address (0 or 1), -1: none. romEnabled: the CPC reads a ROM there now.
    int zoneAt(int address, bool romEnabled) const {
        const bool a15 = (address & 0x8000) != 0, a14 = (address & 0x4000) != 0;
        if (followRomEn && !romEnabled && a14 == a15) return -1;
        const int z = a14 ? 1 : 0;
        return a15 == high[(size_t)z] && !off[(size_t)z] ? z : -1;
    }
    // What the Z80 reads, or -1 when the CPC answers. Not for views: a busy flash toggles.
    int cpuRead(int address, bool romEnabled);
    int peek(int address, bool romEnabled) const {
        const int z = zoneAt(address, romEnabled);
        return z < 0 ? -1 : (*flash)[flashAddress(z, address)];
    }
    // The SNA chunk "DAND".
    Bytes saveState() const;
    static bool validState(const Bytes& state);
    static uint64_t stateFingerprint(const Bytes& state);
    static bool stateActive(const Bytes& state);   // a zone is on: the image is needed
    void restoreState(const Bytes& state);
    void standDown();                     // both zones off (a snapshot made without the cartridge)

    void debugReport(struct DebugReport& r);

private:
    bool inM1 = false;
    int prefixes = 0;                     // FDCnt
    bool armed = false;                   // CmdTrigger
    uint8_t opcode = 0;                   // OpFetchD
    size_t flashAddress(int zone, int address) const { return (size_t)slot[(size_t)zone] << 14 | (size_t)(address & 0x3fff); }

    // the flash chip
    enum class Flash : uint8_t { Read, Id, Program, Erase, EraseBusy, ProgramBusy };
    int unlock = 0;                       // how far the &AA, &55 sequence is
    Flash mode = Flash::Read;
    long long busyUntil = 0;
    uint8_t busyData = 0;
    bool toggle = false;
    long long now() const { return clock ? *clock : 0; }
    void settle();
    void flashWrite(size_t at, int value);
    int flashRead(size_t at);
    Bytes& writable();
};

} // namespace cpcse
