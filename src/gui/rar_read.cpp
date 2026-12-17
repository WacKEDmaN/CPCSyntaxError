// CPCSyntaxError GUI — a RAR reader. See rar_read.h (and its UnRAR licence paragraph).
#include "rar_read.h"

#include <algorithm>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#else
#define _UNIX
#endif
#include "dll.hpp"

namespace cpcse {

namespace {

struct Collect {
    std::vector<uint8_t>* data = nullptr;
    size_t limit = 0;
    bool tooBig = false, password = false, volume = false;
};

int CALLBACK rarCallback(UINT msg, LPARAM user, LPARAM p1, LPARAM p2) {
    Collect& c = *(Collect*)user;
    switch (msg) {
        case UCM_PROCESSDATA:
            if (!c.data) return 1;
            if ((size_t)p2 > c.limit - std::min(c.limit, c.data->size())) { c.tooBig = true; return -1; }
            c.data->insert(c.data->end(), (const uint8_t*)p1, (const uint8_t*)p1 + (size_t)p2);
            return 1;
        case UCM_NEEDPASSWORD: case UCM_NEEDPASSWORDW: c.password = true; return -1;
        case UCM_CHANGEVOLUME: case UCM_CHANGEVOLUMEW: c.volume = true; return -1;
        default: return -1;                                  // a large dictionary: refused too
    }
}

std::string errorText(int code) {
    switch (code) {
        case ERAR_NO_MEMORY: return "not enough memory";
        case ERAR_BAD_DATA: return "a CRC error (damaged data)";
        case ERAR_BAD_ARCHIVE: case ERAR_UNKNOWN_FORMAT: return "not a RAR archive this reader takes";
        case ERAR_EOPEN: return "cannot be opened";
        case ERAR_EREAD: return "cannot be read";
        case ERAR_MISSING_PASSWORD: case ERAR_BAD_PASSWORD: return "encrypted (no password is asked for)";
        case ERAR_LARGE_DICT: return "its dictionary is too large";
        default: return "error " + std::to_string(code);
    }
}

} // namespace

bool rarFirstFile(const std::string& path, const std::function<bool(const std::string&)>& wanted,
                  std::string& name, std::vector<uint8_t>& data, int& count, size_t limit, std::string& why) {
    name.clear(); data.clear(); count = 0;
    std::wstring arc = std::filesystem::u8path(path).wstring();
    Collect c;
    c.limit = limit;
    RAROpenArchiveDataEx open{};
    open.ArcNameW = arc.data();
    open.OpenMode = RAR_OM_EXTRACT;
    open.Callback = rarCallback;
    open.UserData = (LPARAM)&c;
    HANDLE h = RAROpenArchiveEx(&open);
    if (!h || open.OpenResult != ERAR_SUCCESS) { why = errorText(open.OpenResult); if (h) RARCloseArchive(h); return false; }
    bool got = false;
    for (;;) {
        RARHeaderDataEx head{};
        const int r = RARReadHeaderEx(h, &head);
        if (r == ERAR_END_ARCHIVE) break;
        if (r != ERAR_SUCCESS) { if (!got) why = errorText(r); break; }
        std::string file = std::filesystem::path(head.FileNameW).u8string();
        for (char& ch : file) if (ch == '\\') ch = '/';
        const bool take = !(head.Flags & RHDF_DIRECTORY) && wanted(file);
        if (take) count += 1;
        if (take && !got) {
            if (head.Flags & RHDF_ENCRYPTED) { why = file + " is encrypted"; RARProcessFileW(h, RAR_SKIP, nullptr, nullptr); continue; }
            c.data = &data;
            const int p = RARProcessFileW(h, RAR_TEST, nullptr, nullptr);
            c.data = nullptr;
            if (p != ERAR_SUCCESS) {
                why = file + ": " + (c.tooBig ? std::string("too big") : c.password ? std::string("encrypted (no password is asked for)")
                                    : c.volume ? std::string("in more than one volume") : errorText(p));
                data.clear();
                break;
            }
            name = file; got = true;
        } else if (RARProcessFileW(h, RAR_SKIP, nullptr, nullptr) != ERAR_SUCCESS) break;
    }
    RARCloseArchive(h);
    if (!got && why.empty()) why = "nothing in it to load";
    return got;
}

} // namespace cpcse
