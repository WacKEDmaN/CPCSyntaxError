// CPCSyntaxError GUI — a zip reader. See zip_read.h.
#include "zip_read.h"

#include "png_decode.h"

namespace cpcse {

namespace {

uint32_t le16(const std::vector<uint8_t>& z, size_t at) { return (uint32_t)z[at] | (uint32_t)z[at + 1] * 256u; }
uint32_t le32(const std::vector<uint8_t>& z, size_t at) { return le16(z, at) | le16(z, at + 2) * 65536u; }

uint32_t crc32(const std::vector<uint8_t>& data) {
    static uint32_t table[256];
    static bool made = false;
    if (!made) {
        for (uint32_t n = 0; n < 256; n++) {
            uint32_t c = n;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[n] = c;
        }
        made = true;
    }
    uint32_t c = 0xffffffffu;
    for (uint8_t b : data) c = table[(c ^ b) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

} // namespace

bool zipList(const std::vector<uint8_t>& zip, std::vector<ZipEntry>& entries, std::string& why) {
    entries.clear();
    // the end of central directory record: 22 bytes, then a comment of up to 65535
    const size_t n = zip.size();
    if (n < 22) { why = "not a zip file"; return false; }
    size_t end = 0;
    bool found = false;
    const size_t lowest = n > 22 + 65535 ? n - 22 - 65535 : 0;
    for (size_t at = n - 22 + 1; at-- > lowest;) {
        if (le32(zip, at) == 0x06054b50u && at + 22 + le16(zip, at + 20) == n) { end = at; found = true; break; }
    }
    if (!found) { why = "not a zip file (no end of central directory)"; return false; }
    const uint32_t count = le16(zip, end + 10), dirSize = le32(zip, end + 12), dirOffset = le32(zip, end + 16);
    if (count == 0xffff || dirOffset == 0xffffffffu) { why = "a ZIP64 archive (not read)"; return false; }
    if ((size_t)dirOffset + dirSize > end) { why = "a damaged zip (central directory out of the file)"; return false; }
    size_t at = dirOffset;
    for (uint32_t i = 0; i < count; i++) {
        if (at + 46 > end || le32(zip, at) != 0x02014b50u) { why = "a damaged zip (central directory)"; return false; }
        ZipEntry e;
        e.encrypted = (le16(zip, at + 8) & 1) != 0;
        e.method = le16(zip, at + 10);
        e.crc = le32(zip, at + 16);
        e.packedSize = le32(zip, at + 20);
        e.size = le32(zip, at + 24);
        const size_t nameLen = le16(zip, at + 28), extraLen = le16(zip, at + 30), commentLen = le16(zip, at + 32);
        e.localOffset = le32(zip, at + 42);
        if (at + 46 + nameLen + extraLen + commentLen > end) { why = "a damaged zip (a name past the directory)"; return false; }
        e.name.assign((const char*)&zip[at + 46], nameLen);
        for (char& c : e.name) if (c == '\\') c = '/';
        entries.push_back(e);
        at += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

bool zipExtract(const std::vector<uint8_t>& zip, const ZipEntry& e, std::vector<uint8_t>& data, std::string& why) {
    data.clear();
    if (e.encrypted) { why = e.name + " is encrypted"; return false; }
    if (e.size > ZIP_ENTRY_LIMIT) { why = e.name + " is too big"; return false; }
    const size_t at = e.localOffset;
    if ((size_t)at + 30 > zip.size() || le32(zip, at) != 0x04034b50u) { why = "a damaged zip (local header of " + e.name + ")"; return false; }
    const size_t start = at + 30 + le16(zip, at + 26) + le16(zip, at + 28);
    if (start > zip.size() || e.packedSize > zip.size() - start) { why = "a damaged zip (" + e.name + " is cut short)"; return false; }
    if (e.method == 0) {
        if (e.packedSize != e.size) { why = "a damaged zip (" + e.name + ")"; return false; }
        data.assign(zip.begin() + (std::ptrdiff_t)start, zip.begin() + (std::ptrdiff_t)(start + e.size));
    } else if (e.method == 8) {
        data.reserve(e.size);
        if (!inflateRaw(zip.data() + start, e.packedSize, data, e.size, why)) { why = e.name + ": " + why; return false; }
        if (data.size() != e.size) { why = "a damaged zip (" + e.name + " has the wrong size)"; return false; }
    } else { why = e.name + ": packed with method " + std::to_string(e.method) + " (only stored and deflated are read)"; return false; }
    if (crc32(data) != e.crc) { why = e.name + ": CRC error"; return false; }
    return true;
}

} // namespace cpcse
