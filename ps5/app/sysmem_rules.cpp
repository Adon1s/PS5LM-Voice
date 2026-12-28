// The rules for the system's memory (sysmem.hpp), without console calls.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sysmem.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace ps5lm {
namespace {

// A whole number of MiB, at most six digits, or -1.
int whole(const char * text) {
    const std::string s = text;
    return s.empty() || s.size() > 6 || s.find_first_not_of("0123456789") != std::string::npos ? -1 : std::atoi(text);
}

}  // namespace

SystemSetting system_setting(const char * mib, const char * keep, uint32_t saved_mib) {
    SystemSetting s;
    if (mib && *mib) {
        s.from = "env.txt";
        s.mib = whole(mib);
        if (s.mib < 0) {
            s.mib = 0;
            s.note = "PS5LM_SYSTEM_MIB is not a whole number of MiB, so it is off";
        } else if (s.mib > kSystemMibMax) {
            s.mib = kSystemMibMax;
            s.note = "PS5LM_SYSTEM_MIB is at most " + std::to_string(kSystemMibMax);
        }
    } else if (saved_mib > 0) {
        s.from = "Settings";
        s.mib = (int) std::min<uint32_t>(saved_mib, kSystemMibMax);
    }
    if (keep && *keep) {
        s.keep = whole(keep);
        if (s.keep < 0) {
            s.keep = kSystemKeepMib;
            s.note += std::string(s.note.empty() ? "" : "; ") + "PS5LM_SYSTEM_KEEP_MIB is not a whole number of MiB, so it is " +
                      std::to_string(kSystemKeepMib);
        }
    }
    return s;
}

int system_piece_mib(int mib) {
    return mib <= 0 ? 0 : std::clamp(mib, 64, 256);
}

bool parse_sysmem(const std::string & text, SysmemSpec & spec) {
    SysmemSpec s;
    if (text != "-" && !text.empty()) {
        for (size_t at = 0; at <= text.size();) {
            const size_t      comma = std::min(text.find(',', at), text.size());
            const std::string word  = text.substr(at, comma - at);
            const size_t      eq    = word.find('=');
            if (eq == std::string::npos || eq + 1 >= word.size() || word.size() - eq > 5 ||
                word.find_first_not_of("0123456789", eq + 1) != std::string::npos) {
                return false;
            }
            const std::string key   = word.substr(0, eq);
            const int         value = std::atoi(word.c_str() + eq + 1);
            if (key == "mib" && value >= 16 && value <= 512) {
                s.mib = value;
            } else if (key == "step" && value >= 16 && value <= 64) {
                s.step = value;
            } else if (key == "hold" && value <= 300) {
                s.hold = value;
            } else if (key == "gpu" && value <= 1) {
                s.gpu = value;
            } else {
                return false;
            }
            at = comma + 1;
        }
    }
    spec = s;
    return true;
}

int sysmem_next_step(const SysmemSpec & spec, int cap, int taken) {
    return taken + spec.step <= cap ? spec.step : 0;
}

int sysmem_cap(const SysmemSpec & spec, const SysmemReading & start) {
    return start.swap_free < 0 ? std::min(spec.mib, kSysmemBlindCap) : spec.mib;
}

double SwapWatch::fell(double seconds, double free_mib) {
    if (free_mib < 0) {
        return last_;
    }
    if (since_ < 0) {
        since_ = seconds;
        before_ = here_ = free_mib;
    } else if (seconds - since_ >= 60) {
        since_ = seconds;
        before_ = here_;  // the highest of the minute that ended
        here_ = free_mib;
    }
    here_ = std::max(here_, free_mib);
    return last_ = std::max(before_, here_) - free_mib;
}

BorrowNote parse_borrow_note(const std::string & text) {
    std::string  line = text.substr(0, text.find_first_of("\r\n"));
    const bool   back = line.rfind("back ", 0) == 0;
    line.erase(0, back ? 5 : 0);
    const size_t space = line.find(' ');
    const std::string word = line.substr(0, space);
    if (space == std::string::npos || (word != "short" && word != "loading")) {
        return {};
    }
    const int mib = whole(line.c_str() + space + 1);
    return mib > 0 && mib <= kSystemMibMax ? BorrowNote{ mib, word == "loading", back } : BorrowNote{};
}

std::string borrow_note_text(const BorrowNote & note) {
    return note.had <= 0 ? std::string() : std::string(note.back ? "back " : "") + (note.loading ? "loading " : "short ") +
                                               std::to_string(note.had) + "\n";
}

int borrow_after(int mib, const BorrowNote & note, int safe_mib) {
    return note.had > 0 ? std::min(mib, safe_mib) : mib;
}

double sysmem_total(int limit, bool no_more, double used) {
    return no_more ? used : std::max((double) limit, used);
}

std::string sysmem_stop(const SysmemReading & start, const SysmemReading & now, int taken, double swap_limit) {
    char why[160];
    // Charged to the app after all: its own pools shrank by most of what was taken.
    const double flexible = start.app_flexible >= 0 && now.app_flexible >= 0 ? start.app_flexible - now.app_flexible : 0;
    if (taken > 0 && flexible >= taken * 0.5) {
        std::snprintf(why, sizeof(why), "it comes out of the app's own flexible pool (%.0f of %d MiB)", flexible, taken);
        return why;
    }
    if (start.swap_free >= 0) {
        if (now.swap_free < 0) {
            return "the console stopped giving its free swap";
        }
        const double used = start.swap_free - now.swap_free;
        if (used > swap_limit) {
            std::snprintf(why, sizeof(why), "the system started swapping (%.0f MiB since the start)", used);
            return why;
        }
    }
    return {};
}

}  // namespace ps5lm
