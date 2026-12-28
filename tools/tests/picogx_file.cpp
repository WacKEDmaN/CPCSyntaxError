// Link with cpcse-core. All writes are confined to a fresh temporary directory.
#include "picogx.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace cpcse;
namespace fs = std::filesystem;

static void writeByte(PicoGX& p, int value) {
    for (int a : {PicoGX::CONTACT1, PicoGX::CONTACT2, int(PicoGX::CMD_WRITE), value,
                  PicoGX::CONTACT1, PicoGX::CONTACT2, int(PicoGX::CMD_STOP)})
        p.onRead(0, a, 0);
}

int main() {
    auto dir = fs::temp_directory_path() / ("gx-save-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    auto path = dir / "saves" / "test.SAV";
    PicoGX p;
    p.launch({}, path.u8string());
    writeByte(p, 12);
    if (p.savesWritten != 1 || fs::file_size(path) != PicoGX::SAVE_SIZE) return 2;
    auto original = p.save;
    auto staging = [&](int i) { return fs::path(path).concat(".tmp" + std::to_string(i)); };
    for (int i = 0; i < 32; ++i) std::ofstream(staging(i)) << "busy";
    writeByte(p, 34);
    if (p.savesWritten != 1) return 3;
    for (int i = 1; i < 32; ++i) fs::remove(staging(i));
#ifdef _WIN32
    HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock == INVALID_HANDLE_VALUE) return 4;
    writeByte(p, 56);
    CloseHandle(lock);
    if (p.savesWritten != 1 || fs::exists(staging(1))) return 5;
#endif
    p.launch({}, path.u8string());
    if (p.save != original || fs::file_size(path) != original.size()) return 6;
    writeByte(p, 78);
    p.launch({}, path.u8string());
    if (p.savesWritten != 2 || p.save[0] != 78 || fs::file_size(staging(0)) != 4) return 7;
    // The save before it is the backup.
    const auto backup = fs::path(path).concat(".bak");
    std::ifstream old(backup, std::ios::binary);
    if (cpcse::Bytes(std::istreambuf_iterator<char>(old), {}) != original) return 8;
    old.close();
    fs::remove(backup);
    fs::remove(staging(0));
    fs::remove(path);
    fs::remove(path.parent_path());
    fs::remove(dir);
    std::cout << "PicoGX save replacement passed\n";
}
