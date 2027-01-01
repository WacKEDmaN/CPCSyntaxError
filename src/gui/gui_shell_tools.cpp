// CPCSyntaxError: three shell tools (user 2026-11-17, "add em all").
//   The command palette (Ctrl+Shift+P): type part of a command, Enter runs it.
//   The screen to the clipboard (Ctrl+Shift+C): the CPC's picture as an image (Windows); on
//     other systems a PNG in the recordings folder, its path on the clipboard.
//   The keyboard shortcuts window (Help > Keyboard shortcuts): every key, by where it works.
#include "gui_shell.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>

#include <SDL.h>

#include "imgui.h"
#include "imgui_internal.h"   // GetKeyChordName, IsLRModKey (the shortcut editor)
#include "gui_assembler.h"
#include "gui_widgets.h"
#include "core/emulator.h"
#include "core/png.h"
#include "core/video.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace cpcse {

namespace {
std::string lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }
}

// ---------------------------------------------------------------- the screen to the clipboard
bool GuiShell::copyScreenToClipboard() {
    if (!host.booted() || !host.video || host.video->pixels.empty()) { host.status = "No picture to copy"; return false; }
    const int w = host.video->width, h = host.video->height;
    const std::vector<uint32_t>& px = host.video->pixels;     // 0xAABBGGRR
#ifdef _WIN32
    // CF_DIB: a BITMAPINFOHEADER, then 32-bit BGRX rows, bottom row first
    const size_t bytes = sizeof(BITMAPINFOHEADER) + (size_t)w * h * 4;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) { host.status = "Not copied: no memory for the picture"; return false; }
    auto* p = (uint8_t*)GlobalLock(mem);
    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(bih); bih.biWidth = w; bih.biHeight = h; bih.biPlanes = 1; bih.biBitCount = 32;
    bih.biCompression = BI_RGB; bih.biSizeImage = (DWORD)((size_t)w * h * 4);
    std::memcpy(p, &bih, sizeof(bih));
    uint8_t* d = p + sizeof(bih);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint32_t c = px[(size_t)(h - 1 - y) * w + x];
            *d++ = (uint8_t)(c >> 16); *d++ = (uint8_t)(c >> 8); *d++ = (uint8_t)c; *d++ = 0xff;
        }
    GlobalUnlock(mem);
    if (!OpenClipboard(nullptr)) { GlobalFree(mem); host.status = "Not copied: the clipboard is in use"; return false; }
    EmptyClipboard();
    const bool ok = SetClipboardData(CF_DIB, mem) != nullptr;
    CloseClipboard();
    if (!ok) { GlobalFree(mem); host.status = "Not copied: the clipboard refused the picture"; return false; }
    host.status = "The screen is on the clipboard (" + std::to_string(w) + " x " + std::to_string(h) + "): paste it";
    return true;
#else
    // no image clipboard SDL can reach here: a PNG file, and its path on the clipboard
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(host.recordDir), ec);
    char name[64];
    std::snprintf(name, sizeof name, "screen-%lld.png", (long long)std::time(nullptr));
    const std::string path = (std::filesystem::u8path(host.recordDir) / name).u8string();
    std::vector<uint8_t> rgb((size_t)w * h * 3);
    for (size_t i = 0; i < (size_t)w * h; i++) { rgb[i * 3] = (uint8_t)px[i]; rgb[i * 3 + 1] = (uint8_t)(px[i] >> 8); rgb[i * 3 + 2] = (uint8_t)(px[i] >> 16); }
    if (!writePng(path, rgb.data(), w, h)) { host.status = "Not copied: could not write " + path; return false; }
    SDL_SetClipboardText(path.c_str());
    host.status = "The screen is in " + path + " (its path is on the clipboard)";
    return true;
#endif
}

