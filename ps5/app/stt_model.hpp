// PS5LM Voice: which whisper.cpp model file speech-to-text loads.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sys/stat.h>

#include <string>

namespace ps5lm {

// The user's own copy (/data/PS5LM/whisper) when it is there and not empty,
// else the one that ships in the title (/app0/assets/whisper). With neither,
// the user's path: the one to name when saying what is missing.
inline std::string pick_whisper_model(const std::string & own, const std::string & shipped) {
    const auto usable = [](const std::string & path) {
        struct stat st = {};
        return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
    };
    return !usable(own) && usable(shipped) ? shipped : own;
}

}  // namespace ps5lm
