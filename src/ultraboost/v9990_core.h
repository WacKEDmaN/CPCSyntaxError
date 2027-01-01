// v9990_core.h - Yamaha V9990 E-VDP-III (the GFX9000), at &FF60-&FF6F.
//
// SHARED CODE: the Ultraboost card's V9990 and the CPCSyntaxError emulator's GFX9000 are
// this one class (moved here from the emulator's src/core/v9990.{h,cpp}).
//   UB_V9990_NS        the namespace (the emulator builds it as cpcse; default ub)
//   UB_V9990_PICTURE   1: keep the field pictures (work/shown) as the emulator's monitor
//                      does; 0 (the card): no picture, renderLine() draws a line on demand
//   UB_V9990_EXTERNAL_VRAM 1: VRAM is memory given by V9990Vram::storage (the card's PSRAM)
//
//
// Built from the V9990 Application Manual (docs/reference/V9990-application-manual.pdf;
// tools/v9990page.py renders its pages). Chapter and page numbers below are the manual's
// printed ones. Where the manual is silent or wrong, "Powergraph notes" are tests of the
// V9990 on the CPC Powergraph board (the user's, 2026-10-03): what a real chip does.
//
// The chip runs its own raster from its own clocks -- XTAL 21.477 MHz, MCKIN 14.318 MHz,
// 25.175 MHz for B6 -- free of the CPC's: 13.3.12/13.3.13 give every line and field. Its
// picture goes to its own monitor, so it is drawn a line at a time as the raster reaches
// each line (a split made from a line interrupt shows where it was made), into a picture
// of every visible line of the field, borders included.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#ifndef UB_V9990_NS
#define UB_V9990_NS ub
#endif
#ifndef UB_V9990_PICTURE
#define UB_V9990_PICTURE 1
#endif
#ifndef UB_V9990_EXTERNAL_VRAM
#define UB_V9990_EXTERNAL_VRAM 0
#endif

