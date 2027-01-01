// CPCSyntaxError: the Ultraboost card. See ultraboost.h.
#include "ultraboost.h"
#include "debug_report.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>

#include "v9990_core.h"     // the card's own V9990 (ub::V9990), NOT the GFX9000

#include "bus.h"            // the firmware's headers (src/ultraboost: a copy of firmware/src)
#include "splash.h"
#include "copro.h"
#include "engine.h"
#include "devices.h"
#include "hal.h"
#include "roms_builtin.h"
#include "v9990_port.h"
#include "cpcvid.h"
#include "dvi.h"            // (the picture's size on the output: dvi_picture)
#include "sound.h"

// ---------------------------------------------------------------- the host's bus + HAL
// What bus.c and hal_pico.c are on the card.
namespace {
const uint8_t* selectedImage = nullptr;     // the slot rom_addr serves, or none
bool intLine = false;
std::vector<rom_builtin_t> builtinTable;
std::function<long long()> cardClock;
cpcse::UltraboostCard::BusMaster* cardBus = nullptr;      // the machine, for the card as its bus's master
bool busMayTake = false;                                // between two instructions (UltraboostCard::advance)
std::function<long long()> cardMicros;                  // the hardware's microseconds (bus_now: sound.c's clock)
std::vector<uint8_t> waveRom;                           // Yamaha's YRW801, when the user has one (setWaveRom)
std::vector<uint8_t> cardMemory(8u * 1024 * 1024, 0);   // the card's PSRAM
std::vector<uint8_t> cardStore(1024u * 1024u, 0xFF);    // the card's flash store (1 MB)
std::string cardStoreFile;                              // where it is kept between runs
constexpr size_t PROG_FROM = 0x140000, PROG_TO = 0xF00000;   // a card program's data and the program (card_prog.h), in a file beside it
std::vector<uint8_t> progFlash;                         // the flash as they see it: 16 MB (made when it is first wanted)
std::string progFile() { return cardStoreFile.empty() ? std::string() : std::filesystem::path(cardStoreFile).replace_filename("ultraboost_prog.bin").string(); }
// The frame store dvi.c lends cpcvid on the card (the frame buffer less the CPC's line buffers)
std::vector<uint8_t> cpcStore(153600 - 2 * (8 + 2 + 1 + 1280 + 2) * 4);
}

// An event's time as the card's clock would give it (CPCVID_TICK_HZ): the hardware's microseconds,
// CPCSE_UB_PPM parts per million fast or slow, CPCSE_UB_JITTER ticks either way at random, and
// CPCSE_UB_PHASE ticks into the microsecond (default 6: the middle)
static uint32_t eventTicks(const std::function<long long()>& clock) {
    static double scale = -1, phase = 6;
    static int jitter = 0;
    static uint32_t seed = 12345;
    if (scale < 0) {
        const char* p = std::getenv("CPCSE_UB_PPM");
        scale = (CPCVID_TICK_HZ / 1e6) * (1.0 + (p ? std::atof(p) : 0.0) * 1e-6);
        if (const char* j = std::getenv("CPCSE_UB_JITTER")) jitter = std::atoi(j);
        if (const char* f = std::getenv("CPCSE_UB_PHASE")) phase = std::atof(f);
        if (const char* o = std::getenv("CPCSE_UB_OFFSET")) phase += std::atof(o) * (CPCVID_TICK_HZ / 1e6);   // (the card out of step by o us)
    }
    const long long us = clock ? clock() : 0;
    double t = (double)us * scale + phase;
    if (jitter > 0) { seed = seed * 1664525u + 1013904223u; t += (int)(seed >> 16) % (2 * jitter + 1) - jitter; }
    return (uint32_t)(long long)t;
}

