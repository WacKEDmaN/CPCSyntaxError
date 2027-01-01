// CPCSyntaxError — Yamaha V9990 E-VDP-III. See v9990.h; page numbers are the manual's.
#include "v9990_core.h"
#include <cstring>
#if defined(UB_DEVICE) && UB_DEVICE
#include "ub_port.h"                 // (UB_LOW, UB_ENGINE_SYM)
#define UB_RAM __attribute__((section(".time_critical.v9990")))
// (and no loop turned into a call to the library's memset/memcpy: those run from flash)
#define UB_NOLIB __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define UB_RAM
#define UB_NOLIB
#ifndef UB_ENGINE_SYM
#define UB_ROWS(order)
#define UB_ENGINE_SYM
#define UB_LOW(name)
#endif
#endif

namespace UB_V9990_NS {

static const int VRAM_MASK = V9990_VRAM_SIZE - 1;
// P#6 / R#9 (p.76, p.82)
static const int IRQ_VI = 0x01, IRQ_HI = 0x02, IRQ_CE = 0x04;
// P#5 (p.76)
static const int STATUS_TR = 0x80, STATUS_VR = 0x40, STATUS_HR = 0x20, STATUS_BD = 0x10;
static const int STATUS_MCS = 0x04, STATUS_EO = 0x02, STATUS_CE = 0x01;
// R#44 (p.52)
static const int ARG_DIY = 0x08, ARG_DIX = 0x04, ARG_NEQ = 0x02, ARG_MAJ = 0x01;

// 12.2 (p.80-85): the bits each register holds. A bit the manual shows as 0 cannot be set
// -- except where the Powergraph notes found more: R#7, R#15, R#26 and R#27 hold all eight,
// R#9 &87, R#22 &C1, R#25 &CF.
static const uint8_t REG_MASK[29] = {
    0xff, 0xff, 0x87,           // R#0-2  VRAM write address (R#2: CVWAIH + A18-16)
    0xff, 0xff, 0x87,           // R#3-5  VRAM read address
    0xff, 0xff, 0xff,           // R#6-8  screen mode, control
    0x87, 0xff, 0x83, 0x0f,     // R#9-12 interrupt
    0xff, 0xff, 0xff, 0xff,     // R#13-16 palette control/pointer, back drop, adjust
    0xff, 0xdf, 0x07, 0xff,     // R#17-20 scroll A
    0xff, 0xc1, 0x07, 0x3f,     // R#21-24 scroll B
    0xcf, 0xff, 0xff, 0x0f,     // R#25-28 SGBA, LCD, priority, sprite palette
};

static int expand5(int v) { v &= 31; return v << 3 | v >> 2; }
static uint32_t rgb5(int r, int g, int b) {
    return 0xff000000u | (uint32_t)expand5(b) << 16 | (uint32_t)expand5(g) << 8 | (uint32_t)expand5(r);
}
static int clamp31(int v) { return v < 0 ? 0 : v > 31 ? 31 : v; }

int v9990TransformBx(int address) {
    address &= VRAM_MASK;
    return (address & 1) << 18 | (address & 0x7fffe) >> 1;
}

const char* v9990ModeName(V9990Mode m) {
    static const char* names[] = { "P1", "P2", "B0", "B1", "B2", "B3", "B4", "B5", "B6", "B7", "stand-by" };
    return names[(int)m];
}

// 11.2 (p.53): WC for the bit with (SC, DC) = (0,0) is L00, (0,1) L01, (1,0) L10, (1,1) L11.
static int logicalOp(int op, int source, int dest, int mask) {
    int out = 0;
    if (op & 8) out |= source & dest;
    if (op & 4) out |= source & ~dest;
    if (op & 2) out |= ~source & dest;
    if (op & 1) out |= ~source & ~dest;
    return out & mask;
}

V9990::V9990() {
    vram.assign(V9990_VRAM_SIZE, 0);
    // DRAM at power-on is not blank; the familiar stripes of a real board.
    for (int base = 0; base < (int)vram.size(); base += 1024)
        for (int a = base + 512; a < base + 1024; a++) vram[a] = 0xff;
    reset();
}

void V9990::setEnabled(bool on) { enabled = on; }

void V9990::reset() {
    registers.fill(0);
    palette.fill(0);
    regSelect = 0;
    readBuffer = 0;
    systemReset = false;
    mcs = false;
    outputControl = 0;
    outputControlWritten = false;
    pendingIrq = 0;
    commandStatus = 0;
    borderX = 0;
    pointerX = pointerY = pointHighByte = lmmvHighByte = 0;
    engine = Engine{};
    field = 0;
    line = 0;
    lineStartUs = nowUs;
    hiFiredThisLine = false;
    raster = rasterFor(mode(), 0);
    rasterMode = mode();
    latchFieldScroll();
#if UB_V9990_PICTURE
    work.width = raster.visibleDots();
    work.height = raster.visibleLines();
    work.pixels.assign((size_t)work.width * work.height, 0xff000000u);
    work.ys.assign((size_t)work.width * work.height, 0);
    work.mode = mode();
    shown = work;
#endif
}

bool V9990::handlesPort(int port) const {
    return enabled && (port & 0xfff0) == V9990_CPC_PORT_BASE;
}

// ============================================================== modes and raster
UB_RAM V9990Mode V9990::mode() const {
    const int r6 = registers[6], r7 = registers[7];
    switch (r6 >> 6) {                     // DSPM (p.80)
        case 0: return V9990Mode::P1;
        case 1: return V9990Mode::P2;
        case 3: return V9990Mode::Standby;
        default: break;
    }
    // HSCN picks the high-scan modes whatever DCKM says -- the manual's own sample code
    // (p.110) sets DCKM=3 for them, a value R#6's table does not list.
    if (r7 & 0x01) return (r7 & 0x40) ? V9990Mode::B6 : V9990Mode::B5;
    switch ((r6 >> 4) & 3) {               // DCKM with P#7 MCS (p.80, table 8.3 p.17)
        case 0: return mcs ? V9990Mode::B0 : V9990Mode::B1;
        case 1: return mcs ? V9990Mode::B2 : V9990Mode::B3;
        default: return mcs ? V9990Mode::B4 : V9990Mode::B7;
    }
}

V9990Raster V9990::rasterFor(V9990Mode m, int fieldIndex) const {
    V9990Raster r;
    const int r7 = registers[7];
    const bool pal = r7 & 0x08, sm = r7 & 0x10, sm1 = r7 & 0x20, interlace = r7 & 0x02;
    if (m == V9990Mode::B5) {              // 13.3.12 high scan, 400 lines
        r.clockMHz = 21.47727; r.lineClocks = 848; r.hsync = 64; r.leftErase = 80;
        r.leftBorder = 0; r.display = 640; r.rightBorder = 0; r.clocksPerDot = 1;
        r.topBorder = 0; r.displayLines = 400; r.bottomBorder = 0; r.totalLines = 440;
        return r;
    }
    if (m == V9990Mode::B6) {              // 480 lines on the 25.175 MHz clock
        r.clockMHz = 25.175; r.lineClocks = 800; r.hsync = 96; r.leftErase = 48;
        r.leftBorder = 0; r.display = 640; r.rightBorder = 0; r.clocksPerDot = 1;
        r.topBorder = 0; r.displayLines = 480; r.bottomBorder = 0; r.totalLines = 525;
        return r;
    }
    const bool mckin = m == V9990Mode::B0 || m == V9990Mode::B2 || m == V9990Mode::B4;
    if (mckin) {                           // "when using 14MHz": 912 clocks, no borders
        r.clockMHz = 14.31818; r.lineClocks = sm ? 910 : 912; r.hsync = 68; r.leftErase = sm ? 54 : 56;
        r.leftBorder = 0; r.display = 768; r.rightBorder = 0;
        r.clocksPerDot = m == V9990Mode::B0 ? 4 : m == V9990Mode::B2 ? 2 : 1;
    } else {                               // "when using 21MHz": 1368 clocks
        r.clockMHz = 21.47727; r.lineClocks = sm ? 1365 : 1368; r.hsync = 100; r.leftErase = sm ? 97 : 100;
        r.leftBorder = 56; r.display = 1024; r.rightBorder = 56;
        r.clocksPerDot = (m == V9990Mode::P2 || m == V9990Mode::B3) ? 2 : m == V9990Mode::B7 ? 1 : 4;
    }
    // 13.3.13 (p.103). Interlace: 312.5 / 262.5 lines a field, as 313+312 / 263+262.
    if (pal) {
        r.topBorder = 41; r.displayLines = 212; r.bottomBorder = 37;
        r.totalLines = interlace ? (fieldIndex ? 312 : 313) : 313;
    } else {
        r.topBorder = 14; r.displayLines = 212; r.bottomBorder = 14;
        r.totalLines = interlace ? (fieldIndex ? 262 : 263) : (sm1 ? 263 : 262);
    }
    // "The border period becomes the display period during over-scan" (B0, B2, B4).
    if (mckin) {
        r.displayLines += r.topBorder + r.bottomBorder;
        r.topBorder = r.bottomBorder = 0;
    }
    return r;
}

void V9990::advanceTo(long long cpcCycles) {
    if (quick && enabled && cpcCycles <= (long long)(nowUs * 4.0)) return;   // (the card's port accesses: the raster is core 0's)
    const double target = cpcCycles / 4.0;
    if (!enabled) { nowUs = lineStartUs = target; return; }
    if (target <= nowUs) return;
    // Plugged in (or the machine held) for a long while: pick the raster up where it is
    // rather than draw every field that went by.
    if (target - lineStartUs > 250000.0) { runEngine(target); lineStartUs = target; line = 0; hiFiredThisLine = false; }
    for (;;) {
        // HI (p.82-83): at IX x 64 master clocks from the display start of line IL (lines
        // counted from the display start line), or of every line with IEHM.
        if (!hiFiredThisLine) {
            const int il = registers[10] | (registers[11] & 3) << 8;
            const bool everyLine = registers[11] & 0x80;
            if (everyLine || line - raster.topBorder == il) {
                const double at = lineStartUs + (raster.displayStartClocks() + 64 * (registers[12] & 15)) / raster.clockMHz;
                if (target >= at) { raise(IRQ_HI); hiFiredThisLine = true; }
            }
        }
        const double end = lineStartUs + raster.lineUs();
        if (target < end) break;
        runEngine(end);                    // the commands' dots up to the line about to be drawn
        lineStartUs = end;
        line += 1;
        hiFiredThisLine = false;
        if (line >= raster.totalLines) endField();
        beginLine();
    }
    runEngine(target);
    nowUs = target;
}

void V9990::beginLine() {
    // VI (p.76): "vertical display period completion" -- the first line after it.
    if (line == raster.topBorder + raster.displayLines) raise(IRQ_VI);
    if (line < raster.visibleLines()) drawLine(line);
}

void V9990::latchFieldScroll() {
    if (!externalScrollLatch) { applyQueuedScroll(); scrollAYHigh = registers[18]; }
    scrollBYHigh = registers[22];
    if (scrollALineBase != raster.topBorder || scrollBLineBase != raster.topBorder) pictureMoved = true;
    scrollALineBase = scrollBLineBase = raster.topBorder;
    fieldDisplayOn = registers[8] & 0x80;
}

void V9990::endField() {
#if UB_V9990_PICTURE
    shown.width = work.width;
    shown.height = work.height;
    shown.pixels = work.pixels;
    shown.ys = work.ys;
    shown.mode = work.mode;
    shown.fields += 1;
    shown.startUs = (raster.hsync + raster.leftErase) / raster.clockMHz;
    shown.spanUs = (double)raster.visibleDots() * raster.clocksPerDot / raster.clockMHz;
    shown.lines = raster.visibleLines();
#endif
    const bool interlace = registers[7] & 0x02;
    field = interlace ? field ^ 1 : 0;
    fieldsDone++;
    line = 0;
    const V9990Mode m = mode();
    const int dotsWere = raster.visibleDots(), linesWere = raster.visibleLines();
    raster = rasterFor(m, field);
    if (m != rasterMode || raster.visibleDots() != dotsWere || raster.visibleLines() != linesWere) pictureMoved = true;
    rasterMode = m;
    latchFieldScroll();
#if UB_V9990_PICTURE
    const int w = raster.visibleDots(), h = raster.visibleLines() * (interlace ? 2 : 1);
    if (w != work.width || h != work.height) {
        work.width = w; work.height = h;
        work.pixels.assign((size_t)w * h, 0xff000000u);
        work.ys.assign((size_t)w * h, 0);
    }
    work.mode = m;
#endif
}

int V9990::readStatus() const {
    const double clocks = (nowUs - lineStartUs) * raster.clockMHz;
    const int start = raster.displayStartClocks();
    const bool hr = !(clocks >= start && clocks < start + raster.display);
    const int displayLine = line - raster.topBorder;
    const bool vr = !(displayLine >= 0 && displayLine < raster.displayLines);
    const bool eo = (registers[7] & 0x02) && field == 1;
    return (commandStatus & (STATUS_TR | STATUS_BD | STATUS_CE)) | (vr ? STATUS_VR : 0) | (hr ? STATUS_HR : 0)
         | (mcs ? STATUS_MCS : 0) | (eo ? STATUS_EO : 0);
}

// ============================================================== ports (12.1)
UB_RAM int V9990::vramAddress(int base) const {
    return (registers[base] | registers[base + 1] << 8 | (registers[base + 2] & 7) << 16) & VRAM_MASK;
}
UB_RAM void V9990::setVramAddress(int base, int address) {
    address &= VRAM_MASK;
    registers[base] = (uint8_t)address;
    registers[base + 1] = (uint8_t)(address >> 8);
    registers[base + 2] = (uint8_t)((registers[base + 2] & 0x80) | (address >> 16 & 7));
}
// The CPU's view of VRAM (10.1.16 p.33, 10.2.14 p.38, 10.11 p.47).
int V9990::mapCpuAddress(int address) const {
    address &= VRAM_MASK;
    switch (mode()) {
        case V9990Mode::P1: return address;                    // upper bit picks VRAM0/1
        case V9990Mode::P2:
            if (address < 0x78000) return v9990TransformBx(address);   // PGT: lowest bit
            if (address < 0x7c000) return address - 0x3c000;           // SPAT: VRAM0
            return address;                                            // PNT: VRAM1
        default: return v9990TransformBx(address);
    }
}

int V9990::readPort(int port, long long cpcCycles) {
    if (!handlesPort(port)) return 0xff;
    advanceTo(cpcCycles);
    const int id = port & 15;
    // Powergraph notes: with the reset held, status and the flags still read and P#1
    // reads 0; the rest is the data bus. (P#0 holds /WAIT and hangs the CPC: not modelled.)
    if (systemReset) return id == 5 ? readStatus() : id == 6 ? pendingIrq & 7 : id == 1 ? 0 : 0xff;
    switch (id) {
        case 0: {                          // 7.2: the byte prepared, then the next prepared
            // Powergraph notes: a one-byte buffer -- the read returns it and refills it from
            // the address R#3-5 hold now, so after a write of R#3 or R#4 alone the first
            // read is still the old address's byte.
            const int value = readBuffer;
            const int address = vramAddress(3);
            readBuffer = loadVram(mapCpuAddress(address));
            if (!(registers[5] & 0x80)) setVramAddress(3, address + 1);
            return value;
        }
        case 1: {                          // PLTAIH (R#13 b4) holds the pointer on a read only
            // Powergraph notes: with R#14's counter at 3 a read is 0 and a write ignored
            const int value = (registers[14] & 3) == 3 ? 0 : palette[registers[14]];
            if (!(registers[13] & 0x10)) advancePalettePointer();
            return value;
        }
        case 2: return readCommandData();
        case 3: {
            const int value = readRegister(regSelect & 63);
            if (!(regSelect & 0x40)) regSelect = (regSelect & 0xc0) | ((regSelect + 1) & 63);
            return value;
        }
        case 5: return readStatus();
        case 6: return pendingIrq & 7;
        case 15: return outputControl;
        default: return 0xff;              // P#4, P#7 write-only; no kanji ROM on the GFX9000
    }
}

int V9990::peekPort(int port) const {
    if (!handlesPort(port)) return 0xff;
    const int id = port & 15;
    if (systemReset) return id == 5 ? readStatus() : id == 6 ? pendingIrq & 7 : id == 1 ? 0 : 0xff;
    switch (id) {
        case 0: return readBuffer;
        case 1: return (registers[14] & 3) == 3 ? 0 : palette[registers[14]];
        case 2: {                          // LMCM / POINT: the next byte, once it is made
            const Engine& e = engine;
            if (e.op != 3 && e.op != 13) return 0xff;
            return e.out.empty() ? 0xff : e.out.front();
        }
        case 3: return readRegister(regSelect & 63);
        case 5: return readStatus();
        case 6: return pendingIrq & 7;
        case 15: return outputControl;
        default: return 0xff;
    }
}

bool V9990::writePort(int port, int value, long long cpcCycles) {
    if (!handlesPort(port)) return false;
    advanceTo(cpcCycles);
    value &= 0xff;
    const int id = port & 15;
    if (id == 7) {                         // P#7 (p.76)
        mcs = value & 1;
        const bool srs = value & 2;
        if (srs && !systemReset) {         // "all ports except this one in power ON reset state"
            registers.fill(0); regSelect = 0; pendingIrq = 0; commandStatus = 0;
            engine = Engine{};
            pointerX = pointerY = 0;
        }
        systemReset = srs;
        return true;
    }
    if (systemReset) return true;
    switch (id) {
        case 0: {
            const int address = vramAddress(0);
            storeVram(mapCpuAddress(address), value);
            if (!(registers[2] & 0x80)) setVramAddress(0, address + 1);
            break;
        }
        case 1: {                          // 7.3 / p.75: R: YS + 5 bits, G and B 5 bits
            const int pointer = registers[14];
            if ((pointer & 3) != 3) palette[pointer] = (uint8_t)(value & ((pointer & 3) == 0 ? 0x9f : 0x1f));
            advancePalettePointer();       // a write always advances (PLTAIH is for read-out)
            break;
        }
        case 2: writeCommandData(value); break;
        case 3:
            writeRegister(regSelect & 63, value);
            if (!(regSelect & 0x80)) regSelect = (regSelect & 0xc0) | ((regSelect + 1) & 63);
            break;
        case 4: regSelect = value; break;
        case 6: __atomic_fetch_and(&pendingIrq, ~value, __ATOMIC_SEQ_CST); break;   // "By writing 1, the related bit flag is reset"
        case 15: outputControl = value; outputControlWritten = true; break;
        default: break;
    }
    return true;
}

// The card's port accesses, from its bus core: no time to move on, and only what the CPC may do thousands of times a second is
// done here, the rest as above. What they return: the read ports (a bit each) whose bytes are others now, b16 the interrupt line
#define CHANGED_ALL 0x1ffff
#define CHANGED_COMMAND (1 << 2 | 1 << 5 | 1 << 6 | 1 << 16)
UB_RAM int V9990::portWrite(int id, int value) {
    if (systemReset || id == 7) { writePort(V9990_CPC_PORT_BASE | id, value, 0); return CHANGED_ALL; }
    if (id == 3) {
        const int index = regSelect & 63;
        int changed = 1 << 3;
        if (index >= 32 && index <= 52) {
            registers[index] = (uint8_t)value;
            if (index == 38 || index == 39) pointerY = destY();
            if (index == 52) { startCommand(value); changed |= CHANGED_COMMAND; }
        } else { writeRegister(index, value); changed = CHANGED_ALL; }
        if (!(regSelect & 0x80)) regSelect = (regSelect & 0xc0) | ((regSelect + 1) & 63);
        return changed;
    }
    if (id == 4) { regSelect = value; return 1 << 3; }
    if (id == 2) { const int fast = dataFast(value); if (fast) return fast > 1 ? CHANGED_COMMAND : 0; writeCommandData(value); return CHANGED_COMMAND; }
    if (id == 0) engine.keptAt[0] = engine.keptAt[1] = nullptr;     // (nextOut's)
    if (id == 0 && (registers[8] & 2) && registers[6] >= 0x80) {    // (a bit-map mode with all of VRAM)
        const int address = vramAddress(0);
        vram[(size_t)((address & 1) << 18 | address >> 1)] = (uint8_t)value;
        if (!(registers[2] & 0x80)) setVramAddress(0, address + 1);
        return 0;
    }
    writePort(V9990_CPC_PORT_BASE | id, value, 0);
    return CHANGED_ALL;
}

UB_RAM int V9990::portRead(int id) {
    if (id >= 4 || systemReset) return 0;
    if (id == 2) { readCommandData(); return CHANGED_COMMAND; }
    readPort(V9990_CPC_PORT_BASE | id, 0);
    return 1 << id;
}

UB_RAM int V9990::readRegister(int index) const {
    index &= 63;
    if (index <= 5 || index == 13 || index == 14 || index == 28 || (index >= 29 && index <= 52) || index > 54) return 0xff;
    if (index == 53) return borderX & 0xff;
    if (index == 54) return borderX >> 8 & 7;
    return registers[index];
}

void V9990::writeRegister(int index, int value) {
    index &= 63;
    if (index >= 53 || (index >= 29 && index <= 31)) return;
    if (index < 29) value &= REG_MASK[index];
    registers[index] = (uint8_t)value;
    // (not with externalScrollLatch: the card's HDMI picture isn't drawn in step with this raster, and took
    // the shift, meant for the rest of one field, for a whole picture)
    if ((index == 17 || index == 21) && fieldDisplayOn && !externalScrollLatch) (index == 17 ? scrollALineBase : scrollBLineBase) = line;
    if (index == 38 || index == 39) pointerY = destY();
    if (index == 5) {                      // p.75: prepared on R#5 (and the address moves on)
        const int address = vramAddress(3);
        readBuffer = loadVram(mapCpuAddress(address));
        if (!(registers[5] & 0x80)) setVramAddress(3, address + 1);
    }
    if (index == 52) startCommand(value);
}

// R#14's low two bits count R, G, B (p.83) and then move on to the next colour.
void V9990::advancePalettePointer() {
    const int pointer = registers[14];
    registers[14] = (uint8_t)((pointer & 3) >= 2 ? (pointer & 0xfc) + 4 : pointer + 1);
}

uint32_t V9990::paletteColour(int index) const {
    const int at = (index & 63) << 2;
    const uint32_t c = rgb5(palette[at], palette[at + 1], palette[at + 2]);
    return (palette[at] & 0x80) ? c & 0x00ffffffu : c;   // YS: alpha 0 until drawLine files it
}

// ============================================================== image space
// R#6 CLRM. Powergraph notes: in P1/P2 too the commands plot dots of this depth (the
// pattern display itself is always 4 bits a dot), on lines laid out for 4 bits a dot.
UB_RAM int V9990::bitsPerDot() const {
    return 2 << (registers[6] & 3);
}
UB_RAM int V9990::imageWidth() const {
    const V9990Mode m = mode();
    if (m == V9990Mode::P1) return 256;    // 10.1.12: PGT laid out 256 dots wide
    if (m == V9990Mode::P2) return 512;    // 10.2.10: 512 dots wide
    return 256 << ((registers[6] >> 2) & 3);
}
// Powergraph notes: the VRAM's bytes over a line's -- P1 256 dots and P2 512 at 4 bits a
// dot whatever R#6 says, the bit-map modes R#6's width and depth.
UB_RAM int V9990::imageHeight() const {
    const V9990Mode m = mode();
    if (m == V9990Mode::P1) return vramBytes() / 128;
    if (m == V9990Mode::P2) return vramBytes() / 256;
    return vramBytes() * 8 / (imageWidth() * bitsPerDot());
}

UB_RAM int V9990::vramBytes() const {
    const int vsl = registers[8] & 3;
    return vsl == 0 ? 0x20000 : vsl == 1 ? 0x40000 : 0x80000;
}

void V9990::storeVram(int physical, int value) {
    const int bank = physical & 0x40000, span = vramBytes() / 2;
    for (int o = physical & (span - 1); o < 0x40000; o += span) vram[(size_t)(bank | o)] = (uint8_t)value;
}

int V9990::loadVram(int physical) const {
    return vram[(size_t)((physical & 0x40000) | (physical & (vramBytes() / 2 - 1)))];
}

// Powergraph notes (PSET, BMLX, LMMC): X and Y are masked by the image space; a line is
// 128 bytes in P1 and 256 in P2, the bit-map modes' R#6's width at its depth. The logical
// address then goes to the physical as the CPU's does (P1: the same).
// P1's two layers: 11.2 (p.51) "screen A is selected at DX9=0 and screen B at DX9=1", and
// the notes found Y 2048 on (address bit 18) is layer B too -- either picks layer B. (0.2.4
// and 0.2.5 took DX9 as masked away with the rest of X: a program drawing layer B the
// manual's way drew into layer A, its two layers mixed -- a user's report.)
int V9990::dotLogical(int x, int y) const {
    const V9990Mode m = mode();
    const int bpp = bitsPerDot(), w = imageWidth();
    if (m == V9990Mode::P1) {
        const int layerB = ((x >> 9) & 1) | ((y >> 11) & 1);
        y &= std::min(imageHeight(), 2048) - 1;
        return (layerB << 18 | (y * 128 + (x & 255) * bpp / 8)) & VRAM_MASK;
    }
    const int lineBytes = m == V9990Mode::P2 ? 256 : w * bpp / 8;
    x &= w - 1;
    y &= imageHeight() - 1;
    return (y * lineBytes + x * bpp / 8) & VRAM_MASK;
}

int V9990::dotAddress(int x, int y) const { return mapCpuAddress(dotLogical(x, y)); }

int V9990::getDot(int x, int y) const {
    const int a = dotAddress(x, y), bpp = bitsPerDot();
    if (bpp == 16) return vram[a] | vram[mapCpuAddress(dotLogical(x, y) + 1)] << 8;   // bit-map: the odd byte in VRAM1
    const int v = vram[a];
    if (bpp == 8) return v;
    if (bpp == 4) return (x & 1) ? v & 15 : v >> 4;
    return v >> (6 - 2 * (x & 3)) & 3;
}

UB_RAM bool V9990::bitmapLayout(int* bpp, int* width, int* height) const {
    const V9990Mode m = mode();
    if (m == V9990Mode::P1 || m == V9990Mode::P2 || m == V9990Mode::Standby || vramBytes() != 0x80000) return false;
    *bpp = bitsPerDot(); *width = imageWidth(); *height = imageHeight();
    return true;
}

// The Ultraboost coprocessor draws plain dots into the image space (not a V9990 command).
void V9990::putDotPlain(int x, int y, int value) {
    const int bpp = bitsPerDot();
    const int a = dotAddress(x, y);
    if (bpp == 16) {
        storeVram(a, value & 0xff);
        storeVram(mapCpuAddress(dotLogical(x, y) + 1), value >> 8 & 0xff);
        return;
    }
    int shift = 0, dotMask = 0xff;
    if (bpp == 4) { shift = (x & 1) ? 0 : 4; dotMask = 15 << shift; }
    else if (bpp == 2) { shift = 6 - 2 * (x & 3); dotMask = 3 << shift; }
    storeVram(a, (vram[a] & ~dotMask) | ((value << shift) & dotMask));
}

void V9990::setDot(int x, int y, int source) {
    const int bpp = bitsPerDot();
    const int all = bpp == 16 ? 0xffff : (1 << bpp) - 1;
    source &= all;
    if ((registers[45] & 0x10) && source == 0) return;          // TP
    const int result = logicalOp(registers[45] & 15, source, getDot(x, y), all);
    const int a = dotAddress(x, y);
    // WM7-0 guard VRAM0 and WM15-8 VRAM1, bit for bit (p.53)
    if (bpp == 16) {
        const int hi = mapCpuAddress(dotLogical(x, y) + 1);
        const int wmLo = (a & 0x40000) ? registers[47] : registers[46], wmHi = (hi & 0x40000) ? registers[47] : registers[46];
        storeVram(a, (vram[a] & ~wmLo) | (result & wmLo));
        storeVram(hi, (vram[hi] & ~wmHi) | ((result >> 8) & wmHi));
        return;
    }
    const int wm = (a & 0x40000) ? registers[47] : registers[46];
    int shift = 0, dotMask = 0xff;
    if (bpp == 4) { shift = (x & 1) ? 0 : 4; dotMask = 15 << shift; }
    else if (bpp == 2) { shift = 6 - 2 * (x & 3); dotMask = 3 << shift; }
    const int mask = dotMask & wm;
    storeVram(a, (vram[a] & ~mask) | ((result << shift) & mask));
}

// FC/BC (p.53): "Correspondence with VRAM bit position is the same as write mask" -- a dot
// takes the bits of the colour register that sit where the dot sits in its byte.
int V9990::fontColourAt(int x, int y, bool foreground) const {
    const int fc = wordAt(foreground ? 48 : 50);
    const int bpp = bitsPerDot();
    if (bpp == 16) return fc;
    const int byte = (dotAddress(x, y) & 0x40000) ? fc >> 8 : fc & 0xff;
    if (bpp == 8) return byte;
    if (bpp == 4) return (x & 1) ? byte & 15 : byte >> 4;
    return byte >> (6 - 2 * (x & 3)) & 3;
}

// ============================================================== the picture
// R#17/18 (p.84): display start line SCAY; R512/R256 roll the displayed page by 512 or
// 256 lines, else by the image size.
UB_RAM int V9990::scrolledY(int displayY, int scrollY, int imageLines) const {
    int roll = imageLines - 1;
    switch (registers[18] >> 6) { case 1: roll = 255; break; case 2: roll = 511; break; case 3: roll = 255; break; default: break; }
    roll &= imageLines - 1;
    return ((scrollY & ~roll) + ((displayY + scrollY) & roll)) & (imageLines - 1);
}

void V9990::drawLine(int visibleLine) {
#if !UB_V9990_PICTURE
    (void)visibleLine;              // the card draws a line when DVI needs it (renderLine)
#else
    const bool interlace = registers[7] & 0x02;
    const int row = interlace ? visibleLine * 2 + field : visibleLine;
    if (row >= work.height) return;
    uint32_t* out = &work.pixels[(size_t)row * work.width];
    drawLineColours(visibleLine, out);
    // File the YS bits: R#8 YSE turns the system on (Video9000 manual p.14); the
    // high-scan modes cannot be superimposed (p.18).
    const V9990Mode m = mode();
    const bool yse = (registers[8] & 0x20) && m != V9990Mode::B5 && m != V9990Mode::B6;
    uint8_t* ys = &work.ys[(size_t)row * work.width];
    for (int c = 0; c < work.width; c++) {
        ys[c] = yse && !(out[c] >> 24);
        out[c] |= 0xff000000u;
    }
#endif
}

void V9990::drawLineColours(int visibleLine, uint32_t* out) {
    const bool interlace = registers[7] & 0x02;
    const V9990Mode m = mode();
    if (m == V9990Mode::Standby || systemReset) { std::fill(out, out + raster.visibleDots(), 0xff000000u); return; }
    const uint32_t backdrop = paletteColour(registers[15]);
    std::fill(out, out + raster.visibleDots(), backdrop);
    if (!(registers[8] & 0x80)) return;                 // DISP=0: back drop all over
    // R#16 (p.84): 0 standard, 1..7 up/left, 8..15 down/right; horizontally in units of
    // 4 master clocks (P1/B1 1 dot, P2/B2/B3 2, B4-B6 4).
    const int adjH = registers[16] & 15, adjV = registers[16] >> 4;
    const int shiftH = adjH < 8 ? adjH : adjH - 16, shiftV = adjV < 8 ? adjV : adjV - 16;
    const int displayY = visibleLine - raster.topBorder + shiftV;
    // each layer's row count (see scrollALineBase): the display line, unless restarted
    const int rowA = visibleLine - scrollALineBase + shiftV, rowB = visibleLine - scrollBLineBase + shiftV;
    if (displayY < 0 || displayY >= raster.displayLines) return;
    const int shiftDots = 4 * shiftH / raster.clocksPerDot;
    const int dots = raster.dots(), border = raster.borderDots();
    const int first = std::max(0, border - shiftDots), last = std::min(raster.visibleDots(), border - shiftDots + dots);
    if (m == V9990Mode::P1 || m == V9990Mode::P2) {
        const bool sprites = !(registers[8] & 0x40);
        if (sprites) collectSprites(displayY, m == V9990Mode::P2); else lineSprites.clear();
        for (int c = first; c < last; c++) {
            const int x = c - border + shiftDots;
            out[c] = m == V9990Mode::P1 ? p1Dot(x, displayY, rowA, rowB) : p2Dot(x, displayY, rowA);
        }
        return;
    }
    const bool eo = registers[7] & 0x04;
    const int lineInImage = (interlace && eo) ? rowA * 2 + field : rowA;
    const int imageY = scrolledY(lineInImage, registers[17] | (scrollAYHigh & 0x1f) << 8, imageHeight());
    const int scrollX = (registers[19] & 7) | registers[20] << 3;
    const int w = imageWidth();
    const int palettePlan = registers[13] >> 6;         // PLTM
    const bool yjk = bitsPerDot() == 8 && palettePlan >= 2;
    for (int c = first; c < last; c++) {
        const int x = c - border + shiftDots;
        const int ix = (x + scrollX) & (w - 1);
        const uint32_t colour = yjk ? yjkDot(ix, imageY, palettePlan == 3) : bitmapDot(ix, imageY);
        out[c] = cursorOver(colour, x, (interlace && eo) ? lineInImage : displayY);
    }
}

// The card's DVI line drawer (see v9990_core.h). drawLineColours, for the bit-map modes it
// does, in RGB332: what renderLine gives, then v9990_render_row's conversion, dot for dot.
#if defined(UB_DEVICE) && UB_DEVICE && defined(UB_LINE_PROFILE)
#include "hardware/timer.h"
extern "C" { uint64_t ub_line_parts[4]; }   // the card's console "load": us in colour table, row, output; lines
#define LINE_T() time_us_64()
#elif defined(UB_DEVICE) && UB_DEVICE
extern "C" { uint64_t ub_line_parts[4]; }   // (UB_LINE_PROFILE: the line drawer's parts timed)
#define LINE_T() 0
#else
#define LINE_T() 0
static uint64_t ub_line_parts[4];
#endif
static inline UB_RAM uint8_t to332(uint32_t c) {
    const uint32_t r = c & 0xff, g = c >> 8 & 0xff, b = c >> 16 & 0xff;
    return (uint8_t)((r & 0xe0) | (g & 0xe0) >> 3 | (b & 0xc0) >> 6);   // red 3 bits at the top (dvi.c: lane 2 = TX2, red)
}
static UB_RAM UB_NOLIB void fill8(uint8_t* d, uint8_t v, int n) { for (int i = 0; i < n; i++) d[i] = v; }   // (not the library's: in flash)
// the row drawers' work: the image row (2K) and each visible dot's first output dot (both drawers')
// (the same memory as v9990_port.cpp's line of renderLine's colours: a row is drawn the one way or the other)
uint32_t v9990LineWork[1152];
static uint8_t* const lineRow = (uint8_t*)v9990LineWork;
UB_LOW("linefrom") static uint16_t lineFrom[1025];
static int lineMapVis = -1, lineMapWidth = -1;
static UB_RAM void lineMap(int vis, int width) {
    if (vis == lineMapVis && width == lineMapWidth) return;
    lineMapVis = vis; lineMapWidth = width;
    int x = 0;
    for (int cd = 0; cd <= vis; cd++) {
        while (x < width && x * vis / width < cd) x++;
        lineFrom[cd] = (uint16_t)x;
    }
}
static void putCursors332(uint8_t* dst, const V9990::CursorLine cur[2], int from0, int f, int l, bool index);
UB_RAM UB_NOLIB bool V9990::renderLine332(int visibleLine, uint8_t* dst, int width, bool index) {
    const V9990Mode m = mode();
    const int vis = raster.visibleDots();
    if (vis <= 0 || vis > 1024 || width <= 0 || width > 2048) return false;
    if (m == V9990Mode::Standby || systemReset) { fill8(dst, index ? 64 : 0, width); return true; }
    if (!(registers[8] & 0x80)) {                                // DISP 0: the back drop all over
        fill8(dst, index ? registers[15] & 63 : to332(paletteColour(registers[15])), width);
        return true;
    }
    if (m == V9990Mode::P1 || m == V9990Mode::P2) return false;
    const int bpp = bitsPerDot(), plan = registers[13] >> 6;
    if (bpp == 16 || (bpp == 8 && plan >= 2)) return false;      // BD16, YJK, YUV
    if (index && bpp == 8 && plan == 1) return false;            // BD8: no palette
    CursorLine cur[2];
    const int cursors = (registers[8] & 0x40) || overlayAlone ? 0 : lineCursors(visibleLine, cur, index);   // (SPD 0: any on this line?)
    if (cursors < 0) return false;
    const uint64_t t0 = LINE_T();
    // the colour table: rebuilt only when what it comes from changes
    static uint8_t lut[256];
    static uint32_t lutPalette[64];
    static int lutKey = -1;
    const int key = bpp | registers[13] << 8 | (index ? 1 << 20 : 0);
    bool same = key == lutKey;
    uint32_t pw[64];
    for (int i = 0; i < 64; i++) std::memcpy(&pw[i], palette.data() + 4 * i, 4);   // (each inline: no library call)
    for (int i = 0; i < 64 && same; i++) same = pw[i] == lutPalette[i];
    if (!same) {
        lutKey = key;
        for (int i = 0; i < 64; i++) lutPalette[i] = pw[i];
        const int r13 = registers[13];
        for (int v = 0; v < 256; v++) {
            uint32_t col;
            if (index) {
                lut[v] = (uint8_t)(bpp == 8 ? v & 63 : bpp == 4 ? ((r13 & 0x0c) << 2) | (v & 15) : ((r13 & 0x0f) << 2) | (v & 3));
                continue;
            }
            if (bpp == 8 && plan == 1) {                         // BD8: G3 R3 B2 (as bitmapDot)
                const int g = v >> 5 & 7, r = v >> 2 & 7, b = v & 3;
                col = rgb5(r << 2 | r >> 1, g << 2 | g >> 1, b << 3 | b << 1 | (b >> 1 | (b & 1)));
            } else if (bpp == 8) col = paletteColour(v & 63);
            else if (bpp == 4) col = paletteColour(((r13 & 0x0c) << 2) | (v & 15));
            else col = paletteColour(((r13 & 0x0f) << 2) | (v & 3));
            lut[v] = to332(col);
        }
    }
    const uint8_t backdrop = index ? registers[15] & 63 : to332(paletteColour(registers[15]));
    const bool interlace = registers[7] & 0x02;
    const int adjH = registers[16] & 15, adjV = registers[16] >> 4;
    const int shiftH = adjH < 8 ? adjH : adjH - 16, shiftV = adjV < 8 ? adjV : adjV - 16;
    const int displayY = visibleLine - raster.topBorder + shiftV;
    const int rowA = visibleLine - scrollALineBase + shiftV;
    if (displayY < 0 || displayY >= raster.displayLines) { fill8(dst, backdrop, width); return true; }
    const int shiftDots = 4 * shiftH / raster.clocksPerDot;
    const int border = raster.borderDots();
    const int first = std::max(0, border - shiftDots), last = std::min(vis, border - shiftDots + raster.dots());
    const bool eo = registers[7] & 0x04;
    const int lineInImage = (interlace && eo) ? rowA * 2 + field : rowA;
    const int imageY = scrolledY(lineInImage, registers[17] | (scrollAYHigh & 0x1f) << 8, imageHeight());
    const int scrollX = (registers[19] & 7) | registers[20] << 3;
    const int w = imageWidth();
    const uint64_t t1 = LINE_T();
    // the image row, once: logical bytes base.. are VRAM0 (even) and VRAM1 (odd) at base / 2
    uint8_t* const row = lineRow;
    const int lineBytes = w * bpp / 8;
    const int base = (imageY * lineBytes) & VRAM_MASK;
    const uint8_t* v0 = &vram[(size_t)(base >> 1)];
    const uint8_t* v1 = &vram[(size_t)(0x40000 + (base >> 1))];
    const int pairs = lineBytes / 2;
    if (bpp == 8 && !(pairs & 3) && !(((uintptr_t)v0 | (uintptr_t)v1) & 3)) {   // a word = 4 dots of each half
        const volatile uint32_t* w0 = (const volatile uint32_t*)v0;
        const volatile uint32_t* w1 = (const volatile uint32_t*)v1;
        for (int i = 0; i < pairs / 4; i++) {
            const uint32_t e = w0[i], o = w1[i];
            uint8_t* r = row + 8 * i;
            r[0] = (uint8_t)e; r[1] = (uint8_t)o; r[2] = (uint8_t)(e >> 8); r[3] = (uint8_t)(o >> 8);
            r[4] = (uint8_t)(e >> 16); r[5] = (uint8_t)(o >> 16); r[6] = (uint8_t)(e >> 24); r[7] = (uint8_t)(o >> 24);
        }
    } else if (bpp == 8) {
        for (int i = 0; i < pairs; i++) { row[2 * i] = v0[i]; row[2 * i + 1] = v1[i]; }
    } else if (bpp == 4) {
        for (int i = 0; i < pairs; i++) {
            const uint8_t e = v0[i], o = v1[i];
            row[4 * i] = e >> 4; row[4 * i + 1] = e & 15; row[4 * i + 2] = o >> 4; row[4 * i + 3] = o & 15;
        }
    } else {
        for (int i = 0; i < pairs; i++) {
            const uint8_t e = v0[i], o = v1[i];
            uint8_t* r = row + 8 * i;
            r[0] = e >> 6; r[1] = e >> 4 & 3; r[2] = e >> 2 & 3; r[3] = e & 3;
            r[4] = o >> 6; r[5] = o >> 4 & 3; r[6] = o >> 2 & 3; r[7] = o & 3;
        }
    }
    const uint64_t t2 = LINE_T();
    // v9990_render_row's scaling: output dot x shows visible dot x * vis / width. Each visible
    // dot covers a run of output dots (from[c] up to from[c + 1]): looked up once, written over it
    if (vis != lineMapVis || width != lineMapWidth) lineMap(vis, width);   // (a raster over 1024 dots: the exact path)
    const uint16_t* const from = lineFrom;
    const int off = scrollX - border + shiftDots, wm = w - 1;
    const int f = std::min(first, vis), l = std::max(f, last);
    fill8(dst, backdrop, from[f]);
    fill8(dst + from[l], backdrop, width - from[l]);
    for (int cd = f; cd < l; cd++) {
        const uint8_t col = lut[row[(cd + off) & wm]];
        for (int x = from[cd]; x < from[cd + 1]; x++) dst[x] = col;
    }
    if (cursors) putCursors332(dst, cur, border - shiftDots, f, l, index);
    const uint64_t t3 = LINE_T();
    ub_line_parts[0] += t1 - t0; ub_line_parts[1] += t2 - t1; ub_line_parts[2] += t3 - t2; ub_line_parts[3]++;
    return true;
}

// cursorLine's dots onto a line of output dots: visible dot c is dots lineFrom[c] up to lineFrom[c + 1]
template <class T, class F> static UB_NOLIB void cursorPut(T* dst, const V9990::CursorLine cur[2], int from0, int f, int l, F colour, bool own = false) {   // (own: the line is the visible dots themselves)
    for (int c = 0; c < 2; c++) {
        const V9990::CursorLine& o = cur[c];
        for (int k = 0; k < 32; k++) {
            if (!(o.bits << k >> 31)) continue;
            const int dx = (o.x + k) & 1023, v = dx + from0;     // from0: display dot 0's visible dot
            if (v < f || v >= l) continue;
            if (c && cur[0].bits) { const int j = (dx - cur[0].x) & 1023; if (j < 32 && (cur[0].bits << j >> 31)) continue; }   // (cursor 0 in front)
            if (own) { dst[v] = colour(o, dst[v]); continue; }
            for (int x = lineFrom[v]; x < lineFrom[v + 1]; x++) dst[x] = colour(o, dst[x]);
        }
    }
}
static __attribute__((noinline)) UB_NOLIB void putCursors332(uint8_t* dst, const V9990::CursorLine cur[2], int from0, int f, int l, bool index) {
    cursorPut(dst, cur, from0, f, l, [index](const V9990::CursorLine& o, uint8_t was) { return (uint8_t)(index ? o.entry : o.eor ? was ^ 0xff : to332(o.colour)); });
}
// The card's DVI line drawer at 16 bits a dot, in the V9990's own layout (G5 R5 B5, b15 clear: the
// HSTX takes it as it is): as renderLine332, every colour kept: BD16's 32768 straight from VRAM,
// YJK and YUV, the palette's, BD8's. The pattern modes and cursors: false (renderLine, then converted).
// s0, s1: the image row's even and odd bytes already fetched (dvi.c: from PSRAM, by DMA, while the
// line before was drawn), for the row at sbase; used only if that is still the row wanted.
static inline uint16_t pack15(uint32_t c) { return (uint16_t)((c >> 8 & 0xf8) << 7 | (c & 0xf8) << 2 | (c >> 16 & 0xff) >> 3); }
static inline __attribute__((always_inline)) void fill16(uint16_t* d, uint16_t v, int n) {
    if (n > 0 && ((uintptr_t)d & 2)) { *d++ = v; n--; }
    const uint32_t w = v | (uint32_t)v << 16;
    uint32_t* q = (uint32_t*)d;
    for (; n >= 8; n -= 8, q += 4) { q[0] = w; q[1] = w; q[2] = w; q[3] = w; }
    d = (uint16_t*)q;
    while (n-- > 0) *d++ = v;
}
// the image row visibleLine shows: its first logical byte (lineBytes: its length), or -1, a border
template <bool E> inline __attribute__((always_inline)) int V9990::rowBaseT(int visibleLine, int* lineBytes) const {
    const int adjV = registers[16] >> 4, shiftV = adjV < 8 ? adjV : adjV - 16;
    const int displayY = visibleLine - raster.topBorder + shiftV;
    if (displayY < 0 || displayY >= raster.displayLines) return -1;
    const int rowA = visibleLine - scrollALineBase + shiftV;
    const bool interlace = registers[7] & 0x02, eo = registers[7] & 0x04;
    const int imageY = scrolledY((interlace && eo) ? rowA * 2 + field : rowA, registers[17] | (scrollAYHigh & 0x1f) << 8, imageHeight());
    *lineBytes = imageWidth() * bitsPerDot() / 8;
    return (imageY * *lineBytes) & VRAM_MASK;
}
UB_ROWS(3) int V9990::rowBase(int visibleLine, int* lineBytes) const { return rowBaseT<false>(visibleLine, lineBytes); }
UB_ENGINE_SYM int V9990::rowBaseE(int visibleLine, int* lineBytes) const { return rowBaseT<true>(visibleLine, lineBytes); }
static inline int c31(int v) {
#if defined(UB_DEVICE) && UB_DEVICE
    int o;
    __asm__("usat %0, #5, %1" : "=r"(o) : "r"(v));
    return o;
#else
    return v < 0 ? 0 : v > 31 ? 31 : v;
#endif
}
UB_LOW("lut15") static uint16_t lut15[256];                      // renderLine15's colours: of the bytes, made again when the palette changes
static uint32_t lut15Palette[64];
static int lut15Key = -1;
bool rowAsked; const uint16_t* rowIs;                            // (v9990_port.cpp: see renderLine15T)
static bool lut15New;                                            // (the engine's own tables are to follow)
#if defined(UB_DEVICE) && UB_DEVICE
#define UB_SYM_DATA UB_ENGINE_SYM_DATA
#else
#define UB_SYM_DATA
#endif
static uint32_t symPair[256] UB_SYM_DATA = {};                   // the SymbOS engine's: two dots' colours by their byte,
static uint16_t symBd8[256] UB_SYM_DATA = {};                    // and an 8 bit overlay's
static inline uint16_t bd8of(unsigned c) {
    const unsigned g = c >> 5, r = c >> 2 & 7, q = c & 3;
    return (uint16_t)((g << 2 | g >> 1) << 10 | (r << 2 | r >> 1) << 5 | (q << 3 | q << 1 | q >> 1));
}
template <bool E> inline __attribute__((always_inline)) bool V9990::renderLine15T(int visibleLine, uint16_t* dst, int width, const uint8_t* s0, const uint8_t* s1, int sbase) {
    const V9990Mode m = mode();
    const int vis = raster.visibleDots();
    if (vis <= 0 || vis > 1152 || width <= 0 || width > 1152) return false;
    if (m == V9990Mode::Standby || systemReset) { fill16(dst, 0, width); return true; }
    const uint16_t backdrop = pack15(paletteColour(registers[15]));
    if (!(registers[8] & 0x80)) { fill16(dst, backdrop, width); return true; }
    if (m == V9990Mode::P1 || m == V9990Mode::P2) return false;
    CursorLine cur[2];
    const int cursors = (registers[8] & 0x40) || overlayAlone ? 0 : lineCursors(visibleLine, cur, false);
    if (cursors < 0 || (cursors && vis > 1024 && width != vis)) return false;
    const int w = imageWidth();
    if (w > 1024) return false;
    const int bpp = bitsPerDot(), r13 = registers[13], plan = r13 >> 6;
    const bool yjk = bpp == 8 && plan >= 2;
    int lineBytes = 0;
    const int base = rowBaseT<E>(visibleLine, &lineBytes);
    if (base < 0) { fill16(dst, backdrop, width); return true; }
    uint16_t* const lut = lut15;
    if (bpp != 16 && !yjk) {
        uint32_t* const lutPalette = lut15Palette;
        int& lutKey = lut15Key;
        const int key = bpp | r13 << 8;
        bool same = key == lutKey;
        uint32_t pw[64];
        for (int i = 0; i < 64; i++) std::memcpy(&pw[i], palette.data() + 4 * i, 4);
        for (int i = 0; i < 64 && same; i++) same = pw[i] == lutPalette[i];
        if (!same) {
            lutKey = key;
            for (int i = 0; i < 64; i++) lutPalette[i] = pw[i];
            for (int v = 0; v < 256; v++) {
                uint32_t col;
                if (bpp == 8 && plan == 1) {
                    const int g = v >> 5 & 7, r = v >> 2 & 7, b = v & 3;
                    col = rgb5(r << 2 | r >> 1, g << 2 | g >> 1, b << 3 | b << 1 | (b >> 1 | (b & 1)));
                } else if (bpp == 8) col = paletteColour(v & 63);
                else if (bpp == 4) col = paletteColour(((r13 & 0x0c) << 2) | (v & 15));
                else col = paletteColour(((r13 & 0x0f) << 2) | (v & 3));
                lut[v] = pack15(col);
            }
            lut15New = true;
        }
        if (E && bpp == 4 && (lut15New || symBd8[255] != 0x7fff)) {   // (the engine's: its place is all 0 when it is loaded)
            lut15New = false;
            for (int v = 0; v < 256; v++) { symPair[v] = lut[v >> 4] | (uint32_t)lut[v & 15] << 16; symBd8[v] = bd8of((unsigned)v); }
        }
    }
    const int adjH = registers[16] & 15, shiftH = adjH < 8 ? adjH : adjH - 16;
    const int shiftDots = 4 * shiftH / raster.clocksPerDot;
    const int border = raster.borderDots();
    const int first = std::max(0, border - shiftDots), last = std::min(vis, border - shiftDots + raster.dots());
    const int scrollX = (registers[19] & 7) | registers[20] << 3;
    // the image row, once, as colours: logical bytes base.. are VRAM0 (even) and VRAM1 (odd) at base / 2
    uint16_t* const row = (uint16_t*)lineRow;
    const uint8_t* v0 = &vram[(size_t)(base >> 1)];
    const uint8_t* v1 = &vram[(size_t)(0x40000 + (base >> 1))];
    if (s0 && s1 && sbase == base) { v0 = s0; v1 = s1; }
    const int pairs = lineBytes / 2;
    if (bpp == 16) {                                             // BD16: YS G5 R5 B5, low byte in VRAM0: a word = 4 dots' bytes
        const uint32_t* w0 = (const uint32_t*)v0;
        const uint32_t* w1 = (const uint32_t*)v1;
        uint32_t* out = (uint32_t*)lineRow;
        for (int i = pairs / 4; i > 0; i--) {
            const uint32_t e = *w0++, o = *w1++ & 0x7f7f7f7fu;   // (YS off)
            const uint32_t a = (e & 0x00ff00ffu) | (o & 0x00ff00ffu) << 8;          // dots 0 and 2
            const uint32_t b = (e >> 8 & 0x00ff00ffu) | (o & 0xff00ff00u);          // dots 1 and 3
            out[0] = (a & 0xffffu) | b << 16;
            out[1] = a >> 16 | (b & 0xffff0000u);
            out += 2;
        }
    } else if (yjk) {                                            // four dots share two 6-bit signed parts
        const bool yuv = plan == 3, att = r13 & 0x20;
        uint16_t* q = row;
        if (!att) {                                              // (a word at a time: 8 dots, as it is usually)
            const uint32_t* w0 = (const uint32_t*)v0;
            const uint32_t* w1 = (const uint32_t*)v1;
            const int gs = yuv ? 0 : 10, bs = yuv ? 10 : 0;      // (YUV: the second part is the blue, the third the green)
            for (int i = pairs / 4; i > 0; i--) {
                uint32_t e = *w0++, o = *w1++;
                for (int h = 0; h < 2; h++, e >>= 16, o >>= 16) {
                    const int lo = (int)(((e & 7) | (o & 7) << 3) << 26) >> 26, hi = (int)(((e >> 8 & 7) | (o >> 8 & 7) << 3) << 26) >> 26;
                    const int third = -2 * hi - lo;
                    #define YJK_DOT(v) { const int y = (int)(v); \
                        *q++ = (uint16_t)(c31(y + lo) << gs | c31(y + hi) << 5 | c31((5 * y + third) >> 2) << bs); }
                    YJK_DOT(e >> 3 & 31) YJK_DOT(o >> 3 & 31) YJK_DOT(e >> 11 & 31) YJK_DOT(o >> 11 & 31)
                }
            }
        } else for (int i = 0; i < pairs; i += 2) {
            const int d[4] = { v0[i], v1[i], v0[i + 1], v1[i + 1] };
            int lo = (d[0] & 7) | (d[1] & 7) << 3, hi = (d[2] & 7) | (d[3] & 7) << 3;
            lo = (lo ^ 32) - 32; hi = (hi ^ 32) - 32;
            const int dr = hi, dq = lo, third = -2 * hi - lo;
            for (int k = 0; k < 4; k++) {
                const int me = d[k];
                if (att && (me & 8)) { *q++ = pack15(paletteColour(((r13 & 0x0c) << 2) | me >> 4)); continue; }
                const int y = att ? (me >> 4) << 1 : me >> 3;
                const int r = c31(y + dr), p = c31(y + dq), t = c31((5 * y + third) >> 2);   // (YJK: g, b; YUV: b, g)
                *q++ = yuv ? (uint16_t)(t << 10 | r << 5 | p) : (uint16_t)(p << 10 | r << 5 | t);
            }
        }
    } else if (bpp == 8) {
        for (int i = 0; i < pairs; i++) { row[2 * i] = lut[v0[i]]; row[2 * i + 1] = lut[v1[i]]; }
    } else if (bpp == 4) {
        if (E) composeE(visibleLine, base / lineBytes, scrollX, v0, v1, row, lut); else compose(visibleLine, base / lineBytes, scrollX, v0, v1, row, lut);
    } else {
        for (int i = 0; i < pairs; i++) {
            const uint8_t e = v0[i], o = v1[i];
            uint16_t* r = row + 8 * i;
            r[0] = lut[e >> 6]; r[1] = lut[e >> 4 & 3]; r[2] = lut[e >> 2 & 3]; r[3] = lut[e & 3];
            r[4] = lut[o >> 6]; r[5] = lut[o >> 4 & 3]; r[6] = lut[o >> 2 & 3]; r[7] = lut[o & 3];
        }
    }
    // output dot x shows visible dot x * vis / width: stepped in 2^21ths, rounded up (under 1 / width
    // out over 1024 dots, so never the wrong dot)
    const int off = scrollX - border + shiftDots, wm = w - 1;
    const int f = std::min(first, vis), l = std::max(f, last);
    int xf = (f * width + vis - 1) / vis, xl = (l * width + vis - 1) / vis;   // the first dots across that show f, l
    if (vis <= 1024) { lineMap(vis, width); xf = lineFrom[f]; xl = lineFrom[l]; }
    const uint32_t step = (((uint32_t)vis << 21) + (uint32_t)width - 1) / (uint32_t)width;
    // (the caller only wants the picture's own 1024 dots of the 1136 with the borders, and they lie in one piece: where they are)
    if (rowAsked) {
        rowAsked = false;
        if (!cursors && f == 56 && l == 56 + 1024 && step == 1u << 21 && f + off >= 0 && l + off <= w) { rowIs = row + f + off; return true; }
    }
    fill16(dst, backdrop, xf);
    fill16(dst + xl, backdrop, width - xl);
    uint32_t at = (uint32_t)xf * step;
    uint16_t* d = dst + xf;
    uint16_t* const e = dst + xl;
    if (f + off >= 0 && l + off <= w) {                          // (no wrap round the image)
        const uint16_t* const r = row + off;
        if (step == 1u << 21) {                                  // (its own dots: four at a time)
            const uint16_t* s = r + xf;
            if ((uintptr_t)d & 2) if (d < e) *d++ = *s++;
            for (; d + 4 <= e; d += 4, s += 4) { uint32_t a, b; __builtin_memcpy(&a, s, 4); __builtin_memcpy(&b, s + 2, 4); ((uint32_t*)(void*)d)[0] = a; ((uint32_t*)(void*)d)[1] = b; }
            at = (uint32_t)(d - dst) * step;
        }
        for (; d + 4 <= e; d += 4) {
            d[0] = r[at >> 21]; at += step; d[1] = r[at >> 21]; at += step;
            d[2] = r[at >> 21]; at += step; d[3] = r[at >> 21]; at += step;
        }
        for (; d < e; d++) { *d = r[at >> 21]; at += step; }
    } else for (; d < e; d++) { *d = row[((int)(at >> 21) + off) & wm]; at += step; }
    if (cursors) cursorPut(dst, cur, border - shiftDots, f, l, [](const CursorLine& o, uint16_t was) { return (uint16_t)(o.eor ? was ^ 0x7fff : pack15(o.colour)); }, width == vis);
    return true;
}