namespace UB_V9990_NS {

#if UB_V9990_EXTERNAL_VRAM
// VRAM in memory the host owns. The card: PSRAM (storage), with the first 64K of each half
// (VRAM0 0-&FFFF, VRAM1 &40000-&4FFFF: both B1 pages, page 0 of the 512-wide modes) in SRAM
// (fast, 128K: VRAM0's then VRAM1's) when it is given. Set both before the V9990 is built. A run
// of VRAM is one block up to the next 64K line of its half (a picture row never crosses one).
struct V9990Vram {
    static inline uint8_t* storage = nullptr;
    static inline uint8_t* fast = nullptr;
    static constexpr size_t FAST_HALF = 0x10000;
    uint8_t* p = storage;
    uint8_t* f = fast;
    size_t n = 0;
    uint8_t* at(size_t i) const {
        return (f && (i & 0x3FFFF) < FAST_HALF) ? f + (((i >> 2) & FAST_HALF) | (i & (FAST_HALF - 1))) : p + i;
    }
    uint8_t& operator[](size_t i) { return *at(i); }
    const uint8_t& operator[](size_t i) const { return *at(i); }
    size_t size() const { return n; }
    size_t capacity() const { return n; }
    void assign(size_t count, uint8_t v) { n = count; std::memset(p, v, count); if (f) std::memset(f, v, 2 * FAST_HALF); }
};
#else
using V9990Vram = std::vector<uint8_t>;
#endif


inline constexpr int V9990_CPC_PORT_BASE = 0xff60;
inline constexpr int V9990_VRAM_SIZE = 512 * 1024;

// 10.11 (p.47): in the bit-map modes VRAM0 holds the even logical addresses and VRAM1 the
// odd ones, each at the logical address / 2. The vram array is VRAM0 then VRAM1.
int v9990TransformBx(int address);

// 8.3 (p.17): the display mode, from P#7 MCS and R#6/R#7.
extern bool rowAsked; extern const uint16_t* rowIs;   // renderLine15's row of 1024 dots left where it was made
enum class V9990Mode { P1, P2, B0, B1, B2, B3, B4, B5, B6, B7, Standby };
const char* v9990ModeName(V9990Mode mode);

// One line and one field of the raster (13.3.12 p.102, 13.3.13 p.103), in the master
// clock that drives the mode. A line starts at the HSYNC; a field at the top border.
extern uint32_t v9990LineWork[1152];   // (the card's row drawers: 4.5K, the most dots a line shows)
struct V9990Raster {
    double clockMHz = 21.47727;
    int lineClocks = 1368, hsync = 100, leftErase = 100, leftBorder = 56, display = 1024, rightBorder = 56;
    int clocksPerDot = 4;
    int topBorder = 41, displayLines = 212, bottomBorder = 37, totalLines = 313;
    int dots() const { return display / clocksPerDot; }
    int borderDots() const { return leftBorder / clocksPerDot; }
    int visibleDots() const { return (leftBorder + display + rightBorder) / clocksPerDot; }
    int visibleLines() const { return topBorder + displayLines + bottomBorder; }
    double lineUs() const { return lineClocks / clockMHz; }
    int displayStartClocks() const { return hsync + leftErase + leftBorder; }
};

// What the chip's monitor shows: every visible line of the last complete field (or, when
// interlaced, both fields woven), 0xAABBGGRR like the CPC's own picture.
struct V9990Picture {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
    // The YS output per dot (1 = transparent): what a genlock (the Video9000) lets the
    // external picture show through. Only with R#8 YSE on, never in B5/B6.
    std::vector<uint8_t> ys;
    V9990Mode mode = V9990Mode::B1;
    long long fields = 0;          // bumps with every field completed
    // Where it sits on the monitor, for a genlock: the first visible dot, in us after the
    // HSYNC, and the span of a line; the visible lines of a field (rows = lines, or twice
    // that interlaced).
    double startUs = 9.3, spanUs = 52.9;
    int lines = 290;
};

class MachineSnapshot;
class V9990 {
    friend class MachineSnapshot;   // the timeline leaves its pictures out of a snapshot
public:
    bool enabled = false;
    V9990Vram vram;
    std::array<uint8_t, 256> palette{};      // 64 entries x R,G,B,(unused)
    std::array<uint8_t, 64> registers{};
    int regSelect = 0;
    int readBuffer = 0;
    bool systemReset = false;                // P#7 SRS
    bool mcs = false;                        // P#7 MCS: 1 = MCKIN
    int outputControl = 0;                   // P#F: the GFX9000's superimpose control
    bool outputControlWritten = false;       // a program has set P#F since the reset
    void raise(int flag) { __atomic_fetch_or(&pendingIrq, flag, __ATOMIC_SEQ_CST); }   // (the card: from both cores)
    int pendingIrq = 0;                      // P#6: b2 CE, b1 HI, b0 VI
    int commandStatus = 0;                   // P#5 TR, BD, CE
    int borderX = 0;                         // R#53/54
    // Vertical scroll, as the V9990 does it (openMSX's V9990, its renderer "verified";
    // the manual's R#17-24, p.84, says nothing of when a write takes effect). R#18/R#22,
    // the high bits, are taken at the start of a field. A write of R#17/R#21, the low
    // byte, while the display is on restarts that layer's vertical count: each line after
    // the write shows the next row from the scroll value. The line bases are the raster
    // lines the counts run from -- the top border's end at a field start.
    int scrollAYHigh = 0, scrollBYHigh = 0;
    // The card: its DVI renderer latches SCAY's high bits at the start of its own frame (it
    // runs at its own pace, not the chip's raster), so a page flip never lands mid-picture.
    bool externalScrollLatch = false;
    uint32_t fieldsDone = 0;   // fields ended since power-on
    // The card's scroll (R#17-24), queued so it takes effect between pictures: at a field's
    // start, or on the card at its DVI renderer's row 0 (applyQueuedScroll).
    int queuedScroll[8] = {};
    bool scrollQueued = false;
    void queueScroll(const int v[8]) { for (int i = 0; i < 8; i++) queuedScroll[i] = v[i] & 0xff; scrollQueued = true; }
    void applyQueuedScroll() {
        if (!scrollQueued) return;
        for (int i = 0; i < 8; i++) registers[17 + i] = (uint8_t)queuedScroll[i];
        scrollQueued = false;
    }
    int reg(int r) const { return registers[r & 63]; }
    void setReg(int r, int v) { registers[r & 63] = (uint8_t)v; }
    int scrollALineBase = 0, scrollBLineBase = 0;
    V9990Mode rasterMode = V9990Mode::Standby;   // the mode `raster` was made for (as the field started)
    bool rasterStale() const { return mode() != rasterMode; }   // the mode changed since: its lines aren't laid out yet
    bool pictureMoved = false;               // a field ended that a SCAY / SCBY write had moved: the next one is another picture (the card's drawer clears it)
    bool fieldDisplayOn = false;             // R#8 DISP as the field started
    // Powergraph notes: PSET / ADVN / LINE work on an internal X and Y, not on DX/DY.
    // X is taken from DX only by a command with AXE = AXM = 0; a write of R#38 or R#39
    // sets Y at once. Both wrap in the image space.
    int pointerX = 0, pointerY = 0;
    int pointHighByte = 0;                   // the high byte of the last 16-bit POINT
    int lmmvHighByte = 0;                    // FC's high byte as the last bit-map LMMV took it