extern "C" {
uint8_t io_read_table[256];
const rom_builtin_t* rom_builtin = nullptr;
unsigned rom_builtin_count = 0;

void bus_init(void) {}
uint32_t bus_now(void) { return eventTicks(cardMicros); }   // TIMER1 (BUS_TICK_HZ), as the events' times
bool bus_next_event(bus_event_t*) { return false; }
void bus_poll(void) {}
void bus_select_rom(const uint8_t* image) { selectedImage = image; }

void hal_control_init(void) { intLine = false; }
void hal_set_int(bool asserted) { intLine = asserted; }
bool hal_reset_low(void) { return false; }      // the host calls devices_reset() itself
long long hal_now_cycles(void) { return cardClock ? cardClock() : 0; }
void hal_v9990_lock(void) {}
void hal_v9990_unlock(void) {}
const uint8_t* hal_wave_rom(void) { return waveRom.size() == 0x200000 ? waveRom.data() : nullptr; }   // (the OPL4's sample ROM)
uint8_t* hal_card_memory(void) { return cardMemory.data(); }
const uint8_t* hal_card_cached(uint32_t at, uint32_t) { return cardMemory.data() + at; }
uint8_t* hal_card_private(uint32_t at) { return cardMemory.data() + at; }
void hal_card_private_end(void) {}
uint32_t hal_card_memory_size(void) { return (uint32_t)cardMemory.size(); }
const uint8_t* hal_store_read(uint32_t offset) { return offset < cardStore.size() ? cardStore.data() + offset : nullptr; }
bool hal_store_write(uint32_t offset, const uint8_t* data, uint32_t len) {
    if (offset % 4096u || len % 4096u || offset + len > cardStore.size()) return false;
    std::copy(data, data + len, cardStore.begin() + offset);
    if (!cardStoreFile.empty()) { std::ofstream f(cardStoreFile, std::ios::binary); f.write((const char*)cardStore.data(), (std::streamsize)cardStore.size()); }
    return true;
}

uint8_t* hal_prog_flash(void) {
    if (progFlash.empty()) {
        progFlash.assign(0x1000000 + 8, 0xFF);
        if (const std::string name = progFile(); !name.empty()) { std::ifstream f(name, std::ios::binary); if (f) f.read((char*)progFlash.data() + PROG_FROM, (std::streamsize)(PROG_TO - PROG_FROM)); }
    }
    return progFlash.data();
}
void hal_prog_write(uint32_t at, const void* data, uint32_t len) {
    if (at < PROG_FROM || at > PROG_TO || len > PROG_TO - at || !hal_prog_flash()) return;
    const uint8_t* const d = static_cast<const uint8_t*>(data);
    if (std::equal(d, d + len, progFlash.begin() + at)) return;
    std::copy(d, d + len, progFlash.begin() + at);
    const std::string name = progFile();
    if (name.empty()) return;
    std::error_code none;
    if (std::filesystem::file_size(name, none) != PROG_TO - PROG_FROM || none) {     // (a new file: whole)
        std::ofstream f(name, std::ios::binary);
        f.write((const char*)progFlash.data() + PROG_FROM, (std::streamsize)(PROG_TO - PROG_FROM));
        return;
    }
    std::fstream f(name, std::ios::in | std::ios::out | std::ios::binary);
    f.seekp((std::streamoff)(at - PROG_FROM));
    f.write((const char*)d, (std::streamsize)len);
}

void hal_dma_fill32(void* dst, uint32_t word, uint32_t words) {   // (the card: a DMA channel)
    uint32_t* d = static_cast<uint32_t*>(dst);
    for (uint32_t i = 0; i < words; i++) d[i] = word;
}
void hal_dma_copy32(void* dst, const void* src, uint32_t words) { std::memcpy(dst, src, (size_t)words * 4); }
void hal_dma_wait(void) {}
void hal_dma_copy16(void* dst, const void* src, uint32_t halves) { std::memcpy(dst, src, (size_t)halves * 2); }
bool hal_dma_busy(void) { return false; }

// The CPC's bus driven by the card (firmware: hal_bus.c), each access 2 us and a bit as there.
// CPCSE_UB_NOBUS=1: a card without the level shifter (/BUSAK never answers)
int hal_bus_take(void) {
    static const bool none = std::getenv("CPCSE_UB_NOBUS") != nullptr;
    if (none) return 0;
    if (!busMayTake || !cardBus || !cardBus->hold) return -1;
    cardBus->hold(true);
    cardBus->run(1);                    // (the Z80 at the end of its machine cycle)
    return 1;
}
void hal_bus_give(void) { cardBus->hold(false); }
// 2.6 us each, 5.4 with the CPC's picture on HDMI, as the card does it (the console's "bustest", 2026-12-24)
static void busTime() { static int n = 0; n += cpcvid_screen ? 54 : 26; cardBus->run(n / 10); n %= 10; }
void hal_bus_write(uint16_t a, uint8_t d) { cardBus->write(a, d); busTime(); }
uint8_t hal_bus_read(uint16_t a) { busTime(); return (uint8_t)cardBus->read(a); }
void hal_bus_out(uint16_t port, uint8_t d) { cardBus->out(port, d); busTime(); }
bool hal_bus_settle(void) { cardBus->run(5); return true; }   // (the screen model takes each write as it is made)
}

