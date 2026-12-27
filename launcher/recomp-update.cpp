// recomp-update: updates one of our recomps in place. The launchers run it; it can also be run by hand.
//
// It lives in the game's folder beside recomp.cfg, which names the game, its version and where updates come from.
// An update comes from one of two places:
//   updates/ready/<version>/    a folder put there on this PC: update.txt (made by make-update.py) and files/
//   GitHub                      a release archive of the repository named in recomp.cfg
// Installing never leaves a half-changed game: every step is written down first (updates/journal.txt), the files it
// replaces go to updates/previous/, and an install that was cut off is undone at the next start.
// Saves and settings can't be part of an update (see is_protected).
//
//   recomp-update check [--now]      what is installed, what is ready
//   recomp-update install            install the newest version that is ready
//   recomp-update back               change to the version before (and back again)
//   recomp-update set auto|web 0|1   install by itself; look on GitHub
//   recomp-update ok                 the launcher's window is open: the new version starts
//   recomp-update starting           the launcher starts: go back if it is new and its first start came to nothing. 0 = went back
//   recomp-update failed             the launcher stopped with an error: go back if it is new. 0 = went back
// Options: --dir <folder>, --pid <n> (a running program to ignore: the launcher itself). Every answer is lines of
// "<word> <text>"; the last line of install and back is "done <version>" or "error <text>".
//
// C++17, no libraries. Linux and Windows. License: MIT.
//   Linux:    g++ -std=c++17 -O2 -static -o recomp-update recomp-update.cpp
//   Windows:  x86_64-w64-mingw32-g++-posix -std=c++17 -O2 -static -municode -o recomp-update.exe recomp-update.cpp
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using std::string;

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

static void say(const string &word, const string &text = "")
{
    string line = text.empty() ? word : word + " " + text;
    std::replace(line.begin(), line.end(), '\n', ' ');
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

static fs::path path_of(const string &utf8) { return fs::u8path(utf8); }

// ---- SHA-256 (FIPS 180-4) ----
class Sha256
{
public:
    void add(const unsigned char *p, size_t n)
    {
        total += n;
        while (n)
        {
            const size_t take = std::min(n, size_t(64) - used);
            std::memcpy(block + used, p, take);
            used += take, p += take, n -= take;
            if (used == 64)
                round(), used = 0;
        }
    }
    string hex()
    {
        const uint64_t bits = total * 8;
        const unsigned char one = 0x80, zero = 0;
        add(&one, 1);
        while (used != 56)
            add(&zero, 1);
        unsigned char len[8];
        for (int i = 0; i < 8; ++i)
            len[i] = static_cast<unsigned char>(bits >> (56 - 8 * i));
        add(len, 8);
        char out[65];
        for (int i = 0; i < 8; ++i)
            std::snprintf(out + i * 8, 9, "%08x", h[i]);
        return out;
    }

private:
    static uint32_t rot(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void round()
    {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(block[i * 4]) << 24 | uint32_t(block[i * 4 + 1]) << 16 | uint32_t(block[i * 4 + 2]) << 8 | block[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
                   (rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ (w[i - 2] >> 10));
        std::copy(h, h + 8, v);
        for (int i = 0; i < 64; ++i)
        {
            const uint32_t a = v[7] + (rot(v[4], 6) ^ rot(v[4], 11) ^ rot(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t b = (rot(v[0], 2) ^ rot(v[0], 13) ^ rot(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j)
                v[j] = v[j - 1];
            v[4] += a;
            v[0] = a + b;
        }
        for (int i = 0; i < 8; ++i)
            h[i] += v[i];
    }
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[64];
    size_t used = 0;
    uint64_t total = 0;
};

static string hash_file(const fs::path &file, const std::function<void(uint64_t)> &step = {})
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
        throw Error("Can't read " + file.filename().u8string());
    Sha256 sha;
    std::vector<char> buf(1 << 20);
    while (in.read(buf.data(), std::streamsize(buf.size())) || in.gcount() > 0)
    {
        sha.add(reinterpret_cast<unsigned char *>(buf.data()), size_t(in.gcount()));
        if (step)
            step(uint64_t(in.gcount()));
    }
    if (in.bad())
        throw Error("Can't read " + file.filename().u8string());
    return sha.hex();
}

// ---- small text files: one "<word> <text>" a line ----
using Lines = std::vector<std::pair<string, string>>;

static Lines read_lines(const fs::path &file)
{
    Lines out;
    std::ifstream in(file, std::ios::binary);
    string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;
        const size_t s = line.find(' ');
        out.emplace_back(line.substr(0, s), s == string::npos ? "" : line.substr(s + 1));
    }
    return out;
}

static string value(const Lines &lines, const string &key, const string &fallback = "")
{
    for (const auto &l : lines)
        if (l.first == key)
            return l.second;
    return fallback;
}

static void sync_path(const fs::path &p)
{
#ifndef _WIN32
    const int fd = open(p.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0)
        fsync(fd), close(fd);
#else
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE)
        FlushFileBuffers(f), CloseHandle(f);
#endif
}

// Put a file at a place, over what is there, in one step
static void put(const fs::path &from, const fs::path &to, bool more_follows = false)
{
#ifdef _WIN32
    // A running program can't be replaced, but can be moved away; keep() did that. A virus scanner may hold a file that
    // was just written for a moment.
    for (int i = 0; !MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | (more_follows ? 0 : MOVEFILE_WRITE_THROUGH)); ++i)
    {
        const DWORD e = GetLastError();
        if (i >= 30 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION))
            throw Error("Can't change " + to.filename().u8string());
        Sleep(100);
    }
#else
    (void)more_follows;
    std::error_code ec;
    fs::rename(from, to, ec);
    if (ec)
        throw Error("Can't change " + to.filename().u8string() + ": " + ec.message());
#endif
}

static void write_lines(const fs::path &file, const Lines &lines)
{
    const fs::path temp = path_of(file.u8string() + ".new");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        for (const auto &l : lines)
            out << l.first << (l.second.empty() ? "" : " ") << l.second << '\n';
        out.flush();
        if (!out)
            throw Error("Can't write in the game's folder. Is the drive full or read-only?");
    }
    sync_path(temp);
    put(temp, file);
    sync_path(file.parent_path());
}