// ---------------------------------------------------------------- the command palette
std::vector<GuiShell::PaletteCommand> GuiShell::paletteCommands() {
    std::vector<PaletteCommand> c;
    auto add = [&](std::string name, std::string keys, std::function<void()> run) { c.push_back({ std::move(name), std::move(keys), std::move(run) }); };
    // the machine
    // (the keys shown are the ones in use: the user can change them)
    if (builtinKeys.empty()) builtinKeys = shortcutKeys();
    auto keyFor = [this](const char* id) {
        for (const ShortcutKey& k : builtinKeys) if (std::string(k.id) == id && chordOf(k)) return std::string(ImGui::GetKeyChordName(chordOf(k)));
        return std::string();
    };
    add("Machine: reset", keyFor("reset"), [this] { host.userReset(); });
    add("Machine: pause or run", keyFor("run_pause"), [this] { if (host.paused) debugger.run(); else debugger.pause(); });
    add("Machine: unlimited speed on or off", "", [this] { host.turbo = !host.turbo; });
    add("View: full screen", "F11", [this] { if (toggleFullscreen) toggleFullscreen(); });
    for (int i = 0; i < (int)host.models.size(); i++)
        if (host.models[(size_t)i].available) add("Machine: start a " + host.models[(size_t)i].label, "", [this, i] { host.bootModel(i); });
    for (const auto& prof : host.machineProfiles()) { const std::string p = prof.second; add("Machine profile: " + prof.first, "", [this, p] { host.openMachineProfile(p); }); }
    // media
    for (int d = 0; d < 2; d++) {
        const std::string drive(1, (char)('A' + d));
        add("Disc: insert into drive " + drive + "...", "", [this, d, drive] { browser.open("Insert disk " + drive, host.romDir, { ".dsk", ".edsk", ".hfe", ".ipf" }, [this, d](const std::string& p) { host.loadDiskFile(p, d); }); });
        add("Disc: eject drive " + drive, "", [this, d] { host.ejectDisk(d); });
    }
    for (int d = 0; d < 2; d++)
        for (int k = 0; k < DRIVE_KINDS; k++)
            add(std::string("Drive ") + (char)('A' + d) + ": " + DRIVE_TYPES[(size_t)k].label, "", [this, d, k] { host.driveKind[(size_t)d] = k; });
    for (int d = 0; d < 2; d++)
        add(std::string("Drive ") + (char)('A' + d) + ": the other side of the disc", "", [this, d] { int& s = host.driveSide[(size_t)d]; s = s == 1 ? -1 : 1; });
    add("Drives: swap A and B", "", [this] { host.driveSwap = !host.driveSwap; });
    add("Drives: Ready always on (3.5\" PC drive), on or off", "", [this] { host.driveReadyOn = !host.driveReadyOn; });
    add("Disc: turbo loading on or off", "", [this] { host.discTurbo = host.discTurbo > 1 ? 1 : EmuHost::TAPE_TURBO_UNLIMITED; });
    add("Disc: instant loading on or off", "", [this] { host.discInstantLoad = !host.discInstantLoad; host.applyTapeOptions(); });
    add("Tape: insert...", "", [this] { browser.open("Insert tape", host.romDir, { ".cdt", ".tzx", ".tap", ".wav" }, [this](const std::string& p) { host.loadTapeFile(p); }); });
    add("Tape: play", "", [this] { host.tapePlay(); });
    add("Tape: stop", "", [this] { host.tapeStop(); });
    add("Tape: rewind to the start", "", [this] { host.tapeRewind(); });
    add("Tape: turbo loading on or off", "", [this] { host.tapeTurbo = host.tapeTurbo > 1 ? 1 : EmuHost::TAPE_TURBO_UNLIMITED; });
    add("Cartridge: load...", "", [this] { browser.open("Load cartridge", host.romDir, { ".cpr", ".cro", ".xpr", ".bin" }, [this](const std::string& p) { host.loadCartridgeFile(p); }); });
    add("Cartridge: reload the file and reset", "", [this] { host.reloadCartridge(); });
    add("Cartridge: reload the file at each reset, on or off", "", [this] { host.cartReloadOnReset = !host.cartReloadOnReset; });
    add("Snapshot: load...", "", [this] { browser.open("Load snapshot", host.romDir, { ".sna" }, [this](const std::string& p) { host.loadSnapshot(p); }); });
    add("Snapshot: save...", "", [this] { saver.open("Save snapshot", host.romDir, "snapshot.sna", [this](const std::string& p) { host.saveSnapshot(p); }); });
    for (int s = 1; s <= EmuHost::SLOT_COUNT; s++) {
        add("Quick save to slot " + std::to_string(s), "Ctrl+Shift+" + std::to_string(s), [this, s] { host.saveSlot(s); });
        add("Quick load slot " + std::to_string(s), "Ctrl+" + std::to_string(s), [this, s] { host.loadSlot(s); });
    }
    add("Screen: copy to the clipboard", "Ctrl+Shift+C", [this] { copyScreenToClipboard(); });
    add("Screen: save a screenshot...", "", [this] { saver.open("Save screenshot", host.romDir, "screenshot.bmp", [this](const std::string& p) { host.saveScreenshotBmp(p); }); });
    // the debugger
    add("Debugger: step into", "F7", [this] { debugger.stepInto(); });
    add("Debugger: step over", "F8", [this] { debugger.stepOver(); });
    add("Debugger: step out", "Shift+F8", [this] { debugger.stepOut(); });
    add("Debugger: export the disassembly as .asm...", "", [this] {
        panelOpen("Debugger") = true;
        focusWindowNextFrame = "Debugger";
        std::snprintf(exportFrom, sizeof exportFrom, "%04X", disasmTop & 0xffff);
        std::snprintf(exportTo, sizeof exportTo, "%04X", (disasmTop + 0xff) & 0xffff);
        exportOpen = true;
    });
    add("Debugger: watches (add a watch)", "", [this] { panelOpen("Watches") = true; focusWindowNextFrame = "Watches"; });
    add("Memory: search for bytes, text or a word", "", [this] { panelOpen("Memory") = true; focusWindowNextFrame = "Memory"; memTabRequest = 2; });
    add("PSG: channel scopes and mute", "", [this] { panelOpen("Chips") = true; focusWindowNextFrame = "Chips"; });
    add("Assembler: find", "Ctrl+F", [this] { panelOpen("Assembler") = true; focusWindowNextFrame = "Assembler"; assembler->openFind(false); });
    add("Assembler: find and replace", "Ctrl+H", [this] { panelOpen("Assembler") = true; focusWindowNextFrame = "Assembler"; assembler->openFind(true); });
    add("Assembler: assemble", "F9", [this] { panelOpen("Assembler") = true; assembler->assemble(false); });
    add("Assembler: assemble and run", "Ctrl+F9", [this] { panelOpen("Assembler") = true; assembler->assemble(true); });
    // every window
    for (const Panel& p : panels) {
        const char* t = p.title;
        add(std::string("Window: ") + t, "", [this, t] { panelOpen(t) = true; focusWindowNextFrame = t; });
    }
    add("Window: all settings", "", [this] { openAllSettings(); });
    add("Help: keyboard shortcuts", "", [this] { showShortcuts = true; });
    add("Help: look for updates", "", [this] { checkForUpdates(); });
    add("Help: about CPCSyntaxError", "", [this] { showAbout = true; });
    for (PaletteCommand& pc : c)                  // a key the user gave a command
        if (auto it = commandChords.find(pc.name); it != commandChords.end() && it->second) pc.keys = ImGui::GetKeyChordName(it->second);
    return c;
}

