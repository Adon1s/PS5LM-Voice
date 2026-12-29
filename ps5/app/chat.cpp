// PS5LM Lean: the Home chat's engine (chat.hpp).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "chat.hpp"

#include "chat_history.hpp"
#include "heap_info.hpp"
#include "log.hpp"
#include "probes.hpp"
#include "stats.hpp"
#include "stt_audio.hpp"

#include <nlohmann/json.hpp>

#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ps5lm {

namespace {

using Clock = std::chrono::steady_clock;
using json = nlohmann::ordered_json;

constexpr int          kMinReply = 512;            // tokens: the reply always has at least this
constexpr int          kMaxTalkSeconds = 30;       // Whisper's window, and what kSpeechLarge.most is for
constexpr int          kThreads = 4;               // measured: 1.4-1.8 s a take beside the model
constexpr int          kBeam = 5;
constexpr int          kSilentPeak = 200;          // a quiet room peaks at 60-90, soft speech at 240-800
constexpr double       kMinTalkSeconds = 0.3;      // a tap is not a take
constexpr int          kIdleUnloadSeconds = 600;   // the speech model goes after ten minutes without a take
const char * const     kUserTag = "ps5lm-chat-";

double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

bool file_exists(const std::string & path) {
    struct stat st = {};
    return stat(path.c_str(), &st) == 0;
}

bool speech_there(const SpeechModel & model) {
    return file_exists(speech_model_path(model.name));
}

// whisper's own words for "nothing said", which are not a message.
bool blank_transcript(const std::string & text) {
    std::string t;
    for (const char c : text) {
        if (c != ' ' && c != '.' && c != '\n') {
            t += c;
        }
    }
    return t.empty() || t == "[BLANK_AUDIO]" || t == "(silence)" || t == "[silence]" || t == "[Music]";
}

ChatEngine * g_chat = nullptr;

}  // namespace

struct ChatEngine::State {
    int        port = 0;
    MemoryLine memory;

    mutable std::mutex    m;
    std::vector<ChatTurn> turns;
    int                   dropped = 0;
    bool                  answering = false;
    uint32_t              answer_seq = 0;  // the request whose text goes to the last turn
    uint32_t              next_seq = 0;

    MicState    mic = MicState::off;
    double      seconds = 0;
    float       level = 0;
    std::string note;
    std::string transcript;
    uint32_t    transcript_seq = 0;
    double      transcribe_ms = 0;
    bool        screen_up = false;
    int         checked_model_at = -1000;

    // Which speech model: Settings' choice, which files are there, and what the next take gets.
    std::function<PoolFree()> pool;
    const SpeechModel *       wanted = &kSpeechSmall;
    bool                      small_there = false;
    bool                      large_there = false;
    SpeechPick                pick;

    // The speech model: loaded and used on the talk threads, one at a time.
    std::mutex             wm;
    Speech                 speech;
    const SpeechModel *    in_use = nullptr;  // the loaded one
    std::atomic<bool>      speech_loaded{ false };
    int                    speech_mib = 0;
    std::atomic<int>       holds{ 0 };        // MiB, by what the last take needed
    Clock::time_point      last_take = Clock::now();
    std::atomic<bool>      talking{ false };  // a take or its transcription is running
    std::atomic<bool>      stop{ false };
    std::atomic<bool>      cancel{ false };
    int                    ticks = 0;

    void set_mic(MicState state, std::string why = {}) {
        std::lock_guard<std::mutex> lock(m);
        mic = state;
        note = std::move(why);
    }

