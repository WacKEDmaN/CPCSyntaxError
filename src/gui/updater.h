// CPCSyntaxError — updates from the project's GitHub releases.
//
// The check asks GitHub's releases API for the latest release and sends nothing about the user
// or the machine. A newer version is downloaded only when the user asks for it, or when they
// switched "download without asking" on.
//
// What is trusted: HTTPS to github.com (certificates checked by the system's own library:
// WinHTTP, or the curl program), the project's own repository, and the SHA-256 and the size
// GitHub gives for the package. A package without a SHA-256 is refused.
//
// How it is installed: the package is unpacked into update/new beside the program. At the exit
// (or a restart), each file that is different is swapped in with two renames: the old one goes
// to update/previous-<version>, the new one takes its place. Windows permits a rename of a
// program that runs. If one rename fails, all are undone. Files that are not in the package
// (settings, states, your own ROMs and discs) are never touched, and nothing is deleted.
//
// Not from here: a Flatpak, macOS (the app is a signed bundle), a folder that cannot be
// written, and a source or build folder. There the release's page opens in the browser.
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

namespace cpcse {

struct ReleaseInfo {
    std::string version;             // the tag without its "v"
    std::string notes, page;         // the text of the release, and its page
    std::string asset, url, sha256;  // this system's package; empty when the release has none (yet)
    uint64_t size = 0;
};

// "0.30.0" against "0.9.1": -1, 0 or 1. Not numbers and dots: such a text is the lowest.
int compareVersions(const std::string& a, const std::string& b);
std::string sha256Hex(const uint8_t* data, size_t size);
// "win64", "linux-x86_64", or "" where the program cannot install a package itself.
const char* packageKind();
// GitHub's answer for the latest release. False with the reason when it is not one.
bool parseRelease(const std::string& json, const std::string& kind, ReleaseInfo& out, std::string& why);
// Why the program in this folder cannot be updated from here; "" when it can.
std::string installBlocked(const std::filesystem::path& folder);
// The package unpacked under `into` (made new). `root` is the package's own top folder in it.
bool unpackPackage(const std::filesystem::path& package, const std::filesystem::path& into,
                   std::filesystem::path& root, std::string& why);
// The files of `root` that differ, swapped into `folder`; the old ones go to `previous`.
bool swapFiles(const std::filesystem::path& root, const std::filesystem::path& folder,
               const std::filesystem::path& previous, int& changed, std::string& why);

class Updater {
public:
    enum State { Idle, Checking, NoNewer, Available, Downloading, Ready, Failed };

    // The settings (cpcse.ini)
    bool checkAtStart = true;        // "Look for a new version at the start"
    bool downloadAlone = false;      // "Download it without asking"
    std::string skipVersion;         // "Skip this version"
    long long lastCheck = 0;         // seconds since 1970

    std::filesystem::path folder;    // the program's own folder
    std::string current;             // the version that runs
    bool restart = false;            // start again after the exit

    Updater();
    void loadSettings(const std::map<std::string, std::string>& ini);
    void saveSettings(std::ostream& out) const;

    // At the start, once a day at most.
    void startCheck(long long now);
    void check(long long now, bool askedFor);
    void download();
    void cancel();                   // stops a download, or lets a ready one go
    // Each frame: a finished check or download is taken over. True once, when the window should open.
    bool poll();

    State state() const { return shown; }
    const ReleaseInfo& release() const { return info; }
    const std::string& message() const { return text; }
    const std::string& blocked() const { return blockedWhy; }
    double progress() const;         // 0 to 1

    // At the exit, after everything is saved: installs a package that is ready. False with the
    // reason when it could not (the old version is then complete again).
    bool finish(std::string& why);
    // Starts the program in `folder` again.
    bool startAgain() const;

    // For the check program: a state without the network.
    void showForTest(State s, const ReleaseInfo& r, const std::string& why);

private:
    struct Job {                     // what the worker thread and the program share
        std::atomic<bool> done { false }, ok { false }, cancel { false };
        std::atomic<uint64_t> got { 0 };
        ReleaseInfo info;
        std::string why;
        std::filesystem::path root;  // the unpacked package
    };
    std::shared_ptr<Job> job;
    State shown = Idle;
    bool asked = false;
    ReleaseInfo info;
    std::string text, blockedWhy;
    std::filesystem::path readyRoot;
};

} // namespace cpcse