namespace cpcse {

static bool isCardPort(int port) { return (port & 0xffc0) == 0xff40 || (port & 0xfffc) == 0xffc4; }   // &FF40-&FF7F, and its OPL4's &FFC4-&FFC7

// The card whose machine's clock the firmware's globals use: the card fitted (powered up) last;
// each card keeps its own machine's clock (ownClock) to take them back. A machine that is deleted
// must not leave its clock or its V9990 there: the next card would call them.
static const UltraboostCard* clockOwner = nullptr;

UltraboostCard::UltraboostCard() = default;

UltraboostCard::~UltraboostCard() {
    if (chip && v9990_chip() == chip) v9990_attach(nullptr);   // the firmware must not keep a deleted chip
    delete chip;
    if (clockOwner != this) return;
    clockOwner = nullptr;
    cardBus = nullptr;
    cardClock = nullptr;
    selectedImage = nullptr;
}

void UltraboostCard::attach(std::function<long long()> clock) {
    ownClock = std::move(clock);
    cardClock = ownClock;
    clockOwner = this;
}

void UltraboostCard::advance(long long cycles) {
    if (!enabled || !chip) return;
    chip->advanceTo(cycles);
    intLine = chip->intAsserted();      // what stage_all gives hal_set_int (the card's only /INT)
    // Core 0 looks for work all the time on the card. The timing model (copro.c) starts each
    // command, and each Mandelbrot row, at the card's own time; until then this returns at once.
    busMayTake = true;
    copro_task();
    engine_task();
    busMayTake = false;
}

bool UltraboostCard::v9990Displaying() const { return enabled && chip && chip->displaying() && (chip->reg(8) & 0x80); }

void UltraboostCard::setWaveRom(std::vector<uint8_t> rom) { waveRom = std::move(rom); }
int UltraboostCard::setRomFolder(const std::string& folder) {
    romFolder = folder;
    images.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) return 0;
    static const std::regex name(R"(^([0-9]+)_(.+)\.rom$)", std::regex::icase);
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file()) continue;
        const std::string file = entry.path().filename().string();
        std::smatch m;
        if (!std::regex_match(file, m, name)) continue;
        const int number = std::stoi(m[1].str());
        if (number > 255) continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
        if (data.size() > 16384) data.resize(16384);
        images.push_back({ number, m[2].str(), std::move(data) });
    }
    std::sort(images.begin(), images.end(), [](const Image& a, const Image& b) { return a.number < b.number; });
    return (int)images.size();
}

