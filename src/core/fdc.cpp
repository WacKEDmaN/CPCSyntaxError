// CPCSyntaxError — µPD765A floppy controller. See fdc.h.
#include "fdc.h"
#include "mfm.h"
#include "hfe.h"
#include <algorithm>

namespace cpcse {

static bool traceFdc() { static const bool on = std::getenv("CPCSE_TRACE_FDC") != nullptr; return on; }

// The last tracks: 3" drives reach 41 and more (LAST_PHYSICAL_TRACK), 80-track ones 82. READY after the
// motor stops: EME-150 A 80 to 310 ms, EME-155 270 to 510 ms, EME-156 and 157 none. 12 ms a step is what
// the two older ones need.
const DriveType DRIVE_TYPES[DRIVE_KINDS] = {
    { "auto",   "Fits the disc", "A 3\" drive, or an 80-track one when the disc has more than 43 tracks. No limit to the step speed.", UPD765A::LAST_PHYSICAL_TRACK, 2, 0, 0, true },
    { "eme150", "EME-150 A (early 3\")", "The early CPC drive. One head. 12 ms a step at the fastest. Ready stays on about 0.2 s after the motor stops.", UPD765A::LAST_PHYSICAL_TRACK, 1, 12000, 195000, true },
    { "eme155", "EME-155 (3\")", "One head. 12 ms a step at the fastest. Ready stays on about 0.4 s after the motor stops.", UPD765A::LAST_PHYSICAL_TRACK, 1, 12000, 390000, true },
    { "eme156", "EME-156/157 (late 3\")", "The late CPC and Plus drive. One head. Fast steps. Ready goes off with the motor.", UPD765A::LAST_PHYSICAL_TRACK, 1, 0, 0, true },
    { "ext3",   "FD-1 (external 3\")", "One head. 12 ms a step at the fastest. Ready goes off with the motor.", UPD765A::LAST_PHYSICAL_TRACK, 1, 12000, 0, true },
    { "pc35",   "3.5\" PC, 80 tracks", "Two heads, 80 tracks. It can hold Ready on for both drives (the switch below).", UPD765A::LAST_80_TRACK, 2, 0, 0, false },
    { "40x2",   "5.25\" or 3.5\", 40 tracks", "Two heads, 40 tracks.", UPD765A::LAST_PHYSICAL_TRACK, 2, 0, 0, false },
    { "none",   "No drive", "Nothing is on the cable here.", 0, 1, 0, 0, false },
};
int driveKindFromId(const std::string& id) {
    for (int k = 0; k < DRIVE_KINDS; k++) if (id == DRIVE_TYPES[k].id) return k;
    return -1;
}

enum { IDLE = 0, COMMAND = 1, READ = 2, WRITE = 3, RESULT = 4, WAITING = 5 };
// The parameter bytes after each command byte (& 0x1f), as the data sheet's command table.
static int paramCount(int opcode) {
    switch (opcode) {
        case 0x02: return 8; case 0x03: return 2; case 0x04: return 1; case 0x05: return 8;
        case 0x06: return 8; case 0x07: return 1; case 0x08: return 0; case 0x09: return 8;
        case 0x0a: return 1; case 0x0c: return 8; case 0x0d: return 5; case 0x0f: return 2;
        case 0x11: case 0x19: case 0x1d: return 8;                  // the three scans
        default: return 0;
    }
}

// Whether the chip knows a command byte: its code, and no bit set outside the command's pattern.
// (SK is let through on the writes: the exerciser's test_write_sk, a real chip, writes with it.
// The scans, reads and writes have MT, MF and SK; READ ID and FORMAT only MF; the others none.)
static bool validCommand(int byte) {
    switch (byte & 0x1f) {
        case 0x02: case 0x05: case 0x06: case 0x09: case 0x0c: case 0x11: case 0x19: case 0x1d: return true;
        case 0x0a: case 0x0d: return !(byte & 0xa0);
        case 0x03: case 0x04: case 0x07: case 0x08: case 0x0f: return !(byte & 0xe0);
        default: return false;
    }
}

// Status bits (the data sheet's ST0-ST2).
enum {
    ST0_AT = 0x40, ST0_IC = 0x80, ST0_SE = 0x20, ST0_NR = 0x08,
    ST1_EN = 0x80, ST1_DE = 0x20, ST1_OR = 0x10, ST1_ND = 0x04, ST1_NW = 0x02, ST1_MA = 0x01,
    ST2_CM = 0x40, ST2_DD = 0x20, ST2_WC = 0x10, ST2_SH = 0x08, ST2_SN = 0x04, ST2_BC = 0x02, ST2_MD = 0x01,
};

// A sector whose ID field had a CRC error (an extended DSK records it as ST1 DE without
// ST2 DD): the FDC cannot take that ID as a match.
static bool idCrcBad(const Sector& s) { return (s.st1 & ST1_DE) && !(s.st2 & ST2_DD); }

// The IBM layout (fdc.h): GAP 4a (80) + sync (12) + index mark (4) + GAP 1 (50), then per
// sector sync (12) + ID mark (4) + C H R N (4) + CRC (2) + GAP 2 (22) + sync (12) + data mark
// (4) + the data + CRC (2) + GAP 3.
// The bytes the chip moves for a sector size code N, all 8 bits of it: &50 for 0 (whatever DTL
// says), 128 << N up to 7, &8000 above (the exerciser's read_track5, format2, read_track6).
static size_t sizeOfN(int n) { n &= 0xff; return n == 0 ? 0x50 : n >= 8 ? 0x8000 : (size_t)128 << n; }

// ...and FORMAT writes a whole 128 for 0.
static size_t formatSize(int n) { return (n & 0xff) == 0 ? 128 : sizeOfN(n); }

static int fieldBytes(const Sector& s) { return s.data.empty() ? 0 : (int)s.data[0].size(); }   // (0: an ID with no data after it)
std::vector<UPD765A::Place> UPD765A::layout(const Track& track) {
    std::vector<Place> out;
    // an HFE or IPF track: where its bitstream has them, a turn of the disc being its length
    bool known = track.lengthBytes > 0 && !track.sectors.empty();
    for (const Sector& s : track.sectors) known = known && s.idPos >= 0;
    if (known) {
        for (const Sector& s : track.sectors) {
            Place p;
            p.id = (int)((long long)s.idPos * TRACK_BYTES / track.lengthBytes);
            p.data = s.dataPos >= 0 ? (int)((long long)s.dataPos * TRACK_BYTES / track.lengthBytes) : p.id + 22 + 12 + 4;
            if (p.data < p.id) p.data += TRACK_BYTES;           // a data field past the index
            p.end = p.data + fieldBytes(s) + 2;
            out.push_back(p);
        }
        return out;
    }
    const int gap3 = track.gap3 > 0 ? track.gap3 : 0x4e;
    // Up to the first sync: GAP 4a, the index mark, GAP 1. A track that would not fit after it was
    // not written with it (FatMag 2: ten sectors with a GAP 3 of 60, no index mark): as much of it
    // goes as must, then as much of GAP 3; the fields themselves cannot be shorter.
    int lead = 80 + 12 + 4 + 50, gap = gap3, fields = 0;
    const int count = (int)track.sectors.size();
    for (const Sector& s : track.sectors) fields += 22 + 22 + 12 + 4 + fieldBytes(s) + 2;
    if (count > 0 && lead + fields + count * gap3 > TRACK_BYTES && fields <= TRACK_BYTES) {
        lead = std::max(0, TRACK_BYTES - fields - count * gap3);
        gap = std::min(gap3, (TRACK_BYTES - fields - lead) / count);
    }
    int pos = lead;
    for (const Sector& s : track.sectors) {
        Place p;
        p.id = pos + 22;                                 // the ID field read, CRC and all
        p.data = pos + 22 + 22 + 12 + 4;                 // the first data byte
        p.end = p.data + fieldBytes(s) + 2;
        out.push_back(p);
        pos = p.end + gap;
    }
    if (pos > TRACK_BYTES) {                             // more than a turn: squeezed to fit
        for (Place& p : out) {
            p.id = (int)((long long)p.id * TRACK_BYTES / pos);
            p.data = (int)((long long)p.data * TRACK_BYTES / pos);
            p.end = (int)((long long)p.end * TRACK_BYTES / pos);
        }
    }
    return out;
}
// The track as bytes, index to index, each field at its place: what a read longer than the
// field it began in gives (the CRC, GAP 3, the next sector's sync, ID and data).
static Bytes trackStream(const Track& track, const std::vector<UPD765A::Place>& places) {
    Bytes out((size_t)UPD765A::TRACK_BYTES, 0x4e);
    auto put = [&](int at, int v) { out[(size_t)(((at % UPD765A::TRACK_BYTES) + UPD765A::TRACK_BYTES) % UPD765A::TRACK_BYTES)] = (uint8_t)v; };
    const uint8_t a1[3] = { 0xa1, 0xa1, 0xa1 };
    for (size_t i = 0; i < track.sectors.size(); i++) {
        const Sector& s = track.sectors[i];
        const uint8_t id[5] = { 0xfe, (uint8_t)s.c, (uint8_t)s.h, (uint8_t)s.r, (uint8_t)s.n };
        const uint16_t idCrc = mfmCrc(id, 5, mfmCrc(a1, 3)) ^ (idCrcBad(s) ? 0xffff : 0);
        int p = places[i].id - 22;                           // the ID field's end: sync, marks, FE, ID, CRC
        for (int k = 0; k < 12; k++) put(p++, 0);
        for (int k = 0; k < 3; k++) put(p++, 0xa1);
        for (int k = 0; k < 5; k++) put(p++, id[k]);
        put(p++, idCrc >> 8); put(p++, idCrc & 0xff);
        if (((s.st1 & ST1_MA) && (s.st2 & ST2_MD)) || s.data.empty() || s.data[0].empty()) continue;
        p = places[i].data - 16;
        for (int k = 0; k < 12; k++) put(p++, 0);
        for (int k = 0; k < 3; k++) put(p++, 0xa1);
        const uint8_t mark = (s.st2 & ST2_CM) ? 0xf8 : 0xfb;
        put(p++, mark);
        const Bytes& data = s.data[0];
        // a field longer than what is left of the turn does not write over its own start
        const size_t n = std::min<size_t>(data.size(), (size_t)UPD765A::TRACK_BYTES - 60);
        for (size_t k = 0; k < n; k++) put(p++, data[k]);
        const uint16_t crc = mfmCrc(data.data(), data.size(), mfmCrc(&mark, 1, mfmCrc(a1, 3))) ^ ((s.st2 & ST2_DD) ? 0xffff : 0);
        if (data.size() <= sizeOfN(s.n) && n == data.size()) { put(p++, crc >> 8); put(p++, crc & 0xff); }   // (a longer image field holds it)
    }
    return out;
}

// Whether a read of `length` bytes from this data field ends in a CRC error: the image says so,
// or the field is another length than the read (the CRC is then looked for in the wrong place).
static bool dataCrcBad(const Sector& s, size_t length) {
    if (s.st2 & ST2_DD) return true;
    const size_t own = s.data.empty() ? 0 : s.data[0].size();
    if (own == length || (length == 0x50 && s.n == 0 && own == 128)) return false;   // (an image keeps N 0 as 128)
    if (own < length + 2) return true;
    // the image holds more than the field: its CRC comes first if that is the gap
    const uint8_t a1[3] = { 0xa1, 0xa1, 0xa1 }, mark = (s.st2 & ST2_CM) ? 0xf8 : 0xfb;
    const uint16_t crc = mfmCrc(s.data[0].data(), length, mfmCrc(&mark, 1, mfmCrc(a1, 3)));
    return s.data[0][length] != crc >> 8 || s.data[0][length + 1] != (crc & 0xff);
}

long long UPD765A::nextPass(int bytesFromIndex, long long from) const {
    const long long offset = (long long)bytesFromIndex * BYTE_US % REVOLUTION_US;
    long long t = from - from % REVOLUTION_US + offset;
    if (t < from) t += REVOLUTION_US;
    return t;
}
// When the next whole ID field has passed: its three A1s, mark, C H R N and CRC all after `from`.
// After a data field the chip does not look for one until GPL bytes past the CRC (the data sheet:
// the VCO sync stays low for them). FatMag reads three overlapping 2K sectors a track with it:
// GPL 16 makes READ TRACK miss the first ID of its second turn, so they come 1, 3, 2.
long long UPD765A::nextId(const Place& place, long long from) const {
    const int before = 10;
    return nextPass(place.id - before + TRACK_BYTES, from) + (long long)before * BYTE_US;
}
// The head is loaded: at once if it still is, or after HLT x 2 ticks, the first already on its way
// (microcode 113 to 11A).
long long UPD765A::headReadyAt() {
    if (headLoaded) return now;
    headLoaded = true;
    const long long first = tickKept ? now : nextTick;
    tickKept = false;
    return first + (long long)((hlt ? hlt * 2 : 256) - 1) * TICK_US;
}

void UPD765A::reset() {
    std::array<std::shared_ptr<Disk>, 4> mountedDrives = drives;
    phase = IDLE; command = 0; params.clear(); result.clear();
    transfer.clear(); transferIndex = 0; motor = false; motorSince = -1; motorOffAt = -1;
    machineSounds.motor(false);
    transferRefs.clear(); formatting = false; formatTrack.reset();
    outcome = Outcome{}; scanCondition = 0; resultAt = -1;
    drives = mountedDrives;
    // the heads stay where they are: a reset does not move them
    sectorIndex = 0; activeDriveIndex = 0;
    srt = 10; hut = 1; hlt = 1;
    nextTick = now + TICK_US; tickKept = false; unloadCount = 0; headLoaded = false; selectedUnit = 0; idResults = false;
    units = {};
    for (int u = 0; u < 4; u++) units[(size_t)u].pcn = tracks[(size_t)driveOf(u)];
    stalled = false;
    commandBusyUntil = -1; resultsReadAt = -(1LL << 40); nonDma = true;
    regC = regH = regR = regN = regEot = 0;
}
// As at power-on, the same every time (an input movie starts here): reset, the heads on
// track 0, the clock from 0 -- so the discs' turn, and every sector's time, is the same --
// and each disc turning since long before.
void UPD765A::powerOn() {
    reset();
    now = 0;
    tracks = {}; units = {};
    nextTick = TICK_US;
    insertedAt = { -(1LL << 40), -(1LL << 40) };
    lastStepAt = insertedAt;
    lastBusyAt = -(1LL << 40);
    resultAt = -1;
    log = {}; logCount = 0;
}
void UPD765A::restoreSnapshotState(const SnapshotState& state) {
    auto savedOnDiskModified = onDiskModified;
    reset();
    onDiskModified = savedOnDiskModified;
    for (int u = 0; u < 2; u++) tracks[(size_t)driveOf(u)] = std::clamp(state.tracks[(size_t)u], 0, lastTrack(driveOf(u)));
    for (int u = 0; u < 4; u++) units[(size_t)u].pcn = tracks[(size_t)driveOf(u)];
    now = std::max(now, 2 * REVOLUTION_US);              // room for "already turning" at power-on
    nextTick = now + TICK_US;
    setMotor(state.motor ? 1 : 0);
    if (state.motor) { motorSince = now - 2 * REVOLUTION_US; insertedAt = { motorSince, motorSince }; }   // already turning
    for (int u = 0; u < 4; u++) units[(size_t)u].readySeen = ready(u);
}
std::shared_ptr<Disk> UPD765A::mount(const Bytes& input, int unit) {
    std::shared_ptr<Disk> disk0 = parseDiskImage(input);
    insert(disk0, unit);
    return disk0;
}
void UPD765A::insert(std::shared_ptr<Disk> disk0, int unit) {
    int driveIndex = unit & 1;
    drives[driveIndex] = std::move(disk0);
    sectorIndex = 0;
    activeDriveIndex = driveIndex;
    insertedAt[(size_t)driveIndex] = now;                    // a new disc: READY once it has turned
    machineSounds.insert();
}
void UPD765A::eject(int unit) {
    int driveIndex = unit & 1;
    if (drives[driveIndex]) machineSounds.eject();
    drives[driveIndex] = nullptr;
}
void UPD765A::setMotor(int value) {
    bool nextMotor = !!(value & 1);
    if (traceFdc() && nextMotor != motor) std::fprintf(stderr, "FDC  %9lld motor %s\n", now, nextMotor ? "on" : "off");
    if (nextMotor != motor) machineSounds.motor(nextMotor);
    // A disc does not stop the moment the motor bit goes off: it keeps turning for a while.
    // READY drops with the motor (MAME and CPCEC agree), but a motor switched back on within
    // a revolution finds the disc still at speed, and READY comes back without two new turns.
    // phX switches the motor off and on again 4.9 ms apart and recalibrates 29 ms later:
    // asking two new revolutions of it ended that recalibrate Not Ready (ST0 &68) and the
    // loader waited for ever.
    const long long coast = std::max({ REVOLUTION_US, (long long)type(0).readyHoldUs, (long long)type(1).readyHoldUs });
    if (nextMotor && !motor && !(motorSince >= 0 && motorOffAt >= 0 && now - motorOffAt < coast))
        motorSince = now;
    if (!nextMotor && motor) motorOffAt = now;
    motor = nextMotor;
}
int UPD765A::lastTrack(int drive) const {
    if (driveKind[(size_t)(drive & 1)] != DRIVE_AUTO) return type(drive).lastTrack;
    const std::shared_ptr<Disk>& disk = drives[(size_t)(drive & 1)];
    return disk && (int)disk->trackData.size() > LAST_PHYSICAL_TRACK + 1 ? LAST_80_TRACK : LAST_PHYSICAL_TRACK;
}
// READY: a disc, turning, the index seen twice since the motor came on (MAME's floppy.cpp).
long long UPD765A::speedAt(int d) const {
    return quickSpinUp ? std::max(motorSince, insertedAt[(size_t)d]) : std::max(motorSince, insertedAt[(size_t)d]) + 2 * REVOLUTION_US;
}
bool UPD765A::driveReady(int d) const {
    if (driveKind[(size_t)d] == DRIVE_NONE || !drives[(size_t)d] || motorSince < 0) return false;
    if (!motor) return motorOffAt >= speedAt(d) && now - motorOffAt < type(d).readyHoldUs;
    return now >= speedAt(d);
}
bool UPD765A::turning(int d) const {
    return driveKind[(size_t)d] != DRIVE_NONE && drives[(size_t)d] && motorSince >= 0 && (motor || driveReady(d));
}
bool UPD765A::ready(int unit) const { return readyForced() || driveReady(driveOf(unit)); }

void UPD765A::configureDrives(const std::array<int, 2>& kind, const std::array<int, 2>& side, bool swap, bool readyOn) {
    for (int d = 0; d < 2; d++) {
        const size_t i = (size_t)d;
        if (kind[i] != driveKind[i]) {
            driveKind[i] = std::clamp(kind[i], 0, (int)DRIVE_KINDS - 1);
            tracks[i] = std::min(tracks[i], lastTrack(d));
        }
        if (side[i] != driveSide[i]) {
            // one head: the other side is the disc taken out, turned over and put back
            if (type(d).heads < 2 && (side[i] == 1) != (driveSide[i] == 1)) insertedAt[i] = now;
            driveSide[i] = std::clamp(side[i], -1, 1);
        }
    }
    swapDrives = swap;
    readySwitch = readyOn;
}

// READY can be forced: then a command starts with no disc, or with the motor off. No index hole passes
// and the chip, which counts two of them to give up, waits for ever (the notes: status &70). When the
// disc turns the command goes on; here it is started again.
bool UPD765A::noIndex(int d) {
    if (turning(d)) return false;
    stalled = true;
    phase = WAITING;
    resultAt = INT64_MAX;
    return true;
}
// ...and with the disc not yet at speed its bits are not readable: the search begins when it is, or ends
// at the second index hole if that comes first. (True: it ended.)
bool UPD765A::tooSlowYet(int d, Outcome& o, long long& t) {
    const long long at = speedAt(d);
    if (!motor || t >= at) return false;
    const long long end = nextIndex(t) + REVOLUTION_US;
    if (end > at) { t = at; return false; }
    o.st0 |= ST0_AT; o.st1 |= ST1_MA;
    resultLater(o, end);
    return true;
}

void UPD765A::logCommand() {
    LogEntry& e = log[logCount++ % log.size()];
    e = LogEntry{};
    e.at = now; e.times = 1;
    e.command[0] = (uint8_t)command; e.sent = 1;
    for (size_t i = 0; i < params.size() && e.sent < e.command.size(); i++) e.command[e.sent++] = (uint8_t)params[i];
}
void UPD765A::logResult() {
    if (!logCount) return;
    LogEntry& e = log[(logCount - 1) % log.size()];
    e.got = 0;
    for (size_t i = 0; i < result.size() && i < e.result.size(); i++) e.result[e.got++] = (uint8_t)result[i];
    if (logCount < 2) return;
    LogEntry& before = log[(logCount - 2) % log.size()];
    if (before.sent == e.sent && before.got == e.got && before.command == e.command && before.result == e.result) {
        before.times++; before.at = e.at;
        logCount--;
    }
}

void UPD765A::advanceCycles(int cycles) {
    // idle and no tick due: only the clock moves (asked every microsecond)
    if (phase == IDLE && !tickKept && now + cycles < nextTick) { now += cycles; if (seeking()) lastBusyAt = now; return; }
    now += cycles;
    if ((phase != IDLE && !stalled) || seeking()) lastBusyAt = now;
    if (stalled) {
        if (turning(driveOf(paramOr(0, 0))) || !ready(paramOr(0, 0))) { stalled = false; resultAt = -1; dataCommand(command & 0x1f); }
    }
    else if (phase == WAITING && now >= resultAt) { resultAt = -1; resultId(outcome); }
    else if ((phase == READ || phase == WRITE) && transferIndex < (int)transfer.size() && now >= byteDue(transferIndex) + SERVICE_US) lateByte();
    do {
        if (now >= nextTick) { nextTick += TICK_US; tickKept = true; }
        if (!tickKept) return;
        if (phase == IDLE) { tickKept = false; idleTick(); }
        else if (phase == RESULT && idResults) {             // (from 0 it goes on to 255: 522 ms without a poll)
            tickKept = false;
            unloadCount = (unloadCount - 1) & 0xff;
            if (!unloadCount) headLoaded = false;
        }
    } while (now >= nextTick);
}

// A tick between commands (microcode 012 to 01A, 08B to 0B0).
void UPD765A::idleTick() {
    if (unloadCount > 0) {
        if (--unloadCount == 0) headLoaded = false;
        return;
    }
    for (int u = 0; u < 4; u++) pollUnit(u);
    selectedUnit = 3;
}

// One unit's turn in a poll (14F to 17A). At rest: has its READY changed? With a movement on, a step
// each time its count passes 15. A SEEK steps until its own count, PCN, is the target; a RECALIBRATE
// until the drive's track 0 sensor, while it has steps left (77 at first).
// WHAT IS NOT OBVIOUS: the target is an ID register (seekTarget), and a movement is over only when
// "pending" is set. A data command on the unit clears "pending" but not "busy". So a movement whose
// end was not sensed starts again, as a SEEK to the C (unit 0), H, N or EOT of that command. The
// Benediction Coding Party 4 invitro loads with it: RECALIBRATE 0, RECALIBRATE 2, SEEK 2 to track 1,
// nothing sensed. The head is on 1 and unit 0's PCN is 0. READ DATA of C 1 then makes unit 0 seek
// from 0 to 1: the head goes to 2, where the next READ DATA wants it, and so on for the whole disc.
void UPD765A::pollUnit(int unit) {
    Unit& u = units[(size_t)unit];
    const size_t d = (size_t)driveOf(unit);
    if (!u.busy) {
        const bool r = ready(unit);
        if (r != u.readySeen) { u.readySeen = r; u.pending = true; }
        return;
    }
    if (u.pending) return;
    u.count = (u.count + 1) & 15;
    if (u.count) return;
    auto done = [&] {
        u.pending = true;
        if (traceFdc()) std::fprintf(stderr, "FDC  %9lld seek unit %d done: PCN %d, head on track %d\n", now, unit, u.pcn, tracks[d]);
    };
    if (!ready(unit)) { u.readySeen = false; done(); return; }
    int& target = seekTarget(unit);
    int direction;
    if (u.recal) {
        if (tracks[d] == 0 && driveKind[d] != DRIVE_NONE) { u.recal = false; done(); return; }
        const bool none = target == 0;
        target = (target - 1) & 0xff;
        if (none) { done(); return; }                        // EC: `recal` stays set
        direction = -1;
    } else {
        if (target == u.pcn) { done(); return; }
        direction = u.pcn > target ? -1 : 1;
        u.pcn = (u.pcn + direction) & 0xff;
    }
    const long long at = nextTick - TICK_US;                 // (this tick)
    if (driveKind[d] != DRIVE_NONE && (quickSpinUp || at - lastStepAt[d] >= type((int)d).minStepUs)) {
        tracks[d] = std::clamp(tracks[d] + direction, 0, lastTrack((int)d));
        lastStepAt[d] = at;
        machineSounds.steps(1);
    } else if (traceFdc() && driveKind[d] != DRIVE_NONE) std::fprintf(stderr, "FDC  %9lld step lost: %lld us after the last\n", now, at - lastStepAt[d]);
    u.count = srt;
}

// SEEK and RECALIBRATE (02E to 061, 17B to 186). The count starts at 15: the first poll steps.
void UPD765A::startSeek(int unit, bool recal, int target) {
    selectUnit(unit);
    Unit& u = units[(size_t)unit];
    u.busy = true; u.pending = false; u.recal = recal; u.count = 15;
    if (recal) u.pcn = 0;
    seekTarget(unit) = target;
    regR = 1 << unit;                                        // the chip's mask for the unit goes through R
    if (traceFdc()) std::fprintf(stderr, "FDC            seek unit %d from PCN %d to %d, head on track %d\n", unit, u.pcn, target, tracks[(size_t)driveOf(unit)]);
    if (!ready(unit)) { u.recal = false; u.readySeen = false; u.pending = true; }
    else {
        u.readySeen = true;
        if (!recal && target == u.pcn) { u.pending = true; return; }   // there: the head stays loaded
    }
    headLoaded = false; unloadCount = 0;
    if (quickSpinUp) while (!u.pending) { u.count = 15; pollUnit(unit); }   // instant: there at once
}

// Another unit: the head has to be loaded again (138 to 146).
void UPD765A::selectUnit(int unit) {
    if ((unit & 3) != selectedUnit) headLoaded = false;
    selectedUnit = unit & 3;
}

// The start of every command with a sector in it: its parameters go to the ID registers, and an
// interrupt the unit had waiting is lost (0DC to 107).
void UPD765A::beginDataCommand(int opcode) {
    const int unit = paramOr(0, 0) & 3;
    selectUnit(unit);
    if (opcode == 0x0d) { regN = paramOr(1, 0); regEot = paramOr(2, 0); }
    else if (opcode != 0x0a) { regC = paramOr(1, 0); regH = paramOr(2, 0); regR = paramOr(3, 0); regN = paramOr(4, 0); regEot = paramOr(5, 0); }
    Unit& u = units[(size_t)unit];
    u.pending = false;
    u.readySeen = ready(unit);
    if (!u.readySeen) { headLoaded = false; unloadCount = 0; }
}

// The disc's side under a head. The side switch decides if it is set. A drive with one head has the
// side that is up, whatever the side signal is; DRIVE_AUTO is such a drive for a one-sided disc.
int UPD765A::sideIndex(int d, int head) const {
    const size_t i = (size_t)(d & 1);
    if (driveSide[i] >= 0) return driveSide[i];
    if (type(d).heads < 2) return 0;
    return driveKind[i] == DRIVE_AUTO && drives[i] && drives[i]->sides < 2 ? 0 : head & 1;
}
std::shared_ptr<Track> UPD765A::trackAt(int d, int head, int cylinder) const {
    const std::shared_ptr<Disk>& disk0 = drives[(size_t)(d & 1)];
    if (!disk0 || driveKind[(size_t)(d & 1)] == DRIVE_NONE || cylinder < 0 || cylinder >= (int)disk0->trackData.size()) return nullptr;
    const auto& c = disk0->trackData[(size_t)cylinder];
    const int side = sideIndex(d, head);
    return side < (int)c.size() ? c[(size_t)side] : nullptr;
}
std::shared_ptr<Track> UPD765A::sideOf(int d, int head) const { return trackAt(d, head, tracks[(size_t)(d & 1)]); }

int UPD765A::status() {
    int busy = 0;                                            // D0 to D3: a seek not sensed yet
    for (int u = 0; u < 4; u++) if (units[(size_t)u].busy) busy |= 1 << u;
    // After the last result byte: not ready for 10 us, then ready with CB still up for 4.
    if (phase == IDLE && now < resultsReadAt + 14) return (now < resultsReadAt + 10 ? 0x10 : 0x90) | busy;
    if (phase == IDLE) return (now < commandBusyUntil ? 0x90 : 0x80) | busy;
    if (phase == COMMAND) return 0x90 | busy;
    // DMA mode (SPECIFY's ND bit 0): EXM is for non-DMA mode only, and the bytes are asked for on
    // DRQ, which the CPC does not connect
    if ((phase == READ || phase == WRITE) && !nonDma) return (phase == READ ? 0x50 : 0x10) | busy;
    if (phase == READ) return (transferIndex < (int)transfer.size() && now >= byteDue(transferIndex) ? 0xf0 : 0x70) | busy;
    if (phase == WRITE) return (transferIndex < (int)transfer.size() && now >= byteDue(transferIndex) ? 0xb0 : 0x30) | busy;
    if (phase == WAITING) {                                 // a read's direction is set while it searches
        const int opcode = command & 0x1f;
        return (opcode == 0x02 || opcode == 0x06 || opcode == 0x0c ? 0x70 : 0x30) | busy;
    }
    return 0xd0 | busy;
}
int UPD765A::read(int port) {
    if (!(port & 1)) return status();
    if (phase == READ && !nonDma) return 0xff;
    if (phase == READ) {
        // the data register: the byte at the head, once it has come (before: the last one)
        if (transferIndex >= (int)transfer.size() || now < byteDue(transferIndex))
            return transferIndex > 0 ? transfer[(size_t)transferIndex - 1] : 0xff;
        int value = transfer[(size_t)transferIndex++];
        if (transferIndex >= (int)transfer.size()) finishTransfer();
        return value;
    }
    if (phase == RESULT) {
        int value = result.empty() ? 0xff : result.front(); if (!result.empty()) result.pop_front();
        if (result.empty()) { phase = IDLE; resultsReadAt = now; }
        return value;
    }
    // A read while a parameter is waited for is a transfer like any other: the chip takes &FF
    // (MAME's fifo_r; the Arnold 5 Diagnostic's disc test needs it).
    if (phase == COMMAND) write(1, 0xff);
    return 0xff;
}
void UPD765A::write(int port, int value) {
    // A0 does not matter for a write: only a read has two registers to choose from, and a byte
    // written to &FB7E goes to the data register. Programs use it to send with OUTI (roudoudou,
    // author of FatMag, whose loader does it on real machines: "write to status leads to data").
    (void)port;
    value &= 0xff;
    if (phase == WRITE) {
        if (!nonDma) return;
        if (transferIndex < (int)transfer.size() && now >= byteDue(transferIndex)) writeTransfer(value);
        return;                                                  // not asked for yet: not taken
    }
    // The chip has a byte to give: a write is a transfer like a read, and the byte is gone.
    if (phase == RESULT || phase == READ) { read(1); return; }
    if (phase == IDLE) {
        command = value; params.clear(); phase = COMMAND; idResults = false;
        if (!validCommand(value)) {                          // its number stays in the unload count (0C0, 0D8)
            result = { 0x80 }; phase = RESULT;
            logCommand(); logResult();
            headLoaded = false; unloadCount = value & 0x1f;
            return;
        }
        if (paramCount(value & 0x1f) == 0) execute();
        return;
    }
    if (phase == COMMAND) {
        params.push_back(value);
        if ((int)params.size() >= paramCount(command & 0x1f)) execute();
    }
}
// A unit's drive (driveOf).
FdcDrive UPD765A::drive(int unit) {
    int driveIndex = driveOf(unit);
    activeDriveIndex = driveIndex;
    int head = (unsigned)unit >> 2 & 1;
    std::shared_ptr<Disk> disk0 = drives[driveIndex];
    int trackNum = tracks[driveIndex];
    bool valid = !!disk0;
    std::shared_ptr<Track> track = sideOf(driveIndex, head);
    return { head, valid, track, disk0, trackNum, driveIndex };
}
// CPCSE_TRACE_FDC: every command and its result, with the time (us).
static void traceBytes(const char* what, long long t, int first, const std::vector<int>& bytes) {
    std::fprintf(stderr, "FDC %10lld %s %02X", t, what, first & 0xff);
    for (int b : bytes) std::fprintf(stderr, " %02X", b & 0xff);
    std::fprintf(stderr, "\n");
}
void UPD765A::resultId(const Outcome& o) {
    result = { o.st0 & 0xff, o.st1 & 0xff, o.st2 & 0xff, o.c & 0xff, o.h & 0xff, o.r & 0xff, o.n & 0xff };
    regC = o.c & 0xff; regH = o.h & 0xff; regR = o.r & 0xff; regN = o.n & 0xff;
    phase = RESULT; idResults = true;
    logResult();
    if (!(o.st0 & ST0_NR)) { unloadCount = hut * 16; nextTick = now + TICK_US; tickKept = false; }   // 2FC to 303
    if (traceFdc()) traceBytes("result ", now, result[0], std::vector<int>(result.begin() + 1, result.end()));
}
void UPD765A::resultLater(const Outcome& o, long long at) {
    outcome = o;
    if (at <= now) { resultId(o); return; }
    resultAt = at;
    phase = WAITING;
}
long long UPD765A::byteDue(int index) const {
    if (formatting) {
        // FORMAT: each sector's four ID bytes as its ID field comes round after the index
        const int gap = paramOr(3, 0x4e);
        const int span = 22 + 22 + 12 + 4 + (int)formatSize(paramOr(1, 2)) + 2 + gap;
        return transferRefs.empty() ? now : transferRefs[0].start + (long long)(146 + 16 + (index / 4) * span + index % 4) * BYTE_US;
    }
    int offset = 0;
    for (const TransferRef& ref : transferRefs) {
        if (index < offset + (int)ref.length) return ref.start + (long long)(index - offset) * BYTE_US;
        offset += (int)ref.length;
    }
    return transferRefs.empty() ? now : transferRefs.back().start + (long long)transferRefs.back().length * BYTE_US;
}

// SERVICE_US are over and this byte was not served. The uPD765A does not report it for a sector's last byte
// (the 765B does): that one can be served until the field's CRC has passed, then the command goes on.
void UPD765A::lateByte() {
    if (formatting) { overrun(); return; }
    int offset = 0;
    for (const TransferRef& ref : transferRefs) {
        offset += (int)ref.length;
        if (transferIndex >= offset) continue;
        if (transferIndex < offset - 1) break;
        if (now < ref.start + (long long)(ref.length + 1) * BYTE_US) return;
        if (phase == WRITE) { writeTransfer(transferIndex > 0 ? transfer[(size_t)transferIndex - 1] : 0); return; }
        transferIndex++;
        if (transferIndex >= (int)transfer.size()) finishTransfer();
        return;
    }
    overrun();
}

// A byte not taken (or given) in time: OR, and the command ends with the sector it was in,
// which its result names.
void UPD765A::overrun() {
    if (traceFdc()) std::fprintf(stderr, "FDC  %9lld overrun at byte %d of %d\n", now, transferIndex, (int)transfer.size());
    Outcome o = outcome;
    o.st0 = (o.st0 & 7) | ST0_AT;
    o.st1 = (o.st1 & ~ST1_EN) | ST1_OR;
    int offset = 0;
    long long sectorEnd = now;
    for (const TransferRef& ref : transferRefs) {
        if (transferIndex < offset + (int)ref.length) {
            if (ref.track) {
                o.c = ref.c; o.h = ref.h; o.r = ref.r; sectorEnd = ref.start + (long long)(ref.length + 1) * BYTE_US;
                if ((command & 0x1f) != 0x02) {
                    // The command ends here: what the sectors after this one would have given is not seen.
                    o.st1 &= ~(ST1_DE | ST1_ND | ST1_MA);
                    o.st2 &= ~(ST2_DD | ST2_WC | ST2_BC | ST2_MD);
                    if (&ref != &transferRefs.back() && !(command & 0x20)) o.st2 &= ~ST2_CM;
                    // The microcode looks at the data field's CRC (2C3) before the overrun latch (2C9):
                    // a bad CRC ends the command with DE and DD, and OR is never set. (READ TRACK goes on
                    // from the CRC to the latch: it gives both.)
                    if ((phase == READ || scanCondition) && dataCrcBad(ref.track->sectors[ref.sector], ref.length)) {
                        o.st1 = (o.st1 & ~ST1_OR) | ST1_DE;
                        o.st2 |= ST2_DD;
                    }
                }
            }
            break;
        }
        offset += (int)ref.length;
    }
    resultAt = sectorEnd;
    if (phase == WRITE && !formatting && !scanCondition) {
        transfer.resize((size_t)transferIndex);              // what came, the rest of the field zeros
        outcome = o;
        finishTransfer();
        return;
    }
    formatting = false; scanCondition = 0; transferRefs.clear();
    resultLater(o, sectorEnd);
}

// READ DATA, READ DELETED DATA, WRITE DATA, WRITE DELETED DATA and the scans: which
// sectors move, when they pass the head, and how the command ends.
void UPD765A::sectorCommand(int opcode) {
    const bool write = opcode == 0x05 || opcode == 0x09;
    const bool scan = opcode == 0x11 || opcode == 0x19 || opcode == 0x1d;
    const int unit = paramOr(0, 0);
    const FdcDrive d = drive(unit);
    Outcome o;
    o.st0 = unit & 7;
    o.c = paramOr(1, 0); o.h = paramOr(2, 0); o.r = paramOr(3, 0); o.n = paramOr(4, 0);
    const int eot = paramOr(5, 0);
    const int step = scan ? std::max(1, paramOr(7, 1)) : 1;   // a scan's STP: every sector or every other
    if (!ready(unit)) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
    long long t = headReadyAt();
    if (!(write && d.valid && d.disk->writeProtected) && noIndex(d.driveIndex)) return;
    if (!(command & 0x40)) { o.st0 |= ST0_AT; o.st1 |= ST1_MA; resultLater(o, nextIndex(t) + REVOLUTION_US); return; }   // FM: no marks
    if (write && d.disk->writeProtected) { o.st0 |= ST0_AT; o.st1 |= ST1_NW; resultId(o); return; }
    if (tooSlowYet(d.driveIndex, o, t)) return;
    const bool mt = command & 0x80, sk = !write && (command & 0x20);
    int head = d.head;
    std::shared_ptr<Track> track = d.track;
    std::vector<Field> moved;
    long long resultTime = -1;                              // set when it ends without a sector
    const long long searchFrom = t;                         // (instant: see below)
    long long firstIdAt = -1;
    for (int guard = 0; guard < 512; guard++) {
        if (!track || track->sectors.empty()) {
            o.st0 |= ST0_AT; o.st1 |= ST1_MA;               // no address mark (and not ND: read_data_unform)
            resultTime = nextIndex(t) + REVOLUTION_US;      // two index pulses and no ID
            break;
        }
        const std::vector<Place> places = layout(*track);
        // the first matching ID to come round
        size_t found = track->sectors.size();
        long long foundAt = 0;
        for (size_t i = 0; i < track->sectors.size(); i++) {
            const Sector& s = track->sectors[i];
            if (s.c == o.c && s.h == o.h && s.r == o.r && s.n == o.n) {
                const long long at = nextId(places[i], t);
                if (found == track->sectors.size() || at < foundAt) { found = i; foundAt = at; }
            }
        }
        if (found == track->sectors.size()) {
            o.st0 |= ST0_AT; o.st1 |= ST1_ND;
            // Every ID that passed counts, whatever its R: another C is WC, or BC in its place if
            // that C is &FF. (The exerciser's track 12 has C &FF on C1 and C 20 on R 20: the real
            // chip gave both bits there.)
            for (const Sector& s : track->sectors) if (s.c != o.c) o.st2 |= s.c == 0xff ? ST2_BC : ST2_WC;
            resultTime = nextIndex(t) + REVOLUTION_US;
            break;
        }
        const Sector& s = track->sectors[found];
        if (firstIdAt < 0) firstIdAt = foundAt;
        // The CRC is looked at once C, H, R and N are equal: bad, and the command ends there with DE.
        // WC and BC of the IDs that passed before it stay: only a good CRC clears them (microcode 272, 273).
        if (idCrcBad(s)) {
            o.st0 |= ST0_AT; o.st1 |= ST1_DE;
            for (size_t i = 0; i < places.size(); i++)
                if (track->sectors[i].c != o.c && nextId(places[i], t) < foundAt) o.st2 |= track->sectors[i].c == 0xff ? ST2_BC : ST2_WC;
            resultTime = foundAt;
            break;
        }
        const long long dataAt = foundAt + (long long)(places[found].data - places[found].id) * BYTE_US;
        if ((s.st1 & ST1_MA) && (s.st2 & ST2_MD)) {         // an ID with no data field after it
            o.st0 |= ST0_AT; o.st1 |= ST1_MA; o.st2 |= ST2_MD;
            resultTime = dataAt;
            break;
        }
        const size_t length = sizeOfN(o.n);
        t = dataAt + (long long)(length + 2 + paramOr(6, 0)) * BYTE_US;   // past its data field, and GPL (nextId)
        bool skipped = false;
        if (!write) {
            const bool ddam = s.st2 & ST2_CM, wantDeleted = opcode == 0x0c;
            if (ddam != wantDeleted) {
                o.st2 |= ST2_CM;
                if (sk) skipped = true;                          // SK: past it, unread
                else { moved.push_back({ track, found, dataAt, o.c, o.h, o.r }); break; }   // read, then the command ends
            }
        }
        if (!skipped) {
            moved.push_back({ track, found, dataAt, o.c, o.h, o.r });
            if (!write && dataCrcBad(s, length)) { o.st0 |= ST0_AT; o.st1 |= ST1_DE; o.st2 |= ST2_DD; break; }
        }
        if (o.r == eot) {
            // MT: with H even, on to the other head at R = 1, H odd. It is H that counts, not the
            // head: from head 1 with H = 0 it goes to head 0 (read_data_mt8, mt9, read_track11).
            if (mt && !(o.h & 1)) {
                head ^= 1; o.h ^= 1; o.r = 1;
                o.st0 = (o.st0 & ~4) | head << 2;
                track = sideOf(d.driveIndex, head);
                continue;
            }
            o.st0 |= ST0_AT; o.st1 |= ST1_EN;                    // no TC: it tries EOT + 1
            break;
        }
        o.r = (o.r + step) & 0xff;
    }
    // Instant (quickSpinUp): a READ DATA of plain sectors (their IDs' CRC good, no status bits,
    // one copy) does not wait for the disc to turn to the first one: the data starts at once,
    // the sectors after it as far apart as on the disc, each byte 32 us after the last as
    // always (a loader's own loop sees the bytes come as it would). A protection's sector,
    // READ ID and the other commands keep the disc's own timing.
    if (quickSpinUp && opcode == 0x06 && !moved.empty()) {
        bool plain = true;
        for (const Field& f : moved) {
            const Sector& s = f.track->sectors[f.sector];
            plain = plain && !s.st1 && !s.st2 && s.data.size() == 1 && !idCrcBad(s);
        }
        // the wait until the first ID comes to the head goes; the ID field and the gap to the
        // data stay (a loader's loop needs that time: data 32 us after the command overran)
        const long long shift = firstIdAt - searchFrom;
        if (plain && shift > 0) {
            for (Field& f : moved) f.start -= shift;
            if (resultTime >= 0) resultTime -= shift;
        }
    }
    outcome = o;
    resultAt = resultTime;
    if (moved.empty()) { resultLater(o, resultTime); return; }
    scanCondition = scan ? opcode : 0;
    startTransfer(moved, write || scan);
}

// READ TRACK: from the index, EOT fields in the order they pass the head, whatever their IDs,
// round the track again if it has fewer (EOT = 0: 256). The R sent is not used: a counter goes
// from 1, each ID is compared with C, H, that counter and N (ND: one was not equal), and it is
// the R of the result. The length is the command's N's. SK passes over a deleted field; a CRC
// error does not end it; MT goes on to the other side as in READ DATA.
void UPD765A::readTrack() {
    const int unit = paramOr(0, 0);
    const FdcDrive d = drive(unit);
    Outcome o;
    o.st0 = unit & 7;
    o.c = paramOr(1, 0); o.h = paramOr(2, 0); o.r = paramOr(3, 0); o.n = paramOr(4, 0);
    if (!ready(unit)) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
    long long t = headReadyAt();
    if (noIndex(d.driveIndex) || tooSlowYet(d.driveIndex, o, t)) return;
    t = nextIndex(t);
    const size_t length = sizeOfN(o.n);
    const int eot = paramOr(5, 0);
    int head = d.head;
    std::shared_ptr<Track> track = d.track;
    std::vector<Field> moved;
    long long resultTime = -1;
    o.r = 1;
    for (int guard = 0; guard < 512; guard++) {
        if (!(command & 0x40) || !track || track->sectors.empty()) {
            o.st1 |= ST1_MA;
            resultTime = t + REVOLUTION_US;
            break;
        }
        const std::vector<Place> places = layout(*track);
        size_t found = 0;
        long long foundAt = -1;
        for (size_t i = 0; i < places.size(); i++) {
            const long long at = nextId(places[i], t);
            if (foundAt < 0 || at < foundAt) { found = i; foundAt = at; }
        }
        const Sector& s = track->sectors[found];
        const long long dataAt = foundAt + (long long)(places[found].data - places[found].id) * BYTE_US;
        if (s.c != o.c || s.h != o.h || s.r != o.r || s.n != o.n) o.st1 |= ST1_ND;
        if (idCrcBad(s)) o.st1 |= ST1_DE;
        if ((s.st1 & ST1_MA) && (s.st2 & ST2_MD)) {          // no data field after it
            o.st1 |= ST1_MA; o.st2 |= ST2_MD;
            resultTime = dataAt;
            break;
        }
        t = dataAt + (long long)(length + 2 + paramOr(6, 0)) * BYTE_US;
        if (s.st2 & ST2_CM) o.st2 |= ST2_CM;
        if (!((s.st2 & ST2_CM) && (command & 0x20))) {
            moved.push_back({ track, found, dataAt, o.c, o.h, o.r });
            if (dataCrcBad(s, length)) { o.st1 |= ST1_DE; o.st2 |= ST2_DD; }
        }
        if (o.r == eot) {
            if ((command & 0x80) && !(o.h & 1)) {
                head ^= 1; o.h ^= 1; o.r = 1;
                o.st0 = (o.st0 & ~4) | head << 2;
                track = sideOf(d.driveIndex, head);
                t = nextIndex(t);
                continue;
            }
            o.st1 |= ST1_EN;                                 // no TC
            break;
        }
        o.r = (o.r + 1) & 0xff;
    }
    o.st0 |= ST0_AT;
    outcome = o;
    resultAt = resultTime;
    scanCondition = 0;
    if (moved.empty()) { resultLater(o, std::max(resultTime, t)); return; }
    startTransfer(moved, false);
}

void UPD765A::startTransfer(const std::vector<Field>& fields, bool toFdc) {
    transferRefs.clear();
    transfer.clear();
    const size_t length = sizeOfN(paramOr(4, 0));
    std::shared_ptr<Track> streamOf;
    Bytes stream;
    std::vector<Place> places;
    for (const Field& f : fields) {
        Sector& sector = f.track->sectors[f.sector];
        if (sector.data.empty()) sector.data.push_back(Bytes{});
        TransferRef ref;
        ref.track = f.track; ref.sector = f.sector; ref.start = f.start; ref.length = length;
        ref.c = f.c; ref.h = f.h; ref.r = f.r;
        // several readings of a weak sector: each in turn; one reading reads as it is
        if (sector.data.size() > 1) ref.copy = (size_t)(sector.weakIndex++ % (int)sector.data.size());
        if (toFdc) transfer.resize(transfer.size() + length, 0);
        else {
            const Bytes& reading = sector.data[ref.copy];
            const size_t own = std::min(length, reading.size());
            transfer.insert(transfer.end(), reading.begin(), reading.begin() + (long)own);
            if (own < length) {                              // longer than the field: what lies after it
                if (streamOf != f.track) { places = layout(*f.track); stream = trackStream(*f.track, places); streamOf = f.track; }
                size_t at = (size_t)places[f.sector].data + own;
                for (size_t k = own; k < length; k++, at++) transfer.push_back(stream[at % stream.size()]);
            }
        }
        transferRefs.push_back(ref);
    }
    transferIndex = 0;
    phase = toFdc ? WRITE : READ;
    if (transfer.empty()) finishTransfer();
}

void UPD765A::execute() {
    int opcode = command & 0x1f;
    if (traceFdc()) {
        traceBytes("command", now, command, params);
        if (opcode == 0x08) std::fprintf(stderr, "FDC            (pending: %d %d %d %d)\n", units[0].pending, units[1].pending, units[2].pending, units[3].pending);
    }
    logCommand();
    if (opcode == 0x03) {
        // SPECIFY: SRT/HUT, HLT/ND -- the data sheet's times at 8 MHz, doubled at the CPC's 4
        srt = paramOr(0, 0) >> 4 & 15; hut = paramOr(0, 0) & 15; hlt = paramOr(1, 0) >> 1 & 0x7f;
        nonDma = paramOr(1, 0) & 1;
        phase = IDLE; return;
    }
    if (opcode == 0x08) {
        // SENSE INTERRUPT STATUS (062 to 08A, 1B2 to 1C1): the first unit with an interrupt. With none
        // pending it is an invalid command, one byte of &80 (the data sheet; MAME's upd765).
        for (int n = 0; n < 4; n++) {
            Unit& u = units[(size_t)n];
            if (!u.pending) continue;
            int st0 = n | (u.busy ? ST0_SE | (u.recal ? ST0_AT | 0x10 : 0) : 0xc0);   // 0x10: EC
            if (!u.readySeen) st0 |= ST0_AT | ST0_NR;
            u.pending = false; u.busy = false;               // the drive is free now, not before
            result = { st0, u.pcn };
            phase = RESULT;
            logResult();
            return;
        }
        result = { 0x80 }; phase = RESULT;
        logResult();
        return;
    }
    if (opcode == 0x07 || opcode == 0x0f) {
        startSeek(paramOr(0, 0) & 3, opcode == 0x07, opcode == 0x07 ? 77 : paramOr(1, 0) & 0xff);
        // CB is still seen some 35 us after the last byte (recal_nr reads &90 then); the exact
        // time is not measured
        commandBusyUntil = now + 48;
        phase = IDLE;
        return;
    }
    if (opcode == 0x04) {
        // SENSE DRIVE STATUS: ST3. Track 0 is the head's own sensor, disc or not. The CPC's drives
        // give the two-side signal as the write protect one, and both with no disc in (measured on
        // Matsushita 3" drives: &48 empty, &00 or &20 with a disc, &48 or &68 with a protected one).
        selectUnit(paramOr(0, 0));
        // (a 3.5" drive: &20 empty, &20 with a disc, &68 with a protected one; no drive: the unit bits)
        const int d = driveOf(paramOr(0, 0));
        const std::shared_ptr<Disk>& disk0 = drives[(size_t)d];
        int st3 = paramOr(0, 0) & 7;
        if (driveKind[(size_t)d] == DRIVE_NONE) st3 &= 3;
        else {
            if (tracks[(size_t)d] == 0) st3 |= 0x10;
            if (disk0 ? disk0->writeProtected : type(d).threeInch) st3 |= 0x48;
        }
        if (ready(paramOr(0, 0))) st3 |= 0x20;
        result = { st3 }; phase = RESULT;
        logResult();
        return;
    }
    dataCommand(opcode);
}

// The commands that need the disc to turn. (Called again when one has waited for that: noIndex.)
void UPD765A::dataCommand(int opcode) {
    if (opcode == 0x0a) {
        // READ ID: the next ID field to pass the head, when it has.
        beginDataCommand(opcode);
        const int unit = paramOr(0, 0);
        FdcDrive dd = drive(unit);
        Outcome o;
        o.st0 = unit & 7;
        o.c = regC; o.h = regH; o.r = regR; o.n = regN;
        if (!ready(unit)) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
        long long t = headReadyAt();
        if (noIndex(dd.driveIndex) || tooSlowYet(dd.driveIndex, o, t)) return;
        if (!(command & 0x40) || !dd.track || dd.track->sectors.empty()) {
            o.st0 |= ST0_AT; o.st1 |= ST1_MA;                  // the ID registers as they were (read_id2_unform)
            resultLater(o, nextIndex(t) + REVOLUTION_US);
            return;
        }
        const std::vector<Place> places = layout(*dd.track);
        long long best = -1;
        const Sector* sector = nullptr;
        for (size_t i = 0; i < dd.track->sectors.size(); i++) {
            if (idCrcBad(dd.track->sectors[i])) continue;
            const long long at = nextId(places[i], t);
            if (!sector || at < best) { sector = &dd.track->sectors[i]; best = at; }
        }
        if (!sector) {
            // Only IDs with a bad CRC: each is put in the ID registers, then the search goes on (microcode
            // 3B2 to 3BB). At the second index an ID was seen, so ND alone (1AD to 1AF), not MA.
            size_t last = 0;
            for (size_t i = 1; i < places.size(); i++) if (places[i].id > places[last].id) last = i;
            const Sector& s = dd.track->sectors[last];
            o.c = s.c; o.h = s.h; o.r = s.r; o.n = s.n;
            o.st0 |= ST0_AT; o.st1 |= ST1_ND;
            resultLater(o, nextIndex(t) + REVOLUTION_US);
            return;
        }
        o.c = sector->c; o.h = sector->h; o.r = sector->r; o.n = sector->n;
        resultLater(o, best);
        return;
    }
    if (opcode == 0x0d) {
        beginDataCommand(opcode);
        // FORMAT TRACK (N, SC, GPL, D): from the index the CPU gives SC IDs, one as each
        // sector's place comes round; the track becomes those sectors filled with D -- an
        // unformatted track or one past the image's end too. It ends at the next index.
        const int unit = paramOr(0, 0);
        FdcDrive dd = drive(unit);
        Outcome o;
        o.st0 = unit & 7;
        // its result: C as it was, H = 1 << N (the chip's own count of the size: 4 for N 2, as
        // format1 has it), R the sectors written, N the command's. On an error H is the old one
        // and R the unit byte.
        o.c = regC; o.h = regH; o.r = unit; o.n = paramOr(1, 0);
        if (!ready(unit)) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
        if (dd.valid && dd.disk->writeProtected) { o.st0 |= ST0_AT; o.st1 |= ST1_NW; resultId(o); return; }
        const long long loaded = headReadyAt();
        if (noIndex(dd.driveIndex)) return;
        const long long index = nextIndex(loaded);           // (it writes at any speed)
        if (!(command & 0x40)) { o.st0 |= ST0_AT; o.st1 |= ST1_MA; resultLater(o, index + REVOLUTION_US); return; }
        if (!dd.track) {
            Disk& disk = *dd.disk;
            if ((int)disk.trackData.size() <= dd.trackNum) disk.trackData.resize((size_t)dd.trackNum + 1);
            const int side = sideIndex(dd.driveIndex, dd.head);
            disk.sides = std::max(disk.sides, side + 1);         // a one-sided image, its other side formatted
            for (auto& cyl : disk.trackData) if ((int)cyl.size() < disk.sides) cyl.resize((size_t)disk.sides);
            disk.tracks = std::max(disk.tracks, dd.trackNum + 1);
            auto t = std::make_shared<Track>();
            t->cylinder = dd.trackNum; t->side = side;
            disk.trackData[(size_t)dd.trackNum][(size_t)side] = t;
            dd.track = t;
        }
        outcome = o;
        resultAt = index + REVOLUTION_US;
        formatting = true; formatTrack = dd.track;
        transferRefs.clear();
        TransferRef start; start.start = index; transferRefs.push_back(start);
        transfer.assign((size_t)paramOr(2, 0) * 4, 0); transferIndex = 0;
        phase = WRITE;
        if (transfer.empty()) finishTransfer();
        return;
    }
    if (opcode == 0x02) { beginDataCommand(opcode); readTrack(); return; }
    if (opcode == 0x05 || opcode == 0x06 || opcode == 0x09 || opcode == 0x0c || opcode == 0x11 || opcode == 0x19 || opcode == 0x1d) {
        beginDataCommand(opcode);
        sectorCommand(opcode);
        return;
    }
    result = { 0x80 }; phase = RESULT;                           // invalid
    logResult();
}

void UPD765A::writeTransfer(int value) {
    if (transferIndex < (int)transfer.size()) transfer[(size_t)transferIndex++] = (uint8_t)value;
    // a scan ends as soon as a sector meets its condition
    if (scanCondition && !formatting) {
        size_t end = 0;
        for (const TransferRef& ref : transferRefs) {
            end += ref.length;
            if ((size_t)transferIndex == end && end < transfer.size()) { finishScan(); if (phase != WRITE) return; break; }
        }
    }
    if (transferIndex >= (int)transfer.size()) finishTransfer();
}

// A scan: the CPU's bytes against each sector's (&FF from the CPU matches anything).
// Equal (&11), low or equal (&19: disc <= CPU), high or equal (&1D: disc >= CPU). The first
// sector that meets it ends the command, SH if every byte was equal; none: SN.
void UPD765A::finishScan() {
    size_t offset = 0;
    for (const TransferRef& ref : transferRefs) {
        if (offset + ref.length > (size_t)transferIndex) break;      // not all its bytes yet
        const Sector& s = ref.track->sectors[ref.sector];
        const Bytes& disc = s.data[std::min(ref.copy, s.data.size() - 1)];
        bool meets = true, equal = true;
        for (size_t k = 0; k < ref.length; k++) {
            const int cpu = transfer[offset + k], dv = k < disc.size() ? disc[k] : 0;
            if (cpu == 0xff) continue;
            if (dv != cpu) equal = false;
            if (scanCondition == 0x11 && dv != cpu) meets = false;
            if (scanCondition == 0x19 && dv > cpu) meets = false;
            if (scanCondition == 0x1d && dv < cpu) meets = false;
        }
        if (meets) {
            Outcome o = outcome;
            o.st0 = paramOr(0, 0) & 7;
            o.st1 = 0;
            o.st2 = (outcome.st2 & ST2_CM) | (equal ? ST2_SH : 0);
            o.r = s.r;
            transferRefs.clear(); scanCondition = 0;
            resultId(o);
            return;
        }
        offset += ref.length;
    }
}

void UPD765A::finishTransfer() {
    if (formatting) {
        std::vector<Sector> sectors;
        const size_t fieldSize = formatSize(paramOr(1, 0));
        const int sizeCode = paramOr(1, 0) & 7, gap = paramOr(3, 0x4e), filler = paramOr(4, 0);
        for (int offset = 0; offset + 3 < (int)transfer.size(); offset += 4) {
            Bytes data(fieldSize, (uint8_t)filler);      // the command's N, not the ID's
            Sector s; s.c = transfer[offset]; s.h = transfer[offset + 1]; s.r = transfer[offset + 2]; s.n = transfer[offset + 3];
            s.st1 = 0; s.st2 = 0; s.data = { data }; s.weakIndex = 0;
            sectors.push_back(s);
        }
        // More than a turn: the end goes over the start. It stops at the end of the last sector;
        // every ID field it has reached is gone (8 bytes of sync are enough to read one).
        const int written = (int)sectors.size();
        const long long span = 62 + (long long)fieldSize + gap, total = 146 + written * span;
        for (long long i = written - 1; i >= 0; i--)
            if (total - TRACK_BYTES > 146 + i * span + 4) sectors.erase(sectors.begin() + (long)i);
        const long long endAt = transferRefs.empty() ? resultAt : transferRefs[0].start + total * BYTE_US;
        formatTrack->sectors = sectors;
        formatTrack->sizeCode = sizeCode;
        formatTrack->gap3 = gap;
        formatTrack->filler = filler;
        formatTrack->lengthBytes = 0;                        // laid out afresh: the standard layout now
        formatting = false;
        transferRefs.clear();
        int fDrive = driveOf(paramOr(0, 0));
        std::shared_ptr<Disk> fDisk = drives[fDrive];
        if (fDisk) {
            fDisk->modified = true;
            if (onDiskModified) onDiskModified(fDisk, fDrive);
        }
        Outcome o = outcome;
        o.h = 1 << (paramOr(1, 0) & 7); o.r = written;
        resultLater(o, std::max(resultAt, endAt));               // the next index, or the last sector's end
        return;
    }
    if (scanCondition) {
        finishScan();
        if (phase == RESULT) return;
        Outcome o = outcome;                                     // no sector met it
        o.st2 |= ST2_SN;
        scanCondition = 0; transferRefs.clear();
        resultId(o);
        return;
    }
    if (phase == WRITE) {
        // A write leaves one clean copy, its CRC good, its mark the command's: WRITE DATA a
        // data mark, WRITE DELETED DATA a deleted one. The sector is found again where it
        // was; one that has gone since takes nothing. (An overrun's short field: zeros.)
        const bool deleted = (command & 0x1f) == 0x09;
        size_t offset = 0;
        for (const TransferRef& ref : transferRefs) {
            if (offset >= transfer.size()) break;
            if (ref.track && ref.sector < ref.track->sectors.size()) {
                Sector& s = ref.track->sectors[ref.sector];
                Bytes field(ref.length, 0);
                const size_t n = std::min(ref.length, transfer.size() - offset);
                std::copy(transfer.begin() + (long)offset, transfer.begin() + (long)(offset + n), field.begin());
                s.data = { field };
                s.weakIndex = 0;
                s.st1 &= ~ST1_DE;
                s.st2 &= ~(ST2_DD | ST2_MD | ST2_CM);
                if (deleted) s.st2 |= ST2_CM;
            }
            offset += ref.length;
        }
        int driveIndex = driveOf(paramOr(0, 0));
        std::shared_ptr<Disk> disk0 = drives[driveIndex];
        if (disk0) {
            disk0->modified = true;
            if (onDiskModified) onDiskModified(disk0, driveIndex);
        }
    }
    transferRefs.clear();
    resultLater(outcome, resultAt);                             // ND: once the index has passed twice
    resultAt = phase == WAITING ? resultAt : -1;
}

} // namespace cpcse