    // A command still exchanging data with the CPU (LMMC, CMMC out; LMCM, POINT in).
    // The command engine (chapter 11), run in time (v9990.cpp): a step a dot -- a byte for
    // BMXL and BMLL -- each taking the time openMSX measured for it.
    struct Engine {
        int op = -1;                 // R#52's OP of the command running; -1 = none
        uint32_t kept[2] = {};      // LMCM: the last four bytes of each half read, and where they are (one access to the card's PSRAM, not four)
        const uint8_t* keptAt[2] = {};
        double nextUs = 0;           // when its last step ended (the next starts there)
        int x0 = 0, x = 0, y = 0, sx0 = 0, sx = 0, sy = 0;   // the rectangle walk (LMMM's source)
        int col = 0, row = 0, nx = 0, ny = 0;
        bool walkDone = false;       // every dot done; LMCM / POINT may still hold bytes
        int linear = 0, linearSrc = 0, remaining = 0, readsLeft = 0;   // BMxx / CMMM addresses
        int bits = 0, bitsLeft = 0;  // the byte being spent: its value, the dots (bits) left
        int lowByte = -1;            // 16 bits a dot: the low byte, waiting for the high
        int packed = 0, packedDots = 0;                       // LMCM / BMLX: dots into a byte
        int fetched = 0;             // CMMK: font bytes taken
        int lineStep = 0, lineErr = 0, lineMj = 0, lineMi = 0, searchEnd = 0;
        bool wantsByte = false;      // LMMC / CMMC: TR, waiting for the CPU's byte
        struct Bytes {               // (three at the most: no heap, a command starts in no time)
            uint8_t v[4], n = 0;
            bool empty() const { return !n; }
            int front() const { return v[0]; }
            void push_back(int b) { v[n++ & 3] = (uint8_t)b; }
            void pop_front() { v[0] = v[1]; v[1] = v[2]; v[2] = v[3]; n--; }
            void clear() { n = 0; }
        };
        Bytes out;                   // LMCM / POINT: bytes for the CPU (TR while any)
        Bytes readAhead;             // BMLL: source bytes read ahead of the writes
    };
    Engine engine;
    // The card: commands run as fast as it can, not in the V9990's time. The bytes of LMMC, CMMC and LMCM are done with the
    // access itself, the rest by engineWork: about `work` words of VRAM (4 dots at 4 bits) at once; true while one runs
    bool quick = false;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    // The emulator's card: quick, but in the time the real card takes (v9990_timing.h): us for one unit of engineWork's `work`,
    // asked before each run. 0: no time at all
    double (*pace)(const V9990&, double& row) = nullptr;           // (row: what each row of it takes besides, us)
#endif
    bool engineWork(int work);
    bool engineBusy() const { return engine.op >= 0 && !engine.wantsByte && engine.out.empty() && !engine.walkDone; }   // (not waiting for the CPU)
    int portWrite(int id, int value);
    bool small() const { return (engine.op == 2 || engine.op == 4) && engine.ny * (engine.nx + 16) <= 256; }   // (a letter: done with the write that starts it)
    int portRead(int id);
    int statusRest = 0;                      // P#5's other bits (the raster's), as core 0 last found them
    int statusNow() const { return (commandStatus & 0x91) | statusRest; }
    int outNext() const { return engine.op == 3 && engine.out.n > 1 ? engine.out.v[1] : -1; }       // LMCM: the byte after it, if it is there already
    int outNow() const { return (engine.op == 3 || engine.op == 13) && !engine.out.empty() ? engine.out.front() : 0xff; }
    double stepOf(int op) const { return stepUs(op); }              // a step of it on a real V9990, us

    // The raster: where the chip is.
    V9990Raster raster;
    double nowUs = 0;          // the chip's time, in microseconds of the CPC's clock
    double lineStartUs = 0;
    int line = 0;              // 0 = the first top-border line
    int field = 0;             // interlace: 0 = first field, 1 = second
    bool hiFiredThisLine = false;

