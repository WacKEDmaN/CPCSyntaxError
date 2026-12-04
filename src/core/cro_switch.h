// The proposed CRO group commands on the PicoGX cartridge read bus.
#pragma once
#include "common.h"

// The CRO group commands on the cartridge bus: from TRONIC GPA (v0.18.0).
namespace cpcse {

struct CroSwitchState {
    enum Transfer : uint8_t { Idle, Select, ReplyGroup, ReplyStatus };
    enum Status : uint8_t { Ok, UnknownGroup, NoCro };
    uint32_t group = 0;
    Status status = NoCro;
    uint8_t contact = 0;           // consecutive PicoGX contact addresses read so far
    Transfer transfer = Idle;

    void command(int address) {
        if (address == 0x10) transfer = Select;
        if (address == 0x11) transfer = ReplyGroup;
    }
};

} // namespace cpcse
