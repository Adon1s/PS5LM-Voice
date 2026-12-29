// PS5LM Voice: speech-to-text on the CPU (stt.cpp), with whisper.cpp's two
// engines: Whisper, and NVIDIA's Parakeet. For push-to-talk (chat.cpp), and as
// a request from the PC, to measure it beside a running model.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <string>
#include <vector>

struct whisper_context;
struct parakeet_context;

namespace ps5lm {

// Writes one memory line to app.log, with `when` as its label (main.cpp's log_memory).
using MemoryLine = std::function<void(const char * when)>;

// The `stt` request file (scripts/ps5lm-app.sh stt): transcribes a take with a
// speech model (speech_model_path below), logging the text,
// the time each part took and memory lines around it. `spec` is one word of
// comma-separated settings:
//   file=speech    the mic probe's /data/PS5LM/mic-test-speech.wav ("-": mic-test.wav); the default
//   rec=6          record 6 s from the controller instead (1-30)
//   m=base.en-q5_1 the model (ggml-base.en-q5_1.bin, the default; m=parakeet-ultra-q4_k is the large one)
//   t=4            CPU threads (default 4)
//   b=5            beam size (default 5, as whisper-cli; 1 = greedy; Parakeet has none)
//   n=1            transcriptions of the same audio with the model loaded once (1-5)
//   g=200          a take whose peak stays under this is silence and is skipped (0: off)
// A muted take (the mute button's silent state) and a silent one are skipped
// before whisper: whisper writes a word ("you") for silence.
// Runs on a thread of its own with a 16 MiB stack; one at a time.
void start_stt(std::string spec, MemoryLine memory);

// The same on the calling thread (start_stt's thread, and the PC check).
void run_stt(const std::string & spec, const MemoryLine & memory);

// One speech model kept loaded, for push-to-talk (chat.cpp): load once,
// transcribe each take, unload when the chat is not in use. The file's name says
// which engine reads it (stt_model.hpp). CPU only: the GPU is the language model's.
// Whisper base.en writes English; Parakeet finds out which of its 25 languages it hears.
// Not thread-safe: one caller at a time.
class Speech {
  public:
    Speech() = default;
    ~Speech();
    Speech(const Speech &) = delete;
    Speech & operator=(const Speech &) = delete;

    bool   load(const std::string & path, std::string & error);  // true when loaded; another file's model goes first
    void   unload();
    bool   loaded() const { return whisper_ || parakeet_; }
    const std::string & path() const { return path_; }  // the loaded one's, else empty
    double load_ms() const { return load_ms_; }
    // 16 kHz mono floats (stt_audio.hpp's to_whisper_input). `beam` 1 = greedy, for Whisper only. `parts`, when given:
    // what each part took, for the log.
    bool transcribe(const std::vector<float> & pcm, int threads, int beam, std::string & text, double & ms,
                    std::string & error, std::string * parts = nullptr);

  private:
    struct whisper_context *  whisper_ = nullptr;
    struct parakeet_context * parakeet_ = nullptr;
    std::string               path_;
    double                    load_ms_ = 0;
};

// ggml-<name>.bin in /data/PS5LM/whisper, else the one that ships in the title
// (stt_model.hpp; scripts/build-app.sh packages both models of the Settings row).
std::string speech_model_path(const std::string & name);

}  // namespace ps5lm