// A command matches when each word typed is in its name (or its keys), in any order.
static bool paletteMatches(const std::string& name, const std::string& keys, const std::string& filter) {
    const std::string n = lower(name + " " + keys);
    std::istringstream words(lower(filter));
    for (std::string w; words >> w;) if (n.find(w) == std::string::npos) return false;
    return true;
}

void GuiShell::commandPalette() {
    if (!paletteOpen) return;
    const char* id = "##commandpalette";
    if (!ImGui::IsPopupOpen(id)) {
        ImGui::OpenPopup(id);
        paletteFilter[0] = 0;
        paletteSelected = 0;
        paletteList = paletteCommands();
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float width = std::min(620.0f * uiScale, vp->WorkSize.x - 40.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + (vp->WorkSize.x - width) * 0.5f, vp->WorkPos.y + 40.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, 0), ImGuiCond_Always);
    int run = -1;
    if (ImGui::BeginPopup(id, ImGuiWindowFlags_NoMove)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##paletteinput", "a command: type part of its name (Enter runs it, Esc closes)", paletteFilter, sizeof(paletteFilter)))
            paletteSelected = 0;
        std::vector<int> shown;
        for (int i = 0; i < (int)paletteList.size(); i++) if (paletteMatches(paletteList[(size_t)i].name, paletteList[(size_t)i].keys, paletteFilter)) shown.push_back(i);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) paletteSelected = std::min(paletteSelected + 1, (int)shown.size() - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) paletteSelected = std::max(paletteSelected - 1, 0);
        paletteSelected = std::clamp(paletteSelected, 0, std::max(0, (int)shown.size() - 1));
        if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) if (!shown.empty()) run = shown[(size_t)paletteSelected];
        const float rows = std::min(14.0f, (float)std::max<size_t>(1, shown.size()));
        ImGui::BeginChild("##palettelist", ImVec2(0, rows * ImGui::GetTextLineHeightWithSpacing() + 8));
        for (int k = 0; k < (int)shown.size(); k++) {
            const PaletteCommand& pc = paletteList[(size_t)shown[(size_t)k]];
            ImGui::PushID(k);
            if (ImGui::Selectable(pc.name.c_str(), k == paletteSelected)) run = shown[(size_t)k];
            if (k == paletteSelected && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow))) ImGui::SetScrollHereY();
            if (!pc.keys.empty()) {
                ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(pc.keys.c_str()).x);
                ImGui::TextDisabled("%s", pc.keys.c_str());
            }
            ImGui::PopID();
        }
        if (shown.empty()) ImGui::TextDisabled("No command has those words.");
        ImGui::EndChild();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        if (run >= 0) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!ImGui::IsPopupOpen(id)) paletteOpen = false;      // closed: Esc, a click outside, or a command
    if (run >= 0 && run < (int)paletteList.size()) {
        const std::function<void()> f = paletteList[(size_t)run].run;   // (the list may change in it)
        host.status = "Command: " + paletteList[(size_t)run].name;
        f();
    }
}