UB_ROWS(7) UB_NOLIB bool V9990::renderLine15(int visibleLine, uint16_t* dst, int width, const uint8_t* s0, const uint8_t* s1, int sbase) { return renderLine15T<false>(visibleLine, dst, width, s0, s1, sbase); }   // (from flash: SRAM is short)
UB_ENGINE_SYM UB_NOLIB bool V9990::renderLine15E(int visibleLine, uint16_t* dst, int width, const uint8_t* s0, const uint8_t* s1, int sbase) { return renderLine15T<true>(visibleLine, dst, width, s0, s1, sbase); }

// 9.1 (p.19-28): what a bit-map dot means.
uint32_t V9990::bitmapDot(int x, int imageY) const {
    const int v = getDot(x, imageY);
    const int r13 = registers[13];
    switch (bitsPerDot()) {
        case 16: {                                                  // BD16: YS G5 R5 B5
            const uint32_t c = rgb5(v >> 5, v >> 10, v);
            return (v & 0x8000) ? c & 0x00ffffffu : c;
        }
        case 8:
            if ((r13 >> 6) == 1) {                                  // BD8: G3 R3 B2 (p.26)
                const int g = v >> 5 & 7, r = v >> 2 & 7, b = v & 3;
                const uint32_t c = rgb5(r << 2 | r >> 1, g << 2 | g >> 1, b << 3 | b << 1 | (b >> 1 | (b & 1)));
                return v == 0 ? c & 0x00ffffffu : c;                // p.26: "WHEN VD0~VD7 = ALL 0" -> YS
            }
            return paletteColour(v & 63);                           // BP6
        case 4: return paletteColour(((r13 & 0x0c) << 2) | v);      // BP4: PLTO5,4 + 4 bits
        default: return paletteColour(((r13 & 0x0f) << 2) | v);     // BP2: PLTO5-2 + 2 bits
    }
}

