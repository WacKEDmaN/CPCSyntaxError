// Link with cpcse-core. No firmware, SD folder or game required.
#include "emulator.h"
#include "memory.h"
#include "picogx.h"
#include "sna.h"
#include "timeline.h"
#include <iostream>
#include <stdexcept>

using namespace cpcse;

static int check(int stride) {
    auto machine = std::make_unique<GX4000>();
    auto& memory = *machine->memory;
    const auto legacy = parseSna(createSna(machine.get()));
    if (!legacy.picoState.empty()) return 1;
    PicoGX p;
    std::vector<Bytes> banks(2 * stride + 1);
    for (int b : {0, stride, 2 * stride}) banks[b].assign(16384, uint8_t(b));
    p.launch(banks, "", stride);
    p.mapBlock = [&](const std::vector<Bytes>& pages) { memory.loadCartridge(pages); };
    p.mapBlock(p.blockPages(0));
    memory.picoGx = &p;
    auto read = [&](int address) { p.onRead(0, address, 0); };
    for (int kind : {0, 1, 2}) {
        read(0x3ffd);
        read(PicoGX::CONTACT1); read(PicoGX::CONTACT2); read(PicoGX::CMD_WRITE);
        read(42); read(PicoGX::CONTACT1);
        const auto session = p.saveSession();
        auto rewind = MachineSnapshot::capture(*machine);
        auto snapshot = parseSna(createSna(machine.get(), kind == 1));
        read(PicoGX::CONTACT2); read(PicoGX::CMD_STOP);
        read(0x3fff);
        p.save[0] = 99;
        if (kind == 2) rewind->restore(*machine);
        else applySna(machine.get(), snapshot);
        if (p.block != 2 || memory.cartridge[0][0] != 2 * stride || p.saveSession() != session) return 2;
        read(PicoGX::CONTACT2); read(PicoGX::CMD_STOP);
        if (p.mode != PicoGX::NORMAL || p.writePos != 1 || p.save[0] != 42 ||
            p.save[1] != 0 || p.savesWritten) return 3;
    }
    auto snapshot = parseSna(createSna(machine.get()));
    // Identical bytes with a different block layout must not resume this session.
    read(0x3fff);
    auto first = parseSna(createSna(machine.get()));
    p.launch(banks, "", stride == 32 ? 16 : 32);
    try { applySna(machine.get(), first); return 6; }
    catch (const std::runtime_error&) {}
    banks[stride][0] ^= 1;
    p.launch(banks, "", stride);
    try { applySna(machine.get(), snapshot); return 4; }
    catch (const std::runtime_error&) {}
    if (p.save[0] != 0 || p.block != 0) return 5;
    applySna(machine.get(), legacy);
    return 0;
}

int main() {
    for (int stride : {32, 16, 8})
        if (int result = check(stride)) return result;
    std::cout << "PicoGX snapshot and rewind passed\n";
}
