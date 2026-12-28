// CPCSyntaxError: PicoGX: see picogx.h.
#include "picogx.h"
#include "cpr_loader.h"   // (isXpr, xprPages: XPR on firmware 1.2.2, small blocks on 1.2.3)

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace cpcse {

void PicoGX::launch(const std::vector<Bytes>& cartridgePages, const std::string& saveFile, int banksPerBlock) {
    menuActive = false;
    window.clear();
    argCommand = -1;
    pendingLaunch.clear();
    pages = cartridgePages;
    if ((int)pages.size() > MAX_PAGES) pages.resize(MAX_PAGES);
    // FNV-1a over every block, including the positions of absent banks.
    fingerprint = UINT64_C(14695981039346656037);
    auto mix = [&](uint8_t b) { fingerprint = (fingerprint ^ b) * UINT64_C(1099511628211); };
    blockBanks = std::clamp(banksPerBlock, 1, BLOCK_PAGES);
    mix(static_cast<uint8_t>(blockBanks));
    for (const auto& page : pages) {
        mix(page.empty() ? 0 : 1);
        for (auto b : page) mix(b);
    }
    block = 0;
    mode = NORMAL;
    sequence = 0;
    writePos = writeMark = 0;
    save.assign(SAVE_SIZE, 0);
    savePath = saveFile;
    // "Each time a cpr is launched, the save is created in the pico memory and corresponding
    // .SAV file loaded from the SD card if exists."
    if (!savePath.empty()) {
        std::ifstream f(std::filesystem::u8path(savePath), std::ios::binary);
        if (f) {
            f.read((char*)save.data(), SAVE_SIZE);
            lastEvent = "save loaded from " + std::filesystem::u8path(savePath).filename().u8string();
        }
    }
}

std::vector<Bytes> PicoGX::blockPages(int which) const {
    std::vector<Bytes> out((size_t)BLOCK_PAGES);
    for (int i = 0; i < BLOCK_PAGES; i++) {
        const size_t k = (size_t)(which * blockBanks + i);
        if (k < pages.size()) out[(size_t)i] = pages[k];
    }
    return out;
}

// Stage beside the destination so a failed write or rename leaves the old save intact.
// Exclusive creation also keeps concurrent instances from sharing a staging file.
static bool replaceSave(const std::filesystem::path& path, const Bytes& data) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    if (ec || data.size() != PicoGX::SAVE_SIZE) return false;
    for (int attempt = 0; attempt < 32; ++attempt) {
        fs::path temp = path;
        temp += ".tmp" + std::to_string(attempt);
#ifdef _WIN32
        // Not _wfopen's "wbx": msvcrt, the C library of our Windows builds, does not know the
        // "x" and refuses the mode, so no save was written at all.
        const int handle = _wopen(temp.c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
        auto* file = handle < 0 ? nullptr : _wfdopen(handle, L"wb");
        if (handle >= 0 && !file) { _close(handle); fs::remove(temp, ec); return false; }
#else
        auto* file = std::fopen(temp.c_str(), "wbx");
#endif
        if (!file) {
            if (errno == EEXIST) continue;
            return false;
        }
        const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
        const bool closed = std::fclose(file) == 0;   // includes flushing buffered writes
        // The new save is read back before it takes the old one's place.
        bool good = false;
        if (written && closed) {
            std::ifstream f(temp, std::ios::binary);
            good = Bytes(std::istreambuf_iterator<char>(f), {}) == data;
        }
        if (good) {
            // The old save stays beside it as <name>.SAV.bak. (No backup is no reason not to save.)
            fs::path backup = path;
            backup += ".bak";
            fs::copy_file(path, backup, fs::copy_options::overwrite_existing, ec);
            // One step: there is a whole .SAV at every moment. Another program (a virus scanner,
            // a cloud folder) can hold the file for an instant, so it is tried again.
            for (int again = 0; again < 5; ++again) {
                if (again) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                fs::rename(temp, path, ec);
                if (!ec) return true;
            }
        }
        fs::remove(temp, ec);
        return false;
    }
    return false;
}

void PicoGX::writeSaveFile() {
    if (savePath.empty()) return;
    const auto path = std::filesystem::u8path(savePath);
    if (replaceSave(path, save)) {
        savesWritten++;
        lastEvent = "save written to " + path.filename().u8string();
    } else lastEvent = "could not write " + savePath;
}

void PicoGX::command(int number) {
    switch (number) {
        case CMD_READ: mode = SAVE_READ; lastEvent = "reading the save"; break;
        case CMD_WRITE:
            mode = SAVE_WRITE; writePos = 0; lastEvent = "writing the save";
            for (auto& w : recent) w = { -1, 0 };
            break;
        case CMD_STOP:
            // "It is saved when the write command is ended by a stop command."
            if (mode == SAVE_WRITE) writeSaveFile();
            mode = NORMAL;
            break;
        default: break;   // the menu's own commands (3 is its "cd"): nothing here to do
    }
}

int PicoGX::contactCommand(int address, uint8_t& contact) {
    if (contact == 2) {
        contact = 0;
        return address;
    }
    if (address == CONTACT1) contact = 1;
    else if (contact == 1 && address == CONTACT2) contact = 2;
    else contact = 0;
    return -1;
}

void PicoGX::restoreBus(int selected, uint8_t contact) {
    sequence = contact;
    if (block == selected) return;
    block = selected;
    if (mapBlock) mapBlock(blockPages(block));
}

// The PicoGX session in snapshots: from TRONIC GPA (v0.18.0).
// Shared by CRO and ordinary cartridge snapshots. The SD path and the ROMs stay with the
// mounted medium. Indices into the save buffer are 16-bit little-endian.
Bytes PicoGX::saveSession() const {
    Bytes data;
    auto word = [&](int n) {
        data.push_back(static_cast<uint8_t>(n));
        data.push_back(static_cast<uint8_t>(n >> 8));
    };
    data.push_back(static_cast<uint8_t>(mode));
    word(writePos);
    word(writeMark);
    data.push_back(static_cast<uint8_t>(recentNext % 3));
    for (const auto& entry : recent) {
        word(entry.first + 1);
        data.push_back(entry.second);
    }
    data.insert(data.end(), save.begin(), save.end());
    return data;
}

static int saveWord(const Bytes& data, size_t i) { return data[i] | data[i + 1] << 8; }

bool PicoGX::validSession(const Bytes& data, size_t offset) {
    if (offset > data.size() || data.size() - offset != SAVE_SIZE + 15) return false;
    if (data[offset] > SAVE_WRITE || data[offset + 5] > 2) return false;
    if (saveWord(data, offset + 1) > SAVE_SIZE || saveWord(data, offset + 3) > SAVE_SIZE) return false;
    for (size_t i = 6; i < 15; i += 3) if (saveWord(data, offset + i) > SAVE_SIZE) return false;
    return true;
}

void PicoGX::restoreSession(const Bytes& data) {
    mode = static_cast<Mode>(data[0]);
    writePos = saveWord(data, 1);
    writeMark = saveWord(data, 3);
    recentNext = data[5];
    for (int i = 0; i < 3; i++)
        recent[i] = {saveWord(data, 6 + 3 * i) - 1, data[8 + 3 * i]};
    save.assign(data.begin() + 15, data.end());
}

int PicoGX::onRead(int page, int offset, int value, CroSwitchState* cro, bool croMounted) {
    const int address = (page & 0x1f) << 14 | (offset & 0x3fff);
    const bool bank0 = page == 0;
    int answer = value;
    if (menuActive && bank0 && window.size() == 0x4000) {
        // The busy flag: set while the host has a launch to do (the menu draws it as progress).
        window[0x3fff] = pendingLaunch.empty() ? 0 : 0x28;
        answer = window[(size_t)(offset & 0x3fff)];
    }
    if (argCommand >= 0) {                // the menu command's argument: this read's address
        const int c = argCommand;
        argCommand = -1;
        sequence = 0;
        menuCommand(c, offset & 0x3fff);
        if (menuActive && bank0 && window.size() == 0x4000) answer = window[(size_t)(offset & 0x3fff)];
        return answer;
    }
    // Bank 0 as the mode presents it. A read that is part of the contact sequence is a read
    // like any other here; a write mode's bytes from the closing sequence are taken back
    // when its stop arrives (writeMark).
    const int beforeRead = writePos;
    if (bank0 && mode == SAVE_READ) answer = save[(size_t)(offset & 0x3fff)];
    else if (bank0 && mode == SAVE_WRITE && writePos < SAVE_SIZE) {
        recent[recentNext] = { writePos, save[(size_t)writePos] };   // for the stop to take back
        recentNext = (recentNext + 1) % 3;
        save[(size_t)writePos++] = (uint8_t)(offset & 0xff);
    }

    // The contact sequence: &0133C, &025C4, then the command, with no other cartridge read
    // between them.
    uint8_t& contact = cro && croMounted ? cro->contact : sequence;
    const int number = contactCommand(address, contact);
    if (number >= 0) {
        const bool stop = bank0 && (offset & 0x3fff) == CMD_STOP;
        if (stop && mode == SAVE_WRITE) {   // the stop's own three reads are not data
            for (const auto& w : recent) if (w.first >= writeMark && w.first >= 0) save[(size_t)w.first] = w.second;
            writePos = writeMark;
        }
        if (bank0 && menuActive && number <= 4) argCommand = number;   // the argument read comes next
        else if (cro && mode == NORMAL && (number == 0x10 || number == 0x11)) cro->command(number);
        else if (bank0) command(number);
    } else if (address == CONTACT1) {
        // At capacity CONTACT1 wrote nothing, so STOP must keep the final data byte.
        writeMark = mode == SAVE_WRITE ? beforeRead : 0;
    }

    // A large cartridge: bank 0's last addresses choose the block: &3FFF the first, &3FFE the
    // second, &3FFD the third of 512 KB, and on down for an XPR of more, smaller ones.
    if (!croMounted && bank0 && large()) {
        const int want = 0x3fff - (offset & 0x3fff);
        if (want < blockCount() && want != block) {
            block = want;
            lastEvent = std::to_string(blockBanks * 16) + " KB block " + std::to_string(block + 1) + " on the bus";
            if (mapBlock) mapBlock(blockPages(block));
        }
    }
    return answer;
}

// ================================================================ the menu
namespace {

std::string lowerCase(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }

// A file name as the menu shows it: the firmware's SD card code gives names in code page 437
// (its table is in the .uf2). The menu draws &82, the e acute, as a gap: its font has nothing there.
std::string menuText(const std::string& utf8) {
    static const uint16_t high[] = {   // &80 to &D5
        0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea, 0x00eb, 0x00e8, 0x00ef,
        0x00ee, 0x00ec, 0x00c4, 0x00c5, 0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
        0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192, 0x00e1, 0x00ed, 0x00f3, 0x00fa,
        0x00f1, 0x00d1, 0x00aa, 0x00ba, 0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
        0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557,
        0x255d, 0x255c, 0x255b, 0x2510, 0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
        0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559,
        0x2558, 0x2552,
    };
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char c = (unsigned char)utf8[i++];
        if (c < 0x80) { out += c >= 32 && c < 127 ? (char)c : '?'; continue; }
        const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        uint32_t code = more ? c & (0x3f >> more) : 0;
        for (int k = 0; k < more && i < utf8.size() && ((unsigned char)utf8[i] & 0xc0) == 0x80; k++) code = code << 6 | ((unsigned char)utf8[i++] & 0x3f);
        const auto at = std::find(std::begin(high), std::end(high), code);
        out += at == std::end(high) ? '?' : (char)(0x80 + (at - std::begin(high)));
    }
    return out;
}

bool cartridgeFile(const std::filesystem::path& p) {
    const std::string e = lowerCase(p.extension().u8string());
    return e == ".cpr" || e == ".bin" || e == ".dsk" || e == ".cro" || e == ".xpr";   // (XPR: firmware 1.2.2)
}

bool holdsCartridge(const std::filesystem::path& dir, int depth = 0) {
    std::error_code ec;
    if (depth > 12) return false;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && cartridgeFile(it->path())) return true;
        if (it->is_directory(ec) && holdsCartridge(it->path(), depth + 1)) return true;
    }
    return false;
}

} // namespace