void UltraboostCard::powerUp() {
    cardClock = ownClock;               // this card's machine's clock, whatever machine was made since
    clockOwner = this;
    cardBus = &busMaster;
    builtinTable.clear();
    for (const Image& i : images)
        builtinTable.push_back({ (uint8_t)i.number, i.name.c_str(), i.data.data(), (uint32_t)i.data.size() });
    rom_builtin = builtinTable.empty() ? nullptr : builtinTable.data();
    rom_builtin_count = (unsigned)builtinTable.size();
    std::fill(std::begin(io_read_table), std::end(io_read_table), 0xff);   // bus_init
    std::fill(cardMemory.begin(), cardMemory.end(), 0);
    std::fill(cardStore.begin(), cardStore.end(), 0xFF);   // the flash: as the file left it
    if (storeFile != cardStoreFile) progFlash.clear();
    cardStoreFile = storeFile;
    if (!storeFile.empty()) { std::ifstream f(storeFile, std::ios::binary); if (f) f.read((char*)cardStore.data(), (std::streamsize)cardStore.size()); }
    selectedImage = nullptr;
    // The card's V9990, as its firmware makes one (v9990_port.cpp make_chip): its own chip.
    if (!chip) { chip = new ub::V9990(); chip->setEnabled(true); }
    v9990_attach(chip);
    cardMicros = microsClock;
    sound_init();                       // (before devices_init: its reset quiets the chips)
    devices_init();
    if (const char* t = std::getenv("CPCSE_UB_PLACE")) place_test = (uint8_t)std::atoi(t);   // (1: the 3D part and the OPL4 lent after every command, no one's memory then: engine.h)
    cpcvid_set_store(cpcStore.data(), (uint32_t)cpcStore.size());
    cpcvid_recording = 1;               // (its own store: always recording)
}

// The HDMI output's sound up to now: 48 kHz stereo pairs appended to out. The chips the machine plays
// itself are left out (withCpc false: the CPC's own AY; withPlayCity false: a PlayCity card is fitted).
void UltraboostCard::hdmiSound(std::vector<int16_t>& out, bool withCpc, bool withPlayCity, double opl4Level) {
    if (!enabled) return;
    sound_cpc_mix = withCpc; sound_pc_mix = withPlayCity; sound_host_opl4 = (float)opl4Level;
    int16_t buf[2 * 1024];
    for (unsigned n; (n = sound_host_make(bus_now(), buf, 1024)) > 0; ) out.insert(out.end(), buf, buf + 2 * n);
}

void UltraboostCard::setEnabled(bool on) {
    if (on) powerUp();                  // a power cycle: slots reload from the images
    else { selectedImage = nullptr; v9990_attach(nullptr); }
    enabled = on;
}

void UltraboostCard::reset() {
    if (enabled) devices_reset();
}

bool UltraboostCard::handlesReadPort(int port) const {
    return enabled && isCardPort(port & 0xffff);
}

int UltraboostCard::readPort(int port) {
    devices_poll();                     // core 1 keeps staging between events
    const uint8_t value = io_read_table[(uint8_t)port];
    const bus_event_t ev{ true, (uint16_t)(port & 0x3fff), value, eventTicks(microsClock) };
    devices_event(&ev);                 // the read record comes after the byte was served
    copro_task();                       // core 0
    engine_task();
    devices_poll();
    return value;
}

void UltraboostCard::otherRead(int port, int value) {
    if (!enabled || (port & 0xc000) != 0xc000) return;
    const bus_event_t ev{ true, (uint16_t)(port & 0x3fff), (uint8_t)value, eventTicks(microsClock) };
    devices_event(&ev);
}

void UltraboostCard::memoryWrite(int address, int value) {
    if (enabled) cpcvid_write((uint16_t)address, (uint8_t)value, false, eventTicks(microsClock));   // wr_strobe, /IORQ high
}

void UltraboostCard::intEdge() { if (enabled) cpcvid_int(eventTicks(microsClock)); }
void UltraboostCard::ppiRead(int value) { if (enabled) cpcvid_ppi((uint8_t)value, eventTicks(microsClock)); }

void UltraboostCard::writePort(int port, int value) {
    if (!enabled) return;
    port &= 0xffff;
    cpcvid_write((uint16_t)port, (uint8_t)value, true, eventTicks(microsClock));   // wr_strobe sees every write
    if ((port & 0xc000) != 0xc000) return;          // io_strobe: A15 = A14 = 1 only
    const bus_event_t ev{ false, (uint16_t)(port & 0x3fff), (uint8_t)value, eventTicks(microsClock) };
    devices_event(&ev);
    copro_task();                       // core 0
    engine_task();
    devices_poll();
}