    V9990();
    void setEnabled(bool on);
    void reset();
    bool handlesPort(int port) const;
    // The CPC's time rides with every access, in its 4 MHz T-states, so status and
    // interrupts are read where the raster really is.
    int readPort(int port, long long cpcCycles);
    bool writePort(int port, int value, long long cpcCycles);
    void advanceTo(long long cpcCycles);
    // The /INT pin: low while an enabled flag is set (R#9 masks P#6). A level, not an
    // edge -- held until the program writes the flag back to P#6.
    bool intAsserted() const { return enabled && (pendingIrq & registers[9] & 7) != 0; }
    // /WAIT (pin description p.5: "active (Low) while VDP is busy when reading or writing
    // from CPU is executed"): how long an access at `port` made at cpcCycles is held, in
    // us -- until the V9990 is done with what it is busy with, never for good.
    double ioWait(int port, bool write, long long cpcCycles);
    static const char* commandName(int op);
#if UB_V9990_PICTURE
    const V9990Picture& picture() const { return shown; }
#endif
    // What a CPU read of `port` would return now, with no side effect (the card stages
    // every read before the CPC makes it; readPort then does the side effect).
    int peekPort(int port) const;
    // One visible line of the field as the display shows it now (raster.visibleDots()
    // dots, 0xAABBGGRR; alpha 0 = YS). The card's DVI output draws with it.
    void renderLine(int visibleLine, uint32_t* out) { drawLineColours(visibleLine, out); }
    // The same line straight to `width` RGB332 dots (the card's DVI: red 3 bits at the top,
    // green 3, blue 2 at the bottom), scaled as v9990_render_row scales: the bit-map modes at
    // 2, 4 or 8 bits a dot (not YJK/YUV) with the cursors off. Reads the image row once and
    // looks each dot up in a colour table kept between lines. false: not one it does (the
    // caller uses renderLine).
    // index: the palette's entry (0-63) of each dot instead, for the palette modes (the DVI then
    // looks the V9990's own 15-bit colour up as a line goes out); false for BD8 too then.
    bool renderLine332(int visibleLine, uint8_t* dst, int width, bool index = false);
    // the same at 16 bits, G5 R5 B5 as the V9990 has it: every colour kept (v9990_core.cpp)
    bool renderLine15(int visibleLine, uint16_t* dst, int width, const uint8_t* s0 = nullptr, const uint8_t* s1 = nullptr, int sbase = -1);
    int rowBase(int visibleLine, int* lineBytes) const;
    // The row drawers twice from one source: these in flash, and copies (..E) in the SymbOS engine's SRAM (engine.h).
    // Each ..T<E> is the source, and calls its own kind of the others
    bool renderLine15E(int visibleLine, uint16_t* dst, int width, const uint8_t* s0, const uint8_t* s1, int sbase);
    int rowBaseE(int visibleLine, int* lineBytes) const;
    template <bool E> bool renderLine15T(int visibleLine, uint16_t* dst, int width, const uint8_t* s0, const uint8_t* s1, int sbase);
    template <bool E> int rowBaseT(int visibleLine, int* lineBytes) const;
    // the card's overlay (copro.h, OVERLAY): a picture of its own at 8 or 16 bits a dot, shown where a 4 bit
    // image has the colour `key` inside x y w h (dots of the display, wherever R#17-20 scroll the image). renderLine15 puts them in, as overlayOrder says.
    // Two more than there are slots, so that a change is whole: written into one not shown, then overlayNow says which (-1: none)
    struct Overlay { int16_t x, y, w, h, stride; uint8_t key; bool twice, wide, image; uint8_t rows; const uint8_t* lo; const uint8_t* hi; };   // (small: this object is on the heap, and SRAM is short)
    // rows > 0: a picture of colour numbers, `stride` dots across and so many rows, made w by h as it is drawn; lo: the dots, a byte each, hi: its
    // 256 colours (16 bits, b15 0; the same for all such overlays). On the card only the SymbOS engine draws one
    static uint32_t overlayStep(const Overlay& o) { return ((uint32_t)o.stride << 16) / (uint32_t)o.w; }
    static constexpr int OVERLAYS = 8;
    Overlay overlays[OVERLAYS + 2] = {};
    volatile int8_t overlayNow[OVERLAYS] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    volatile uint8_t overlayMask = 0;                            // the slots on, a bit each
    volatile uint8_t overlayAlone = 0;                           // the slots without the V9990's cursors over them: none are drawn while one is on
    volatile uint32_t overlayOrder = 0x37654210;                 // the slots from front (b3-0) to back
    // the rows of them brought into SRAM for the line being drawn (v9990_port.h: 8, ended by a from of null), or null
    struct OverlayBytes { const uint8_t *from, *odd, *at; int bytes; };
    const void* overlayRows = nullptr;
    // the parts of o's row a line shows (where the image has its key), as words of each half: from, to, at most max of them
    int overlayRuns(const Overlay& o, const uint8_t* group, const uint8_t* v0, const uint8_t* v1, uint16_t run[][2], int max) const;
    int overlayRunsE(const Overlay& o, const uint8_t* group, const uint8_t* v0, const uint8_t* v1, uint16_t run[][2], int max) const;
    // a 4 bit image row, 16 dots at a time: the one colour they are, or 16 (overlayRuns needs it)
    void overlayGroups(const uint8_t* v0, const uint8_t* v1, uint8_t group[128]) const;
    void overlayGroupsE(const uint8_t* v0, const uint8_t* v1, uint8_t group[128]) const;
    template <bool E> void overlayGroupsT(const uint8_t* v0, const uint8_t* v1, uint8_t group[128]) const;
    template <bool E> int overlayRunsT(const Overlay& o, const uint8_t* group, const uint8_t* v0, const uint8_t* v1, uint16_t run[][2], int max) const;
    int overlayLine(int visibleLine) const { const int av = registers[16] >> 4, y = visibleLine - raster.topBorder + (av < 8 ? av : av - 16); return (registers[7] & 0x06) == 0x06 ? 2 * y + field : y; }
    bool overlayAny() const { return overlayMask; }
    // a 4 bit image row's dots as colours, the overlays in it (..E: the SymbOS engine's copy)
    void compose(int visibleLine, int imageY, int scrollX, const uint8_t* v0, const uint8_t* v1, uint16_t* row, const uint16_t* lut) const;
    void composeE(int visibleLine, int imageY, int scrollX, const uint8_t* v0, const uint8_t* v1, uint16_t* row, const uint16_t* lut) const;
    template <bool E> void composeT(int visibleLine, int imageY, int scrollX, const uint8_t* v0, const uint8_t* v1, uint16_t* row, const uint16_t* lut) const;
    // the two cursors on a display line, for the fast line drawers: their 32 dots each, the colour (0: the image's,
    // turned over); cursorPut puts them on an output line
    struct CursorLine { int x; uint32_t bits; uint32_t colour; bool eor; uint8_t entry; };
    int cursorLine(int displayY, CursorLine out[2]) const; int lineCursors(int visibleLine, CursorLine out[2], bool index) const;
    // The coprocessor's fast dots: a bit-map mode with all 512K of VRAM (so a dot is one place:
    // logical y * width * bpp / 8 + x * bpp / 8, VRAM0 the even bytes, VRAM1 the odd). Its bits
    // a dot and image size; false: go through putDotPlain / getDot.
    bool bitmapLayout(int* bpp, int* width, int* height) const;
    // Anything on the chip's monitor (not in stand-by, and fitted).
    bool displaying() const { return enabled && !systemReset && mode() != V9990Mode::Standby; }

