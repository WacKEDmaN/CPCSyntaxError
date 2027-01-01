// CPCSyntaxError — µPD765A floppy controller.
//
// The commands as NEC's data sheet runs them, on the CPC's wiring (Kevin Thacker, "Floppy
// disc controller"):
//   - TC (terminal count) is not connected: a read or write never stops at the last sector
//     it was asked for, it tries the next one, finds it is past EOT and ends with ST0
//     abnormal termination and ST1 EN (End of Cylinder) -- every AMSDOS read ends that way;
//   - DS1 is not connected: two drives, unit 2 is drive 0 again and unit 3 drive 1;
//   - MFM is fixed at 1: a command asking for FM finds no address marks;
//   - the drives reach a few tracks past 39 (41 for many, 43 for one) -- a protection's
//     track 41 is real; an image's missing track there reads as unformatted;
//   - INT is not connected: the CPU polls the main status register (MSR).
// A read or write goes sector by sector from R: each ID on the track compared with C, H, R
// and N (all four); a deleted data mark (CM) ends a read after its sector unless SK skips
// it; a CRC error in the ID ends it (DE), one in the data too (DE, DD); R = EOT ends it with
// EN, or with MT goes on to the other side. A sector not found is ND, with WC when an ID there
// had another cylinder, or BC when that cylinder was &FF; a track with no IDs at all is MA.
//
// TIME. The disc turns at 300 rpm, 200 ms a turn, under a 250 kbit/s MFM head: a byte every
// 32 us, 6250 bytes from index to index. Each track's sectors are laid out on it as a
// standard IBM format puts them (GAP 4a, the index mark, GAP 1, then for each sector its
// sync, ID, GAP 2, sync, data and GAP 3 -- the track's own GAP 3), squeezed to fit if they
// would not. So:
//   - a read's bytes come as its sectors' data fields pass the head, one each 32 us, and the
//     MSR says so (RQM); a byte not taken within 31 us is an overrun (ST1 OR) and ends the
//     command with its sector -- a write's bytes are asked for the same way;
//   - a sector that is not there is ND only once the index hole has passed twice;
//   - READ ID answers when the next ID field has passed; FORMAT runs index to index;
//   - SPECIFY's times, doubled for the CPC's 4 MHz clock (the data sheet's are for 8 MHz):
//     SRT a step every (16 - SRT) x 2 ms, HLT x 4 ms to load the head, HUT x 32 ms of idle to
//     unload it; a SEEK steps a track at a time, the drive busy in the MSR meanwhile, and its
//     interrupt comes when the head arrives. How it does that (pollUnit, and what a data command
//     does to a seek that was not sensed) is read from the chip's microcode, taken from the die
//     by InfoSecDJ and decoded by dbalsom (github.com/dbalsom/uPD765);
//     The chip's own answers (CB, drive busy, the ID registers, READ TRACK's counter, MT, the
//     field lengths) are those of Kevin Thacker's "NEC765 Floppy Disc Controller Exerciser"
//     (2002, run on a CPC+): its expected values were read from the real chip;
//   - READY: the drive's, once the motor has turned the disc past the index twice (as MAME's
//     floppy.cpp has it) -- before that, and with the motor off, a command is NR. The chip
//     polls READY between commands and a change is an interrupt (ST0 &C0 + the unit).
#pragma once
#include "common.h"
#include "dsk.h"
#include "machine_sounds.h"   // the drive's motor, head steps and insert