// The UF2 file (512-byte blocks, 476 bytes of data each at a flash address) flattened, then
// the menu found by its own bytes: the RST stubs it starts with at &0028 (C9 and seven 0s,
// three times) and its "Select a game" text after them.
Bytes PicoGX::menuFromFirmware(const Bytes& uf2, std::string& why) {
    std::vector<std::pair<uint32_t, size_t>> blocks;
    uint32_t lo = 0xffffffffu, hi = 0;
    auto u32 = [&](size_t at) { return (uint32_t)uf2[at] | (uint32_t)uf2[at + 1] << 8 | (uint32_t)uf2[at + 2] << 16 | (uint32_t)uf2[at + 3] << 24; };
    for (size_t off = 0; off + 512 <= uf2.size(); off += 512) {
        if (u32(off) != 0x0A324655u || u32(off + 4) != 0x9E5D5157u || u32(off + 508) != 0x0AB16F30u) continue;
        if (u32(off + 8) & 1) continue;                   // not for the main flash
        const uint32_t addr = u32(off + 12), size = u32(off + 16);
        if (size > 476 || addr < 0x10000000u || addr >= 0x11000000u) continue;
        blocks.push_back({ addr, off });
        lo = std::min(lo, addr);
        hi = std::max(hi, addr + size);
    }
    if (blocks.empty()) { why = "not a UF2 firmware file"; return {}; }
    Bytes flash((size_t)(hi - lo), 0xff);
    for (const auto& b : blocks) {
        const uint32_t size = u32(b.second + 16);
        std::copy(uf2.begin() + (long)b.second + 32, uf2.begin() + (long)b.second + 32 + size, flash.begin() + (b.first - lo));
    }
    // The page starts at its own &0000: LD BC,&7F8A / OUT (C),C / JP &004E (mode 2, lower ROM
    // on), then the RST stubs at &0008-&0030 (C9 and seven 0s each); "Select a game" follows.
    static const uint8_t start[] = { 0x01, 0x8a, 0x7f, 0xed, 0x49, 0xc3, 0x4e, 0x00,
                                     0xc9, 0, 0, 0, 0, 0, 0, 0, 0xc9, 0, 0, 0, 0, 0, 0, 0, 0xc9 };
    static const char text[] = "Select a game";
    for (size_t at = 0; at + sizeof(start) < flash.size(); at++) {
        if (!std::equal(start, start + sizeof(start), flash.begin() + (long)at)) continue;
        const size_t end = std::min(flash.size(), at + 0x2000);
        if (std::search(flash.begin() + (long)at, flash.begin() + (long)end, text, text + sizeof(text) - 1) == flash.begin() + (long)end) continue;
        Bytes page(0x4000, 0);
        const size_t n = std::min<size_t>(0x4000, flash.size() - at);
        std::copy(flash.begin() + (long)at, flash.begin() + (long)(at + n), page.begin());
        return page;
    }
    why = "no PicoGX menu in this firmware";
    return {};
}

