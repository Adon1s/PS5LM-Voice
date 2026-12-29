// PS5LM Voice: speech-to-text on the CPU (stt.hpp).
//
// whisper.cpp's two engines, Whisper and Parakeet, are linked against the ggml
// llama.cpp already brings (whisper's own copy is the same library, one minor
// version older, and the title holds one copy only). They run on the CPU: the
// GPU and its memory are the language model's. Both set ggml's log callback,
// which llama.cpp shares, when they set up their backends; it is put back
// after each call.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stt.hpp"

#include "heap_info.hpp"
#include "log.hpp"
#include "probes.hpp"
#include "storage.hpp"
#include "stt_audio.hpp"
#include "stt_model.hpp"

#include "ggml.h"
#include "parakeet.h"
#include "whisper.h"

#include <pthread.h>
#include <sys/stat.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace ps5lm {

namespace {

using Clock = std::chrono::steady_clock;

std::atomic<bool> g_stt_busy{ false };

double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

struct Spec {
    std::string model = kSpeechSmall.name;
    std::string file = "speech";
    int         rec = 0;
    int         threads = 4;
    int         beam = 5;
    int         repeat = 1;
    int         gate = 200;
};

// Letters, digits, '.', '-' and '_' only: names become paths in the data folder.
std::string safe_name(const std::string & s) {
    std::string out;
    for (const char ch : s) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' ||
            ch == '_') {
            out += ch;
        }
    }
    return out.substr(0, 64);
}

int clamp(long v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : (int) v;
}

Spec parse_spec(const std::string & text) {
    Spec   s;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(',', at);
        end = end == std::string::npos ? text.size() : end;
        const std::string item = text.substr(at, end - at);
        at = end + 1;
        const size_t eq = item.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = item.substr(0, eq), val = item.substr(eq + 1);
        const long        num = std::strtol(val.c_str(), nullptr, 10);
        if (key == "m" && !safe_name(val).empty()) {
            s.model = safe_name(val);
        } else if (key == "file") {
            s.file = val == "-" ? "-" : safe_name(val);
        } else if (key == "rec") {
            s.rec = clamp(num, 0, 30);
        } else if (key == "t") {
            s.threads = clamp(num, 1, 8);
        } else if (key == "b") {
            s.beam = clamp(num, 1, 8);
        } else if (key == "n") {
            s.repeat = clamp(num, 1, 5);
        } else if (key == "g") {
            s.gate = clamp(num, 0, 32768);
        }
    }
    return s;
}

std::string wav_path(const std::string & name) {
    if (name == "-" || name.empty()) {
        return data_path("mic-test.wav");
    }
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".wav") == 0) {
        return data_path(name);
    }
    return data_path("mic-test-" + name + ".wav");
}

// ggml's log callback as llama.cpp set it, put back after an engine replaced it.
struct GgmlLogGuard {
    ggml_log_callback cb = nullptr;
    void *            user = nullptr;
    GgmlLogGuard() { ggml_log_get(&cb, &user); }
    ~GgmlLogGuard() { ggml_log_set(cb, user); }
};

// A model file read in pieces of 8 MiB. Each read call costs a title about 1.4 ms (patches/0201), and the engines' own
// file reading makes them small: the large model took 4.6 s to load that way.
class ModelFile {
  public:
    explicit ModelFile(const std::string & path) : file_(std::fopen(path.c_str(), "rb")) {
        if (file_) {
            buffer_.resize(8u << 20);
            std::setvbuf(file_, buffer_.data(), _IOFBF, buffer_.size());
        }
    }
    ~ModelFile() { close(this); }
    ModelFile(const ModelFile &) = delete;
    ModelFile & operator=(const ModelFile &) = delete;

    // The callbacks both engines take, as whisper_model_loader or parakeet_model_loader.
    template <typename Loader> Loader loader() {
        Loader l = {};
        l.context = this;
        l.read = read;
        l.eof = eof;
        l.close = close;
        return l;
    }

  private:
    static size_t read(void * self, void * out, size_t size) {
        std::FILE * f = static_cast<ModelFile *>(self)->file_;
        return f ? std::fread(out, 1, size, f) : 0;
    }
    static bool eof(void * self) {
        std::FILE * f = static_cast<ModelFile *>(self)->file_;
        return !f || std::feof(f) != 0;
    }
    static void close(void * self) {
        ModelFile * m = static_cast<ModelFile *>(self);
        if (m->file_) {
            std::fclose(m->file_);
            m->file_ = nullptr;
        }
    }

    std::vector<char> buffer_;  // outlives the file
    std::FILE *       file_;
};

// One line in app.log: no newlines, no leading space, quotes kept apart.
std::string one_line(const std::string & text) {
    std::string out;
    for (const char ch : text) {
        out += (ch == '\n' || ch == '\r') ? ' ' : ch == '"' ? '\'' : ch;
    }
    const size_t first = out.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : out.substr(first);
}