// ---- versions: "v0.2.10-test", "0.8.9 beta", "20": the numbers decide ----
static int compare_versions(const string &a, const string &b)
{
    const auto numbers = [](const string &v)
    {
        std::vector<long> out;
        for (size_t i = 0; i < v.size();)
            if (v[i] >= '0' && v[i] <= '9')
            {
                long n = 0;
                for (; i < v.size() && v[i] >= '0' && v[i] <= '9'; ++i)
                    n = std::min(n * 10 + (v[i] - '0'), 100000000L);
                out.push_back(n);
                if (i >= v.size() || v[i] != '.')
                    break;
            }
            else
                ++i;
        while (!out.empty() && out.back() == 0)
            out.pop_back();
        return out;
    };
    const auto x = numbers(a), y = numbers(b);
    return x < y ? -1 : y < x ? 1 : 0;
}

static bool good_version(const string &v)
{
    return !v.empty() && v.size() < 60 && v[0] != '.' && v.find_first_of("0123456789") != string::npos &&
           std::all_of(v.begin(), v.end(), [](unsigned char c) { return std::isalnum(c) || std::strchr(".-_ ", c); });
}

// ---- which paths an update may touch ----
static string lower(string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Saves, settings, discs and this program's own folder. Never part of an update.
static bool is_protected(const string &path)
{
    static const std::set<string> top = {"updates", "saves", "save", "save-copies", "states", "savestates", "mc0", "mc1", "disc", "logs", "screenshots", "videos",
                                         "pcsx2-data", "tekcomps", // The Punisher, Beyond Good & Evil: memory cards, caches, progress
                                         "sharp-pictures", "cache", // PSXRecomp games: made on this PC
                                         // Def Jam Vendetta: its own backups, the disc image, pictures and movies made on this PC
                                         "saves_backup", "settings_backup", "iso", "elf", "textures_hd", "textures_dump", "textures_prompts", "movies_hd", "launcher_art"};
    static const std::set<string> names = {"settings.toml", "settings.cfg", "launcher.cfg", "launcher.toml", "controls.cfg", "imgui.ini", "state.toml", "achievements.cfg",
                                           // Harry Potter: where the disc is, buttons, the window's place
                                           "disc.cfg", "bios.cfg", "rom.cfg", "input.ini", "keybinds.ini", "launcher-window.ini",
                                           // PSXRecomp games: shortcuts, options, which disc it is, logs
                                           "config.ini", "game_options.toml", "disc-fingerprint.txt", "frame-pacing.log", "psx_last_run_report.json", "psx_crash.txt"};
    static const std::set<string> ends = {".iso", ".chd", ".cue", ".mcd", ".ps2", ".sav"};
    const string p = lower(path), first = p.substr(0, p.find('/')), name = p.substr(p.rfind('/') + 1);
    const size_t dot = name.rfind('.');
    if (p.rfind("mods/installed/", 0) == 0 || p.rfind("mods/cache/", 0) == 0) // the player's own mods
        return true;
    return top.count(first) || names.count(name) || (dot != string::npos && ends.count(name.substr(dot)));
}

static bool safe_path(const string &p)
{
    if (p.empty() || p[0] == '/' || p.back() == '/' || p.find_first_of("\\:\n\r") != string::npos)
        return false;
    std::stringstream parts(p);
    string part;
    while (std::getline(parts, part, '/'))
        if (part.empty() || part.back() == '.' || part.back() == ' ') // ".", ".."; and Windows drops these: "settings.toml."
            return false;
    return true;
}

// ---- other programs ----
// Runs one in a folder and waits; what it prints is thrown away. It stops when this program is stopped.
static int run(const std::vector<string> &args, const fs::path &in, const std::function<void()> &wait = {}, int seconds = 0)
{
    const auto began = std::chrono::steady_clock::now();
    const auto late = [&] { return seconds && std::chrono::steady_clock::now() - began > std::chrono::seconds(seconds); };
#ifdef _WIN32
    std::wstring cmd;
    for (const string &a : args)
    {
        std::wstring w = path_of(a).wstring();
        if (cmd.empty() && a.find_first_of("/\\") == string::npos)
        {
            // Windows' own curl.exe and tar.exe (Windows 10 and later), not one that lies around elsewhere
            wchar_t system[MAX_PATH];
            const UINT n = GetSystemDirectoryW(system, MAX_PATH);
            const fs::path own = fs::path(std::wstring(system, n < MAX_PATH ? n : 0)) / (w + L".exe");
            if (GetFileAttributesW(own.c_str()) != INVALID_FILE_ATTRIBUTES)
                w = own.wstring();
        }
        cmd += L"\"" + w + L"\" "; // no argument here holds a quote or ends with a backslash
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, in.c_str(), &si, &pi))
        return -1;
    HANDLE job = CreateJobObjectW(nullptr, nullptr); // closed when this program ends, however it ends
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    while (WaitForSingleObject(pi.hProcess, 200) == WAIT_TIMEOUT)
    {
        if (wait)
            wait();
        if (late())
            TerminateProcess(pi.hProcess, 1);
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess), CloseHandle(pi.hThread), CloseHandle(job);
    return int(code);
#else
    const pid_t self = getpid(), pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0)
    {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != self || chdir(in.c_str()) != 0)
            _exit(126);
        std::vector<char *> argv;
        for (const string &a : args)
            argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        const int null = open("/dev/null", O_RDWR);
        dup2(null, 0), dup2(null, 1), dup2(null, 2);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, WNOHANG) == 0)
    {
        if (wait)
            wait();
        if (late())
            kill(pid, SIGKILL);
        usleep(50000);
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

// The size of a file that another program is still writing. Windows' folders name an old size until it is closed.
static uint64_t size_now(const fs::path &file)
{
#ifdef _WIN32
    LARGE_INTEGER n{};
    HANDLE f = CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE)
        GetFileSizeEx(f, &n), CloseHandle(f);
    return uint64_t(n.QuadPart);
#else
    std::error_code ec;
    const auto n = fs::file_size(file, ec);
    return ec ? 0 : n;
#endif
}