    // With m held: what the next take gets. What the large one holds already is its own, and once loaded it stays until
    // there is clearly less than it needs: no loading and unloading in turn at the edge.
    void choose() {
        PoolFree free;
        if (wanted == &kSpeechLarge && pool) {
            free = pool();
            if (speech_loaded && in_use == &kSpeechLarge) {
                free.largest = -1;
                free.all += free.all < 0 ? 0 : holds + kSpeechMargin / 2;
            }
        }
        const SpeechPick was = pick;
        pick = pick_speech(*wanted, small_there, large_there, free.largest, free.all);
        if (pick.model != was.model || pick.why != was.why) {
            log_line("chat: speech model %s%s (free: largest %d, all %d MiB)\n", pick.model ? pick.model->name : "none",
                     pick.why == SpeechWhy::memory ? ": too little memory is free for the large one"
                     : pick.why == SpeechWhy::file ? ": the chosen one's file is not there" : "", free.largest, free.all);
        }
    }

    // With wm held: loads one and says what it holds.
    bool load_speech(const SpeechModel & model, std::string & error) {
        const std::string path = speech_model_path(model.name);
        if (speech.loaded() && speech.path() == path) {
            return true;
        }
        speech.unload();  // one at a time
        speech_loaded = false;
        in_use = nullptr;
        const HeapFigures before = heap_figures();
        if (!speech.load(path, error)) {
            log_line("chat: FAILED: %s\n", error.c_str());
            heap_trim();
            return false;
        }
        const HeapFigures after = heap_figures();
        speech_mib = after.has_in_use && after.in_use > before.in_use ? (int) ((after.in_use - before.in_use) >> 20) : 0;
        in_use = &model;
        holds = model.held;
        speech_loaded = true;
        log_line("chat: speech model %s loaded in %.0f ms, %d MiB\n", path.c_str(), speech.load_ms(), speech_mib);
        if (memory) {
            memory("chat speech model loaded");
        }
        return true;
    }

    // With wm held: the small one in place of a large one that could not load or finish a take.
    bool fall_back(std::string & error) {
        if (!small_there) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(m);
            pick = { &kSpeechSmall, SpeechWhy::memory };
        }
        return load_speech(kSpeechSmall, error);
    }
};

ChatEngine::ChatEngine(int port, MemoryLine memory, std::function<PoolFree()> pool) : s_(std::make_shared<State>()) {
    s_->port = port;
    s_->memory = std::move(memory);
    s_->pool = std::move(pool);
    s_->small_there = speech_there(kSpeechSmall);
    s_->large_there = speech_there(kSpeechLarge);
    s_->choose();
    s_->mic = s_->pick.model ? MicState::idle : MicState::off;
    if (!s_->pick.model) {
        s_->note = "No speech model on this console (" + speech_model_path(kSpeechSmall.name) + ")";
    }
}

void ChatEngine::set_speech_model(const std::string & id) {
    std::lock_guard<std::mutex> lock(s_->m);
    s_->wanted = &speech_model(id);
    if (!s_->talking) {  // a take under way ends with the one it has; tick() chooses again
        s_->choose();
    }
}

ChatEngine::~ChatEngine() = default;

ChatView ChatEngine::view() const {
    std::lock_guard<std::mutex> lock(s_->m);
    ChatView v;
    v.turns = s_->turns;
    v.dropped = s_->dropped;
    v.answering = s_->answering;
    v.mic = s_->mic;
    v.seconds = s_->seconds;
    v.level = s_->level;
    v.note = s_->note;
    v.transcript = s_->transcript;
    v.transcript_seq = s_->transcript_seq;
    v.transcribe_ms = s_->transcribe_ms;
    v.speech = s_->pick;
    v.speech_large_there = s_->large_there;
    v.speech_loaded = s_->speech_loaded.load();
    v.speech_mib = s_->speech_mib;
    return v;
}

