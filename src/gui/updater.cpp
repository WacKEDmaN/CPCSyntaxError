#include "updater.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#else
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "minijson.h"
#include "zip_read.h"

namespace cpcse {
namespace fs = std::filesystem;

namespace {
const char* const LATEST = "https://api.github.com/repos/WacKEDmaN/CPCSyntaxError/releases/latest";
const std::string DOWNLOADS = "https://github.com/WacKEDmaN/CPCSyntaxError/releases/download/";
const std::string PAGES = "https://github.com/WacKEDmaN/CPCSyntaxError/releases/";
constexpr uint64_t PACKAGE_LIMIT = 400ull * 1024 * 1024, ANSWER_LIMIT = 4ull * 1024 * 1024;
#ifdef _WIN32
const char* const PROGRAM = "cpcse.exe";
#else
const char* const PROGRAM = "cpcse";
#endif

bool startsWith(const std::string& s, const std::string& with) { return s.compare(0, with.size(), with) == 0; }

bool readAll(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

bool sameFile(const fs::path& a, const fs::path& b) {
    std::error_code ea, eb;
    const auto sa = fs::file_size(a, ea), sb = fs::file_size(b, eb);
    if (ea || eb || sa != sb) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    std::vector<char> ba(1 << 16), bb(1 << 16);
    while (fa && fb) {
        fa.read(ba.data(), (std::streamsize)ba.size());
        fb.read(bb.data(), (std::streamsize)bb.size());
        if (fa.gcount() != fb.gcount() || std::memcmp(ba.data(), bb.data(), (size_t)fa.gcount()) != 0) return false;
        if (fa.gcount() == 0) break;
    }
    return fa.eof() && fb.eof();
}

// A name from the package that stays inside the folder it is unpacked in.
bool safeName(const std::string& name) {
    if (name.empty() || name.front() == '/') return false;
    size_t at = 0;
    while (at <= name.size()) {
        size_t end = name.find('/', at);
        if (end == std::string::npos) end = name.size();
        const std::string part = name.substr(at, end - at);
        if (part == "." || part == ".." || (part.empty() && end != name.size())) return false;
        for (unsigned char c : part) if (c < 0x20 || c == '\\' || c == ':') return false;
        at = end + 1;
    }
    return true;
}

#ifdef _WIN32
std::string winError(const char* what) {
    char b[96];
    std::snprintf(b, sizeof b, "%s (error %lu)", what, (unsigned long)GetLastError());
    return b;
}
struct Internet {
    HINTERNET h;
    explicit Internet(HINTERNET handle) : h(handle) {}
    ~Internet() { if (h) WinHttpCloseHandle(h); }
    Internet(const Internet&) = delete;
    Internet& operator=(const Internet&) = delete;
};
#else
// A program with these arguments (no shell reads them), quiet. Its exit code; 127 = not there.
int runProgram(const std::vector<std::string>& args, const std::function<bool()>& goOn) {
    std::vector<char*> argv;
    for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid < 0) return 126;
    if (pid == 0) {
        const int null = open("/dev/null", O_RDWR);
        if (null >= 0) { dup2(null, 0); dup2(null, 1); dup2(null, 2); }
        execvp(argv[0], argv.data());
        _exit(127);
    }
    int st = 0;
    for (;;) {
        const pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) break;
        if (r < 0) return 126;
        if (!goOn()) { kill(pid, SIGTERM); waitpid(pid, &st, 0); return 125; }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : 126;
}
#endif

// One file over HTTPS into `to`. Only HTTPS, also after a redirect.
bool fetch(const std::string& url, const fs::path& to, uint64_t limit, std::atomic<uint64_t>& got,
           const std::atomic<bool>& cancel, std::string& why) {
    if (!startsWith(url, "https://")) { why = "not an HTTPS address"; return false; }
#ifdef _WIN32
    const std::wstring wide(url.begin(), url.end());         // our addresses are ASCII (checked by the caller)
    wchar_t host[256] = {}, path[4096] = {};
    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof parts;
    parts.lpszHostName = host; parts.dwHostNameLength = 255;
    parts.lpszUrlPath = path; parts.dwUrlPathLength = 4095;
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) { why = "the address is not correct"; return false; }
    Internet session(WinHttpOpen(L"CPCSyntaxError", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) session.h = WinHttpOpen(L"CPCSyntaxError", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) { why = winError("no internet library"); return false; }
    WinHttpSetTimeouts(session.h, 15000, 15000, 30000, 30000);
    Internet link(WinHttpConnect(session.h, host, parts.nPort, 0));
    if (!link.h) { why = winError("no connection"); return false; }
    // (the redirect rule of WinHTTP: never from HTTPS to HTTP)
    Internet request(WinHttpOpenRequest(link.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request.h || !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) { why = winError("GitHub did not answer"); return false; }
    DWORD status = 0, statusSize = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) { why = "GitHub answered " + std::to_string(status); return false; }
    std::ofstream f(to, std::ios::binary | std::ios::trunc);
    if (!f) { why = "cannot write " + to.u8string(); return false; }
    std::vector<char> buffer(1 << 16);
    for (;;) {
        if (cancel) { why = "stopped"; return false; }
        DWORD n = 0;
        if (!WinHttpReadData(request.h, buffer.data(), (DWORD)buffer.size(), &n)) { why = winError("the connection stopped"); return false; }
        if (!n) break;
        if (got + n > limit) { why = "the answer is too large"; return false; }
        f.write(buffer.data(), n);
        if (!f) { why = "cannot write " + to.u8string() + " (is the disk full?)"; return false; }
        got += n;
    }
    f.close();
    if (!f) { why = "cannot write " + to.u8string(); return false; }
    return true;
#else
    auto watch = [&]() {
        std::error_code ec;
        const auto n = fs::file_size(to, ec);
        if (!ec) got = (uint64_t)n;
        return !cancel;
    };
    const int rc = runProgram({ "curl", "-q", "-fsSL", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "15",
                                "--speed-limit", "100", "--speed-time", "30", "--max-filesize", std::to_string(limit),
                                "-A", "CPCSyntaxError", "-o", to.string(), url }, watch);
    if (rc == 0) {
        std::error_code ec;
        got = (uint64_t)fs::file_size(to, ec);
        if (!ec && got <= limit) return true;
        why = "the answer is not correct";
        return false;
    }
    why = cancel ? "stopped" : rc == 127 ? "it needs the curl program" : "the download failed (curl " + std::to_string(rc) + ")";
    return false;
#endif
}
} // namespace

int compareVersions(const std::string& a, const std::string& b) {
    auto numbers = [](const std::string& s) {
        std::vector<long> v;
        size_t i = 0;
        while (i < s.size()) {
            size_t end = i;
            while (end < s.size() && std::isdigit((unsigned char)s[end])) end++;
            if (end == i || end - i > 6 || v.size() >= 6) return std::vector<long>();
            v.push_back(std::atol(s.substr(i, end - i).c_str()));
            if (end == s.size()) break;
            if (s[end] != '.' || end + 1 == s.size()) return std::vector<long>();
            i = end + 1;
        }
        return v;
    };
    const auto va = numbers(a), vb = numbers(b);
    if (va.empty() || vb.empty()) return (int)!va.empty() - (int)!vb.empty();
    for (size_t i = 0; i < std::max(va.size(), vb.size()); i++) {
        const long x = i < va.size() ? va[i] : 0, y = i < vb.size() ? vb[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

// FIPS 180-4.
std::string sha256Hex(const uint8_t* data, size_t size) {
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
        0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
        0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
        0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
    uint32_t h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    auto block = [&](const uint8_t* p) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
                   (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10));
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
        for (int i = 0; i < 64; i++) {
            const uint32_t t1 = k + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
    };
    size_t at = 0;
    for (; at + 64 <= size; at += 64) block(data + at);
    uint8_t last[128] = {};
    const size_t rest = size - at;
    if (rest) std::memcpy(last, data + at, rest);
    last[rest] = 0x80;
    const size_t total = rest + 9 <= 64 ? 64 : 128;
    const uint64_t bits = (uint64_t)size * 8;
    for (int i = 0; i < 8; i++) last[total - 1 - (size_t)i] = (uint8_t)(bits >> (8 * i));
    block(last);
    if (total == 128) block(last + 64);
    std::string out;
    for (uint32_t v : h) { char b[9]; std::snprintf(b, sizeof b, "%08x", v); out += b; }
    return out;
}

const char* packageKind() {
#if defined(_WIN32) && defined(_WIN64) && (defined(__x86_64__) || defined(_M_X64))
    return "win64";
#elif defined(__linux__) && defined(__x86_64__)
    return "linux-x86_64";
#else
    return "";
#endif
}

bool parseRelease(const std::string& text, const std::string& kind, ReleaseInfo& out, std::string& why) {
    out = ReleaseInfo();
    json::Value v;
    try { v = json::parse(text); } catch (const std::exception&) { why = "GitHub's answer is not correct"; return false; }
    const std::string tag = v.str("tag_name");
    if (!v.isObject() || tag.size() < 2 || tag[0] != 'v' || compareVersions(tag.substr(1), "") <= 0) { why = "GitHub's answer has no version"; return false; }
    if (v.flag("draft") || v.flag("prerelease")) { why = "GitHub's answer is not a release"; return false; }
    out.version = tag.substr(1);
    out.notes = v.str("body").substr(0, 64 * 1024);
    out.page = v.str("html_url");
    if (!startsWith(out.page, PAGES)) out.page = PAGES + "latest";
    if (kind.empty()) return true;
    // the package has one possible name and one possible address
    const std::string name = "CPCSyntaxError-" + kind + "-" + tag + (kind == "win64" ? ".zip" : ".tar.gz");
    if (const json::Value* assets = v.find("assets"))
        for (const json::Value& a : assets->items) {
            if (a.str("name") != name || a.str("browser_download_url") != DOWNLOADS + tag + "/" + name) continue;
            const json::Value* size = a.find("size");
            const std::string digest = a.str("digest");
            if (!size || size->number < 1 || size->number > (double)PACKAGE_LIMIT) continue;
            if (digest.size() != 7 + 64 || !startsWith(digest, "sha256:")) continue;
            out.asset = name;
            out.url = DOWNLOADS + tag + "/" + name;
            out.sha256 = digest.substr(7);
            out.size = (uint64_t)size->number;
        }
    return true;
}

std::string installBlocked(const fs::path& folder) {
    std::error_code ec;
#ifdef __APPLE__
    return "On macOS, download the new version from its page.";
#else
    if (std::getenv("FLATPAK_ID")) return "This is the Flatpak: download the new .flatpak file from the page and install it.";
    if (!*packageKind()) return "There is no package for this kind of computer.";
    for (const char* n : { "CMakeLists.txt", "CMakeCache.txt", ".git" })
        if (fs::exists(folder / n, ec)) return "This program runs from a source or build folder, so it does not replace its files.";
    if (!fs::exists(folder / PROGRAM, ec) || !fs::exists(folder / "roms", ec)) return "The program's folder is not as in the package.";
    const fs::path probe = folder / "update" / "write-test";
    fs::create_directories(folder / "update", ec);
    { std::ofstream f(probe); if (!f) return "The program's folder cannot be written."; }
    fs::remove(probe, ec);
    return "";
#endif
}

bool unpackPackage(const fs::path& package, const fs::path& into, fs::path& root, std::string& why) {
    std::error_code ec;
    fs::create_directories(into, ec);
    if (ec) { why = "cannot make " + into.u8string(); return false; }
    if (package.extension() == ".zip") {
        std::vector<uint8_t> zip, data;
        std::vector<ZipEntry> entries;
        if (!readAll(package, zip)) { why = "cannot read the package"; return false; }
        if (!zipList(zip, entries, why)) return false;
        for (const ZipEntry& e : entries) {
            if (!safeName(e.name)) { why = "the package has a bad file name"; return false; }
            const fs::path to = into / fs::u8path(e.name);
            if (e.name.back() == '/') { fs::create_directories(to, ec); continue; }
            if (!zipExtract(zip, e, data, why)) return false;
            fs::create_directories(to.parent_path(), ec);
            std::ofstream f(to, std::ios::binary | std::ios::trunc);
            f.write((const char*)data.data(), (std::streamsize)data.size());
            f.close();
            if (!f) { why = "cannot write the new files (is the disk full?)"; return false; }
        }
    } else {
#ifdef _WIN32
        why = "not a package for this system";
        return false;
#else
        const int rc = runProgram({ "tar", "-xzf", package.string(), "-C", into.string(), "--no-same-owner" }, [] { return true; });
        if (rc != 0) { why = rc == 127 ? "it needs the tar program" : "the package does not unpack"; return false; }
#endif
    }
    // one folder, that has the program; only plain files and folders in it
    int tops = 0;
    for (const auto& d : fs::directory_iterator(into, ec)) { root = d.path(); tops++; }
    if (tops != 1 || !fs::is_regular_file(root / PROGRAM, ec) || !fs::is_directory(root / "roms", ec)) { why = "the package is not as expected"; return false; }
    for (fs::recursive_directory_iterator it(into, ec), end; !ec && it != end; it.increment(ec)) {
        const auto kind = it->symlink_status().type();
        if (kind != fs::file_type::regular && kind != fs::file_type::directory) { why = "the package has a link in it"; return false; }
    }
    if (ec) { why = "cannot read the new files"; return false; }
    return true;
}

bool swapFiles(const fs::path& root, const fs::path& folder, const fs::path& previous, int& changed, std::string& why) {
    changed = 0;
    std::error_code ec;
    std::vector<fs::path> files;                             // the ones that differ, the program last
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) {
            const fs::path rel = it->path().lexically_relative(root);
            if (!sameFile(it->path(), folder / rel)) files.push_back(rel);
        }
    if (ec) { why = "cannot read the new files"; return false; }
    std::sort(files.begin(), files.end());
    std::stable_partition(files.begin(), files.end(), [](const fs::path& p) { return p != fs::path(PROGRAM); });

    struct Done { fs::path rel; bool hadOld, hasNew; };
    std::vector<Done> done;
    for (const fs::path& rel : files) {
        Done d { rel, false, false };
        const fs::path at = folder / rel;
        if (fs::exists(fs::symlink_status(at, ec))) {
            fs::create_directories((previous / rel).parent_path(), ec);
            fs::rename(at, previous / rel, ec);
            if (ec) why = "cannot move " + rel.u8string() + ": " + ec.message();
            else d.hadOld = true;
        } else {
            fs::create_directories(at.parent_path(), ec);
            ec.clear();
        }
        if (!ec) {
            fs::rename(root / rel, at, ec);
            if (ec) why = "cannot write " + rel.u8string() + ": " + ec.message();
            else d.hasNew = true;
        }
        done.push_back(d);
        if (!ec) { changed++; continue; }
        // all of it back as it was, the last one first
        bool undone = true;
        for (auto r = done.rbegin(); r != done.rend(); ++r) {
            std::error_code e;
            if (r->hasNew) { fs::rename(folder / r->rel, root / r->rel, e); if (e) undone = false; }
            if (r->hadOld) { fs::rename(previous / r->rel, folder / r->rel, e); if (e) undone = false; }
        }
        changed = 0;
        if (!undone) why += ". Some old files are still in " + previous.u8string() + ": copy them back";
        return false;
    }
    return true;
}

// ================================================================================ Updater
Updater::Updater() = default;

void Updater::loadSettings(const std::map<std::string, std::string>& ini) {
    if (auto it = ini.find("update_check"); it != ini.end()) checkAtStart = std::atoi(it->second.c_str()) != 0;
    if (auto it = ini.find("update_download"); it != ini.end()) downloadAlone = std::atoi(it->second.c_str()) != 0;
    if (auto it = ini.find("update_skip"); it != ini.end()) skipVersion = it->second;
    if (auto it = ini.find("update_last"); it != ini.end()) lastCheck = std::atoll(it->second.c_str());
}

void Updater::saveSettings(std::ostream& out) const {
    out << "update_check=" << (checkAtStart ? 1 : 0) << "\nupdate_download=" << (downloadAlone ? 1 : 0)
        << "\nupdate_skip=" << skipVersion << "\nupdate_last=" << lastCheck << "\n";
}

void Updater::startCheck(long long now) {
    if (!checkAtStart) return;
    if (lastCheck > 0 && now >= lastCheck && now - lastCheck < 24 * 3600) return;
    check(now, false);
}

void Updater::check(long long now, bool askedFor) {
    if (shown == Checking) { asked = asked || askedFor; return; }
    if (shown == Downloading || shown == Ready) return;
    lastCheck = now;
    asked = askedFor;
    shown = Checking;
    text.clear();
    job = std::make_shared<Job>();
    // (the thread keeps its own share of the job: an exit does not wait for the network)
    std::thread([j = job]() {
        std::error_code ec;
        char unique[64];
        std::snprintf(unique, sizeof unique, "cpcse_release_%llx_%llx.json",
                      (unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count(), (unsigned long long)(uintptr_t)j.get());
        const fs::path file = fs::temp_directory_path(ec) / unique;
        std::vector<uint8_t> answer;
        if (fetch(LATEST, file, ANSWER_LIMIT, j->got, j->cancel, j->why)) {
            if (readAll(file, answer)) j->ok = parseRelease(std::string(answer.begin(), answer.end()), packageKind(), j->info, j->why);
            else j->why = "cannot read GitHub's answer";
        }
        fs::remove(file, ec);                                // our own temporary file
        j->done = true;
    }).detach();
}

void Updater::download() {
    if (shown != Available || !blockedWhy.empty() || info.url.empty()) return;
    shown = Downloading;
    text.clear();
    job = std::make_shared<Job>();
    job->info = info;
    std::thread([j = job, work = folder / "update"]() {
        std::error_code ec;
        fs::remove_all(work / "new", ec);                    // what an earlier download of ours left
        fs::create_directories(work / "new", ec);
        const fs::path package = work / "new" / fs::u8path(j->info.asset);
        bool ok = fetch(j->info.url, package, j->info.size, j->got, j->cancel, j->why);
        if (ok) {
            std::vector<uint8_t> bytes;
            if (!readAll(package, bytes) || bytes.size() != j->info.size || sha256Hex(bytes.data(), bytes.size()) != j->info.sha256) {
                ok = false;
                j->why = "the package is damaged (its SHA-256 is not the one GitHub gives)";
            }
        }
        if (ok) ok = unpackPackage(package, work / "new" / "files", j->root, j->why);
        fs::remove(package, ec);
        if (!ok || j->cancel) { fs::remove_all(work / "new", ec); ok = false; }
        j->ok = ok;
        j->done = true;
    }).detach();
}

void Updater::cancel() {
    if (shown == Downloading && job) job->cancel = true;     // poll() sees its end
    else if (shown == Ready) { readyRoot.clear(); shown = Available; }
}

double Updater::progress() const {
    return job && info.size ? std::min(1.0, (double)job->got / (double)info.size) : 0.0;
}

bool Updater::poll() {
    if (!job || !job->done) return false;
    const std::shared_ptr<Job> j = job;
    job.reset();
    if (shown == Checking) {
        if (!j->ok) { shown = Failed; text = "The check did not work: " + j->why + "."; return false; }
        info = j->info;
        if (compareVersions(info.version, current) <= 0) { shown = NoNewer; return false; }
        blockedWhy = installBlocked(folder);
        // GitHub shows a release some minutes before its packages are there
        if (blockedWhy.empty() && info.url.empty()) {
            shown = NoNewer;
            text = "Version " + info.version + " is out, but its package is not there yet. Try again later.";
            lastCheck = 0;
            return false;
        }
        shown = Available;
        if (!asked && info.version == skipVersion) return false;
        if (downloadAlone && blockedWhy.empty()) download();
        return true;
    }
    if (shown == Downloading) {
        if (j->ok) { shown = Ready; readyRoot = j->root; return true; }
        shown = Available;
        text = j->cancel ? "" : "The download did not work: " + j->why + ".";
        return !j->cancel;
    }
    return false;
}

bool Updater::finish(std::string& why) {
    if (shown != Ready || readyRoot.empty()) return true;
    std::error_code ec;
    fs::path previous = folder / "update" / fs::u8path("previous-" + current);
    for (int n = 2; fs::exists(previous, ec); n++) previous = folder / "update" / fs::u8path("previous-" + current + "-" + std::to_string(n));
    int changed = 0;
    const bool ok = swapFiles(readyRoot, folder, previous, changed, why);
    shown = ok ? NoNewer : Available;
    readyRoot.clear();
    if (ok) fs::remove_all(folder / "update" / "new", ec);   // only files that are the same are left in it
    return ok;
}

bool Updater::startAgain() const {
    const fs::path program = folder / PROGRAM;
#ifdef _WIN32
    std::wstring line = L"\"" + program.wstring() + L"\"";
    STARTUPINFOW si = {}; si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(program.wstring().c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.wstring().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    const std::string path = program.string();
    std::error_code ec;
    fs::current_path(folder, ec);
    execl(path.c_str(), path.c_str(), (char*)nullptr);       // this process becomes the new version
    return false;
#endif
}

void Updater::showForTest(State s, const ReleaseInfo& r, const std::string& why) {
    job.reset();
    shown = s; info = r; blockedWhy = why;
}

} // namespace cpcse