// ---------------------------------------------------------------- the keys you can change
std::vector<GuiShell::ShortcutKey> GuiShell::shortcutKeys() {
    auto runPause = [this] { if (host.paused) debugger.run(); else debugger.pause(); };
    return {
        { "reset", "Machine: reset", ImGuiMod_Ctrl | ImGuiKey_R, false, false, [this] { host.userReset(); } },
        // F5 works everywhere: in full screen and from a text box too (user 2026-12-05). The
        // CPC's own f5 key is then the keypad's 5, or give "Run or pause" another key.
        { "run_pause", "Debugger: run or pause", ImGuiKey_F5, false, false, runPause },
        { "pause_run", "Debugger: pause or run (a second key)", ImGuiMod_Ctrl | ImGuiKey_P, false, false, runPause },
        { "step_into", "Debugger: step into", ImGuiKey_F7, true, true, [this] { debugger.stepInto(); } },
        { "step_over", "Debugger: step over", ImGuiKey_F8, true, true, [this] { debugger.stepOver(); } },
        { "step_out", "Debugger: step out", ImGuiMod_Shift | ImGuiKey_F8, true, false, [this] { debugger.stepOut(); } },
        { "step_back", "Debugger: step back (timeline on)", ImGuiMod_Shift | ImGuiKey_F7, true, true, [this] {
              if (!host.timelineEnabled) return;
              if (!host.paused) debugger.pause();
              host.timelineStepBack();
              host.breakReason = host.timelineMessage; } },
        { "run_back", "Debugger: run back to the last stop (timeline on)", ImGuiMod_Shift | ImGuiKey_F5, true, false, [this] {
              if (!host.timelineEnabled) return;
              if (!host.paused) debugger.pause();
              host.timelineRunBack();
              host.breakReason = host.timelineMessage; } },
        { "rewind", "Timeline: rewind a second", ImGuiMod_Ctrl | ImGuiKey_LeftArrow, false, true, [this] {
              if (!host.timelineEnabled) return;
              host.timelineRewind(1.0);
              host.status = host.timelineMessage; } },
        { "timing_zero", "Debugger: zero the T / NOP count", 0, false, false, [this] {
              if (host.emu) timingZero = host.emu->machineCycles; } },
        { "palette", "The command palette", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P, false, false, [this] { paletteOpen = true; } },
        { "copy_screen", "Copy the screen to the clipboard", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_C, false, false, [this] { copyScreenToClipboard(); } },
    };
}