bool ChatEngine::send(const std::string & text, uint32_t n_ctx, bool spoken) {
    std::string body;
    uint32_t    seq = 0;
    {
        std::lock_guard<std::mutex> lock(s_->m);
        if (s_->answering || text.empty()) {
            return false;
        }
        ChatTurn user;
        user.role = ChatTurn::Role::user;
        user.text = text;
        user.spoken = spoken || (!s_->transcript.empty() && text == s_->transcript);
        s_->turns.push_back(user);
        // The history takes at most half the context (and leaves kMinReply); the reply gets the rest.
        const int    ctx = n_ctx > 0 ? (int) n_ctx : 2048;
        const size_t first = first_turn_to_send(s_->turns, history_budget(n_ctx, std::max(kMinReply, ctx / 2)));
        const int    max_reply = reply_tokens(n_ctx, prompt_tokens(s_->turns, first), kMinReply);
        json         messages = json::array();
        int          dropped = 0;
        for (size_t i = 0; i < s_->turns.size(); ++i) {
            const ChatTurn & t = s_->turns[i];
            if (!turn_is_sent(t)) {
                continue;
            }
            if (i < first) {
                ++dropped;
                continue;
            }
            messages.push_back({ { "role", t.role == ChatTurn::Role::user ? "user" : "assistant" }, { "content", t.text } });
        }
        ChatTurn answer;
        answer.role = ChatTurn::Role::assistant;
        answer.streaming = true;
        s_->turns.push_back(answer);
        s_->dropped = dropped;
        s_->answering = true;
        seq = s_->answer_seq = ++s_->next_seq;
        json b;
        b["messages"] = std::move(messages);
        b["stream"] = true;
        b["max_tokens"] = max_reply;
        b["chat_template_kwargs"] = { { "enable_thinking", false } };  // an answer on the TV in seconds
        b["user"] = kUserTag + std::to_string(seq);                     // activity.cpp routes it back here
        body = b.dump();
        log_line("chat: message %u sent (%zu bytes, %s), %zu turns, %d older not sent, context %u, prompt ~%d tokens, "
                 "reply up to %d\n", seq, text.size(), user.spoken ? "spoken" : "typed", s_->turns.size() - 1, dropped,
                 n_ctx, prompt_tokens(s_->turns, first), max_reply);
    }
    std::thread([s = s_, seq, body = std::move(body)] {
        const std::string reply = http_post(s->port, "/v1/chat/completions", body, 300);
        // The hooks end the request; give them a moment when the connection closed first.
        for (int i = 0; i < 20; ++i) {
            {
                std::lock_guard<std::mutex> lock(s->m);
                if (!s->answering || s->answer_seq != seq) {
                    return;
                }
            }
            if (reply.empty()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        std::lock_guard<std::mutex> lock(s->m);
        if (s->answering && s->answer_seq == seq && !s->turns.empty()) {
            ChatTurn & t = s->turns.back();
            t.streaming = false;
            t.failed = true;
            if (t.text.empty()) {
                t.text = reply.empty() ? "No answer: the model server did not take the message" : "No answer came back";
            }
            s->answering = false;
            log_line("chat: message %u failed (%s)\n", seq, reply.empty() ? "no connection" : "no end from the server");
        }
    }).detach();
    return true;
}

void ChatEngine::on_text(uint32_t seq, const std::string & text) {
    std::lock_guard<std::mutex> lock(s_->m);
    if (s_->answering && seq == s_->answer_seq && !s_->turns.empty()) {
        s_->turns.back().text += text;
    }
}

void ChatEngine::on_end(uint32_t seq, int status) {
    std::lock_guard<std::mutex> lock(s_->m);
    if (!s_->answering || seq != s_->answer_seq || s_->turns.empty()) {
        return;
    }
    ChatTurn & t = s_->turns.back();
    t.streaming = false;
    if (status != 200 || t.text.empty()) {
        t.failed = true;
        if (t.text.empty()) {
            t.text = status == 200 ? "The model sent an empty answer" : "The request failed (HTTP " + std::to_string(status) + ")";
        }
    }
    s_->answering = false;
    log_line("chat: message %u answered, %zu bytes, status %d\n", seq, t.text.size(), status);
}

void ChatEngine::new_chat() {
    std::lock_guard<std::mutex> lock(s_->m);
    s_->turns.clear();
    s_->dropped = 0;
    s_->answering = false;
    s_->answer_seq = 0;  // a reply still on its way is no longer shown
    log_line("chat: new chat\n");
}

void ChatEngine::talk_start() {
    const SpeechModel * model = nullptr;
    {
        std::lock_guard<std::mutex> lock(s_->m);
        if (!s_->pick.model) {
            s_->mic = MicState::off;
            return;
        }
        if (!s_->screen_up || s_->talking.exchange(true)) {
            return;
        }
        s_->choose();
        model = s_->pick.model;
        if (!model) {
            s_->mic = MicState::off;
            s_->talking = false;
            return;
        }
        s_->mic = s_->speech_loaded && s_->in_use == model ? MicState::recording : MicState::loading;
        s_->note.clear();
        s_->seconds = 0;
        s_->level = 0;
    }
    s_->stop = false;
    s_->cancel = false;
    std::thread([s = s_, model] {
        // The speech model loads beside the recording, on first use.
        std::thread loader;
        if (!s->speech_loaded || s->in_use != model) {
            loader = std::thread([s, model] {
                std::lock_guard<std::mutex> wl(s->wm);
                std::string                 error;
                if (s->load_speech(*model, error) || (model == &kSpeechLarge && s->fall_back(error))) {
                    std::lock_guard<std::mutex> lock(s->m);
                    if (s->mic == MicState::loading) {
                        s->mic = MicState::recording;
                    }
                }
            });
        }
        MicTake    take;
        const bool ok = mic_record(s->stop, kMaxTalkSeconds, take, [s](float level, double seconds) {
            std::lock_guard<std::mutex> lock(s->m);
            s->level = level;
            s->seconds = seconds;
        });
        const double seconds = take.rate ? (double) take.samples.size() / take.rate : 0.0;
        if (loader.joinable()) {
            loader.join();
        }
        struct Done {
            State * s;
            ~Done() {
                s->last_take = Clock::now();
                s->talking = false;
            }
        } done{ s.get() };
        if (s->cancel) {
            s->set_mic(MicState::idle);
            log_line("chat: take abandoned after %.1f s\n", seconds);
            return;
        }
        if (!ok) {
            s->set_mic(MicState::failed, "The microphone did not record: " + take.error);
            log_line("chat: FAILED: no recording: %s\n", take.error.c_str());
            return;
        }
        if (take.silent_state & 4) {
            s->set_mic(MicState::muted, "Your controller's microphone is muted (its mute button)");
            log_line("chat: take of %.1f s muted (silent state 0x%x)\n", seconds, (unsigned) take.silent_state);
            return;
        }
        const AudioLevel level = audio_level(take.samples, take.rate);
        if (seconds < kMinTalkSeconds || !audio_worth_transcribing(level, kSilentPeak)) {
            s->set_mic(MicState::silent, "Nothing heard. Hold the button while you speak");
            log_line("chat: take of %.1f s skipped as silence (peak %d)\n", seconds, level.peak);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(s->m);
            s->mic = MicState::transcribing;
            s->seconds = seconds;
            s->level = 0;
            s->note.clear();
        }
        std::string text, error;
        double      ms = 0;
        bool        transcribed = false;
        {
            std::lock_guard<std::mutex> wl(s->wm);
            const std::vector<float> pcm = to_whisper_input(take.samples, take.rate);
            if (!s->speech.loaded()) {
                error = "the speech model did not load";
            } else {
                transcribed = s->speech.transcribe(pcm, kThreads, kBeam, text, ms, error);
                if (!transcribed && s->in_use == &kSpeechLarge) {
                    // Nothing said is lost: the small one writes it down.
                    log_line("chat: the large speech model failed (%s); the small one takes over\n", error.c_str());
                    transcribed = s->fall_back(error) && s->speech.transcribe(pcm, kThreads, kBeam, text, ms, error);
                }
            }
        }
        if (transcribed && s->in_use == &kSpeechLarge) {
            heap_trim();  // the last take's buffers, back to the pool the GPU shares
            s->holds = speech_holds(kSpeechLarge, seconds);
        }
        if (!transcribed) {
            s->set_mic(MicState::failed, "Speech-to-text failed: " + error);
            log_line("chat: FAILED: transcription: %s\n", error.c_str());
            return;
        }
        if (blank_transcript(text)) {
            s->set_mic(MicState::silent, "Nothing heard. Hold the button while you speak");
            log_line("chat: take of %.1f s had no words (%.0f ms)\n", seconds, ms);
            return;
        }
        std::lock_guard<std::mutex> lock(s->m);
        s->mic = MicState::ready;
        s->transcript = text;
        ++s->transcript_seq;
        s->transcribe_ms = ms;
        s->note.clear();
        log_line("chat: take of %.1f s transcribed in %.0f ms (peak %d): \"%s\"\n", seconds, ms, level.peak, text.c_str());
    }).detach();
}

void ChatEngine::talk_stop() {
    s_->stop = true;
}

void ChatEngine::talk_cancel() {
    s_->cancel = true;
    s_->stop = true;
}

void ChatEngine::tick(bool screen_up) {
    State & s = *s_;
    {
        std::lock_guard<std::mutex> lock(s.m);
        s.screen_up = screen_up;
        if (++s.ticks - s.checked_model_at >= 10) {  // the model may be uploaded while the app runs
            s.checked_model_at = s.ticks;
            s.small_there = speech_there(kSpeechSmall);
            s.large_there = speech_there(kSpeechLarge);
        }
        if (!s.talking) {
            s.choose();
            if (s.pick.model && s.mic == MicState::off) {
                s.mic = MicState::idle;
                s.note.clear();
            } else if (!s.pick.model) {
                s.mic = MicState::off;
                s.note = s.pick.why == SpeechWhy::memory
                             ? std::string("Too little memory is free for the speech model")
                             : "No speech model on this console (" + speech_model_path(kSpeechSmall.name) + ")";
            }
        }
    }
    if (!s.speech_loaded || s.talking) {
        return;
    }
    const double idle_s = std::chrono::duration<double>(Clock::now() - s.last_take).count();
    const bool   other = s.pick.model != s.in_use;  // Settings asks for the other one, or there is room for it now
    if (screen_up && idle_s < kIdleUnloadSeconds && !other) {
        return;
    }
    // Not on the main loop: freeing takes a moment and the heap trim after it more.
    s.talking = true;
    std::thread([sp = s_, screen_up, idle_s, other] {
        {
            std::lock_guard<std::mutex> wl(sp->wm);
            sp->speech.unload();
            sp->speech_loaded = false;
            sp->in_use = nullptr;
            sp->speech_mib = 0;
        }
        const double trim_ms = heap_trim();
        log_line("chat: speech model unloaded (%s), heap trim %.1f ms\n",
                 !screen_up ? "no screen" : other ? "the other one is next" : ("idle " + std::to_string((int) idle_s) + " s").c_str(),
                 trim_ms);
        if (sp->memory) {
            sp->memory("chat speech model unloaded");
        }
        sp->talking = false;
    }).detach();
}

void set_chat_sink(ChatEngine * chat) {
    g_chat = chat;
}

// For activity.cpp: the engine and the sequence number of a chat request.
ChatEngine * chat_sink() {
    return g_chat;
}

bool chat_seq_of(const std::string & user, uint32_t & seq) {
    const std::string tag = kUserTag;
    if (user.compare(0, tag.size(), tag) != 0) {
        return false;
    }
    seq = (uint32_t) std::strtoul(user.c_str() + tag.size(), nullptr, 10);
    return seq != 0;
}

}  // namespace ps5lm
