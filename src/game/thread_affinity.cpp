// Keeps the threads on the frame's critical path on the fast cores (Android only).
//
// The Unisoc T620 in the K56 has two Cortex-A76 cores (cpu6-7, 2.2 GHz) and six Cortex-A55 cores (1.8 GHz, about
// half the speed per clock). Each frame runs the game logic ("[Game] MAIN"), then the display list interpreter
// ("Gfx Thread", the busiest thread) and RT64's frame builder ("RT64 Workload"), largely one after the other, at
// 15-40% of a core each. At that load the scheduler often leaves them on the small cores, which stretches every
// frame. This pins exactly those threads to the cores with the highest maximum frequency and leaves every other
// thread where the system puts it.
//
// The same threads also get an Android Dynamic Performance Framework session (ADPF, Android 13+): every frame the
// game reports how long it took against a 30 fps target, and when frames run long the system raises the clocks
// for those threads before the frame rate drops, instead of waiting for its load average to catch up. The API is
// looked up at run time, so the APK still starts on Android 9-12 (pinning alone there).
//
// Called from the per-frame game hook (gfx_sync.cpp); the threads are found once after start-up and then every few
// seconds, which also catches threads that are created again (renderer restart after the app comes back).

#include <cstdint>

#ifdef __ANDROID__
#include <dirent.h>
#include <dlfcn.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
    const char *const PinnedThreads[] = { "[Game] MAIN", "Gfx Thread", "RT64 Workload" };
    constexpr int64_t TargetFrameNanos = 33333333; // 30 fps, the game's own rate

    // ADPF, resolved from libandroid.so at run time (minSdk is 28, the API is 33+).
    struct PerformanceHint {
        using GetManager = void *(*)();
        using CreateSession = void *(*)(void *, const int32_t *, size_t, int64_t);
        using ReportActual = int (*)(void *, int64_t);
        using CloseSession = void (*)(void *);

        GetManager getManager = nullptr;
        CreateSession createSession = nullptr;
        ReportActual reportActual = nullptr;
        CloseSession closeSession = nullptr;
        void *manager = nullptr;
        void *session = nullptr;
        std::vector<int32_t> tids;

        bool load() {
            void *lib = dlopen("libandroid.so", RTLD_NOW);
            if (lib == nullptr) {
                return false;
            }
            getManager = reinterpret_cast<GetManager>(dlsym(lib, "APerformanceHint_getManager"));
            createSession = reinterpret_cast<CreateSession>(dlsym(lib, "APerformanceHint_createSession"));
            reportActual = reinterpret_cast<ReportActual>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
            closeSession = reinterpret_cast<CloseSession>(dlsym(lib, "APerformanceHint_closeSession"));
            if ((getManager == nullptr) || (createSession == nullptr) || (reportActual == nullptr) || (closeSession == nullptr)) {
                return false;
            }
            manager = getManager();
            return manager != nullptr;
        }

        // (Re)creates the session when the set of threads changed.
        void update(const std::vector<int32_t> &found) {
            if ((manager == nullptr) || found.empty() || (found == tids)) {
                return;
            }
            if (session != nullptr) {
                closeSession(session);
            }
            tids = found;
            session = createSession(manager, tids.data(), tids.size(), TargetFrameNanos);
            fprintf(stderr, "EWJ3D: performance hint session %s for %zu threads\n", (session != nullptr) ? "on" : "unavailable", tids.size());
        }
    };

    PerformanceHint &hint() {
        static PerformanceHint instance;
        static bool loaded = false;
        if (!loaded) {
            loaded = true;
            if (!instance.load()) {
                fprintf(stderr, "EWJ3D: performance hint API not available\n");
            }
        }
        return instance;
    }

    bool big_core_mask(cpu_set_t &mask) {
        long best = 0;
        long freqs[CPU_SETSIZE] = {};
        const long cpuCount = sysconf(_SC_NPROCESSORS_CONF);
        for (long c = 0; (c < cpuCount) && (c < CPU_SETSIZE); c++) {
            char path[96];
            snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%ld/cpufreq/cpuinfo_max_freq", c);
            FILE *fp = fopen(path, "r");
            if (fp == nullptr) {
                continue;
            }
            if (fscanf(fp, "%ld", &freqs[c]) != 1) {
                freqs[c] = 0;
            }
            fclose(fp);
            if (freqs[c] > best) {
                best = freqs[c];
            }
        }

        CPU_ZERO(&mask);
        int fastCount = 0;
        for (long c = 0; (c < cpuCount) && (c < CPU_SETSIZE); c++) {
            if ((best > 0) && (freqs[c] == best)) {
                CPU_SET(c, &mask);
                fastCount++;
            }
        }

        // Nothing to gain when every core is the same (or the frequencies are unreadable).
        return (fastCount > 0) && (fastCount < cpuCount);
    }

    void pin_threads() {
        static bool checked = false;
        static bool useful = false;
        static cpu_set_t mask;
        if (!checked) {
            checked = true;
            useful = big_core_mask(mask);
            fprintf(stderr, "EWJ3D: fast-core pinning %s\n", useful ? "on" : "off (no faster cores)");
        }

        std::vector<int32_t> found;

        DIR *dir = opendir("/proc/self/task");
        if (dir == nullptr) {
            return;
        }
        while (dirent *entry = readdir(dir)) {
            const pid_t tid = pid_t(atoi(entry->d_name));
            if (tid <= 0) {
                continue;
            }
            char path[64];
            char name[32] = {};
            snprintf(path, sizeof(path), "/proc/self/task/%d/comm", tid);
            FILE *fp = fopen(path, "r");
            if (fp == nullptr) {
                continue;
            }
            if (fgets(name, sizeof(name), fp) == nullptr) {
                name[0] = '\0';
            }
            fclose(fp);
            name[strcspn(name, "\n")] = '\0';
            for (const char *pinned : PinnedThreads) {
                if (strcmp(name, pinned) == 0) {
                    found.push_back(int32_t(tid));
                    if (useful) {
                        sched_setaffinity(tid, sizeof(mask), &mask);
                    }
                }
            }
        }
        closedir(dir);
        std::sort(found.begin(), found.end()); // directory order is not stable
        hint().update(found);
    }
}

extern "C" void ewj3d_pin_fast_cores(void) {
    static uint32_t frame = 0;
    // About 2 s after the first frame, then every 10 s.
    if ((frame++ % 600) == 120) {
        pin_threads();
    }
}

// End of a game frame (the renderer has read it): report the time since the previous one.
extern "C" void ewj3d_frame_done(void) {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point previous{};
    const Clock::time_point now = Clock::now();
    const int64_t nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count();
    previous = now;

    PerformanceHint &h = hint();
    // Skip pauses (menus, loading, the app in the background): they say nothing about frame cost.
    if ((h.session != nullptr) && (nanos > 0) && (nanos < 500000000)) {
        h.reportActual(h.session, nanos);
    }
}
#else
extern "C" void ewj3d_pin_fast_cores(void) {}
extern "C" void ewj3d_frame_done(void) {}
#endif