namespace cpcse {


// THE DRIVES. The controller is one chip; what is on its cable differs (docs: the FDC notes' measures of
// ST3 and READY per drive). `readyHoldUs`: how long READY stays after the motor stops (the middle of the
// measured range). `minStepUs`: a step pulse that comes sooner than this after the last one is lost.
struct DriveType {
    const char* id;                      // in the settings and on the command line
    const char* label;
    const char* note;
    int lastTrack;                       // the head's stop, 0-based
    int heads;
    int minStepUs;
    int readyHoldUs;
    bool threeInch;                      // no disc in: write protect and two-side are on in ST3
};
enum DriveKind { DRIVE_AUTO, DRIVE_EME150, DRIVE_EME155, DRIVE_EME156, DRIVE_EXT3, DRIVE_PC35, DRIVE_40X2, DRIVE_NONE, DRIVE_KINDS };
extern const DriveType DRIVE_TYPES[DRIVE_KINDS];
int driveKindFromId(const std::string& id);  // -1: no such drive

struct FdcDrive {
    int head = 0;
    bool valid = false;
    std::shared_ptr<Track> track;
    std::shared_ptr<Disk> disk;
    int trackNum = 0;
    int driveIndex = 0;
};

class UPD765A {
public:
    // The furthest a drive's head steps (0-based): 3" drives reach 41, one 43 (see above).
    static constexpr int LAST_PHYSICAL_TRACK = 42;
    // ...that is a 3" drive. A disc with more tracks than a 3" drive can reach was made for an
    // 80-track drive (3.5", or a Gotek), and is in one: its stop is LAST_80_TRACK. (Clamping
    // every drive at 42 left Batman Forever's one-disc version, 80 tracks a side, seeking for
    // ever to track 43.) An empty drive is a 3" drive.
    static constexpr int LAST_80_TRACK = 82;
    int lastTrack(int drive) const;

    // What is on the cable. `d` is a drive (0 the one that is A with the A/B switch at rest, 1 the
    // other), not a unit: the switch crosses the drive select lines, so unit 0 is then drive 1.
    std::array<int, 2> driveKind{ DRIVE_AUTO, DRIVE_AUTO };
    std::array<int, 2> driveSide{ -1, -1 };   // the side switch: -1 the controller's signal, 0 or 1 that side
    bool swapDrives = false;                  // the A/B switch
    // A PC 3.5" drive holds READY on, and the line is one for both drives: A looks ready too, with no
    // disc and with the motor off. With this switch off its READY is as a CPC drive's.
    bool readySwitch = false;
    void configureDrives(const std::array<int, 2>& kind, const std::array<int, 2>& side, bool swap, bool readyOn);
    const DriveType& type(int d) const { return DRIVE_TYPES[(size_t)driveKind[(size_t)(d & 1)]]; }
    int driveOf(int unit) const { return (unit & 1) ^ (swapDrives ? 1 : 0); }   // DS1 is not connected
    bool readyForced() const { return readySwitch && (driveKind[0] == DRIVE_PC35 || driveKind[1] == DRIVE_PC35); }
    bool turning(int d) const;                // the index hole of its disc passes
    long long speedAt(int d) const;           // when its disc is (or was) at full speed
    bool driveReady(int d) const;             // the drive's own READY
    int sideIndex(int d, int head) const;     // the disc's side under `head`
    std::shared_ptr<Track> trackAt(int d, int head, int cylinder) const;
    bool stalled = false;                     // a command waits for an index hole that does not come

    // The last commands with their results, for the debugger. The same one again counts up.
    struct LogEntry { long long at = 0; int times = 0; uint8_t sent = 0, got = 0; std::array<uint8_t, 9> command{}; std::array<uint8_t, 7> result{}; };
    std::array<LogEntry, 32> log{};
    unsigned logCount = 0;                    // entries ever made; the newest is log[(logCount - 1) % 32]
    static constexpr long long REVOLUTION_US = 200000;     // 300 rpm
    static constexpr int BYTE_US = 32;                     // 250 kbit/s MFM
    // How long a byte can wait to be served. At 300 rpm the next one comes after 32 us, but a drive
    // that turns a little fast brings it after 31. (Not the 27 of the notes: E-Motion's loader takes
    // 30 at byte 56 of its 8K sectors, Defender of the Crown's 28.)
    static constexpr int SERVICE_US = 31;
    static constexpr int TRACK_BYTES = (int)(REVOLUTION_US / BYTE_US);   // 6250