int GuiShell::chordOf(const ShortcutKey& k) const {
    auto it = keyChords.find(k.id);
    return it != keyChords.end() ? it->second : k.defaultChord;
}

bool GuiShell::shortcutTakesKey(int chord) const {
    if (!keyCapture.empty()) return true;                 // the key being set
    if ((chord & ~ImGuiMod_Mask_) == ImGuiKey_None) return false;
    for (const ShortcutKey& k : builtinKeys)
        if (chordOf(k) == chord && (!k.debuggerOnly || debuggerKeysNow())) return true;
    for (const auto& [name, c] : commandChords) if (c == chord) return true;
    return false;
}

// The keys, each with its command: Set (the next key pressed, with its Ctrl / Shift / Alt),
// Clear, and Default. One key, one command: a key given to another takes it from the first.
void GuiShell::shortcutEditor() {
    if (builtinKeys.empty()) builtinKeys = shortcutKeys();
    // the key being set: the next key pressed (Esc: no change)
    if (!keyCapture.empty()) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) keyCapture.clear();
        else
            for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END && !keyCapture.empty(); key++) {
                if (ImGui::IsLRModKey((ImGuiKey)key) || key == ImGuiKey_ReservedForModCtrl || key == ImGuiKey_ReservedForModShift ||
                    key == ImGuiKey_ReservedForModAlt || key == ImGuiKey_ReservedForModSuper) continue;
                if (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY) continue;
                if (key >= ImGuiKey_GamepadStart && key <= ImGuiKey_GamepadRStickDown) continue;
                if (!ImGui::IsKeyPressed((ImGuiKey)key, false)) continue;
                const ImGuiIO& io = ImGui::GetIO();
                const int chord = key | (io.KeyCtrl ? ImGuiMod_Ctrl : 0) | (io.KeyShift ? ImGuiMod_Shift : 0) |
                                  (io.KeyAlt ? ImGuiMod_Alt : 0) | (io.KeySuper ? ImGuiMod_Super : 0);
                // the key leaves the command that had it
                for (const ShortcutKey& k : builtinKeys) if (chordOf(k) == chord) keyChords[k.id] = 0;
                for (auto it = commandChords.begin(); it != commandChords.end();) it = it->second == chord ? commandChords.erase(it) : std::next(it);
                if (keyCapture.rfind("key.", 0) == 0) keyChords[keyCapture.substr(4)] = chord;
                else commandChords[keyCapture.substr(7)] = chord;
                keyCapture.clear();
            }
    }
    auto keyName = [](int chord) { return chord ? std::string(ImGui::GetKeyChordName(chord)) : std::string("(none)"); };
    textWrappedDisabled("Set, then press the key (with Ctrl, Shift or Alt if you want them). Esc: no change. A key that is a "
                        "shortcut does not go to the CPC. Any command of the command palette can have a key too.");
    ImGui::SetNextItemWidth(std::min(320.0f, ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##keyfilter", "find a command", shortcutFilter, sizeof shortcutFilter);
    auto matches = [&](const std::string& name) {
        if (!shortcutFilter[0]) return true;
        std::string a = name, b = shortcutFilter;
        for (char& c : a) c = (char)std::tolower((unsigned char)c);
        for (char& c : b) c = (char)std::tolower((unsigned char)c);
        return a.find(b) != std::string::npos;
    };
    auto row = [&](const std::string& captureId, const std::string& label, int chord, int def, const std::function<void(int)>& setChord) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted(label.c_str());
        ImGui::TableNextColumn();
        if (keyCapture == captureId) ImGui::TextColored(kWarn, "press a key...");
        else if (chord) ImGui::TextColored(kAccent, "%s", keyName(chord).c_str());
        else ImGui::TextDisabled("(none)");
        ImGui::TableNextColumn();
        ImGui::PushID(captureId.c_str());
        if (ImGui::SmallButton("Set")) keyCapture = captureId;
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) setChord(0);
        if (def) {
            ImGui::SameLine();
            ImGui::BeginDisabled(chord == def);
            if (ImGui::SmallButton("Default")) setChord(def);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", keyName(def).c_str());
        }
        ImGui::PopID();
    };
    if (ImGui::BeginTable("##keys", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY,
                          ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 14))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Command");
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Ctrl+Shift+Alt+PageDown").x);
        ImGui::TableSetupColumn("##do", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Set Clear Default").x + 24);
        ImGui::TableHeadersRow();
        for (const ShortcutKey& k : builtinKeys) {
            if (!matches(k.label)) continue;
            const std::string id = k.id;
            row("key." + id, k.label, chordOf(k), k.defaultChord, [this, id](int c) { keyChords[id] = c; });
        }
        for (const PaletteCommand& c : paletteCommands()) {
            if (!matches(c.name)) continue;
            // the palette's own entries for the built-in keys are those above
            if (c.name == "Machine: reset" || c.name == "Machine: pause or run") continue;
            auto it = commandChords.find(c.name);
            const std::string name = c.name;
            row("keycmd." + name, name, it != commandChords.end() ? it->second : 0, 0, [this, name](int ch) {
                if (ch) commandChords[name] = ch; else commandChords.erase(name); });
        }
        ImGui::EndTable();
    }
}

