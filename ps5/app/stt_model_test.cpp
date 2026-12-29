// Host test for stt_model.hpp: c++ -std=c++17 stt_model_test.cpp && ./a.out
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stt_model.hpp"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using ps5lm::pick_speech_file;

static int failures = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    char dir[] = "/tmp/stt-model-XXXXXX";
    if (!mkdtemp(dir)) {
        std::perror("mkdtemp");
        return 1;
    }
    const std::string own = std::string(dir) + "/own.bin", shipped = std::string(dir) + "/shipped.bin";

    CHECK(pick_speech_file(own, shipped) == own);  // neither: the path the message names

    std::ofstream(shipped) << "model";
    CHECK(pick_speech_file(own, shipped) == shipped);  // a fresh install

    std::ofstream(own).flush();
    CHECK(pick_speech_file(own, shipped) == shipped);  // an empty file is not a model

    std::ofstream(own) << "mine";
    CHECK(pick_speech_file(own, shipped) == own);  // the user's copy wins

    std::filesystem::remove(shipped);
    CHECK(pick_speech_file(own, shipped) == own);  // as before the title shipped one

    std::filesystem::remove(own);
    std::filesystem::create_directory(own);
    std::ofstream(shipped) << "model";
    CHECK(pick_speech_file(own, shipped) == shipped);  // a folder of that name

    std::filesystem::remove_all(dir);

    // Which one a take gets: small, large, and what stands in for the large one.
    using namespace ps5lm;
    const auto is = [](const SpeechPick & p, const SpeechModel * model, SpeechWhy why) { return p.model == model && p.why == why; };
    CHECK(is(pick_speech(speech_model("small"), true, true, 5000, 5000), &kSpeechSmall, SpeechWhy::chosen));
    CHECK(is(pick_speech(speech_model("small"), true, true, 0, 0), &kSpeechSmall, SpeechWhy::chosen));  // as before
    CHECK(is(pick_speech(speech_model("large"), true, true, 820, 959), &kSpeechLarge, SpeechWhy::chosen));  // Steven's PS5
    CHECK(is(pick_speech(speech_model("large"), true, true, 820, 700), &kSpeechSmall, SpeechWhy::memory));
    CHECK(is(pick_speech(speech_model("large"), true, true, 300, 959), &kSpeechSmall, SpeechWhy::memory));  // in too small pieces
    CHECK(is(pick_speech(speech_model("large"), true, true, -1, -1), &kSpeechLarge, SpeechWhy::chosen));  // nobody can say
    CHECK(is(pick_speech(speech_model("large"), true, false, 5000, 5000), &kSpeechSmall, SpeechWhy::file));
    CHECK(is(pick_speech(speech_model("large"), false, true, 100, 100), nullptr, SpeechWhy::memory));
    CHECK(is(pick_speech(speech_model("small"), false, true, 5000, 5000), &kSpeechLarge, SpeechWhy::file));
    CHECK(is(pick_speech(speech_model("small"), false, false, 5000, 5000), nullptr, SpeechWhy::file));
    CHECK(&speech_model("") == &kSpeechSmall && &speech_model("huge") == &kSpeechSmall);
    CHECK(speech_holds(kSpeechLarge, 0) == 415 && speech_holds(kSpeechLarge, 30) == 612 && speech_holds(kSpeechLarge, 99) == 612);
    CHECK(speech_holds(kSpeechLarge, 12) > 485 && speech_holds(kSpeechLarge, 12) < 500);  // 490 measured
    CHECK(speech_extra_gib("small") == 0.0 && speech_extra_gib("large") > 0.35 && speech_extra_gib("large") < 0.45);
    CHECK(is_parakeet("/app0/assets/whisper/ggml-parakeet-ultra-q4_k.bin") && !is_parakeet("/data/parakeet/ggml-base.en-q5_1.bin"));
    if (failures == 0) {
        std::puts("stt_model_test: ok");
    }
    return failures != 0;
}