int V9990::imageViewWidth() const { return mode() == V9990Mode::P1 ? 512 : std::min(imageWidth(), 2048); }
int V9990::imageViewHeight() const { return mode() == V9990Mode::P1 ? 2048 : imageHeight(); }
// P1's layer B is image X 512 up (dotLogical's bit 9)
int V9990::imageViewX(int column) const { return mode() == V9990Mode::P1 && column >= 256 ? column + 256 : column; }

void V9990::imageViewLine(int y, uint32_t* out) const {
    const V9990Mode m = mode();
    const int w = imageViewWidth();
    if (m != V9990Mode::P1 && m != V9990Mode::P2) {
        const int palettePlan = registers[13] >> 6;
        const bool yjk = bitsPerDot() == 8 && palettePlan >= 2;
        for (int x = 0; x < w; x++) out[x] = (yjk ? yjkDot(x, y, palettePlan == 3) : bitmapDot(x, y)) | 0xff000000u;
        return;
    }
    // the pattern modes colour as p1Dot/p2Dot do: 9.1.1's PLTO per layer (P2: per dot
    // pair), a transparent dot shows the back drop
    const bool p2 = m == V9990Mode::P2;
    const int paletteA = (registers[13] & 3) << 4, paletteB = ((registers[13] >> 2) & 3) << 4;
    const uint32_t backdrop = paletteColour(registers[15]) | 0xff000000u;
    // the sprite patterns (collectSprites' layout, layer A's side in P1): 256 of them, 16
    // lines each, from R#25's base; one takes the palette of the first displayed sprite
    // in the SPAT that shows it, else the layer's
    const int lineBytes = p2 ? 256 : 128, perRow = p2 ? 32 : 16;
    const int spriteBase = p2 ? (registers[25] & 0x0f) << 15 : (registers[25] & 0x0e) << 14;
    const int spriteLine = y - spriteBase / lineBytes;
    const bool spriteRows = !(registers[8] & 0x40) && spriteLine >= 0 && spriteLine < 256 / perRow * 16;   // SPD: none
    int spritePalette[256];
    if (spriteRows) {
        std::fill(spritePalette, spritePalette + 256, -1);
        const int table = p2 ? 0x7be00 : 0x3fe00;
        auto spat = [&](int a) { return p2 ? vram[mapCpuAddress(a)] : vram[a & VRAM_MASK]; };
        for (int s = 124; s >= 0; s--) {                            // the first one wins
            const int attr = spat(table + s * 4 + 3);
            if (!(attr & 0x10)) spritePalette[spat(table + s * 4 + 1)] = (attr >> 2) & 0x30;   // PR0: not shown
        }
    }
    for (int c = 0; c < w; c++) {
        const int x = imageViewX(c);
        const int dot = getDot(x, y);
        if (!dot) { out[c] = backdrop; continue; }
        int palette = p2 ? ((x & 2) ? paletteB : paletteA) : (c >= 256 ? paletteB : paletteA);
        if (spriteRows && c < 256 * (p2 ? 2 : 1)) {
            const int s = spritePalette[(spriteLine / 16) * perRow + x / 16];
            if (s >= 0) palette = s;
        }
        out[c] = paletteColour(palette | dot) | 0xff000000u;
    }
}

