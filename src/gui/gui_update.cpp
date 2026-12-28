// CPCSyntaxError: the update window, and Settings > Updates (updater.h does the work).
#include "gui_shell.h"

#include <ctime>
#include <SDL.h>

#include "imgui.h"
#include "gui_widgets.h"
#include "updater.h"

namespace cpcse {

// The state in words, with the buttons that go with it.
void GuiShell::updateControls() {
    Updater& u = *updater;
    const ReleaseInfo& r = u.release();
    switch (u.state()) {
    case Updater::Idle: break;
    case Updater::Checking: ImGui::TextUnformatted("Asking GitHub..."); break;
    case Updater::NoNewer:
        if (u.message().empty()) ImGui::TextWrapped("You have the newest version, %s.", u.current.c_str());
        else ImGui::TextWrapped("%s", u.message().c_str());
        break;
    case Updater::Failed: ImGui::TextWrapped("%s", u.message().c_str()); break;
    case Updater::Available: {
        ImGui::TextColored(kAccent, "CPCSyntaxError %s is available.", r.version.c_str());
        ImGui::TextWrapped("You have %s.", u.current.c_str());
        if (!u.message().empty()) ImGui::TextWrapped("%s", u.message().c_str());
        if (!u.blocked().empty()) ImGui::TextWrapped("%s", u.blocked().c_str());
        FlowRow row;
        if (u.blocked().empty()) {
            char label[64];
            std::snprintf(label, sizeof label, "Download the update (%.0f MB)", (double)r.size / 1e6);
            if (row.button(label)) u.download();
        }
        if (row.button("Open its page")) SDL_OpenURL(r.page.c_str());
        if (row.button("Skip this version")) { u.skipVersion = r.version; showUpdate = false; }
        break;
    }
    case Updater::Downloading: {
        ImGui::TextWrapped("Downloading CPCSyntaxError %s...", r.version.c_str());
        ImGui::ProgressBar((float)u.progress(), ImVec2(-1, 0));
        if (ImGui::Button("Stop the download")) u.cancel();
        break;
    }
    case Updater::Ready: {
        ImGui::TextColored(kAccent, "CPCSyntaxError %s is ready.", r.version.c_str());
        ImGui::TextWrapped("It is installed when you close the emulator. Your settings, saved states, discs and own ROMs stay. "
                           "The files it replaces go to the folder update/previous-%s.", u.current.c_str());
        ImGui::TextWrapped("Before you restart, save your work in the editor windows and on the CPC.");
        FlowRow row;
        if (row.button("Restart now")) { u.restart = true; quitRequested = true; }
        if (row.button("Do not install it")) u.cancel();
        break;
    }
    }
}

// Opens by itself when a new version is found. It never takes the keyboard from the CPC.
void GuiShell::windowUpdate() {
    if (updater->poll()) showUpdate = true;
    if (!showUpdate) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(520.0f * uiScale, std::max(200.0f, vp->WorkSize.x - 16.0f)), 0));
    if (ImGui::Begin("Update", &showUpdate, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                            ImGuiWindowFlags_NoFocusOnAppearing)) {
        WrapText wrapText;
        updateControls();
        const std::string& notes = updater->release().notes;
        const Updater::State s = updater->state();
        if (!notes.empty() && (s == Updater::Available || s == Updater::Downloading || s == Updater::Ready)) {
            ImGui::Separator();
            ImGui::TextUnformatted("What is new");
            ImGui::BeginChild("##notes", ImVec2(0, 220.0f * uiScale), true);
            {
                WrapText wrapNotes;
                size_t at = 0;
                while (at < notes.size()) {                  // Markdown, its marks taken off
                    size_t end = notes.find('\n', at);
                    if (end == std::string::npos) end = notes.size();
                    std::string line;
                    for (size_t i = at; i < end; i++) {
                        if (notes[i] == '\r' || notes[i] == '`') continue;
                        if (notes[i] == '*' && i + 1 < end && notes[i + 1] == '*') { i++; continue; }
                        line += notes[i];
                    }
                    at = end + 1;
                    size_t marks = 0;
                    while (marks < line.size() && line[marks] == '#') marks++;
                    if (marks) ImGui::TextColored(kAccent, "%s", line.c_str() + marks + (marks < line.size() && line[marks] == ' ' ? 1 : 0));
                    else ImGui::TextUnformatted(line.c_str());
                }
            }
            ImGui::EndChild();
        }
        ImGui::Separator();
        bool off = !updater->checkAtStart;
        if (checkboxWrapped("Do not look for new versions at the start", &off)) updater->checkAtStart = !off;
        if (ImGui::Button("Close")) showUpdate = false;
    }
    ImGui::End();
}

void GuiShell::checkForUpdates() {
    showUpdate = true;
    updater->check((long long)std::time(nullptr), true);
}

// Settings > Updates.
void GuiShell::sectionUpdates(bool) {
    checkboxWrapped("Look for a new version at the start", &updater->checkAtStart);
    textWrappedDisabled("Once a day at most, the program asks GitHub for the number of the latest release. It sends nothing about you or your machine. "
                        "Off: it uses the internet for updates only when you press the button below.");
    checkboxWrapped("Download a new version without asking", &updater->downloadAlone);
    textWrappedDisabled("It is then installed when you close the emulator. Off: you choose each time.");
    ImGui::Separator();
    const bool busy = updater->state() == Updater::Checking || updater->state() == Updater::Downloading || updater->state() == Updater::Ready;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Look now")) updater->check((long long)std::time(nullptr), true);
    ImGui::EndDisabled();
    updateControls();
    if (!updater->skipVersion.empty()) {
        textWrappedDisabled("You skipped version %s.", updater->skipVersion.c_str());
        if (ImGui::SmallButton("Do not skip it")) updater->skipVersion.clear();
    }
}

} // namespace cpcse
