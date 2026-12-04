// CPCSyntaxError GUI: RASM as a SEPARATE PROGRAM (a rasm executable that the user chose in the
// assembler window: "RASM program"). A new RASM release then needs no new build of this
// program: download it and select it. The built-in RASM (rasm_bridge.c) stays the default.
//
// The window needs what the built-in RASM gives (rasm.h, s_rasm_info): the bytes, their load
// address, the run address, the errors (file, line, text) and the symbols. A separate rasm gives
// them in two runs, both from the main file's folder (INCLUDE and INCBIN are read from there):
//   1. the source with AMSDOS added at its end: the binary (-ob) has a 128-byte AMSDOS header
//      with the load address and the length; the symbols (-os, -s -sa); the "Error: [file:line]"
//      lines of its output.
//   2. only if 1 assembled: the source with BUILDSNA and BANKSET 0 added at its start: the
//      snapshot's PC (-oi) is the RUN address (0: no RUN, as RASM leaves it).
// The main file goes to the system's temporary folder as it is in the editor (saved or not).
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cpcse {

struct ExternalRasmResult {
    int ret = -1;                                   // 0: assembled
    std::string fatal;                              // the program did not run, or stopped with no error line
    std::vector<uint8_t> out;
    int start = -1, run = -1;
    struct Error { int line = 0; std::string file, text; };   // file "": the main file (the editor)
    std::vector<Error> errors;
    std::vector<std::pair<std::string, int>> symbols;
};

// syntax: RASM_SYNTAX_* (rasm_bridge.h), as the same switches on rasm's command line.
ExternalRasmResult runExternalRasm(const std::string& rasmProgram, const std::string& source,
                                   const std::string& mainPath, int syntax);

// "RASM v3.3.5 (build 29/11/2026) - Monolith" from the program's own first output line, or "".
std::string externalRasmVersion(const std::string& rasmProgram);

} // namespace cpcse
