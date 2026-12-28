// Link with cpcse-core. Optional arguments are paths to ordinary CPRs (read only).
#include "cpr_loader.h"
#include "picogx.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace cpcse;

static bool check(const Bytes& image) {
    const auto plain = parseCartridge(image);
    const auto pico = picoGxPages(image);
    for (size_t i = 0; i < plain.banks.size(); ++i) {
        if (i < pico.size() ? plain.banks[i] != pico[i] : !plain.banks[i].empty()) return false;
    }
    return plain.bankCount > 0;
}

int main(int argc, char** argv) {
    for (int pad : {0, 1}) {
        Bytes image = {'R','I','F','F',0,0,0,0,'A','M','S','!', 'J','U','N','K',1,0,0,0,42};
        if (pad) image.push_back(0);
        image.insert(image.end(), {'c','b','0','0',0,64,0,0});
        image.resize(image.size() + BANK_SIZE, 0xa5);
        image.insert(image.end(), {'c','b','0','1',1,0,0,0,77});
        image[4] = uint8_t(image.size() - 8);
        image[5] = uint8_t((image.size() - 8) >> 8);
        if (!check(image)) return 1;
        auto pages = picoGxPages(image);
        if (pages.size() != 2 || pages[0].back() != 0xa5 || pages[1][0] != 77) return 2;
        // BUILDCPR LEGACY can put banks beyond 31 after odd metadata too.
        auto extended = image;
        extended[extended.size() - 7] = '9';
        extended[extended.size() - 6] = '5';
        if (!check(extended) || parseCartridge(extended).banks.size() != 96 ||
            picoGxPages(extended).at(95).at(0) != 77) return 6;
        image.pop_back();
        try { parseCartridge(image); return 3; } catch (const std::runtime_error&) {}
        try { picoGxPages(image); return 4; } catch (const std::runtime_error&) {}
    }
    for (int i = 1; i < argc; ++i) {
        std::ifstream f(argv[i], std::ios::binary);
        if (!f || !check(Bytes(std::istreambuf_iterator<char>(f), {}))) return 5;
        std::cout << "Matched banks: " << argv[i] << '\n';
    }
    std::cout << "CPR padding passed\n";
}
