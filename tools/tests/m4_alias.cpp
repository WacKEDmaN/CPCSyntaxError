// From the repository root, with assertions enabled:
// g++ -std=c++17 -Isrc/core tools/tests/m4_alias.cpp src/core/m4_storage.cpp -o m4_alias
// ./m4_alias new-test-directory
#include "m4_storage.h"
#include <cassert>
#include <fstream>
#include <iostream>
using namespace cpcse;

int main(int argc, char** argv) {
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    M4Storage sd(argv[1]);
    const auto root = std::filesystem::path(argv[1]);
    std::filesystem::create_directory(root / "Long Directory");
    for (auto name : {"Midnight-Run-GX.cpr", "Midnight Run Two.cpr", "Long Directory/Long File.sav",
                      "Long Directory/Long File Other.sav", "Long Directory/LONGFI~1.SAV",
                      "An Extensionless Name", "Plain.BAS", "My Game.X", ".hidden"}) {
        std::ofstream(root / name) << name;
    }
    if (sd.find("MIDNIG~1.CPR") != "/Midnight Run Two.cpr") {
        std::cerr << "Failed to resolve the first generated CPR alias\n";
        return 1;
    }
    assert(sd.find("midnig~2.cpr") == "/Midnight-Run-GX.cpr");
    assert(sd.find("MIDNIG~3.CPR").empty());
    assert(sd.find("midnight-run-GX.CPR") == "/Midnight-Run-GX.cpr");
    assert(sd.find("LongDi~1/longfi~1.sav") == "/Long Directory/LONGFI~1.SAV");
    assert(sd.find("LongDi~1/longfi~2.sav") == "/Long Directory/Long File Other.sav");
    assert(sd.find("LongDi~1/longfi~3.sav") == "/Long Directory/Long File.sav");
    assert(sd.find("ANEXTE~1") == "/An Extensionless Name");
    assert(sd.find("MYGAME~1.X") == "/My Game.X");
    assert(sd.find("plain.bas") == "/Plain.BAS");
    assert(sd.find(".hidden").empty());
    // Check the actual names exported by CAT, including the reserved literal.
    for (const std::string dir : {"/", "/Long Directory"}) {
        const auto rows = sd.list(dir);
        const auto aliases = M4Storage::shortNames(rows);
        assert(aliases.size() == rows.size());
        for (size_t i = 0; i < rows.size(); ++i) {
            std::string name = aliases[i].substr(0, 8);
            std::string ext = aliases[i].substr(8);
            name.erase(name.find_last_not_of(' ') + 1);
            ext.erase(ext.find_last_not_of(' ') + 1);
            if (!ext.empty()) name += "." + ext;
            const std::string prefix = dir == "/" ? "/" : dir + "/";
            assert(sd.find(prefix + name) == prefix + rows[i].name);
        }
    }
    sd.cwd = "/Long Directory";
    assert(sd.find("LONGFI~3.SAV") == "/Long Directory/Long File.sav");
    std::cout << "M4 alias tests passed\n";
}
