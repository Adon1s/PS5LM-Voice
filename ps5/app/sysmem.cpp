// The console's side of the system's memory (sysmem.hpp).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sysmem.hpp"

#include "log.hpp"
#include "sysmem_gpu.hpp"

#include <pthread.h>
#include <sys/types.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
int    sceKernelMapNamedSystemFlexibleMemory(void ** address, size_t length, int protection, int flags, const char * name);
int    sceKernelMapFlexibleMemory(void ** address, size_t length, int protection, int flags);
int    sceKernelMprotect(void * address, size_t length, int protection);
int    sceKernelMunmap(void * address, size_t length);
int    sceKernelAvailableFlexibleMemorySize(size_t * available);
int    sceKernelAvailableDirectMemorySize(int64_t start, int64_t end, size_t alignment, int64_t * at, size_t * size);
size_t sceKernelGetDirectMemorySize(void);
// The GPU driver's (patches/mesa/0011): how much of the system's memory it may use, and how much of the app's own pool it
// keeps free by that (UINT64_MAX: the system's first).
void     radv_ps5_system_memory(uint64_t limit_bytes, uint64_t keep_bytes);
uint64_t radv_ps5_system_memory_used(void);
int    sysctlbyname(const char * name, void * old, size_t * old_size, const void * value, size_t value_size);
}

namespace ps5lm {
namespace {

constexpr size_t kPage = 16 * 1024;
constexpr double kMiB = 1048576.0;
// Above the 256 GiB the GPU driver places its own memory in (radv_ps5_platform.c: from 0x40_0000_0000) and below
// the GPU's 47-bit limit; a hint, the kernel may choose another place.
constexpr uintptr_t kHint = 0x9000000000;

std::atomic<bool> g_running{ false };

// For the model. g_start is written once, before g_limit_mib; the driver counts what is in use.
std::atomic<int>  g_limit_mib{ 0 };
std::atomic<bool> g_no_more{ false };
SysmemReading     g_start;
std::atomic<bool> g_ready{ false };  // the model is: the swap counts from here
std::atomic<bool> g_short{ false };  // the guard: the model should load again with less

std::atomic<bool> g_stop{ false };  // the request "stop"

struct Block {
    unsigned char * at;
    size_t          bytes;
};

constexpr int kSettleMs = 700;   // after a step, for the system to react
constexpr int kStuckMs  = 4000;  // a step this long will not end by itself

// What the test holds. When the system has no memory left the call for more may never return, so a watchdog then gives
// back what the test already has, which lets the system, and the call, go on.
struct Held {
    std::mutex                            lock;
    std::vector<Block>                    blocks;
    std::chrono::steady_clock::time_point step_since;
    bool                                  in_step = false, stuck = false, done = false;
    int                                   kept = 0;  // blocks the console did not take back

    void give_back() {  // under the lock
        for (const Block & b : blocks) {
            kept += sceKernelMunmap(b.at, b.bytes) != 0;
        }
        blocks.clear();
    }