// ---- JSON, as much as GitHub's list of releases needs ----
struct Json
{
    string text;                                  // strings, numbers, true, false, null
    std::vector<Json> items;                      // arrays
    std::vector<std::pair<string, Json>> members; // objects
    const Json &operator[](const char *key) const
    {
        static const Json none;
        for (const auto &m : members)
            if (m.first == key)
                return m.second;
        return none;
    }
};

class JsonReader
{
public:
    explicit JsonReader(const string &s) : s(s) {}
    Json read() { return any(0); }

private:
    [[noreturn]] void bad() const { throw Error("GitHub's answer can't be read"); }
    char peek()
    {
        while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at])))
            ++at;
        if (at >= s.size())
            bad();
        return s[at];
    }
    string text()
    {
        string out;
        for (++at;; ++at)
        {
            if (at >= s.size())
                bad();
            if (s[at] == '"')
                return ++at, out;
            if (s[at] != '\\')
            {
                out += s[at];
                continue;
            }
            if (++at >= s.size())
                bad();
            if (s[at] == 'u')
                out += '?', at += 4; // only in texts that aren't used
            else
                out += s[at] == 'n' || s[at] == 'r' || s[at] == 't' ? ' ' : s[at];
        }
    }
    Json any(int depth)
    {
        if (depth > 40)
            bad();
        Json j;
        const char c = peek();
        if (c == '"')
            j.text = text();
        else if (c == '{' || c == '[')
        {
            const char end = c == '{' ? '}' : ']';
            ++at;
            while (peek() != end)
            {
                if (c == '{')
                {
                    if (peek() != '"')
                        bad();
                    string key = text();
                    if (peek() != ':')
                        bad();
                    ++at;
                    j.members.emplace_back(std::move(key), any(depth + 1));
                }
                else
                    j.items.push_back(any(depth + 1));
                if (peek() == ',')
                    ++at;
                else if (peek() != end)
                    bad();
            }
            ++at;
        }
        else
        {
            const size_t from = at;
            while (at < s.size() && (std::isalnum(static_cast<unsigned char>(s[at])) || std::strchr("+-.", s[at])))
                ++at;
            if (at == from)
                bad();
            j.text = s.substr(from, at - from);
        }
        return j;
    }
    const string &s;
    size_t at = 0;
};

// ---- the updater ----
struct Change
{
    string path; // in the game's folder, with /
    string hash; // empty: not checked (the version before)
    uint64_t size = 0;
    bool runs = false;   // a program or script
    bool remove = false; // the new version doesn't have it
};

struct Update
{
    string version, from; // from: the version it was made for, empty when it holds every file
    fs::path files;
    std::vector<Change> changes;
    std::vector<std::pair<string, string>> expects; // hash, path: must be installed already
    std::vector<string> notes;
};

struct WebRelease { string version, url, page, hash, notes; uint64_t size = 0; };

class Updater
{
public:
    Updater(const fs::path &folder, long ignore) : root(fs::canonical(folder)), dir(root / "updates"), ignore_pid(ignore)
    {
        if (!fs::exists(root / "recomp.cfg") && !fs::exists(dir / "journal.txt"))
            throw Error("recomp.cfg is missing");
        if (fs::is_symlink(dir)) // moving a file is only safe on one drive
            throw Error("The folder updates must not be a link");
        fs::create_directories(dir);
        lock();
        state = read_lines(dir / "state.txt");
        repair();
        std::error_code ec;
        fs::remove_all(dir / "download", ec); // left by a download that failed or was stopped
        config = read_lines(root / "recomp.cfg");
        if (value(config, "game").empty() || !good_version(value(config, "version")))
            throw Error("recomp.cfg is damaged");
    }

    void check(bool now)
    {
        say("game", value(config, "game"));
        say("current", version());
        say("auto", get("auto", "0"));
        say("web", value(config, "github").empty() ? "none" : get("web", "1"));
        const string before = read_previous().version;
        if (!before.empty())
            say("previous", before);
        if (compare_versions(get("skip"), version()) > 0)
            say("skipped", get("skip")); // newer, but the player went back from it: not offered

        if (!get("undone").empty())
            say("undone", get("undone")); // it didn't start, so the version before is back; said until ok()

        string arriving, broken;
        const Update local = newest_local(arriving, broken);
        WebRelease web;
        if (!value(config, "github").empty() && (now || get("web", "1") == "1"))
            try
            {
                web = newest_web(now);
            }
            catch (const Error &e)
            {
                say("offline", e.what());
            }
        if (!local.version.empty() && (web.version.empty() || compare_versions(local.version, web.version) >= 0))
        {
            say("ready", local.version);
            for (const string &n : local.notes)
                say("note", n);
        }
        else if (!web.version.empty())
        {
            // without an archive in recomp.cfg there is only a page to look at (Harry Potter: source code only)
            say(web.url.empty() ? "newer" : "ready", web.version);
            say("page", web.page);
            if (web.size)
                say("size", std::to_string(web.size));
        }
        else if (!arriving.empty())
            say("arriving", arriving);
        else if (!broken.empty())
            say("broken", broken);
    }

