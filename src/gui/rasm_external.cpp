// CPCSyntaxError GUI: RASM as a separate program. See rasm_external.h.
#include "rasm_external.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

#include "c_build.h"       // runProgram
#include "rasm_bridge.h"   // RASM_SYNTAX_*

namespace cpcse {
namespace fs = std::filesystem;

static const char* kMainName = "cpcse_main.asm";

static bool writeAll(const fs::path& p, const std::string& text) {
    std::ofstream f(p, std::ios::binary);
    f.write(text.data(), (std::streamsize)text.size());
    return (bool)f;
}
static std::vector<uint8_t> readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
// RASM colours its output with ANSI sequences (ESC [ ... m): left out.
static std::string plain(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            i += 2;
            while (i < s.size() && !(s[i] >= '@' && s[i] <= '~')) i++;
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}
static void syntaxSwitches(int syntax, std::vector<std::string>& args) {
    // & is the Amstrad hex prefix (&4000, &BB5A): -amper in the RASM, Maxam and WinAPE modes,
    // as in rasm_bridge.c. AND is then written "and".
    switch (syntax) {
        case RASM_SYNTAX_RASM: args.push_back("-amper"); break;
        case RASM_SYNTAX_MAXAM: args.push_back("-m"); args.push_back("-amper"); break;
        case RASM_SYNTAX_AS80: args.push_back("-ass"); break;
        case RASM_SYNTAX_UZ80: args.push_back("-uz"); break;
        case RASM_SYNTAX_DAMS: args.push_back("-dams"); break;
        case RASM_SYNTAX_PASMO: args.push_back("-pasmo"); break;
        case RASM_SYNTAX_WINAPE: args.push_back("-m"); args.push_back("-amper"); break;
        default: break;
    }
}

ExternalRasmResult runExternalRasm(const std::string& rasmProgram, const std::string& source,
                                   const std::string& mainPath, int syntax) {
    ExternalRasmResult r;
    std::error_code ec;
    static std::atomic<unsigned> serial{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path tmp = fs::temp_directory_path(ec) / ("cpcse-rasm-" + std::to_string(stamp) + "-" + std::to_string(serial++));
    if (ec || !fs::create_directories(tmp, ec)) { r.fatal = "no temporary folder for the RASM program"; return r; }
    const fs::path folder = mainPath.empty() ? fs::current_path(ec) : fs::u8path(mainPath).parent_path();
    const fs::path mainTmp = tmp / kMainName, bin = tmp / "out.bin", sym = tmp / "out.sym", sna = tmp / "out.sna";
    auto common = [&](std::vector<std::string>& args) {
        args.push_back("-me"); args.push_back("0");                  // no error limit (as the built-in)
        syntaxSwitches(syntax, args);
        if (!folder.empty()) args.push_back("-I" + folder.u8string());
    };

    // 1. the bytes, their load address (the AMSDOS header), the symbols, the errors
    std::string output;
    writeAll(mainTmp, source + "\n        amsdos\n");
    std::vector<std::string> a = { rasmProgram, mainTmp.u8string(), "-ob", bin.u8string(), "-os", sym.u8string(), "-s", "-sa" };
    common(a);
    const int code = runProgram(a, folder.u8string(), output);
    if (code == -1 && output.empty()) {
        r.fatal = "the RASM program did not start: " + rasmProgram;
        fs::remove_all(tmp, ec);
        return r;
    }
    std::istringstream lines(plain(output));
    std::string line, last;
    while (std::getline(lines, line)) {
        if (!line.empty()) last = line;
        if (line.rfind("Error:", 0) != 0) continue;
        const size_t open = line.find('['), close = line.find(']', open == std::string::npos ? 0 : open);
        if (open == std::string::npos || close == std::string::npos) continue;   // "Error: 1 error"
        const std::string where = line.substr(open + 1, close - open - 1);
        const size_t colon = where.rfind(':');
        ExternalRasmResult::Error e;
        e.file = colon == std::string::npos ? where : where.substr(0, colon);
        e.line = colon == std::string::npos ? 0 : std::atoi(where.c_str() + colon + 1);
        e.text = line.substr(close + 1);
        while (!e.text.empty() && e.text.front() == ' ') e.text.erase(0, 1);
        if (fs::u8path(e.file).filename().u8string() == kMainName) e.file.clear();   // the editor's text
        else if (!e.file.empty() && fs::u8path(e.file).is_relative()) e.file = (folder / fs::u8path(e.file)).u8string();
        r.errors.push_back(e);
    }
    const std::vector<uint8_t> b = readAll(bin);
    if (b.size() >= 128) {
        r.start = b[21] | b[22] << 8;
        r.out.assign(b.begin() + 128, b.end());
    }
    const std::vector<uint8_t> symBytes = readAll(sym);
    std::istringstream symLines(std::string(symBytes.begin(), symBytes.end()));
    while (std::getline(symLines, line)) {                        // "NAME #HEX B0 L"
        std::istringstream words(line);
        std::string name, value;
        if (!(words >> name >> value) || value.size() < 2 || value[0] != '#') continue;
        r.symbols.emplace_back(name, (int)std::strtol(value.c_str() + 1, nullptr, 16));
    }
    r.ret = (code == 0 && r.errors.empty()) ? 0 : 1;
    if (r.ret != 0 && r.errors.empty()) r.fatal = last.empty() ? "the RASM program stopped (exit " + std::to_string(code) + ")" : last;

    // 2. the RUN address: a snapshot's PC
    if (r.ret == 0) {
        writeAll(mainTmp, "        buildsna\n        bankset 0\n" + source);
        std::vector<std::string> s = { rasmProgram, mainTmp.u8string(), "-oi", sna.u8string() };
        common(s);
        std::string snaOutput;
        if (runProgram(s, folder.u8string(), snaOutput) == 0) {
            const std::vector<uint8_t> h = readAll(sna);
            if (h.size() >= 0x100) {
                const int pc = h[0x23] | h[0x24] << 8;
                r.run = pc ? pc : -1;
            }
        }
    }
    fs::remove_all(tmp, ec);                                      // (its own temporary files only)
    return r;
}

std::string externalRasmVersion(const std::string& rasmProgram) {
    std::string output;
    runProgram({ rasmProgram }, "", output);
    std::istringstream lines(plain(output));
    std::string line;
    while (std::getline(lines, line))
        if (line.rfind("RASM", 0) == 0) return line;
    return "";
}

} // namespace cpcse
