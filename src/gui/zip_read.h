// CPCSyntaxError GUI — a zip reader for drag and drop: a dropped .zip gives up the disc,
// cartridge, snapshot or tape inside it.
//
// PKWARE's APPNOTE.TXT: the end of central directory record, the central directory and each
// file's local header. Stored (method 0) and deflated (method 8, png_decode.h's inflateRaw)
// files, checked against their CRC-32. Encrypted files and ZIP64 archives are refused. Every
// offset and size is checked against the file, so a damaged zip only fails.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace cpcse {

struct ZipEntry {
    std::string name;                // as stored, with '/' between folders
    uint32_t method = 0, crc = 0, packedSize = 0, size = 0, localOffset = 0;
    bool encrypted = false;
};

// The largest file this reader unpacks (a 16 MB CRO is the biggest CPC medium it expects).
constexpr size_t ZIP_ENTRY_LIMIT = 64u * 1024u * 1024u;

// The files in the archive, in the central directory's order.
bool zipList(const std::vector<uint8_t>& zip, std::vector<ZipEntry>& entries, std::string& why);
// One file's bytes, unpacked and checked against its CRC-32.
bool zipExtract(const std::vector<uint8_t>& zip, const ZipEntry& entry, std::vector<uint8_t>& data, std::string& why);

} // namespace cpcse
