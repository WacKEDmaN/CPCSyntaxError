// CPCSyntaxError GUI — the debugging windows, grouped:
//   Debugger  the run / step toolbar, the Z80's registers, flags and stack beside the
//             disassembly, breakpoints and watchpoints below
//   Chips     a tab each: CRTC, Gate Array, monitor, Plus ASIC, PSG, PPI, keyboard
//             matrix, disc controller, tape
//   Memory    the hex editor and the memory map (gui_memory_views.cpp)
// They read the chips' own state; the only things they change are what a debugger is
// for -- registers, memory, the PC.
#include "gui_shell.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include "imgui_internal.h"   // GetActiveID: the address box being typed in
#include <cmath>
#include <cstdio>
#include <string>

#include "core/emulator.h"
#include "core/asic.h"
#include "core/ay.h"
#include "core/crtc.h"
#include "core/dsk.h"
#include "core/fdc.h"
#include "core/gate_array.h"
#include "core/gate_array_model.h"
#include "core/keyboard.h"
#include "core/memory.h"
#include "core/monitor_renderer.h"
#include "core/ppi.h"
#include "core/tape.h"
#include "core/video.h"
#include "core/z80.h"

namespace cpcse {

static bool machineReady(EmuHost& host) {
    if (host.booted() && host.emu && host.emu->cpu && host.emu->memory) return true;
    ImGui::TextDisabled("No machine booted.");
    return false;
}

// ============================================================== toolbar
void GuiShell::debugToolbar() {
    bool running = !host.paused;
    if (ImGui::Button(running ? "Pause (F5)" : "Run (F5)")) { if (running) debugger.pause(); else debugger.run(); }
    if (after().button("Into (F7)")) debugger.stepInto();
    if (after().button("Over (F8)")) debugger.stepOver();
    if (after().button("Out (Sh+F8)")) debugger.stepOut();
    // back in time (the timeline): paused first, the message in place of the reason
    auto back = [&](const std::function<bool()>& go) {
        if (!host.paused) debugger.pause();
        go();
        host.breakReason = host.timelineMessage;
    };
    ImGui::BeginDisabled(!host.timelineEnabled);
    if (ImGui::Button("Back (Sh+F7)")) back([&] { return host.timelineStepBack(); });
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("One instruction back");
    if (after().button("Frame back")) back([&] { return host.timelineFrameBack(); });
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("To the start of the frame before");
    if (after().button("Run back (Sh+F5)")) back([&] { return host.timelineRunBack(); });
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Back to the last time a breakpoint was hit");
    {
        FlowRow w = after();
        w.textDisabled("Last write to");
        w.field(56.0f, "##lastwrite");
        static char lastWriteText[8] = "C000";
        ImGui::InputText("##lastwrite", lastWriteText, sizeof lastWriteText, ImGuiInputTextFlags_CharsHexadecimal);
        if (w.button("Go##lastwrite")) {
            const int a = debugger.parseAddress(lastWriteText);
            if (a >= 0) back([&] { return host.timelineLastWrite(a, a); });
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Back to the instruction that last wrote this address");
    }
    ImGui::EndDisabled();
    {
        const EmuHost::TimelineInfo t = host.timelineInfo();
        char rec[96];
        if (!host.timelineEnabled) std::snprintf(rec, sizeof rec, "Timeline off (Machine window)");
        else std::snprintf(rec, sizeof rec, "Recorded: %zu s, %zu inputs%s", t.snapshots * (size_t)host.timelineInterval / 50, t.inputs,
                           t.now < t.liveEnd ? ", replaying" : "");
        after().textDisabled(rec);
    }
    FlowRow state = after();
    state.spacing = 18.0f;
    if (host.paused) state.textColored(kAccent, host.breakReason.empty() ? "Paused" : host.breakReason.c_str());
    else state.textDisabled("Running");
}

// ============================================================== CPU
void GuiShell::cpuContent() {
    {
        WrapText wrapText;                     // a child window: its text wraps here
        GX4000* e = host.emu;
        Z80* c = e->cpu;
        const bool edit = host.paused;
        sectionHeading(edit ? "REGISTERS (editable while paused)" : "REGISTERS");

        auto pair16 = [&](const char* name, int& hi, int& lo) {
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", name);
            ImGui::TableNextColumn();
            int v = ((hi & 0xff) << 8) | (lo & 0xff);
            if (edit) {
                ImGui::SetNextItemWidth(52);
                ImGui::PushID(name);
                if (ImGui::InputScalar("##v", ImGuiDataType_S32, &v, nullptr, nullptr, "%04X", ImGuiInputTextFlags_CharsHexadecimal)) {
                    hi = (v >> 8) & 0xff; lo = v & 0xff;
                    host.timelineEdited();
                }
                ImGui::PopID();
            } else ImGui::Text("%04X", v);
        };
        auto reg16 = [&](const char* name, int& r) {
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", name);
            ImGui::TableNextColumn();
            if (edit) {
                int v = r & 0xffff;
                ImGui::SetNextItemWidth(52);
                ImGui::PushID(name);
                if (ImGui::InputScalar("##v", ImGuiDataType_S32, &v, nullptr, nullptr, "%04X", ImGuiInputTextFlags_CharsHexadecimal)) { r = v & 0xffff; host.timelineEdited(); }
                ImGui::PopID();
            } else ImGui::Text("%04X", r & 0xffff);
        };
        auto reg8 = [&](const char* name, int& r) {
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", name);
            ImGui::TableNextColumn();
            if (edit) {
                int v = r & 0xff;
                ImGui::SetNextItemWidth(52);
                ImGui::PushID(name);
                if (ImGui::InputScalar("##v", ImGuiDataType_S32, &v, nullptr, nullptr, "%02X", ImGuiInputTextFlags_CharsHexadecimal)) { r = v & 0xff; host.timelineEdited(); }
                ImGui::PopID();
            } else ImGui::Text("%02X", r & 0xff);
        };
        if (ImGui::BeginTable("##regs", 4, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("n1", ImGuiTableColumnFlags_WidthFixed, 28);
            ImGui::TableSetupColumn("v1", ImGuiTableColumnFlags_WidthFixed, 60);
            ImGui::TableSetupColumn("n2", ImGuiTableColumnFlags_WidthFixed, 28);
            ImGui::TableSetupColumn("v2", ImGuiTableColumnFlags_WidthFixed, 60);
            reg16("PC", c->pc); reg16("SP", c->sp);
            pair16("AF", c->a, c->f); pair16("AF'", c->ap, c->fp);
            pair16("BC", c->b, c->c); pair16("BC'", c->bp, c->cp);
            pair16("DE", c->d, c->e); pair16("DE'", c->dp, c->ep);
            pair16("HL", c->h, c->l); pair16("HL'", c->hp, c->lp);
            reg16("IX", c->ix); reg16("IY", c->iy);
            reg8("I", c->i); reg8("R", c->r);
            ImGui::EndTable();
        }
        // Flags, clickable while paused.
        const char* names = "SZ5H3PNC";
        FlowRow flags;
        flags.textDisabled("F");
        for (int b = 0; b < 8; b++) {
            int mask = 0x80 >> b;
            bool on = (c->f & mask) != 0;
            char label[8]; std::snprintf(label, sizeof(label), "%c##f%d", names[b], b);
            ImGui::PushStyleColor(ImGuiCol_Text, on ? kAccent : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (flags.smallButton(label) && edit) c->f ^= mask;
            ImGui::PopStyleColor();
        }
        ImGui::Text("IM %d   IFF1 %d  IFF2 %d  %s", c->im, c->iff1 ? 1 : 0, c->iff2 ? 1 : 0, c->halted ? "HALT" : "");
        if (edit) {
            if (after().smallButton(c->iff1 ? "DI" : "EI")) { c->iff1 = c->iff2 = !c->iff1; }
        }

        sectionHeading("STACK");
        for (int i = 0; i < 8; i++) {
            int a = (c->sp + i * 2) & 0xffff;
            int w = e->memory->readMapped(a) | (e->memory->readMapped((a + 1) & 0xffff) << 8);
            auto lbl = debugger.labelAt.find(w);
            ImGui::PushID(i);
            char line[96];
            std::snprintf(line, sizeof(line), "+%-2d %04X  %s", i * 2, w, lbl != debugger.labelAt.end() ? lbl->second.c_str() : "");
            if (ImGui::Selectable(line)) showInDisassembly(w);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click: show &%04X in the disassembly", w);
            ImGui::PopID();
        }

        sectionHeading("TIMING");
        // from the zero set with "Zero"; a new machine's clock starts again below it
        const long long now = e->machineCycles;
        if (timingZero > now) timingZero = 0;
        const long long since = now - timingZero;
        char count[64];
        if (timingNops) {
            // a NOP is 1 usec, 4 T-states: the machine's time is in whole usec
            if (since % 4) std::snprintf(count, sizeof count, "machine NOP  %lld +%lldT", since / 4, since % 4);
            else std::snprintf(count, sizeof count, "machine NOP  %lld", since / 4);
        } else std::snprintf(count, sizeof count, "machine T  %lld", since);
        ImGui::TextUnformatted(count);
        if (after().smallButton("Zero##timing")) timingZero = now;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Count from 0 from here (the machine's own clock runs on)");
        if (after().smallButton(timingNops ? "NOP##timingunit" : "T##timingunit")) timingNops = !timingNops;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show T-states, or NOPs: 4 T-states, one microsecond each, as CPC programmers count");
        // The count against one frame, 19968 NOPs (312 lines of 64): 19968 less the count, so
        // + is what is left to a frame and - how far past it. Only up to 22000 NOPs, where a
        // count is still about one frame (user 2026-11-17).
        if (const std::string frame = timingToFrame(since); !frame.empty()) {
            ImGui::TextColored(since > 19968LL * 4 ? kWarn : kInfo, "%s", frame.c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("19968 NOPs (one frame: 312 lines of 64 NOPs) less the NOP count above.\n"
                                  "+: NOPs still to go to a frame;  -: NOPs past it. Shown up to 22000 NOPs.");
        }
        if (timingZero) ImGui::TextDisabled("since the zero; %lld T in all", now);
        ImGui::Text("picture    %d   beam %d,%d", e->classicMonitorFrame,
                    e->classicMonitorCharacter, e->classicMonitorLine);
    }
}

// The TIMING section's line against one frame: 19968 NOPs less the count (T-states in, the
// part of a NOP shown in T), "" past 22000 NOPs.
std::string GuiShell::timingToFrame(long long tStates) {
    if (tStates < 0 || tStates > 22000LL * 4) return "";
    const long long diffT = 19968LL * 4 - tStates;
    char frame[64];
    if (diffT % 4) std::snprintf(frame, sizeof frame, "to 19968   %+lld %+lldT", diffT / 4, diffT % 4);
    else std::snprintf(frame, sizeof frame, "to 19968   %+lld", diffT / 4);
    return frame;
}

// ============================================================== Disassembly
// The instruction that ends exactly at `address`: decode forward from a little way back
// and keep the chain that lands on it (Z80 code cannot be decoded backwards).
int GuiShell::disasmPrevious(int address) {
    GX4000* e = host.emu;
    auto read = [e](int a) { return e->memory->readMapped(a & 0xffff); };
    address &= 0xffff;
    for (int back = 16; back >= 1; back--) {
        int s = (address - back) & 0xffff, last = -1;
        for (int guard = 0; guard < 16; guard++) {
            int dist = (address - s) & 0xffff;
            if (dist == 0) return last;
            if (dist > 16) break;
            last = s;
            DisasmResult d = debugger.disassembler.disassemble(read, s);
            s = d.next & 0xffff;
        }
    }
    return (address - 1) & 0xffff;
}

void GuiShell::showInDisassembly(int address) {
    panelOpen("Debugger") = true;
    disasmFollow = false;
    disasmTop = address & 0xffff;
    ImGui::SetWindowFocus("Debugger");
}

void GuiShell::showInMemory(int address) {
    panelOpen("Memory") = true;
    memView = 0;
    memFollow = false;
    memSelected = address & 0xffff;
    memTop = address & 0xfff0;
    memScrollTo = true;
    memTabRequest = 0;
    ImGui::SetWindowFocus("Memory");
}

// "&BB5A" in an operand becomes "TXT_OUTPUT" when the assembler named that address.
static std::string withLabels(const std::string& mnem, const std::unordered_map<int, std::string>& labels) {
    if (labels.empty()) return mnem;
    std::string out;
    for (size_t i = 0; i < mnem.size(); i++) {
        if (mnem[i] == '&' && i + 4 < mnem.size() + 1 && i + 5 <= mnem.size()) {
            bool hex4 = true;
            for (int k = 1; k <= 4; k++) hex4 = hex4 && std::isxdigit((unsigned char)mnem[i + k]);
            bool longer = i + 5 < mnem.size() && std::isxdigit((unsigned char)mnem[i + 5]);
            if (hex4 && !longer) {
                auto it = labels.find(std::stoi(mnem.substr(i + 1, 4), nullptr, 16));
                if (it != labels.end()) { out += it->second; i += 4; continue; }
            }
        }
        out += mnem[i];
    }
    return out;
}

void GuiShell::disassemblyContent() {
    {
        GX4000* e = host.emu;
        const int pc = e->cpu->pc & 0xffff;
        auto read = [e](int a) { return e->memory->readMapped(a & 0xffff); };

        ImGui::Checkbox("Follow PC", &disasmFollow);
        after().field(120, "##goto");
        if (ImGui::InputTextWithHint("##goto", "address / label", disasmGoto, sizeof(disasmGoto), ImGuiInputTextFlags_EnterReturnsTrue)) {
            int a = debugger.parseAddress(disasmGoto);
            if (a >= 0) { disasmTop = a; disasmFollow = false; }
        }
        if (after().smallButton("PC")) { disasmFollow = true; disasmLastPc = -1; }
        if (after().smallButton("Export .asm...")) {
            std::snprintf(exportFrom, sizeof exportFrom, "%04X", disasmTop & 0xffff);
            std::snprintf(exportTo, sizeof exportTo, "%04X", (disasmTop + 0xff) & 0xffff);
            exportOpen = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A range of memory as RASM source, labels for its jumps and calls (it assembles back to the same bytes)");
        disassemblyExportPopup();

        const float lineH = ImGui::GetTextLineHeightWithSpacing();
        ImGui::BeginChild("##dis", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const int rows = std::max(4, (int)(ImGui::GetContentRegionAvail().y / lineH));

        // Keep the PC in view: re-anchor a few instructions above it when it leaves.
        if (disasmFollow && pc != disasmLastPc) {
            bool visible = false;
            int a = disasmTop;
            for (int i = 0; i < rows - 2; i++) { if (a == pc) { visible = true; break; } a = debugger.disassembler.disassemble(read, a).next & 0xffff; }
            if (!visible) { int t = pc; for (int i = 0; i < 3; i++) t = disasmPrevious(t); disasmTop = t; }
            disasmLastPc = pc;
        }
        if (ImGui::IsWindowHovered()) {
            float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.0f) disasmFollow = false;
            for (int i = 0; i < (int)std::fabs(wheel) * 3; i++)
                disasmTop = wheel > 0 ? disasmPrevious(disasmTop) : (debugger.disassembler.disassemble(read, disasmTop).next & 0xffff);
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float gutter = ImGui::GetTextLineHeight() + 6;
        int addr = disasmTop;
        for (int row = 0; row < rows; row++) {
            auto label = debugger.labelAt.find(addr);
            if (label != debugger.labelAt.end()) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gutter);
                ImGui::TextColored(kInfo, "%s:", label->second.c_str());
                if (++row >= rows) break;
            }
            DisasmResult d = debugger.disassembler.disassemble(read, addr);
            ImGui::PushID(addr);
            // Gutter: click to toggle a breakpoint.
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##bp", ImVec2(gutter, ImGui::GetTextLineHeight()))) debugger.toggleBreakpoint(addr);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle breakpoint at &%04X", addr);
            float r = ImGui::GetTextLineHeight() * 0.32f;
            ImVec2 centre(p.x + gutter * 0.45f, p.y + ImGui::GetTextLineHeight() * 0.5f);
            for (const auto& bp : debugger.breakpoints) {
                if ((bp.address & 0xffff) != addr) continue;
                if (bp.enabled) dl->AddCircleFilled(centre, r, IM_COL32(220, 50, 50, 255));
                else dl->AddCircle(centre, r, IM_COL32(220, 50, 50, 255));
                break;
            }
            if (addr == pc) {
                ImVec2 a0(p.x + 1, p.y + 2), a1(p.x + gutter - 2, centre.y), a2(p.x + 1, p.y + ImGui::GetTextLineHeight() - 2);
                dl->AddTriangleFilled(a0, a1, a2, ImGui::GetColorU32(kPcColour));
            }
            ImGui::SameLine(0, 0);
            std::string bytes;
            for (int b : d.bytes) { char t[4]; std::snprintf(t, sizeof(t), "%02X ", b & 0xff); bytes += t; }
            char line[200];
            std::snprintf(line, sizeof(line), "%04X  %-12s %s", addr, bytes.c_str(), withLabels(d.mnem, debugger.labelAt).c_str());
            if (addr == pc) ImGui::PushStyleColor(ImGuiCol_Text, kPcColour);
            ImGui::Selectable(line, false, ImGuiSelectableFlags_AllowDoubleClick);
            if (addr == pc) ImGui::PopStyleColor();
            // the profiler's share of the time, a bar at the right of the line
            if (profiler.totalCycles && !profiler.cycles.empty() && profiler.cycles[(size_t)addr]) {
                const double pct = 100.0 * (double)profiler.cycles[(size_t)addr] / (double)profiler.totalCycles;
                const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
                char t[16]; std::snprintf(t, sizeof t, "%.2f%%", pct);
                const float tw = ImGui::CalcTextSize(t).x, barW = ImGui::GetFontSize() * 3.0f;
                const float x1 = r1.x - 4, x0 = x1 - barW;
                dl->AddRectFilled(ImVec2(x0, r0.y + 3), ImVec2(x0 + barW * (float)std::min(1.0, pct / 20.0), r1.y - 3), IM_COL32(230, 120, 40, 140));
                dl->AddText(ImVec2(x0 - tw - 4, r0.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), t);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Profiler: run %u times, %.2f%% of the time recorded", profiler.count[(size_t)addr], pct);
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) debugger.toggleBreakpoint(addr);
            if (ImGui::BeginPopupContextItem("##ctx")) {
                ImGui::TextDisabled("&%04X", addr);
                if (ImGui::MenuItem("Toggle breakpoint")) debugger.toggleBreakpoint(addr);
                if (ImGui::MenuItem("Run to here")) debugger.runTo(addr);
                if (ImGui::MenuItem("Set PC here")) debugger.setPc(addr);
                if (ImGui::MenuItem("Show in memory")) showInMemory(addr);
                if (d.bytes.size() >= 3) {
                    int target = (d.bytes[d.bytes.size() - 2] & 0xff) | ((d.bytes.back() & 0xff) << 8);
                    char l[48]; std::snprintf(l, sizeof(l), "Follow &%04X", target);
                    if (ImGui::MenuItem(l)) showInDisassembly(target);
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
            addr = d.next & 0xffff;
        }
        ImGui::EndChild();
    }
}

// ============================================================== Memory
// The memory editor's address box: a label first ("BEEF" may be one), then &/#/$/0x hex, and
// plain digits are hex too ("4000" is &4000). -1 for anything else.
int GuiShell::memGotoAddress(const std::string& text) const {
    std::string t;
    for (char c : text) if (!std::isspace((unsigned char)c)) t += c;
    if (t.empty()) return -1;
    for (const auto& s : debugger.symbols) {
        if (s.first.size() != t.size()) continue;
        bool same = true;
        for (size_t i = 0; i < t.size() && same; i++) same = std::toupper((unsigned char)s.first[i]) == std::toupper((unsigned char)t[i]);
        if (same) return s.second & 0xffff;
    }
    const bool plainHex = t.size() <= 8 && std::all_of(t.begin(), t.end(), [](char c) { return std::isxdigit((unsigned char)c) != 0; });
    if (plainHex) return (int)(std::strtoul(t.c_str(), nullptr, 16) & 0x7fffffff);
    return debugger.parseAddress(t);
}

void GuiShell::memoryHexContent() {
    {
        GX4000* e = host.emu;
        GXMemory* m = e->memory;
        // THE PHYSICAL MEMORY (user 2026-12-05): every RAM bank, mapped or not, and every ROM.
        static const char* views[] = { "CPU view (64K as the Z80 sees it)", "Physical RAM (every bank)", "ASIC RAM (Plus)",
                                       "Lower ROM", "Upper ROM", "Cartridge page" };
        ImGui::SetNextItemWidth(std::min(230.0f, ImGui::GetContentRegionAvail().x));
        if (ImGui::Combo("##view", &memView, views, IM_ARRAYSIZE(views))) { memSelected = -1; memEditing = -1; memTop = 0; memScrollTo = true; }
        // which ROM: the loaded ones only
        if (memView == 4 || memView == 5) {
            const std::vector<Bytes>& list = memView == 4 ? m->upperRoms : m->cartridge;
            char now[32];
            std::snprintf(now, sizeof now, memView == 4 ? "ROM %d" : "page %d", memView == 4 ? memRomSlot : memCartPage);
            after().field(110, "##romslot");
            if (ImGui::BeginCombo("##romslot", now)) {
                for (int i = 0; i < (int)list.size(); i++) {
                    if (list[(size_t)i].empty()) continue;
                    char name[48];
                    std::snprintf(name, sizeof name, memView == 4 ? "ROM %d  (&%02X)" : "page %d  (&%02X)", i, i);
                    if (ImGui::Selectable(name, (memView == 4 ? memRomSlot : memCartPage) == i)) {
                        (memView == 4 ? memRomSlot : memCartPage) = i;
                        memSelected = -1; memEditing = -1; memTop = 0; memScrollTo = true;
                    }
                }
                ImGui::EndCombo();
            }
        }
        // the RAM's banks: each 16K, with the &7Fxx value that maps it at &4000 (C4-C7 and their
        // pages; a 4 MB board's segment in the port's high byte, &7F down to &78) and where the
        // Z80 sees it now
        auto bankName = [&](int offset) {
            char b[96];
            const int bank16 = offset / 0x4000;
            std::string where;
            for (int slot = 0; slot < 8; slot += 2)
                if (m->readMap[slot] == (uint32_t)(bank16 * 0x4000)) { char w[24]; std::snprintf(w, sizeof w, ", at &%04X now", slot * 0x2000); where += w; }
            if (offset < 0x10000) {
                std::snprintf(b, sizeof b, "base 64K, block %d (&%04X with C0)%s", bank16, bank16 * 0x4000, where.c_str());
            } else {
                const int page = (offset - 0x10000) / 0x10000, quarter = (offset / 0x4000) & 3;
                const int seg = m->segmentedExpansion() ? page / 8 : 0, p = m->segmentedExpansion() ? page % 8 : page;
                std::snprintf(b, sizeof b, "bank &%02X%02X (page %d%s, block %d)%s", 0x7f - seg, 0xc4 | (p & 7) << 3 | quarter, p,
                              m->segmentedExpansion() ? (", segment " + std::to_string(seg)).c_str() : "", quarter, where.c_str());
            }
            return std::string(b);
        };
        if (memView == 1) {
            after().field(330, "##bank");
            if (ImGui::BeginCombo("##bank", bankName(std::max(0, memTop) & ~0x3fff).c_str(), ImGuiComboFlags_HeightLarge)) {
                for (int o = 0; o + 0x4000 <= (int)m->ram.size(); o += 0x4000)
                    if (ImGui::Selectable(bankName(o).c_str(), (memTop & ~0x3fff) == o)) { memTop = o; memSelected = o; memScrollTo = true; }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Every 16K of RAM, mapped or not: the &7Fxx value (C4-C7) that puts it at &4000");
        }
        // The address box: in hex, as the rest of the editor. A label, &/#/$/0x hex, or plain
        // digits, which are hex here too ("4000" is &4000). It shows the selected byte's address.
        after().field(120, "##goto");
        const bool typing = ImGui::GetActiveID() == ImGui::GetID("##goto");
        if (!typing && memSelected >= 0 && memSelected != memGotoShown) {
            std::snprintf(memGoto, sizeof memGoto, "&%04X", memSelected);
            memGotoShown = memSelected;
        }
        if (ImGui::InputTextWithHint("##goto", "address / label", memGoto, sizeof(memGoto), ImGuiInputTextFlags_EnterReturnsTrue)) {
            const int a = memGotoAddress(memGoto);
            if (a >= 0) { memSelected = a; memTop = a & ~15; memScrollTo = true; memFollow = false; memGotoShown = -1; }
        }
        if (after().checkbox("Follow PC", &memFollow) && memFollow) memView = 0;
        if (memFollow) {
            int pc = e->cpu->pc & 0xffff;
            if (pc != memSelected) { memSelected = pc; memTop = pc & ~15; memScrollTo = true; }
        }

        const Bytes* rom = nullptr;      // the ROM shown (views 3-5)
        if (memView == 3) rom = &m->lowerRom;
        else if (memView == 4 && memRomSlot >= 0 && memRomSlot < (int)m->upperRoms.size()) rom = &m->upperRoms[(size_t)memRomSlot];
        else if (memView == 5 && memCartPage >= 0 && memCartPage < (int)m->cartridge.size()) rom = &m->cartridge[(size_t)memCartPage];
        const int size = memView == 0 ? 0x10000 : memView == 1 ? (int)m->ram.size() : memView == 2 ? (int)m->asicRam.size()
                                                                                                    : rom ? (int)rom->size() : 0;
        const bool readOnly = memView >= 3;          // a ROM: read only
        auto readAt = [&](int a) -> int {
            if (a < 0 || a >= size) return 0;
            if (memView == 0) return m->readMapped(a);
            if (memView == 1) return m->ram[(size_t)a];
            if (memView == 2) return m->asicRam[(size_t)a];
            return (*rom)[(size_t)a];
        };
        auto writeAt = [&](int a, int v) {
            if (a < 0 || a >= size || readOnly) return;
            host.timelineEdited();
            if (memView == 0) m->write(a, v);
            else if (memView == 1) m->ram[(size_t)a] = (uint8_t)v;
            else m->asicRam[(size_t)a] = (uint8_t)v;
        };
        int digits = 4;                              // the address's hex digits
        while (digits < 8 && (size - 1) >> (digits * 4)) digits++;

        if (size == 0) ImGui::TextDisabled("Nothing loaded there.");
        else if (memSelected >= 0 && memSelected < size) {
            int v = readAt(memSelected), w = v | (readAt(memSelected + 1) << 8);
            auto lbl = memView == 0 ? debugger.labelAt.find(memSelected) : debugger.labelAt.end();
            ImGui::Text("&%0*X = &%02X  %3d  '%c'   word &%04X %s", digits, memSelected, v, v, (v >= 32 && v < 127) ? v : '.', w,
                        lbl != debugger.labelAt.end() ? lbl->second.c_str() : "");
            if (memView == 1) { ImGui::SameLine(); ImGui::TextDisabled("  %s, +&%04X", bankName(memSelected & ~0x3fff).c_str(), memSelected & 0x3fff); }
        } else {
            ImGui::TextDisabled(readOnly ? "Click a byte to select it (a ROM: read only)."
                                         : "Click a byte to select it; double-click to edit it in hex, or click its character and type text.");
        }
        // ASCII editing: a character clicked in the text column, then typed (Esc stops)
        if (memAsciiEditing && !readOnly && memSelected >= 0 && memSelected < size) {
            ImGuiIO& io = ImGui::GetIO();
            for (int i = 0; i < io.InputQueueCharacters.Size; i++) {
                const ImWchar c = io.InputQueueCharacters[i];
                if (c < 32 || c > 126 || memSelected >= size) continue;
                writeAt(memSelected, (int)c);
                memSelected += 1;
                memTop = memSelected;
            }
            io.InputQueueCharacters.resize(0);
            if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Enter)) memAsciiEditing = false;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && memSelected > 0) memSelected -= 1;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && memSelected + 1 < size) memSelected += 1;
            if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && memSelected > 0) memSelected -= 1;
        } else if (readOnly) memAsciiEditing = false;

        ImGui::BeginChild("##mem", ImVec2(0, 0), ImGuiChildFlags_Borders);
        const float rowH = ImGui::GetTextLineHeightWithSpacing();
        const float cellW = ImGui::CalcTextSize("00").x;
        // 16 bytes a row when the pane has room, else 8, else 4: the rows fit, not clip.
        auto rowWidth = [&](int n) {
            return ImGui::CalcTextSize("0").x * (float)digits + n * (cellW + 6.0f) + (n == 16 ? 6.0f : 0.0f) +
                   12.0f + ImGui::CalcTextSize("0").x * (float)n;
        };
        const float room = ImGui::GetContentRegionAvail().x;
        const int perRow = rowWidth(16) <= room ? 16 : rowWidth(8) <= room ? 8 : 4;
        if (memScrollTo) { ImGui::SetScrollY((float)(memTop / perRow) * rowH); memScrollTo = false; }
        const int pc = e->cpu->pc & 0xffff, sp = e->cpu->sp & 0xffff;
        ImGuiListClipper clip;
        clip.Begin((size + perRow - 1) / perRow, rowH);
        while (clip.Step()) {
            for (int row = clip.DisplayStart; row < clip.DisplayEnd; row++) {
                int base = row * perRow;
                ImGui::TextDisabled("%0*X", digits, base);
                for (int i = 0; i < perRow; i++) {
                    int a = base + i;
                    ImGui::SameLine(0, i == 8 ? 12.0f : 6.0f);
                    ImGui::PushID(a);
                    if (memEditing == a) {
                        ImGui::SetNextItemWidth(cellW + 6);
                        ImGui::SetKeyboardFocusHere();
                        if (ImGui::InputText("##e", memEdit, 3, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue |
                                                                     ImGuiInputTextFlags_AutoSelectAll)) {
                            if (memEdit[0]) writeAt(a, (int)std::strtol(memEdit, nullptr, 16) & 0xff);
                            memEditing = a + 1 < size ? a + 1 : -1;
                            memSelected = a + 1;
                            std::snprintf(memEdit, sizeof(memEdit), "%02X", readAt(a + 1));
                        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                            memEditing = -1;
                        }
                    } else {
                        int v = readAt(a);
                        char t[4]; std::snprintf(t, sizeof(t), "%02X", v);
                        bool mark = memView == 0 && (a == pc || a == sp);
                        if (mark) ImGui::PushStyleColor(ImGuiCol_Text, a == pc ? kPcColour : kInfo);
                        else if (v == 0) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        if (ImGui::Selectable(t, memSelected == a, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(cellW, 0))) {
                            memSelected = a;
                            if (ImGui::IsMouseDoubleClicked(0)) { memEditing = a; std::snprintf(memEdit, sizeof(memEdit), "%02X", v); }
                        }
                        if (mark || v == 0) ImGui::PopStyleColor();
                        if (memView == 0 && ImGui::BeginPopupContextItem("##ctx")) {
                            ImGui::TextDisabled("&%04X", a);
                            if (ImGui::MenuItem("Show in disassembly")) showInDisassembly(a);
                            if (ImGui::MenuItem("Watch writes here")) { GuiWatchpoint w; w.start = w.end = a; w.onWrite = true; debugger.watchpoints.push_back(w); }
                            if (ImGui::MenuItem("Watch reads here")) { GuiWatchpoint w; w.start = w.end = a; w.onRead = true; w.onWrite = false; debugger.watchpoints.push_back(w); }
                            ImGui::EndPopup();
                        }
                    }
                    ImGui::PopID();
                }
                // the text column: each character a cell; a click starts typing there
                const float charW = ImGui::CalcTextSize("0").x;
                for (int i = 0; i < perRow && base + i < size; i++) {
                    const int a = base + i, v = readAt(a);
                    char t[2] = { (v >= 32 && v < 127) ? (char)v : '.', 0 };
                    ImGui::SameLine(0, i == 0 ? 12.0f : 0.0f);
                    ImGui::PushID(0x1000000 + a);
                    const bool here = memSelected == a;
                    if (!here) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    if (ImGui::Selectable(t, here, 0, ImVec2(charW, 0))) { memSelected = a; memEditing = -1; memAsciiEditing = !readOnly; }
                    if (!here) ImGui::PopStyleColor();
                    if (here && memAsciiEditing) {
                        const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
                        ImGui::GetWindowDrawList()->AddLine(ImVec2(p0.x, p1.y), p1, ImGui::GetColorU32(kWarn), 2.0f);
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
    }
}

// ============================================================== Breakpoints
void GuiShell::breakpointsContent() {
    {
        WrapText wrapText;                     // a child window: its text wraps here
        sectionHeading("BREAKPOINTS");
        FlowRow bp;
        bp.field(110, "##bpaddr");
        bool add = ImGui::InputTextWithHint("##bpaddr", "address/label", bpAddress, sizeof(bpAddress), ImGuiInputTextFlags_EnterReturnsTrue);
        // the condition takes what the line has left, but never less than 140 (then it wraps)
        {
            const float addW = ImGui::CalcTextSize("Add").x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
            ImGui::SameLine();
            const float left = ImGui::GetContentRegionAvail().x - addW;
            if (left < 140.0f) ImGui::NewLine();
            ImGui::SetNextItemWidth(std::max(140.0f, ImGui::GetContentRegionAvail().x - addW));
        }
        add |= ImGui::InputTextWithHint("##bpcond", "condition (optional)", bpCondition, sizeof(bpCondition), ImGuiInputTextFlags_EnterReturnsTrue);
        bp.first = false;
        add |= bp.button("Add##bp");
        if (add) {
            int a = debugger.parseAddress(bpAddress);
            if (a >= 0) { debugger.addBreakpoint(a, bpCondition); bpAddress[0] = 0; bpCondition[0] = 0; }
        }
        if (ImGui::BeginTable("##bps", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("On");
            ImGui::TableSetupColumn("Address");
            ImGui::TableSetupColumn("Label");
            ImGui::TableSetupColumn("Condition", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Hits");
            ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            int remove = -1;
            for (size_t i = 0; i < debugger.breakpoints.size(); i++) {
                GuiBreakpoint& bp = debugger.breakpoints[i];
                ImGui::PushID((int)i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Checkbox("##on", &bp.enabled)) debugger.breakpointsChanged();
                ImGui::TableNextColumn();
                char a[16]; std::snprintf(a, sizeof(a), "&%04X", bp.address & 0xffff);
                if (ImGui::Selectable(a)) showInDisassembly(bp.address);
                ImGui::TableNextColumn();
                auto lbl = debugger.labelAt.find(bp.address & 0xffff);
                ImGui::TextUnformatted(lbl != debugger.labelAt.end() ? lbl->second.c_str() : (bp.fromAssembler ? "(BRK)" : ""));
                ImGui::TableNextColumn();
                char cond[128]; std::snprintf(cond, sizeof(cond), "%s", bp.condition.c_str());
                ImGui::SetNextItemWidth(-1);
                if (!bp.error.empty()) ImGui::PushStyleColor(ImGuiCol_Text, kBad);
                ImGui::InputTextWithHint("##cond", "always", cond, sizeof(cond));
                if (!bp.error.empty()) ImGui::PopStyleColor();
                if (ImGui::IsItemDeactivatedAfterEdit()) debugger.setCondition(bp, cond);
                if (!bp.error.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bp.error.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%d", bp.hits);
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("x")) remove = (int)i;
                ImGui::PopID();
            }
            ImGui::EndTable();
            if (remove >= 0) debugger.removeBreakpoint((size_t)remove);
        }
        if (debugger.breakpoints.empty()) ImGui::TextDisabled("Click the gutter in the disassembly, or add one above.");
        if (ImGui::TreeNode("Condition syntax")) {
            ImGui::TextWrapped("Registers A F B C D E H L AF BC DE HL IX IY SP PC I R IM, AF2..HL2 (the shadow set), "
                               "flags SF ZF HF PF NF CF, HITS, BANK, ROM, MMR. Memory: [addr], MEM(addr), WORD(addr), BIT(v,n). "
                               "Numbers &FF, $FF or decimal. Operators == != < > <= >= && || ! + - * / & | ^ << >>.");
            ImGui::TextDisabled("e.g.   A==&3F && HITS>2     [&BE80]!=0     WORD(SP)==&0038");
            ImGui::TreePop();
        }

        sectionHeading("WATCHPOINTS (memory)");
        FlowRow wp;
        wp.field(100, "##wps");
        ImGui::InputTextWithHint("##wps", "from", wpStart, sizeof(wpStart));
        wp.field(100, "##wpe");
        ImGui::InputTextWithHint("##wpe", "to (optional)", wpEnd, sizeof(wpEnd));
        after().checkbox("read", &wpRead);
        after().checkbox("write", &wpWrite);
        if (after().button("Add##wp")) {
            int s = debugger.parseAddress(wpStart), t = wpEnd[0] ? debugger.parseAddress(wpEnd) : s;
            if (s >= 0 && t >= 0 && (wpRead || wpWrite)) {
                GuiWatchpoint w; w.start = std::min(s, t); w.end = std::max(s, t); w.onRead = wpRead; w.onWrite = wpWrite;
                debugger.watchpoints.push_back(w);
                wpStart[0] = wpEnd[0] = 0;
            }
        }
        if (ImGui::BeginTable("##wpt", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("On");
            ImGui::TableSetupColumn("Range", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("R");
            ImGui::TableSetupColumn("W");
            ImGui::TableSetupColumn("Hits");
            ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            int remove = -1;
            for (size_t i = 0; i < debugger.watchpoints.size(); i++) {
                GuiWatchpoint& w = debugger.watchpoints[i];
                ImGui::PushID(1000 + (int)i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Checkbox("##on", &w.enabled);
                ImGui::TableNextColumn();
                char r[32];
                if (w.start == w.end) std::snprintf(r, sizeof(r), "&%04X", w.start); else std::snprintf(r, sizeof(r), "&%04X-&%04X", w.start, w.end);
                if (ImGui::Selectable(r)) showInMemory(w.start);
                ImGui::TableNextColumn(); ImGui::Checkbox("##r", &w.onRead);
                ImGui::TableNextColumn(); ImGui::Checkbox("##w", &w.onWrite);
                ImGui::TableNextColumn(); ImGui::Text("%d", w.hits);
                ImGui::TableNextColumn(); if (ImGui::SmallButton("x")) remove = (int)i;
                ImGui::PopID();
            }
            ImGui::EndTable();
            if (remove >= 0) debugger.watchpoints.erase(debugger.watchpoints.begin() + remove);
        }
        ImGui::TextDisabled("A watchpoint stops the machine after the instruction that made the access.");
    }
}

// ============================================================== Video
static const char* CRTC_REGISTER_NAMES[18] = {
    "Horizontal total", "Horizontal displayed", "HSYNC position", "Sync widths (V|H)",
    "Vertical total", "Vertical total adjust", "Vertical displayed", "VSYNC position",
    "Interlace & skew", "Max raster address", "Cursor start", "Cursor end",
    "Start address H", "Start address L", "Cursor H", "Cursor L", "Light pen H", "Light pen L" };

void GuiShell::chipTabsVideo() {
    {
        GX4000* e = host.emu;
        {
            CRTC6845* cr = e->crtc;
            if (cr && ImGui::BeginTabItem("CRTC")) {
                ImGui::BeginChild("##crtc");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                ImGui::Text("Type %d   %s", cr->type, e->plusHardware ? "(inside the ASIC)" : "");
                sectionHeading("COUNTERS");
                if (beginFacts("##crtccount", 150)) {
                    fact("C0  character", "%3d  of R0=%d", cr->horizontal, cr->registers[0]);
                    fact("C3l HSYNC width", "%3d  of %d", cr->hsyncCounter, cr->registers[3] & 15);
                    fact("C4  row", "%3d  of R4=%d", cr->vertical, cr->registers[4]);
                    fact("C9  raster", "%3d  of R9=%d", cr->raster, cr->registers[9]);
                    fact("C3h VSYNC line", "%3d  of %d", cr->vsyncCounter, (cr->registers[3] >> 4) ? (cr->registers[3] >> 4) : 16);
                    fact("C5  adjust", "%3d  of R5=%d%s", cr->verticalAdjust, cr->registers[5], cr->verticalAdjustState ? "  (in adjust)" : "");
                    fact("MA", "&%04X   row start &%04X", cr->memoryAddress(), cr->memoryAddressBase());
                    fact("R12/R13 start", "&%04X", cr->screenAddress());
                    fact("cursor", "&%04X", cr->cursorAddress());
                    fact("frame / field", "%d  field %d", cr->frame, cr->interlaceField);
                    endFacts();
                }
                sectionHeading("STATE");
                ledGrid({ { cr->hDisplay, "HDISP" }, { cr->vDisplay, "VDISP" } }, 110.0f);
                ledGrid({ { cr->lastFrameLine, "last line" }, { cr->vsyncGhost, "ghost VSYNC" } }, 110.0f);
                ledGrid({ { cr->verticalAdjustState, "adjust" }, { cr->r9Match, "C9=R9" } }, 110.0f);
                sectionHeading("OUTPUT PINS");
                ledGrid({ { cr->displayOutputEnabled(), "DISPEN" }, { cr->cursorOutput(), "CURSOR" } }, 110.0f);
                ledGrid({ { cr->hsync, "HSYNC" }, { cr->vsync, "VSYNC" } }, 110.0f);
                ImGui::TextUnformatted("MA"); ImGui::SameLine(40);
                ImGui::BeginGroup(); ledRow(cr->memoryAddress(), 14); ImGui::EndGroup();
                ImGui::TextUnformatted("RA"); ImGui::SameLine(40);
                ImGui::BeginGroup(); ledRow(cr->raster, 5); ImGui::EndGroup();
                sectionHeading("REGISTERS");
                if (ImGui::BeginTable("##crtcregs", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("R");
                    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Hex");
                    ImGui::TableSetupColumn("Dec");
                    ImGui::TableHeadersRow();
                    for (int r = 0; r < 18; r++) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        if (r == cr->selected) ImGui::TextColored(kAccent, "R%d", r); else ImGui::Text("R%d", r);
                        ImGui::TableNextColumn(); ImGui::TextDisabled("%s", CRTC_REGISTER_NAMES[r]);
                        ImGui::TableNextColumn(); ImGui::Text("&%02X", cr->registers[r]);
                        ImGui::TableNextColumn(); ImGui::Text("%3d", cr->registers[r]);
                    }
                    ImGui::EndTable();
                }
                ImGui::TextDisabled("The selected register is highlighted.");
                ImGui::TextDisabled("CRTC behaviour sourced from the \"Amstrad CPC CRTC Compendium\" by Longshot (CC BY-NC-ND)");
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            GateArray* ga = e->gateArray;
            if (ga && ImGui::BeginTabItem("Gate Array")) {
                ImGui::BeginChild("##ga");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                ImGui::Text("%s", ga->model ? ga->model->name() : "Gate Array");
                if (beginFacts("##gafacts", 150)) {
                    if (ga->newMode != ga->mode) fact("mode", "%d  (%d from the next HSYNC)", ga->mode, ga->newMode);
                    else fact("mode", "%d", ga->mode);
                    fact("R52 (interrupt)", "%2d%s", ga->interruptCounter, ga->interruptRaiseIn ? "  (raising)" : "");
                    fact("selected pen", ga->paletteIndex == 16 ? "BORDER" : "%d", ga->paletteIndex);
                    fact("RMR (ROM config)", "&%02X", ga->romConfig & 0xff);
                    static const int bankTable[8][4] = { {0,1,2,3},{0,1,2,7},{4,5,6,7},{0,3,2,7},{0,4,2,3},{0,5,2,3},{0,6,2,3},{0,7,2,3} };
                    const int* bk = bankTable[e->memory->ramConfig & 7];
                    fact("RAM config", "&%02X  banks %d %d %d %d", e->memory->ramConfig & 0xff, bk[0], bk[1], bk[2], bk[3]);
                    fact("lower ROM", "%s", e->memory->lowerEnabled ? "enabled" : "disabled");
                    fact("upper ROM", "%s  (#%d)", e->memory->upperEnabled ? "enabled" : "disabled", e->memory->upperRom);
                    fact("VSYNC to monitor", "%s  V26 %d", ga->sigGaVsync ? "on" : "off", ga->v26);
                    fact("HSYNC to monitor", "%s", ga->sigGaHsync ? "on" : "off");
                    endFacts();
                }
                sectionHeading("INKS (hardware colour number)");
                if (host.video) {
                    FlowRow inkRow;                 // as many inks to a row as the pane has room for
                    const float inkW = std::max(26.0f, ImGui::CalcTextSize("B :00").x);
                    for (int i = 0; i < 17; i++) {
                        ImGui::PushID(i);
                        inkRow.place(inkW);
                        ImGui::BeginGroup();
                        ImGui::ColorButton("##ink", rgbToVec(host.video->penColor(i)), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(26, 20));
                        if (i < 16) ImGui::Text("%2d:%02d", i, ga->gaPalette[i] & 0x1f); else ImGui::Text("B :%02d", ga->gaPalette[16] & 0x1f);
                        ImGui::EndGroup();
                        if (ImGui::IsItemHovered()) {
                            if (i < 16) ImGui::SetTooltip("pen %d, hardware colour %d", i, ga->gaPalette[i] & 0x1f);
                            else ImGui::SetTooltip("border, hardware colour %d", ga->gaPalette[16] & 0x1f);
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            CtmMonitor* mon = e->monitorRenderer;
            if (mon && ImGui::BeginTabItem("Monitor")) {
                ImGui::BeginChild("##mon");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                ImGui::Text("%s", mon->model ? mon->model->name : "CTM 640/644 (reference calibration)");
                sectionHeading("HORIZONTAL (flywheel)");
                if (beginFacts("##monh", 170)) {
                    fact("oscillator period", "%d Pixel-M2 (%.2f usec)", mon->hsyncLimit, mon->hsyncLimit / 16.0);
                    fact("measured sync period", "%d  (%.2f usec)", mon->measuredPeriod, mon->measuredPeriod / 16.0);
                    fact("line offset", "%d", mon->lineOffset);
                    fact("sync pulse width", "%d characters", mon->lastPulseWidth);
                    endFacts();
                }
                sectionHeading("VERTICAL");
                if (beginFacts("##monv", 170)) {
                    fact("locked field", "%d lines", mon->lockedLines);
                    fact("last field", "%d half lines", mon->lastVsyncPeriod);
                    fact("vertical limit", "%d half lines", mon->vsyncLimit);
                    fact("half-line offset", "%d", mon->verticalHalfLine);
                    fact("vertical sync seen", "%s", mon->vsyncSeparated ? "yes" : "no");
                    endFacts();
                }
                sectionHeading("PICTURE");
                ImGui::Text("beam  character %d  line %d", e->classicMonitorCharacter, e->classicMonitorLine);
                ImGui::Text("refresh %.2f Hz", host.cpcRefreshHz);
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            PlusAsic* asic = e->asic;
            if (asic && e->plusHardware && ImGui::BeginTabItem("Plus ASIC")) {
                ImGui::BeginChild("##asic");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                if (beginFacts("##asicf", 160)) {
                    fact("state", "%s", asic->locked ? "locked" : "UNLOCKED");
                    fact("ASIC page", "%s", e->memory->asicRamEnabled ? "mapped at &4000" : "not mapped");
                    fact("raster interrupt", "line %d", asic->rasterInterruptLine);
                    fact("split screen", "line %d -> &%04X", asic->rasterSplitLine, asic->splitAddress);
                    fact("soft scroll", "&%02X  (h %d, v %d)", asic->softScrollControl, asic->horizontalScroll, asic->verticalScroll);
                    fact("interrupt vector", "&%02X", asic->interruptVector);
                    endFacts();
                }
                sectionHeading("DMA (sound list channels)");
                if (ImGui::BeginTable("##dma", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                    for (const char* h : { "Ch", "Active", "Pointer", "Loop", "Pause", "Prescale" }) ImGui::TableSetupColumn(h);
                    ImGui::TableHeadersRow();
                    for (int ch = 0; ch < 3; ch++) {
                        const DmaChannel& d = asic->dma[ch];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::Text("%d", ch);
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(d.active ? "yes" : "no");
                        ImGui::TableNextColumn(); ImGui::Text("&%04X", d.pointer & 0xffff);
                        ImGui::TableNextColumn(); ImGui::Text("%d", d.loopCount);
                        ImGui::TableNextColumn(); ImGui::Text("%d", d.pause);
                        ImGui::TableNextColumn(); ImGui::Text("%d", d.prescale);
                    }
                    ImGui::EndTable();
                }
                sectionHeading("PALETTE (inks 0-15, border, sprite pens 1-15)");
                FlowRow palRow;                     // as many to a row as the pane has room for
                for (int i = 0; i < 32; i++) {
                    ImGui::PushID(100 + i);
                    palRow.place(18.0f);
                    ImGui::ColorButton("##p", rgbToVec(asic->colorValue(asic->palette[i])), ImGuiColorEditFlags_NoDragDrop, ImVec2(18, 18));
                    ImGui::PopID();
                }
                sectionHeading("SPRITES");
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float px = 3.0f;
                FlowRow spriteRow;                  // as many to a row as the pane has room for
                for (int s = 0; s < 16; s++) {
                    XY pos = spriteCoordinates(e->memory->asicRam, 0x2000 + s * 8);
                    int mag = asic->spriteMagnification[s];
                    spriteRow.place(std::max(16 * px, ImGui::CalcTextSize("15 off").x));
                    ImGui::BeginGroup();
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    dl->AddRectFilled(p, ImVec2(p.x + 16 * px, p.y + 16 * px), IM_COL32(20, 20, 24, 255));
                    for (int y = 0; y < 16; y++)
                        for (int x = 0; x < 16; x++) {
                            int pen = asic->sprites[s][y * 16 + x] & 15;
                            if (!pen) continue;
                            ImVec4 c = rgbToVec(asic->colorValue(asic->palette[16 + pen]));
                            dl->AddRectFilled(ImVec2(p.x + x * px, p.y + y * px), ImVec2(p.x + (x + 1) * px, p.y + (y + 1) * px), ImGui::GetColorU32(c));
                        }
                    ImGui::Dummy(ImVec2(16 * px, 16 * px));
                    ImGui::TextDisabled("%2d %s", s, (mag >> 2 & 3) && (mag & 3) ? "on" : "off");
                    ImGui::EndGroup();
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("sprite %d at %d,%d  magnification x%d y%d", s, pos.x, pos.y, mag >> 2 & 3, mag & 3);
                }
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
        }
    }
}

// ============================================================== Audio & I/O
static const char* AY_REGISTER_NAMES[16] = {
    "Tone A fine", "Tone A coarse", "Tone B fine", "Tone B coarse", "Tone C fine", "Tone C coarse",
    "Noise period", "Mixer (0 = on)", "Volume A", "Volume B", "Volume C",
    "Envelope fine", "Envelope coarse", "Envelope shape", "Port A (keyboard)", "Port B" };

// The CPC keyboard matrix, row by row, bit 0 first (Amstrad's own table).
static const char* KEY_NAMES[10][8] = {
    { "Up", "Right", "Down", "f9", "f6", "f3", "Enter", "f." },
    { "Left", "Copy", "f7", "f8", "f5", "f1", "f2", "f0" },
    { "Clr", "[", "Return", "]", "f4", "Shift", "\\", "Ctrl" },
    { "^", "-", "@", "P", ";", ":", "/", "." },
    { "0", "9", "O", "I", "L", "K", "M", "," },
    { "8", "7", "U", "Y", "H", "J", "N", "Space" },
    { "6", "5", "R", "T", "G", "F", "B", "V" },
    { "4", "3", "E", "W", "S", "D", "C", "X" },
    { "1", "2", "Esc", "Q", "Tab", "A", "Caps", "Z" },
    { "J Up", "J Down", "J Left", "J Right", "Fire 2", "Fire 1", "(9.6)", "Del" } };

static const char* fdcCommandName(int command) {
    switch (command & 0x1f) {
        case 0x02: return "READ TRACK";
        case 0x03: return "SPECIFY";
        case 0x04: return "SENSE DRIVE STATUS";
        case 0x05: return "WRITE DATA";
        case 0x06: return "READ DATA";
        case 0x07: return "RECALIBRATE";
        case 0x08: return "SENSE INTERRUPT STATUS";
        case 0x09: return "WRITE DELETED DATA";
        case 0x0a: return "READ ID";
        case 0x0c: return "READ DELETED DATA";
        case 0x0d: return "FORMAT TRACK";
        case 0x0f: return "SEEK";
        case 0x11: return "SCAN EQUAL";
        case 0x19: return "SCAN LOW OR EQUAL";
        case 0x1d: return "SCAN HIGH OR EQUAL";
        default:   return "INVALID";
    }
}

// The disc controller, and the drives on its cable.
void GuiShell::discTab() {
    GX4000* e = host.emu;
    if (!e->hasFdc || !e->fdc) { ImGui::TextDisabled("This machine has no disc controller."); return; }
    UPD765A* fd = e->fdc;
    ImGui::TextDisabled("uPD765A disc controller");
    auto cell = [](const char* fmt, auto... v) { ImGui::TableNextColumn(); ImGui::PushTextWrapPos(-1.0f); ImGui::Text(fmt, v...); ImGui::PopTextWrapPos(); };
    auto header = [](std::initializer_list<const char*> names) { for (const char* n : names) ImGui::TableSetupColumn(n); ImGui::TableHeadersRow(); };
    const ImGuiTableFlags grid = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
    // as high as its rows, and a scroll bar of its own for a narrow window
    auto size = [](int rows) { return ImVec2(0.0f, (float)(rows + 1) * (ImGui::GetTextLineHeight() + 2.0f * ImGui::GetStyle().CellPadding.y) + ImGui::GetStyle().ScrollbarSize + 4.0f); };
    static const char* phases[] = { "idle", "command", "execution (read)", "execution (write)", "result", "execution" };
    if (beginFacts("##fdcf", 150)) {
        fact("phase", "%s", fd->stalled ? "waits for an index hole that does not come" : fd->phase >= 0 && fd->phase < 6 ? phases[fd->phase] : "?");
        fact("command", "&%02X  %s", fd->command & 0xff, fdcCommandName(fd->command));
        std::string ps;
        for (int p : fd->params) { char t[4]; std::snprintf(t, sizeof(t), "%02X ", p & 0xff); ps += t; }
        fact("parameters", "%s", ps.empty() ? "-" : ps.c_str());
        fact("transfer", "%d / %d bytes", fd->transferIndex, (int)fd->transfer.size());
        fact("C H R N, EOT", "%02X %02X %02X %02X, %02X", fd->regC, fd->regH, fd->regR, fd->regN, fd->regEot);
        fact("step time (SRT)", "&%X: %.1f ms", fd->srt, (16 - fd->srt) * UPD765A::TICK_US / 1000.0);
        fact("head load (HLT)", "&%02X: %.0f ms", fd->hlt, (fd->hlt ? fd->hlt * 2 : 256) * UPD765A::TICK_US / 1000.0);
        fact("head unload (HUT)", "&%X: %.0f ms", fd->hut, fd->hut * 16 * UPD765A::TICK_US / 1000.0);
        fact("head", "%s", !fd->headLoaded ? "not loaded" : fd->unloadCount ? "loaded, unloads soon" : "loaded");
        fact("motor", "%s", fd->motor ? "on" : "off");
        endFacts();
    }
    const int msr = fd->status();
    sectionHeading("MAIN STATUS");
    ledGrid({ { msr & 0x80, "RQM" }, { msr & 0x40, "DIO" }, { msr & 0x20, "EXM" }, { msr & 0x10, "CB" },
              { msr & 8, "D3 moves" }, { msr & 4, "D2 moves" }, { msr & 2, "D1 moves" }, { msr & 1, "D0 moves" } }, 130.0f);

    sectionHeading("UNITS");
    if (ImGui::BeginTable("##fdcunits", 7, grid, size(4))) {
        header({ "unit", "drive", "movement", "PCN", "target", "Ready seen", "interrupt" });
        for (int u = 0; u < 4; u++) {
            const UPD765A::Unit& n = fd->units[(size_t)u];
            const int target[4] = { fd->regC, fd->regH, fd->regN, fd->regEot };
            ImGui::TableNextRow();
            cell("%d", u);
            cell("%d", fd->driveOf(u) + 1);
            cell("%s", !n.busy ? "-" : n.pending ? "ended, not sensed" : n.recal ? "recalibrate" : "seek");
            cell("%d", n.pcn);
            if (!n.busy) cell("%s", "-");
            else if (n.recal) cell("%d steps", target[u]);
            else cell("%d", target[u]);
            cell("%s", n.readySeen ? "yes" : "no");
            cell("%s", n.pending ? "pending" : "-");
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("US1 is not connected: units 2 and 3 are the drives of 0 and 1. The target of a unit is one of C, H, N, EOT.");

    sectionHeading("DRIVES");
    if (fd->readyForced()) ImGui::TextColored(kAccent, "The 3.5\" PC drive holds Ready on for both drives.");
    for (int d = 0; d < 2; d++) {
        ImGui::PushID(d);
        const std::shared_ptr<Disk>& disk = fd->drives[(size_t)d];
        const DriveType& type = fd->type(d);
        ImGui::TextColored(kAccent, "Drive %d, the computer's %c", d + 1, 'A' + (d ^ (fd->swapDrives ? 1 : 0)));
        if (beginFacts("##drivef", 150)) {
            fact("type", "%s", type.label);
            fact("disc", "%s%s", host.diskName[d].empty() ? disk ? "(no name)" : "(empty)" : host.diskName[d].c_str(), disk && disk->writeProtected ? ", write protected" : "");
            if (disk) fact("image", "%d tracks, %d side%s%s", disk->tracks, disk->sides, disk->sides == 1 ? "" : "s", disk->modified ? ", modified" : "");
            fact("head on track", "%d of 0 to %d", fd->tracks[(size_t)d], fd->lastTrack(d));
            fact("side", "%s", type.heads < 2 ? fd->driveSide[(size_t)d] == 1 ? "B up (one head)" : "A up (one head)"
                                              : fd->driveSide[(size_t)d] < 0 ? "the computer selects it" : fd->driveSide[(size_t)d] ? "B, by the switch" : "A, by the switch");
            const bool turns = fd->turning(d);
            fact("disc turns", "%s", !turns ? "no" : fd->now >= fd->speedAt(d) ? "at full speed" : "not yet at full speed");
            if (turns) fact("angle", "%.0f degrees from the index", (double)(fd->now % UPD765A::REVOLUTION_US) * 360.0 / UPD765A::REVOLUTION_US);
            fact("its own Ready", "%s", fd->driveReady(d) ? "on" : "off");
            fact("last step", "%s", fd->lastStepAt[(size_t)d] < 0 ? "-" : (std::to_string((fd->now - fd->lastStepAt[(size_t)d]) / 1000) + " ms ago").c_str());
            endFacts();
        }
        ledGrid({ { fd->ready(d ^ (fd->swapDrives ? 1 : 0)), "Ready line" }, { fd->driveKind[(size_t)d] != DRIVE_NONE && fd->tracks[(size_t)d] == 0, "Track 0" },
                  { fd->driveKind[(size_t)d] != DRIVE_NONE && (disk ? disk->writeProtected : type.threeInch), "Write protect" } }, 130.0f);
        // the track under each head, in the order it passes
        const int first = fd->sideIndex(d, 0), second = fd->sideIndex(d, 1);
        for (int side = 0; side < 2; side++) {
            if (!disk || fd->driveKind[(size_t)d] == DRIVE_NONE || (side != first && side != second)) continue;
            const std::shared_ptr<Track> track = fd->trackAt(d, side == first ? 0 : 1, fd->tracks[(size_t)d]);
            char title[96];
            std::snprintf(title, sizeof title, "Track %d, side %c: %d sectors###trk%d", fd->tracks[(size_t)d], 'A' + side, track ? (int)track->sectors.size() : 0, side);
            if (!ImGui::TreeNode(title)) continue;
            if (!track || track->sectors.empty()) ImGui::TextDisabled("Not formatted.");
            else if (ImGui::BeginTable("##trksectors", 9, grid, size((int)track->sectors.size()))) {
                header({ "C", "H", "R", "N", "ST1", "ST2", "bytes", "copies", "at ms" });
                const std::vector<UPD765A::Place> places = UPD765A::layout(*track);
                const int under = (int)(fd->now % UPD765A::REVOLUTION_US / UPD765A::BYTE_US);
                for (size_t i = 0; i < track->sectors.size(); i++) {
                    const Sector& x = track->sectors[i];
                    ImGui::TableNextRow();
                    if (fd->turning(d) && under >= places[i].id - 10 && under < places[i].end)
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(60, 150, 70, 160));
                    cell("%02X", x.c); cell("%02X", x.h); cell("%02X", x.r); cell("%02X", x.n); cell("%02X", x.st1); cell("%02X", x.st2);
                    cell("%d", x.data.empty() ? 0 : (int)x.data[0].size());
                    cell("%d", (int)x.data.size());
                    cell("%.1f", places[i].id * UPD765A::BYTE_US / 1000.0);
                }
                ImGui::EndTable();
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
        ImGui::Spacing();
    }

    sectionHeading("LAST COMMANDS");
    if (!fd->logCount) ImGui::TextDisabled("None yet.");
    else if (ImGui::BeginTable("##fdclog", 5, grid, size((int)std::min<unsigned>(fd->logCount, (unsigned)fd->log.size())))) {
        header({ "ago", "times", "command", "sent", "result" });
        for (unsigned k = 0; k < std::min<unsigned>(fd->logCount, (unsigned)fd->log.size()); k++) {
            const UPD765A::LogEntry& x = fd->log[(fd->logCount - 1 - k) % fd->log.size()];
            auto hex = [](const uint8_t* b, int n) { std::string t; for (int i = 0; i < n; i++) { char h[4]; std::snprintf(h, sizeof h, "%02X ", b[i]); t += h; } return t; };
            ImGui::TableNextRow();
            cell("%.3f s", (double)(fd->now - x.at) / 1000000.0);
            cell("%d", x.times);
            cell("%s", fdcCommandName(x.command[0]));
            cell("%s", hex(x.command.data(), x.sent).c_str());
            cell("%s", x.got ? hex(x.result.data(), x.got).c_str() : "-");
        }
        ImGui::EndTable();
    }
}

void GuiShell::chipTabsIo() {
    {
        GX4000* e = host.emu;
        {
            AY38912* ay = e->ay;
            if (ay) ay->scopeOn = false;                  // on again below while the PSG tab is on show
            if (ay && ImGui::BeginTabItem("PSG")) {
                ImGui::BeginChild("##psg");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                ImGui::TextDisabled("AY-3-8912, 1 MHz");
                const auto& r = ay->registers;
                const char* ch = "ABC";
                if (ImGui::BeginTable("##chans", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                    for (const char* h : { "Ch", "Period", "Frequency", "Tone", "Noise", "Volume" }) ImGui::TableSetupColumn(h, h[0] == 'V' ? ImGuiTableColumnFlags_WidthStretch : 0);
                    ImGui::TableHeadersRow();
                    for (int c = 0; c < 3; c++) {
                        int period = r[c * 2] | ((r[c * 2 + 1] & 15) << 8);
                        bool tone = !(r[7] & (1 << c)), noise = !(r[7] & (8 << c));
                        int vol = r[8 + c];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::Text("%c", ch[c]);
                        ImGui::TableNextColumn(); ImGui::Text("%4d", period);
                        ImGui::TableNextColumn();
                        if (period) ImGui::Text("%8.1f Hz", 1000000.0 / (16.0 * period)); else ImGui::TextDisabled("-");
                        ImGui::TableNextColumn(); led(tone);
                        ImGui::TableNextColumn(); led(noise);
                        ImGui::TableNextColumn();
                        char l[24];
                        if (vol & 16) std::snprintf(l, sizeof(l), "envelope (%d)", ay->envelopeVolume); else std::snprintf(l, sizeof(l), "%d", vol & 15);
                        ImGui::ProgressBar(((vol & 16) ? ay->envelopeVolume : (vol & 15)) / 15.0f, ImVec2(-1, 0), l);
                    }
                    ImGui::EndTable();
                }
                int envPeriod = r[11] | (r[12] << 8);
                ImGui::Text("Noise period %d   Envelope period %d (%.2f Hz)  shape &%X%s", r[6] & 31, envPeriod,
                            envPeriod ? 1000000.0 / (256.0 * envPeriod) : 0.0, r[13] & 15, ay->envelopeHolding ? "  holding" : "");
                // each channel's output as the speaker gets it (the last SCOPE samples), and a
                // switch to leave it out of the sound (the chip runs on: only the mix changes)
                sectionHeading("CHANNELS");
                ay->scopeOn = true;                       // recorded while this tab is on show
                const float scopeH = ImGui::GetTextLineHeight() * 2.6f;
                for (int c = 0; c < 3; c++) {
                    ImGui::PushID(c);
                    char label[16];
                    std::snprintf(label, sizeof label, "Mute %c", ch[c]);
                    bool m = ay->muted[(size_t)c];
                    if (ImGui::Checkbox(label, &m)) ay->muted[(size_t)c] = m;
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Leave channel %c out of the sound (the chip and the program are not changed)", ch[c]);
                    ImGui::SameLine();
                    float wave[AY38912::SCOPE];
                    for (int k = 0; k < AY38912::SCOPE; k++) wave[k] = ay->scope[(size_t)c][(size_t)((ay->scopePos + k) % AY38912::SCOPE)];
                    ImGui::PushStyleColor(ImGuiCol_PlotLines, m ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : kInfo);
                    ImGui::PlotLines("##scope", wave, AY38912::SCOPE, 0, nullptr, 0.0f, 1.0f, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x), scopeH));
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }
                sectionHeading("REGISTERS");
                if (ImGui::BeginTable("##ayregs", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                    for (int i = 0; i < 16; i++) {
                        ImGui::TableNextColumn();
                        if (i == ay->selected) ImGui::TextColored(kAccent, "R%-2d", i); else ImGui::Text("R%-2d", i);
                        ImGui::SameLine(); ImGui::Text("&%02X", r[i]);
                        after().textDisabled(AY_REGISTER_NAMES[i]);
                    }
                    ImGui::EndTable();
                }
                ImGui::TextDisabled("The selected register is highlighted.");
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            PPI8255* ppi = e->ppi;
            if (ppi && ImGui::BeginTabItem("PPI")) {
                ImGui::BeginChild("##ppi");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                ImGui::TextDisabled("8255 PPI");
                int portB = ppi->read(0xf500);
                if (beginFacts("##ppif", 150)) {
                    fact("control", "&%02X", ppi->control & 0xff);
                    fact("port A", "&%02X  %s", ppi->portA & 0xff, ppi->portAInput ? "input (PSG data)" : "output (PSG data)");
                    fact("port B", "&%02X  %s", portB & 0xff, ppi->portBInput ? "input" : "output (latched)");
                    fact("port C", "&%02X  %s", ppi->portC & 0xff, "output");
                    endFacts();
                }
                sectionHeading("PORT B (reads)");
                ledGrid({ { portB & 1, "VSYNC" }, { portB & 0x80, "cassette in" } }, 160.0f);
                ledGrid({ { portB & 0x40, "printer busy" }, { portB & 0x20, "/EXP" } }, 160.0f);
                led(portB & 0x10, "50 Hz (LK4)");
                static const char* makers[8] = { "Isp", "Triumph", "Saisho", "Solavox", "Awa", "Schneider", "Orion", "Amstrad" };
                { char m[48]; std::snprintf(m, sizeof m, "maker (LK1-3): %s", makers[(portB >> 1) & 7]); after().text(m); }
                sectionHeading("PORT C (writes)");
                static const char* psgFunction[4] = { "inactive", "read", "write", "select register" };
                ImGui::Text("keyboard row %d", ppi->portC & 15);
                ledGrid({ { ppi->portC & 0x10, "cassette motor" }, { ppi->portC & 0x20, "cassette out" } }, 160.0f);
                ImGui::Text("PSG bus: %s", psgFunction[(ppi->portC >> 6) & 3]);
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            KeyboardMatrix* kb = e->keyboard;
            if (kb && ImGui::BeginTabItem("Keyboard")) {
                ImGui::BeginChild("##kbd");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                ImGui::TextDisabled("The matrix as the PPI scans it; lit = pressed.");
                if (ImGui::BeginTable("##matrix", 9, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("row");
                    for (int b = 0; b < 8; b++) { char h[8]; std::snprintf(h, sizeof(h), "bit %d", b); ImGui::TableSetupColumn(h); }
                    ImGui::TableHeadersRow();
                    for (int row = 0; row < 10; row++) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        if (row == (ppi ? (ppi->portC & 15) : -1)) ImGui::TextColored(kAccent, "%d", row); else ImGui::Text("%d", row);
                        for (int b = 0; b < 8; b++) {
                            ImGui::TableNextColumn();
                            bool down = !(kb->rows[row] & (1 << b));
                            if (down) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, IM_COL32(60, 150, 70, 200));
                            ImGui::TextUnformatted(KEY_NAMES[row][b]);
                        }
                    }
                    ImGui::EndTable();
                }
                ImGui::TextDisabled("The row the PPI is selecting is highlighted.");
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Disc")) {
                ImGui::BeginChild("##fdc");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                discTab();
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            CPCTapeDrive* tape = e->tape;
            if (tape && ImGui::BeginTabItem("Tape")) {
                ImGui::BeginChild("##tape");
                ImGui::PushTextWrapPos(0.0f);    // the pane is a child window: its text wraps here
                if (beginFacts("##tapef", 150)) {
                    fact("tape", "%s", tape->loaded ? tape->name.c_str() : "(none)");
                    if (tape->loaded) {
                        fact("format", "%s", tape->format.c_str());
                        fact("block", "%d of %d%s", tape->currentBlock + 1, (int)tape->blocks.size(), tape->tapeEnded ? "  (end)" : "");
                        fact("counter", "%03d", tape->counter());
                    }
                    fact("deck", "%s", tape->playing ? (tape->paused ? "PAUSE" : "PLAY") : "stopped");
                    fact("motor relay", "%s", tape->motorOn ? "on" : "off");
                    fact("signal", "%s", tape->getPortBBit() ? "high" : "low");
                    endFacts();
                }
                tapeDeckControls(false);   // the same deck as the Media window's
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
        }
    }
}

// ============================================================== the grouped windows
// Debugger: the toolbar; the registers beside the disassembly; breakpoints and
// watchpoints below them (their height the user's: drag the line between).
void GuiShell::windowDebugger() {
    if (!panelOpen("Debugger")) return;
    if (beginTool("Debugger", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse) && machineReady(host)) {
        WrapText wrapText;                     // text wraps at the window's edge
        debugToolbar();
        const float avail = ImGui::GetContentRegionAvail().y;
        if (debuggerTopH <= 0) debuggerTopH = avail * 0.68f;
        debuggerTopH = std::clamp(debuggerTopH, 120.0f, std::max(120.0f, avail - 60.0f));
        // The registers beside the disassembly when the window has room for both (a
        // disassembly line is about 34 characters), else the registers above it.
        const float regsW = ImGui::GetFontSize() * 18.0f;
        const float codeW = ImGui::CalcTextSize("0000  00 00 00 00  LD   HL,(&0000)").x + ImGui::GetStyle().WindowPadding.x * 4.0f;
        const bool beside = ImGui::GetContentRegionAvail().x >= regsW + ImGui::GetStyle().ItemSpacing.x + codeW;
        ImGui::BeginChild("##dbgtop", ImVec2(0, debuggerTopH), ImGuiChildFlags_ResizeY, beside ? ImGuiWindowFlags_NoScrollbar : 0);
        if (beside) {
            ImGui::BeginChild("##dbgregs", ImVec2(regsW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
            cpuContent();
            ImGui::EndChild();
            ImGui::SameLine();
        } else {
            ImGui::BeginChild("##dbgregs", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
            cpuContent();
            ImGui::EndChild();
        }
        const float codeH = beside ? 0.0f : std::max(ImGui::GetContentRegionAvail().y, ImGui::GetTextLineHeightWithSpacing() * 10.0f);
        ImGui::BeginChild("##dbgcode", ImVec2(0, codeH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        disassemblyContent();
        ImGui::EndChild();
        debuggerTopH = ImGui::GetWindowHeight();
        ImGui::EndChild();
        ImGui::BeginChild("##dbgbps", ImVec2(0, 0), ImGuiChildFlags_Borders);
        breakpointsContent();
        ImGui::EndChild();
    }
    ImGui::End();
}

// Chips: one tab a chip.
void GuiShell::windowChips() {
    if (!panelOpen("Chips")) return;
    if (beginTool("Chips") && machineReady(host)) {
        WrapText wrapText;                     // text wraps at the window's edge
        if (ImGui::BeginTabBar("##chips", ImGuiTabBarFlags_FittingPolicyScroll)) {
            chipTabsVideo();
            chipTabsIo();
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

// Memory: the hex editor and the map.
void GuiShell::windowMemory() {
    memMapShown = false;
    if (!panelOpen("Memory")) return;
    if (beginTool("Memory") && machineReady(host)) {
        WrapText wrapText;                     // text wraps at the window's edge
        if (ImGui::BeginTabBar("##memtabs")) {
            if (ImGui::BeginTabItem("Hex", nullptr, memTabRequest == 0 ? ImGuiTabItemFlags_SetSelected : 0)) { memoryHexContent(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Map", nullptr, memTabRequest == 1 ? ImGuiTabItemFlags_SetSelected : 0)) { memMapShown = true; memoryMapContent(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Search", nullptr, memTabRequest == 2 ? ImGuiTabItemFlags_SetSelected : 0)) { memorySearchContent(); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        memTabRequest = -1;
    }
    ImGui::End();
}

} // namespace cpcse