// 17 (p.115-116): YJK / YUV share their colour across each group of four dots.
uint32_t V9990::yjkDot(int x, int imageY, bool yuv) const {
    const int group = x & ~3;
    int d[4];
    for (int i = 0; i < 4; i++) d[i] = getDot(group + i, imageY);
    const int me = d[x & 3];
    const bool withAttribute = registers[13] & 0x20;              // YAE
    if (withAttribute && (me & 0x08)) return paletteColour(((registers[13] & 0x0c) << 2) | me >> 4);
    int lo = (d[0] & 7) | (d[1] & 7) << 3, hi = (d[2] & 7) | (d[3] & 7) << 3;
    if (lo >= 32) lo -= 64;
    if (hi >= 32) hi -= 64;
    const int y = withAttribute ? (me >> 4) << 1 : me >> 3;
    int r, g, b;
    if (yuv) {                              // V = dots 1,2; U = dots 3,4
        const int v = lo, u = hi;
        r = y + u; b = y + v; g = (5 * y - 2 * u - v) >> 2;
    } else {                                // K = dots 1,2; J = dots 3,4
        const int k = lo, j = hi;
        r = y + j; g = y + k; b = (5 * y - 2 * j - k) >> 2;
    }
    return rgb5(clamp31(r), clamp31(g), clamp31(b));
}