void transcribe(const Spec & spec, const std::vector<float> & pcm, double audio_s, const MemoryLine & memory) {
    const std::string path = speech_model_path(spec.model);
    struct stat       st = {};
    if (stat(path.c_str(), &st) != 0) {
        log_line("stt: FAILED: no model at %s\n", path.c_str());
        return;
    }
    const std::string how = is_parakeet(path) ? "parakeet" : spec.beam > 1 ? "beam " + std::to_string(spec.beam) : "greedy";
    log_line("stt: model %s (%.1f MB), %d threads, %s, whisper.cpp %s\n", path.c_str(), st.st_size / 1e6, spec.threads,
             how.c_str(), whisper_version());
    memory("stt before loading");
    Speech      speech;
    std::string error;
    if (!speech.load(path, error)) {
        log_line("stt: FAILED: %s (%.0f ms)\n", error.c_str(), speech.load_ms());
        memory("stt after a failed load");
        return;
    }
    log_line("stt: model loaded in %.0f ms\n", speech.load_ms());
    memory("stt after loading");
    for (int run = 1; run <= spec.repeat; ++run) {
        std::string text, parts;
        double      ms = 0;
        if (!speech.transcribe(pcm, spec.threads, spec.beam, text, ms, error, &parts)) {
            log_line("stt: FAILED: %s after %.0f ms\n", error.c_str(), ms);
            break;
        }
        log_line("stt: run %d: %.0f ms for %.2f s of audio (%.2f s per second of audio; %s): \"%s\"\n", run, ms, audio_s,
                 audio_s > 0 ? ms / 1000.0 / audio_s : 0.0, parts.c_str(), text.c_str());
    }
    memory("stt after transcribing");
    speech.unload();
    const double trim_ms = heap_trim();
    log_line("stt: model freed; heap trim %.1f ms\n", trim_ms);
    memory("stt after freeing");
}

}  // namespace

// ---- Speech: one model kept loaded (stt.hpp) ----

Speech::~Speech() {
    unload();
}

bool Speech::load(const std::string & path, std::string & error) {
    if (loaded()) {
        if (path == path_) {
            return true;
        }
        unload();
    }
    load_ms_ = 0;
    struct stat st = {};
    if (stat(path.c_str(), &st) != 0) {
        error = "no speech model at " + path;
        return false;
    }
    const auto t0 = Clock::now();
    try {
        GgmlLogGuard keep;
        ModelFile    file(path);
        if (is_parakeet(path)) {
            parakeet_context_params p = parakeet_context_default_params();
            p.use_gpu = false;
            auto loader = file.loader<parakeet_model_loader>();
            parakeet_ = parakeet_init_with_params(&loader, p);
        } else {
            whisper_context_params p = whisper_context_default_params();
            p.use_gpu = false;
            auto loader = file.loader<whisper_model_loader>();
            whisper_ = whisper_init_with_params(&loader, p);
        }
    } catch (const std::exception & e) {  // too little memory: the engines' own buffers are std::vectors
        log_line("stt: loading %s: %s\n", path.c_str(), e.what());
    }
    load_ms_ = ms_since(t0);
    if (!loaded()) {
        error = "could not load " + path;
        return false;
    }
    path_ = path;
    return true;
}

void Speech::unload() {
    if (!loaded()) {
        return;
    }
    GgmlLogGuard keep;
    if (whisper_) {
        whisper_free(whisper_);
        whisper_ = nullptr;
    }
    if (parakeet_) {
        parakeet_free(parakeet_);
        parakeet_ = nullptr;
    }
    path_.clear();
}

bool Speech::transcribe(const std::vector<float> & pcm, int threads, int beam, std::string & text, double & ms,
                        std::string & error, std::string * parts) {
    if (!loaded()) {
        error = "no speech model loaded";
        return false;
    }
    GgmlLogGuard keep;
    const auto   t0 = Clock::now();
    std::string  said;
    int          rc = 0;
    char         line[160] = "";
    try {
        if (parakeet_) {
            parakeet_full_params p = parakeet_full_default_params(PARAKEET_SAMPLING_GREEDY);
            p.n_threads = threads;
            p.no_context = true;
            parakeet_reset_timings(parakeet_);
            rc = parakeet_full(parakeet_, p, pcm.data(), (int) pcm.size());
            for (int i = 0; rc == 0 && i < parakeet_full_n_segments(parakeet_); ++i) {
                const char * seg = parakeet_full_get_segment_text(parakeet_, i);
                said += seg ? seg : "";
            }
            if (parakeet_timings * tm = parakeet_get_timings(parakeet_)) {
                std::snprintf(line, sizeof(line), "encode %.0f, decode %.2f ms a step", tm->encode_ms, tm->decode_ms);
                delete tm;  // handed over, as whisper's
            }
        } else {
            whisper_full_params p =
                whisper_full_default_params(beam > 1 ? WHISPER_SAMPLING_BEAM_SEARCH : WHISPER_SAMPLING_GREEDY);
            if (beam > 1) {
                p.beam_search.beam_size = beam;
            }
            p.n_threads = threads;
            p.language = "en";
            p.translate = false;
            p.no_context = true;
            p.print_progress = false;
            p.print_realtime = false;
            p.print_timestamps = false;
            p.print_special = false;
            whisper_reset_timings(whisper_);
            rc = whisper_full(whisper_, p, pcm.data(), (int) pcm.size());
            for (int i = 0; rc == 0 && i < whisper_full_n_segments(whisper_); ++i) {
                const char * seg = whisper_full_get_segment_text(whisper_, i);
                said += seg ? seg : "";
            }
            if (whisper_timings * tm = whisper_get_timings(whisper_)) {
                std::snprintf(line, sizeof(line), "mel+encode %.0f, decode %.1f a token, batch %.1f, prompt %.1f, sample %.2f ms",
                              tm->encode_ms, tm->decode_ms, tm->batchd_ms, tm->prompt_ms, tm->sample_ms);
                delete tm;  // whisper_get_timings hands over a new struct
            }
        }
    } catch (const std::exception & e) {
        ms = ms_since(t0);
        error = std::string("out of memory (") + e.what() + ")";
        unload();  // half a take is in its buffers
        return false;
    }
    ms = ms_since(t0);
    if (rc != 0) {
        error = std::string(parakeet_ ? "parakeet_full" : "whisper_full") + " = " + std::to_string(rc);
        return false;
    }
    text = one_line(said);
    if (parts) {
        *parts = line;
    }
    return true;
}

