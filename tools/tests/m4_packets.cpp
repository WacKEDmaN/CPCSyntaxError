// Link with cpcse-core. Pass a new directory name for the disposable card.
#include "m4.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static int send(cpcse::M4Board& m, int command, const std::vector<int>& data) {
    // memwrite sends a dummy length because the block exceeds 255 bytes.
    m.dataPortWrite(command == 0x431b ? 0 : int(data.size()) + 2);
    m.dataPortWrite(command);
    m.dataPortWrite(command >> 8);
    for (int value : data) m.dataPortWrite(value);
    m.ack();
    return m.rom.at(0x2803);
}

static void writes(cpcse::M4Board& m, const std::filesystem::path& card) {
    int fd = send(m, 0x4301, {0x86,'T','.','B','I','N',0});
    check(fd != 0xff && fd != 0, "open");
    check(send(m, 0x4303, {fd, 1, 2}) == 0, "ordinary write");
    std::vector<int> block{fd, 0, 4};
    std::string expected("\x01\x02", 2);
    for (int i = 0; i < 1024; ++i) {
        block.push_back(i & 255);
        expected.push_back(char(i & 255));
    }
    check(send(m, 0x431b, block) == 0, "1 KiB write");
    check(send(m, 0x431b, {fd, 1, 0, '!', '?'}) == 0, "declared count");
    check(send(m, 0x431b, {fd, 0, 0}) == 0, "empty write");
    check(send(m, 0x431b, {fd, 1}) != 0, "missing count byte");
    check(send(m, 0x431b, {fd, 2, 0, 'X'}) != 0, "truncated payload");
    check(send(m, 0x4304, {fd}) == 0, "close");
    std::ifstream file(card / "T.BIN", std::ios::binary);
    std::string actual((std::istreambuf_iterator<char>(file)), {});
    check(actual == expected + "!", "unexpected bytes on card");
}

int main(int argc, char** argv) try {
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    cpcse::M4Board m(nullptr);
    m.setCard(argv[1]);
    m.setEnabled(true);
    writes(m, argv[1]);
    std::cout << "M4 packet tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << "\n";
    return 1;
}