// the cursors on a visible line for the fast drawers; -1: the slow way (both fields' lines; an entry has no colours to turn over)
__attribute__((noinline)) int V9990::lineCursors(int visibleLine, CursorLine out[2], bool index) const {
    if ((registers[7] & 0x06) == 0x06) return -1;
    const int av = registers[16] >> 4;
    const int n = cursorLine(visibleLine - raster.topBorder + (av < 8 ? av : av - 16), out);
    return n && index && (out[0].eor || out[1].eor) ? -1 : n;
}
// cursorOver, a line at a time: what each cursor shows on it (a cursor with nothing to show: no bits)
UB_NOLIB int V9990::cursorLine(int displayY, CursorLine out[2]) const {
    int n = 0;
    for (int c = 0; c < 2; c++) {
        CursorLine& o = out[c];
        o.bits = 0; o.x = 0; o.colour = 0; o.eor = false; o.entry = 0;
        const int at = 0x7fe00 + c * 8;
        const int attr = readLinear(at + 6);
        const int cc = attr >> 6;
        if ((attr & 0x10) || (cc == 0 && !(attr & 0x20))) continue;
        const int y = (readLinear(at) | (readLinear(at + 2) & 1) << 8) + ((registers[7] & 0x02) ? 2 : 1);
        const int ln = (displayY - y) & 511;
        if (ln >= 32) continue;
        for (int k = 0; k < 4; k++) o.bits = o.bits << 8 | (uint32_t)(uint8_t)readLinear(0x7ff00 + c * 0x80 + ln * 4 + k);
        o.x = readLinear(at + 4) | (attr & 3) << 8;
        o.eor = cc == 0;
        o.entry = (uint8_t)(((registers[28] & 15) << 2) | cc);
        o.colour = paletteColour(o.entry);
        if (o.bits) n++;
    }
    return n;
}
// A 4 bit image row's colours with the overlays in it, in one pass, 16 dots at a time: where one colour fills them (as a
// window's key does) they are filled, or copied from the overlay in front there; else each dot looked up, and then the
// overlays' dots among them one at a time. Only the dots the display shows of the row. (Each overlay in turn over the whole
// row, as it was, took a row past its time with seven windows, or one of 1024 dots.)
// An overlay's part of the row, in the image's dots: from a to b, its own dot 0 at org
struct OverlayPart { int16_t a, b, org; uint8_t key, how; const uint8_t* lo; const uint8_t* hi; };   // how: b0 twice, b1 16 bits; 4: colour numbers (hi: dots of it a dot, in 65536ths)
#if defined(UB_DEVICE) && UB_DEVICE
#define OV_NUMBERS E
#else
#define OV_NUMBERS true
#endif
template <bool E> inline __attribute__((always_inline)) void V9990::composeT(int visibleLine, int imageY, int scrollX, const uint8_t* v0, const uint8_t* v1, uint16_t* row, const uint16_t* lut) const {
    const int w = imageWidth(), wm = w - 1, dots = raster.dots(), displayY = overlayLine(visibleLine);
    OverlayPart part[2 * OVERLAYS];
    int n = 0; unsigned keys = 0;
    const uint16_t* colours = nullptr;
    scrollX &= wm;
    int from = scrollX, to = scrollX + dots;                     // (round the image's edge: all of it)
    if (to > w) { from = 0; to = w; }
    if (overlayAny()) for (uint32_t k = overlayOrder, i = 0; i < OVERLAYS; i++, k >>= 4) {   // from the front
        const int on = overlayNow[k & 7];
        if (on < 0) continue;
        const Overlay& o = overlays[on];
        const int ry = (o.image ? imageY : displayY) - o.y;
        if (ry < 0 || ry >= o.h) continue;
        if (o.rows && !OV_NUMBERS) continue;
        const uint8_t* lo = o.lo + (OV_NUMBERS && o.rows ? ry * o.rows / o.h : ry) * o.stride;
        const uint8_t* hi = o.hi + ry * o.stride;
        if (const OverlayBytes* f = (const OverlayBytes*)overlayRows)
            for (int j = 0; j < OVERLAYS && f[j].from; j++) if (f[j].from == lo && f[j].at) { lo = f[j].at; hi = lo + f[j].bytes; break; }
        if (OV_NUMBERS && o.rows) { colours = (const uint16_t*)(const void*)o.hi; hi = (const uint8_t*)(uintptr_t)overlayStep(o); }
        int x0 = o.x, x1 = o.x + o.w, org = o.x;
        if (!o.image) { x0 = std::max(x0, 0) + scrollX; x1 = std::min(x1, dots) + scrollX; org += scrollX; }
        for (int s = 0; s < 2; s++, x0 -= w, x1 -= w, org -= w) {     // (as it lies, and what is past the image's right edge: on from its left)
            const int a = std::max(x0, from), b = std::min(x1, to);
            if (a >= b) continue;
            part[n++] = { (int16_t)a, (int16_t)b, (int16_t)org, o.key, (uint8_t)(o.rows ? 4 : (o.twice ? 1 : 0) | (o.wide ? 2 : 0)), lo, hi };
            keys |= 1u << o.key;
        }
    }
    const uint32_t* const w0 = (const uint32_t*)v0;
    const uint32_t* const w1 = (const uint32_t*)v1;
    const auto word = [](const uint8_t* p) { uint32_t v; __builtin_memcpy(&v, p, 4); return v; };   // (at any place)
    const int ge = (to + 15) >> 4;
    for (int g = from >> 4; g < ge; g++) {
        const uint32_t e = w0[g], o = w1[g];
        const int x = g << 4;
        uint16_t* const q = row + x;
        if (e == o && e == (e & 15) * 0x11111111u) {             // one colour
            const unsigned c = e & 15;
            if (keys >> c & 1) {
                int i = 0;
                while (i < n && (part[i].key != c || part[i].b <= x || part[i].a >= x + 16)) i++;
                if (i < n) {
                    const OverlayPart& p = part[i];
                    int s = x - p.org;
                    if (p.a > x || p.b < x + 16) goto dots_;
                    // (on through the groups like it, up to the overlay's end or one of the same key in front of it)
                    int end = std::min((int)p.b, to);
                    for (int k = 0; k < i; k++) if (part[k].key == c && part[k].a > x && part[k].a < end) end = part[k].a;
                    int left = std::max(1, (end - x) >> 4);
                    if (p.how == 2) {
                        const uint8_t *l0 = p.lo + s, *h0 = p.hi + s;
                        const uint32_t *a = w0 + g, *b = w1 + g;
                        uint32_t* d = (uint32_t*)(void*)q;
                        do {
                            for (int k = 0; k < 16; k += 4, d += 2) {
                                const uint32_t l = word(l0 + k), h = word(h0 + k) & 0x7f7f7f7fu;
                                const uint32_t a0 = (l & 0x00ff00ffu) | (h & 0x00ff00ffu) << 8, a1 = (l >> 8 & 0x00ff00ffu) | (h & 0xff00ff00u);
                                d[0] = (a0 & 0xffffu) | a1 << 16; d[1] = a0 >> 16 | (a1 & 0xffff0000u);
                            }
                            l0 += 16; h0 += 16;
                        } while (--left && *++a == e && *++b == e);
                        g += (int)(l0 - p.lo - s) / 16 - 1;
                        continue;
                    }
                    if (p.how == 3 && s & 1) {                   // (from a dot's second half: that one, then as below but a dot on. The last is one too many, the next group's first)
                        const uint8_t *l0 = p.lo + (s >> 1), *h0 = p.hi + (s >> 1);
                        const uint32_t *a = w0 + g, *b = w1 + g;
                        const uint8_t* const l1 = l0;
                        uint16_t* d = q;
                        *d++ = (uint16_t)(*l0++ | (*h0++ & 127) << 8);
                        const auto put = [](uint16_t* d, uint32_t v) { v *= 0x10001u; __builtin_memcpy(d, &v, 4); };
                        do {
                            for (int k = 0; k < 8; k += 4, d += 8) {
                                const uint32_t l = word(l0 + k), h = word(h0 + k) & 0x7f7f7f7fu;
                                const uint32_t a0 = (l & 0x00ff00ffu) | (h & 0x00ff00ffu) << 8, a1 = (l >> 8 & 0x00ff00ffu) | (h & 0xff00ff00u);
                                put(d, a0 & 0xffffu); put(d + 2, a1 & 0xffffu); put(d + 4, a0 >> 16); put(d + 6, a1 >> 16);
                            }
                            l0 += 8; h0 += 8;
                        } while (--left && *++a == e && *++b == e);
                        g += (int)(l0 - l1 - 1) / 8 - 1;
                        continue;
                    }
                    if (p.how == 3) {
                        const uint8_t *l0 = p.lo + (s >> 1), *h0 = p.hi + (s >> 1);
                        const uint32_t *a = w0 + g, *b = w1 + g;
                        uint32_t* d = (uint32_t*)(void*)q;
                        do {
                            for (int k = 0; k < 8; k += 4, d += 4) {
                                const uint32_t l = word(l0 + k), h = word(h0 + k) & 0x7f7f7f7fu;
                                const uint32_t a0 = (l & 0x00ff00ffu) | (h & 0x00ff00ffu) << 8, a1 = (l >> 8 & 0x00ff00ffu) | (h & 0xff00ff00u);
                                d[0] = (a0 & 0xffffu) * 0x10001u; d[1] = (a1 & 0xffffu) * 0x10001u; d[2] = (a0 >> 16) * 0x10001u; d[3] = (a1 >> 16) * 0x10001u;
                            }
                            l0 += 8; h0 += 8;
                        } while (--left && *++a == e && *++b == e);
                        g += (int)(l0 - p.lo - (s >> 1)) / 8 - 1;
                        continue;
                    }
                    if (OV_NUMBERS && p.how == 4) {
                        const uint32_t step = (uint32_t)(uintptr_t)p.hi;
                        const uint32_t *a = w0 + g, *b = w1 + g;
                        const uint16_t* const col = colours;
                        uint32_t* d = (uint32_t*)(void*)q;
                        const int g0 = g;
                        if (step == 40960u && !(s & 7)) {        // 320 on 512: 5 of its dots on 8
                            const uint8_t* l = p.lo + s / 8 * 5;
                            do {
                                for (int k = 0; k < 2; k++, l += 5, d += 4) {
                                    const uint32_t c0 = col[l[0]], c1 = col[l[1]], c2 = col[l[2]], c3 = col[l[3]], c4 = col[l[4]];
                                    d[0] = c0 | c0 << 16; d[1] = c1 | c2 << 16; d[2] = c2 | c3 << 16; d[3] = c4 | c4 << 16;
                                }
                                g++;
                            } while (--left && *++a == e && *++b == e);
                        } else if (step == 20480u && !(s & 15)) {   // on 1024: 5 on 16
                            const uint8_t* l = p.lo + s / 16 * 5;
                            do {
                                const uint32_t c0 = col[l[0]], c1 = col[l[1]], c2 = col[l[2]], c3 = col[l[3]], c4 = col[l[4]];
                                d[0] = c0 | c0 << 16; d[1] = c0 | c1 << 16; d[2] = c1 | c1 << 16; d[3] = d[4] = c2 | c2 << 16; d[5] = c3 | c3 << 16; d[6] = c3 | c4 << 16; d[7] = c4 | c4 << 16;
                                l += 5; d += 8; g++;
                            } while (--left && *++a == e && *++b == e);
                        } else {
                            uint32_t u = (uint32_t)s * step + step / 2;
                            do {
                                for (int k = 0; k < 8; k++, d++) { const uint32_t v = col[p.lo[u >> 16]]; u += step; *d = v | (uint32_t)col[p.lo[u >> 16]] << 16; u += step; }
                                g++;
                            } while (--left && *++a == e && *++b == e);
                        }
                        if (g > g0) g--;
                        continue;
                    }
                    // 8 bits: its dots by turns from the one half and the other (the engine has a table of the colours)
                    const auto of = [](unsigned c) { return E ? symBd8[c] : bd8of(c); };
                    int k = p.how & 1 ? s >> 1 : s;
                    if (p.how & 1 && s & 1) { *q = of((k & 1 ? p.hi : p.lo)[k >> 1]); k++; }
                    const uint8_t *m0 = (k & 1 ? p.hi : p.lo) + (k >> 1), *m1 = k & 1 ? p.lo + (k >> 1) + 1 : p.hi + (k >> 1);
                    if (p.how & 1) {
                        uint16_t* d = q + (s & 1);
                        for (int t = 0; t < 4; t++, d += 4) {
                            const uint32_t c0 = of(*m0++) * 0x10001u, c1 = of(*m1++) * 0x10001u;
                            __builtin_memcpy(d, &c0, 4); __builtin_memcpy(d + 2, &c1, 4);
                        }
                    }
                    else for (int t = 0; t < 16; t += 2) { q[t] = of(*m0++); q[t + 1] = of(*m1++); }
                    continue;
                }
            }
            const uint32_t v = lut[c] * 0x10001u;
            uint32_t* d = (uint32_t*)(void*)q;
            const bool on = !(keys >> c & 1);                    // (no overlay's key: on through the groups like it)
            for (;;) {
                d[0] = d[1] = d[2] = d[3] = d[4] = d[5] = d[6] = d[7] = v;
                if (!on || g + 1 >= ge || w0[g + 1] != e || w1[g + 1] != e) break;
                g++; d += 8;
            }
            continue;
        }
        dots_:
        if (E) {
            uint32_t* const d = (uint32_t*)(void*)q;
            d[0] = symPair[e & 255]; d[1] = symPair[o & 255]; d[2] = symPair[e >> 8 & 255]; d[3] = symPair[o >> 8 & 255];
            d[4] = symPair[e >> 16 & 255]; d[5] = symPair[o >> 16 & 255]; d[6] = symPair[e >> 24]; d[7] = symPair[o >> 24];
        } else for (int k = 0; k < 4; k++) {
            const unsigned a = e >> 8 * k, b = o >> 8 * k;
            q[4 * k] = lut[a >> 4 & 15]; q[4 * k + 1] = lut[a & 15]; q[4 * k + 2] = lut[b >> 4 & 15]; q[4 * k + 3] = lut[b & 15];
        }
        for (int i = n - 1; i >= 0; i--) {                       // the back one first
            const OverlayPart& p = part[i];
            if (p.b <= x || p.a >= x + 16) continue;
            const uint32_t kk = p.key * 0x11111111u, i0 = e ^ kk, i1 = o ^ kk;
            if (!((((i0 - 0x11111111u) & ~i0) | ((i1 - 0x11111111u) & ~i1)) & 0x88888888u)) continue;   // (none of its key)
            for (int d = std::max(0, p.a - x), z = std::min(16, p.b - x); d < z; d++) {
                const uint32_t v = d & 2 ? i1 : i0;
                if (v >> ((d >> 2) * 8 + (d & 1 ? 0 : 4)) & 15) continue;
                if (OV_NUMBERS && p.how == 4) { const uint32_t t = (uint32_t)(uintptr_t)p.hi; q[d] = colours[p.lo[((uint32_t)(x + d - p.org) * t + t / 2) >> 16]]; continue; }
                const int s = (x + d - p.org) >> (p.how & 1);
                q[d] = p.how & 2 ? (uint16_t)(p.lo[s] | (p.hi[s] & 127) << 8) : bd8of((s & 1 ? p.hi : p.lo)[s >> 1]);
            }
        }
    }
}
UB_ROWS(8) UB_NOLIB void V9990::compose(int visibleLine, int imageY, int scrollX, const uint8_t* v0, const uint8_t* v1, uint16_t* row, const uint16_t* lut) const { composeT<false>(visibleLine, imageY, scrollX, v0, v1, row, lut); }
UB_ENGINE_SYM UB_NOLIB void V9990::composeE(int visibleLine, int imageY, int scrollX, const uint8_t* v0, const uint8_t* v1, uint16_t* row, const uint16_t* lut) const { composeT<true>(visibleLine, imageY, scrollX, v0, v1, row, lut); }

// (group: overlayGroups' of this row, 16 dots each: the one colour in them, or 16, more than one)
template <bool E> inline __attribute__((always_inline)) int V9990::overlayRunsT(const Overlay& o, const uint8_t* group, const uint8_t* v0, const uint8_t* v1, uint16_t run[][2], int max) const {
    const int w = imageWidth(), dots = raster.dots(), sx = ((registers[19] & 7) | registers[20] << 3) & (w - 1);
    const uint32_t keys = (uint32_t)o.key * 0x11111111u;
    const int sh = (o.twice ? 1 : 0) + (o.wide ? 2 : 3);         // dots a word of each half
    const uint32_t step = OV_NUMBERS && o.rows ? overlayStep(o) : 0;
    int n = 0, from = sx, to = sx + dots;
    if (to > w) { from = 0; to = w; }
    int x0 = o.x, x1 = o.x + o.w, org = o.x;                     // (as composeT)
    if (!o.image) { x0 = std::max(x0, 0) + sx; x1 = std::min(x1, dots) + sx; org += sx; }
    for (int s = 0; s < 2; s++, x0 -= w, x1 -= w, org -= w) {
        const int a = std::max(x0, from), b = std::min(x1, to);
        for (int x = a; x < b;) {
            int g = x >> 4;
            const int ge = (b + 15) >> 4;
            const auto shows = [&](int i) {
                if (group[i] != 16) return group[i] == o.key;
                const uint32_t t0 = ((const uint32_t*)v0)[i] ^ keys, t1 = ((const uint32_t*)v1)[i] ^ keys;
                return ((((t0 - 0x11111111u) & ~t0) | ((t1 - 0x11111111u) & ~t1)) & 0x88888888u) != 0;   // (a nibble of 0: the key's dot)
            };
            while (g < ge && !shows(g)) g++;
            if (g == ge) break;
            const int f = std::max(x, g << 4);
            while (g < ge && shows(g)) g++;
            x = std::min(b, g << 4);
            const int r0 = OV_NUMBERS && o.rows ? (int)((uint32_t)(f - org) * step >> 18) : (f - org) >> sh;
            const int r1 = OV_NUMBERS && o.rows ? (int)(((uint32_t)(x - org - 1) * step + step / 2) >> 18) + 1 : ((x - org - 1) >> sh) + 1;
            if (n && ((r0 <= run[n - 1][1] + 12 && r1 >= run[n - 1][0]) || n == max)) {   // (a small gap costs less than another stream)
                if (r0 < run[n - 1][0]) run[n - 1][0] = (uint16_t)r0;
                if (r1 > run[n - 1][1]) run[n - 1][1] = (uint16_t)r1;
            }
            else { run[n][0] = (uint16_t)r0; run[n++][1] = (uint16_t)r1; }
        }
    }
    return n;
}
template <bool E> inline __attribute__((always_inline)) void V9990::overlayGroupsT(const uint8_t* v0, const uint8_t* v1, uint8_t group[128]) const {
    const uint32_t *a = (const uint32_t*)v0, *b = (const uint32_t*)v1;
    for (int i = imageWidth() >> 4; i > 0; i--) {
        const uint32_t e = *a++, o = *b++, c = e & 15;
        *group++ = (uint8_t)(e == o && e == c * 0x11111111u ? c : 16);
    }
}
UB_ROWS(5) int V9990::overlayRuns(const Overlay& o, const uint8_t* group, const uint8_t* v0, const uint8_t* v1, uint16_t run[][2], int max) const { return overlayRunsT<false>(o, group, v0, v1, run, max); }
UB_ENGINE_SYM int V9990::overlayRunsE(const Overlay& o, const uint8_t* group, const uint8_t* v0, const uint8_t* v1, uint16_t run[][2], int max) const { return overlayRunsT<true>(o, group, v0, v1, run, max); }
UB_ROWS(5) void V9990::overlayGroups(const uint8_t* v0, const uint8_t* v1, uint8_t group[128]) const { overlayGroupsT<false>(v0, v1, group); }
UB_ENGINE_SYM void V9990::overlayGroupsE(const uint8_t* v0, const uint8_t* v1, uint8_t group[128]) const { overlayGroupsT<true>(v0, v1, group); }

// 10.12/10.13 (p.48-49): two 32x32 cursors, cursor 0 in front.
uint32_t V9990::cursorOver(uint32_t colour, int displayX, int displayY) const {
    if ((registers[8] & 0x40) || overlayAlone) return colour;                      // SPD
    for (int c = 0; c < 2; c++) {
        const int at = 0x7fe00 + c * 8;
        const int attr = readLinear(at + 6);
        if (attr & 0x10) continue;                                // PR0: not displayed
        const int cc = attr >> 6, eor = attr & 0x20;
        const int y = (readLinear(at) | (readLinear(at + 2) & 1) << 8) + ((registers[7] & 0x02) ? 2 : 1);
        const int ln = (displayY - y) & 511;
        if (ln >= 32) continue;
        const int x = readLinear(at + 4) | (attr & 3) << 8;
        const int col = (displayX - x) & 1023;
        if (col >= 32) continue;
        const int bits = readLinear(0x7ff00 + c * 0x80 + ln * 4 + (col >> 3));
        if (!((bits >> (7 - (col & 7))) & 1)) continue;
        if (cc == 0) {
            if (eor) return colour ^ 0x00ffffffu;                 // EOR colour on the image
            continue;                                             // clear colour
        }
        return paletteColour(((registers[28] & 15) << 2) | cc);
    }
    return colour;
}

int V9990::patternDot(int nameBase, int patternBase, int patternsPerRow, int rowBytes, int x, int y, bool p2) const {
    const int columns = p2 ? 128 : 64;
    const int nameAt = nameBase + ((y >> 3) * columns + (x >> 3)) * 2;
    const int lo = p2 ? vram[mapCpuAddress(nameAt)] : vram[nameAt & VRAM_MASK];
    const int hi = p2 ? vram[mapCpuAddress(nameAt + 1)] : vram[(nameAt + 1) & VRAM_MASK];
    const int pattern = (lo | hi << 8) & (p2 ? 0x3fff : 0x1fff);
    const int logical = patternBase + (pattern / patternsPerRow) * rowBytes * 8 + (y & 7) * rowBytes
                      + (pattern % patternsPerRow) * 4 + ((x & 7) >> 1);
    const int v = p2 ? vram[mapCpuAddress(logical)] : vram[logical & VRAM_MASK];
    return (x & 1) ? v & 15 : v >> 4;
}

// 10.1.13/10.2.11: up to 16 sprites on a line, the smaller number in front.
void V9990::collectSprites(int displayY, bool p2) {
    lineSprites.clear();
    const int table = p2 ? 0x7be00 : 0x3fe00;
    auto spat = [&](int a) { return p2 ? vram[mapCpuAddress(a)] : vram[a & VRAM_MASK]; };
    const int base = p2 ? (registers[25] & 0x0f) << 15 : (registers[25] & 0x0e) << 14;
    int onLine = 0;
    for (int s = 0; s < 125 && onLine < 16; s++) {
        const int at = table + s * 4;
        const int ln = (displayY - ((spat(at) + 1) & 0xff)) & 0xff;   // shown at Y + 1
        if (ln >= 16) continue;
        onLine += 1;
        const int attr = spat(at + 3);
        if (attr & 0x10) continue;                                  // PR0
        int x = spat(at + 2) | (attr & 3) << 8;
        if (x > 1008) x -= 1024;                                    // X rolls at 1024
        const int number = spat(at + 1);
        const int perRow = p2 ? 32 : 16, rowBytes = p2 ? 256 : 128;
        const int address = base + (number / perRow) * rowBytes * 16 + ln * rowBytes + (number % perRow) * 8;
        lineSprites.push_back({ x, (attr & 0x20) != 0, (attr >> 2) & 0x30, address });
    }
}

std::optional<uint32_t> V9990::spriteDot(int displayX, bool frontOpaque, bool p2) const {
    for (const LineSprite& s : lineSprites) {
        const int col = displayX - s.x;
        if (col < 0 || col >= 16) continue;
        if (s.behind && frontOpaque) continue;                      // PR1: behind the front
        const int logical = s.address + (col >> 1);
        const int v = p2 ? vram[mapCpuAddress(logical)] : vram[logical & VRAM_MASK];
        const int dot = (col & 1) ? v & 15 : v >> 4;
        if (dot) return paletteColour(s.palette | dot);
    }
    return std::nullopt;
}

uint32_t V9990::p1Dot(int x, int displayY, int rowA, int rowB) const {
    const int scrollAX = (registers[19] & 7) | registers[20] << 3;
    const int scrollAY = registers[17] | (scrollAYHigh & 0x1f) << 8;
    const int scrollBX = (registers[23] & 7) | (registers[24] & 0x3f) << 3;
    const int scrollBY = registers[21] | (scrollBYHigh & 1) << 8;
    const int ax = (x + scrollAX) & 511, ay = scrolledY(rowA, scrollAY, 512);
    const int bx = (x + scrollBX) & 511, by = (rowB + scrollBY) & 511;
    const int a = patternDot(0x7c000, 0x00000, 32, 128, ax, ay, false);
    const int b = patternDot(0x7e000, 0x40000, 32, 128, bx, by, false);
    // R#27 (p.85): B in front right of PRX x 64 dots or below PRY x 64 lines; 0 = never.
    const int prx = registers[27] & 3, pry = (registers[27] >> 2) & 3;
    const bool aFront = (prx == 0 || x < prx * 64) && (pry == 0 || displayY < pry * 64);
    const int paletteA = (registers[13] & 3) << 4, paletteB = ((registers[13] >> 2) & 3) << 4;   // 9.1.1
    const int front = aFront ? a : b, back = aFront ? b : a;
    uint32_t colour = front ? paletteColour((aFront ? paletteA : paletteB) | front)
                    : back ? paletteColour((aFront ? paletteB : paletteA) | back)
                    : paletteColour(registers[15]);
    if (auto s = spriteDot(x, front != 0, false)) colour = *s;
    return colour;
}