    int phase = 0, command = 0;
    std::vector<int> params;
    std::deque<int> result;
    Bytes transfer;
    int transferIndex = 0;
    bool motor = false;
    // The sectors a read or write moves, found again by their place on a track that is kept
    // alive -- a write's last byte comes in many instructions later, by which time the disc
    // may have been ejected or swapped, or edited (the DSK editor shares it).
    // (c, h, r: the ID registers while it moves, for an overrun's result)
    struct TransferRef { std::shared_ptr<Track> track; size_t sector = 0, copy = 0, length = 0; long long start = 0; int c = 0, h = 0, r = 0; };
    std::vector<TransferRef> transferRefs;
    bool formatting = false;
    std::shared_ptr<Track> formatTrack;
    // How the command ends, decided when it starts: its status and the ID in its result.
    struct Outcome { int st0 = 0, st1 = 0, st2 = 0, c = 0, h = 0, r = 0, n = 0; };
    Outcome outcome;
    long long resultAt = -1;             // the result phase starts then (an execution without bytes)
    int scanCondition = 0;               // scans: 0x11 equal, 0x19 low or equal, 0x1d high or equal
    std::array<std::shared_ptr<Disk>, 4> drives{};
    std::array<int, 4> tracks{ 0, 0, 0, 0 };             // where each drive's head is
    // The ID registers, kept from command to command: a READ ID that finds none gives them back.
    // FOUR OF THEM HAVE A SECOND USE (the microcode's R00 to R03): they are the seek target of units
    // 0 to 3, or the steps a RECALIBRATE has left. seekTarget() and pollUnit() below.
    int regC = 0, regH = 0, regR = 0, regN = 0, regEot = 0;
    int sectorIndex = 0, activeDriveIndex = 0;
    // THE FOUR UNITS, as the chip keeps them (its R08 to R0F). The CPC does not connect US1, so units
    // 2 and 3 are drives 0 and 1 again: the same head, but a unit of their own to the chip.
    struct Unit {
        bool busy = false;               // the MSR's drive busy bit: a SEEK or RECALIBRATE, until its end is sensed
        bool pending = false;            // an interrupt for SENSE INTERRUPT STATUS: the end of it, or READY changed
        bool readySeen = false;          // READY as the chip last saw it
        bool recal = false;              // the movement is a RECALIBRATE that has not met track 0
        int count = 0;                   // polls towards the next step: it comes when this passes 15
        int pcn = 0;                     // PCN: where the chip believes the head is. It counts its own steps;
                                         // the drive's stop is not seen (a SEEK to 45 answers 45 at the stop)
    };
    std::array<Unit, 4> units{};
    bool interruptPending() const { for (const Unit& u : units) if (u.pending) return true; return false; }
    bool seeking() const { for (const Unit& u : units) if (u.busy && !u.pending) return true; return false; }
    std::function<void(std::shared_ptr<Disk>, int)> onDiskModified;

