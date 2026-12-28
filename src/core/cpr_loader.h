// CPCSyntaxError — CPR cartridge loader.
// Parses RIFF AMS! cartridges and raw cartridge images into 16 KiB banks.
#pragma once
#include "common.h"

namespace cpcse {

inline constexpr int BANK_SIZE = 0x4000;
inline constexpr int BANK_COUNT = 32;

// { format, banks, bankCount } — banks[i] empty == null.
struct Cartridge {
    std::string format;
    std::vector<Bytes> banks;
    int bankCount = 0;
    int blockBanks = 32;               // the banks a cartridge of several blocks shows at a time (an XPR's NBBK)
};

// Parses native CPR files as implemented by JavaCPC's CPRLoader. A CRO file gives the
// cartridge pages of its first group, laid out by croCartridge. An XPR gives all its banks,
// up to 256, and a CPR up to 96 (RASM's BUILDCPR LEGACY): more than one block (blockBanks) is a
// cartridge whose program picks the block (GXMemory::xprBanks).
Cartridge parseCartridge(const Bytes& input);

// RIFF aligns odd-sized chunks with a zero byte. Some older CPRs omit it.
inline size_t nextCprOffset(const Bytes& bytes, size_t start, size_t length) {
    const size_t end = start + length;
    return end + ((length & 1) && end < bytes.size() && bytes[end] == 0);
}

// XPR, the extended CPR as RASM writes it (BUILDCPR EXTENDED): RIFF form "CXME", an NBBK chunk
// (the banks a block: 32, or 16, 8 ... for smaller ones) and one chunk a 16 KB bank named
// 'C','X',<bank high>,<bank low>. xprPages gives the banks in order (a missing one reads 0) and
// the NBBK (32 for a value that is not 1 to 32); throws for a bad file, or a bank
// number of maxPages or more.
bool isXpr(const Bytes& input);
std::vector<Bytes> xprPages(const Bytes& input, size_t maxPages, int* blockBanks = nullptr);

// CRO, "Containers ROms" (github.com/Logon-System/CRO-Format): RIFF, form "CRO ", made of
// GRRO groups; each holds GNUM (number), GLBL (label), GMSK (address mask) and ROM chunks
// of RID (name), RTYP (type), RLOG (logical number), RPHY (physical number) and RDT (data).
// The editor keeps unrecognised RIFF chunks when rewriting a file.
enum CroRomType { CRO_ROM_LOW = 0, CRO_ROM_HIGH = 1, CRO_ROM_BANKABLE = 2, CRO_ROM_MF2 = 3 };
struct CroRom {
    std::string id;
    uint32_t type = CRO_ROM_HIGH, logical = 0, physical = 0;
    Bytes data;
    Bytes extraChunks;                 // unrecognised subchunks, including their RIFF padding
};
struct CroGroup {
    uint32_t number = 0;               // GNUM; without one, the order the group was found in
    std::string label;
    uint32_t mask = 0xffffffff;        // GMSK; without one, every address bit counts
    std::vector<CroRom> roms;
    uint32_t machineHint = 0;          // optional experimental GTGT bitmap, SNA machine IDs
    Bytes extraChunks;
    bool hasBankable() const;
    bool needsWide() const;
};
bool isCro(const Bytes& input);
std::vector<CroGroup> parseCro(const Bytes& input, Bytes* rootExtraChunks = nullptr);
// The first group in file order. -1 means there is no group.
int croDefaultGroup(const std::vector<CroGroup>& groups);
// A CRO file of these groups, laid out as Logon-System's own CRO manager writes it
// (rom manager/CROMANAGER.html, exportCRO): each GRRO holds GNUM, GLBL, GMSK, then its ROM
// chunks of RID, RTYP, RLOG, RPHY, RDT; text with no 0 at its end; a pad byte after data of
// odd length, inside the GRRO's and ROM's own lengths.
Bytes serializeCro(const std::vector<CroGroup>& groups, const Bytes& rootExtraChunks = {});
// What would make these groups a bad CRO or a bad board: a GNUM twice, a bankable page past
// 31 or twice, two high ROMs on one number, RLOG past 255, more than one low or MF2 ROM, ROM
// sizes the hardware does not have. Empty when there is nothing to say.
std::vector<std::string> croProblems(const std::vector<CroGroup>& groups, bool allowWide = false);
// A cartridge's pages as CRO ROMs: a CPR's own cbNN chunks (the pages it holds, no mirror),
// or a raw image's 16K pages; cb00..07 bankable, the rest high, RLOG 7 for page 3 and 1
// for the others (as Logon-System's CRO manager imports a CPR). Throws for a file it cannot take.
std::vector<CroRom> croRomsFromCartridge(const Bytes& file);
// The GMSK that makes `pages` 16K pages repeat through the cartridge space, as a ROM chip
// of that size does (the next power of two).
uint32_t croMaskForPages(int pages);
// A cartridge group may also carry expansion ROMs selected through &DFxx.
// Keep the group's slots separate from the machine firmware and from user-fitted boards.
struct CroRomSet {
    bool wide = false;                 // virtual board: &DFxx selects every upper page by RPHY
    Bytes lower, mf2;
    std::array<Bytes, 256> upper;
};
struct CroMapping {
    Cartridge cartridge;
    std::shared_ptr<CroRomSet> roms;
};
CroMapping mapCroGroup(const CroGroup& group, bool allowWide = false);
// The cartridge a group's bankable ROMs make, as the Plus's 19-bit address (page << 14 |
// offset) sees it: the address is ANDed with GMSK and the ROM whose RPHY is the page of the
// result answers; a page with no ROM reads 0 (the guide: "An empty or norom ROM always
// returns 0"). All 32 pages are filled, so the mask alone decides the mirroring.
Cartridge croCartridge(const CroGroup& group);

} // namespace cpcse
