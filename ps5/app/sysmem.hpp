// PS5LM Voice: memory from the system's side, outside the app's own budget.
//
// A title gets 12,736 MiB, direct and flexible together. libkernel has a call that maps flexible memory charged to
// the system instead, sceKernelMapNamedSystemFlexibleMemory (it adds the flag 0x2000; unemu-org/openprospero reads it
// as "outside the game budget"). On 12.40 a title may use it, its GPU too (measured 2026-12-22, 64 MiB).
//
// - For the model: Settings > Borrow system memory, or PS5LM_SYSTEM_MIB in env.txt, which wins; off without either. The
//   GPU driver puts model buffers there once the app's own pool runs low (patches/mesa/0011).
// - The test: the `sysmem` request file (scripts/ps5lm-app.sh sysmem), which takes some and gives it back.
//
// The rules are apart from the console calls (sysmem_rules.cpp), so the PC can test them (sysmem_test.cpp).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace ps5lm {

// ---- for the model ----------------------------------------------------------------------------------------------------

constexpr int kSystemMibMax  = 1024;   // the most PS5LM_SYSTEM_MIB gives: what an idle PS5 spared before it swapped, in
                                       // one test (12.40, 2026-12-23). Its menus and Remote Play need about 310 of it, so
                                       // above 512 (kSystemSafeMib, settings.hpp) Settings warns first
constexpr int kSystemKeepMib = 768;    // what the app's own pool keeps free, in one block, for the app's heap

struct SystemSetting {
    int         mib  = 0;               // the most of the system's memory the model may use; 0: none
    int         keep = kSystemKeepMib;  // the system's is used when the app's own pool would have less than this free
    std::string note;                   // what was wrong with the values given, or empty
    std::string from;                   // "env.txt" or "Settings": which set mib; empty when neither did
};

// The values of PS5LM_SYSTEM_MIB and PS5LM_SYSTEM_KEEP_MIB (null: not set), and the Settings row's (settings.hpp's
// system_mib), which counts only when env.txt does not set PS5LM_SYSTEM_MIB: PS5LM_SYSTEM_MIB=0 there turns it off
// whatever the row says. A keep above the pool's size puts the model's buffers in the system's memory first, to try it
// with a model that does not need it.
SystemSetting system_setting(const char * mib, const char * keep, uint32_t saved_mib = 0);

// The pieces a model loads in, MiB, 0 for llama.cpp's own (1 GiB, which never fits there): as large as fits, up to 256.
// The driver starts each piece on a 2 MiB boundary, about 1 MiB lost a piece: in 64 MiB pieces Q2_K_XL had 92 MiB less
// free on the console, and its largest free block after the warm-up was 422 MiB instead of 744.
int system_piece_mib(int mib);

// Lets the driver use that much, after a first look at the system's swap. Once, when the GPU is open.
void system_memory_begin(const SystemSetting & setting);
// The model is ready: from here on the swap counts. While its file is read, the console moves its idle programs to the swap,
// 366 MiB in five seconds on 12.40 (2026-12-28) with nothing borrowed at all, and that is no shortage.
void        system_memory_ready();
// The main loop's, once a second: takes no more when the system has started swapping since. Then, once, why.
std::string system_memory_watch();
int         system_memory_limit_mib();  // what the model may use, 0 when off; it stays when no more is taken
int         system_memory_allows(int mib);  // what a start asking for that much would give now, for the plans
double      system_memory_used_mib();
double      system_memory_total_mib();  // what it adds to the app's own memory now: the limit, or sysmem_total()'s less
std::string system_memory_line();       // for the memory line in app.log; empty when off

// ---- more than the PS5 can always spare -------------------------------------------------------------------------------
//
// With more than 512 MiB borrowed (kSystemSafeMib, settings.hpp) the PS5 can run short once its menus open. The model
// keeps what it has, so the way out is to load it again with less. In the test of 2026-12-23 the free swap did not move
// up to 1,024 MiB and fell by 3 MiB at 1,120; at 1,152 it fell by 30 and the system stood still for 3.7 s.