uint32_t V9990::p2Dot(int x, int displayY, int rowA) const {
    const int scrollAX = (registers[19] & 7) | registers[20] << 3;
    const int scrollAY = registers[17] | (scrollAYHigh & 0x1f) << 8;
    const int ix = (x + scrollAX) & 1023, iy = scrolledY(rowA, scrollAY, 512);
    const int v = patternDot(0x7c000, 0x00000, 64, 256, ix, iy, true);
    // 9.1.1: dots 8n+0,1,4,5 take PLTO3,2; 8n+2,3,6,7 take PLTO5,4
    const int plt = (ix & 2) ? ((registers[13] >> 2) & 3) << 4 : (registers[13] & 3) << 4;
    uint32_t colour = v ? paletteColour(plt | v) : paletteColour(registers[15]);
    if (auto s = spriteDot(x, v != 0, true)) colour = *s;
    return colour;
}

// ============================================================== commands (chapter 11)
// The engine runs in time, a step at a time. Its costs are openMSX's V9990CmdEngine
// tables (measured on a real V9990; openMSX marks CMMM, LINE and SRCH not yet measured),
// in its 42.95 MHz clock (12 x 3.579545 MHz): [B0/B2/B4, B1/B3/B7 (and B5, B6, stand-by),
// P1, P2][sprites on, sprites off, display off][2, 4, 8, 16 bits a dot]. A value is one
// dot -- one byte for BMXL and BMLL. openMSX gives the CPU-fed commands no time of their
// own; here LMMC takes LMMV's (a dot written), CMMC and CMMK CMMM's, LMCM BMLX's (a dot
// read out). POINT, PSET and ADVN take none.
typedef uint8_t CmdTiming[4][3][4];
static const CmdTiming LMMV_T = {
    { { 8, 11, 15, 30 }, { 7, 10, 13, 26 }, { 7, 10, 13, 25 } },
    { { 5, 7, 9, 18 }, { 5, 6, 8, 17 }, { 5, 6, 8, 17 } },
    { { 56, 56, 56, 56 }, { 25, 25, 25, 25 }, { 9, 9, 9, 9 } },
    { { 28, 28, 28, 28 }, { 15, 15, 15, 15 }, { 6, 6, 6, 6 } } };
static const CmdTiming LMMM_T = {
    { { 10, 16, 32, 66 }, { 8, 14, 28, 57 }, { 8, 13, 27, 54 } },
    { { 6, 10, 20, 39 }, { 5, 9, 18, 35 }, { 5, 9, 17, 35 } },
    { { 115, 115, 115, 115 }, { 52, 52, 52, 52 }, { 18, 18, 18, 18 } },
    { { 57, 57, 57, 57 }, { 25, 25, 25, 25 }, { 9, 9, 9, 9 } } };
static const CmdTiming BMXL_T = {
    { { 38, 33, 32, 33 }, { 33, 28, 28, 28 }, { 33, 27, 27, 27 } },
    { { 24, 20, 20, 19 }, { 22, 18, 18, 18 }, { 21, 17, 17, 17 } },
    { { 171, 171, 171, 171 }, { 82, 82, 82, 82 }, { 29, 29, 29, 29 } },
    { { 114, 114, 114, 114 }, { 50, 50, 50, 50 }, { 18, 18, 18, 18 } } };
static const CmdTiming BMLX_T = {
    { { 10, 16, 32, 66 }, { 8, 14, 28, 57 }, { 8, 13, 27, 54 } },
    { { 6, 10, 20, 39 }, { 5, 9, 18, 35 }, { 5, 9, 17, 35 } },
    { { 84, 84, 84, 84 }, { 44, 44, 44, 44 }, { 17, 17, 17, 17 } },
    { { 57, 57, 57, 57 }, { 25, 25, 25, 25 }, { 9, 9, 9, 9 } } };
static const CmdTiming BMLL_T = {
    { { 33, 33, 33, 33 }, { 28, 28, 28, 28 }, { 27, 27, 27, 27 } },
    { { 20, 20, 20, 20 }, { 18, 18, 18, 18 }, { 18, 18, 18, 18 } },
    { { 118, 118, 118, 118 }, { 52, 52, 52, 52 }, { 18, 18, 18, 18 } },
    { { 118, 118, 118, 118 }, { 52, 52, 52, 52 }, { 18, 18, 18, 18 } } };
static const int FLAT_TIMING = 24;               // CMMM, LINE, SRCH: 24 in every case
static constexpr double ENGINE_CLOCK_MHZ = 3.579545 * 12;

const char* V9990::commandName(int op) {
    static const char* names[16] = { "STOP", "LMMC", "LMMV", "LMCM", "LMMM", "CMMC", "CMMK", "CMMM",
                                     "BMXL", "BMLX", "BMLL", "LINE", "SRCH", "POINT", "PSET", "ADVN" };
    return op >= 0 && op < 16 ? names[op] : "idle";
}

int V9990::linearSize() const {
    const int v = (registers[40] | (wordAt(42) & 0x7ff) << 8) & VRAM_MASK;
    return v ? v : V9990_VRAM_SIZE;
}

void V9990::writeLinear(int address, int value) {
    if ((registers[45] & 0x10) && value == 0) return;              // TP, by byte
    const int a = v9990TransformBx(address);
    const int old = vram[a];
    const int result = logicalOp(registers[45] & 15, value, old, 0xff);
    const int wm = (a & 0x40000) ? registers[47] : registers[46];
    storeVram(a, (old & ~wm) | (result & wm));
}

double V9990::stepUs(int op) const {
    const CmdTiming* t = nullptr;
    switch (op) {
        case 1: case 2: t = &LMMV_T; break;
        case 3: case 9: t = &BMLX_T; break;
        case 4: t = &LMMM_T; break;
        case 8: t = &BMXL_T; break;
        case 10: t = &BMLL_T; break;
        case 5: case 6: case 7: case 11: case 12: return FLAT_TIMING / ENGINE_CLOCK_MHZ;
        default: return 0;
    }
    const V9990Mode m = mode();
    const int group = m == V9990Mode::P1 ? 2 : m == V9990Mode::P2 ? 3
                    : (m == V9990Mode::B0 || m == V9990Mode::B2 || m == V9990Mode::B4) ? 0 : 1;
    const int display = !(registers[8] & 0x80) ? 2 : (registers[8] & 0x40) ? 1 : 0;   // DISP, SPD
    const int bpp = bitsPerDot(), depth = bpp == 2 ? 0 : bpp == 4 ? 1 : bpp == 8 ? 2 : 3;
    return (*t)[group][display][depth] / ENGINE_CLOCK_MHZ;
}

UB_RAM void V9990::finishCommand() {
    engine.op = -1;
    engine.wantsByte = false;
    engine.out.clear();
    engine.readAhead.clear();
    commandStatus &= ~(STATUS_CE | STATUS_TR);
    raise(IRQ_CE);                                           // 11.1
}

// The rectangle's next dot (LMMM's source alongside); false past its last.
bool V9990::walkNext() {
    Engine& e = engine;
    const int dx = (registers[44] & ARG_DIX) ? -1 : 1, dy = (registers[44] & ARG_DIY) ? -1 : 1;
    e.x = (e.x + dx) & 0x7ff;
    e.sx = (e.sx + dx) & 0x7ff;
    if (++e.col < e.nx) return true;
    e.col = 0; e.x = e.x0; e.sx = e.sx0;
    e.y = (e.y + dy) & 0xfff;
    e.sy = (e.sy + dy) & 0xfff;
    return ++e.row < e.ny;
}

UB_RAM UB_NOLIB void V9990::startCommand(int opcode) {
    Engine& e = engine;
    static_assert(sizeof(Engine) % 4 == 0 && alignof(Engine) >= 4, "");
    for (uint32_t *w = (uint32_t *)(void *)&e, *end = w + sizeof(Engine) / 4; w < end; w++) *w = 0;
    e.op = e.lowByte = -1;
    const int op = opcode >> 4;
    // (the everyday ones here, the others in startRare: in flash on the card)
    if (op < 1 || op > 5) { startRare(opcode); return; }
    commandStatus = (commandStatus & ~STATUS_TR) | STATUS_CE;
    e.nextUs = nowUs;
    const int sx = sourceX(), sy = sourceY(), dx = destX(), dy = destY();
    if (op == 3) { e.x0 = e.x = sx; e.y = sy; } else { e.x0 = e.x = dx; e.y = dy; }
    e.nx = sizeX(); e.ny = sizeY();
    if (op == 4) { e.sx0 = e.sx = sx; e.sy = sy; }
    if (op == 2 && registers[6] >= 0x80) lmmvHighByte = registers[49];
    if (op == 1 || op == 5) { e.wantsByte = true; commandStatus |= STATUS_TR; }
    e.op = op;
    if (quick && op == 3) readAhead();                                // (LMCM's first byte, ready to be read)
}

void V9990::startRare(int opcode) {
    Engine& e = engine;
    commandStatus = (commandStatus & ~STATUS_TR) | STATUS_CE;
    const int op = opcode >> 4;
    const int bpp = bitsPerDot();
    e.nextUs = nowUs;
    auto walk = [&](int x, int y) { e.x0 = e.x = x; e.y = y; e.nx = sizeX(); e.ny = sizeY(); };
    switch (op) {                                                   // 11.3 (p.54)
        case 0: finishCommand(); return;                            // STOP
        // (1-5: startCommand)
        case 6: case 7: case 8:                                     // CMMK, CMMM, BMXL
            walk(destX(), destY());
            e.linear = linearSource();
            break;
        case 9: walk(sourceX(), sourceY()); e.linear = linearDest(); break;   // BMLX
        case 10: {                                                  // BMLL
            // Powergraph notes: overlapping ranges go wrong unless 2 bytes apart -- the
            // source read two bytes ahead of the writes.
            const int delta = (registers[44] & ARG_DIX) ? -1 : 1;
            e.linearSrc = linearSource(); e.linear = linearDest();
            e.remaining = e.readsLeft = linearSize();
            for (int k = 0; k < 2 && e.readsLeft > 0; k++, e.readsLeft--) {
                e.readAhead.push_back(readLinear(e.linearSrc));
                e.linearSrc = (e.linearSrc + delta) & VRAM_MASK;
            }
            break;
        }
        case 11:                                                    // LINE (11.5.11 p.69)
            if ((opcode & 3) == 0) pointerX = destX();              // Powergraph notes: PSET's pointer
            e.x = pointerX; e.y = pointerY;
            e.lineMj = wordAt(40) & 0xfff; e.lineMi = wordAt(42) & 0xfff;
            e.lineErr = e.lineMj / 2;
            break;
        case 12: {                                                  // SRCH (11.5.12 p.70)
            // Powergraph notes: the dots are read at X masked by the image width, but the
            // search runs on X as given -- forwards to the end of the width it starts in
            // (finding nothing, it reports that end), backwards to 0 (reporting &7FF).
            const int w = imageWidth();
            e.x = sourceX(); e.y = sourceY();
            e.searchEnd = (registers[44] & ARG_DIX) ? -1 : (e.x / w + 1) * w;
            commandStatus &= ~STATUS_BD;
            break;
        }
        case 13: {                                                  // POINT: to the CPU at once
            const int v = getDot(sourceX(), sourceY());              // p.56
            // Powergraph notes: a 2- or 4-bit dot comes in the top bits, the bits below it
            // being the high byte of the last 16-bit POINT's.
            if (bpp == 16) { e.out.push_back(v & 0xff); e.out.push_back(v >> 8); pointHighByte = v >> 8; }
            else if (bpp == 8) e.out.push_back(v & 0xff);
            else e.out.push_back(((v << (8 - bpp)) | (pointHighByte & ((1 << (8 - bpp)) - 1))) & 0xff);
            e.walkDone = true;
            commandStatus |= STATUS_TR;
            break;
        }
        case 14: case 15:                                           // PSET, ADVN: the internal pointer
            if ((opcode & 3) == 0) pointerX = destX();              // Powergraph notes: DX read only now
            if (op == 14) setDot(pointerX, pointerY, fontColourAt(pointerX, pointerY, true));
            movePointer(opcode);
            finishCommand();
            return;
        default: break;
    }
    e.op = op;
}

#if defined(UB_DEVICE) && UB_DEVICE
#pragma GCC push_options
#pragma GCC optimize("O2", "no-tree-loop-distribute-patterns")                    // (in SRAM, and that is short: half the size of -O3's, and as fast)
#endif
// The rectangle's next `dots`, all in the row being walked; false past its last.
UB_RAM bool V9990::walkBy(int dots) {
    Engine& e = engine;
    const int by = (registers[44] & ARG_DIX) ? -dots : dots, dy = (registers[44] & ARG_DIY) ? -1 : 1;
    e.x = (e.x + by) & 0x7ff;
    e.sx = (e.sx + by) & 0x7ff;
    if ((e.col += dots) < e.nx) return true;
    e.col = 0; e.x = e.x0; e.sx = e.sx0;
    e.y = (e.y + dy) & 0xfff;
    e.sy = (e.sy + dy) & 0xfff;
    return ++e.row < e.ny;
}

// The image row (x, y) is in, as dotLogical and mapCpuAddress find its dots. A word is 16 bits of it, the left dot on top: word w is
// p0[w * step] and p1[w * step]. false: not a row the runs can do (mirrored VRAM; P1/P2 dots deeper than a line has room for)
UB_RAM bool V9990::rowAt(int x, int y, Row& r) {
    if (!(registers[8] & 2)) return false;                          // (VSL: under 512K)
    const int dspm = registers[6] >> 6, depth = registers[6] & 3;
    int a0, a1;
    r.step = 2;
    if (dspm == 0) {                                                // P1
        if (depth > 1) return false;
        a0 = (((x >> 9) & 1) | ((y >> 11) & 1)) << 18 | (y & 2047) * 128;
        a1 = a0 + 1;
    } else {
        if (dspm == 1 && depth > 1) return false;                   // P2: 256 bytes a line
        const int at = (dspm == 1 ? y * 256 : y << (6 + (registers[6] >> 2 & 3) + depth)) & VRAM_MASK;
        if (dspm == 1 && at >= 0x78000) { a0 = at < 0x7c000 ? at - 0x3c000 : at; a1 = a0 + 1; }
        else { a0 = at >> 1; a1 = 0x40000 | a0; r.step = 1; }
    }
    r.p0 = &vram[(size_t)a0]; r.p1 = &vram[(size_t)a1];
    r.half0 = a0 & 0x40000; r.half1 = a1 & 0x40000;
    r.wm = registers[r.half0 ? 47 : 46] << 8 | registers[r.half1 ? 47 : 46];
    return true;
}

namespace {
#define UB_IN __attribute__((always_inline)) inline
// 11.2 (p.53): WC for the bit with (SC, DC) = (0,0) is L00, (0,1) L01, (1,0) L10, (1,1) L11.
UB_IN int logic(int op, int s, int d) {
    return ((op & 8) ? s & d : 0) | ((op & 4) ? s & ~d : 0) | ((op & 2) ? ~s & d : 0) | ((op & 1) ? ~s & ~d : 0);
}
// the bits of a word that dots of `bpp` bits with something in them take (TP leaves the others out)
UB_IN int dotsOf(int s, int bpp) {
    if (bpp == 4) return ((s | s >> 1 | s >> 2 | s >> 3) & 0x1111) * 15;
    if (bpp == 16) return s ? 0xffff : 0;
    if (bpp == 8) return ((s & 0xff00) ? 0xff00 : 0) | ((s & 0xff) ? 0xff : 0);
    return ((s | s >> 1) & 0x5555) * 3;
}
// a font byte's top 16 / bpp bits as a word of dots: 1 bits all ones
UB_IN int spread(int bits, int bpp) {
    if (bpp == 4) return ((bits & 0x80) << 5 | (bits & 0x40) << 2 | (bits & 0x20) >> 1 | (bits & 0x10) >> 4) * 15;
    if (bpp == 16) return (bits & 0x80) ? 0xffff : 0;
    if (bpp == 8) return ((bits & 0x80) ? 0xff00 : 0) | ((bits & 0x40) ? 0xff : 0);
    int v = 0;
    for (int i = 0; i < 8; i++) v |= (bits >> i & 1) * (3 << 2 * i);
    return v;
}
// How a command writes (R#45): a word w to where its bytes are, its bits in m
struct Pen {
    int lop, bpp, wm; bool tp, plain;      // plain: the word as it is
    void put(uint8_t* a, uint8_t* b, int w, int m) const;
};
UB_RAM __attribute__((noinline)) void Pen::put(uint8_t* a, uint8_t* b, int w, int m) const {
    if (!plain) {
        if (tp) m &= dotsOf(w, bpp);
        m &= wm;
        if (lop != 12) w = logic(lop, w, *a << 8 | *b);
    }
    const int ma = m >> 8, mb = m & 0xff;
    *a = (uint8_t)((*a & ~ma) | (w >> 8 & ma));
    *b = (uint8_t)((*b & ~mb) | (w & mb));
}
}   // namespace

// The bits of a row from dot x on, n of them (24 at the most), at the top of 32
UB_RAM uint32_t V9990::rowBits(const Row& r, int x, int bpp) {
    const int at = x * bpp, bit = at & 15;
    const uint8_t *a = r.p0 + (at >> 4) * r.step, *b = r.p1 + (at >> 4) * r.step;
    const uint32_t w = (uint32_t)a[0] << 24 | (uint32_t)b[0] << 16;
    return bit ? (w | (uint32_t)a[r.step] << 8 | b[r.step]) << bit : w;
}