    void watchdog() {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            std::lock_guard<std::mutex> guard(lock);
            if (done) {
                return;
            }
            if (in_step && !stuck && std::chrono::steady_clock::now() - step_since > std::chrono::milliseconds(kStuckMs)) {
                stuck = true;
                const size_t n = blocks.size();
                give_back();
                log_line("sysmem: a step hangs; the watchdog gave %zu blocks back\n", n);
            }
        }
    }
};

SysmemReading read_now() {
    SysmemReading r;
    size_t        size = 0;
    int64_t       at = 0;
    if (sceKernelAvailableFlexibleMemorySize(&size) == 0) {
        r.app_flexible = size / kMiB;
    }
    size = 0;
    if (sceKernelAvailableDirectMemorySize(0, (int64_t) sceKernelGetDirectMemorySize(), 2 << 20, &at, &size) == 0) {
        r.app_direct = size / kMiB;
    }
    uint64_t pages = 0;
    size = sizeof(pages);
    if (sysctlbyname("vm.swap_avail", &pages, &size, nullptr, 0) == 0 && (size == 4 || size == 8)) {
        r.swap_free = (size == 4 ? (uint32_t) pages : pages) * (double) kPage / kMiB;
    }
    return r;
}

void log_reading(const char * when, const SysmemReading & r) {
    log_line("sysmem: %-14s app flexible %.0f free, app direct %.0f free, system swap %.1f free (MiB; -1: not given)\n",
             when, r.app_flexible, r.app_direct, r.swap_free);
}

uint64_t mark(const unsigned char * page) {
    return (uint64_t) (uintptr_t) page * 0x9E3779B97F4A7C15ull ^ 0x5053354C4D;
}

// Every way of getting memory the GPU may use, on 2 MiB of the system's memory and, to compare, of the app's own: the
// console's answer to asking for the GPU's rights when mapping, and to adding them after. Protection: 1 and 2 are the
// CPU's read and write, 0x10 and 0x20 the GPU's.
void permission_table() {
    constexpr size_t kBytes = 2u << 20;
    for (const bool system : { false, true }) {
        const char * const whose = system ? "system's" : "app's own";
        for (const int asked : { 0x03, 0x13, 0x33 }) {
            void *    at = (void *) (kHint + 0x40000000);
            const int rc = system ? sceKernelMapNamedSystemFlexibleMemory(&at, kBytes, asked, 0, "ps5lm-sysmem")
                                  : sceKernelMapFlexibleMemory(&at, kBytes, asked, 0);
            if (rc != 0) {
                log_line("sysmem: table: %s memory, mapped 0x%02x: refused 0x%08x\n", whose, asked, (unsigned) rc);
                continue;
            }
            const int read_only = sceKernelMprotect(at, kBytes, 0x13);
            const int both = sceKernelMprotect(at, kBytes, 0x33);
            log_line("sysmem: table: %s memory, mapped 0x%02x: ok at %p; then GPU read 0x%08x, GPU read and write 0x%08x\n",
                     whose, asked, at, (unsigned) read_only, (unsigned) both);
            if (sceKernelMunmap(at, kBytes) != 0) {
                log_line("sysmem: table: that block was not given back\n");
            }
        }
    }
}

// The GPU's own work in `mib` MiB, in the app's memory and then in the system's. Adds a word or two on how it went.
bool gpu_work(int mib, std::string & words) {
    const size_t bytes = (size_t) mib << 20;
    double       speed[2] = {};
    bool         good = true;
    for (const int system : { 0, 1 }) {
        uint64_t used = 0;
        radv_ps5_system_memory(system ? bytes + (4u << 20) : 0, UINT64_MAX);
        const GpuCheck g = gpu_check(bytes, [&] {
            used = radv_ps5_system_memory_used();
            radv_ps5_system_memory(0, 0);  // that buffer only
        });
        radv_ps5_system_memory(0, 0);
        const bool where = system ? used >= bytes : used == 0;
        log_line("sysmem: GPU in the %s memory: %s; %d MiB, %.1f of them the system's; %zu values, %zu wrong; %.1f GB/s\n",
                 system ? "system's" : "app's own", g.ok ? "works" : g.error.c_str(), mib, used / kMiB, g.values, g.wrong,
                 g.gb_s);
        if (!g.ok || !where) {
            words = g.ok ? "the buffer was not where it should be" : g.error;
            good = false;
            break;
        }
        speed[system] = g.gb_s;
    }
    if (radv_ps5_system_memory_used() != 0) {
        log_line("sysmem: GPU: %.1f MiB of the system's memory were not given back\n", radv_ps5_system_memory_used() / kMiB);
    }
    if (good) {
        char text[96];
        std::snprintf(text, sizeof(text), "%.0f GB/s there, %.0f in the app's own memory", speed[1], speed[0]);
        words = text;
    }
    return good;
}

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

}  // namespace

void system_memory_begin(const SystemSetting & setting) {
    if (!setting.note.empty()) {
        log_line("system memory: %s\n", setting.note.c_str());
    }
    if (setting.mib <= 0) {
        return;
    }
    g_start = read_now();
    // As in the test: without the system's free swap there is no warning before it runs short.
    const int limit = sysmem_cap(SysmemSpec{ setting.mib, 16, 0, 0 }, g_start);
    radv_ps5_system_memory((uint64_t) limit << 20, (uint64_t) setting.keep << 20);
    g_limit_mib = limit;
    log_line("system memory: the model may use %d MiB of it (from %s), once the app's own pool would have less than %d MiB "
             "free in one block; the system's free swap is %.0f MiB\n", limit, setting.from.c_str(), setting.keep,
             g_start.swap_free);
}