    // time (us since power on), the motor, the heads
    long long now = 0;
    long long motorSince = -1;           // when the disc last started to turn (-1: stopped)
    long long motorOffAt = -1;           // when the motor bit last went off (-1: not since reset)
    // The chip's one timer: a tick every 2.048 ms at 4 MHz. All its long times are counts of it. Between
    // commands a tick polls the four units (their steps, their READY); while the head-unload count
    // runs it only counts that down, and nothing steps. One that falls in a command is kept, once.
    static constexpr int TICK_US = 2048;
    int srt = 10, hut = 1, hlt = 1;      // SPECIFY's fields as sent
    long long nextTick = TICK_US;
    std::array<long long, 2> lastStepAt{ -(1LL << 40), -(1LL << 40) };
    bool tickKept = false;
    int unloadCount = 0;                 // HUT x 16 from the start of a data command's results
    bool headLoaded = false;
    int selectedUnit = 0;                // the unit select lines
    bool idResults = false;              // the results are the seven of a data command: ticks go on counting
    std::array<long long, 2> insertedAt{ -(1LL << 40), -(1LL << 40) };   // a disc turns from when it went in
    long long commandBusyUntil = -1;     // CB stays a moment after a SEEK's last byte (fdc.cpp)
    long long resultsReadAt = -(1LL << 40);   // when the last result byte was read (the MSR after it)
    bool nonDma = true;                  // SPECIFY's ND bit
    // Disc turbo (the host): the controller had a command or a seek running this recently.
    // A program reads a file sector after sector with short gaps; holdUs covers the gaps.
    long long lastBusyAt = -(1LL << 40);
    // Instant disc loading (the host): a drive is READY as soon as its motor runs, not after
    // two turns of the disc, and a SEEK is there at once (AMSDOS's own motor and seek waits
    // are cut short too: GX4000::amsdosTrap).
    bool quickSpinUp = false;
    bool busyWithin(long long holdUs) const { return (phase != 0 /* idle */ && !stalled) || seeking() || now - lastBusyAt < holdUs; }

    UPD765A() { reset(); }
    void reset();
    void powerOn();                       // reset, heads on track 0, the clock from 0 (an input movie starts here)
    struct SnapshotState { bool motor = false; std::array<int, 4> tracks{ 0, 0, 0, 0 }; };
    void restoreSnapshotState(const SnapshotState& state);
    std::shared_ptr<Disk> disk() { return drives[0]; }
    void setDisk(std::shared_ptr<Disk> val) { drives[0] = val; }
    int track() { return tracks[0]; }
    void setTrack(int val) { tracks[0] = val; }
    void advanceCycles(int cycles);      // microseconds
    std::shared_ptr<Disk> mount(const Bytes& input, int unit = 0);
    // A disc already in memory (the DSK editor's): the drive and the editor share it.
    void insert(std::shared_ptr<Disk> disk, int unit = 0);
    void eject(int unit = 0);
    void setMotor(int value);
    bool ready(int unit) const;          // the READY line with this unit selected
    int status();
    int read(int port);
    void write(int port, int value);
    FdcDrive drive(int unit = 0);
    void execute();
    void writeTransfer(int value);
    void finishTransfer();

    // Where a track's fields pass the head, in bytes from the index (see above).
    struct Place { int id = 0, data = 0, end = 0; };
    static std::vector<Place> layout(const Track& track);

private:
    int paramOr(int i, int def) const { return i >= 0 && i < (int)params.size() ? params[i] : def; }
    void resultId(const Outcome& o);
    void resultLater(const Outcome& o, long long at);
    void sectorCommand(int opcode);
    void readTrack();
    // One sector field the command moves, and the bytes it moves of it.
    struct Field { std::shared_ptr<Track> track; size_t sector = 0; long long start = 0; int c = 0, h = 0, r = 0; };
    void startTransfer(const std::vector<Field>& fields, bool toFdc);
    int& seekTarget(int unit) { return unit == 0 ? regC : unit == 1 ? regH : unit == 2 ? regN : regEot; }
    void startSeek(int unit, bool recal, int target);
    void pollUnit(int unit);
    void idleTick();
    void selectUnit(int unit);
    void beginDataCommand(int opcode);
    std::shared_ptr<Track> sideOf(int driveIndex, int head) const;
    bool noIndex(int d);
    bool tooSlowYet(int d, Outcome& o, long long& t);
    void dataCommand(int opcode);
    void logCommand();
    void logResult();
    void finishScan();
    long long byteDue(int index) const;  // when transfer byte `index` is (or is wanted) at the head
    long long nextPass(int bytesFromIndex, long long from) const;   // the next time that place passes
    long long nextId(const Place& place, long long from) const;     // when the next whole ID field has passed
    long long nextIndex(long long from) const { return nextPass(0, from); }
    long long headReadyAt();             // the head loaded: now, or after HLT
    void lateByte();
    void overrun();
};

} // namespace cpcse
