// launcher_update.h: updates for a launcher, without any look. One header, C++17, Linux and Windows. On Windows
// launcher_update_win.cpp has to be built in as well (windows.h stays out of the launcher that way).
// It runs recomp-update beside the game, on a thread of its own, so the launcher's pictures never wait for it.
//
//   launcher_update::Updates updates(folder);           // the game's folder; look for updates at once
//   updates.poll();                                     // each picture
//   const auto &u = updates.now();                      // what to show, see Info
//   updates.install();  updates.back();  updates.look();  updates.set_auto(true);
//   if (updates.restart()) { close the window; updates.start_again(argv); }   // comes back only when that failed
//   updates.opened();                                   // once, after a few pictures: this version starts
//
// Don't let Play start the game while now().busy is true, and destroy Updates before Play replaces the launcher.
// A launcher that has its own switch for asking on the web gives it to the constructor and to set_web().
// Destroying it stops a check or a download; an install under way is finished first.
// Without recomp-update or recomp.cfg in the folder now().available stays false: show nothing about updates then.
#pragma once
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
namespace launcher_update::win // launcher_update_win.cpp; all texts are UTF-8
{
    long process();
    std::string self(); // the launcher's program
    int run(const std::vector<std::string> &words, const std::function<void(const std::string &)> &line, std::atomic<void *> &child,
            const std::atomic<bool> &stopping);
    void stop(std::atomic<void *> &child);
    bool start(const std::string &program, char **argv);
}
#else
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace launcher_update
{
    struct Info
    {
        bool available = false;         // this game can be updated
        bool busy = false;              // installing or going back: the game must not start
        bool looking = false;           // asking for a new version
        bool automatic = false;         // installs by itself when the launcher opens
        bool web = false, web_on = false; // updates come from GitHub too; asking there is on
        std::string current;            // "0.8.8"
        std::string ready;              // a version to install, or empty
        std::string newer, page;        // a version that is only on a web page (nothing to install), and that page
        std::vector<std::string> notes; // what is new, a line each
        std::string previous;           // back() changes to this one, or empty
        long long size = 0;             // of the download in bytes, 0 when it is on this PC already
        int percent = 0;                // while busy
        std::string doing;              // while busy: "Downloading", "Checking", "Installing"
        std::string error;              // the last thing that went wrong, for the player
        std::string message;            // after look(): "This is the newest version"; at the start: what "undone" says
        std::string undone;             // "0.8.9 didn't start, so 0.8.8 is back": show this on the first page, it is there until the launcher closes
    };

    // For a launcher that people start directly, without a script that looks after it: call this first in main().
    // A new version whose first start crashed is replaced by the version before, and that one starts. Costs nothing otherwise.
    inline void look_after(const std::filesystem::path &game_folder, char **argv);

    // This version is new and hasn't got as far as opened() yet.
    inline bool on_trial(const std::filesystem::path &game_folder);

    class Updates
    {
    public:
        // ask_web: the launcher's own setting for asking on the web, 1 or 0; -1: this one's (set_web) counts
        explicit Updates(const std::filesystem::path &game_folder, int ask_web = -1) : Updates(game_folder, Quiet{})
        {
            if (!shown.available)
                return;
            first = true;
            if (ask_web < 0)
                start({"check"}, false);
            else
                start({"set", "web", ask_web ? "1" : "0"}, false); // the check follows
        }
        struct Quiet {}; // for look_after(): it doesn't look for anything yet
        Updates(const std::filesystem::path &game_folder, Quiet) : folder(game_folder)
        {
#ifdef _WIN32
            program = folder / "recomp-update.exe";
            std::error_code ec;
            // the power failed at the moment it replaced itself: the one from before can still repair everything
            const std::filesystem::path kept = folder / "updates" / "previous.new" / "files" / "recomp-update.exe";
            if (!std::filesystem::exists(program, ec) && std::filesystem::exists(kept, ec))
                std::filesystem::copy_file(kept, program, ec);
#else
            program = folder / "recomp-update";
            std::error_code ec;
#endif
            if (!std::filesystem::exists(program, ec) ||
                (!std::filesystem::exists(folder / "recomp.cfg", ec) && !std::filesystem::exists(folder / "updates" / "journal.txt", ec)))
                return;
#ifndef _WIN32
            if (access(program.c_str(), X_OK) != 0) // copying can drop this mark
                std::filesystem::permissions(program, std::filesystem::perms(0755), ec);
#endif
            shown.available = true;
        }
        ~Updates()
        {
            if (running && (shown.busy ? can_stop() : command == "check")) // don't hold the player up for an answer from the web
            {
                stopping = true;
                stop();
            }
            if (worker.joinable())
                worker.join();
            if (want_ok && !again) // this version did start, even if a check was still in the way of saying so
            {
                stopping = false;
                run({utf8(program), "ok", "--dir", utf8(folder)}, [](const std::string &) {});
            }
        }
        Updates(const Updates &) = delete;
        Updates &operator=(const Updates &) = delete;

        const Info &now() const { return shown; }

        void poll()
        {
            {
                std::lock_guard<std::mutex> g(lock);
                shown.percent = percent;
                shown.doing = doing;
            }
            if (!running || !finished)
                return;
            worker.join();
            running = false;
            take();
        }

        // Closing the launcher now stops what is running, without harm. False while files are being changed.
        bool can_stop()
        {
            std::lock_guard<std::mutex> g(lock);
            return !shown.busy || (!again && (doing.empty() || doing == "Downloading"));
        }

        void look() { if (idle()) shown.error.clear(), start({"check", "--now"}, false); }
        void install() { if (shown.available && !shown.ready.empty()) ask({"install"}, true); }
        void back() { if (shown.available && !shown.previous.empty()) ask({"back"}, true); }
        // false: not now, a new version is going in
        bool set_auto(bool on) { return set("auto", on); }
        bool set_web(bool on) { return set("web", on); }
        void opened() { if (shown.available && !told && !again) told = true, want_ok = true, next(); }

        // True: this new version never got as far as opened() last time, so the one before is back. See look_after().
        bool starting() { return run({utf8(program), "starting", "--dir", utf8(folder), "--pid", std::to_string(process())}, [](const std::string &) {}) == 0; }

        // The launcher itself may be new now: close the window, then start_again().
        bool restart() const { return again; }
        void start_again(char **argv) const
        {
#ifndef _WIN32
            for (int fd = 3; fd < 1024; ++fd) // sockets of the old window
                fcntl(fd, F_SETFD, FD_CLOEXEC);
            execv(started_as.c_str(), argv);
#else
            if (win::start(started_as, argv))
                std::exit(0);
#endif
        }

    private:
        std::filesystem::path folder, program;
        Info shown;
        std::thread worker;
        std::atomic<bool> finished{false}, stopping{false};
        std::mutex lock;
        int percent = 0;          // these two under the lock
        std::string doing;
        std::vector<std::string> wish; // asked for while something else was running
        bool wish_busy = false, look_again = false;
        bool running = false, first = false, again = false, told = false, want_ok = false, asked = false;
        std::string loaded;           // the version at the first check
        std::string command, setting; // setting: "auto 1" while that is being changed
        std::vector<std::pair<std::string, std::string>> answer; // written by the worker, read after join
        // read now: after an update the system names the replaced file
#ifdef _WIN32
        std::atomic<void *> child{nullptr};
        const std::string started_as = win::self();
#else
        std::atomic<long> child{0};
        const std::string started_as = std::filesystem::read_symlink("/proc/self/exe").string();
#endif

        bool idle() const { return shown.available && !running; }

        bool set(const char *what, bool on)
        {
            return shown.available && ask({"set", what, on ? "1" : "0"}, false);
        }

        // Start it now, or right after what is running. A check is cut short: it follows again anyway.
        bool ask(const std::vector<std::string> &words, bool busy)
        {
            if (shown.busy || again)
                return false;
            if (!running)
                return start(words, busy), true;
            wish = words;
            wish_busy = busy;
            if (command == "check" && !stopping)
            {
                stopping = true;
                stop();
            }
            return true;
        }

        static std::string utf8(const std::filesystem::path &p)
        {
#ifdef _WIN32
            const auto text = p.u8string();
            return std::string(text.begin(), text.end());
#else
            return p.string();
#endif
        }

        void start(std::vector<std::string> words, bool busy)
        {
            command = words[0];
            setting = command == "set" ? words[1] + " " + words[2] : "";
            asked = words.size() > 1 && words[1] == "--now";
            if (command == "check")
                look_again = false;
            answer.clear();
            finished = false;
            running = true;
            shown.busy = busy;
            shown.looking = command == "check";
            if (busy)
                shown.error.clear(), shown.message.clear();
            {
                std::lock_guard<std::mutex> g(lock);
                percent = 0;
                doing.clear();
            }
            words.insert(words.begin(), utf8(program));
            words.insert(words.end(), {"--dir", utf8(folder), "--pid", std::to_string(process())});
            worker = std::thread([this, words]
            {
                run(words, [this](const std::string &line)
                {
                    const size_t s = line.find(' ');
                    const std::string key = line.substr(0, s), text = s == std::string::npos ? "" : line.substr(s + 1);
                    if (key == "progress")
                    {
                        std::lock_guard<std::mutex> g(lock);
                        percent = std::atoi(text.c_str());
                        doing = text.substr(std::min(text.size(), text.find(' ') + 1));
                    }
                    else
                        answer.emplace_back(key, text);
                });
                finished = true;
            });
        }

        void take()
        {
            const bool was_busy = shown.busy, cut_short = stopping && command == "check";
            shown.busy = shown.looking = false;
            stopping = false;
            std::string error, done, skipped, undone;
            for (const auto &[key, text] : answer)
                if (!was_busy && key == "repaired")
                {
                    again = shown.busy = true; // an install that was cut off is undone: this launcher may be the undone one
                    return;
                }
            if (cut_short)
                first = false, look_again = true; // the player has chosen something: nothing installs by itself now
            else if (command == "check")
            {
                Info i;
                i.available = true;
                i.error = shown.error;
                for (const auto &[key, text] : answer)
                    if (key == "current") i.current = text;
                    else if (key == "auto") i.automatic = text == "1";
                    else if (key == "web") i.web = text != "none", i.web_on = text == "1";
                    else if (key == "ready") i.ready = text;
                    else if (key == "newer") i.newer = text;
                    else if (key == "page") i.page = text;
                    else if (key == "size") i.size = std::atoll(text.c_str());
                    else if (key == "note") i.notes.push_back(text);
                    else if (key == "previous") i.previous = text;
                    else if (key == "skipped") skipped = text;
                    else if (key == "undone") undone = text;
                    else if (key == "arriving") i.message = "Version " + text + " is still being copied";
                    else if (key == "broken" || key == "offline") error = text;
                    else if (key == "error") error = text;
                i.undone = shown.undone;
                if (i.undone.empty() && !undone.empty())
                    i.undone = i.message = "Version " + undone + " didn't start, so " + i.current + " is back";
                if (i.current.empty())
                    i.available = false; // the folder can't be updated, such as a read-only one
                else if (loaded.empty())
                    loaded = i.current;
                else if (loaded != i.current)
                {
                    again = shown.busy = true; // installed after all: only the tidying up afterwards had failed
                    return;
                }
                shown = i;
                if (asked && !error.empty())
                    shown.error = error;
                else if (asked && i.ready.empty() && i.newer.empty() && i.message.empty())
                    shown.message = skipped.empty() ? "This is the newest version" : "The newest version is " + skipped + ", and you changed back from it";
                if (first && shown.automatic && !shown.ready.empty())
                {
                    first = false;
                    install();
                    return;
                }
                first = false;
            }
            else if (command != "ok")
            {
                for (const auto &[key, text] : answer)
                    if (key == "error") error = text;
                    else if (key == "done") done = text;
                if (was_busy && !done.empty())
                {
                    again = true;
                    shown.busy = true; // until the launcher has started again
                    return;
                }
                if (!done.empty() && setting.rfind("auto ", 0) == 0)
                {
                    shown.automatic = setting.back() == '1'; // no need to look again
                    return next();
                }
                if (done.empty() && (was_busy || !first))
                    shown.error = error.empty() ? "The update could not be installed" : error;
                start({"check"}, false);
                return;
            }
            next();
        }

        void next()
        {
            if (!idle() || again)
                return;
            if (want_ok)
            {
                want_ok = false;
                start({"ok"}, false);
            }
            else if (!wish.empty())
            {
                const std::vector<std::string> words = std::move(wish);
                wish.clear();
                start(words, wish_busy);
            }
            else if (look_again)
                start({"check"}, false);
        }

#ifdef _WIN32
        static long process() { return win::process(); }
        void stop() { win::stop(child); }
        int run(const std::vector<std::string> &words, const std::function<void(const std::string &)> &line) { return win::run(words, line, child, stopping); }
#else
        static long process() { return long(getpid()); }
        void stop()
        {
            if (child > 0)
                kill(pid_t(child), SIGTERM);
        }
        int run(const std::vector<std::string> &words, const std::function<void(const std::string &)> &line)
        {
            std::vector<char *> argv; // before fork: nothing may be allocated after it
            for (const std::string &w : words)
                argv.push_back(const_cast<char *>(w.c_str()));
            argv.push_back(nullptr);
            int ends[2];
            if (pipe2(ends, O_CLOEXEC) != 0)
                return -1;
            const pid_t pid = fork();
            if (pid == 0)
            {
                dup2(ends[1], 1);
                execv(argv[0], argv.data());
                _exit(127);
            }
            close(ends[1]);
            child = pid;
            if (stopping)
                stop();
            std::string text;
            char buf[512];
            for (ssize_t n; pid > 0 && (n = read(ends[0], buf, sizeof buf)) > 0;)
                for (ssize_t i = 0; i < n; ++i)
                    if (buf[i] == '\n')
                        line(text), text.clear();
                    else
                        text += buf[i];
            close(ends[0]);
            int status = -1;
            if (pid > 0)
                child = 0, waitpid(pid, &status, 0);
            return status;
        }
#endif
    };

    inline bool on_trial(const std::filesystem::path &game_folder)
    {
        std::ifstream state(game_folder / "updates" / "state.txt");
        for (std::string line; std::getline(state, line);)
            if (line.rfind("trial ", 0) == 0 && line.size() > 6)
                return true;
        return false;
    }

    inline void look_after(const std::filesystem::path &game_folder, char **argv)
    {
        if (!on_trial(game_folder))
            return;
        Updates u(game_folder, Updates::Quiet{});
        if (u.now().available && u.starting())
            u.start_again(argv);
    }
}
