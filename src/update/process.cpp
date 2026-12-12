// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/process.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#ifndef _WIN32
#include <cerrno>
#include <csignal>
#include <ctime>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace nr {
namespace upd {

std::string ProcessResult::describe() const {
    if (!started) return "not started: " + error;
    if (cancelled) return "cancelled";
    if (timedOut) return "timed out";
    if (signal != 0) return "signal " + std::to_string(signal);
    return "exit " + std::to_string(exitCode);
}

#ifdef _WIN32

bool canRunProcesses() { return false; }

ProcessResult runProcess(const std::vector<std::string>&, double, const std::atomic<bool>*, size_t,
                         const std::vector<std::string>&, const std::function<void()>&) {
    ProcessResult r;
    r.error = "this build does not run other programs";
    return r;
}

#else

namespace {

double now() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}

// The descriptors open in this process that a child would inherit (no close-on-exec flag).
std::vector<int> inheritedDescriptors(int keepA, int keepB) {
    std::vector<int> fds;
    DIR* d = opendir("/proc/self/fd");
    if (!d) return fds;
    const int own = dirfd(d);
    while (dirent* e = readdir(d)) {
        char* end = nullptr;
        const long fd = std::strtol(e->d_name, &end, 10);
        if (!end || *end != '\0' || end == e->d_name) continue;
        if (fd <= 2 || fd == own || fd == keepA || fd == keepB) continue;
        const int flags = fcntl(int(fd), F_GETFD);
        if (flags >= 0 && !(flags & FD_CLOEXEC)) fds.push_back(int(fd));
    }
    closedir(d);
    return fds;
}

// The app's environment with `extra` put in (replacing a variable of the same name).
std::vector<std::string> environmentWith(const std::vector<std::string>& extra) {
    std::vector<std::string> env;
    for (char** e = environ; e && *e; ++e) {
        const std::string entry(*e);
        const size_t eq = entry.find('=');
        bool replaced = false;
        for (const std::string& x : extra) {
            const size_t xeq = x.find('=');
            if (eq != std::string::npos && xeq == eq && x.compare(0, xeq, entry, 0, eq) == 0) replaced = true;
        }
        if (!replaced) env.push_back(entry);
    }
    for (const std::string& x : extra) env.push_back(x);
    return env;
}

void stop(pid_t pid) {
    kill(-pid, SIGTERM);
    kill(pid, SIGTERM);
    const double until = now() + 1.0;
    int status = 0;
    while (now() < until) {
        if (waitpid(pid, &status, WNOHANG) == pid) return;
        usleep(20000);
    }
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
}

void take(std::string& into, const char* buf, size_t n, size_t maxOutput) {
    if (into.size() < maxOutput) into.append(buf, std::min(n, maxOutput - into.size()));
}

}  // namespace

bool canRunProcesses() { return true; }

ProcessResult runProcess(const std::vector<std::string>& argv, double timeoutSeconds, const std::atomic<bool>* cancel,
                         size_t maxOutput, const std::vector<std::string>& env, const std::function<void()>& tick) {
    ProcessResult r;
    if (argv.empty()) {
        r.error = "nothing to run";
        return r;
    }
    int out[2];
    if (pipe(out) != 0) {
        r.error = std::string("pipe: ") + std::strerror(errno);
        return r;
    }
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    fcntl(out[1], F_SETFD, FD_CLOEXEC);
    fcntl(out[0], F_SETFL, fcntl(out[0], F_GETFL) | O_NONBLOCK);

    std::vector<std::string> envStrings = environmentWith(env);
    std::vector<char*> envp;
    for (std::string& s : envStrings) envp.push_back(&s[0]);
    envp.push_back(nullptr);
    std::vector<std::string> args(argv);
    std::vector<char*> cargv;
    for (std::string& s : args) cargv.push_back(&s[0]);
    cargv.push_back(nullptr);

    pid_t pid = -1;
    int err = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&fa, out[1], 1);
        posix_spawn_file_actions_adddup2(&fa, out[1], 2);
        // A descriptor closed by another thread meanwhile makes the spawn fail; the second
        // attempt then leaves them open rather than not running at all.
        if (attempt == 0)
            for (int fd : inheritedDescriptors(out[0], out[1])) posix_spawn_file_actions_addclose(&fa, fd);
        posix_spawnattr_t attr;
        posix_spawnattr_init(&attr);
        sigset_t none, all;
        sigemptyset(&none);
        sigfillset(&all);
        sigdelset(&all, SIGKILL);
        sigdelset(&all, SIGSTOP);
        posix_spawnattr_setsigmask(&attr, &none);
        posix_spawnattr_setsigdefault(&attr, &all);
        posix_spawnattr_setpgroup(&attr, 0);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETPGROUP);
        err = posix_spawnp(&pid, cargv[0], &fa, &attr, cargv.data(), envp.data());
        posix_spawnattr_destroy(&attr);
        posix_spawn_file_actions_destroy(&fa);
        if (err != EBADF) break;
    }
    close(out[1]);
    if (err != 0) {
        close(out[0]);
        r.error = argv[0] + ": " + std::strerror(err);
        return r;
    }
    r.started = true;

    const double start = now();
    char buf[4096];
    int status = 0;
    bool exited = false;
    while (!exited) {
        pollfd p;
        p.fd = out[0];
        p.events = POLLIN;
        p.revents = 0;
        poll(&p, 1, 50);
        if (tick) tick();
        for (;;) {
            const ssize_t n = read(out[0], buf, sizeof buf);
            if (n <= 0) break;
            take(r.output, buf, size_t(n), maxOutput);
        }
        const pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            exited = true;
            break;
        }
        if (w < 0 && errno != EINTR) {
            // Someone else reaped it; nothing more can be learned.
            r.error = std::string("waitpid: ") + std::strerror(errno);
            close(out[0]);
            return r;
        }
        if (cancel && cancel->load()) {
            stop(pid);
            r.cancelled = true;
            break;
        }
        if (timeoutSeconds > 0.0 && now() - start > timeoutSeconds) {
            stop(pid);
            r.timedOut = true;
            break;
        }
    }
    // What is left in the pipe; a grandchild holding it open is not waited for long.
    const double drainUntil = now() + 0.3;
    while (now() < drainUntil) {
        const ssize_t n = read(out[0], buf, sizeof buf);
        if (n == 0) break;
        if (n < 0) {
            if (errno != EAGAIN && errno != EINTR) break;
            usleep(10000);
            continue;
        }
        take(r.output, buf, size_t(n), maxOutput);
    }
    close(out[0]);
    if (exited) {
        if (WIFEXITED(status)) r.exitCode = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) r.signal = WTERMSIG(status);
    }
    return r;
}

#endif

}  // namespace upd
}  // namespace nr
