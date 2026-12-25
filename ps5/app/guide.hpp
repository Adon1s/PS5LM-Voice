// PS5LM Voice: the first-start guide. On a console without a model it takes a
// new user from nothing to talking: pick one of three models, try the
// microphone while it downloads, say whether the screen may sleep, and wait;
// the model then loads by itself and Home says how to start.
//
// This is the guide's state and its rules, with no drawing, no console calls
// and no threads (guide_test.cpp runs it on a PC). The dashboard gives it the
// buttons and what the console has, draws it, and turns its answers into
// requests; main.cpp keeps its note in guide.txt, because loading a model
// restarts the app.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "market.hpp"
#include "settings.hpp"
#include "stats.hpp"
#include "suggested.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ps5lm {

// The three choices, from kSuggestions by name, and what each is for. One that reads images is two files, the model and
// its projector, and the only two .gguf files in its repository: the page for a PS5 without internet says "both".
struct GuidePick {
    const char * name;
    const char * tag;
    const char * about;
};
inline constexpr GuidePick kGuidePicks[] = {
    { "Qwen 3.8 27B", "Best answers", "The strongest model that fits this PS5. It still writes faster than most people read." },
    { "Gemma 4 12B", "Faster", "Good answers at almost twice the speed, and a shorter download. It also reads images." },
    { "Gemma 4 E2B", "Quick try", "The shortest download and instant replies. It reads images too, but gets more wrong." },
};
inline constexpr int kGuidePickCount = 3;
inline constexpr uint32_t kGuideSleepMinutes = 15;  // "Sleep after 15 minutes"

int guide_suggestion(int pick);  // its index in kSuggestions, or -1 (guide_test.cpp checks there is none)

enum class GuideStep : uint8_t { none, pick, mic, screen, wait, welcome };

// What survives a restart, as guide.txt: "name=value" lines. Unknown ones are left out.
struct GuideNote {
    bool        done = false;   // finished or skipped once: it never comes up by itself again
    GuideStep   step = GuideStep::none;
    std::string model;          // the choice, by its name in kSuggestions
    std::string dir;            // the folder its download goes to
    bool        offer = false;  // skipped with the download under way: ask to load it once it is here

    bool operator==(const GuideNote &) const = default;
};
std::string guide_text(const GuideNote & note);
GuideNote   parse_guide(const std::string & text);

class Guide {
  public:
    enum class Button { left, right, cross, circle, square, triangle };

    // What the console has now.
    struct World {
        const std::vector<ModelRow> & models;     // the library
        const std::vector<Download> & downloads;  // the queue
        const std::vector<Drive> &    drives;     // empty until they were read once
        const Settings &              settings;
        ServerState                   server = ServerState::no_model;
        std::string                   running;    // the loaded model's file, or empty
        int                           online = -1;  // huggingface.co: 1 it answers, 0 it does not, -1 not known yet
        bool                          chatted = false;  // the chat has a message
    };

    // What to do about a button, or by itself.
    struct Act {
        enum Kind {
            none,
            moved,     // another choice is under the cursor
            refused,   // it cannot
            turned,    // another step
            left,      // the guide is over, skipped
            download,  // get kSuggestions[index] into the folder `path`, in place of the stopped download `drop`
            resume,    // the download `index` of the queue, paused or failed, goes on
            online,    // find out whether huggingface.co answers
            forget,    // the download `index` of the queue never got anything: there is no internet
            save,      // keep `settings`
            load,      // load the model file `path` (the app restarts)
        } kind = none;
        int         index = -1;
        std::string path;
        Settings    settings;
        int         drop = -1;
        int         drop2 = -1;    // its second file, the projector: with drop, or with the one to forget

        Act(Kind k = none, int i = -1, std::string p = {}) : kind(k), index(i), path(std::move(p)) {}
    };

    // At start, before anything is read: where the last start left it.
    void restore(const GuideNote & note);
    // Once the library and the queue are known. `first`: a console nobody has
    // used the app on, so the guide comes up unless it was done before.
    void ready(const World & w, bool first);
    void start();  // from the first step (Settings), ready() or not

    // The guide has the whole screen: every step but the welcome, which is on Home.
    bool covers() const { return note_.step != GuideStep::none && note_.step != GuideStep::welcome; }
    bool welcomes() const { return note_.step == GuideStep::welcome; }
    GuideStep step() const { return note_.step; }
    int       cursor() const { return cursor_; }

    Act press(Button b, const World & w);
    // Every frame once ready() was called.
    Act update(const World & w, float dt);

    // The download could not start (Market::enqueue's reason): back to the choice.
    void refuse(const std::string & why);
    const std::string & refusal() const { return refusal_; }

    // Skipped while the model downloaded, and it is here now, with nothing
    // loaded: the dashboard asks.
    bool offers(const World & w) const;
    Act  answer_offer(bool yes, const World & w);

    // ---- for the drawing ----
    std::string        model_name() const { return note_.model; }
    int                picked() const;                          // the choice's place in kGuidePicks, or -1
    const Drive *      drive(const World & w) const;            // where a download would go, or null
    bool               has_room(int pick, const World & w) const;
    double             room_needed(int pick, const World & w) const;  // GiB free it takes, the queue and the spare included
    const ModelRow *   row(int pick, const World & w) const;    // on this PS5 already, all of it, or null
    const ModelRow *   arriving(int pick, const World & w) const;  // a copy of it that is not all there yet, or null
    // No internet: a model comes from a PC, and the guide goes on when one of the three is all there.
    bool               waits_for_file(const World & w) const { return note_.step == GuideStep::pick && w.online == 0; }
    // In the queue: of the model and its projector the one that matters now (under way, else stopped, else waiting, else
    // done), or null; and how much of both together is here, 0 to 1.
    const Download *   download(int pick, const World & w) const;
    float              share(int pick, const World & w) const;
    bool               reads_images(int pick) const;               // it has a projector
    // The model is here, and so is all that was asked for: a projector that failed is not waited for.
    bool               settled(int pick, const World & w) const;
    bool               complete(int pick, const World & w) const;  // here with its projector, if it has one
    bool               can(int pick, const World & w) const;
    bool               stuck(const World & w) const;            // here, but this PS5 cannot load it as it is
    uint32_t           sleep_minutes(const Settings & s) const { return s.screen_sleep_min ? s.screen_sleep_min : kGuideSleepMinutes; }

    // The note, when it changed since the last call.
    bool take_note(std::string * text);

  private:
    void to(GuideStep step);
    std::string folder(const World & w) const;
    bool elsewhere(const Download & d, const World & w) const;
    void first_possible(const World & w);
    const ModelRow * find(int pick, const World & w, bool whole) const;
    const Download * entry(int pick, bool projector, const World & w) const;
    int other_entry(int pick, const World & w) const;  // the file beside download()'s, when it is not done either, or -1
    void choose(int pick, const World & w);
    void finish(bool offer);

    GuideNote   note_, told_;
    bool        ready_ = false;
    bool        restarting_ = false;  // a load was asked for: this process is about to end
    bool        moved_ = false;       // the user moved the cursor: it stays where it was put
    bool        asked_online_ = false;
    int         here_ = -1;           // which of the three were here when this step began, a bit each, or -1
    bool        proved_ = false;      // the model ran, and was set to load at every start
    int         cursor_ = 0;
    float       gone_ = 0;            // seconds with neither the download nor the model there
    std::string refusal_;
};

}  // namespace ps5lm
