// CPCSyntaxError — writing a file whole or not at all (see file_write.h).
#include "file_write.h"
#include <cstdio>
#include <filesystem>

namespace cpcse {

bool writeFileSafely(const std::string& path, const void* data, size_t size, std::string* why) {
    namespace fs = std::filesystem;
    // UTF-8 names. Not by way of the narrow C names: a Windows older than 1903 does not know
    // the manifest's UTF-8 code page, and would write another name than the one it reads.
    fs::path target, temp;
    try { target = fs::u8path(path); temp = fs::u8path(path + ".cpcse-new"); }
    catch (const std::exception&) { target = fs::path(path); temp = fs::path(path + ".cpcse-new"); }
    {
#ifdef _WIN32
        std::FILE* f = _wfopen(temp.c_str(), L"wb");
#else
        std::FILE* f = std::fopen(temp.c_str(), "wb");
#endif
        if (!f) { if (why) *why = "cannot write " + path; return false; }
        const bool wrote = (size == 0 || std::fwrite(data, 1, size, f) == size);
        const bool closed = std::fclose(f) == 0;
        if (!wrote || !closed) {
            std::error_code ec;
            fs::remove(temp, ec);
            if (why) *why = "could not write all of " + path + " (disc full?); the old file is as it was";
            return false;
        }
    }
    std::error_code ec;
    fs::rename(temp, target, ec);   // replaces the old file in one step
    if (ec) {
        fs::remove(temp, ec);
        if (why) *why = "cannot replace " + path + ": " + ec.message();
        return false;
    }
    return true;
}

} // namespace cpcse