int UltraboostCard::readUpperRom(int address) const {
    if (!enabled || !selectedImage) return -1;
    return selectedImage[address & 0x3fff];
}

// Once a frame: a new HDMI picture, and core 1 keeps the CPC screen model up. Core 0's work
// runs from advance() at the card's own times (copro.c, the timing model).
void UltraboostCard::tick() {
    frames++;                           // (a new HDMI picture: the GUI draws it again)
    cpcvid_run(eventTicks(microsClock));   // (core 1: the beam kept up between events)
    copro_task();
    engine_task();
    devices_poll();
    // CPCSE_UB_COUNT=from,to: the commands run between those frames (a demo's rate), on stdout
    // (from,to,step: every step frames from there to there)
    static int from = -2, to = 0, step = 0, frame = 0;
    static uint32_t at_from[256];
    if (from == -2) {
        from = -1;
        if (const char* e = std::getenv("CPCSE_UB_COUNT")) std::sscanf(e, "%d,%d,%d", &from, &to, &step);
    }
    if (from < 0) return;
    static double us_from[256];                 // (and the card's time charged to each, in ms)
    if (frame == from) { std::memcpy(at_from, copro_op_count, sizeof at_from); std::memcpy(us_from, copro_op_us, sizeof us_from); }
    if (step > 0 && frame > from && frame <= to && (frame - from) % step == 0) {
        std::printf("[ops] frames %d-%d:", frame - step, frame);
        for (int op = 0; op < 256; op++)
            if (copro_op_count[op] != at_from[op])
                std::printf(" %02X=%u (%.0f ms)", op, copro_op_count[op] - at_from[op], (copro_op_us[op] - us_from[op]) / 1000.0);
        std::printf("\n");
        std::memcpy(at_from, copro_op_count, sizeof at_from);
    }
    if (step <= 0 && frame == to) {
        std::printf("[ops] frames %d-%d:", from, to);
        for (int op = 0; op < 256; op++)
            if (copro_op_count[op] != at_from[op]) std::printf(" %02X=%u", op, copro_op_count[op] - at_from[op]);
        std::printf("\n");
        std::fflush(stdout);
    }
    frame++;
}

std::string UltraboostCard::videoStats() const {
    const cpcvid_stats_t& s = cpcvid_stats;
    char b[256];
    std::snprintf(b, sizeof b, "frames=%u ints=%u int_moves=%u vsync_moves=%u late=%u lost=%u ev_full=%u ppm=%d locked=%s%s",
                  s.frames, s.ints, s.int_moves, s.vsync_moves, s.late, s.lost, s.ev_full, s.ppm,
                  (s.locked & 1) ? "line" : "-", (s.locked & 2) ? "+frame" : "");
    return b;
}
bool UltraboostCard::hdmiShowsCpc() const { return enabled && cpcvid_screen != 0; }
bool UltraboostCard::hdmiShowsSplash() const { return enabled && splash_on; }
const uint8_t* UltraboostCard::cpcCopy() const { return cardMemory.data() + CPCVID_MEM; }