    void install()
    {
        string arriving, broken;
        Update update = newest_local(arriving, broken);
        WebRelease web;
        // looking by itself may be off: then only the list that "check --now" got a moment ago
        if (!value(config, "github").empty() && (get("web", "1") == "1" || asked_lately()))
            try
            {
                web = newest_web(false);
            }
            catch (const Error &)
            {
            }
        if (!web.url.empty() && (update.version.empty() || compare_versions(web.version, update.version) > 0))
            update = download(web);
        if (update.version.empty())
            throw Error(!broken.empty() ? broken : !arriving.empty() ? "Version " + arriving + " is still being copied" : "There is no new version");
        verify(update);
        apply(update, true, "");
        fs::remove_all(dir / "ready" / path_of(update.version));
        fs::remove_all(dir / "download");
        say("done", update.version);
    }

    void back()
    {
        const Update update = read_previous();
        if (update.version.empty())
            throw Error("There is no version to go back to");
        const string from = version();
        // while files move, the version before must not be the place where the replaced files go
        const fs::path source = dir / "going-back";
        fs::remove_all(source);
        fs::rename(dir / "previous", source);
        try
        {
            Update moved = update;
            moved.files = source / "files";
            verify(moved);
            // don't offer, or install by itself, the version just left
            apply(moved, false, compare_versions(from, update.version) > 0 ? from : "");
        }
        catch (...)
        {
            if (!fs::exists(dir / "previous"))
                fs::rename(source, dir / "previous");
            throw;
        }
        say("done", update.version);
    }

    // Back by itself. "undone" lets the launcher say why, until its next ok()
    void undo_trial()
    {
        const string from = version();
        back();
        state_set("undone", from);
    }

    // A launcher that is starting. True: it is new and the start before this one never got to ok(), so the version before is back
    bool starting()
    {
        if (get("trial") == "2")
            return undo_trial(), true;
        if (get("trial") == "1")
            state_set("trial", "2");
        return false;
    }

    void ok()
    {
        for (const char *key : {"trial", "undone"})
            if (!get(key).empty())
                state_set(key, "");
    }

    bool failed()
    {
        if (get("trial").empty())
            return false;
        undo_trial();
        return true;
    }

    void set(const string &key, const string &v)
    {
        if ((key != "auto" && key != "web") || (v != "0" && v != "1"))
            throw Error("set auto|web 0|1");
        state_set(key, v);
        say("done", version());
    }

private:
    fs::path root, dir;
    long ignore_pid;
    Lines config, state;
#ifdef _WIN32
    HANDLE locked = INVALID_HANDLE_VALUE;
#endif

    string version() const { return value(config, "version"); }
    string get(const string &key, const string &fallback = "") const { return value(state, key, fallback); }

    // The player went back from this version, or from a later one
    bool skipped(const string &v) const { return !get("skip").empty() && compare_versions(v, get("skip")) <= 0; }

    void state_set(const string &key, const string &v)
    {
        state.erase(std::remove_if(state.begin(), state.end(), [&](const auto &l) { return l.first == key; }), state.end());
        if (!v.empty())
            state.emplace_back(key, v);
        write_lines(dir / "state.txt", state);
    }

