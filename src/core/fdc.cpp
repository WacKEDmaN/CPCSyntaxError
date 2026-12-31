// CPCSyntaxError — µPD765A floppy controller. See fdc.h.
#include "fdc.h"
#include "mfm.h"
#include "hfe.h"
#include <algorithm>

namespace cpcse {

static bool traceFdc() { static const bool on = std::getenv("CPCSE_TRACE_FDC") != nullptr; return on; }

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
long long UPD765A::headReadyAt() {
    return now < headLoadedUntil ? now : now + (long long)headLoadMs * 1000;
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
    sectorIndex = 0; activeDriveIndex = 0; interrupts = { -1, -1 };
    stepRateMs = 12; headLoadMs = 4; headUnloadMs = 32; headLoadedUntil = -1;
    seeks = {}; wasReady = { false, false }; stepAfterResultUnit = -1;
    pcn = { tracks[0], tracks[1] }; commandBusyUntil = -1;
    regC = regH = regR = regN = 0;
}
// As at power-on, the same every time (an input movie starts here): reset, the heads on
// track 0, the clock from 0 -- so the discs' turn, and every sector's time, is the same --
// and each disc turning since long before.
void UPD765A::powerOn() {
    reset();
    now = 0;
    tracks = {}; pcn = {};
    insertedAt = { -(1LL << 40), -(1LL << 40) };
    lastPoll = 0;
    lastBusyAt = -(1LL << 40);
    resultAt = -1;
}
void UPD765A::restoreSnapshotState(const SnapshotState& state) {
    auto savedOnDiskModified = onDiskModified;
    reset();
    onDiskModified = savedOnDiskModified;
    for (int drive = 0; drive < 4; drive += 1) tracks[drive] = std::clamp(state.tracks[drive], 0, lastTrack(drive));
    pcn = { tracks[0], tracks[1] };
    now = std::max(now, 2 * REVOLUTION_US);              // room for "already turning" at power-on
    setMotor(state.motor ? 1 : 0);
    if (state.motor) { motorSince = now - 2 * REVOLUTION_US; insertedAt = { motorSince, motorSince }; }   // already turning
    wasReady = { ready(0), ready(1) };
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
    if (nextMotor && !motor && !(motorSince >= 0 && motorOffAt >= 0 && now - motorOffAt < REVOLUTION_US))
        motorSince = now;
    if (!nextMotor && motor) motorOffAt = now;
    motor = nextMotor;
}
// READY: a disc, turning, the index seen twice since the motor came on (MAME's floppy.cpp).
int UPD765A::lastTrack(int drive) const {
    const std::shared_ptr<Disk>& disk = drives[(size_t)(drive & 1)];
    return disk && (int)disk->trackData.size() > LAST_PHYSICAL_TRACK + 1 ? LAST_80_TRACK : LAST_PHYSICAL_TRACK;
}
bool UPD765A::ready(int drive) const {
    const size_t d = (size_t)(drive & 1);
    if (!drives[d] || motorSince < 0) return false;
    if (!motor) return false;
    if (quickSpinUp) return true;
    return now - std::max(motorSince, insertedAt[d]) >= 2 * REVOLUTION_US;
}

void UPD765A::advanceCycles(int cycles) {
    // idle, no seek running, the next READY poll not due: only the clock moves (asked every
    // microsecond; the rest below would do nothing)
    if (phase == IDLE && !seeks[0].busy && !seeks[1].busy && now + cycles - lastPoll < 2048) { now += cycles; return; }
    now += cycles;
    if (phase != IDLE || seeks[0].busy || seeks[1].busy) lastBusyAt = now;
    for (int d = 0; d < 2; d++) {
        if (seeks[(size_t)d].busy) stepSeek(d);
    }
    if (phase == WAITING && now >= resultAt) { resultAt = -1; resultId(outcome); }
    else if ((phase == READ || phase == WRITE) && transferIndex < (int)transfer.size() && now >= byteDue(transferIndex) + BYTE_US) overrun();
    // between commands the chip polls each drive's READY (every 2.048 ms at 4 MHz)
    if (phase == IDLE && now - lastPoll >= 2048) {
        lastPoll = now;
        for (int d = 0; d < 2; d++) {
            const bool r = ready(d);
            if (r == wasReady[(size_t)d]) continue;
            wasReady[(size_t)d] = r;
            // (the end of a seek not sensed yet is not lost to it)
            if (interrupts[(size_t)d] < 0 || !(interrupts[(size_t)d] & ST0_SE)) interrupts[(size_t)d] = 0xc0 | d | (r ? 0 : ST0_NR);
        }
    }
}

// RECALIBRATE / SEEK: the head steps a track every SRT, the drive busy until the end has been
// sensed. SEEK steps by the chip's own count (PCN); RECALIBRATE until the drive's track 0
// sensor, 77 steps at most (EC). A drive not ready: no step, the end at once.
void UPD765A::startSeek(int unit, bool recal, int target) {
    const int driveIndex = unit & 1;
    if (recal) target = 0;
    Seek& s = seeks[(size_t)driveIndex];
    s = Seek{};
    s.flag = true; s.recal = recal; s.st0 = ST0_SE | (unit & 7);
    const int away = recal ? -tracks[(size_t)driveIndex] : target - pcn[(size_t)driveIndex];
    s.steps = std::abs(away); s.direction = away < 0 ? -1 : 1;
    if (recal && s.steps > 77) { s.steps = 77; s.st0 |= ST0_AT | 0x10; }   // EC
    if (recal) pcn[(size_t)driveIndex] = 0;
    if (!ready(driveIndex)) { interrupts[(size_t)driveIndex] = s.st0 | ST0_AT | ST0_NR; return; }
    interrupts[(size_t)driveIndex] = -1;
    s.busy = true; s.startAt = now;
    s.doneAt = quickSpinUp ? now : now + (long long)s.steps * stepRateMs * 1000;   // instant: there at once
    if (traceFdc()) std::fprintf(stderr, "FDC            seek drive %d from %d to %d: %d steps, done at %lld\n",
                                 driveIndex, tracks[(size_t)driveIndex], target, s.steps, s.doneAt);
    machineSounds.steps(s.steps);
}

// The head's steps so far, one every SRT, and the end of the seek.
void UPD765A::stepSeek(int d) {
    Seek& s = seeks[(size_t)d];
    const long long stepUs = (long long)stepRateMs * 1000;
    const int due = now >= s.doneAt ? s.steps : std::min(s.steps, (int)((now - s.startAt) / stepUs));
    for (; s.moved < due; s.moved++) {
        tracks[(size_t)d] = std::clamp(tracks[(size_t)d] + s.direction, 0, lastTrack(d));
        if (!s.recal) pcn[(size_t)d] = (pcn[(size_t)d] + s.direction) & 0xff;
    }
    if (now < s.doneAt) return;
    s.busy = false;
    if (traceFdc()) std::fprintf(stderr, "FDC  %9lld seek drive %d done: on track %d\n", now, d, tracks[(size_t)d]);
    interrupts[(size_t)d] = s.st0 | (ready(d) ? 0 : ST0_AT | ST0_NR);
}
// A drive's track under a head. A one-sided disc is in a drive with one head, and the side
// signal goes nowhere there: both sides are that one.
std::shared_ptr<Track> UPD765A::sideOf(int driveIndex, int head) const {
    const std::shared_ptr<Disk>& disk0 = drives[(size_t)(driveIndex & 1)];
    const int trackNum = tracks[(size_t)(driveIndex & 1)];
    if (!disk0 || trackNum < 0 || trackNum >= (int)disk0->trackData.size()) return nullptr;
    const auto& cylinder = disk0->trackData[(size_t)trackNum];
    if (disk0->sides < 2) head = 0;
    return head < (int)cylinder.size() ? cylinder[(size_t)head] : nullptr;
}

int UPD765A::status() {
    int busy = (seeks[0].flag ? 1 : 0) | (seeks[1].flag ? 2 : 0);   // D0, D1: a seek not sensed yet
    if (phase == IDLE) return (now < commandBusyUntil ? 0x90 : 0x80) | busy;
    if (phase == COMMAND) return 0x90 | busy;
    if (phase == READ) return (transferIndex < (int)transfer.size() && now >= byteDue(transferIndex) ? 0xf0 : 0x70) | busy;
    if (phase == WRITE) return (transferIndex < (int)transfer.size() && now >= byteDue(transferIndex) ? 0xb0 : 0x30) | busy;
    if (phase == WAITING) return 0x30 | busy;
    return 0xd0 | busy;
}
int UPD765A::read(int port) {
    if (!(port & 1)) return status();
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
        if (result.empty()) {
            phase = IDLE; headLoadedUntil = now + (long long)headUnloadMs * 1000;
            if (stepAfterResultUnit >= 0) {
                // a seek not sensed yet follows the ID register to the next cylinder (fdc.h)
                const int unit = stepAfterResultUnit;
                stepAfterResultUnit = -1;
                startSeek(unit, false, stepAfterResultTarget);
            }
        }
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
        if (transferIndex < (int)transfer.size() && now >= byteDue(transferIndex)) writeTransfer(value);
        return;                                                  // not asked for yet: not taken
    }
    if (phase == IDLE) {
        command = value; params.clear(); phase = COMMAND;
        if (paramCount(value & 0x1f) == 0) execute();
        return;
    }
    if (phase == COMMAND) {
        params.push_back(value);
        if ((int)params.size() >= paramCount(command & 0x1f)) execute();
    }
}
// A unit's drive: DS1 is not connected, so units 2 and 3 are drives 0 and 1 again.
FdcDrive UPD765A::drive(int unit) {
    int driveIndex = unit & 1;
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
    phase = RESULT;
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
        const int span = 22 + 22 + 12 + 4 + (int)sizeOfN(paramOr(1, 2)) + 2 + gap;
        return transferRefs.empty() ? now : transferRefs[0].start + (long long)(146 + 16 + (index / 4) * span + index % 4) * BYTE_US;
    }
    int offset = 0;
    for (const TransferRef& ref : transferRefs) {
        if (index < offset + (int)ref.length) return ref.start + (long long)(index - offset) * BYTE_US;
        offset += (int)ref.length;
    }
    return transferRefs.empty() ? now : transferRefs.back().start + (long long)transferRefs.back().length * BYTE_US;
}