// As dvi.c sends it: 720x576, 640x480 or 800x600 (|SCREEN's o): the CPC's 768 x 288 lines, each
// twice (centred in a black border at 800x600, the middle 720 x 288 or 640 x 240 at the smaller two,
// or all of it made to fit: dvi_cpc_fit), or the V9990's
// 640x240 frame buffer, each line twice, centred with a black border
void UltraboostCard::hdmiPicture(std::vector<uint32_t>& px, int& w, int& h, bool cpc) const {
    static const int ow[4] = { 720, 640, 800, 1280 }, oh[4] = { 576, 480, 600, 720 };
    const int o = cpcvid_output < DVI_OUTPUTS ? cpcvid_output : 0;
    w = ow[dvi_size(o)]; h = oh[dvi_size(o)];
    if (std::getenv("CPCSE_UB_REGS")) {    // the V9990's registers with each picture
        std::printf("[v9990]");
        for (int i = 6; i < 29; i++) std::printf(" %d:%02X", i, v9990_get_reg((uint8_t)i));
        std::printf("\n");
    }
    px.assign((size_t)w * (size_t)h, 0);
    const int shape = cpcvid_shape < 3 ? cpcvid_shape : 0;
    auto mean = [](uint32_t a, uint32_t b, uint32_t m) { return (a & b) + (((a ^ b) & m) >> 1); };
    if (cpc || cpcvid_screen) {         // (at 1280x720 all of it, border and all, as high as the output: 960 or 1280 across)
        const bool fit = dvi_cpc_fit(o, shape, cpcvid_edges);
        const int wide = fit && o == 1 ? w : dvi_cpc_width(o, shape);
        const int cw = wide || fit ? (int)CPCVID_W : std::min(w, (int)CPCVID_W), x0 = (CPCVID_W - cw) / 2, pw = wide ? wide : std::min(w, cw), bx = (w - pw) / 2;
        const int y0 = wide ? 0 : (CPCVID_H - h / 2) / 2;
        std::vector<uint32_t> line((size_t)cw), full((size_t)pw);
        int was = -1;
        for (int y = 0; y < h; y++) {
            const int cy = (wide ? y * CPCVID_H / h : y / 2) + y0;
            if (cy < 0 || cy >= CPCVID_H) continue;     // (the border above and below)
            if (cy != was) {
                was = cy;
                cpcvid_render_line(cy, line.data(), x0, cw);
                const uint32_t m = 0xFEFEFE;            // (the dots as dvi.c's prepare_pair makes them)
                size_t at = 0;
                if (pw == cw) full = line;
                else if (fit) {                         // two dots made one in every 16 (720) or six (640)
                    const size_t g = w == 720 ? 16 : 6, j = w == 720 ? 6 : 2;
                    for (size_t x = 0; x < line.size(); x++) {
                        if (x % g == j) { full[at++] = mean(line[x], line[x + 1], m); x++; }
                        else full[at++] = line[x];
                    }
                } else if (pw == 1280) for (size_t x = 0; x < line.size(); x += 3) {   // five for three
                    const uint32_t a = line[x], b = line[x + 1], c = line[x + 2];
                    full[at++] = a; full[at++] = mean(a, mean(a, b, m), m); full[at++] = b; full[at++] = mean(mean(b, c, m), c, m); full[at++] = c;
                } else for (size_t x = 0; x < line.size(); x += 4) {                   // five for four
                    full[at++] = line[x]; full[at++] = line[x + 1]; full[at++] = mean(line[x + 1], line[x + 2], m); full[at++] = line[x + 2]; full[at++] = line[x + 3];
                }
            }
            std::copy(full.begin(), full.end(), px.begin() + (size_t)y * (size_t)w + (size_t)bx);
        }
        return;
    }
    std::vector<uint8_t> row(640);
    int pw, ph;
    dvi_picture(o, shape, &pw, &ph);    // (its size there: dvi.h)
    const int ox = (w - pw) / 2, oy = (h - ph) / 2;
    // a row of 640 dots as dvi.c widens it: the raw dots (15 bits or RGB332: `low` without each gun's lowest
    // bit), then their colours, on every output line that shows the row
    auto put = [&](int r, const auto& dots, uint32_t low, auto colour) {
        std::vector<uint32_t> d;
        const int g = pw == 960 ? 2 : pw == 800 ? 4 : pw == 720 ? 8 : 0;
        for (int x = 0; x < 640; x++) {
            const uint32_t a = dots[(size_t)x];
            d.push_back(a);
            if (pw == 1280) d.push_back(a);
            else if (g == 2 && !(x & 1)) d.push_back(mean(a, dots[(size_t)x + 1], low));
            else if (g > 2 && x % g == g - 1) d.push_back(x < 639 ? mean(a, dots[(size_t)x + 1], low) : a);
        }
        for (int y = 0; y < ph; y++)
            if (y * 240 / ph == r) for (int x = 0; x < pw; x++) px[(size_t)(oy + y) * (size_t)w + (size_t)(ox + x)] = colour(d[(size_t)x]);
    };
    auto col15 = [](uint32_t c) { return (c >> 5 & 31) * 255 / 31 << 16 | (c >> 10 & 31) * 255 / 31 << 8 | (c & 31) * 255 / 31; };
    std::vector<uint16_t> r16(640);
    if (v9990_narrow()) {               // a narrow picture: 320 x 240 at 16 bits (G5 R5 B5), each dot twice across (dvi.c)
        for (int r = 0; r < 240; r++) {
            v9990_render_row16(r16.data(), 320, r, 240);
            for (int x = 639; x >= 0; x--) r16[(size_t)x] = r16[(size_t)(x / 2)];
            put(r, r16, 0x7BDE, col15);
        }
        return;
    }
    const int depth = v9990_depth(), even = depth >= 3 ? v9990_even() : 0;
    if (even) {                         // the wide desktop modes: their own dots, fitted once (dvi.h, dvi_even)
        int sw = 0, ew = 0, eh = 0;
        dvi_even(o, shape, even, &sw, &ew, &eh);
        const int x0 = (w - ew) / 2, y0 = (h - eh) / 2;
        uint16_t lut[64];
        v9990_palette15(lut);
        std::vector<uint8_t> packed((size_t)sw * 3 / 4);
        std::vector<uint16_t> dots((size_t)sw), out((size_t)ew);
        for (int r = 0; r < 240; r++) {
            if (depth == 3) v9990_render_row16(dots.data(), sw, r, 240);
            else {
                v9990_render_even(packed.data(), sw, r, 240);
                for (int x = 0; x < sw; x++) {
                    const size_t at = (size_t)x / 4 * 3;
                    dots[(size_t)x] = lut[(packed[at] | packed[at + 1] << 8 | packed[at + 2] << 16) >> x % 4 * 6 & 63];
                }
            }
            dvi_even_row(out.data(), dots.data(), sw, ew);
            for (int y = 0; y < eh; y++)
                if (y * 240 / eh == r) for (int x = 0; x < ew; x++) px[(size_t)(y0 + y) * (size_t)w + (size_t)(x0 + x)] = col15(out[(size_t)x]);
        }
        return;
    }
    if (depth == 2) {                   // the palette modes: entries, their own colours looked up as a line goes out
        uint16_t lut[256] = {};
        v9990_palette15(lut);
        for (int r = 0; r < 240; r++) {
            v9990_render_index(row.data(), 640, r, 240);
            for (int x = 0; x < 640; x++) r16[(size_t)x] = lut[row[(size_t)x]];
            put(r, r16, 0x7BDE, col15);
        }
        return;
    }
    if (depth == 3) {                   // a wide picture at 16 bits (the card makes its lines live)
        for (int r = 0; r < 240; r++) { v9990_render_row16(r16.data(), 640, r, 240); put(r, r16, 0x7BDE, col15); }
        return;
    }
    for (int r = 0; r < 240; r++) {
        v9990_render_row(row.data(), 640, r, 240);
        // the card's DVI dot, as the HSTX sends it (dvi.c: lane 2 = TX2 = red takes bits 5-7):
        // red in bits 5-7, green in bits 2-4, blue in bits 0-1 -> 0x00RRGGBB
        put(r, row, 0xDA, [](uint32_t c) { return (c >> 5) * 255 / 7 << 16 | (c >> 2 & 7) * 255 / 7 << 8 | (c & 3) * 255 / 3; });
    }
}