std::string speech_model_path(const std::string & name) {
    const std::string file = "ggml-" + name + ".bin";
    return pick_speech_file(data_path("whisper/" + file), sandbox_path("/app0/assets/whisper/" + file));
}

void run_stt(const std::string & spec_text, const MemoryLine & memory) {
    if (g_stt_busy.exchange(true)) {
        log_line("stt: a transcription is already running; request '%s' dropped\n", spec_text.c_str());
        return;
    }
    struct Release {
        ~Release() { g_stt_busy = false; }
    } release;
    const Spec spec = parse_spec(spec_text);
    log_line("stt: start, request '%s'\n", spec_text.c_str());

    std::vector<int16_t> samples;
    uint32_t             rate = 0;
    int                  silent_state = 0;
    std::string          source;
    if (spec.rec > 0) {
        MicTake    take;
        const bool ok = mic_take(spec.rec, take);
        log_line("stt: recorded %.2f s in %.2f s from the controller, %d failed reads, silent state 0x%x%s%s\n",
                 take.rate ? (double) take.samples.size() / take.rate : 0.0, take.seconds_taken, take.failed_reads,
                 (unsigned) take.silent_state, take.error.empty() ? "" : ": ", take.error.c_str());
        if (!ok) {
            log_line("stt: FAILED: no recording\n");
            return;
        }
        samples = std::move(take.samples);
        rate = take.rate;
        silent_state = take.silent_state;
        source = "the controller";
    } else {
        const std::string path = wav_path(spec.file);
        WavAudio          wav = read_wav(path);
        if (!wav.error.empty()) {
            log_line("stt: FAILED: %s: %s\n", path.c_str(), wav.error.c_str());
            return;
        }
        samples = std::move(wav.samples);
        rate = wav.rate;
        source = path;
    }
    const AudioLevel level = audio_level(samples, rate);
    log_line("stt: audio from %s: %.2f s at %u Hz, peak %d (%.1f dBFS), rms %.1f\n", source.c_str(), level.seconds, rate,
             level.peak, level.peak > 0 ? 20.0 * std::log10(level.peak / 32768.0) : -99.0, level.rms);
    if (silent_state & 4) {
        log_line("stt: skipped: the microphone is muted (the controller's mute button; silent state 0x%x)\n",
                 (unsigned) silent_state);
        log_line("stt: done\n");
        return;
    }
    if (!audio_worth_transcribing(level, spec.gate)) {
        log_line("stt: skipped: near silence (peak %d, under %d); whisper would write a word for it\n", level.peak,
                 spec.gate);
        log_line("stt: done\n");
        return;
    }
    const std::vector<float> pcm = to_whisper_input(samples, rate);
    if (pcm.empty()) {
        log_line("stt: FAILED: %u Hz audio (whisper takes 16 kHz; 48 kHz is converted)\n", rate);
        return;
    }
    transcribe(spec, pcm, pcm.size() / 16000.0, memory);
    log_line("stt: done\n");
}

void start_stt(std::string spec, MemoryLine memory) {
    auto * job = new std::pair<std::string, MemoryLine>(std::move(spec), std::move(memory));
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16u << 20);  // the console's default stack is small
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t  t{};
    const int  rc = pthread_create(&t, &attr, [](void * p) -> void * {
        auto * j = static_cast<std::pair<std::string, MemoryLine> *>(p);
        run_stt(j->first, j->second);
        delete j;
        return nullptr;
    }, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        log_line("stt: FAILED: no thread (%d)\n", rc);
        delete job;
    }
}

}  // namespace ps5lm