void system_memory_ready() {
    if (g_limit_mib == 0 || g_ready) {
        return;
    }
    const double free = read_now().swap_free;
    log_line("system memory: the model is ready with %.0f MiB of it; the system's free swap is %.0f MiB, %.0f less than before "
             "the load\n", system_memory_used_mib(), free, g_start.swap_free - free);
    g_start.swap_free = free;
    g_ready = true;
}

std::string system_memory_watch() {
    if (g_limit_mib == 0 || g_no_more || !g_ready) {
        return {};
    }
    SysmemReading start, now = read_now();
    start.swap_free = g_start.swap_free;  // the swap only: the app's heap uses its flexible pool while it serves
    now.app_flexible = -1;
    const std::string why = sysmem_stop(start, now, 0);
    if (!why.empty()) {
        g_no_more = true;
        radv_ps5_system_memory(0, 0);  // what the model has there stays
        log_line("system memory: no more of it, %s; the model keeps its %.0f MiB\n", why.c_str(), system_memory_used_mib());
    }
    return why;
}

void system_memory_guard(int safe_mib, std::function<void(bool)> note, double pretend) {
    if (g_limit_mib <= safe_mib) {
        return;
    }
    if (pretend > 0) {
        radv_ps5_system_memory((uint64_t) safe_mib << 20, (uint64_t) kSystemKeepMib << 20);
        log_line("system memory: PS5LM_SYSTEM_SHORT_TEST: the model gets %d MiB at most, and 60 s after it is ready the swap "
                 "seems to fall by %.0f MiB\n", safe_mib, pretend);
    }
    std::thread([safe_mib, note = std::move(note), pretend] {
        while (!g_ready) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        const auto start = std::chrono::steady_clock::now();
        SwapWatch  watch;
        bool       noted = false;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const double seconds = ms_since(start) / 1000;
            const bool   test = pretend > 0 && seconds >= 60;
            const double free = read_now().swap_free;
            // Watched all the time, so that the figure is right once the model takes more.
            const double fell = watch.fell(seconds, test && free >= 0 ? free - pretend : free);
            const bool   more = system_memory_used_mib() > safe_mib || test;
            if (!noted && more && fell >= kShortNote) {
                noted = true;
                note(true);  // first: after this the PS5 may stand still
                log_line("system memory: the PS5 is running short: %.0f MiB of swap taken with %.0f MiB borrowed\n", fell,
                         system_memory_used_mib());
            } else if (noted && fell < kShortGone) {
                noted = false;
                note(false);
                log_line("system memory: the PS5 has enough again\n");
            }
            if (more && fell >= kShortBack) {
                radv_ps5_system_memory(0, 0);
                g_no_more = true;
                g_short = true;
                return;
            }
        }
    }).detach();
}

bool system_memory_short() {
    return g_short.exchange(false);
}

int system_memory_limit_mib() {
    return g_limit_mib;
}

int system_memory_allows(int mib) {
    return mib <= 0 ? 0 : sysmem_cap(SysmemSpec{ mib, 16, 0, 0 }, read_now());
}

double system_memory_used_mib() {
    return radv_ps5_system_memory_used() / kMiB;
}

double system_memory_total_mib() {
    return sysmem_total(g_limit_mib, g_no_more, system_memory_used_mib());
}

std::string system_memory_line() {
    if (g_limit_mib == 0) {
        return {};
    }
    char text[128];
    std::snprintf(text, sizeof(text), ", system memory %.0f of %d MiB%s, its swap free %.0f", system_memory_used_mib(),
                  g_limit_mib.load(), g_no_more ? " (no more)" : "", read_now().swap_free);
    return text;
}

