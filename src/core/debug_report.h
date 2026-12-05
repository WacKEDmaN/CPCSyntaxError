// CPCSyntaxError: what a device shows the debugger (the Devices tabs of the Expansion port
// window, gui_expansion.cpp). User 2026-12-05: "full debugging for everything, all expansions:
// registers, ports, memory contents, pointers".
//
// A device fills a DebugReport with its state as it is now: groups of named values (its
// registers, its ports and what they do, its pointers and counters), and its memories (RAM,
// ROM, buffers) as bytes the window shows in hex. A memory marked writable is changed in place
// from the window: the device sees the change at once, as a poke into its RAM would be.
// Filling a report reads only: it never moves the device on, and never reads a port (a read
// can change a device: a FIFO, a status bit that clears).
#pragma once

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace cpcse {

struct DebugReport {
    struct Row { std::string name, value; };
    struct Group { std::string title; std::vector<Row> rows; };
    struct Memory {
        std::string name;
        uint8_t* data = nullptr;           // writable memory
        const uint8_t* view = nullptr;     // read-only memory (a ROM, a buffer the device owns)
        size_t size = 0;
        uint32_t base = 0;                 // the address of its first byte, as the device counts
        int mark = -1;                     // a byte to show (a pointer into it), -1 none
        const uint8_t* bytes() const { return data ? data : view; }
    };
    std::vector<Group> groups;
    std::vector<Memory> memories;

    // a new group: the rows after it go into it
    void group(const std::string& title) { groups.push_back({ title, {} }); }
    // a row of the current group, printf style
    void row(const char* name, const char* format, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 3, 4)))
#endif
    {
        if (groups.empty()) group("State");
        char text[512];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        groups.back().rows.push_back({ name, text });
    }
    void text(const char* name, const std::string& value) { if (groups.empty()) group("State"); groups.back().rows.push_back({ name, value }); }
    void flag(const char* name, bool on) { text(name, on ? "yes" : "no"); }
    // a register list: "R0" .. "Rn-1", each in hex and decimal
    void registers(const char* prefix, const uint8_t* values, int count) {
        for (int i = 0; i < count; i++) {
            char n[32];
            std::snprintf(n, sizeof n, "%s%d", prefix, i);
            row(n, "&%02X  %3d", values[i], values[i]);
        }
    }
    void ram(const std::string& name, uint8_t* data, size_t size, uint32_t base = 0, int mark = -1) {
        if (data && size) memories.push_back({ name, data, nullptr, size, base, mark });
    }
    void rom(const std::string& name, const uint8_t* data, size_t size, uint32_t base = 0, int mark = -1) {
        if (data && size) memories.push_back({ name, nullptr, data, size, base, mark });
    }
};

// "&41 'A'" for a byte: its printable character too
inline std::string debugByte(int v) {
    char b[24];
    v &= 0xff;
    if (v >= 32 && v < 127) std::snprintf(b, sizeof b, "&%02X '%c'", v, v);
    else std::snprintf(b, sizeof b, "&%02X", v);
    return b;
}

} // namespace cpcse