void PicoGX::startMenu(const Bytes& image, const std::string& card, const std::string& last) {
    pages = { image };
    block = 0;
    mode = NORMAL;
    sequence = 0;
    argCommand = -1;
    savePath.clear();
    sdRoot = card;
    menuDir.clear();
    menuPage = 0;
    lastGame = last;
    pendingLaunch.clear();
    window = image;
    menuActive = true;
    readFolder();
    fillWindow(false);
    lastEvent = "menu started";
}

void PicoGX::readFolder() {
    namespace fs = std::filesystem;
    entries.clear();
    std::error_code ec;
    const fs::path root = fs::u8path(sdRoot), dir = root / fs::u8path(menuDir);
    std::vector<Entry> folders, files;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().u8string();
        if (name.empty() || name[0] == '.') continue;
        Entry e;
        e.name = name;
        e.relative = fs::relative(it->path(), root, ec).generic_u8string();
        if (it->is_directory(ec)) { if (lowerCase(name) == "saves" || !holdsCartridge(it->path())) continue; e.folder = true; folders.push_back(e); }
        else if (it->is_regular_file(ec) && cartridgeFile(it->path())) files.push_back(e);
    }
    auto byName = [](const Entry& a, const Entry& b) { return lowerCase(a.name) < lowerCase(b.name); };
    std::sort(folders.begin(), folders.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    // "Last loaded cartridge is always on top of the list with inverted colors" (README).
    if (menuDir.empty() && !lastGame.empty() && fs::exists(root / fs::u8path(lastGame), ec)) {
        Entry e;
        e.name = fs::u8path(lastGame).filename().u8string();
        e.relative = lastGame;
        e.last = true;
        entries.push_back(e);
    }
    for (auto& e : folders) entries.push_back(e);
    for (auto& e : files) entries.push_back(e);
}