bool UltraboostCard::intAsserted() const { return enabled && intLine; }
bool UltraboostCard::cardRomSelected() const { return enabled && selectedImage != nullptr; }

// The debugger's view: the firmware's own state (its counts, the coprocessor, the CPC screen
// model), the value each of the card's ports reads now (the read table the firmware keeps for
// the bus: no side effects), its V9990's registers, its memory and its ROMs.
void UltraboostCard::debugReport(DebugReport& r) {
    r.group("Card");
    r.flag("fitted", enabled);
    r.text("ROM folder", romFolder.empty() ? "(built in)" : romFolder);
    r.row("frames", "%lld", frames);
    r.flag("/INT", intLine);
    r.flag("card ROM selected (ROMDIS)", cardRomSelected());
    r.text("HDMI shows", hdmiShowsCpc() ? "the CPC screen (|SCREEN,1)" : hdmiShowsSplash() ? "the start-up screen" : "the V9990");
    r.row("bus events", "%u (ROM selects %u, card reads %u, writes %u, resets %u)", (unsigned)devices_stats.events,
          (unsigned)devices_stats.rom_selects, (unsigned)devices_stats.card_reads, (unsigned)devices_stats.card_writes,
          (unsigned)devices_stats.resets);
    r.group("Ports (what a read gives now)");
    static const char* names[] = { "CMD", "DATA_IN", "DATA_OUT", "STATUS", "Z-buffer address 0", "Z-buffer address 1",
                                   "Z-buffer address 2", "texture address 0", "texture address 1", "texture address 2" };
    for (int p = 0x40; p < 0x80; p++) {
        if (p >= 0x58 && p < 0x60) continue;
        if (p >= 0x70 && p != 0x7e) continue;
        char n[48];
        const char* what = p < 0x4a ? names[p - 0x40] : p < 0x50 ? "coprocessor" : p < 0x58 ? "ROM manager" : p < 0x70 ? "V9990 P#" : "test";
        if (p >= 0x60 && p < 0x70) std::snprintf(n, sizeof n, "&FF%02X V9990 P#%d", p, p - 0x60);
        else std::snprintf(n, sizeof n, "&FF%02X %s", p, what);
        r.text(n, debugByte(io_read_table[p]));
    }
    copro_debug_t d{};
    copro_debug(&d);
    r.group("Coprocessor");
    r.row("status", "&%02X%s%s%s%s%s", d.status, d.status & 1 ? " BUSY" : "", d.status & 2 ? " READY" : "", d.status & 0x40 ? " DATA" : "",
          d.status & 0x80 ? " QFULL" : "", d.status & 0x0c ? " (error)" : "");
    r.row("bytes queued / results waiting", "%u / %u", (unsigned)d.queued, (unsigned)d.results);
    r.row("format (SET_FORMAT)", "%d", d.format);
    r.flag("executing", d.executing);
    r.row("work done", "%u commands, %u dots, %u texels, %u spans", (unsigned)copro_work.cmds, (unsigned)copro_work.dots,
          (unsigned)copro_work.texels, (unsigned)copro_work.spans);
    r.group("CPC screen model");
    const cpcvid_stats_t& s = cpcvid_stats;
    r.row("locked", "line %s, frame %s", s.locked & 1 ? "yes" : "no", s.locked & 2 ? "yes" : "no");
    r.row("frames / INTs", "%u / %u", (unsigned)s.frames, (unsigned)s.ints);
    r.row("clock against the card", "%d ppm", (int)s.ppm);
    r.row("events late / lost", "%u / %u", (unsigned)s.late, (unsigned)s.lost);
    if (chip) {
        r.group("V9990 registers (R#)");
        for (int i = 0; i < 64; i++) {
            char n[16];
            std::snprintf(n, sizeof n, "R#%d", i);
            r.text(n, debugByte(chip->registers[(size_t)i]));
        }
        r.row("register select (P#4)", "%d", chip->regSelect);
        r.row("VRAM write / read address", "&%05X / &%05X", chip->vramWriteAddress(), chip->vramReadAddress());
        r.ram("V9990 VRAM", chip->vram.data(), chip->vram.size(), 0, chip->vramWriteAddress());
        r.ram("V9990 palette (64 x R,G,B,-)", chip->palette.data(), chip->palette.size());
    }
    r.ram("card memory (PSRAM, 8 MB)", cardMemory.data(), cardMemory.size());
    r.ram("flash store (1 MB)", cardStore.data(), cardStore.size());
    for (Image& im : images) r.rom("ROM " + std::to_string(im.number) + ": " + im.name, im.data.data(), im.data.size(), 0xc000);
}

} // namespace cpcse