// A byte not taken (or given) before the next one is ready: OR, and the command ends there,
// its result naming the sector it was in.
void UPD765A::overrun() {
    Outcome o = outcome;
    o.st0 = (o.st0 & 7) | ST0_AT;
    o.st1 = (o.st1 & ~ST1_EN) | ST1_OR;
    int offset = 0;
    for (const TransferRef& ref : transferRefs) {
        if (transferIndex < offset + (int)ref.length) {
            if (ref.track) { o.c = ref.c; o.h = ref.h; o.r = ref.r; }
            break;
        }
        offset += (int)ref.length;
    }
    resultAt = -1;
    if (phase == WRITE && !formatting && !scanCondition) {
        transfer.resize((size_t)transferIndex);              // what came, the rest of the field zeros
        outcome = o;
        finishTransfer();
        return;
    }
    formatting = false; scanCondition = 0; transferRefs.clear();
    resultId(o);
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
    if (!ready(d.driveIndex) || !d.valid) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
    long long t = headReadyAt();
    if (!(command & 0x40)) { o.st0 |= ST0_AT; o.st1 |= ST1_MA; resultLater(o, nextIndex(t) + REVOLUTION_US); return; }   // FM: no marks
    if (write && d.disk->writeProtected) { o.st0 |= ST0_AT; o.st1 |= ST1_NW; resultId(o); return; }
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
            if (s.c == o.c && s.h == o.h && s.r == o.r && s.n == o.n && !idCrcBad(s)) {
                const long long at = nextId(places[i], t);
                if (found == track->sectors.size() || at < foundAt) { found = i; foundAt = at; }
            }
        }
        if (found == track->sectors.size()) {
            o.st0 |= ST0_AT; o.st1 |= ST1_ND;
            for (const Sector& s : track->sectors) {
                if (s.r == o.r && s.c != o.c) o.st2 |= ST2_WC | (s.c == 0xff ? ST2_BC : 0);
                if (s.c == o.c && s.h == o.h && s.r == o.r && s.n == o.n && idCrcBad(s)) o.st1 |= ST1_DE;
            }
            resultTime = nextIndex(t) + REVOLUTION_US;
            break;
        }
        const Sector& s = track->sectors[found];
        if (firstIdAt < 0) firstIdAt = foundAt;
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
    // The end of the cylinder with a seek on this drive not sensed yet: once the result has
    // been read, the head goes on to C + 1 (fdc.h).
    stepAfterResultUnit = -1;
    if ((o.st1 & ST1_EN) && !(o.st1 & ST1_ND) && seeks[(size_t)d.driveIndex].flag && !seeks[(size_t)d.driveIndex].busy) {
        stepAfterResultUnit = seeks[(size_t)d.driveIndex].st0 & 3;
        stepAfterResultTarget = (o.c + 1) & 0xff;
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
    if (!ready(d.driveIndex) || !d.valid) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
    long long t = nextIndex(headReadyAt());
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
        if (opcode == 0x08) std::fprintf(stderr, "FDC            (pending: A %02X, B %02X)\n", interrupts[0] & 0xff, interrupts[1] & 0xff);
    }
    if (opcode == 0x03) {
        // SPECIFY: SRT/HUT, HLT/ND -- the data sheet's times at 8 MHz, doubled at the CPC's 4
        const int srt = paramOr(0, 0) >> 4 & 15, hut = paramOr(0, 0) & 15, hlt = paramOr(1, 0) >> 1 & 0x7f;
        stepRateMs = (16 - srt) * 2;
        headUnloadMs = (hut ? hut : 16) * 16 * 2;
        headLoadMs = (hlt ? hlt : 128) * 2 * 2;
        phase = IDLE; return;
    }
    if (opcode == 0x08) {
        // SENSE INTERRUPT STATUS: with no interrupt pending it is an invalid command, one
        // byte of &80 (the data sheet; MAME's upd765).
        if (!interruptPending()) { result = { 0x80 }; phase = RESULT; return; }
        const size_t d = interrupts[0] >= 0 ? 0 : 1;
        const int st0 = interrupts[d];
        interrupts[d] = -1;
        if (st0 & ST0_SE) seeks[d].flag = false;                 // the drive is free now, not before
        result = { st0, pcn[d] };
        phase = RESULT;
        return;
    }
    if (opcode == 0x07 || opcode == 0x0f) {
        // RECALIBRATE / SEEK (startSeek)
        startSeek(paramOr(0, 0), opcode == 0x07, paramOr(1, 0) & 0xff);
        // CB is still seen some 35 us after the last byte (recal_nr reads &90 then); the exact
        // time is not measured
        commandBusyUntil = now + 48;
        phase = IDLE;
        return;
    }
    if (opcode == 0x04) {
        // SENSE DRIVE STATUS: ST3. Track 0 is the head's own sensor, disc or not.
        int driveIndex = paramOr(0, 0) & 1;
        std::shared_ptr<Disk> disk0 = drives[driveIndex];
        int st3 = (paramOr(0, 0) & 7) | (tracks[driveIndex] == 0 ? 0x10 : 0);
        if (disk0) {
            if (ready(driveIndex)) st3 |= 0x20;
            st3 |= (disk0->sides > 1 ? 8 : 0) | (disk0->writeProtected ? 0x40 : 0);
        }
        result = { st3 }; phase = RESULT; return;
    }
    if (opcode == 0x0a) {
        // READ ID: the next ID field to pass the head, when it has.
        const int unit = paramOr(0, 0);
        FdcDrive dd = drive(unit);
        Outcome o;
        o.st0 = unit & 7;
        o.c = regC; o.h = regH; o.r = regR; o.n = regN;
        if (!ready(dd.driveIndex) || !dd.valid) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
        const long long t = headReadyAt();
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
        if (!sector) { o.st0 |= ST0_AT; o.st1 |= ST1_MA | ST1_DE | ST1_ND; resultLater(o, nextIndex(t) + REVOLUTION_US); return; }
        o.c = sector->c; o.h = sector->h; o.r = sector->r; o.n = sector->n;
        resultLater(o, best);
        return;
    }
    if (opcode == 0x0d) {
        // FORMAT TRACK (N, SC, GPL, D): from the index the CPU gives SC IDs, one as each
        // sector's place comes round; the track becomes those sectors filled with D -- an
        // unformatted track or one past the image's end too. It ends at the next index.
        const int unit = paramOr(0, 0);
        FdcDrive dd = drive(unit);
        Outcome o;
        o.st0 = unit & 7;
        // its result: C as it was, H = 4, R the sectors written, N the command's (format1,
        // format_nr: the real chip's answers; the data sheet gives them no meaning)
        o.c = regC; o.h = 4; o.r = 0; o.n = paramOr(1, 0);
        if (!ready(dd.driveIndex) || !dd.valid) { o.st0 |= ST0_AT | ST0_NR; resultId(o); return; }
        if (dd.disk->writeProtected) { o.st0 |= ST0_AT; o.st1 |= ST1_NW; resultId(o); return; }
        const long long index = nextIndex(headReadyAt());
        if (!(command & 0x40)) { o.st0 |= ST0_AT; o.st1 |= ST1_MA; resultLater(o, index + REVOLUTION_US); return; }
        if (!dd.track) {
            Disk& disk = *dd.disk;
            if ((int)disk.trackData.size() <= dd.trackNum) disk.trackData.resize((size_t)dd.trackNum + 1);
            for (auto& cyl : disk.trackData) if ((int)cyl.size() < disk.sides) cyl.resize((size_t)disk.sides);
            disk.tracks = std::max(disk.tracks, dd.trackNum + 1);
            auto t = std::make_shared<Track>();
            const int side = disk.sides < 2 ? 0 : dd.head;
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
    if (opcode == 0x02) { readTrack(); return; }
    if (opcode == 0x05 || opcode == 0x06 || opcode == 0x09 || opcode == 0x0c || opcode == 0x11 || opcode == 0x19 || opcode == 0x1d) {
        sectorCommand(opcode);
        return;
    }
    result = { 0x80 }; phase = RESULT;                           // invalid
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
        const int sizeCode = paramOr(1, 0) & 7, gap = paramOr(3, 0x4e), filler = paramOr(4, 0);
        for (int offset = 0; offset + 3 < (int)transfer.size(); offset += 4) {
            Bytes data(sizeOfN(paramOr(1, 0)), (uint8_t)filler);      // the command's N, not the ID's
            Sector s; s.c = transfer[offset]; s.h = transfer[offset + 1]; s.r = transfer[offset + 2]; s.n = transfer[offset + 3];
            s.st1 = 0; s.st2 = 0; s.data = { data }; s.weakIndex = 0;
            sectors.push_back(s);
        }
        formatTrack->sectors = sectors;
        formatTrack->sizeCode = sizeCode;
        formatTrack->gap3 = gap;
        formatTrack->filler = filler;
        formatTrack->lengthBytes = 0;                        // laid out afresh: the standard layout now
        formatting = false;
        transferRefs.clear();
        int fDrive = paramOr(0, 0) & 1;
        std::shared_ptr<Disk> fDisk = drives[fDrive];
        if (fDisk) {
            fDisk->modified = true;
            if (onDiskModified) onDiskModified(fDisk, fDrive);
        }
        Outcome o = outcome;
        o.r = (int)sectors.size();
        resultLater(o, resultAt);                                // the next index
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
        int driveIndex = paramOr(0, 0) & 1;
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