const std::vector<PicoGX::Entry*> PicoGX::pageEntries() {
    std::vector<Entry*> out;
    for (size_t i = (size_t)menuPage * ROWS; i < entries.size() && out.size() < (size_t)ROWS; i++) out.push_back(&entries[i]);
    return out;
}

void PicoGX::fillWindow(bool pageChanged) {
    if (window.size() != 0x4000) return;
    if (menuColours[0]) window[0x3d88] = menuColours[0];
    if (menuColours[1]) window[0x3d89] = menuColours[1];
    for (int i = 0; i < 3; i++) if (loadColours[i]) window[(size_t)(0x3d85 + i)] = loadColours[i];
    std::fill(window.begin() + 0x3d8a, window.begin() + 0x3d9c, 0);
    const auto rows = pageEntries();
    for (size_t i = 0; i < rows.size(); i++) window[0x3d8a + i] = rows[i]->folder ? 1 : 0;
    window[0x3d9a] = !rows.empty() && rows[0]->last ? 1 : 0;
    window[0x3d9b] = pageChanged ? 1 : 0;
    const int pagesTotal = std::max(1, (int)((entries.size() + ROWS - 1) / ROWS));
    std::string pageText = std::to_string(menuPage + 1) + "/" + std::to_string(pagesTotal);
    std::fill(window.begin() + 0x3d9c, window.begin() + 0x3fff, 0);
    std::copy(pageText.begin(), pageText.end(), window.begin() + 0x3d9c);
    size_t at = 0x3da8;
    for (const Entry* e : rows) {
        std::string name = menuText(e->folder ? "[" + e->name + "]" : e->name);
        if (name.size() > 44) name.resize(44);
        if (at + name.size() + 2 >= 0x3fff) break;
        std::copy(name.begin(), name.end(), window.begin() + (long)at);
        at += name.size() + 1;            // and its 0
    }
}

