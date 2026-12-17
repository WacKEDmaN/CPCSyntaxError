// CPCSyntaxError GUI — a RAR reader for drag and drop: a dropped .rar gives up the disc,
// cartridge, snapshot or tape inside it, as a .zip does (zip_read.h).
//
// Through RARLAB's UnRAR library (third_party/unrar, built as UnRAR.dll is: RAR 1.5 to RAR 5).
// The file is tested, not extracted: its bytes come back through UnRAR's data callback, so
// UnRAR itself writes nothing to the disc. Encrypted and multi-volume archives are refused.
//
// The UnRAR licence asks for this paragraph in the source comments of a package that uses it:
//   UnRAR source code may be used in any software to handle RAR archives without limitations
//   free of charge, but cannot be used to develop RAR (WinRAR) compatible archiver and to
//   re-create RAR compression algorithm, which is proprietary. Distribution of modified UnRAR
//   source code in separate form or as a part of other software is permitted, provided that
//   full text of this paragraph, starting from "UnRAR source code" words, is included in
//   license, or in documentation if license is not available, and in source code comments of
//   resulting package.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cpcse {

// The first file in the archive that `wanted` takes (its name, '/' between folders): its
// name and bytes, and how many files `wanted` took in all. False and `why` when there is
// none, or the archive cannot be read. A file bigger than `limit` bytes is refused.
bool rarFirstFile(const std::string& path, const std::function<bool(const std::string&)>& wanted,
                  std::string& name, std::vector<uint8_t>& data, int& count, size_t limit, std::string& why);

} // namespace cpcse
