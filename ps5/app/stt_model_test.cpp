// Host test for stt_model.hpp: c++ -std=c++17 stt_model_test.cpp && ./a.out
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stt_model.hpp"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using ps5lm::pick_whisper_model;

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

    CHECK(pick_whisper_model(own, shipped) == own);  // neither: the path the message names

    std::ofstream(shipped) << "model";
    CHECK(pick_whisper_model(own, shipped) == shipped);  // a fresh install

    std::ofstream(own).flush();
    CHECK(pick_whisper_model(own, shipped) == shipped);  // an empty file is not a model

    std::ofstream(own) << "mine";
    CHECK(pick_whisper_model(own, shipped) == own);  // the user's copy wins

    std::filesystem::remove(shipped);
    CHECK(pick_whisper_model(own, shipped) == own);  // as before the title shipped one

    std::filesystem::remove(own);
    std::filesystem::create_directory(own);
    std::ofstream(shipped) << "model";
    CHECK(pick_whisper_model(own, shipped) == shipped);  // a folder of that name

    std::filesystem::remove_all(dir);
    if (failures == 0) {
        std::puts("stt_model_test: ok");
    }
    return failures != 0;
}