void PicoGX::putInfo(const Entry& e) {
    namespace fs = std::filesystem;
    std::fill(window.begin() + 0x3900, window.begin() + 0x3d84, 0);
    fs::path txt = fs::u8path(sdRoot) / fs::u8path(e.relative);
    txt.replace_extension(".txt");
    std::ifstream f(txt, std::ios::binary);
    std::vector<std::string> lines;
    for (std::string line; f && std::getline(f, line) && lines.size() < 24;) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        for (char& c : line) if ((unsigned char)c < 32 || (unsigned char)c > 126) c = ' ';
        while (line.size() > 42) { lines.push_back(line.substr(0, 42)); line.erase(0, 42); }
        lines.push_back(line.empty() ? " " : line);   // an empty line would end the text
    }
    size_t at = 0x3900;
    for (const std::string& l : lines) {
        if (at + l.size() + 2 >= 0x3d84) break;
        std::copy(l.begin(), l.end(), window.begin() + (long)at);
        at += l.size() + 1;
    }
    window[0x3d84] = (uint8_t)std::max(4, 17 - (int)lines.size() / 2);   // centred on the screen
}

void PicoGX::menuCommand(int command, int argument) {
    const auto rows = pageEntries();
    const Entry* row = argument < (int)rows.size() ? rows[(size_t)argument] : nullptr;
    if (std::getenv("CPCSE_TRACE_PICOGX")) std::fprintf(stderr, "[picogx] command %d argument %d (%s)\n", command, argument, row ? row->name.c_str() : "-");
    switch (command) {
        case 1: {                          // a page: 0 previous (and start-up), 1 next
            const int pagesTotal = std::max(1, (int)((entries.size() + ROWS - 1) / ROWS));
            const int before = menuPage;
            if (argument == 1 && menuPage + 1 < pagesTotal) menuPage++;
            else if (argument == 0 && menuPage > 0) menuPage--;
            fillWindow(menuPage != before);
            break;
        }
        case 3:                            // into the row's folder
            if (row && row->folder) { menuDir = row->relative; menuPage = 0; readFolder(); fillWindow(true); lastEvent = "folder " + menuDir; }
            break;
        case 4: {                          // up a folder
            if (!menuDir.empty()) {
                const std::filesystem::path p = std::filesystem::u8path(menuDir).parent_path();
                menuDir = p.generic_u8string();
                menuPage = 0;
                readFolder();
            }
            fillWindow(true);
            break;
        }
        case 0:                            // the row's information text
            if (row) putInfo(*row);
            break;
        case 2:                            // launch: the host does it (pendingLaunch)
            if (row && !row->folder) { pendingLaunch = row->relative; lastEvent = "launching " + row->name; }
            break;
        default: break;
    }
}

