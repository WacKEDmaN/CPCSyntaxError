// Link with cpcse-core. No SD card or cartridge image required.
#include "picogx.h"
#include <iostream>

using cpcse::PicoGX;

static void command(PicoGX& pico, int number) {
    pico.onRead(0, PicoGX::CONTACT1, 0);
    pico.onRead(0, PicoGX::CONTACT2, 0);
    pico.onRead(0, number, 0);
}

int main() {
    constexpr int size = PicoGX::SAVE_SIZE;
    for (int length : {0, 1, size - 3, size - 2, size - 1, size, size + 1}) {
        PicoGX pico;
        pico.save.assign(size, 0xa5);
        auto expected = pico.save;
        command(pico, PicoGX::CMD_WRITE);
        for (int i = 0; i < length; ++i) {
            const int byte = i & 0xff;
            pico.onRead(0, byte, 0);
            if (i < size) expected[i] = byte;
        }
        command(pico, PicoGX::CMD_STOP);
        if (pico.mode != PicoGX::NORMAL || pico.writePos != (length < size ? length : size)
            || pico.save != expected) {
            std::cerr << "PicoGX STOP after " << length << " bytes left position "
                      << pico.writePos << " and final byte " << int(pico.save.back()) << '\n';
            return 1;
        }
    }
    return 0;
}