constexpr double kShortNote = 8;   // MiB of swap taken in a minute or two: remember that the PS5 is running short
constexpr double kShortGone = 4;   // under this it is over
constexpr double kShortBack = 32;  // load the model again with less

// How far the system's free swap fell in the last one to two minutes. Over days it falls too, by some 370 MiB on one
// console, and that is no shortage.
class SwapWatch {
public:
    double fell(double seconds, double free_mib);  // below 0: the console did not say

private:
    double since_ = -1, before_ = 0, here_ = 0, last_ = 0;
};

// borrow.txt, for the next start of the app. "loading 1024": a load with 1,024 MiB to borrow has not finished; "short 1024":
// the PS5 was running short with that much when the app ended, by loading again or by a freeze. With "back " before it, a
// start has gone back to less since, until the row is set again.
struct BorrowNote {
    int  had     = 0;      // MiB it could borrow then; 0: nothing to say
    bool loading = false;  // the load did not finish; else the PS5 ran short
    bool back    = false;  // a start has gone back already
};
BorrowNote  parse_borrow_note(const std::string & text);
std::string borrow_note_text(const BorrowNote & note);
int         borrow_after(int mib, const BorrowNote & note, int safe_mib);  // what a start may ask for

// Watches the swap on a thread of its own, once the model is ready and while it has more than safe_mib; only for a start
// that may use more. `note` is called there: true when the PS5 runs short, false when that is over. `pretend` (MiB,
// PS5LM_SYSTEM_SHORT_TEST in env.txt) tests it: 60 s after the model is ready the swap seems to fall by that much. The model
// then gets safe_mib at most, so the PS5 is not short of anything.
void system_memory_guard(int safe_mib, std::function<void(bool)> note, double pretend = 0);
bool system_memory_short();  // true once: time to load the model again with less

// ---- the test ---------------------------------------------------------------------------------------------------------

struct SysmemSpec {
    int mib  = 64;  // how much to take in all, 16 to 512
    int step = 16;  // MiB a step, 16 to 64
    int hold = 10;  // seconds to keep it, 0 to 300
    int gpu  = 0;   // 1: then the GPU's own work in that much of it, timed (sysmem_gpu.hpp)
};

// "mib=128,step=16,hold=30,gpu=1"; "-" is the defaults. False when a word or a number is not one of these. The request
// "stop" ends a test that runs: it gives back what it has.
bool parse_sysmem(const std::string & text, SysmemSpec & spec);

// What the console says, in MiB. -1: it would not say.
struct SysmemReading {
    double app_flexible = -1;  // free in the app's own flexible pool
    double app_direct   = -1;  // largest free block of its direct pool
    double swap_free    = -1;  // the system's free swap (vm.swap_avail)
};

constexpr double kSysmemSwapLimit = 128;  // MiB of swap the system may start using before the test stops
constexpr int    kSysmemBlindCap  = 64;   // MiB at most when the console does not give its free swap

// The next step in MiB, 0 when the request is reached.
int sysmem_next_step(const SysmemSpec & spec, int cap, int taken);

// How much of the request is allowed, given the first reading.
int sysmem_cap(const SysmemSpec & spec, const SysmemReading & start);

// What the model has or may still take, in MiB: the limit, and only what it has once no more is taken.
double sysmem_total(int limit, bool no_more, double used);

// Why to stop after `taken` MiB, or empty to go on.
std::string sysmem_stop(const SysmemReading & start, const SysmemReading & now, int taken,
                        double swap_limit = kSysmemSwapLimit);

// The test itself, on the calling thread; results in app.log, the last line starts "sysmem: RESULT". One at a time.
void run_sysmem(const std::string & spec);
// The same on a thread of its own, with a stack the GPU driver's shader compiler fits in.
void start_sysmem(const std::string & spec);

}  // namespace ps5lm