std::vector<Bytes> picoGxPages(const Bytes& file, int* blockBanks) {
    // XPR (firmware 1.2.2 up to 1.5 MB with NBBK 32, 1.2.3 with any): its banks in order
    if (blockBanks) *blockBanks = PicoGX::BLOCK_PAGES;
    if (isXpr(file)) {
        // Firmware 1.2.3 keeps three blocks of the file's NBBK and stops there ("Chunk %ld beyond
        // the %ld-page fold, stopping"). A program with banks left out only breaks: say so instead.
        int perBlock = PicoGX::BLOCK_PAGES;
        std::vector<Bytes> pages = xprPages(file, 256, &perBlock);
        if (pages.size() > (size_t)(3 * perBlock))
            throw std::runtime_error("the XPR holds " + std::to_string(pages.size()) + " banks (" + std::to_string(pages.size() * 16) + " KB); a PicoGX takes "
                                     + std::to_string(3 * perBlock) + " (" + std::to_string(3 * perBlock * 16) + " KB) of it. Load it as a cartridge instead.");
        if (blockBanks) *blockBanks = perBlock;
        return pages;
    }
    std::vector<Bytes> pages;
    const bool cpr = file.size() >= 12 && std::string(file.begin(), file.begin() + 4) == "RIFF"
                     && std::string(file.begin() + 8, file.begin() + 12) == "AMS!";
    if (!cpr) {
        if (file.empty() || file.size() % 0x4000 || file.size() > (size_t)PicoGX::MAX_PAGES * 0x4000)
            throw std::runtime_error("a .BIN cartridge is 16 KB to 1.5 MB, in 16 KB pages");
        for (size_t k = 0; k < file.size(); k += 0x4000) pages.emplace_back(file.begin() + (long)k, file.begin() + (long)k + 0x4000);
        return pages;
    }
    size_t at = 12;
    while (at + 8 <= file.size()) {
        const std::string id(file.begin() + (long)at, file.begin() + (long)at + 4);
        const uint32_t length = file[at + 4] | file[at + 5] << 8 | file[at + 6] << 16 | (uint32_t)file[at + 7] << 24;
        at += 8;
        if (length > file.size() - at) throw std::runtime_error("a chunk runs past the end of the file");
        if ((id[0] == 'c' || id[0] == 'C') && (id[1] == 'b' || id[1] == 'B')
            && std::isdigit((unsigned char)id[2]) && std::isdigit((unsigned char)id[3])) {
            const int n = (id[2] - '0') * 10 + (id[3] - '0');
            if (n >= PicoGX::MAX_PAGES)
                throw std::runtime_error("CPR exceeds the PicoGX 1.5 MiB limit");
            if ((int)pages.size() <= n) pages.resize((size_t)n + 1);
            Bytes page(0x4000, 0);
            std::copy(file.begin() + (long)at, file.begin() + (long)at + std::min<long>((long)length, 0x4000), page.begin());
            pages[(size_t)n] = page;
        }
        at = nextCprOffset(file, at, length);
    }
    if (pages.empty()) throw std::runtime_error("the CPR holds no cbNN page");
    return pages;
}

} // namespace cpcse