void run_sysmem(const std::string & text) {
    if (text == "stop") {
        g_stop = true;
        log_line("sysmem: asked to stop\n");
        return;
    }
    if (g_limit_mib != 0) {  // the test sets the driver's limit itself
        log_line("sysmem: RESULT not run: the model may be using the system's memory (Settings, or PS5LM_SYSTEM_MIB in env.txt)\n");
        return;
    }
    if (g_running.exchange(true)) {
        log_line("sysmem: a test is already running; request dropped\n");
        return;
    }
    SysmemSpec spec;
    if (!parse_sysmem(text, spec)) {
        log_line("sysmem: RESULT not run: '%s' is not mib=16-512,step=16-64,hold=0-300,gpu=0-1\n", text.c_str());
        g_running = false;
        return;
    }
    g_stop = false;
    const SysmemReading start = read_now();
    const int cap = sysmem_cap(spec, start);
    log_line("sysmem: asked for %d MiB, taking at most %d in steps of %d, holding %d s\n", spec.mib, cap, spec.step,
             spec.hold);
    log_reading("start", start);

    Held        held;
    std::thread watchdog([&held] { held.watchdog(); });
    int         taken = 0;
    std::string why;
    while (why.empty()) {
        const int step = sysmem_next_step(spec, cap, taken);
        if (step == 0) {
            break;
        }
        const size_t bytes = (size_t) step << 20;
        void *       at = (void *) (kHint + ((uintptr_t) taken << 20));
        const auto   t = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> guard(held.lock);
            held.in_step = true;
            held.step_since = t;
        }
        const int    rc = sceKernelMapNamedSystemFlexibleMemory(&at, bytes, 3 /* read and write */, 0, "ps5lm-sysmem");
        const double map_ms = ms_since(t);
        for (size_t p = 0; rc == 0 && p < bytes; p += kPage) {  // pages count once they are written
            *(uint64_t *) ((unsigned char *) at + p) = mark((unsigned char *) at + p);
        }
        const double ms = ms_since(t);
        bool         stuck;
        {
            std::lock_guard<std::mutex> guard(held.lock);
            held.in_step = false;
            stuck = held.stuck;
            if (rc == 0) {
                held.blocks.push_back({ (unsigned char *) at, bytes });
            }
        }
        if (stuck) {
            why = "the system had no memory left for a step";
            break;
        }
        if (rc != 0) {
            char refused[64];
            std::snprintf(refused, sizeof(refused), "the console refused the memory (0x%08x)", (unsigned) rc);
            why = refused;
            break;
        }
        taken += step;
        std::this_thread::sleep_for(std::chrono::milliseconds(kSettleMs));
        const SysmemReading now = read_now();
        char                when[24];
        std::snprintf(when, sizeof(when), "%d MiB taken", taken);
        log_reading(when, now);
        log_line("sysmem: %d MiB at %p, mapped in %.1f ms, written in %.1f ms\n", step, at, map_ms, ms - map_ms);
        why = sysmem_stop(start, now, taken);
        if (why.empty() && g_stop) {
            why = "asked to stop";
        }
    }
    for (int s = 0; s < spec.hold && taken > 0 && why.empty(); ++s) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        why = g_stop ? "asked to stop" : sysmem_stop(start, read_now(), taken);
    }
    if (taken > 0) {
        log_reading("after holding", read_now());
    }

    size_t     pages = 0, wrong = 0;
    const auto t = std::chrono::steady_clock::now();
    double     check_ms = 0;  // slow when the system had moved pages out to its swap
    {
        std::lock_guard<std::mutex> guard(held.lock);
        for (const Block & b : held.blocks) {
            for (size_t p = 0; p < b.bytes; p += kPage, ++pages) {
                wrong += *(const uint64_t *) (b.at + p) != mark(b.at + p);
            }
        }
        check_ms = ms_since(t);
        held.give_back();
        held.done = true;
    }
    watchdog.join();
    const int kept = held.kept;
    log_reading("given back", read_now());
    if (spec.gpu && taken > 0) {
        permission_table();
        std::string words;
        const bool  good = gpu_work(taken, words);
        log_reading("after the GPU", read_now());
        log_line("sysmem: GPU RESULT %s: %s\n", good ? "YES" : "NO", words.c_str());
    }
    if (taken == 0) {
        log_line("sysmem: RESULT nothing taken: %s\n", why.c_str());
    } else {
        log_line("sysmem: RESULT %d MiB taken%s%s; %zu pages checked in %.1f ms, %zu wrong; %d blocks not given back\n",
                 taken, why.empty() ? ", outside the app's pools" : ", stopped: ", why.c_str(), pages, check_ms, wrong,
                 kept);
    }
    g_running = false;
}

void start_sysmem(const std::string & spec) {
    pthread_attr_t attr;
    pthread_t      thread;
    auto *         text = new std::string(spec);
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16u << 20);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    const int rc = pthread_create(&thread, &attr, [](void * arg) -> void * {
        std::unique_ptr<std::string> mine((std::string *) arg);
        run_sysmem(*mine);
        return nullptr;
    }, text);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        delete text;
        log_line("sysmem: RESULT not run: no thread (%d)\n", rc);
    }
}

}  // namespace ps5lm
