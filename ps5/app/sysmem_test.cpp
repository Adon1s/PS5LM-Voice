// Host test for sysmem_rules.cpp: c++ -std=c++17 sysmem_test.cpp sysmem_rules.cpp && ./a.out
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sysmem.hpp"

#include <algorithm>
#include <cstdio>

using namespace ps5lm;

static int failures = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    SysmemSpec s;
    CHECK(parse_sysmem("-", s) && s.mib == 64 && s.step == 16 && s.hold == 10);
    CHECK(parse_sysmem("mib=512,step=64,hold=300", s) && s.mib == 512 && s.step == 64 && s.hold == 300);
    CHECK(parse_sysmem("hold=0", s) && s.hold == 0 && s.mib == 64 && s.gpu == 0);
    CHECK(parse_sysmem("gpu=1,mib=32", s) && s.gpu == 1 && s.mib == 32);
    // Refused, and the settings stay as they were.
    s = SysmemSpec{ 128, 32, 5 };
    for (const char * bad : { "mib=513", "mib=15", "mib=0", "step=8", "step=65", "hold=301", "mib", "mib=", "=64", "gib=1",
                              "mib=64,", ",mib=64", "mib=-64", "mib=6 4", "mib=0x40", "mib=99999", "mib=64;hold=1", "all", "gpu=2", "gpu=",
                              "mib=1536", "limit=1", "limit=1,mib=1024", "limit=0", "stop" }) {
        if (parse_sysmem(bad, s)) {
            std::fprintf(stderr, "accepted: %s\n", bad);
            ++failures;
        }
    }
    CHECK(s.mib == 128 && s.step == 32 && s.hold == 5);

    // Without the system's free swap there is no warning before a freeze: a small cap.
    const SysmemReading start{ 60, 1000, 10395 }, blind{ 60, 1000, -1 };
    s = SysmemSpec{ 512, 64, 0 };
    CHECK(sysmem_cap(s, start) == 512);
    CHECK(sysmem_cap(s, blind) == kSysmemBlindCap);
    s.mib = 32;
    CHECK(sysmem_cap(s, blind) == 32);

    // Goes on while neither the app's pool nor the swap moves much.
    CHECK(sysmem_stop(start, start, 0).empty());
    CHECK(sysmem_stop(start, { 58, 900, 10395 }, 16).empty());
    CHECK(sysmem_stop(start, { 60, 1000, 10395 - 128 }, 256).empty());
    CHECK(sysmem_stop(start, { 60, 1000, 10500 }, 256).empty());  // the system gave swap back
    CHECK(sysmem_stop(blind, blind, 64).empty());
    // Charged to the app.
    CHECK(!sysmem_stop(start, { 44, 1000, 10395 }, 16).empty());
    CHECK(sysmem_stop(start, { 44, 1000, 10395 }, 16).find("own flexible pool") != std::string::npos);
    // The system swaps, or stops saying.
    CHECK(sysmem_stop(start, { 60, 1000, 10395 - 129 }, 256).find("swapping") != std::string::npos);
    CHECK(!sysmem_stop(start, { 60, 1000, -1 }, 256).empty());

    // The request's steps, up to what is allowed.
    CHECK(sysmem_next_step(SysmemSpec{ 64, 16, 0, 0 }, 64, 0) == 16 && sysmem_next_step(SysmemSpec{ 64, 16, 0, 0 }, 64, 48) == 16);
    CHECK(sysmem_next_step(SysmemSpec{ 64, 16, 0, 0 }, 64, 64) == 0);
    CHECK(sysmem_next_step(SysmemSpec{ 512, 64, 0, 0 }, kSysmemBlindCap, 64) == 0);
    CHECK(sysmem_next_step(SysmemSpec{ 100, 64, 0, 0 }, 100, 64) == 0);  // no step past the request

    // The PS5 running short with more than 512 borrowed. The limit test's own figures: 1,024 taken, 1,120, 1,152.
    {
        SwapWatch w;
        CHECK(w.fell(0, 10030.4) == 0 && w.fell(1, 10030.4) == 0);
        CHECK(w.fell(2, 10027.9) < kShortGone);
        CHECK(w.fell(3, 10000.7) > kShortNote && w.fell(3.1, 10000.7) < kShortBack);
        CHECK(w.fell(4, 9720) > kShortBack);      // the menus open
        CHECK(w.fell(5, -1) > kShortBack);        // no answer: as before
        CHECK(w.fell(70, 9720) > kShortBack);     // still in the last two minutes
        CHECK(w.fell(131, 9720) < kShortGone);    // and then over
        CHECK(w.fell(132, 10030) == 0 && w.fell(133, 10000) == 30);  // given back, and taken again
    }
    {   // A drift of 370 MiB in two days is no shortage, at any moment of it.
        SwapWatch w;
        double    most = 0;
        for (int s = 0; s <= 2 * 86400; ++s) {
            most = std::max(most, w.fell(s, 10399 - 370.0 * s / (2 * 86400)));
        }
        CHECK(most < kShortGone);
    }
    {   // 30 MiB in half a minute is seen wherever the minutes begin.
        for (int from = 0; from < 180; ++from) {
            SwapWatch w;
            double    most = 0;
            for (int s = 0; s < 300; ++s) {
                most = std::max(most, w.fell(s, 10000 - std::clamp(s - from, 0, 32)));
            }
            CHECK(most >= kShortBack);
        }
    }
    {   // borrow.txt
        const BorrowNote none = parse_borrow_note(""), was = parse_borrow_note("short 1024\n"), back = parse_borrow_note("back short 768");
        const BorrowNote load = parse_borrow_note("loading 1024\r\n"), both = parse_borrow_note("back loading 1024");
        CHECK(none.had == 0 && was.had == 1024 && !was.back && !was.loading && back.had == 768 && back.back && !back.loading);
        CHECK(load.had == 1024 && load.loading && !load.back && both.had == 1024 && both.loading && both.back);
        CHECK(borrow_note_text(none).empty());
        for (const char * text : { "short 1024\n", "back short 768\n", "loading 1024\n", "back loading 1024\n" }) {
            CHECK(borrow_note_text(parse_borrow_note(text)) == text);
        }
        for (const char * bad : { "short", "back ", "back 1024", "back back short 1", "1024", "short 0", "short 4096", "short -1",
                                  "short 1024 MB", "long 1024", "\n", " 5", "\nshort 1024" }) {
            CHECK(parse_borrow_note(bad).had == 0);
        }
        CHECK(borrow_after(1024, none, 512) == 1024 && borrow_after(1024, was, 512) == 512 && borrow_after(1024, back, 512) == 512);
        CHECK(borrow_after(256, was, 512) == 256 && borrow_after(0, was, 512) == 0);
    }

    // For the model: off unless env.txt gives a number, at most 1,024, and a wrong value is said and not used.
    CHECK(system_setting(nullptr, nullptr).mib == 0 && system_setting(nullptr, nullptr).note.empty());
    CHECK(system_setting("", "").mib == 0 && system_setting("", "").keep == kSystemKeepMib && system_setting("", "").note.empty());
    CHECK(system_setting("0", nullptr).mib == 0 && system_setting("0", nullptr).note.empty());
    CHECK(system_setting("128", nullptr).mib == 128 && system_setting("128", nullptr).keep == kSystemKeepMib);
    CHECK(system_setting("512", "0").mib == 512 && system_setting("512", "0").keep == 0 && system_setting("512", "0").note.empty());
    CHECK(system_setting("128", "99999").keep == 99999);
    CHECK(system_setting("1024", nullptr).mib == 1024 && system_setting("1024", nullptr).note.empty());
    CHECK(system_setting("1025", nullptr).mib == kSystemMibMax && !system_setting("1025", nullptr).note.empty());
    CHECK(system_setting(nullptr, nullptr, 1024).mib == 1024 && sysmem_cap(SysmemSpec{ 1024, 16, 0, 0 }, start) == 1024);
    for (const char * bad : { "-1", "on", "128 ", " 128", "128MiB", "0x80", "1.5", "1000000" }) {
        CHECK(system_setting(bad, nullptr).mib == 0 && !system_setting(bad, nullptr).note.empty());
        CHECK(system_setting("128", bad).mib == 128 && system_setting("128", bad).keep == kSystemKeepMib);
        CHECK(!system_setting("128", bad).note.empty());
    }
    // The Settings row counts when env.txt says nothing; env.txt wins, its 0 too.
    CHECK(system_setting(nullptr, nullptr, 256).mib == 256 && system_setting(nullptr, nullptr, 256).from == "Settings");
    CHECK(system_setting("", nullptr, 512).mib == 512 && system_setting("", nullptr, 512).keep == kSystemKeepMib);
    CHECK(system_setting(nullptr, nullptr, 4096).mib == kSystemMibMax);
    CHECK(system_setting(nullptr, nullptr, 0).mib == 0 && system_setting(nullptr, nullptr, 0).from.empty());
    CHECK(system_setting("128", nullptr, 512).mib == 128 && system_setting("128", nullptr, 512).from == "env.txt");
    CHECK(system_setting("0", nullptr, 512).mib == 0 && system_setting("0", nullptr, 512).from == "env.txt");
    CHECK(system_setting("on", nullptr, 512).mib == 0 && !system_setting("on", nullptr, 512).note.empty());
    CHECK(system_setting(nullptr, "0", 128).mib == 128 && system_setting(nullptr, "0", 128).keep == 0);
    // The memory total: all it may borrow, borrowed yet or not; only what it has once the system runs short.
    CHECK(sysmem_total(0, false, 0) == 0 && sysmem_total(512, false, 0) == 512 && sysmem_total(512, false, 402) == 512);
    CHECK(sysmem_total(512, true, 402) == 402 && sysmem_total(512, true, 0) == 0);
    // Pieces that fit there, as few as can be.
    CHECK(system_piece_mib(0) == 0 && system_piece_mib(16) == 64 && system_piece_mib(128) == 128);
    CHECK(system_piece_mib(256) == 256 && system_piece_mib(300) == 256 && system_piece_mib(512) == 256 &&
          system_piece_mib(1024) == 256);
    // While it serves only the swap counts: the app's own flexible pool is not looked at (its heap draws on it).
    CHECK(sysmem_stop({ -1, -1, 10395 }, { -1, 700, 10395 }, 0).empty());
    CHECK(!sysmem_stop({ -1, -1, 10395 }, { -1, 700, 10395 - 129 }, 0).empty());

    if (failures == 0) {
        std::puts("sysmem_test: ok");
    }
    return failures != 0;
}