// ---------------------------------------------------------------- the keyboard shortcuts
void GuiShell::windowShortcuts() {
    if (!showShortcuts) return;
    ImGui::SetNextWindowSize(ImVec2(560 * uiScale, 560 * uiScale), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Keyboard shortcuts", &showShortcuts, ImGuiWindowFlags_NoDocking)) { ImGui::End(); return; }
    {
    WrapText wrapText;                         // (ends with this block, before the window does)
    struct Key { const char* keys; const char* what; };
    auto table = [&](const char* heading, const char* note, std::initializer_list<Key> keys) {
        sectionHeading(heading);
        if (note) textWrappedDisabled("%s", note);
        if (ImGui::BeginTable(heading, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Ctrl+Shift+1..9  ").x);
            ImGui::TableSetupColumn("what");
            for (const Key& k : keys) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextColored(kAccent, "%s", k.keys);
                ImGui::TableNextColumn(); ImGui::TextWrapped("%s", k.what);
            }
            ImGui::EndTable();
        }
    };
    if (builtinKeys.empty()) builtinKeys = shortcutKeys();
    sectionHeading("CHANGE THE KEYS");
    shortcutEditor();
    // the keys in use now, from the list above
    auto current = [&](bool debuggerOnly) {
        std::vector<std::pair<std::string, std::string>> rows;
        for (const ShortcutKey& k : builtinKeys)
            if (k.debuggerOnly == debuggerOnly && chordOf(k)) rows.push_back({ ImGui::GetKeyChordName(chordOf(k)), k.label });
        if (!debuggerOnly)
            for (const auto& [name, chord] : commandChords) rows.push_back({ ImGui::GetKeyChordName(chord), name });
        return rows;
    };
    auto dynamicTable = [&](const char* heading, const char* note, const std::vector<std::pair<std::string, std::string>>& rows,
                            std::initializer_list<Key> fixed) {
        sectionHeading(heading);
        if (note) textWrappedDisabled("%s", note);
        if (ImGui::BeginTable(heading, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Ctrl+Shift+1..9  ").x);
            ImGui::TableSetupColumn("what");
            for (const auto& r : rows) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextColored(kAccent, "%s", r.first.c_str());
                ImGui::TableNextColumn(); ImGui::TextWrapped("%s", r.second.c_str());
            }
            for (const Key& k : fixed) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextColored(kAccent, "%s", k.keys);
                ImGui::TableNextColumn(); ImGui::TextWrapped("%s", k.what);
            }
            ImGui::EndTable();
        }
    };
    dynamicTable("EVERYWHERE", "Keys go to the CPC, except these, and except while a debugger, assembler or other tool window has the focus.",
                 current(false), {
        { "F11", "full screen (or double-click the screen)" },
        { "F12", "let the mouse go (when the CPC has it: a SYMBiFACE or mouse interface)" },
        { "F10", "the Multiface II's STOP button (when it is fitted)" },
        { "Ctrl+1..9", "load quick save slot 1 to 9" },
        { "Ctrl+Shift+1..9", "save to quick save slot 1 to 9" },
    });
    dynamicTable("DEBUGGER", "In a debugger window, or while the machine is paused.", current(true), {});
    table("ASSEMBLER AND C", nullptr, {
        { "F9", "assemble (or build) into the machine's memory" }, { "Ctrl+F9", "assemble (or build) and run" },
        { "Ctrl+F10", "run to the cursor's line" }, { "F10 / F11", "C: next line over / into calls" }, { "Shift+F11", "C: run until the function returns" },
        { "Ctrl+S / Ctrl+Shift+S", "save / save as" }, { "Ctrl+O", "open" },
        { "Ctrl+Z", "undo" }, { "Ctrl+Y or Ctrl+Shift+Z", "redo" },
        { "Ctrl+F", "find (the selected word goes in the box)" }, { "Ctrl+H", "find and replace" },
        { "F3 / Shift+F3", "the next / the match before (Enter / Shift+Enter in the box too; Esc closes it)" },
        { "F12 or Ctrl+click", "go to the definition of the name under the cursor (the Labels tab lists them)" },
        { "Ctrl+/", "a comment on or off for the selected lines (; or //)" },
        { "Tab / Shift+Tab", "move the selected lines in / out (Shift+Tab: also the cursor's line)" },
    });
    table("GRAPHICS FINDER", nullptr, {
        { "Left drag", "draw with the chosen pen and tool: Pen, Line, Box, Filled box, Fill (Draw on)" },
        { "Right click", "take the pen of a pixel" }, { "Right click a pen", "change its ink" },
        { "Ctrl+Z / Ctrl+Y", "undo / redo a stroke, a shape, a fill, a paste or an import" },
        { "Mouse wheel", "move a row of tiles (Shift: a byte; Ctrl: zoom)" },
    });
    table("BASIC", nullptr, { { "Ctrl+F / Ctrl+H", "find / find and replace" }, { "F3 / Shift+F3", "the next / the match before" } });
    }
    ImGui::End();
}

} // namespace cpcse