    V9990Mode mode() const;
    V9990Raster rasterFor(V9990Mode m, int fieldIndex) const;
    int readStatus() const;
    // R#8 VSL (p.82): 00 128K, 01 256K, 10 512K; 11 acts as 512K (Powergraph notes).
    int vramBytes() const;
    // The debugger's views. The image space a line at a time, coloured as the display
    // colours it (9.1: BP2..BD16, YJK/YUV; P1/P2 through each layer's PLTO, sprite patterns
    // through the palette of a sprite that shows them, dot 0 the back drop). P1 lays its
    // layers side by side: view columns 0-255 are layer A, 256-511 layer B. A palette
    // entry. Both 0xAABBGGRR, opaque.
    int imageViewWidth() const;
    int imageViewHeight() const;
    int imageViewX(int column) const;        // the image X (for getDot/dotAddress) a column shows
    void imageViewLine(int y, uint32_t* out) const;   // imageViewWidth() dots
    uint32_t paletteEntry(int index) const { return paletteColour(index) | 0xff000000u; }
    int vramWriteAddress() const { return vramAddress(0); }    // R#0-2
    int vramReadAddress() const { return vramAddress(3); }     // R#3-5
    int vramIndex(int cpuAddress) const { return mapCpuAddress(cpuAddress); }   // P#0's address -> vram[]
    int readRegister(int index) const;
    void writeRegister(int index, int value);