    // one at a time in each game's folder; let go when this program ends, however it ends
    void lock()
    {
#ifdef _WIN32
        locked = CreateFileW((dir / "lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr);
        for (int i = 0; locked == INVALID_HANDLE_VALUE && i < 250; ++i) // a check can wait 15 s for the web
        {
            Sleep(100);
            locked = CreateFileW((dir / "lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr);
        }
        if (locked == INVALID_HANDLE_VALUE)
            throw Error("Another update is running");
#else
        const int fd = open((dir / "lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd < 0)
            throw Error("Can't write in the game's folder");
        for (int i = 0; flock(fd, LOCK_EX | LOCK_NB) != 0; ++i)
        {
            if (i >= 250) // a check can wait 15 s for the web
                throw Error("Another update is running");
            usleep(100000);
        }
#endif
    }

    // Undo an install that was cut off, or finish one that only had to clean up.
    void repair()
    {
        const Lines journal = read_lines(dir / "journal.txt");
        if (!fs::exists(dir / "journal.txt"))
        {
            // going back was cut off before it began
            if (fs::exists(dir / "going-back") && !fs::exists(dir / "previous"))
                fs::rename(dir / "going-back", dir / "previous");
            return;
        }
        if (value(journal, "stage") != "changing")
            finish(journal);
        else
        {
            undo(journal);
            say("repaired", value(journal, "to"));
        }
    }

    // ---- reading an update ----
    Update read_update(const fs::path &folder, bool before = false) const
    {
        Update u;
        const Lines lines = read_lines(folder / "update.txt");
        if (value(lines, "end") != "1") // the last line: without it the file isn't whole
            return u;
        if (value(lines, "game") != value(config, "game"))
            throw Error("This update is for another game: " + value(lines, "game"));
        const string v = value(lines, "version");
        if (!good_version(v))
            throw Error("This update has no proper version");
        u.files = folder / "files";
        for (const auto &l : lines)
            if (l.first == "file")
            {
                std::stringstream in(l.second);
                Change c;
                string mode;
                in >> c.hash >> c.size >> mode;
                in.get();
                std::getline(in, c.path);
                if (!in || (c.hash != "-" && c.hash.size() != 64))
                    throw Error("The update's list is damaged");
                if (c.hash == "-")
                    c.hash.clear();
                c.runs = mode == "x";
                u.changes.push_back(c);
            }
            else if (l.first == "delete")
            {
                Change c;
                c.path = l.second;
                c.remove = true;
                u.changes.push_back(c);
            }
            else if (l.first == "expect" && l.second.size() > 65)
                u.expects.emplace_back(l.second.substr(0, 64), l.second.substr(65));
            else if (l.first == "note")
                u.notes.push_back(l.second);
        // the version before may have been kept by an older updater that protected fewer names: those files stay as they are
        if (before)
            u.changes.erase(std::remove_if(u.changes.begin(), u.changes.end(), [](const Change &c) { return is_protected(c.path); }), u.changes.end());
        std::set<string> seen;
        for (const Change &c : u.changes)
            if (!safe_path(c.path) || is_protected(c.path) || !seen.insert(c.path).second)
                throw Error("The update wants to change a file it must not touch: " + c.path);
        u.version = v;
        u.from = value(lines, "from");
        return u;
    }

    // The version to go back to; none when the game's files were changed by hand since (a release unpacked over the folder)
    Update read_previous() const
    {
        const fs::path folder = dir / "previous";
        return value(read_lines(folder / "update.txt"), "after") == version() ? read_update(folder, true) : Update();
    }

    static bool all_there(const Update &u)
    {
        std::error_code ec;
        for (const Change &c : u.changes)
            if (!c.remove && (fs::file_size(u.files / path_of(c.path), ec) != c.size || ec))
                return false;
        return true;
    }

    // The newest whole update in updates/ready that is newer than the installed version
    Update newest_local(string &arriving, string &broken) const
    {
        Update best;
        string other;
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(dir / "ready", ec))
        {
            const string name = entry.path().filename().u8string();
            if (!entry.is_directory(ec) || !good_version(name) || compare_versions(name, version()) <= 0 || skipped(name))
                continue;
            try
            {
                const Update u = read_update(entry.path());
                if (u.version.empty() || !all_there(u))
                    arriving = name;
                else if (u.version != name)
                    throw Error("The update in " + name + " says it is " + u.version);
                else if (!u.from.empty() && u.from != version())
                    other = "Version " + u.version + " was made for " + u.from + ", not for " + version();
                else if (best.version.empty() || compare_versions(u.version, best.version) > 0)
                    best = u;
            }
            catch (const std::exception &e)
            {
                broken = e.what();
            }
        }
        if (best.version.empty() && !other.empty()) // otherwise its turn comes after the one that fits
            broken = other;
        return best;
    }

    // ---- GitHub ----
    // asked at most once an hour by itself: GitHub answers 60 questions an hour
    bool asked_lately() const
    {
        const long age = long(std::time(nullptr)) - std::atol(get("asked", "0").c_str());
        return age >= 0 && age <= 3600 && fs::exists(dir / "releases.json");
    }

    WebRelease newest_web(bool now)
    {
        const string repo = value(config, "github"), asset = value(config, "asset");
        if (std::count(repo.begin(), repo.end(), '/') != 1 ||
            !std::all_of(repo.begin(), repo.end(), [](unsigned char c) { return std::isalnum(c) || std::strchr("/._-", c); }))
            throw Error("recomp.cfg names no proper repository");
        const fs::path list = dir / "releases.json";
        if (now || !asked_lately())
        {
            const fs::path temp = dir / "releases.json.new";
            fs::remove(temp);
            const char *base = std::getenv("RECOMP_UPDATE_API"); // tests: a server on this PC
            const int code = run({"curl", "-fsSL", "--proto", base ? "=http,https" : "=https", "--max-time", "15", "--max-filesize", "8000000", "-A", "recomp-update", "-H",
                                  "Accept: application/vnd.github+json", "-o", "releases.json.new", // a name without folders: Windows' curl can't read every letter
                                  string(base ? base : "https://api.github.com") + "/repos/" + repo + "/releases?per_page=20"}, dir);
            if (code != 0 || !fs::exists(temp))
                throw Error(code == 127 || code == -1 ? "curl isn't installed" : "GitHub can't be reached");
            put(temp, list);
            state_set("asked", std::to_string(std::time(nullptr)));
        }
        std::ifstream in(list, std::ios::binary);
        std::stringstream all;
        all << in.rdbuf();
        const string text = all.str();
        WebRelease best;
        for (const Json &r : JsonReader(text).read().items)
        {
            const string tag = r["tag_name"].text;
            if (r["draft"].text == "true" || !good_version(tag) || compare_versions(tag, version()) <= 0 || skipped(tag) ||
                (!best.version.empty() && compare_versions(tag, best.version) <= 0))
                continue;
            WebRelease w;
            w.version = tag;
            w.page = "https://github.com/" + repo + "/releases/tag/" + tag;
            if (!asset.empty())
            {
                for (const Json &a : r["assets"].items)
                    if (a["name"].text == asset && a["digest"].text.rfind("sha256:", 0) == 0)
                    {
                        w.url = a["browser_download_url"].text;
                        w.hash = a["digest"].text.substr(7);
                        w.size = std::strtoull(a["size"].text.c_str(), nullptr, 10);
                    }
                if (w.url.empty())
                    continue; // its archive isn't up yet
            }
            best = w;
        }
        return best;
    }

    Update download(const WebRelease &web)
    {
        const string asset = value(config, "asset");
        if (!safe_path(asset) || asset[0] == '-' || asset.find('/') != string::npos)
            throw Error("recomp.cfg is damaged");
        const fs::path work = dir / "download", archive = work / path_of(asset), out = work / "out";
        fs::remove_all(work);
        fs::create_directories(out);
        std::error_code ec;
        const auto space = fs::space(dir, ec);
        if (!ec && space.available < web.size * 5)
            throw Error("There isn't enough room on the drive for the update");
        say("progress", "0 Downloading");
        int shown = 0;
        const int code = run({"curl", "-fsSL", "--proto", std::getenv("RECOMP_UPDATE_API") ? "=http,https" : "=https", "--connect-timeout", "15", "--speed-limit", "1000", "--speed-time", "30",
                              "-A", "recomp-update", "-o", asset, web.url}, work,
                             [&]
                             {
                                 const int percent = !web.size ? 0 : int(std::min<uint64_t>(size_now(archive) * 80 / web.size, 80));
                                 if (percent > shown)
                                     say("progress", std::to_string(shown = percent) + " Downloading");
                             });
        if (code != 0)
            throw Error("The download stopped. Try again");
        if (fs::file_size(archive) != web.size || hash_file(archive) != web.hash)
        {
            fs::remove(dir / "releases.json"); // the release may have been put up again: ask anew
            throw Error("The download is damaged. Try again");
        }
        say("progress", "82 Unpacking");
        if (run({"tar", "-xmf", asset, "-C", "out"}, work) != 0)
            throw Error("The download can't be unpacked");
        fs::remove(archive);
        const fs::path top = out / path_of(value(config, "folder", "."));
        const Lines cfg = read_lines(top / "recomp.cfg");
        if (value(cfg, "game") != value(config, "game") || compare_versions(value(cfg, "version"), web.version) != 0)
            throw Error("Version " + web.version + " has to be installed by hand");
        // "try <program> <words>" in the new recomp.cfg: has to end without an error, or this PC can't run the new version
        std::vector<string> probe;
        std::stringstream words(value(cfg, "try"));
        for (string w; words >> w;)
            probe.push_back(w);
        if (!probe.empty())
        {
            if (!safe_path(probe[0]))
                throw Error("The download holds something odd: " + probe[0]);
            probe[0] = (top / path_of(probe[0])).u8string();
            if (run(probe, top, {}, 20) != 0)
                throw Error("Version " + web.version + " doesn't run on this PC. Nothing was changed");
        }
        Update u;
        u.version = value(cfg, "version");
        u.files = top;
        for (const auto &entry : fs::recursive_directory_iterator(top))
        {
            if (entry.is_directory() && !entry.is_symlink())
                continue;
            Change c;
            c.path = entry.path().lexically_relative(top).generic_u8string();
            if (!entry.is_regular_file() || entry.is_symlink() || !safe_path(c.path))
                throw Error("The download holds something odd: " + c.path);
            if (is_protected(c.path))
                continue;
            c.size = entry.file_size();
#ifndef _WIN32
            c.runs = (entry.status().permissions() & fs::perms::owner_exec) != fs::perms::none;
#endif
            const fs::path live = root / path_of(c.path);
            std::error_code e;
            if (fs::is_regular_file(live, e) && fs::file_size(live, e) == c.size && hash_file(live) == hash_file(entry.path()))
                continue; // the same file
            u.changes.push_back(c);
        }
        return u;
    }

    // ---- before anything changes ----
    void verify(const Update &u) const
    {
        if (value(config, "game").empty())
            throw Error("recomp.cfg is missing");
        const string program = running();
        if (!program.empty())
            throw Error("Close the game first (" + program + " is running)");
        for (const auto &e : u.expects)
            if (!safe_path(e.second) || !fs::is_regular_file(root / path_of(e.second)) || hash_file(root / path_of(e.second)) != e.first)
                throw Error("Version " + u.version + " doesn't fit the installed one (" + e.second + ")");
        uint64_t total = 0, done = 0;
        int shown = -1;
        bool names_version = false;
        for (const Change &c : u.changes)
            total += c.size;
        for (const Change &c : u.changes)
        {
            const fs::path live = root / path_of(c.path);
            // no way out of the game's folder through a link
            fs::path up = live.parent_path();
            while (!fs::exists(up))
                up = up.parent_path();
            const string real = fs::canonical(up).generic_u8string() + "/", home = root.generic_u8string() + "/";
            std::error_code ec;
            const auto kind = fs::symlink_status(live, ec).type();
            if (real.rfind(home, 0) != 0 || (kind != fs::file_type::not_found && kind != fs::file_type::none && kind != fs::file_type::regular))
                throw Error("A file is in the way: " + c.path);
            names_version |= c.path == "recomp.cfg" && !c.remove;
            if (c.remove)
                continue;
            const fs::path file = u.files / path_of(c.path);
            if (fs::symlink_status(file, ec).type() != fs::file_type::regular || fs::file_size(file, ec) != c.size)
                throw Error("The update isn't complete: " + c.path);
            if (c.hash.empty())
                continue;
            const string hash = hash_file(file, [&](uint64_t n)
                                          {
                                              const int percent = total ? int((done += n) * 90 / total) : 0;
                                              if (percent > shown)
                                                  say("progress", std::to_string(shown = percent) + " Checking");
                                          });
            if (hash != c.hash)
                throw Error("The update is damaged: " + c.path);
        }
        if (!names_version || compare_versions(value(read_lines(u.files / "recomp.cfg"), "version"), u.version) != 0)
            throw Error("The update doesn't name its version");
    }

    // A program from this folder that is running, other than the launcher that asked
    string running() const
    {
        const string home = root.u8string();
#ifdef _WIN32
        string found;
        HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W p{};
        p.dwSize = sizeof(p);
        for (BOOL more = Process32FirstW(all, &p); more && found.empty(); more = Process32NextW(all, &p))
        {
            if (p.th32ProcessID == GetCurrentProcessId() || long(p.th32ProcessID) == ignore_pid)
                continue;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID);
            if (!h)
                continue;
            wchar_t name[2048];
            DWORD n = 2048;
            if (QueryFullProcessImageNameW(h, 0, name, &n))
            {
                const fs::path exe(name);
                if (lower(exe.u8string()).rfind(lower(home) + "\\", 0) == 0)
                    found = exe.filename().u8string();
            }
            CloseHandle(h);
        }
        CloseHandle(all);
        return found;
#else
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator("/proc", ec))
        {
            const string pid = entry.path().filename().string();
            if (pid.find_first_not_of("0123456789") != string::npos || std::atol(pid.c_str()) == long(getpid()) || std::atol(pid.c_str()) == ignore_pid)
                continue;
            std::error_code e;
            const string exe = fs::read_symlink(entry.path() / "exe", e).u8string();
            if (!e && exe.rfind(home + "/", 0) == 0)
                return fs::path(exe).filename().u8string();
        }
        return "";
#endif
    }

    // ---- changing the game ----
    // Keep the present file in the folder of the version before. It stays in place as well where the drive can do
    // that (two names, one file), so that no moment is without it.
    static void keep(const fs::path &live, const fs::path &kept)
    {
        fs::create_directories(kept.parent_path());
#ifdef _WIN32
        put(live, kept, true); // the new file follows at once: a running program can only be replaced in these two steps
#else
        std::error_code ec;
        if (!std::getenv("RECOMP_UPDATE_NO_LINKS")) // tests
        {
            fs::create_hard_link(live, kept, ec);
            if (!ec)
                return;
        }
        // a drive that can't do that (exFAT): a copy
        const fs::path half = path_of(kept.u8string() + ".half");
        try
        {
            std::ifstream in(live, std::ios::binary);
            std::ofstream out(half, std::ios::binary | std::ios::trunc);
            std::vector<char> part(1 << 20);
            while (in.read(part.data(), std::streamsize(part.size())), in.gcount() > 0) // "out << in.rdbuf()" would not say that it stopped half-way
                out.write(part.data(), in.gcount());
            out.flush();
            if (!in.eof() || !out || fs::file_size(half) != fs::file_size(live))
                throw Error("Can't copy " + live.filename().u8string() + ". Is the drive full?");
            out.close();
            fs::permissions(half, fs::status(live).permissions(), ec); // some drives have no marks to keep
            sync_path(half);
            put(half, kept);
            sync_path(kept.parent_path());
        }
        catch (...)
        {
            fs::remove(half, ec);
            throw;
        }
#endif
    }

    // and the folders it leaves empty
    void remove_file(const fs::path &file) const
    {
        fs::remove(file);
        std::error_code ec;
        for (fs::path up = file.parent_path(); up != root && fs::is_empty(up, ec) && !ec; up = up.parent_path())
            fs::remove(up, ec);
    }

    static void step_for_tests()
    {
        // tests: stop dead after so many steps, like a power cut
        static int left = std::getenv("RECOMP_UPDATE_STOP") ? std::atoi(std::getenv("RECOMP_UPDATE_STOP")) : -1;
        if (left >= 0 && left-- == 0)
            std::_Exit(99);
    }

    static void sync_drive(const fs::path &p)
    {
#ifndef _WIN32
        const int fd = open(p.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd >= 0)
            syncfs(fd), close(fd);
#else
        (void)p;
#endif
    }

    void apply(const Update &u, bool trial, const string &skip)
    {
        say("progress", "92 Installing");
        const fs::path before = dir / "previous.new";
        fs::remove_all(before);
        fs::create_directories(before / "files");
        Lines journal = {{"stage", "changing"}, {"from", version()}, {"to", u.version}, {"source", u.files.lexically_relative(dir).generic_u8string()},
                         {"trial", trial ? "1" : ""}, {"skip", skip}};
        Lines old = {{"game", value(config, "game")}, {"version", version()}, {"after", value(read_lines(u.files / "recomp.cfg"), "version")}};
        std::vector<Change> todo;
        for (const Change &c : u.changes)
        {
            const fs::path live = root / path_of(c.path);
            const bool exists = fs::is_regular_file(live);
            if (c.remove && !exists)
                continue;
            todo.push_back(c);
            journal.emplace_back(exists ? "replace" : "add", c.path);
            if (exists)
            {
                bool runs = false;
#ifndef _WIN32
                runs = (fs::status(live).permissions() & fs::perms::owner_exec) != fs::perms::none;
#endif
                old.emplace_back("file", "- " + std::to_string(fs::file_size(live)) + (runs ? " x " : " - ") + c.path);
            }
            else
                old.emplace_back("delete", c.path);
        }
#ifdef _WIN32
        for (const Change &c : todo) // sync_drive does this elsewhere
            if (!c.remove)
                sync_path(u.files / path_of(c.path));
#endif
        old.emplace_back("end", "1");
        write_lines(before / "update.txt", old);
        sync_drive(root);
        write_lines(dir / "journal.txt", journal);
        try
        {
            step_for_tests();
            for (const Change &c : todo)
            {
                const fs::path live = root / path_of(c.path), file = u.files / path_of(c.path);
                if (fs::is_regular_file(live))
                    keep(live, before / "files" / path_of(c.path));
                step_for_tests();
                if (c.remove)
                    remove_file(live);
                else
                {
#ifndef _WIN32
                    std::error_code ec; // some drives have no marks, or not for us: then only programs matter
                    fs::permissions(file, c.runs ? fs::perms(0755) : fs::perms(0644), ec);
                    if (c.runs && access(file.c_str(), X_OK) != 0)
                        throw Error("Can't mark " + c.path + " as a program");
#endif
                    fs::create_directories(live.parent_path());
                    put(file, live);
                }
                step_for_tests();
            }
            sync_drive(root);
        }
        catch (const std::exception &)
        {
            undo(journal);
            throw;
        }
        journal[0].second = "done";
        write_lines(dir / "journal.txt", journal); // from here on the new version counts
        step_for_tests();
        finish(journal);
        config = read_lines(root / "recomp.cfg");
    }

    void finish(Lines journal)
    {
        state_set("trial", value(journal, "trial"));
        state_set("skip", value(journal, "skip"));
        step_for_tests();
        if (fs::exists(dir / "previous.new"))
        {
            const fs::path from = dir / "previous.new", to = dir / "previous";
            if (journal[0].second != "moving")
                fs::remove_all(to);
            step_for_tests();
            std::error_code ec;
            if (journal[0].second != "moving" && !std::getenv("RECOMP_UPDATE_NO_FOLDER_MOVE")) // tests
                fs::rename(from, to, ec);
            if (fs::exists(from))
            {
                // Windows: the launcher and this program are in there and running. Then the folder can't be moved, but each file can
                journal[0].second = "moving"; // from here on, don't empty "previous" again
                write_lines(dir / "journal.txt", journal);
                step_for_tests();
                std::vector<fs::path> files;
                for (const auto &entry : fs::recursive_directory_iterator(from))
                    if (!entry.is_directory() && entry.path() != from / "update.txt")
                        files.push_back(entry.path().lexically_relative(from));
                if (fs::exists(from / "update.txt"))
                    files.push_back("update.txt"); // the last one: without it there is no version to go back to
                for (const fs::path &file : files)
                {
                    fs::create_directories((to / file).parent_path());
                    put(from / file, to / file);
                    step_for_tests();
                }
                fs::remove_all(from);
            }
        }
        step_for_tests();
        fs::remove_all(dir / "going-back");
        fs::remove(dir / "journal.txt");
    }

    // Everything back as it was, the update's own files too, so that it can be tried again. Safe to repeat.
    void undo(const Lines &journal)
    {
        const fs::path before = dir / "previous.new", source = dir / path_of(value(journal, "source"));
        for (const auto &l : journal)
        {
            if ((l.first != "replace" && l.first != "add") || !safe_path(l.second))
                continue;
            const fs::path live = root / path_of(l.second), kept = before / "files" / path_of(l.second), file = source / path_of(l.second);
            const bool have = fs::is_regular_file(kept), changed = fs::is_regular_file(live) && !(have && fs::equivalent(kept, live));
            if (l.first == "replace" && !have)
                continue; // not reached yet
            if (changed && !fs::exists(file))
                try
                {
                    keep(live, file);
                }
                catch (const std::exception &) // no room for a copy
                {
                    put(live, file);
                }
            step_for_tests();
            if (changed && l.first == "add")
                remove_file(live);
            if (have)
            {
                fs::create_directories(live.parent_path()); // it may have gone with its last file
                put(kept, live);
                std::error_code ec;
                fs::remove(kept, ec); // two names of one file: moving does nothing then
            }
            step_for_tests();
        }
        sync_drive(root);
        fs::remove_all(before);
        if (fs::exists(dir / "going-back") && !fs::exists(dir / "previous"))
            fs::rename(dir / "going-back", dir / "previous");
        fs::remove(dir / "journal.txt");
    }
};

static int main_utf8(std::vector<string> args)
{
    fs::path folder;
    long pid = -1;
    std::vector<string> words;
    bool now = false;
    for (size_t i = 1; i < args.size(); ++i)
        if (args[i] == "--dir" && i + 1 < args.size())
            folder = path_of(args[++i]);
        else if (args[i] == "--pid" && i + 1 < args.size())
            pid = std::atol(args[++i].c_str());
        else if (args[i] == "--now")
            now = true;
        else
            words.push_back(args[i]);
    const string what = words.empty() ? "" : words[0];
    if (what.empty() || !std::set<string>{"check", "install", "back", "ok", "starting", "failed", "set"}.count(what))
    {
        say("error", "use: recomp-update check | install | back | set auto|web 0|1");
        return 2;
    }
    try
    {
        if (folder.empty())
        {
#ifdef _WIN32
            wchar_t name[2048];
            GetModuleFileNameW(nullptr, name, 2048);
            folder = fs::path(name).parent_path();
#else
            folder = fs::read_symlink("/proc/self/exe").parent_path();
#endif
        }
        Updater u(folder, pid);
        if (what == "check")
            u.check(now);
        else if (what == "install")
            u.install();
        else if (what == "back")
            u.back();
        else if (what == "ok")
            u.ok();
        else if (what == "starting")
            return u.starting() ? 0 : 1;
        else if (what == "failed")
            return u.failed() ? 0 : 1;
        else
            u.set(words.size() > 1 ? words[1] : "", words.size() > 2 ? words[2] : "");
        return 0;
    }
    catch (const fs::filesystem_error &e)
    {
        say("error", "Can't change " + e.path1().filename().u8string() + " in the game's folder");
        return 1;
    }
    catch (const std::exception &e)
    {
        say("error", e.what());
        return 1;
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    std::vector<string> args;
    for (int i = 0; i < argc; ++i)
        args.push_back(fs::path(std::wstring(argv[i])).u8string());
    return main_utf8(args);
}
#else
int main(int argc, char **argv) { return main_utf8(std::vector<string>(argv, argv + argc)); }
#endif