// `steps` or fewer of the running command's at once, inside one row; how many it was. 0: none that can go this way (engineStep's).
UB_RAM int V9990::engineRun(int steps) {
    Engine& e = engine;
    if (e.op == 3 || e.op >= 6) return engineRunRare(steps);
    const int log = (registers[6] & 3) + 1, bpp = 1 << log, perWord = 16 >> log, mask = perWord - 1;
    const bool left = registers[44] & ARG_DIX;
    const int iw = (registers[6] >= 0x80 ? 256 << (registers[6] >> 2 & 3) : 256 << (registers[6] >> 6)) - 1;
    Row d;
    if (!rowAt(e.x, e.y, d)) return 0;
    Pen pen;
    pen.lop = registers[45] & 15; pen.tp = registers[45] & 0x10; pen.bpp = bpp; pen.wm = d.wm;
    pen.plain = pen.lop == 12 && !pen.tp && d.wm == 0xffff;
    const int x = e.x & iw;
    int n = steps < e.nx - e.col ? steps : e.nx - e.col;
    if (e.op == 2) {                                                // LMMV: one word, the row over
        const int room = left ? x + 1 : iw + 1 - x;
        if (n > room) n = room;
        const int x0 = left ? x - n + 1 : x;
        // FC's low byte, then its high one, from the line's start (lmmvColour): with the word the dots are in turned to match
        int w;
        if (registers[6] < 0x80) { const int c = registers[48]; w = c << 8 | c; if (bpp == 16) w = c << 8 | lmmvHighByte; }
        else {
            const int fc = registers[48] << 8 | registers[49];
            w = fc;
            if (!left && bpp < 16) {                                // column c of the line is dot x + c
                const int off = ((x - e.col) & mask) << log;        // where a line's first dot lies in its word
                // the byte is the column's, the bits in it the place's
                if (off == 8) w = (fc << 8 | fc >> 8) & 0xffff;
                else if (off) {
                    w = 0;
                    for (int i = 0; i < perWord; i++) {
                        const int byte = (((i - (off >> log)) & mask) << log) & 8 ? fc & 0xff : fc >> 8;
                        w |= (byte << 8 | byte) & (0xffff >> (i << log) & ~(0xffff >> ((i + 1) << log)));
                    }
                }
            }
        }
        const int k = pen.tp ? d.wm & dotsOf(w, bpp) : d.wm;
        const int one = ((pen.lop & 8) ? w : 0) | ((pen.lop & 2) ? ~w : 0), nul = ((pen.lop & 4) ? w : 0) | ((pen.lop & 1) ? ~w : 0);
        const int B = nul & k & 0xffff, A = (((one & k) | ~k) & 0xffff) ^ B;    // a word becomes (word & A) ^ B
        int bit = (x0 & mask) << log, bits = n << log;
        uint8_t *a = d.p0 + (x0 >> (4 - log)) * d.step, *b = d.p1 + (x0 >> (4 - log)) * d.step;
        while (bits > 0) {
            if (bit || bits < 16) {                                 // an end of the row
                const int g = 16 - bit < bits ? 16 - bit : bits, m = (0xffff >> bit) & ~(0xffff >> (bit + g));
                const int v = *a << 8 | *b, r = (v & ~m) | (((v & A) ^ B) & m);
                *a = (uint8_t)(r >> 8); *b = (uint8_t)r; a += d.step; b += d.step;
                bits -= g; bit = 0;
                continue;
            }
            const int whole = bits >> 4;
            bits &= 15;
            for (int half = 0; half < 2; half++) {                  // (each half by itself: kinder to PSRAM's cache)
                uint8_t *p = half ? b : a;
                const uint32_t A1 = half ? A & 0xff : A >> 8, B1 = half ? B & 0xff : B >> 8;
                int c = whole;
                if (d.step == 1) {
                    const uint32_t A4 = A1 * 0x01010101u, B4 = B1 * 0x01010101u;
                    for (; c && ((uintptr_t)p & 3); c--, p++) *p = (uint8_t)((*p & A1) ^ B1);
                    uint32_t *q = (uint32_t *)p;
                    if (!A4) for (; c >= 4; c -= 4) *q++ = B4;
                    else for (; c >= 4; c -= 4, q++) *q = (*q & A4) ^ B4;
                    p = (uint8_t *)q;
                }
                for (; c; c--, p += d.step) *p = (uint8_t)((*p & A1) ^ B1);
            }
            a += whole * d.step; b += whole * d.step;
        }
    } else if (e.op == 4) {                                         // LMMM
        Row f;
        if (!rowAt(e.sx, e.sy, f)) return 0;
        constexpr int WORDS = 32;
        const int sx = e.sx & iw;
        const int room = left ? (x < sx ? x : sx) + 1 : iw + 1 - (x > sx ? x : sx);
        if (n > room) n = room;
        if (n > (WORDS << (4 - log)) - perWord) n = (WORDS << (4 - log)) - perWord;
        if (f.p0 == d.p0) {                                         // the same row: no dot read that the run has written
            const int ahead = left ? sx - x : x - sx;
            if (ahead > 0 && n > ahead) n = ahead;
        }
        const int x0 = left ? x - n + 1 : x, f0 = left ? sx - n + 1 : sx;
        int bit = (x0 & mask) << log, bits = n << log;
        const int has = (f0 & mask) << log;
        const uint8_t *fa = f.p0 + (f0 >> (4 - log)) * f.step, *fb = f.p1 + (f0 >> (4 - log)) * f.step;
        uint8_t *a = d.p0 + (x0 >> (4 - log)) * d.step, *b = d.p1 + (x0 >> (4 - log)) * d.step;
        if (pen.plain && has == bit && (d.step & f.step) == 1 && bits >= 64) {
            // whole words from one place to another: each half by itself, through SRAM (PSRAM's cache has two ways)
            const int g = bit ? 16 - bit : 0, whole = (bits - g) >> 4, tail = (bits - g) & 15, o = bit ? 1 : 0;
            const int m0 = bit ? 0xffff >> bit : 0, m1 = ~(0xffff >> tail) & 0xffff;
            const int first = fa[0] << 8 | fb[0], last = tail ? fa[o + whole] << 8 | fb[o + whole] : 0;
            uint32_t t[WORDS / 4 + 1];
            for (int half = 0; half < 2; half++) {
                const uint8_t *q = (half ? fb : fa) + o;
                uint8_t *p = (half ? b : a) + o;
                int c = 0;
                typedef uint32_t __attribute__((may_alias, aligned(1))) word;
                for (; c + 4 <= whole; c += 4) t[c >> 2] = *(const word *)(q + c);
                uint8_t *const rest = (uint8_t *)t;
                for (int i = c; i < whole; i++) rest[i] = q[i];
                for (int i = 0; i < c; i += 4) *(word *)(p + i) = t[i >> 2];
                for (int i = c; i < whole; i++) p[i] = rest[i];
            }
            if (o) pen.put(a, b, first, m0);
            if (tail) pen.put(a + o + whole, b + o + whole, last, m1);
        } else {
            uint16_t s[WORDS + 2];                                  // its dots, as words of the row they go to
            const int words = (bit + bits + 15) >> 4;
            const int in = (has + bits + 15) >> 4;                  // words to read
            uint32_t v = 0;                                         // the bits read, the newest at the bottom
            int i = 0, j = 0;
            if (bit < has) { v = (uint32_t)(fa[0] << 8 | fb[0]); fa += f.step; fb += f.step; i = 1; }
            const int down = (bit - has) & 15;                      // each word: the 16 bits `down` under the newest word's top
            for (; j < words; j++) {
                v <<= 16;
                if (i < in) { v |= (uint32_t)(fa[0] << 8 | fb[0]); fa += f.step; fb += f.step; i++; }
                s[j] = (uint16_t)(v >> down);
            }
            for (j = 0; bits > 0; j++, bit = 0, a += d.step, b += d.step) {
                const int g = 16 - bit < bits ? 16 - bit : bits;
                if (g == 16 && pen.plain) { *a = (uint8_t)(s[j] >> 8); *b = (uint8_t)s[j]; }
                else pen.put(a, b, s[j], (0xffff >> bit) & ~(0xffff >> (bit + g)));
                bits -= g;
            }
        }
    } else {                                                        // LMMC, CMMC: the dots of the CPU's byte that are left
        if (left) return 0;
        if (n > e.bitsLeft) n = e.bitsLeft;
        if (n > iw + 1 - x) n = iw + 1 - x;
        int bit = (x & mask) << log, bits = n << log;
        uint8_t *a = d.p0 + (x >> (4 - log)) * d.step, *b = d.p1 + (x >> (4 - log)) * d.step;
        if (e.op == 1) {
            uint32_t v = bpp == 16 ? (uint32_t)(e.bits << 8 & 0xff00) | e.bits >> 8 : (uint32_t)(e.bits << (16 - (e.bitsLeft << log))) & 0xffff;
            for (; bits > 0; bit = 0, a += d.step, b += d.step) {   // (v: the next dots at the top of 16)
                const int g = 16 - bit < bits ? 16 - bit : bits;
                pen.put(a, b, (int)(v >> bit), (0xffff >> bit) & ~(0xffff >> (bit + g)));
                v = v << (16 - bit) & 0xffff;
                bits -= g;
            }
        } else {
            const int fc = registers[48 + d.half0] << 8 | registers[48 + d.half1], bc = registers[50 + d.half0] << 8 | registers[50 + d.half1];
            int font = (e.bits << (8 - e.bitsLeft)) & 0xff;         // the next dot's bit on top
            for (int k = n; k > 0; bit = 0, a += d.step, b += d.step) {
                const int at = bit >> log, g = perWord - at < k ? perWord - at : k, m = spread(font >> at, bpp);
                pen.put(a, b, (fc & m) | (bc & ~m), (0xffff >> bit) & ~(0xffff >> (bit + (g << log))));
                font = font << g & 0xff; k -= g;
            }
        }
        if (!(e.bitsLeft -= n)) { e.wantsByte = true; commandStatus |= STATUS_TR; }
    }
    if (!walkBy(n)) finishCommand();
    return n;
}

// The other commands (in flash on the card)
int V9990::engineRunRare(int steps) {
    Engine& e = engine;
    const int bpp = bitsPerDot(), perWord = 16 / bpp, perByte = 8 / bpp, lop = registers[45] & 15;
    const bool tp = registers[45] & 0x10, left = registers[44] & ARG_DIX;
    const int iw = imageWidth() - 1, x = e.x & iw;
    // A byte of linear VRAM written (writeLinear), and where one is
    const auto toLinear = [&](int address, int v) {
        if (tp && !v) return;
        uint8_t *const p = &vram[(size_t)v9990TransformBx(address)];
        const int wm = registers[address & 1 ? 47 : 46];
        if (lop != 12) v = logic(lop, v, *p);
        *p = (uint8_t)((*p & ~wm) | (v & wm));
    };
    Row d;
    if (e.op == 10) {                                               // BMLL
        if (!(registers[8] & 2)) return 0;
        const int by = left ? -1 : 1, all = e.remaining < steps ? e.remaining : steps;
        int ahead[2] = { e.readAhead.v[0], e.readAhead.v[1] };
        const bool two = e.remaining > 1;                           // (two read ahead, until the source ends)
        if (e.readAhead.n != (two ? 2 : 1)) return 0;
        int n = 0;
        for (; n < all; n++) {
            toLinear(e.linear, ahead[0]);
            ahead[0] = ahead[1];
            e.linear = (e.linear + by) & VRAM_MASK;
            if (e.readsLeft > 0) {
                ahead[1] = readLinear(e.linearSrc);
                e.linearSrc = (e.linearSrc + by) & VRAM_MASK;
                e.readsLeft--;
            }
        }
        e.remaining -= n;
        e.readAhead.v[0] = (uint8_t)ahead[0]; e.readAhead.v[1] = (uint8_t)ahead[1];
        e.readAhead.n = (uint8_t)(e.remaining > 1 ? 2 : e.remaining);
        if (e.remaining <= 0) finishCommand();
        return n;
    }
    if (!rowAt(e.x, e.y, d)) return 0;
    Pen pen;
    pen.lop = lop; pen.tp = tp; pen.bpp = bpp; pen.wm = d.wm; pen.plain = lop == 12 && !tp && d.wm == 0xffff;
    // FC as a word of a row (fontColourAt's for each of its dots)
    const auto colour = [&](const Row& r, int at) { return registers[at + r.half0] << 8 | registers[at + r.half1]; };
    switch (e.op) {
        case 6: case 7: {                                           // CMMK, CMMM: the byte's bits left, and more bytes
            if (left) return 0;
            int n = std::min(std::min(steps, e.nx - e.col), iw + 1 - x), done = 0;
            const int fc = colour(d, 48), bc = colour(d, 50);
            while (done < n) {
                if (e.bitsLeft == 0) {                              // (engineStep says which)
                    e.bits = e.op == 7 ? readLinear(e.linear++) : e.fetched++ < 2 ? 0xff : registers[50];
                    e.bitsLeft = 8;
                }
                int k = std::min(e.bitsLeft, n - done), font = (e.bits << (8 - e.bitsLeft)) & 0xff;
                e.bitsLeft -= k;
                while (k) {
                    const int at = (x + done) % perWord, g = std::min(perWord - at, k), m = spread(font >> at, bpp), w = (x + done) / perWord * d.step;
                    pen.put(d.p0 + w, d.p1 + w, (fc & m) | (bc & ~m), (0xffff >> at * bpp) & ~(0xffff >> (at + g) * bpp));
                    font = font << g & 0xff; k -= g; done += g;
                }
            }
            if (!walkBy(n)) finishCommand();
            return n;
        }
        case 8: case 9: {                                           // BMXL, BMLX: whole bytes of linear, those of a row
            if (left || e.lowByte >= 0 || e.packedDots) return 0;
            const int unit = bpp == 16 ? 2 : 1;                     // (a dot of 16 bits: two bytes)
            const int dots = std::min(e.nx - e.col, iw + 1 - x);
            int bytes = std::min(dots * bpp / 8, e.op == 8 || bpp == 16 ? steps * (e.op == 9 ? 2 : 1) : steps / perByte);
            bytes -= bytes % unit;
            if (bytes <= 0) return 0;
            for (int i = 0; i < bytes; i += unit) {
                const int at = x * bpp + i * 8, bit = at & 15, w = (at >> 4) * d.step;
                if (e.op == 8) {
                    const int v = readLinear(e.linear) << 8 | (unit == 2 ? readLinear(e.linear + 1) : 0), size = unit * 8;
                    e.linear += unit;
                    const int g = std::min(16 - bit, size);
                    pen.put(d.p0 + w, d.p1 + w, v >> bit, (0xffff >> bit) & ~(0xffff >> (bit + g)));
                    if (g < size) pen.put(d.p0 + w + d.step, d.p1 + w + d.step, v << g & 0xffff, ~(0xffff >> (size - g)) & 0xffff);
                } else {
                    const uint32_t v = rowBits(d, x + i / unit * (unit == 2 ? 1 : perByte), bpp);
                    toLinear(e.linear++, v >> 24);
                    if (unit == 2) toLinear(e.linear++, v >> 16 & 0xff);
                }
            }
            const int n = bytes * 8 / bpp;
            if (!walkBy(n)) finishCommand();
            return e.op == 8 ? bytes : n;
        }
        case 11: {                                                  // LINE
            const int dx = left ? -1 : 1, dy = (registers[44] & ARG_DIY) ? -1 : 1;
            const bool yMajor = registers[44] & ARG_MAJ;
            int n = 0, y = e.y, layer = e.x & ~iw, fc = colour(d, 48);
            while (n < steps) {
                if (e.y != y || (e.x & ~iw) != layer) { rowAt(e.x, e.y, d); pen.wm = d.wm; pen.plain = lop == 12 && !tp && d.wm == 0xffff; fc = colour(d, 48); y = e.y; layer = e.x & ~iw; }
                const int at = e.x & iw, bit = at % perWord * bpp, w = at / perWord * d.step;
                pen.put(d.p0 + w, d.p1 + w, fc, (0xffff >> bit) & ~(0xffff >> (bit + bpp)));
                if (yMajor) e.y = (e.y + dy) & 0xfff; else e.x = (e.x + dx) & 0x7ff;
                e.lineErr -= e.lineMi;
                if (e.lineErr < 0) {
                    if (yMajor) e.x = (e.x + dx) & 0x7ff; else e.y = (e.y + dy) & 0xfff;
                    e.lineErr += e.lineMj;
                }
                n++;
                if (++e.lineStep > e.lineMj) { finishCommand(); break; }
            }
            return n;
        }
        case 12: {                                                  // SRCH
            const int dx = left ? -1 : 1;
            const bool neq = registers[44] & ARG_NEQ;
            int layer = e.x & 0x200, n = 0, fc = colour(d, 48);
            while (n < steps) {
                if ((e.x & 0x200) != layer) { rowAt(e.x, e.y, d); fc = colour(d, 48); layer = e.x & 0x200; }
                const int at = e.x & iw, bit = at % perWord * bpp, w = at / perWord * d.step;
                const int m = (0xffff >> bit) & ~(0xffff >> (bit + bpp));
                n++;
                if ((((d.p0[w] << 8 | d.p1[w]) ^ fc) & m ? false : true) != neq) {
                    commandStatus |= STATUS_BD;
                    borderX = e.x & 0x7ff;
                    finishCommand();
                    return n;
                }
                e.x += dx;
                if (e.x == e.searchEnd) { borderX = e.x & 0x7ff; finishCommand(); return n; }
            }
            return n;
        }
        default: return 0;
    }
}