    // image space (10.1-10.9): the dot a command or the display addresses
    int bitsPerDot() const;
    int imageWidth() const;
    int imageHeight() const;
    int dotAddress(int x, int y) const;      // physical vram index of the byte holding the dot
    int getDot(int x, int y) const;
    void setDot(int x, int y, int source);   // through LOP, TP and WM (11.2 p.53)
    void putDotPlain(int x, int y, int value);   // no LOP, TP or WM (the Ultraboost coprocessor)
    int fontColourAt(int x, int y, bool foreground) const;

private:
#if UB_V9990_PICTURE
    V9990Picture work, shown;
#endif
    int wordAt(int index) const { return registers[index] | registers[index + 1] << 8; }
    int vramAddress(int base) const;
    void setVramAddress(int base, int address);
    int mapCpuAddress(int address) const;
    void advancePalettePointer();
    uint32_t paletteColour(int index) const;

    // raster
    void beginLine();
    void endField();
    void latchFieldScroll();
    void drawLine(int visibleLine);
    void drawLineColours(int visibleLine, uint32_t* out);
    uint32_t bitmapDot(int x, int imageY) const;
    uint32_t yjkDot(int x, int imageY, bool yuv) const;
    uint32_t cursorOver(uint32_t colour, int displayX, int displayY) const;
    uint32_t p1Dot(int displayX, int displayY, int rowA, int rowB) const;
    uint32_t p2Dot(int displayX, int displayY, int rowA) const;
    int patternDot(int nameBase, int patternBase, int patternsPerRow, int rowBytes, int x, int y, bool p2) const;
    struct LineSprite { int x; bool behind; int palette; int address; };
    std::vector<LineSprite> lineSprites;
    void collectSprites(int displayY, bool p2);
    std::optional<uint32_t> spriteDot(int displayX, bool frontOpaque, bool p2) const;
    int scrolledY(int displayY, int scrollY, int imageLines) const;

    // commands (chapter 11)
    int sourceX() const { return wordAt(32) & 0x7ff; }
    int sourceY() const { return wordAt(34) & 0xfff; }
    int destX() const { return wordAt(36) & 0x7ff; }
    int destY() const { return wordAt(38) & 0xfff; }
    int sizeX() const { int v = wordAt(40) & 0x7ff; return v ? v : 2048; }
    int sizeY() const { int v = wordAt(42) & 0xfff; return v ? v : 4096; }
    int linearSource() const { return (registers[32] | (wordAt(34) & 0x7ff) << 8) & (V9990_VRAM_SIZE - 1); }
    int linearDest() const { return (registers[36] | (wordAt(38) & 0x7ff) << 8) & (V9990_VRAM_SIZE - 1); }
    int linearSize() const;
    void startCommand(int opcode);
    void finishCommand();
    void writeCommandData(int value);
    int dataFast(int value);
    int readCommandData();
    void movePointer(int opcode);
    double stepUs(int op) const;
    void runEngine(double untilUs);
    void engineStep();
    // A run of dots at once (as the steps would, dot for dot). An image row as words, the left byte on top, wherever its bytes are
    struct Row { uint8_t *p0, *p1; int step; int wm; bool half0, half1; };
    bool rowAt(int x, int y, Row& r);
    int engineRun(int steps);
    int engineRunRare(int steps);
    bool walkBy(int dots);
    static uint32_t rowBits(const Row& r, int x, int bpp);
    uint32_t keptBits(const Row& r, int x, int bpp);
    void nextOut();
    void readAhead();
    void startRare(int opcode);
    bool walkNext();
    double commandLeftUs() const;
    int dotLogical(int x, int y) const;
    int readLinear(int address) const { return vram[v9990TransformBx(address)]; }
    // A VRAM smaller than 512K (VSL) leaves the upper address lines undriven: a write
    // lands in every mirror of the byte, a read comes from the first.
    void storeVram(int physical, int value);
    int loadVram(int physical) const;
    int lmmvColour(int column, int x, int y) const;
    void writeLinear(int address, int value);
};

} // namespace UB_V9990_NS
