// PS5LM Voice: the speech models push-to-talk can use, which file each one is,
// and which one a take gets.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sys/stat.h>

#include <string>

namespace ps5lm {

// One speech model of the Settings row. The memory is what the app's heap holds, in MiB: `held` once it is loaded, `most`
// while it writes down the longest take (30 s), `block` the largest single piece of it.
struct SpeechModel {
    const char * id;     // in settings.json
    const char * label;  // on the TV
    const char * name;   // ggml-<name>.bin
    int          held;
    int          most;
    int          block;
};

// OpenAI's Whisper base.en: on the console 152 MiB loaded, about 210 while it works.
inline constexpr SpeechModel kSpeechSmall = { "small", "Small", "base.en-q5_1", 152, 210, 64 };
// Moondream's Parakeet Ultra: on a PC 415 MiB loaded, 450 for a 6 s take, 612 for 30 s.
inline constexpr SpeechModel kSpeechLarge = { "large", "Large", "parakeet-ultra-q4_k", 415, 612, 300 };

// Kept free beside the large one: a photo or a long prompt at the same time needs some.
inline constexpr int kSpeechMargin = 100;

inline const SpeechModel & speech_model(const std::string & id) {
    return id == kSpeechLarge.id ? kSpeechLarge : kSpeechSmall;
}

// What a model holds after a take of this many seconds: its buffers keep the size of the last one.
inline int speech_holds(const SpeechModel & model, double seconds) {
    const double part = seconds < 0 ? 0 : seconds > 30 ? 1 : seconds / 30;
    return model.held + (int) ((model.most - model.held) * part);
}

// What a plan keeps free for the chosen model beyond the small one, which the planner's reserve already holds.
inline double speech_extra_gib(const std::string & id) {
    return (speech_model(id).most - kSpeechSmall.most) / 1024.0;
}

// Why a take gets the model it gets.
enum class SpeechWhy {
    chosen,   // the one Settings asks for
    memory,   // the small one: too little memory is free for the large one
    file,     // the other one: the chosen one's file is not there
};

struct SpeechPick {
    const SpeechModel * model = nullptr;  // null: no speech model at all
    SpeechWhy           why = SpeechWhy::chosen;
};

// The model for the next take. `largest_mib` and `free_mib`: the pool's largest free block and all of what is free;
// negative when nobody can say. The small one is never refused: it is what there was before there was a choice.
inline SpeechPick pick_speech(const SpeechModel & wanted, bool small_there, bool large_there, int largest_mib, int free_mib) {
    const bool        large = &wanted == &kSpeechLarge || std::string(wanted.id) == kSpeechLarge.id;
    const auto        room = [&] {
        return (largest_mib < 0 || largest_mib >= kSpeechLarge.block + kSpeechMargin / 2) &&
               (free_mib < 0 || free_mib >= kSpeechLarge.most + kSpeechMargin);
    };
    if (large && large_there) {
        if (room()) {
            return { &kSpeechLarge, SpeechWhy::chosen };
        }
        if (small_there) {
            return { &kSpeechSmall, SpeechWhy::memory };
        }
        return { nullptr, SpeechWhy::memory };
    }
    if (small_there) {
        return { &kSpeechSmall, large ? SpeechWhy::file : SpeechWhy::chosen };
    }
    if (!large && large_there && room()) {
        return { &kSpeechLarge, SpeechWhy::file };
    }
    return { nullptr, SpeechWhy::file };
}

// Which engine reads a file: NVIDIA's Parakeet has its own (whisper.cpp's parakeet.h); the name says so.
inline bool is_parakeet(const std::string & path) {
    const size_t slash = path.rfind('/');
    return path.find("parakeet", slash == std::string::npos ? 0 : slash + 1) != std::string::npos;
}

// The user's own copy (/data/PS5LM/whisper) when it is there and not empty,
// else the one that ships in the title (/app0/assets/whisper). With neither,
// the user's path: the one to name when saying what is missing.
inline std::string pick_speech_file(const std::string & own, const std::string & shipped) {
    const auto usable = [](const std::string & path) {
        struct stat st = {};
        return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
    };
    return !usable(own) && usable(shipped) ? shipped : own;
}

}  // namespace ps5lm
