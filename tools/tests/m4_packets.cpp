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

static void copies(cpcse::M4Board& m) {
    // M4ROM.s loads the snapshot header into the reply at E804, then
    // copies it into F300 before installing the READ/CLOSE packets at F200.
    int fd = send(m, 0x4301, {0x81,'T','.','B','I','N',0});
    check(fd != 0xff && fd != 0, "reopen");
    check(send(m, 0x4302, {fd, 0, 1}) == 0, "read header");
    auto at = [&](int address) { return m.rom.begin() + (address & 0x3fff); };
    cpcse::Bytes header(at(0xe804), at(0xe904));
    check(header[0] == 1 && header[255] == 253, "read contents");
    send(m, 0x43fc, {0,0xf3,0, 4,0xe8,0, 0,1});
    check(std::equal(header.begin(), header.end(), at(0xf300)), "copy from last reply");
    send(m, 0x43fd, {0,0xf2,2,0,0,5,2});
    check(send(m, 0x4302, {fd, 0, 2}) == 0, "read body");
    check(send(m, 0x4304, {fd}) == 0, "close input");
    check(*at(0xf200) == 5 && *at(0xf201) == 2, "lost loader packets");
    check(std::equal(header.begin(), header.end(), at(0xf300)), "lost header");
    send(m, 0x43fc, {1,0x33,0, 0,0x33,0, 8,0});
    check(std::equal(header.begin(), header.begin()+8, at(0xf301)), "overlap");
    auto last = *at(0xffff);
    send(m, 0x43fc, {0xff,0xff,0, 0,0xf3,0, 2,0});
    check(*at(0xffff) == last, "copy crosses bank boundary");
}

static void handles(cpcse::M4Board& m) {
    auto open = [&](int mode) { return send(m, 0x4301, {mode,'T','.','B','I','N',0}); };
    check(open(1) == 1 && open(2) == 2, "AMSDOS handles");
    for (int i = 0x10; i <= 0x19; ++i)
        check(open(0x81) == i && m.rom.at(0x2804) == 0, "real-mode allocation");
    check(open(0x81) == 0 && m.rom.at(0x2804) == 0xff, "handle exhaustion");
    check(send(m, 0x4304, {0x14}) == 0 && open(0x81) == 0x14, "reuse released handle");
    for (int i = 0x10; i <= 0x19; ++i) check(send(m, 0x4304, {i}) == 0, "close real handle");
    check(send(m, 0x4304, {1}) == 0 && send(m, 0x4304, {2}) == 0, "close AMSDOS");
    check(send(m, 0x4301, {0x81,'Z',0}) == 0 && m.rom.at(0x2804) == 255, "real missing");
    check(send(m, 0x4301, {1,'Z',0}) == 255 && m.rom.at(0x2804) == 4, "AMSDOS missing");
}

static void directories(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    const std::string history = (root / "history.txt").string();
    const auto a = root / "First";
    const auto b = root / "Second";
    fs::create_directories(a / "Sub");
    fs::create_directories(b / "Sub");
    {
        cpcse::M4Board m(nullptr);
        m.setCard(a.string(), history);
        m.setEnabled(true);
        check(send(m, 0x4308, {'S','U','B',0}) == 0, "change directory");
        check(send(m, 0x4308, {'X',0}) != 0, "missing directory");
        m.powerOn();
        check(m.storage->cwd == "/Sub", "power on");
    }
    cpcse::M4Board next(nullptr);
    next.setEnabled(true);
    next.setCard(b.string(), history);
    check(next.storage->cwd == "/", "cross-card restore");
    next.setCard(a.string(), history);
    check(next.storage->cwd == "/Sub", "cold restore");
    fs::rename(a / "Sub", a / "Moved");
    next.powerOn();
    check(next.storage->cwd == "/", "missing path fallback");
}

static void uploads(cpcse::M4Board& m, const std::filesystem::path& card) {
    const auto path = card / "C.BIN";
    std::string data;
    for (int i = 0; i < 32; ++i) data.append(16384, char(i));
    std::ofstream(path, std::ios::binary).write(data.data(), data.size());
    auto upload = [&](size_t banks) {
        send(m, 0x432f, {'C','.','B','I','N',0});
        check(m.cartFlash.size() == banks, "flash capacity");
        for (size_t i = 0; i < banks; ++i)
            check(m.cartFlash[i] == cpcse::Bytes(16384, i), "flash contents");
    };
    upload(32);
    m.limitFlash256 = true;
    check(m.cartFlash.size() == 32, "existing flash changed");
    upload(16);
    m.limitFlash256 = false;
    upload(32);
    std::ifstream file(path, std::ios::binary);
    check(std::string(std::istreambuf_iterator<char>(file), {}) == data, "source changed");
}

int main(int argc, char** argv) try {
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    cpcse::M4Board m(nullptr);
    m.setCard(argv[1]);
    m.setEnabled(true);
    writes(m, argv[1]);
    copies(m);
    handles(m);
    uploads(m, argv[1]);
    directories(argv[1]);
    std::cout << "M4 packet tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << "\n";
    return 1;
}
