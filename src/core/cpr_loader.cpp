// CPCSyntaxError — CPR cartridge loader.
#include "cpr_loader.h"
#include <stdexcept>
#include <cctype>
#include <cstdio>
#include <set>

namespace cpcse {

static std::string ascii(const Bytes& bytes, size_t offset, size_t length) {
    return std::string(bytes.begin() + offset, bytes.begin() + offset + length);
}

static uint32_t readU32LE(const Bytes& bytes, size_t offset) {
    return uint32_t(bytes[offset]) | uint32_t(bytes[offset + 1]) << 8 |
           uint32_t(bytes[offset + 2]) << 16 | uint32_t(bytes[offset + 3]) << 24;
}

// /^cb\d\d$/i.test(id)
static bool isCbId(const std::string& id) {
    return id.size() == 4 && std::tolower((unsigned char)id[0]) == 'c' && std::tolower((unsigned char)id[1]) == 'b'
        && std::isdigit((unsigned char)id[2]) && std::isdigit((unsigned char)id[3]);
}

bool CroGroup::hasBankable() const {
    for (const CroRom& r : roms) if (r.type == CRO_ROM_BANKABLE) return true;
    return false;
}

bool isCro(const Bytes& bytes) {
    return bytes.size() >= 12 && ascii(bytes, 0, 4) == "RIFF" && ascii(bytes, 8, 4) == "CRO ";
}

struct RiffChunk { std::string id; size_t start = 0, length = 0; };

// Reads one complete child, including its padding, within its parent. The last child of a
// parent may have an odd length with no pad byte after it (the CRO integration guide's reader,
// "CRO Integration Guide for Emulators" section 2.3, accepts that too).
static bool nextChunk(const Bytes& bytes, size_t& pos, size_t end, RiffChunk& c) {
    if (pos >= end) return false;
    if (end - pos < 8) throw std::runtime_error("Incomplete RIFF chunk header at offset " + std::to_string(pos) + ".");
    c.id = ascii(bytes, pos, 4);
    c.start = pos + 8;
    c.length = readU32LE(bytes, pos + 4);
    size_t available = end - c.start;
    if (c.length > available)
        throw std::runtime_error("Truncated RIFF chunk at offset " + std::to_string(pos) + ".");
    pos = std::min(end, c.start + c.length + (c.length & 1));
    return true;
}

static std::string chunkText(const Bytes& bytes, const RiffChunk& c) {
    std::string s = ascii(bytes, c.start, c.length);
    while (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

// A chunk kept as it is (header and data), with its pad byte (written as 0 if the file had none).
static void keepChunk(Bytes& extensions, const Bytes& bytes, const RiffChunk& c) {
    extensions.insert(extensions.end(), bytes.begin() + c.start - 8, bytes.begin() + c.start + c.length);
    if (c.length & 1) extensions.push_back(0);
}

// Numeric metadata of a different width is ignored. Optional cartridge page metadata
// is resolved only after reading all children, since their order is unrestricted.
static CroRom readCroRom(const Bytes& bytes, const RiffChunk& parent, uint32_t ordinal, bool keepExtensions) {
    CroRom rom;
    rom.type = CRO_ROM_BANKABLE;
    rom.physical = ordinal;
    bool hasData = false, hasLogical = false;
    RiffChunk r;
    size_t p = parent.start;
    while (nextChunk(bytes, p, parent.start + parent.length, r)) {
        if (r.id == "RID ") rom.id = chunkText(bytes, r);
        else if (r.id == "RTYP") { if (r.length == 4) rom.type = readU32LE(bytes, r.start); }
        else if (r.id == "RPHY") { if (r.length == 4) rom.physical = readU32LE(bytes, r.start); }
        else if (r.id == "RLOG") {
            if (r.length == 4) { rom.logical = readU32LE(bytes, r.start); hasLogical = true; }
        } else if (r.id == "RDT ") {
            rom.data.assign(bytes.begin() + r.start, bytes.begin() + r.start + r.length);
            hasData = true;
        } else if (keepExtensions) keepChunk(rom.extraChunks, bytes, r);
    }
    if (!hasData) throw std::runtime_error("The CRO ROM at offset " + std::to_string(parent.start - 8) + " is missing RDT.");
    if (!hasLogical && rom.type == CRO_ROM_BANKABLE) rom.logical = rom.physical == 3 ? 7 : 1;
    return rom;
}

std::vector<CroGroup> parseCro(const Bytes& bytes, Bytes* rootExtraChunks) {
    if (!isCro(bytes)) throw std::runtime_error("Not a CRO file (RIFF form \"CRO \").");
    // The guide's rule 2.2.2: the file ends at its RIFF size + 8. Bytes after that are not part
    // of it (some transfer tools add some); a size past the end of the file is a cut file.
    const uint64_t riffEnd = (uint64_t)readU32LE(bytes, 4) + 8;
    if (riffEnd > bytes.size())
        throw std::runtime_error("The RIFF size is past the end of the CRO file: the file is cut short.");
    if (riffEnd < 12) throw std::runtime_error("The RIFF size is too small for a CRO file.");
    const size_t end = (size_t)riffEnd;
    Bytes extensions;
    std::vector<CroGroup> groups;
    RiffChunk g;
    size_t pos = 12;
    while (nextChunk(bytes, pos, end, g)) {
        if (g.id != "GRRO") {
            if (rootExtraChunks) keepChunk(extensions, bytes, g);
            continue;
        }
        CroGroup group;
        group.number = static_cast<uint32_t>(groups.size());
        RiffChunk c;
        size_t p = g.start;
        while (nextChunk(bytes, p, g.start + g.length, c)) {
            if (c.id == "GNUM") { if (c.length == 4) group.number = readU32LE(bytes, c.start); }
            else if (c.id == "GLBL") group.label = chunkText(bytes, c);
            else if (c.id == "GMSK") { if (c.length == 4) group.mask = readU32LE(bytes, c.start); }
            else if (c.id == "GTGT") { if (c.length == 4) group.machineHint = readU32LE(bytes, c.start); }
            else if (c.id == "ROM ") group.roms.push_back(readCroRom(bytes, c, static_cast<uint32_t>(group.roms.size()), rootExtraChunks != nullptr));
            else if (rootExtraChunks) keepChunk(group.extraChunks, bytes, c);
        }
        groups.push_back(std::move(group));
    }
    if (groups.empty()) throw std::runtime_error("The CRO contains no GRRO group.");
    if (rootExtraChunks) *rootExtraChunks = std::move(extensions);
    return groups;
}

Bytes serializeCro(const std::vector<CroGroup>& groups, const Bytes& rootExtraChunks) {
    Bytes out;
    auto text = [&](const std::string& s) { out.insert(out.end(), s.begin(), s.end()); };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) out.push_back((uint8_t)(v >> (8 * i))); };
    auto pad = [&]() { if (out.size() % 2) out.push_back(0); };
    auto patch = [&](size_t at, size_t value) {
        if (value > UINT32_MAX) throw std::runtime_error("This CRO exceeds the RIFF size limit.");
        for (int i = 0; i < 4; i++) out[at + (size_t)i] = (uint8_t)(value >> (8 * i));
    };
    auto number = [&](const char* id, uint32_t v) { text(id); u32(4); u32(v); };
    auto bytes = [&](const char* id, const uint8_t* p, size_t n) {
        if (n > UINT32_MAX) throw std::runtime_error("This CRO chunk exceeds the RIFF size limit.");
        text(id); u32((uint32_t)n);
        if (n) out.insert(out.end(), p, p + n);
        pad();
    };
    text("RIFF"); u32(0); text("CRO ");
    for (const CroGroup& g : groups) {
        text("GRRO");
        const size_t groupSize = out.size();
        u32(0);
        number("GNUM", g.number);
        bytes("GLBL", (const uint8_t*)g.label.data(), g.label.size());
        number("GMSK", g.mask);
        if (g.machineHint) number("GTGT", g.machineHint);
        for (const CroRom& r : g.roms) {
            text("ROM ");
            const size_t romSize = out.size();
            u32(0);
            bytes("RID ", (const uint8_t*)r.id.data(), r.id.size());
            number("RTYP", r.type);
            number("RLOG", r.logical);
            number("RPHY", r.physical);
            bytes("RDT ", r.data.data(), r.data.size());
            out.insert(out.end(), r.extraChunks.begin(), r.extraChunks.end());
            patch(romSize, out.size() - romSize - 4);
        }
        out.insert(out.end(), g.extraChunks.begin(), g.extraChunks.end());
        patch(groupSize, out.size() - groupSize - 4);
    }
    out.insert(out.end(), rootExtraChunks.begin(), rootExtraChunks.end());
    patch(4, out.size() - 8);
    return out;
}

// In a cartridge group RPHY 0..31 identifies onboard pages (CROMANAGER
// uses HIGH for cb08..cb31). HIGH above that window is an expansion ROM.
bool CroGroup::needsWide() const {
    return hasBankable() && std::any_of(roms.begin(), roms.end(), [](const CroRom& r) {
        return (r.type == CRO_ROM_BANKABLE || r.type == CRO_ROM_LOW) && r.physical >= BANK_COUNT;
    });
}

static bool croPage(const CroRom& r, bool cartridge, bool wide) {
    return cartridge && (r.type == CRO_ROM_BANKABLE || r.type == CRO_ROM_LOW ||
                         (r.type == CRO_ROM_HIGH && (wide || r.physical < BANK_COUNT)));
}

static bool mf2ImageFits(const Bytes& data) {
    if (data.size() == 8192) return true;
    if (data.size() != BANK_SIZE) return false;
    const auto top = data.begin() + 8192;
    return std::equal(data.begin(), top, top)
        || std::all_of(top, data.end(), [](uint8_t b) { return b == 0; })
        || std::all_of(top, data.end(), [](uint8_t b) { return b == 0xff; });
}

static void checkCroGroup(const CroGroup& g, bool allowWide, std::vector<std::string>& out) {
    const std::string name = "CRO group " + std::to_string(g.number);
    const bool cartridge = g.hasBankable();
    const bool wide = allowWide && g.needsWide();
    if (g.roms.empty()) out.push_back(name + " holds no ROM.");
    std::set<uint32_t> pages, highs;
    bool low = false, mf2 = false;
    for (const CroRom& r : g.roms) {
        const std::string rom = name + ", ROM \"" + r.id + "\"";
        if (r.type > CRO_ROM_MF2) {
            out.push_back(rom + " has unsupported type " + std::to_string(r.type) + ".");
            continue;
        }
        if (r.logical > 255) out.push_back(rom + " has a logical number outside 0-255.");
        if (r.type != CRO_ROM_MF2 && r.data.size() > BANK_SIZE)
            out.push_back(rom + " exceeds one 16 KiB ROM page.");
        if (croPage(r, cartridge, wide)) {
            if (r.physical >= 256) out.push_back(rom + " exceeds the 256-page virtual CRO board.");
            else if (!wide && r.physical >= BANK_COUNT) out.push_back(rom + " has physical number " + std::to_string(r.physical)
                + "; a Plus cartridge has pages 0-31. Enable the 256-page CRO board to use it.");
            else if (!pages.insert(r.physical).second) out.push_back(rom + " shares cartridge page " + std::to_string(r.physical) + " with another ROM.");
        } else if (r.type == CRO_ROM_HIGH) {
            if (!highs.insert(r.logical).second) out.push_back(rom + " shares upper ROM slot " + std::to_string(r.logical) + " with another ROM.");
        } else if (r.type == CRO_ROM_LOW) {
            if (low) out.push_back(name + " has multiple lower ROMs.");
            low = true;
        } else if (r.type == CRO_ROM_MF2) {
            if (mf2) out.push_back(name + " has multiple Multiface II ROMs.");
            if (!mf2ImageFits(r.data)) out.push_back(rom + " needs an 8 KiB Multiface II image (or a mirrored or padded 16 KiB image).");
            mf2 = true;
        }
    }
}

std::vector<std::string> croProblems(const std::vector<CroGroup>& groups, bool allowWide) {
    std::vector<std::string> out;
    std::set<uint32_t> numbers;
    for (const CroGroup& g : groups) {
        if (!numbers.insert(g.number).second) out.push_back("Two groups have the number " + std::to_string(g.number) + ".");
        checkCroGroup(g, allowWide, out);
    }
    if (groups.empty()) out.push_back("There is no group.");
    return out;
}

std::vector<CroRom> croRomsFromCartridge(const Bytes& file) {
    std::vector<CroRom> roms;
    auto page = [&](int n, Bytes data) {
        char id[8]; std::snprintf(id, sizeof id, "cb%02d", n);
        CroRom r; r.id = id; r.type = n < 8 ? CRO_ROM_BANKABLE : CRO_ROM_HIGH; r.physical = (uint32_t)n; r.logical = n == 3 ? 7 : 1; r.data = std::move(data);
        roms.push_back(std::move(r));
    };
    if (file.size() >= 12 && ascii(file, 0, 4) == "RIFF" && ascii(file, 8, 4) == "AMS!") {
        RiffChunk c;
        size_t pos = 12;
        while (nextChunk(file, pos, file.size(), c)) {
            if (c.id.size() != 4 || c.id[0] != 'c' || c.id[1] != 'b' || !std::isdigit((unsigned char)c.id[2]) || !std::isdigit((unsigned char)c.id[3])) continue;
            const int n = (c.id[2] - '0') * 10 + (c.id[3] - '0');
            if (n > 31) continue;
            page(n, Bytes(file.begin() + (long)c.start, file.begin() + (long)(c.start + c.length)));
        }
        if (roms.empty()) throw std::runtime_error("The CPR holds no cbNN page.");
        return roms;
    }
    if (file.empty() || file.size() > (size_t)BANK_COUNT * BANK_SIZE || file.size() % BANK_SIZE)
        throw std::runtime_error("Not a CPR, and not a raw cartridge (16-512 KB, in 16 KB pages).");
    for (size_t n = 0; n * BANK_SIZE < file.size(); n++)
        page((int)n, Bytes(file.begin() + (long)(n * BANK_SIZE), file.begin() + (long)((n + 1) * BANK_SIZE)));
    return roms;
}

uint32_t croMaskForPages(int pages) {
    uint32_t size = 16384;
    while ((int)(size / 16384) < pages && size < (4u << 20)) size <<= 1;
    return size - 1;
}

int croDefaultGroup(const std::vector<CroGroup>& groups) {
    return groups.empty() ? -1 : 0;
}

// Render one selected hardware page, applying both chip-select and byte-address mirror bits.
static Bytes croBank(const Bytes* source, uint32_t mask) {
    Bytes bank(BANK_SIZE, 0);
    if (!source) return bank;
    const uint32_t offsetMask = mask & (BANK_SIZE - 1);
    if (offsetMask == BANK_SIZE - 1) {
        std::copy(source->begin(), source->end(), bank.begin());
    } else {
        for (uint32_t a = 0; a < BANK_SIZE; ++a) {
            const uint32_t offset = a & offsetMask;
            if (offset < source->size()) bank[a] = (*source)[offset];
        }
    }
    return bank;
}

// CRO groups of cartridge pages and expansion ROMs, and the 256-page ROM board: from TRONIC GPA (v0.18.0).
CroMapping mapCroGroup(const CroGroup& group, bool allowWide) {
    std::vector<std::string> problems;
    checkCroGroup(group, allowWide, problems);
    if (!problems.empty()) throw std::runtime_error(problems.front());
    CroMapping mapping;
    const bool cartridge = group.hasBankable();
    const bool wide = allowWide && group.needsWide();
    std::array<const Bytes*, 256> physical{};
    for (const CroRom& r : group.roms) {
        if (croPage(r, cartridge, wide)) {
            physical[r.physical] = &r.data;
            ++mapping.cartridge.bankCount;
        } else {
            if (!mapping.roms) mapping.roms = std::make_shared<CroRomSet>();
            if (r.type == CRO_ROM_MF2) {
                mapping.roms->mf2.assign(r.data.begin(), r.data.begin() + 8192);
            } else {
                Bytes& dest = r.type == CRO_ROM_LOW ? mapping.roms->lower : mapping.roms->upper[r.logical];
                dest = r.data;
                dest.resize(BANK_SIZE, 0);
            }
        }
    }
    if (!cartridge) return mapping;
    mapping.cartridge.format = "CRO";
    for (uint32_t page = 0; page < BANK_COUNT; ++page)
        mapping.cartridge.banks.push_back(croBank(physical[page & (group.mask >> 14)], group.mask));
    if (wide) {
        if (!mapping.roms) mapping.roms = std::make_shared<CroRomSet>();
        mapping.roms->wide = true;
        for (uint32_t page = 0; page < 256; ++page) {
            const Bytes* source = physical[page & (group.mask >> 14)];
            if (source) mapping.roms->upper[page] = croBank(source, group.mask);
        }
    }
    return mapping;
}

Cartridge croCartridge(const CroGroup& group) {
    CroMapping mapping = mapCroGroup(group);
    if (mapping.cartridge.banks.empty()) throw std::runtime_error("The CRO group holds no cartridge ROMs.");
    return std::move(mapping.cartridge);
}

// XPR, the extended CPR. The layout is RASM's own writer (third_party/rasm/rasm.c, BUILDCPR
// EXTENDED): "RIFF", its length, the form "CXME"; an "NBBK" chunk of 2 bytes, high byte first
// (the banks in one block: RASM writes 32, "feel free to change the NBBK definition to benefit
// any mapping (like slots of 8 ROM only)", its README; the PicoGX 1.2.3 takes smaller ones,
// "folding less than 512kb blocks"); then a chunk a 16 KB bank, named 'C', 'X' and the bank
// number in two bytes, high byte first; other chunks (REMU: symbols for ACE) are passed over.
// The program picks the block with a read of bank 0 at &3FFF - block (GXMemory::xprBanks).
bool isXpr(const Bytes& bytes) {
    return bytes.size() >= 12 && ascii(bytes, 0, 4) == "RIFF" && ascii(bytes, 8, 4) == "CXME";
}

std::vector<Bytes> xprPages(const Bytes& bytes, size_t maxPages, int* blockBanks) {
    if (!isXpr(bytes)) throw std::runtime_error("Not an XPR file (RIFF form \"CXME\").");
    const size_t end = std::min<size_t>(bytes.size(), 8 + (size_t)readU32LE(bytes, 4));
    std::vector<Bytes> pages;
    size_t highest = 0;                                      // the banks the file holds (its top number + 1)
    bool nbbk = false;
    RiffChunk c;
    size_t pos = 12;
    while (pos + 8 <= end && nextChunk(bytes, pos, end, c)) {
        if (c.id == "NBBK") {
            if (c.length != 2) throw std::runtime_error("The XPR's NBBK chunk is not 2 bytes.");
            const unsigned perBlock = (unsigned)bytes[c.start] << 8 | bytes[c.start + 1];
            // 1 to 32; another value counts as 32 (the PicoGX 1.2.3: "NBBK ignored, keeping default fold")
            if (blockBanks) *blockBanks = perBlock >= 1 && perBlock <= 32 ? (int)perBlock : 32;
            nbbk = true;
        } else if (c.id.size() == 4 && c.id[0] == 'C' && c.id[1] == 'X') {
            const size_t bank = (size_t)(uint8_t)c.id[2] << 8 | (uint8_t)c.id[3];
            highest = std::max(highest, bank + 1);
            if (bank >= maxPages) continue;                  // (counted, for the message below)
            if (pages.size() <= bank) pages.resize(bank + 1);
            Bytes page(BANK_SIZE, 0);
            std::copy(bytes.begin() + (long)c.start, bytes.begin() + (long)(c.start + std::min<size_t>(c.length, BANK_SIZE)), page.begin());
            pages[bank] = std::move(page);
        }
    }
    if (!nbbk) throw std::runtime_error("The XPR has no NBBK chunk.");
    if (highest > maxPages)
        throw std::runtime_error("The XPR holds " + std::to_string(highest) + " banks (" + std::to_string(highest * 16) + " KB); this cartridge slot takes "
                                 + std::to_string(maxPages) + " (" + std::to_string(maxPages * 16) + " KB).");
    if (pages.empty()) throw std::runtime_error("The XPR holds no CX bank.");
    for (Bytes& p : pages) if (p.empty()) p.assign(BANK_SIZE, 0);   // a bank it leaves out reads 0
    return pages;
}

Cartridge parseCartridge(const Bytes& input) {
    const Bytes& bytes = input;
    if (isXpr(bytes)) {
        // The whole XPR range: up to 256 banks (4 MB). More than one block: the slot keeps every
        // bank and the program picks the block (GXMemory::xprBanks).
        Cartridge cart;
        std::vector<Bytes> pages = xprPages(bytes, 256, &cart.blockBanks);
        cart.format = "XPR";
        cart.bankCount = (int)pages.size();
        if (pages.size() <= (size_t)BANK_COUNT && cart.blockBanks == BANK_COUNT) {
            cart.banks.assign(BANK_COUNT, Bytes{});
            for (size_t i = 0; i < pages.size(); i++) cart.banks[i] = std::move(pages[i]);
        } else cart.banks = std::move(pages);
        return cart;
    }
    if (isCro(bytes)) {
        const std::vector<CroGroup> groups = parseCro(bytes);
        if (groups.size() != 1) throw std::runtime_error("This cartridge interface can only hold one CRO group.");
        CroMapping mapping = mapCroGroup(groups.front());
        if (mapping.roms || mapping.cartridge.banks.empty()) throw std::runtime_error("This cartridge interface cannot fit the CRO's expansion ROMs.");
        return std::move(mapping.cartridge);
    }
    std::vector<Bytes> banks(BANK_COUNT);
    bool isCpr = bytes.size() >= 12 && ascii(bytes, 0, 4) == "RIFF" && ascii(bytes, 8, 4) == "AMS!";

    if (!isCpr) {
        if (bytes.size() == 0 || (int)bytes.size() > BANK_COUNT * BANK_SIZE || bytes.size() % BANK_SIZE != 0) {
            throw std::runtime_error("A raw cartridge must be 16-512 KiB and aligned to 16 KiB banks.");
        }
        int total = (int)bytes.size() / BANK_SIZE;
        for (int bank = 0; bank < total; bank += 1) {
            banks[bank] = Bytes(bytes.begin() + bank * BANK_SIZE, bytes.begin() + (bank + 1) * BANK_SIZE);
        }
        Cartridge raw; raw.format = "RAW"; raw.banks = std::move(banks); raw.bankCount = total;
        return raw;
    }

    int offset = 12;
    while (offset + 8 <= (int)bytes.size()) {
        std::string id = ascii(bytes, offset, 4);
        int length = (int)readU32LE(bytes, offset + 4);
        offset += 8;
        if (length < 0 || length > (int)bytes.size() - offset) {   // never offset + length: it can overflow
            char buf[64]; std::snprintf(buf, sizeof(buf), "Invalid CPR chunk length at offset 0x%x.", offset - 8);
            throw std::runtime_error(buf);
        }
        if (isCbId(id)) {
            int bank = std::stoi(id.substr(2), nullptr, 10);
            // More than 32: RASM's BUILDCPR LEGACY, a CPR of up to 1.5 MB (cb00 to cb95) in three
            // 512 KB blocks, picked as an XPR's: &3FFF, &3FFE, &3FFD ("extended CPR", ACE and PicoGX).
            if (bank < 96) {
                if (bank >= (int)banks.size()) banks.resize((size_t)bank + 1);
                Bytes content(BANK_SIZE, 0);
                int copy = std::min(length, BANK_SIZE);
                for (int k = 0; k < copy; k++) content[k] = bytes[offset + k];
                banks[bank] = content;
            }
        }
        offset = static_cast<int>(nextCprOffset(bytes, offset, length));
    }
    int bankCount = 0; for (auto& b : banks) if (!b.empty()) bankCount++;
    if (bankCount == 0) throw std::runtime_error("The CPR contains no cbNN cartridge banks.");
    Cartridge cart; cart.format = "CPR"; cart.banks = std::move(banks); cart.bankCount = bankCount;
    return cart;
}

} // namespace cpcse