// The card: LMCM's next byte, ready before the CPU reads it
UB_RAM uint32_t V9990::keptBits(const Row& r, int x, int bpp) {       // (as rowBits)
    const int at = x * bpp, bit = at & 15, o = (at >> 4) * r.step;
    auto get = [&](int half, const uint8_t* p) -> uint32_t {
        const uint8_t *const q = p - ((uintptr_t)p & 3);
        if (engine.keptAt[half] != q) { engine.kept[half] = *(const uint32_t *)(const void *)q; engine.keptAt[half] = q; }
        return engine.kept[half] >> 8 * ((uintptr_t)p & 3) & 0xff;
    };
    const uint32_t w = get(0, r.p0 + o) << 24 | get(1, r.p1 + o) << 16;
    return bit ? (w | get(0, r.p0 + o + r.step) << 8 | get(1, r.p1 + o + r.step)) << bit : w;
}
// Two bytes at least kept ready: the CPC's next one is on the bus as soon as the last is taken (v9990_after_read)
UB_RAM void V9990::readAhead() {
    Engine& e = engine;
    while (e.op == 3 && !e.walkDone && e.out.n < 2) { const int n = e.out.n; nextOut(); if (e.out.n == n) break; }
}
UB_RAM void V9990::nextOut() {
    Engine& e = engine;
    const int bpp = 2 << (registers[6] & 3), dots = bpp == 16 ? 1 : 8 / bpp;
    const int iw = (registers[6] >= 0x80 ? 256 << (registers[6] >> 2 & 3) : 256 << (registers[6] >> 6)) - 1, x = e.x & iw;
    Row r;
    if (!e.packedDots && !(registers[44] & ARG_DIX) && e.nx - e.col >= dots && x + dots <= iw + 1 && rowAt(e.x, e.y, r)) {
        const uint32_t v = keptBits(r, x, bpp);
        e.out.push_back((int)(v >> 24));
        if (bpp == 16) e.out.push_back((int)(v >> 16 & 0xff));
        if (!walkBy(dots)) e.walkDone = true;
        commandStatus |= STATUS_TR;
        return;
    }
    // A byte that takes the end of a row and the start of the next, or the rectangle's last few dots
    while (bpp != 16 && !(registers[44] & ARG_DIX) && rowAt(e.x, e.y, r)) {
        const int at = e.x & iw;
        int k = dots - e.packedDots;
        if (k > e.nx - e.col) k = e.nx - e.col;
        if (k > iw + 1 - at) k = iw + 1 - at;
        e.packed |= (int)(keptBits(r, at, bpp) >> 24 & (0xff00u >> k * bpp)) >> bpp * e.packedDots;
        e.packedDots += k;
        const bool more = walkBy(k);
        if (!more) e.walkDone = true;
        if (more && e.packedDots < dots) continue;
        e.out.push_back(e.packed & 0xff);
        e.packed = e.packedDots = 0;
        commandStatus |= STATUS_TR;
        return;
    }
    while (e.op >= 0 && e.out.empty()) engineStep();
}

// The engine's steps up to `untilUs`. It waits, its clock with it, while a CPU-fed command
// has no byte (TR) or a byte for the CPU is not taken.
void V9990::runEngine(double untilUs) {
    Engine& e = engine;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    if (quick && pace) {
        const int log = 3 - (registers[6] & 3);
        while (engineBusy() && e.nextUs < untilUs) {
            double perRow = 0;
            const double us = pace(*this, perRow), room = us > 0 ? (untilUs - e.nextUs) / us : 1024;
            const int row = e.row, n = engineRun((room < 1 ? 1 : room < 1024 ? (int)room : 1024) << log);
            if (!n) engineStep();
            e.nextUs += us * (n ? (n + (1 << log) - 1) >> log : 8) + (e.row != row || e.op < 0 ? perRow : 0);
        }
        return;
    }
#endif
    if (quick) return;                                              // (engineWork's)
    while (e.op >= 0 && !e.wantsByte && e.out.empty() && !e.walkDone) {
        const double step = stepUs(e.op);
        if (e.nextUs + step > untilUs) break;
        const double room = (untilUs - e.nextUs) / step;
        if (const int n = engineRun(room < 4096 ? std::max((int)room, 1) : 4096)) { e.nextUs += n * step; continue; }
        e.nextUs += step;
        engineStep();
    }
    if (e.op >= 0 && (e.wantsByte || !e.out.empty()) && e.nextUs < untilUs) e.nextUs = untilUs;
}

UB_RAM bool V9990::engineWork(int work) {
    const int log = 3 - (registers[6] & 3);                         // (dots a word)
    while (engineBusy()) {
        if (work <= 0) return true;
        const int n = engineRun((work < 1024 ? work : 1024) << log);
        if (n) work -= (n >> log) + 4;                              // (4: what a row costs by itself)
        else { engineStep(); work -= 8; }
    }
    return false;
}

#if defined(UB_DEVICE) && UB_DEVICE
#pragma GCC pop_options
#endif

void V9990::engineStep() {
    Engine& e = engine;
    const int bpp = bitsPerDot();
    const int dx = (registers[44] & ARG_DIX) ? -1 : 1, dy = (registers[44] & ARG_DIY) ? -1 : 1;
    switch (e.op) {
        case 1: {                                                   // LMMC: a dot of the CPU's byte
            int v = e.bits;
            if (bpp != 16) v = e.bits >> (bpp * --e.bitsLeft);      // the top dot first (11.4 p.55)
            else e.bitsLeft = 0;
            setDot(e.x, e.y, v);
            if (!walkNext()) { finishCommand(); return; }
            if (e.bitsLeft == 0) { e.wantsByte = true; commandStatus |= STATUS_TR; }
            return;
        }
        case 5: {                                                   // CMMC: 1 = FC, 0 = BC, bit 7 first
            const bool fg = (e.bits >> --e.bitsLeft) & 1;
            setDot(e.x, e.y, fontColourAt(e.x, e.y, fg));
            if (!walkNext()) { finishCommand(); return; }
            if (e.bitsLeft == 0) { e.wantsByte = true; commandStatus |= STATUS_TR; }
            return;
        }
        case 2:                                                     // LMMV
            setDot(e.x, e.y, lmmvColour(e.col, e.x, e.y));
            if (!walkNext()) finishCommand();
            return;
        case 3: {                                                   // LMCM: a dot read out
            const int v = getDot(e.x, e.y);
            if (bpp == 16) { e.out.push_back(v & 0xff); e.out.push_back(v >> 8); }
            else {
                e.packed |= v << (8 - bpp * (e.packedDots + 1));
                if (++e.packedDots == 8 / bpp) { e.out.push_back(e.packed & 0xff); e.packed = e.packedDots = 0; }
            }
            if (!walkNext()) {
                if (e.packedDots) { e.out.push_back(e.packed & 0xff); e.packed = e.packedDots = 0; }
                e.walkDone = true;
                if (e.out.empty()) { finishCommand(); return; }
            }
            if (!e.out.empty()) commandStatus |= STATUS_TR;
            return;
        }
        case 4:                                                     // LMMM
            setDot(e.x, e.y, getDot(e.sx, e.sy));
            if (!walkNext()) finishCommand();
            return;
        case 6: case 7: {                                           // CMMK, CMMM: bits from a font
            if (e.bitsLeft == 0) {
                // CMMM's font is VRAM at SA. The GFX9000 has no kanji ROM: Powergraph notes --
                // CMMK still runs, its first two bytes unlike the rest, which follow BC's low
                // byte. The first two here are the idle bus (&FF), the rest BC's low byte.
                e.bits = e.op == 7 ? readLinear(e.linear++) : e.fetched++ < 2 ? 0xff : registers[50];
                e.bitsLeft = 8;
            }
            const bool fg = (e.bits >> --e.bitsLeft) & 1;
            setDot(e.x, e.y, fontColourAt(e.x, e.y, fg));
            if (!walkNext()) finishCommand();
            return;
        }
        case 8: {                                                   // BMXL: a byte of linear -> rectangle
            const int v = readLinear(e.linear++);
            if (bpp == 16) {
                if (e.lowByte < 0) { e.lowByte = v; return; }
                setDot(e.x, e.y, e.lowByte | v << 8);
                e.lowByte = -1;
                if (!walkNext()) finishCommand();
                return;
            }
            for (int i = 0; i < 8 / bpp; i++) {
                setDot(e.x, e.y, v >> (8 - bpp * (i + 1)));
                if (!walkNext()) { finishCommand(); return; }
            }
            return;
        }
        case 9: {                                                   // BMLX: a dot of rectangle -> linear
            const int v = getDot(e.x, e.y);
            if (bpp == 16) { writeLinear(e.linear++, v & 0xff); writeLinear(e.linear++, v >> 8); }
            else {
                e.packed |= v << (8 - bpp * (e.packedDots + 1));
                if (++e.packedDots == 8 / bpp) { writeLinear(e.linear++, e.packed & 0xff); e.packed = e.packedDots = 0; }
            }
            if (!walkNext()) {
                if (e.packedDots) writeLinear(e.linear++, e.packed & 0xff);
                finishCommand();
            }
            return;
        }
        case 10: {                                                  // BMLL: a byte
            // Powergraph notes: DIX=0 counts both addresses up, DIX=1 both down; DIY nothing.
            writeLinear(e.linear, e.readAhead.front());
            e.readAhead.pop_front();
            e.linear = (e.linear + dx) & VRAM_MASK;
            if (e.readsLeft > 0) {
                e.readAhead.push_back(readLinear(e.linearSrc));
                e.linearSrc = (e.linearSrc + dx) & VRAM_MASK;
                e.readsLeft--;
            }
            if (--e.remaining <= 0) finishCommand();
            return;
        }
        case 11: {                                                  // LINE: MJ along the major axis
            setDot(e.x, e.y, fontColourAt(e.x, e.y, true));
            const bool yMajor = registers[44] & ARG_MAJ;
            if (yMajor) e.y = (e.y + dy) & 0xfff; else e.x = (e.x + dx) & 0x7ff;
            e.lineErr -= e.lineMi;
            if (e.lineErr < 0) {
                if (yMajor) e.x = (e.x + dx) & 0x7ff; else e.y = (e.y + dy) & 0xfff;
                e.lineErr += e.lineMj;
            }
            if (++e.lineStep > e.lineMj) finishCommand();
            return;
        }
        case 12: {                                                  // SRCH: towards DIX, FC (or not, NEQ)
            const bool equal = getDot(e.x, e.y) == fontColourAt(e.x, e.y, true);
            if (equal != (bool)(registers[44] & ARG_NEQ)) {
                commandStatus |= STATUS_BD;
                borderX = e.x & 0x7ff;
                finishCommand();
                return;
            }
            e.x += dx;
            if (e.x == e.searchEnd) { borderX = e.x & 0x7ff; finishCommand(); }
            return;
        }
        default: finishCommand(); return;
    }
}

// LMMC's and CMMC's byte the way SymbOS sends them, tens of thousands in a row 6 us apart: 4 bits a dot in a bit-map mode, on a
// whole byte, written as it is. 0: some other way (writeCommandData), 1: done, 2: and the command with it
UB_RAM int V9990::dataFast(int value) {
    Engine& e = engine;
    const int dots = e.op == 1 ? 2 : 8;
    if (!quick || (e.op != 1 && e.op != 5) || !e.wantsByte || (registers[6] & 0x83) != 0x81 || registers[45] != 12
        || (registers[46] & registers[47]) != 0xff || (registers[44] & ARG_DIX) || (e.x & 1) || e.nx - e.col < dots) return 0;
    const int iw = (256 << (registers[6] >> 2 & 3)) - 1, x = e.x & iw;
    Row r;
    if (x + dots > iw + 1 || !rowAt(e.x, e.y, r) || r.step != 1) return 0;
    int i = x >> 1;                                                 // (a row's bytes: from the two halves in turn)
    uint8_t *const half[2] = { r.p0, r.p1 };
    if (dots == 2) { uint8_t *const q = half[i & 1] + (i >> 1); *q = (uint8_t)value; }
    else for (int k = 0; k < 4; k++, i++, value <<= 2) {
        const int m = ((value & 0x80) ? 0xf0 : 0) | ((value & 0x40) ? 0x0f : 0), o = i & 1;
        uint8_t *const q = half[o] + (i >> 1);
        *q = (uint8_t)((registers[48 + o] & m) | (registers[50 + o] & ~m));
    }
    if (walkBy(dots)) return 1;
    finishCommand();
    return 2;
}

UB_RAM void V9990::writeCommandData(int value) {
    Engine& e = engine;
    // Powergraph notes: a command handing data to the CPU (LMCM) takes a write of P#2 as
    // the byte read; one wanting data (LMMC) takes only a write.
    if (e.op == 3 || e.op == 13) { readCommandData(); return; }
    if (e.op != 1 && e.op != 5) return;
    // /WAIT held the CPU until the engine was ready for this byte (ioWait); catch up
    // should the access have come early all the same.
    while (e.op >= 0 && !e.wantsByte) { e.nextUs += stepUs(e.op); engineStep(); }
    if (e.op < 0) return;
    if (e.op == 1 && bitsPerDot() == 16) {
        if (e.lowByte < 0) { e.lowByte = value; return; }           // low, then high (11.4)
        e.bits = e.lowByte | value << 8;
        e.lowByte = -1;
        e.bitsLeft = 1;
    } else {
        e.bits = value;
        e.bitsLeft = e.op == 5 ? 8 : 8 / bitsPerDot();
    }
    e.wantsByte = false;
    commandStatus &= ~STATUS_TR;
    if (quick) { while (e.op >= 0 && !e.wantsByte) if (!engineRun(8)) engineStep(); return; }
    if (e.nextUs < nowUs) e.nextUs = nowUs;
}

UB_RAM int V9990::readCommandData() {
    Engine& e = engine;
    if (e.op != 3 && e.op != 13) return 0xff;
    // /WAIT held the CPU until a byte was ready (ioWait); catch up should it not be
    while (e.op >= 0 && e.out.empty() && !e.walkDone) { e.nextUs += stepUs(e.op); engineStep(); }
    if (e.out.empty()) return 0xff;
    const int v = e.out.front();
    e.out.pop_front();
    if (e.out.empty()) {
        commandStatus &= ~STATUS_TR;
        if (e.walkDone) finishCommand();
        else if (!quick && e.nextUs < nowUs) e.nextUs = nowUs;
    }
    if (quick && e.op == 3) readAhead();
    return v;
}

// /WAIT. On a CPC the Z80 is let go only on the Gate Array's microsecond, which the
// caller rounds to.
double V9990::ioWait(int port, bool write, long long cpcCycles) {
    if (!handlesPort(port)) return 0;
    advanceTo(cpcCycles);
    const int id = port & 15;
    if (systemReset || id != 2) return 0;
    const Engine& e = engine;
    const bool toVdp = e.op == 1 || e.op == 5, toCpu = e.op == 3 || e.op == 13;
    if (toVdp)      // a byte while the engine still spends the last one: until it has
        return write && !e.wantsByte ? std::max(0.0, e.nextUs + e.bitsLeft * stepUs(e.op) - nowUs) : 0;
    if (toCpu) {    // a read (or the write standing for one) before the next byte is ready
        if (!e.out.empty() || e.walkDone) return 0;
        const int bpp = bitsPerDot();
        const int dots = bpp == 16 ? 1 : 8 / bpp - e.packedDots;
        const int left = (e.ny - e.row - 1) * e.nx + (e.nx - e.col);
        return std::max(0.0, e.nextUs + std::min(dots, left) * stepUs(e.op) - nowUs);
    }
    // Powergraph notes: reading P#2 when the command does not deal in data asserts /WAIT;
    // it is let go when the V9990 is done -- the command's end. With none, no wait.
    return !write && e.op >= 0 ? commandLeftUs() : 0;
}

// How long the running command has still to go: its steps left, at its step's time.
// SRCH stops at its first match, found here by looking ahead (the CPU being held, VRAM
// cannot change meanwhile, and SRCH writes none).
double V9990::commandLeftUs() const {
    const Engine& e = engine;
    if (e.op < 0 || e.wantsByte || !e.out.empty() || e.walkDone) return 0;
    const int bpp = bitsPerDot();
    const long long dots = (long long)(e.ny - e.row - 1) * e.nx + (e.nx - e.col);
    long long steps = dots;
    switch (e.op) {
        case 8: steps = bpp == 16 ? dots * 2 - (e.lowByte >= 0 ? 1 : 0) : (dots * bpp + 7) / 8; break;
        case 10: steps = e.remaining; break;
        case 11: steps = e.lineMj - e.lineStep + 1; break;
        case 12: {
            const int dir = (registers[44] & ARG_DIX) ? -1 : 1;
            const bool neq = registers[44] & ARG_NEQ;
            steps = 0;
            for (int x = e.x; ; x += dir) {
                steps++;
                if ((getDot(x, e.y) == fontColourAt(x, e.y, true)) != neq || x + dir == e.searchEnd) break;
            }
            break;
        }
        default: break;
    }
    return std::max(0.0, e.nextUs + steps * stepUs(e.op) - nowUs);
}

// PSET / ADVN (p.54): AXE/AXM and AYE/AYM move the pointer by one dot -- the internal
// one, wrapping in the image space (Powergraph notes), not DX/DY.
void V9990::movePointer(int opcode) {
    if (opcode & 0x01) pointerX = (pointerX + ((opcode & 0x02) ? -1 : 1)) & (imageWidth() - 1);
    if (opcode & 0x04) pointerY = (pointerY + ((opcode & 0x08) ? -1 : 1)) & (imageHeight() - 1);
}

// LMMV's colour (Powergraph notes). In P1/P2: "low byte of FC is always read for the
// colour" -- every dot, either layer (only a 16-bit dot takes a high byte: the one the last
// bit-map LMMV took). (0.2.4/0.2.5 alternated the low byte with that latched one, 0 after a
// reset: a P1 fill came out in stripes of the colour and of transparent 0.)
// Bit-map modes, DIX = 0: FC's low byte, then its high byte, byte by byte from each line's
// start -- not by the VRAM bank as for the other commands. DIX = 1 follows DX in a way not
// yet pinned down: the bank rule is kept there.
int V9990::lmmvColour(int column, int x, int y) const {
    const int bpp = bitsPerDot();
    const bool pattern = mode() == V9990Mode::P1 || mode() == V9990Mode::P2;
    const int low = registers[48], high = pattern ? lmmvHighByte : registers[49];
    if (!pattern && (registers[44] & ARG_DIX)) return fontColourAt(x, y, true);
    if (bpp == 16) return low | high << 8;
    const int byte = pattern ? low : ((column * bpp) / 8) & 1 ? high : low;
    if (bpp == 8) return byte;
    if (bpp == 4) return (x & 1) ? byte & 15 : byte >> 4;
    return byte >> (6 - 2 * (x & 3)) & 3;
}

} // namespace UB_V9990_NS
