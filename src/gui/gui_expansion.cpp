// CPCSyntaxError: the Expansion port window. See gui_expansion.h and core/expansion_bus.h.
#include "gui_expansion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "imgui.h"
#include "emuhost.h"
#include "gui_widgets.h"
#include "core/emulator.h"
#include "core/expansion_bus.h"
#include "core/m4.h"
#include "core/multiface.h"
#include "core/dandanator.h"
#include "core/rs232.h"
#include "core/opl4.h"
#include "core/playcity.h"
#include "core/speech.h"
#include "core/symbiface_mouse.h"
#include "core/sf2_rtc.h"
#include "core/sf3.h"
#include "core/symbiface_ide.h"
#include "core/ch376.h"
#include "core/albireo_serial.h"
#include "core/hd20.h"
#include "core/mouse_interface.h"
#include "core/v9990.h"
#include "core/ultraboost.h"
#include "core/dac.h"
#include "core/picogx.h"
#include "core/sc16c650.h"

namespace cpcse {

namespace {

// The lamp colour of a pin when lit: what kind of signal it is.
ImU32 lampColour(int number, float on) {
    auto mix = [&](int r, int g, int b) {
        const float dim = 0.18f + 0.82f * on;
        return IM_COL32((int)(r * dim), (int)(g * dim), (int)(b * dim), 255);
    };
    if (number == pin::GND1 || number == pin::GND2) return IM_COL32(40, 40, 40, 255);
    if (number == pin::VCC) return mix(235, 60, 50);
    if (number >= pin::A15 && number <= pin::A0) return mix(70, 200, 255);           // address
    if (number >= pin::D7 && number <= pin::D0) return mix(120, 255, 200);           // data
    if (number == pin::INT || number == pin::NMI || number == pin::RESET || number == pin::BUSRESET
        || number == pin::READY || number == pin::BUSRQ || number == pin::BUSAK || number == pin::HALT)
        return mix(255, 90, 60);                                                     // the CPU's control
    if (number >= pin::ROMEN && number <= pin::RAMDIS) return mix(255, 200, 60);     // the memory map
    if (number == pin::SOUND) return mix(200, 120, 255);
    return mix(90, 235, 90);                                                         // bus strobes, clock
}

std::string pinLabel(const ExpansionPin& p) { return p.activeLow ? std::string("/") + p.name : std::string(p.name); }

bool boardFitted(GX4000& e, BusDevice d) {
    switch (d) {
        case BusDevice::M4: return e.m4->enabled;
        case BusDevice::Multiface: return e.multiface->enabled;
        case BusDevice::Rs232: return e.serial->enabled;
        case BusDevice::Opl4: return e.opl4->enabled;
        case BusDevice::PlayCity: return e.playcity->enabled;
        case BusDevice::Speech: return e.speech->kind != SpeechSynth::Kind::None;
        case BusDevice::Sf2Mouse: return e.symbifaceMouse->enabled;
        case BusDevice::Sf2Rtc: return e.sf2Rtc->enabled;
        case BusDevice::Sf3: return e.sf3->enabled;
        case BusDevice::Ide: return e.ide->enabled;
        case BusDevice::Albireo1: return e.albireo[0]->enabled;
        case BusDevice::Albireo2: return e.albireo[1]->enabled;
        case BusDevice::AlbireoUart: return e.albireoSerial->enabled;
        case BusDevice::Hd20: return e.hd20->enabled();
        case BusDevice::MouseInterface: return e.mouseIf.kind != MouseInterface::None;
        case BusDevice::Gfx9000: return e.v9990->enabled;
        case BusDevice::AmdrumDac: return e.dac->mode == "amdrum";
        case BusDevice::Ultraboost: return e.ultraboost->enabled;
        default: return false;
    }
}

std::string decoderNames(uint32_t mask, bool boardsOnly) {
    std::string s;
    for (int d = 0; d < BUS_DEVICE_COUNT; d++) {
        if (!(mask >> d & 1) || (boardsOnly && !isBoard(d))) continue;
        if (!s.empty()) s += ", ";
        s += busDeviceName((BusDevice)d);
    }
    return s;
}

int popcount(uint32_t v) { int n = 0; while (v) { n += (int)(v & 1); v >>= 1; } return n; }

}   // namespace

ExpansionPortWindow::ExpansionPortWindow(EmuHost& h) : host(h) {}

// Which ports each fitted board decodes, and where two decode the same one. Read from the
// decoders themselves (GX4000::busDecoders), over the boards' space &F800-&FFFF, both ways.
void ExpansionPortWindow::scanDecoders() {
    GX4000* e = host.emu;
    clashes.clear();
    for (auto& s : boardPorts) s.clear();
    fittedBoards = 0;
    if (!e) return;
    for (int d = FIRST_BOARD; d < BUS_DEVICE_COUNT; d++) if (boardFitted(*e, (BusDevice)d)) fittedBoards |= 1u << d;
    // per board: the ports, as ranges, each marked by direction
    std::array<std::vector<std::pair<int, int>>, 32> dirs;       // port, 1 read 2 write 3 both
    for (int port = 0xf800; port <= 0xffff; port++) {
        const uint32_t r = e->busDecoders(port, false) & BOARD_MASK;
        const uint32_t w = e->busDecoders(port, true) & BOARD_MASK;
        for (int d = FIRST_BOARD; d < BUS_DEVICE_COUNT; d++) {
            const int how = (r >> d & 1) | ((w >> d & 1) << 1);
            if (how) dirs[(size_t)d].push_back({ port, how });
        }
        for (int wr = 0; wr < 2; wr++) {
            const uint32_t m = wr ? w : r;
            if (popcount(m) < 2) continue;
            if (!clashes.empty() && clashes.back().write == (wr != 0) && clashes.back().boards == m && clashes.back().last == port - 1)
                clashes.back().last = port;
            else clashes.push_back({ port, port, wr != 0, m });
        }
    }
    for (int d = FIRST_BOARD; d < BUS_DEVICE_COUNT; d++) {
        const auto& v = dirs[(size_t)d];
        // as ranges, each marked by direction
        std::vector<std::string> ranges;
        for (size_t i = 0; i < v.size();) {
            size_t j = i;
            while (j + 1 < v.size() && v[j + 1].first == v[j].first + 1 && v[j + 1].second == v[i].second) j++;
            char b[48];
            if (j == i) std::snprintf(b, sizeof b, "&%04X", v[i].first);
            else std::snprintf(b, sizeof b, "&%04X-&%04X", v[i].first, v[j].first);
            ranges.push_back(std::string(b) + (v[i].second == 1 ? " (in)" : v[i].second == 2 ? " (out)" : ""));
            i = j + 1;
        }
        std::string out;
        if (ranges.size() <= 6) {
            for (const std::string& r : ranges) out += (out.empty() ? "" : ", ") + r;
        } else {
            // A PARTIAL decoder answers a pattern, not a list: the bits all its ports share
            // (x: either), over the boards' space scanned (&F800-&FFFF, so A15-A11 read 1).
            int ones = 0xffff, zeros = 0xffff;
            for (const auto& pv : v) { ones &= pv.first; zeros &= ~pv.first & 0xffff; }
            char pat[24];
            int k = 0;
            for (int b = 15; b >= 0; b--) {
                pat[k++] = (ones >> b & 1) ? '1' : (zeros >> b & 1) ? '0' : 'x';
                if (b % 4 == 0 && b) pat[k++] = ' ';
            }
            pat[k] = 0;
            out = std::to_string(v.size()) + " ports: " + pat;
        }
        boardPorts[(size_t)d] = out;
    }
}

void ExpansionPortWindow::draw(bool* open) {
    focused = false;
    if (!ImGui::Begin("Expansion port", open)) { ImGui::End(); return; }
    focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    GX4000* e = host.emu;
    if (!e) { ImGui::TextDisabled("No machine"); ImGui::End(); return; }
    ExpansionBusProbe& p = e->busProbe;
    p.enabled = true;                         // it samples while this window is open

    // the pins: this frame's share of active microseconds, held a moment so a short
    // pulse can be seen, and a second's counts for the tooltip
    const double now = ImGui::GetTime();
    const float decay = std::pow(0.02f, ImGui::GetIO().DeltaTime);          // to 2% in a second
    for (int i = 0; i < EXPANSION_PIN_COUNT; i++) {
        const float duty = p.samples ? (float)p.activeUs[(size_t)i] / (float)p.samples : (p.level[(size_t)i] ? 1.0f : 0.0f);
        const float lit = (duty > 0.0f || p.edges[(size_t)i] > 0) ? 0.45f + 0.55f * duty : 0.0f;
        glow[(size_t)i] = std::max(lit, glow[(size_t)i] * decay);
        secActive[(size_t)i] += p.activeUs[(size_t)i];
        secEdges[(size_t)i] += p.edges[(size_t)i];
    }
    secSamples += p.samples;
    if (now - secStarted >= 1.0) {
        for (int i = 0; i < EXPANSION_PIN_COUNT; i++) {
            dutyShown[(size_t)i] = secSamples ? 100.0 * (double)secActive[(size_t)i] / (double)secSamples : 0.0;
            edgesShown[(size_t)i] = (double)secEdges[(size_t)i] / std::max(0.001, now - secStarted);
        }
        secActive.fill(0); secEdges.fill(0); secSamples = 0; secStarted = now;
    }
    // the boards: lit on an access, fading
    uint32_t fittedNow = 0;
    for (int d = FIRST_BOARD; d < BUS_DEVICE_COUNT; d++) if (boardFitted(*e, (BusDevice)d)) fittedNow |= 1u << d;
    if (fittedNow != scannedFor || now - lastScan > 2.0) { scanDecoders(); scannedFor = fittedNow; lastScan = now; }
    for (int d = 0; d < BUS_DEVICE_COUNT; d++) {
        const auto& s = p.devices[(size_t)d];
        const uint64_t count = s.totalReads + s.totalWrites;
        const bool hit = count != boardSeen[(size_t)d];
        boardSeen[(size_t)d] = count;
        boardGlow[(size_t)d] = hit ? 1.0f : boardGlow[(size_t)d] * decay;
    }

    // the toolbar
    {
        FlowRow bar;
        bar.checkbox("Log the boards' space only", &p.logExpansionOnly);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("On: only &F8xx-&FFxx and anything a board decodes.\nOff: every I/O cycle, the CPC's own chips too.");
        if (bar.button("Clear log")) p.clearLog();
        if (bar.button("Stop on access...")) ImGui::OpenPopup("##busbreak");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stop the CPC, as at a breakpoint, on the I/O cycle that reaches a device");
        if (ImGui::BeginPopup("##busbreak")) {
            for (int d = 0; d < BUS_DEVICE_COUNT; d++) {
                if (isBoard(d) && !(fittedBoards >> d & 1)) continue;
                bool on = (p.breakOn >> d & 1) != 0;
                if (ImGui::Checkbox(busDeviceName((BusDevice)d), &on)) p.breakOn = on ? p.breakOn | (1u << d) : p.breakOn & ~(1u << d);
                if (d == FIRST_BOARD - 1) ImGui::Separator();
            }
            ImGui::EndPopup();
        }
        if (p.breakOn) {
            bar.textColored(kWarn, ("stops on: " + decoderNames(p.breakOn, false)).c_str());
        }
    }
    if (host.paused && p.breakOn && (p.lastDecoders & p.breakOn)) {
        if (!breakNoted) {
            host.breakReason = std::string("Expansion port: ") + (p.lastWrite ? "OUT " : "IN ") + decoderNames(p.lastDecoders & p.breakOn, false);
            breakNoted = true;
        }
    } else breakNoted = false;

    // two tabs: the connector, the boards and the log; and each device's state (devicesTab)
    if (!ImGui::BeginTabBar("##exptabs")) { p.take(); ImGui::End(); return; }
    if (ImGui::BeginTabItem("Devices")) { devicesTab(); ImGui::EndTabItem(); }
    if (!ImGui::BeginTabItem("Pins and boards")) { ImGui::EndTabBar(); p.take(); ImGui::End(); return; }
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    const float lamp = ImGui::GetTextLineHeight() * 0.36f;
    const float connectorW = ImGui::CalcTextSize("/BUS RESET 40  ").x * 2.0f + lamp * 8.0f;
    const bool sideBySide = ImGui::GetContentRegionAvail().x > connectorW + ImGui::GetFontSize() * 26.0f;

    // the connector: odd pins on the left, even on the right, as the edge connector's
    // two sides; a lamp per pin
    ImGui::BeginChild("##connector", ImVec2(sideBySide ? connectorW : 0.0f, lineH * 25.0f + ImGui::GetStyle().WindowPadding.y * 2.0f),
                      ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const auto& pins = expansionPins();
        const float textW = ImGui::CalcTextSize("/BUS RESET").x;
        const float numW = ImGui::CalcTextSize("50").x;
        for (int row = 0; row < 25; row++) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            for (int side = 0; side < 2; side++) {
                const ExpansionPin& pn = pins[(size_t)(row * 2 + side)];
                const std::string label = pinLabel(pn);
                char num[4]; std::snprintf(num, sizeof num, "%d", pn.number);
                const float sz = ImGui::CalcTextSize(label.c_str()).x;
                float x;
                ImVec2 centre;
                if (side == 0) {
                    x = at.x + textW - sz;
                    dl->AddText(ImVec2(x, at.y), ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
                    dl->AddText(ImVec2(at.x + textW + 6.0f, at.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), num);
                    centre = ImVec2(at.x + textW + 6.0f + numW + 6.0f + lamp, at.y + ImGui::GetTextLineHeight() * 0.5f);
                } else {
                    const float base = at.x + textW + 6.0f + numW + 6.0f + lamp * 2.0f + lamp * 2.0f;
                    centre = ImVec2(base + lamp, at.y + ImGui::GetTextLineHeight() * 0.5f);
                    dl->AddText(ImVec2(base + lamp * 2.0f + 6.0f, at.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), num);
                    dl->AddText(ImVec2(base + lamp * 2.0f + 6.0f + numW + 6.0f, at.y), ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
                }
                const float g = glow[(size_t)(pn.number - 1)];
                dl->AddCircleFilled(centre, lamp, lampColour(pn.number, g));
                if (g > 0.05f) dl->AddCircle(centre, lamp + 1.5f, lampColour(pn.number, g * 0.6f), 0, 1.5f);
                // the tooltip on the lamp and its label
                const ImVec2 hoverMin = side == 0 ? ImVec2(at.x, at.y) : ImVec2(centre.x - lamp, at.y);
                const ImVec2 hoverMax = side == 0 ? ImVec2(centre.x + lamp, at.y + lineH) : ImVec2(centre.x + lamp + 6.0f + numW + 6.0f + textW, at.y + lineH);
                if (ImGui::IsMouseHoveringRect(hoverMin, hoverMax) && ImGui::IsWindowHovered()) {
                    ImGui::BeginTooltip();
                    ImGui::Text("Pin %d  %s%s", pn.number, label.c_str(), pn.activeLow ? "  (active low)" : "");
                    ImGui::TextUnformatted(pn.what);
                    ImGui::TextDisabled("Active %.1f%% of the last second, %.0f times a second",
                                        dutyShown[(size_t)(pn.number - 1)], edgesShown[(size_t)(pn.number - 1)]);
                    ImGui::EndTooltip();
                }
            }
            ImGui::Dummy(ImVec2(connectorW - ImGui::GetStyle().WindowPadding.x * 2.0f, lineH));
        }
    }
    ImGui::EndChild();
    if (sideBySide) ImGui::SameLine();

    // the boards, the clashes, the log
    ImGui::BeginChild("##busright", ImVec2(0, 0), ImGuiChildFlags_None);
    {
        // the last I/O cycle
        if (p.lastPort >= 0) {
            const std::string who = decoderNames(p.lastDecoders, false);
            char line[96];
            std::snprintf(line, sizeof line, "Last I/O: %s &%04X %s &%02X at PC &%04X: ", p.lastWrite ? "OUT" : "IN", p.lastPort,
                          p.lastWrite ? "<-" : "->", p.lastValue, p.lastPc);
            const bool clashNow = popcount(p.lastDecoders & BOARD_MASK) >= 2;
            if (clashNow) ImGui::PushStyleColor(ImGuiCol_Text, kBad);
            ImGui::TextWrapped("%s%s", line, who.empty() ? "no device answers" : who.c_str());
            if (clashNow) ImGui::PopStyleColor();
        } else ImGui::TextDisabled("No I/O cycle yet");
        ImGui::Separator();

        // the boards on the bus
        ImGui::TextUnformatted("Boards on the bus");
        if (!fittedBoards) ImGui::TextDisabled("  None fitted (Machine > Expansions)");
        else if (ImGui::BeginTable("##boards", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("##lamp");
            ImGui::TableSetupColumn("Board");
            ImGui::TableSetupColumn("In/s");
            ImGui::TableSetupColumn("Out/s");
            ImGui::TableSetupColumn("Ports it decodes / last access", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            const float fps = std::max(1.0f, ImGui::GetIO().Framerate);
            for (int d = FIRST_BOARD; d < BUS_DEVICE_COUNT; d++) {
                if (!(fittedBoards >> d & 1)) continue;
                const auto& s = p.devices[(size_t)d];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const ImVec2 c = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(c.x + lamp + 2.0f, c.y + ImGui::GetTextLineHeight() * 0.5f), lamp,
                                                            lampColour(pin::IORQ, boardGlow[(size_t)d]));
                ImGui::Dummy(ImVec2(lamp * 2.0f + 4.0f, ImGui::GetTextLineHeight()));
                ImGui::TableNextColumn(); ImGui::TextUnformatted(busDeviceName((BusDevice)d));
                ImGui::TableNextColumn(); ImGui::Text("%.0f", s.reads * fps);
                ImGui::TableNextColumn(); ImGui::Text("%.0f", s.writes * fps);
                ImGui::TableNextColumn();
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("%s", boardPorts[(size_t)d].empty() ? "(no I/O port)" : boardPorts[(size_t)d].c_str());
                ImGui::PopStyleColor();
                if (s.lastPort >= 0)
                    ImGui::TextWrapped("last %s &%04X %s &%02X", s.lastWrite ? "OUT" : "IN", s.lastPort, s.lastWrite ? "<-" : "->", s.lastValue);
            }
            ImGui::EndTable();
        }
        // the clashes
        if (!clashes.empty()) {
            ImGui::TextColored(kBad, "Ports two boards both answer (a real bus has the same clash):");
            for (const Clash& c : clashes) {
                char range[24];
                if (c.first == c.last) std::snprintf(range, sizeof range, "&%04X", c.first);
                else std::snprintf(range, sizeof range, "&%04X-&%04X", c.first, c.last);
                ImGui::BulletText("%s %s: %s", range, c.write ? "(out)" : "(in)", decoderNames(c.boards, true).c_str());
            }
        } else if (popcount(fittedBoards) >= 2) ImGui::TextDisabled("No two boards answer the same port.");
        ImGui::Separator();

        // the log, newest first
        ImGui::Text("I/O log (%llu cycles)", (unsigned long long)p.logCount);
        if (ImGui::BeginTable("##buslog", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit,
                              ImVec2(0, std::max(lineH * 6.0f, ImGui::GetContentRegionAvail().y)))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("usec ago");
            ImGui::TableSetupColumn("PC");
            ImGui::TableSetupColumn("Cycle");
            ImGui::TableSetupColumn("Value");
            ImGui::TableSetupColumn("Reaches", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            const uint64_t newestUs = (uint64_t)(e->machineCycles / 4);
            const uint64_t shown = std::min<uint64_t>(p.logCount, ExpansionBusProbe::LOG_SIZE);
            for (uint64_t k = 0; k < shown; k++) {
                const ExpansionBusProbe::Access& a = p.log[(size_t)((p.logCount - 1 - k) % ExpansionBusProbe::LOG_SIZE)];
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%llu", (unsigned long long)(newestUs >= a.atUs ? newestUs - a.atUs : 0));
                ImGui::TableNextColumn(); ImGui::Text("&%04X", a.pc);
                ImGui::TableNextColumn(); ImGui::Text("%s &%04X", a.write ? "OUT" : "IN ", a.port);
                ImGui::TableNextColumn(); ImGui::Text("&%02X", a.value);
                ImGui::TableNextColumn();
                const std::string who = decoderNames(a.decoders, false);
                if (who.empty()) ImGui::TextDisabled("nothing");
                else if (popcount(a.decoders & BOARD_MASK) >= 2) ImGui::TextColored(kBad, "%s", who.c_str());
                else ImGui::TextUnformatted(who.c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    ImGui::EndTabItem();
    ImGui::EndTabBar();
    p.take();
    ImGui::End();
}

// ============================================================== the Devices tab
// THE DEVICES (user 2026-12-05: "full debugging for everything, all expansions: registers,
// ports, memory contents, pointers"). Each fitted device fills a DebugReport (core/debug_report.h):
// the boards with private state do it themselves (their debugReport), the ones whose state is
// all public are read here.
namespace {

void reportSymbifaceMouse(SymbifaceMouse& m, DebugReport& r) {
    r.group("Mouse");
    r.text("protocol", m.protocol);
    r.row("sensitivity", "%.2f", m.sensitivity);
    r.row("movement waiting", "dx %d, dy %d, wheel %d", m.dx, m.dy, m.dz);
    r.row("buttons", "%s%s%s", m.buttons[0] ? "left " : "", m.buttons[1] ? "right " : "", m.buttons[2] ? "middle" : "");
    r.row("read state", "%d", m.state);
    if (m.snapshot) r.row("burst being read", "dx %d, dy %d, wheel %d, buttons &%02X", m.snapshot->dx, m.snapshot->dy, m.snapshot->dz, m.snapshot->buttons);
    r.group("Ports");
    r.text("&FD10 in", "the mouse's next byte (b7-6 its kind, b5-0 the value)");
}

void reportSf2Rtc(Symbiface2Rtc& c, DebugReport& r) {
    r.group("Clock (DS12887)");
    r.row("selected register", "%d (&%02X)", c.selectedRegister, c.selectedRegister);
    r.row("time", "%02X:%02X:%02X  %02X/%02X/%02X%s", c.registers[4], c.registers[2], c.registers[0], c.registers[7], c.registers[8],
          c.registers[9], c.binaryMode() ? " (binary)" : " (BCD)");
    r.row("register A / B / C / D", "&%02X / &%02X / &%02X / &%02X", c.registers[10], c.registers[11], c.registers[12], c.registers[13]);
    r.group("Ports");
    r.text("&FD15 out", "select a register");
    r.text("&FD14", "the register's data");
    r.ram("registers (0-13 the clock, 14-63 RAM)", c.registers.data(), c.registers.size(), 0, c.selectedRegister);
}

void reportSf3(Symbiface3& s, DebugReport& r) {
    r.group("Card");
    r.row("status / error", "&%02X / %d %s", s.status, s.errorNumber, s.errorText.c_str());
    r.row("parameters in / reply out", "%d / %d bytes", (int)s.params.size(), (int)s.reply.size());
    r.row("echo (&FD4F)", "&%02X", s.sf3Echo);
    r.text("OLED", s.oledRows[0] + " / " + s.oledRows[1]);
    r.group("Mouse");
    r.row("movement waiting", "dx %d, dy %d, wheel %d", s.dx, s.dy, s.dz);
    r.row("buttons", "%s%s%s", s.buttons[0] ? "left " : "", s.buttons[1] ? "right " : "", s.buttons[2] ? "middle" : "");
    r.group("Sound card");
    r.row("route (function 40)", "%d", s.audio->route);
    r.row("volume (function 41)", "%d", s.audio->masterVolume);
    r.text("USB stick", s.audio->usbFolder.empty() ? "(none)" : s.audio->usbFolder);
    r.text("SD card", s.audio->sdFolder.empty() ? "(none)" : s.audio->sdFolder);
    r.group("WiFi");
    r.row("status", "%d", s.wifiStatus);
    r.text("waiting for", s.pending == Symbiface3::Pending::Connect ? "a connection" : s.pending == Symbiface3::Pending::Dns ? "a name lookup" : "nothing");
    r.row("bytes in / out", "%d / %d", (int)s.wifiIn.size(), (int)s.wifiOut.size());
    for (int i = 0; i < 4; i++) {
        char n[24];
        std::snprintf(n, sizeof n, "socket %d received", i);
        r.row(n, "%d bytes (port &FD%02X)", (int)s.received[(size_t)i].size(), 0x45 + i);
    }
    r.group("Disc (USB stick)");
    r.row("sector bytes in (&FD43 / &FD44)", "%d / %d", (int)s.diskIn43.size(), (int)s.diskIn44.size());
    r.row("bytes out", "%d", (int)s.diskOut.size());
    r.group("Ports");
    r.text("&FD41 out", "a function's number");
    r.text("&FD42", "its parameters (out) and reply (in)");
    r.text("&FD43 / &FD44", "disc sector read / write");
    r.text("&FD45-&FD48 in", "the four sockets' received bytes");
    r.text("&FD49", "the network commands");
    r.text("&FD4E in", "the network's status");
    r.text("&FD4F", "echo (detection)");
    if (!s.romBuffer.empty()) r.ram("ROM buffer (function 62,14 / 62,20)", s.romBuffer.data(), s.romBuffer.size());
}

void reportRs232(AmstradSerial& s, DebugReport& r) {
    r.group("Card");
    r.row("baud (channel A)", "%d", s.baud());
    r.row("bytes sent / received", "%lld / %lld", s.sentBytes, s.receivedBytes);
    r.group("Ports");
    r.text("&FADC / &FADD", "Z80 DART channel A: data / control");
    r.text("&FADE / &FADF", "Z80 DART channel B: data / control");
    r.text("&FBDC-&FBDE", "8253 counters 0-2");
    r.text("&FBDF out", "8253 control word");
    for (int i = 0; i < 2; i++) {
        const AmstradSerial::Channel& c = s.ch[(size_t)i];
        r.group(i ? "DART channel B" : "DART channel A");
        for (int w = 0; w < 8; w++) { char n[8]; std::snprintf(n, sizeof n, "WR%d", w); r.text(n, debugByte(c.wr[(size_t)w])); }
        r.row("register pointer", "%d", c.pointer);
        r.row("RR1", "&%02X", c.rr1);
        r.row("receive FIFO", "%d bytes", c.fifoCount);
        r.row("transmit", "%s, data &%02X, %d edges to go", c.txFull ? "full" : "empty", c.txData, c.txEdges);
        r.row("interrupts waiting", "%s%s%s", c.rxIntPending ? "receive " : "", c.txIntPending ? "transmit " : "", c.extIntPending ? "external" : "");
    }
    r.group("8253");
    for (int i = 0; i < 3; i++) {
        const Intel8253::Counter& k = s.pit.c[(size_t)i];
        char n[16];
        std::snprintf(n, sizeof n, "counter %d", i);
        r.row(n, "mode %d, count %d, reload %d%s, OUT %d", k.mode, k.count, k.reload, k.bcd ? " (BCD)" : "", k.out ? 1 : 0);
    }
}

void reportAlbireoSerial(AlbireoSerial& a, DebugReport& r) {
    r.group("Link");
    r.row("switches S1-S4", "%d %d %d %d", a.s1, a.s2, a.s3, a.s4);
    r.row("baud", "%d", a.baud());
    r.row("bytes sent / received", "%lld / %lld", a.sentBytes, a.receivedBytes);
    r.flag("/INT", a.cpuInt());
    r.flag("NMI level", a.nmiLevel());
    r.group("Ports");
    r.text("&FEB0-&FEB7", "the SC16C650B's registers 0-7");
    const Sc16c650& u = a.uart;
    r.group("SC16C650B");
    r.row("IER", "&%02X", u.ier); r.row("FCR", "&%02X", u.fcr); r.row("LCR", "&%02X (%d bits)", u.lcr, u.wordLength());
    r.row("MCR", "&%02X%s", u.mcr, u.loopback() ? " (loop back)" : ""); r.row("SPR", "&%02X", u.spr); r.row("EFR", "&%02X", u.efr);
    r.row("divisor (DLM:DLL)", "&%02X%02X", u.dlm, u.dll);
    r.row("XON1 / XON2 / XOFF1 / XOFF2", "&%02X / &%02X / &%02X / &%02X", u.xon1, u.xon2, u.xoff1, u.xoff2);
    r.row("ISR / LSR / MSR", "&%02X / &%02X / &%02X", u.isr(), u.lsr(), u.msr());
    r.row("FIFOs (receive / transmit)", "%d / %d bytes", u.rxCount(), u.txCount());
}

void reportMouseInterface(MouseInterface& m, DebugReport& r) {
    r.group("Interface");
    r.text("kind", m.kind == MouseInterface::Kempston ? "Kempston" : m.kind == MouseInterface::MultiplayA ? "MultiPlay A" : "MultiPlay B");
    if (m.kind == MouseInterface::Kempston) {
        r.row("counters X / Y", "%d / %d", m.kempstonX, m.kempstonY);
        r.group("Ports");
        r.text("&FBEE in", "X counter (A10=0 A8=1 A4=0 A0=0)");
        r.text("&FBEF in", "Y counter (A0=1)");
        r.text("&FAEF in", "buttons (A8=0)");
    } else {
        r.row("movement since the last read", "X %d, Y %d", m.multiplayX, m.multiplayY);
        r.group("Ports");
        r.text("&F990-&F995 in", "the MultiPlay's joysticks and mouse");
    }
    r.row("buttons held", "&%02X", m.buttons);
}

void reportDac(CpcDac& d, DebugReport& r) {
    r.group("Printer port");
    r.text("what is on it", d.mode);
    r.row("sample", "%.3f", d.currentSample);
    if (d.mode == "amdrum") r.row("Amdrum value", "&%02X", d.amdrumValue);
    r.flag("strobe", d.printerStrobe);
    r.row("D7 (CRTC 3: R12 bit 3)", "%d", d.printerHighBit);
    r.row("printed text waiting", "%d characters", (int)d.printerBuffer.size());
    r.group("Ports");
    r.text("&EFxx out (A12=0)", d.mode == "digiblaster" ? "the Digiblaster's DAC" : "the printer's data and strobe");
    if (d.mode == "amdrum") r.text("&FFxx out", "the Amdrum's DAC");
}

void reportV9990(V9990& v, DebugReport& r) {
    r.group("Chip");
    r.text("mode", v.displaying() ? "displaying" : "not displaying");
    r.row("line / field", "%d / %d", v.line, v.field);
    r.row("interrupts waiting (P#6)", "&%02X (VI %d, HI %d, CE %d)", v.pendingIrq, v.pendingIrq & 1, v.pendingIrq >> 1 & 1, v.pendingIrq >> 2 & 1);
    r.row("status", "&%02X", v.readStatus());
    r.flag("system reset (P#7 SRS)", v.systemReset);
    r.row("GFX9000 output control (P#F)", "&%02X", v.outputControl);
    r.group("Pointers");
    r.row("VRAM write address (R#0-2)", "&%05X", v.vramWriteAddress());
    r.row("VRAM read address (R#3-5)", "&%05X", v.vramReadAddress());
    r.row("register select (P#4)", "%d", v.regSelect);
    r.row("command", "%s", v.engine.op < 0 ? "none" : V9990::commandName(v.engine.op));
    if (v.engine.op >= 0) r.row("command position", "x %d, y %d, done %d of %d x %d", v.engine.x, v.engine.y, v.engine.col, v.engine.nx, v.engine.ny);
    r.group("Ports");
    r.text("&FF60", "P#0 VRAM data");
    r.text("&FF61", "P#1 palette data");
    r.text("&FF62", "P#2 command data");
    r.text("&FF63", "P#3 register data");
    r.text("&FF64", "P#4 register select");
    r.text("&FF65 in", "P#5 status");
    r.text("&FF66", "P#6 interrupt flags");
    r.text("&FF67 out", "P#7 system control");
    r.text("&FF6F", "P#F the GFX9000's output control");
    r.group("Registers (R#)");
    for (int i = 0; i < 64; i++) { char n[8]; std::snprintf(n, sizeof n, "R#%d", i); r.text(n, debugByte(v.registers[(size_t)i])); }
    r.ram("VRAM", v.vram.data(), v.vram.size(), 0, v.vramWriteAddress());
    r.ram("palette (64 x R,G,B,-)", v.palette.data(), v.palette.size());
}

void reportPicoGx(PicoGX& p, DebugReport& r) {
    r.group("Cartridge");
    r.row("pages", "%d (%d KB)", (int)p.pages.size(), (int)p.pages.size() * 16);
    r.row("block on the bus", "%d", p.block);
    r.text("mode", p.mode == PicoGX::SAVE_READ ? "save read" : p.mode == PicoGX::SAVE_WRITE ? "save write" : "normal");
    r.row("save write pointer", "&%04X", p.writePos);
    r.text("save file", p.savePath.empty() ? "(none)" : p.savePath);
    r.row("saves written", "%d", p.savesWritten);
    r.text("last event", p.lastEvent);
    r.group("Menu");
    r.flag("menu running", p.menuActive);
    r.text("SD card", p.sdRoot);
    r.text("folder", p.menuDir);
    r.row("page of the listing", "%d (%d rows)", p.menuPage, (int)p.entries.size());
    r.ram("save (16K)", p.save.data(), p.save.size(), 0, p.writePos);
    for (size_t i = 0; i < p.pages.size(); i++)
        if (!p.pages[i].empty()) r.rom("page " + std::to_string(i), p.pages[i].data(), p.pages[i].size(), 0);
}

}   // namespace

std::vector<ExpansionPortWindow::Device> ExpansionPortWindow::fittedDevices() {
    std::vector<Device> d;
    GX4000* e = host.emu;
    if (!e) return d;
    if (e->m4 && e->m4->enabled) d.push_back({ "M4 Board", [e](DebugReport& r) { e->m4->debugReport(r); } });
    if (e->v9990 && e->v9990->enabled) d.push_back({ "GFX9000", [e](DebugReport& r) { reportV9990(*e->v9990, r); } });
    if (e->ultraboost && e->ultraboost->enabled) d.push_back({ "Ultraboost", [e](DebugReport& r) { e->ultraboost->debugReport(r); } });
    if (e->opl4 && e->opl4->enabled) d.push_back({ "OPL4", [e](DebugReport& r) { e->opl4->debugReport(r); } });
    if (e->playcity && e->playcity->enabled) d.push_back({ "PlayCity", [e](DebugReport& r) { e->playcity->debugReport(r); } });
    if (e->serial && e->serial->enabled) d.push_back({ "RS232C", [e](DebugReport& r) { reportRs232(*e->serial, r); } });
    if (e->speech && e->speech->kind != SpeechSynth::Kind::None) d.push_back({ "Speech", [e](DebugReport& r) { e->speech->debugReport(r); } });
    if (e->symbifaceMouse && e->symbifaceMouse->enabled) d.push_back({ "SYMBiFACE mouse", [e](DebugReport& r) { reportSymbifaceMouse(*e->symbifaceMouse, r); } });
    if (e->sf2Rtc && e->sf2Rtc->enabled) d.push_back({ "SYMBiFACE II clock", [e](DebugReport& r) { reportSf2Rtc(*e->sf2Rtc, r); } });
    if (e->sf3 && e->sf3->enabled) d.push_back({ "SYMBiFACE III", [e](DebugReport& r) { reportSf3(*e->sf3, r); } });
    if (e->ide && e->ide->enabled) d.push_back({ "IDE", [e](DebugReport& r) { e->ide->debugReport(r); } });
    for (int i = 0; i < 2; i++)
        if (e->albireo[i] && e->albireo[i]->enabled) d.push_back({ i ? "Albireo 2 (CH376)" : "Albireo (CH376)", [e, i](DebugReport& r) { e->albireo[i]->debugReport(r); } });
    if (e->albireoSerial && e->albireoSerial->enabled) d.push_back({ "Albireo serial", [e](DebugReport& r) { reportAlbireoSerial(*e->albireoSerial, r); } });
    if (e->hd20 && e->hd20->enabled()) d.push_back({ "HD20", [e](DebugReport& r) { e->hd20->debugReport(r); } });
    if (e->mouseIf.kind != MouseInterface::None) d.push_back({ "Mouse interface", [e](DebugReport& r) { reportMouseInterface(e->mouseIf, r); } });
    if (e->dandanator && e->dandanator->enabled) d.push_back({ "Dandanator", [e](DebugReport& r) { e->dandanator->debugReport(r); } });
    if (e->multiface && e->multiface->enabled) d.push_back({ "Multiface II", [e](DebugReport& r) { e->multiface->debugReport(r); } });
    if (e->dac && e->dac->mode != "none") d.push_back({ "Printer port", [e](DebugReport& r) { reportDac(*e->dac, r); } });
    if (host.picoGx && !host.picoGx->pages.empty()) {
        EmuHost* h = &host;
        d.push_back({ "PicoGX", [h](DebugReport& r) { reportPicoGx(*h->picoGx, r); } });
    }
    return d;
}

// A memory of a device in hex: 16 bytes a row, its text beside; a writable one is edited with a
// double click (hex, Enter for the next byte). The device's pointer into it is marked.
void ExpansionPortWindow::hexView(const DebugReport::Memory& m) {
    const uint8_t* bytes = m.bytes();
    const int size = (int)m.size;
    int digits = 4;
    while (digits < 8 && ((int64_t)m.base + size - 1) >> (digits * 4)) digits++;
    {
        FlowRow row;
        row.field(110, "##hexgoto");
        if (ImGui::InputTextWithHint("##hexgoto", "go to (hex)", hexGoto, sizeof hexGoto, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue)) {
            const long a = std::strtol(hexGoto, nullptr, 16) - (long)m.base;
            if (a >= 0 && a < size) { hexSelected = (int)a; hexScrollTo = true; }
        }
        if (m.mark >= 0 && m.mark < size && row.smallButton("To the pointer")) { hexSelected = m.mark; hexScrollTo = true; }
        if (hexSelected >= 0 && hexSelected < size) {
            char t[80];
            std::snprintf(t, sizeof t, "&%0*X = &%02X  %d", digits, (unsigned)(m.base + hexSelected), bytes[hexSelected], bytes[hexSelected]);
            row.textDisabled(t);
        }
        row.textDisabled(m.data ? "(double-click a byte to change it)" : "(read only)");
    }
    ImGui::BeginChild("##hex", ImVec2(0, 0), ImGuiChildFlags_Borders);
    const float rowH = ImGui::GetTextLineHeightWithSpacing();
    const float cellW = ImGui::CalcTextSize("00").x;
    if (hexScrollTo && hexSelected >= 0) { ImGui::SetScrollY((float)(hexSelected / 16) * rowH - rowH * 4); hexScrollTo = false; }
    ImGuiListClipper clip;
    clip.Begin((size + 15) / 16, rowH);
    while (clip.Step()) {
        for (int row = clip.DisplayStart; row < clip.DisplayEnd; row++) {
            const int base = row * 16;
            ImGui::TextDisabled("%0*X", digits, (unsigned)(m.base + base));
            for (int i = 0; i < 16 && base + i < size; i++) {
                const int a = base + i;
                ImGui::SameLine(0, i == 8 ? 12.0f : 6.0f);
                ImGui::PushID(a);
                if (hexEditing == a && m.data) {
                    ImGui::SetNextItemWidth(cellW + 6);
                    ImGui::SetKeyboardFocusHere();
                    if (ImGui::InputText("##e", hexEdit, 3, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                        if (hexEdit[0]) m.data[a] = (uint8_t)(std::strtol(hexEdit, nullptr, 16) & 0xff);
                        hexEditing = a + 1 < size ? a + 1 : -1;
                        hexSelected = a + 1;
                        if (a + 1 < size) std::snprintf(hexEdit, sizeof hexEdit, "%02X", m.data[a + 1]);
                    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) hexEditing = -1;
                } else {
                    const int v = bytes[a];
                    char t[4];
                    std::snprintf(t, sizeof t, "%02X", v);
                    const bool mark = a == m.mark;
                    if (mark) ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
                    else if (v == 0) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    if (ImGui::Selectable(t, hexSelected == a, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(cellW, 0))) {
                        hexSelected = a;
                        if (ImGui::IsMouseDoubleClicked(0) && m.data) { hexEditing = a; std::snprintf(hexEdit, sizeof hexEdit, "%02X", v); }
                    }
                    if (mark || v == 0) ImGui::PopStyleColor();
                    if (mark && ImGui::IsItemHovered()) ImGui::SetTooltip("The device's pointer into this memory");
                }
                ImGui::PopID();
            }
            char text[17];
            int n = 0;
            for (; n < 16 && base + n < size; n++) { const int v = bytes[base + n]; text[n] = (v >= 32 && v < 127) ? (char)v : '.'; }
            text[n] = 0;
            ImGui::SameLine(0, 12.0f);
            ImGui::TextDisabled("%s", text);
        }
    }
    ImGui::EndChild();
}

void ExpansionPortWindow::devicesTab() {
    const std::vector<Device> list = fittedDevices();
    if (list.empty()) { ImGui::TextDisabled("No expansion fitted (Machine > Expansions)."); return; }
    int shown = 0;
    for (int i = 0; i < (int)list.size(); i++) if (list[(size_t)i].name == deviceShown) shown = i;
    deviceShown = list[(size_t)shown].name;
    // the devices, one button each
    {
        FlowRow row;
        for (int i = 0; i < (int)list.size(); i++) {
            const bool on = i == shown;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (row.button(list[(size_t)i].name.c_str()) && !on) { deviceShown = list[(size_t)i].name; memoryShown = 0; hexSelected = -1; hexEditing = -1; }
            if (on) ImGui::PopStyleColor();
        }
    }
    DebugReport report;
    list[(size_t)shown].fill(report);
    // the values above, the memories below (when it has any)
    const float avail = ImGui::GetContentRegionAvail().y;
    const float top = report.memories.empty() ? avail : std::max(ImGui::GetTextLineHeightWithSpacing() * 6, avail * 0.5f);
    ImGui::BeginChild("##devvalues", ImVec2(0, top), ImGuiChildFlags_Borders);
    for (const DebugReport::Group& g : report.groups) {
        if (!ImGui::CollapsingHeader(g.title.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
        if (ImGui::BeginTable(g.title.c_str(), 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 14.0f);
            ImGui::TableSetupColumn("value");
            for (const DebugReport::Row& r : g.rows) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.name.c_str());
                ImGui::TableNextColumn(); ImGui::TextWrapped("%s", r.value.c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    if (report.memories.empty()) return;
    memoryShown = std::clamp(memoryShown, 0, (int)report.memories.size() - 1);
    const DebugReport::Memory& m = report.memories[(size_t)memoryShown];
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 26.0f));
    char now[160];
    std::snprintf(now, sizeof now, "%s  (%u bytes)", m.name.c_str(), (unsigned)m.size);
    if (ImGui::BeginCombo("##devmem", now, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < (int)report.memories.size(); i++) {
            char item[160];
            std::snprintf(item, sizeof item, "%s  (%u bytes%s)", report.memories[(size_t)i].name.c_str(), (unsigned)report.memories[(size_t)i].size,
                          report.memories[(size_t)i].data ? "" : ", read only");
            if (ImGui::Selectable(item, i == memoryShown)) { memoryShown = i; hexSelected = -1; hexEditing = -1; }
        }
        ImGui::EndCombo();
    }
    hexView(m);
}

} // namespace cpcse
