// CPCSyntaxError GUI — the CRO window: a selector for the groups of the CRO in the machine, and
// an editor and builder of CRO files (core/cpr_loader.h: parseCro, serializeCro).
//
// A CRO (github.com/Logon-System/CRO-Format) is a RIFF file of groups (GRRO), each a number
// (GNUM), a label (GLBL), an address mask (GMSK) and ROMs, each with a name (RID), a type
// (RTYP: 0 low, 1 high, 2 bankable, 3 Multiface II), a logical number (RLOG: the upper ROM
// number for a high ROM), a physical number (RPHY: the page for a bankable one) and its bytes.
// A group of bankable ROMs is a Plus cartridge; a group of low and high ROMs is a CPC's ROM set.
#include "gui_shell.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>

#include "core/dskfs.h"

namespace cpcse {

namespace {
const char* kRomTypes[] = { "Low (the OS)", "High (upper ROM)", "Bankable (cartridge page)", "Multiface II" };
const char* kShortTypes[] = { "low", "high", "page", "MF2" };
// Logon-System's CRO manager offers these masks
const uint32_t kMasks[] = { 0xffffffff, 0x3fff, 0x7fff, 0xffff, 0x1ffff, 0x3ffff, 0x7ffff, 0xfffff, 0x1fffff, 0x3fffff };
const char* kMaskNames[] = { "&FFFFFFFF (none)", "&00003FFF (16K)", "&00007FFF (32K)", "&0000FFFF (64K)",
                             "&0001FFFF (128K)", "&0003FFFF (256K)", "&0007FFFF (512K)", "&000FFFFF (1M)", "&001FFFFF (2M)", "&003FFFFF (4M)" };

bool readAll(const std::string& path, Bytes& out) {
    bool ok = false;
    out = EmuHost::readFile(path, ok);
    return ok;
}
std::string stem(const std::string& path) { return std::filesystem::u8path(path).stem().u8string(); }
std::string fileName(const std::string& path) { return std::filesystem::u8path(path).filename().u8string(); }

// The CRO editor's GTGT, wide pages, upper ROMs and kept chunks: from TRONIC GPA (v0.18.0).
uint32_t nextGroupNumber(const std::vector<CroGroup>& groups) {
    std::set<uint32_t> numbers;
    for (const CroGroup& g : groups) numbers.insert(g.number);
    uint32_t n = numbers.empty() ? 0 : *numbers.rbegin() + 1;
    while (numbers.count(n)) ++n;
    return n;
}

// A list of `count` lines (up to 6 shown) in a child window with a frame: a long line scrolls
// in it, not across the window. EndChild() follows, whatever this returns.
bool listBox(const char* id, size_t count) {
    const float lines = (float)std::clamp<size_t>(count, 1, 6);
    return ImGui::BeginChild(id, ImVec2(0, lines * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y * 2),
                             ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
}
// A field's label on its own line, the field the window's width under it.
void fieldLabel(const char* label) {
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
}
}

void GuiShell::croOpen(const std::string& path) {
    Bytes data;
    if (!readAll(path, data)) { cro.message = "Could not read " + path; return; }
    try {
        cro.groups = parseCro(data, &cro.rootExtraChunks);
        cro.path = path;
        cro.group = cro.groups.empty() ? -1 : 0;
        cro.rom = -1;
        cro.dirty = false;
        cro.message = "Opened " + fileName(path);
    } catch (const std::exception& ex) { cro.message = std::string("Not a CRO file: ") + ex.what(); }
}

void GuiShell::croSave(const std::string& path) {
    Bytes data;
    try { data = serializeCro(cro.groups, cro.rootExtraChunks); }
    catch (const std::exception& ex) { cro.message = ex.what(); return; }
    std::string why;
    if (!writeFileSafely(path, data.data(), data.size(), &why)) { cro.message = why; return; }
    cro.path = path;
    cro.dirty = false;
    cro.message = "Saved " + fileName(path) + " (" + std::to_string(data.size()) + " bytes)";
}

// A ROM file into the group: a cartridge group gets it as pages (16K each, on the next free
// pages); a CPC group gets it as a high ROM on the lowest free upper ROM number.
void GuiShell::croAddRomFile(const std::string& path, bool cartridgePages) {
    if (cro.group < 0 || cro.group >= (int)cro.groups.size()) return;
    Bytes data;
    if (!readAll(path, data) || data.empty()) { cro.message = "Could not read " + path; return; }
    if (hasAmsdosHeader(data)) data.erase(data.begin(), data.begin() + 128);   // a ROM saved from a CPC
    CroGroup& g = cro.groups[(size_t)cro.group];
    const std::string name = stem(path).substr(0, 16);   // Logon-System's manager keeps 16 characters
    const bool cartridge = g.hasBankable();
    if (cartridgePages) {
        const unsigned capacity = host.croWideRom ? 256 : BANK_COUNT;
        std::vector<bool> used(capacity, false);
        unsigned previousSize = 0;
        bool hasExpansion = false;
        for (const CroRom& r : g.roms) {
            if (r.type == CRO_ROM_MF2) continue;
            if (r.type == CRO_ROM_HIGH && r.physical >= BANK_COUNT) hasExpansion = true;
            if (r.physical < capacity) {
                used[r.physical] = true;
                previousSize = std::max(previousSize, r.physical + 1);
            }
        }
        const size_t pageCount = (data.size() + BANK_SIZE - 1) / BANK_SIZE;
        if (pageCount > static_cast<size_t>(std::count(used.begin(), used.end(), false))) {
            cro.message = "This ROM does not fit in the group's free cartridge pages.";
            return;
        }
        if (!g.needsWide() && hasExpansion && pageCount > static_cast<size_t>(std::count(used.begin(), used.begin() + BANK_COUNT, false))) {
            cro.message = "This group uses expansion ROM slots. Add the wide cartridge to a separate group.";
            return;
        }
        const bool chipMask = g.mask == croMaskForPages(previousSize);
        unsigned newSize = previousSize;
        int added = 0;
        for (size_t at = 0; at < data.size(); at += 16384) {
            unsigned page = 0;
            while (used[page]) ++page;
            used[page] = true;
            newSize = std::max(newSize, page + 1);
            CroRom r;
            r.id = (data.size() > 16384 ? name.substr(0, 13) + "+" + std::to_string(at / 16384) : name);
            r.type = CRO_ROM_BANKABLE;
            r.physical = (uint32_t)page;
            r.logical = page >= BANK_COUNT ? page : page == 3 ? 7 : 1;
            r.data.assign(data.begin() + (long)at, data.begin() + (long)std::min(data.size(), at + 16384));
            g.roms.push_back(std::move(r));
            added++;
        }
        if (chipMask) g.mask = croMaskForPages(newSize);
        cro.message = "Added " + name + " as " + std::to_string(added) + " cartridge page(s)";
    } else {
        if (data.size() > BANK_SIZE) { cro.message = "An upper ROM holds up to 16 KiB."; return; }
        const int slots = cartridge ? 128 : 256;
        std::vector<bool> used(slots, false);
        std::set<uint32_t> physicalPages;
        for (const CroRom& r : g.roms) {
            physicalPages.insert(r.physical);
            if (r.type == CRO_ROM_HIGH && (!cartridge || r.physical >= BANK_COUNT) && r.logical < (uint32_t)slots)
                used[r.logical] = true;
        }
        int number = 1;
        while (number < slots && used[number]) ++number;
        if (number == slots) {
            if (used[0]) { cro.message = "All upper ROM numbers are in use."; return; }
            number = 0;
        }
        CroRom r;
        r.id = name;
        r.type = CRO_ROM_HIGH;
        r.logical = (uint32_t)number;
        if (cartridge) {
            r.physical = BANK_COUNT;
            while (physicalPages.count(r.physical)) ++r.physical;
        }
        r.data = std::move(data);
        g.roms.push_back(std::move(r));
        cro.message = "Added " + name + " as upper ROM " + std::to_string(number);
    }
    cro.rom = (int)g.roms.size() - 1;
    cro.dirty = true;
}

// A cartridge (CPR or raw) as a new group: its pages, a mask that repeats them as the chip would.
void GuiShell::croImportCartridge(const std::string& path) {
    Bytes data;
    if (!readAll(path, data)) { cro.message = "Could not read " + path; return; }
    try {
        CroGroup g;
        g.roms = croRomsFromCartridge(data);
        uint32_t top = 0;
        for (const CroRom& r : g.roms) top = std::max(top, r.physical);
        g.mask = croMaskForPages((int)top + 1);
        g.label = fileName(path);
        const uint32_t number = nextGroupNumber(cro.groups);
        g.number = number;
        cro.groups.push_back(std::move(g));
        cro.group = (int)cro.groups.size() - 1;
        cro.rom = -1;
        cro.dirty = true;
        cro.message = "Imported " + fileName(path) + " as group " + std::to_string(number);
    } catch (const std::exception& ex) { cro.message = ex.what(); }
}

// Runs a group of what the editor holds, saved or not.
void GuiShell::croRun(int index) {
    if (index < 0 || index >= (int)cro.groups.size()) return;
    host.croGroup = cro.groups[(size_t)index].number;
    const std::string path = cro.dirty ? std::string() : cro.path;   // the file on disc only when it is what is here
    host.croGroupPath = path;
    try { host.loadCartridgeData(serializeCro(cro.groups, cro.rootExtraChunks), path); }
    catch (const std::exception& ex) { cro.message = ex.what(); return; }
    cro.message = host.status;
}

void GuiShell::windowCroEditor() {
    bool& open = panelOpen("CRO editor");
    if (!open) return;
    if (!ImGui::Begin("CRO editor", &open)) { ImGui::End(); return; }
    croEditorBody();
    ImGui::End();
}

void GuiShell::croEditorBody() {
    WrapText wrapText;

    // ---- the selector: the groups of the CRO in the machine
    sectionHeading("In the machine");
    if (host.croGroupLabels.empty()) ImGui::TextDisabled("No CRO is loaded (Media: cartridge, a .cro file).");
    else {
        if (listBox("##running", host.croGroupLabels.size())) {
            for (size_t i = 0; i < host.croGroupLabels.size() && i < host.croGroupNumbers.size(); i++) {
                const bool now = host.croCurrentGroup == host.croGroupNumbers[i];
                if (ImGui::Selectable((host.croGroupLabels[i] + (now ? "  (running)" : "") + "##run" + std::to_string(i)).c_str(), now) && !now)
                    host.loadCroGroup(host.croGroupNumbers[i]);
            }
        }
        ImGui::EndChild();
        if (!host.cartPath.empty() && FlowRow().smallButton("Edit this file")) croOpen(host.cartPath);
    }

    // ---- the file
    sectionHeading("Editor");
    {
        FlowRow row;
        if (row.smallButton("New")) { cro = CroEditor{}; cro.groups.push_back(CroGroup{}); cro.groups[0].label = "Group 0"; cro.group = 0; cro.dirty = true; }
        if (row.smallButton("Open...")) browser.open("Open a CRO", host.mediaDir, { ".cro" }, [this](const std::string& p) { croOpen(p); });
        ImGui::BeginDisabled(cro.groups.empty());
        bool saveAs = false;
        if (row.smallButton("Save")) { if (cro.path.empty()) saveAs = true; else croSave(cro.path); }
        if (row.smallButton("Save as...") || saveAs)
            saver.open("Save the CRO", cro.path.empty() ? host.mediaDir : std::filesystem::u8path(cro.path).parent_path().u8string(),
                       cro.path.empty() ? "new.cro" : fileName(cro.path), [this](const std::string& p) { croSave(p); });
        ImGui::EndDisabled();
    }
    if (cro.path.empty() && !cro.groups.empty()) ImGui::TextDisabled("Not saved yet: Save as... names it.");
    else if (!cro.path.empty()) ImGui::TextDisabled("%s%s", fileName(cro.path).c_str(), cro.dirty ? "  (changed)" : "");

    // ---- groups
    ImGui::TextUnformatted("Groups");
    if (listBox("##groups", cro.groups.size())) {
        for (size_t i = 0; i < cro.groups.size(); i++) {
            const CroGroup& g = cro.groups[i];
            char line[160];
            std::snprintf(line, sizeof line, "%u: %s  (%zu ROM%s, %s)##grp%zu", g.number, g.label.empty() ? "(no label)" : g.label.c_str(),
                          g.roms.size(), g.roms.size() == 1 ? "" : "s", g.hasBankable() ? "cartridge" : "CPC ROMs", i);
            if (ImGui::Selectable(line, cro.group == (int)i)) { cro.group = (int)i; cro.rom = -1; }
        }
    }
    ImGui::EndChild();
    {
        FlowRow row;
        if (row.smallButton("Add group")) {
            CroGroup g;
            g.number = nextGroupNumber(cro.groups);
            g.label = "Group " + std::to_string(g.number);
            cro.groups.push_back(g);
            cro.group = (int)cro.groups.size() - 1; cro.rom = -1; cro.dirty = true;
        }
        if (row.smallButton("Import a cartridge..."))
            browser.open("Import a cartridge as a group", host.mediaDir, { ".cpr", ".bin" }, [this](const std::string& p) { croImportCartridge(p); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A CPR (its pages) or a raw cartridge image, as a new group");
        const bool sel = cro.group >= 0 && cro.group < (int)cro.groups.size();
        ImGui::BeginDisabled(!sel);
        if (row.smallButton("Remove##grp") && sel) { cro.groups.erase(cro.groups.begin() + cro.group); cro.group = std::min(cro.group, (int)cro.groups.size() - 1); cro.rom = -1; cro.dirty = true; }
        if (row.smallButton("Up##grp") && sel && cro.group > 0) { std::swap(cro.groups[(size_t)cro.group], cro.groups[(size_t)cro.group - 1]); cro.group--; cro.dirty = true; }
        if (row.smallButton("Down##grp") && sel && cro.group + 1 < (int)cro.groups.size()) { std::swap(cro.groups[(size_t)cro.group], cro.groups[(size_t)cro.group + 1]); cro.group++; cro.dirty = true; }
        if (row.smallButton("Run##grp") && sel) croRun(cro.group);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("This group in the machine now (what is here, saved or not)");
        ImGui::EndDisabled();
    }

    if (cro.group >= 0 && cro.group < (int)cro.groups.size()) {
        CroGroup& g = cro.groups[(size_t)cro.group];
        ImGui::Separator();
        fieldLabel("Number (GNUM)");
        if (ImGui::InputScalar("##gnum", ImGuiDataType_U32, &g.number)) cro.dirty = true;
        char label[128];
        std::snprintf(label, sizeof label, "%s", g.label.c_str());
        fieldLabel("Label (GLBL)");
        if (ImGui::InputText("##glbl", label, sizeof label)) { g.label = label; cro.dirty = true; }
        int maskIndex = -1;
        for (size_t k = 0; k < std::size(kMasks); k++) if (kMasks[k] == g.mask) maskIndex = (int)k;
        char other[32];
        std::snprintf(other, sizeof other, "&%08X", g.mask);
        fieldLabel("Mask (GMSK)");
        if (ImGui::BeginCombo("##gmsk", maskIndex >= 0 ? kMaskNames[maskIndex] : other)) {
            for (size_t k = 0; k < std::size(kMasks); k++) if (ImGui::Selectable(kMaskNames[k], (int)k == maskIndex)) { g.mask = kMasks[k]; cro.dirty = true; }
            if (ImGui::InputScalar("Custom", ImGuiDataType_U32, &g.mask, nullptr, nullptr, "%08X", ImGuiInputTextFlags_CharsHexadecimal)) cro.dirty = true;
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The cartridge address is ANDed with it: a 64K cartridge with &FFFF repeats\nthrough the 512K, as its ROM chip does; with &FFFFFFFF the pages past it read 0");
        fieldLabel("Target machines (GTGT, experimental)");
        if (ImGui::BeginCombo("##gtgt", g.machineHint ? "Selected models" : "Unspecified")) {
            static const char* models[] = { "CPC 464", "CPC 664", "CPC 6128", nullptr, "CPC 6128 Plus", "CPC 464 Plus", "GX4000" };
            for (unsigned i = 0; i < 7; ++i) {
                if (models[i] && ImGui::CheckboxFlags(models[i], &g.machineHint, 1u << i)) cro.dirty = true;
            }
            ImGui::EndCombo();
        }

        // ---- the group's ROMs
        ImGui::TextUnformatted("ROMs");
        if (listBox("##roms", g.roms.size())) {
            for (size_t i = 0; i < g.roms.size(); i++) {
                const CroRom& r = g.roms[i];
                char line[160];
                const char* type = r.type <= CRO_ROM_MF2 ? kShortTypes[r.type] : "?";
                if (r.type == CRO_ROM_BANKABLE) std::snprintf(line, sizeof line, "%s  page %u  %zuK##rom%zu", r.id.c_str(), r.physical, r.data.size() / 1024, i);
                else if (r.type == CRO_ROM_HIGH) std::snprintf(line, sizeof line, "%s  ROM %u  %zuK##rom%zu", r.id.c_str(), r.logical, r.data.size() / 1024, i);
                else std::snprintf(line, sizeof line, "%s  %s  %zuK##rom%zu", r.id.c_str(), type, r.data.size() / 1024, i);
                if (ImGui::Selectable(line, cro.rom == (int)i)) cro.rom = (int)i;
            }
        }
        ImGui::EndChild();
        {
            FlowRow row;
            if (row.smallButton("Add cartridge pages..."))
                browser.open("Add cartridge pages", host.romDir, { ".rom", ".bin" }, [this](const std::string& p) { croAddRomFile(p, true); });
            if (!g.needsWide() && row.smallButton("Add an upper ROM..."))
                browser.open("Add an upper ROM", host.romDir, { ".rom", ".bin" }, [this](const std::string& p) { croAddRomFile(p, false); });
            const bool sel = cro.rom >= 0 && cro.rom < (int)g.roms.size();
            ImGui::BeginDisabled(!sel);
            if (row.smallButton("Remove##rom") && sel) { g.roms.erase(g.roms.begin() + cro.rom); cro.rom = std::min(cro.rom, (int)g.roms.size() - 1); cro.dirty = true; }
            if (row.smallButton("Up##rom") && sel && cro.rom > 0) { std::swap(g.roms[(size_t)cro.rom], g.roms[(size_t)cro.rom - 1]); cro.rom--; cro.dirty = true; }
            if (row.smallButton("Down##rom") && sel && cro.rom + 1 < (int)g.roms.size()) { std::swap(g.roms[(size_t)cro.rom], g.roms[(size_t)cro.rom + 1]); cro.rom++; cro.dirty = true; }
            ImGui::EndDisabled();
        }
        if (cro.rom >= 0 && cro.rom < (int)g.roms.size()) {
            CroRom& r = g.roms[(size_t)cro.rom];
            ImGui::Separator();
            char id[64];
            std::snprintf(id, sizeof id, "%s", r.id.c_str());
            fieldLabel("Name (RID)");
            if (ImGui::InputText("##rid", id, sizeof id)) { r.id = id; cro.dirty = true; }
            fieldLabel("Type (RTYP)");
            if (ImGui::BeginCombo("##rtyp", r.type <= CRO_ROM_MF2 ? kRomTypes[r.type] : "Unknown type")) {
                for (uint32_t i = 0; i <= CRO_ROM_MF2; ++i)
                    if (ImGui::Selectable(kRomTypes[i], i == r.type)) { r.type = i; cro.dirty = true; }
                ImGui::EndCombo();
            }
            int logical = (int)std::min(r.logical, 255u);
            fieldLabel("Logical (RLOG): a high ROM's upper ROM number");
            if (ImGui::InputInt("##rlog", &logical)) { r.logical = (uint32_t)std::clamp(logical, 0, 255); cro.dirty = true; }
            fieldLabel("Physical (RPHY)");
            if (ImGui::InputScalar("##rphy", ImGuiDataType_U32, &r.physical)) cro.dirty = true;
            ImGui::TextDisabled("%zu bytes", r.data.size());
            FlowRow row;
            if (row.smallButton("Replace the bytes..."))
                browser.open("The ROM's bytes", host.romDir, { ".rom", ".bin" }, [this](const std::string& p) {
                    Bytes data;
                    if (cro.group < 0 || cro.group >= (int)cro.groups.size()) return;
                    CroGroup& gg = cro.groups[(size_t)cro.group];
                    if (cro.rom < 0 || cro.rom >= (int)gg.roms.size()) return;
                    if (!readAll(p, data)) { cro.message = "Could not read " + p; return; }
                    if (hasAmsdosHeader(data)) data.erase(data.begin(), data.begin() + 128);
                    gg.roms[(size_t)cro.rom].data = std::move(data);
                    cro.dirty = true;
                });
            if (row.smallButton("Save the bytes...")) {
                const Bytes data = r.data;
                saver.open("Save the ROM", host.romDir, r.id + ".rom", [this, data](const std::string& p) {
                    std::string why;
                    cro.message = writeFileSafely(p, data.data(), data.size(), &why) ? "Saved " + fileName(p) : why;
                });
            }
        }
    }

    // ---- what is wrong with it
    if (!cro.groups.empty()) {
        const std::vector<std::string> problems = croProblems(cro.groups, host.croWideRom);
        ImGui::Separator();
        if (problems.empty()) ImGui::TextDisabled("No problems found.");
        for (const std::string& p : problems) ImGui::TextColored(kWarn, "%s", p.c_str());
    }
    if (!cro.message.empty()) ImGui::TextDisabled("%s", cro.message.c_str());
}

} // namespace cpcse
