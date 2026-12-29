// Host check for what the dashboard does with buttons and the microphone, with no
// screen: push-to-talk, the wait before what was said is sent, and the first-start
// guide's requests. Nothing is drawn, so no OpenGL. Needs the UI kit (the command is
// in scripts/test-dashboard.sh).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "dashboard.hpp"

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <utility>

using namespace ps5lm;
using hui::Action;
using R = Dashboard::Request;

namespace {

struct Tv {
    hui::ui::Fonts    fonts;
    Dashboard         dash{ fonts };
    hui::ui::Feedback feedback;
    Live              live;
    ChatView          chat;
    MarketView        market;
    std::vector<R>    asked;  // every request, oldest first

    Tv() {
        live.state = ServerState::ready;
        live.model_label = "Qwen3.8-27B-UD-Q2_K_XL";
        live.model_file = "/data/PS5LM/models/Qwen3.8-27B-UD-Q2_K_XL.gguf";
        chat.mic = MicState::idle;
        ModelRow m;
        m.file = live.model_file;
        m.label = live.model_label;
        m.size_gib = kSuggestions[0].model.bytes / 1073741824.0;
        m.fits = m.current = true;
        live.models.push_back(m);
        run(0.1f);
    }
    void frame(hui::InputFrame in = {}) {
        dash.set_live(live);
        dash.set_chat(chat);
        dash.set_market(market);
        feedback.clear();
        dash.update(in, 1.0f / 60, feedback);
        const R r = dash.take_request();
        if (r.kind != R::none) {
            asked.push_back(r);
        }
    }
    void run(float seconds) {
        for (int i = 0; i < (int) (seconds * 60 + 0.5f); ++i) {
            frame();
        }
    }
    void press(Action a) {
        hui::InputFrame in;
        in.connected = true;
        in.pressed = hui::action_bit(a);
        frame(in);
    }
    void nav(hui::Direction d) {
        hui::InputFrame in;
        in.connected = true;
        in.nav = d;
        frame(in);
    }
    void hold(Action a, float seconds) {
        for (int i = 0; i < (int) (seconds * 60 + 0.5f); ++i) {
            hui::InputFrame in;
            in.connected = true;
            in.held = hui::action_bit(a);
            in.pressed = i == 0 ? in.held : 0;
            frame(in);
        }
    }
    // L2 down, some speech, L2 up, and what whisper made of it.
    void say(const std::string & words) {
        hold(Action::jump_prev, 0.1f);
        assert(last() == R::talk_start);
        chat.mic = MicState::recording;
        hold(Action::jump_prev, 1.0f);
        frame();
        assert(last() == R::talk_stop);
        chat.mic = MicState::transcribing;
        run(1.0f);
        chat.mic = MicState::ready;
        chat.transcript = words;
        ++chat.transcript_seq;
    }
    R::Kind last() const { return asked.empty() ? R::none : asked.back().kind; }
    int count(R::Kind k) const {
        int n = 0;
        for (const auto & r : asked) {
            n += r.kind == k;
        }
        return n;
    }
};

void sends_by_itself() {
    Tv tv;
    tv.say("How are you?");
    tv.run(2.8f);
    assert(tv.count(R::ask) == 0);  // still time to stop it
    tv.run(0.4f);
    assert(tv.count(R::ask) == 1 && tv.asked.back().path == "How are you?" && tv.asked.back().repo == 1);
    tv.run(10);
    assert(tv.count(R::ask) == 1);  // once
}

void circle_stops_it() {
    Tv tv;
    tv.say("How are");
    tv.run(1);
    tv.press(Action::back);
    tv.run(10);
    assert(tv.count(R::ask) == 0);
    tv.press(Action::jump_next);  // the words are still there
    assert(tv.count(R::ask) == 1 && tv.asked.back().path == "How are");
}

void r2_is_at_once() {
    Tv tv;
    tv.say("Now");
    tv.run(0.5f);
    tv.press(Action::jump_next);
    assert(tv.count(R::ask) == 1);
    tv.run(10);
    assert(tv.count(R::ask) == 1);
}

void talking_more_waits_for_all_of_it() {
    Tv tv;
    tv.say("What is the capital");
    tv.run(1.5f);
    tv.say("of France?");
    assert(tv.count(R::ask) == 0);
    tv.run(3.2f);
    assert(tv.count(R::ask) == 1 && tv.asked.back().path == "What is the capital of France?");
}

void anything_else_stops_it() {
    // Another page, the other devices' view, a question on the screen, the keyboard, the library.
    for (const Action a : { Action::page_next, Action::menu, Action::north, Action::confirm, Action::west }) {
        Tv tv;
        tv.say("Keep this");
        tv.run(1);
        tv.press(a);
        tv.run(6);
        assert(tv.count(R::ask) == 0);
    }
    Tv devices;
    devices.say("Keep this");
    hui::InputFrame right;
    right.connected = true;
    right.nav = hui::Direction::right;
    devices.frame(right);
    devices.run(6);
    assert(devices.count(R::ask) == 0);
    // The model went away.
    Tv lost;
    lost.say("Keep this");
    lost.run(1);
    lost.live.state = ServerState::failed;
    lost.run(6);
    assert(lost.count(R::ask) == 0);
}

void nothing_said_nothing_sent() {
    for (const MicState bad : { MicState::muted, MicState::silent, MicState::failed }) {
        Tv tv;
        tv.hold(Action::jump_prev, 1);
        tv.frame();
        tv.chat.mic = bad;
        tv.run(8);
        assert(tv.count(R::ask) == 0);
    }
    Tv empty;
    empty.say("");
    empty.run(8);
    assert(empty.count(R::ask) == 0);
    // Circle while L2 is down drops the take.
    Tv dropped;
    dropped.hold(Action::jump_prev, 0.5f);
    hui::InputFrame in;
    in.connected = true;
    in.held = hui::action_bit(Action::jump_prev);
    in.pressed = hui::action_bit(Action::back);
    dropped.frame(in);
    assert(dropped.last() == R::talk_cancel);
}

void typed_text_waits_for_r2() {
    Tv tv;
    tv.press(Action::west);  // an example question goes into the box
    tv.run(10);
    assert(tv.count(R::ask) == 0);
    tv.press(Action::jump_next);
    assert(tv.count(R::ask) == 1 && tv.asked.back().repo == 0);
}

void switched_off() {
    Tv tv;
    Settings s;
    s.send_on_release = false;
    tv.dash.set_settings(s);
    tv.say("How are you?");
    tv.run(10);
    assert(tv.count(R::ask) == 0);
    tv.press(Action::jump_next);
    assert(tv.count(R::ask) == 1);
}

void no_model_keeps_it() {
    for (const ServerState state : { ServerState::no_model, ServerState::loading }) {
        Tv tv;
        tv.live.state = state;
        tv.say("Later");
        tv.run(8);
        assert(tv.count(R::ask) == 0);
        tv.live.state = ServerState::ready;  // ready now: it does not go off by itself, long after
        tv.run(8);
        assert(tv.count(R::ask) == 0);
        tv.press(Action::jump_next);
        assert(tv.count(R::ask) == 1);
    }
}

void while_it_answers() {
    Tv tv;
    tv.chat.answering = true;
    tv.say("And then?");
    tv.run(4);
    assert(tv.count(R::ask) == 0);  // it waits for the reply
    tv.chat.answering = false;
    tv.run(0.1f);
    assert(tv.count(R::ask) == 1);
}

// A take that waits for the reply, more words, and Circle: nothing goes out later either.
void circle_while_it_answers() {
    Tv tv;
    tv.chat.answering = true;
    tv.say("First");
    tv.run(4);  // it waits for the reply now
    tv.say("and second");
    tv.run(1);
    tv.press(Action::back);
    tv.chat.answering = false;
    tv.run(8);
    assert(tv.count(R::ask) == 0);

    // The reply ends while more is being said, and in the middle of the count: still three seconds, and all of it.
    Tv more;
    more.chat.answering = true;
    more.say("First");
    more.run(4);
    more.hold(Action::jump_prev, 0.1f);
    more.chat.mic = MicState::recording;
    more.chat.answering = false;
    more.hold(Action::jump_prev, 1);
    more.frame();
    more.chat.mic = MicState::transcribing;
    more.run(1);
    assert(more.count(R::ask) == 0);
    more.chat.mic = MicState::ready;
    more.chat.transcript = "and second";
    ++more.chat.transcript_seq;
    more.run(2.5f);
    assert(more.count(R::ask) == 0);
    more.run(1);
    assert(more.count(R::ask) == 1 && more.asked.back().path == "First and second");

    // More was said, but nothing was heard: the first still goes when the reply is over.
    Tv silent;
    silent.chat.answering = true;
    silent.say("First");
    silent.run(4);
    silent.hold(Action::jump_prev, 1);
    silent.frame();
    silent.chat.mic = MicState::silent;
    silent.chat.answering = false;
    silent.run(1);
    assert(silent.count(R::ask) == 1 && silent.asked.back().path == "First");
}

// The first-start guide through the real dashboard: what it asks of the app.
void guide() {
    Tv tv;
    tv.live.models.clear();
    tv.live.model_label.clear();
    tv.live.model_file.clear();
    tv.live.state = ServerState::no_model;
    tv.live.drives = { { "Internal storage", "/data/PS5LM/models", 400, 800 } };
    tv.run(0.1f);
    tv.asked.clear();
    tv.dash.begin_guide(true);
    assert(tv.dash.guiding());
    std::string note;
    assert(tv.dash.take_guide_note(&note) && note.find("step=pick") != std::string::npos);
    tv.run(0.1f);
    assert(tv.count(R::check_online) == 1);
    tv.press(Action::menu);       // nothing but the guide's own buttons
    tv.press(Action::page_next);
    assert(tv.asked.size() == 1 && tv.dash.page() == Dashboard::kHomePage);
    tv.press(Action::confirm);
    assert(tv.last() == R::suggested_download && tv.asked.back().repo == 0 && tv.asked.back().file == 1 &&
           tv.asked.back().path == "/data/PS5LM/models");
    Download d;
    d.repo = kSuggestions[0].repo;
    d.file = kSuggestions[0].model.file;
    d.dir = "/data/PS5LM/models";
    d.bytes = kSuggestions[0].model.bytes;
    d.state = DownloadState::running;
    tv.market.downloads = { d };
    // A take is shown, not kept and not sent.
    tv.say("What should I cook tonight?");
    tv.run(8);
    assert(tv.count(R::ask) == 0 && tv.dash.guiding());
    tv.press(Action::confirm);  // the question
    tv.press(Action::confirm);  // as it is: nothing to save
    assert(tv.count(R::settings) == 0);
    tv.run(2);
    assert(tv.count(R::load) == 0);
    // The download is saved while the screen sleeps: it loads all the same.
    tv.market.downloads[0].state = DownloadState::done;
    ModelRow m;
    m.file = "/data/PS5LM/models/" + std::string(kSuggestions[0].model.file);
    m.label = "Qwen3.8-27B-UD-Q2_K_XL";
    m.size_gib = kSuggestions[0].model.bytes / 1073741824.0;
    m.fits = true;
    tv.live.models.push_back(m);
    tv.dash.set_live(tv.live);
    tv.dash.set_market(tv.market);
    tv.dash.update_unseen(1.0f / 60);
    const R load = tv.dash.take_request();
    assert(load.kind == R::load && load.path == m.file);
    assert(tv.dash.take_guide_note(&note) && note.find("step=welcome") != std::string::npos);

    // The next process: the welcome, the settings once it is ready, and the first message, not the guide's take.
    Tv next;
    next.asked.clear();
    next.dash.restore_guide(parse_guide(note));
    next.dash.begin_guide(false);
    assert(!next.dash.guiding());
    next.run(0.2f);
    assert(next.count(R::settings) == 1 && next.dash.settings().auto_load && next.dash.settings().default_model == next.live.model_file);
    next.say("Hello");
    next.run(3.5f);
    assert(next.count(R::ask) == 1 && next.asked.back().path == "Hello");
}

// What was said to try the microphone is not left in the message box.
void guide_take_stays_in_the_guide() {
    Tv tv;
    GuideNote note;
    note.step = GuideStep::mic;
    note.model = "Qwen 3.8 27B";
    tv.dash.restore_guide(note);
    tv.dash.begin_guide(false);
    assert(tv.dash.guiding());
    tv.say("Testing, one two");
    tv.run(1);
    tv.press(Action::west);  // skip
    assert(!tv.dash.guiding());
    tv.press(Action::jump_next);
    tv.run(5);
    assert(tv.count(R::ask) == 0);
}

// No internet, through the real dashboard: a file from a PC takes the guide on, but not in the middle of a take.
void guide_offline() {
    Tv tv;
    const std::vector<ModelRow> models = tv.live.models;
    tv.live.models.clear();
    tv.live.model_label.clear();
    tv.live.model_file.clear();
    tv.live.state = ServerState::no_model;
    tv.market.online = 0;
    tv.frame();
    tv.dash.begin_guide(true);
    tv.run(0.2f);
    assert(tv.dash.wants_files() && tv.count(R::check_online) == 1);
    tv.press(Action::confirm);
    assert(tv.count(R::check_online) == 2 && tv.count(R::suggested_download) == 0);
    tv.live.models = models;
    tv.live.models[0].current = false;
    tv.run(0.1f);
    assert(tv.dash.guiding() && !tv.dash.wants_files());
    tv.press(Action::confirm);
    tv.press(Action::confirm);
    tv.run(0.1f);
    assert(tv.count(R::load) == 1);
}

// Skipped while the words are still being written down: they are not for the model. The next take is.
void guide_take_that_comes_late() {
    Tv tv;
    GuideNote note;
    note.step = GuideStep::mic;
    note.model = "Qwen 3.8 27B";
    tv.dash.restore_guide(note);
    tv.dash.begin_guide(false);
    tv.hold(Action::jump_prev, 0.1f);
    tv.chat.mic = MicState::recording;
    tv.hold(Action::jump_prev, 1);
    tv.frame();
    tv.chat.mic = MicState::transcribing;
    tv.run(0.2f);
    tv.press(Action::west);
    assert(!tv.dash.guiding());
    tv.run(0.5f);
    tv.chat.mic = MicState::ready;
    tv.chat.transcript = "Testing";
    ++tv.chat.transcript_seq;
    tv.run(8);
    assert(tv.count(R::ask) == 0);
    tv.say("Hello");
    tv.run(3.5f);
    assert(tv.count(R::ask) == 1 && tv.asked.back().path == "Hello");
}

// "Load it now?" waits while another question is open, whose buttons those are.
void offer_waits_its_turn() {
    Tv tv;
    tv.live.state = ServerState::no_model;
    tv.live.model_file.clear();
    const std::vector<ModelRow> models = tv.live.models;
    tv.live.models.clear();
    Download d;
    d.repo = kSuggestions[0].repo;
    d.file = kSuggestions[0].model.file;
    d.bytes = kSuggestions[0].model.bytes;
    d.state = DownloadState::running;
    tv.market.downloads = { d };
    tv.dash.restore_guide({ true, GuideStep::none, "Qwen 3.8 27B", "/data/PS5LM/models", true });
    tv.dash.begin_guide(false);
    tv.run(0.1f);
    tv.dash.set_storage(false, 16, true);  // any question will do
    tv.live.models = models;
    tv.live.models[0].current = false;
    tv.run(0.2f);
    tv.press(Action::confirm);  // answers the storage question, not the offer
    assert(tv.count(R::storage_app) == 1 && tv.count(R::load) == 0);
    tv.run(0.1f);
    tv.press(Action::confirm);
    assert(tv.count(R::load) == 1);
}

// Skipped with the download under way: one question when the model is there.
void offer() {
    for (const bool yes : { true, false }) {
        Tv tv;
        tv.live.state = ServerState::no_model;
        tv.live.models[0].current = false;
        tv.live.model_file.clear();
        tv.dash.restore_guide({ true, GuideStep::none, "Qwen 3.8 27B", "/data/PS5LM/models", true });
        tv.dash.begin_guide(false);
        tv.run(0.2f);
        tv.asked.clear();
        tv.press(yes ? Action::confirm : Action::back);
        assert(tv.count(R::load) == (yes ? 1 : 0));
        tv.press(Action::back);  // the question is gone either way
        assert(tv.count(R::load) == (yes ? 1 : 0));
    }
}

// No models at all: Cross on Home goes to the ones to get.
void empty_library() {
    Tv tv;
    tv.live.models.clear();
    tv.live.state = ServerState::no_model;
    tv.run(0.1f);
    tv.press(Action::confirm);
    assert(tv.dash.page() == Dashboard::kModelsPage);
    tv.press(Action::confirm);
    assert(tv.last() == R::suggested_download && tv.asked.back().file != 1);
}

// Home's memory total: with what the model may borrow, and a note while a change in Settings waits for a load.
void memory_total() {
    const auto near = [](double a, double b) { return std::fabs(a - b) < 1e-6; };
    Tv tv;
    Live & l = tv.live;
    l.pool_gib = 12.25;
    l.free_gib = 0.75;
    // Off, and before the console was asked.
    assert(near(memory_now(l).total, 12.25) && near(memory_now(l).used, 11.5) && near(memory_now(l).free, 0.75));
    assert(memory_now(Live{}).total == 0 && memory_now(Live{}).free == 0);
    // 512 chosen: the total stays, and says what the next load gets.
    tv.dash.set_system_next(512);
    tv.frame();
    assert(near(memory_now(l).total, 12.25));
    assert(tv.dash.memory_note() == "12.8 GB after a reload");
    // Taken back before a load.
    tv.dash.set_system_next(-1);
    assert(tv.dash.memory_note().empty());
    // Loaded with it: what is not borrowed yet is free, and borrowing some of it moves nothing but that.
    l.system_total_gib = 0.5;
    tv.frame();
    assert(near(memory_now(l).total, 12.75) && near(memory_now(l).used, 11.5) && near(memory_now(l).free, 1.25));
    assert(tv.dash.memory_note() == "with 512 MB extra");
    l.system_gib = 0.25;
    tv.frame();
    assert(near(memory_now(l).total, 12.75) && near(memory_now(l).used, 11.75) && near(memory_now(l).free, 1.0));
    // Off again, not loaded yet.
    tv.dash.set_system_next(0);
    assert(tv.dash.memory_note().find(" after a reload") != std::string::npos && tv.dash.memory_note() != "12.8 GB after a reload");
    tv.dash.set_system_next(-1);
    // The system runs short: the total is down to what the model has.
    l.system_total_gib = 0.25;
    tv.frame();
    assert(near(memory_now(l).total, 12.5) && near(memory_now(l).free, 0.75));
    // A next load that gets the same is no news.
    tv.dash.set_system_next(256);
    assert(tv.dash.memory_note() == "with 256 MB extra");
}

// Settings > Screen and memory > Borrow system memory, on the row.
void to_borrow_row(Tv & tv) {
    while (tv.dash.page() != Dashboard::kSettingsPage) {
        tv.press(Action::page_next);
    }
    tv.press(Action::confirm);
    for (int i = 0; i < 3; ++i) {
        tv.nav(hui::Direction::down);
    }
}

// Another amount in the list, `steps` further down; then main.cpp's answer, what the next load gets.
void choose_borrow(Tv & tv, int steps, int next) {
    tv.press(Action::confirm);
    for (int i = 0; i < steps; ++i) {
        tv.nav(hui::Direction::down);
    }
    tv.press(Action::confirm);
    assert(tv.last() == R::settings);
    tv.dash.set_system_next(next);
    tv.frame();
}

// Settings > Voice > Speech model: chosen from the list and saved, nothing asked: it counts from the next take.
void the_large_speech_model() {
    Tv tv;
    while (tv.dash.page() != Dashboard::kSettingsPage) {
        tv.press(Action::page_next);
    }
    for (int i = 0; i < 3; ++i) {
        tv.nav(hui::Direction::down);
    }
    tv.press(Action::confirm);  // into Voice's rows; the speech model is the first
    tv.press(Action::confirm);
    tv.nav(hui::Direction::down);
    tv.press(Action::confirm);
    assert(tv.last() == R::settings && tv.dash.settings().speech_model == "large");
    tv.frame();
    assert(!tv.dash.asks_reload() && !tv.dash.warns_borrow());
    tv.nav(hui::Direction::down);
    tv.press(Action::confirm);  // the switch under it
    assert(!tv.dash.settings().send_on_release && tv.dash.settings().speech_model == "large");
}

// It counts once the model loads again, so the app asks, and does it.
void borrowing_offers_a_reload() {
    Tv tv;
    tv.live.pool_gib = 12.25;
    to_borrow_row(tv);
    choose_borrow(tv, 3, 512);
    assert(tv.dash.settings().system_mib == 512 && tv.dash.asks_reload());
    tv.press(Action::page_next);  // the question takes every button
    assert(tv.dash.page() == Dashboard::kSettingsPage && tv.dash.asks_reload());
    tv.press(Action::back);  // later: the note stays
    assert(!tv.dash.asks_reload() && tv.count(R::reload) == 0 && tv.dash.memory_note() == "12.8 GB after a reload");
    choose_borrow(tv, 0, 512);  // the same again asks again
    assert(tv.dash.asks_reload());
    tv.press(Action::confirm);
    assert(!tv.dash.asks_reload() && tv.count(R::reload) == 1 && tv.count(R::load) == 0);
    tv.run(1);
    assert(tv.count(R::reload) == 1);
}

void borrowing_asks_only_when_it_helps() {
    {   // What runs has it already, or env.txt decides.
        Tv tv;
        to_borrow_row(tv);
        choose_borrow(tv, 3, -1);
        assert(!tv.dash.asks_reload());
    }
    {   // Nothing is loaded: the next model gets it.
        Tv tv;
        tv.live.state = ServerState::no_model;
        tv.live.model_label.clear();
        tv.live.models[0].current = false;
        tv.run(0.1f);
        to_borrow_row(tv);
        choose_borrow(tv, 3, 512);
        assert(!tv.dash.asks_reload());
    }
    {   // Without the memory the model would not load again: it says so, and leaves it running.
        Tv tv;
        to_borrow_row(tv);
        tv.live.models[0].fits = false;
        choose_borrow(tv, 3, 512);
        assert(tv.dash.asks_reload());
        tv.press(Action::confirm);
        assert(!tv.dash.asks_reload() && tv.count(R::reload) == 0);
    }
    {   // Another row of the list does not ask.
        Tv tv;
        to_borrow_row(tv);
        tv.dash.set_system_next(512);
        tv.nav(hui::Direction::up);  // Sleep the screen after
        choose_borrow(tv, 1, 512);
        assert(tv.dash.settings().screen_sleep_min == 5 && !tv.dash.asks_reload());
    }
}

// More than the PS5 can always spare: nothing changes before the warning is accepted.
void borrowing_a_lot_warns_first() {
    for (const auto & [steps, mib] : { std::pair{ 4, 768 }, std::pair{ 5, 1024 } }) {
        Tv tv;
        tv.live.pool_gib = 12.25;
        to_borrow_row(tv);
        const auto pick = [&, n = steps] {
            tv.press(Action::confirm);
            for (int i = 0; i < n; ++i) {
                tv.nav(hui::Direction::down);
            }
            tv.press(Action::confirm);
        };
        pick();
        tv.run(0.1f);
        assert(tv.dash.warns_borrow() && !tv.dash.asks_reload());
        assert(tv.count(R::settings) == 0 && tv.dash.settings().system_mib == 0);
        tv.press(Action::page_next);  // the warning takes every button
        assert(tv.dash.page() == Dashboard::kSettingsPage && tv.dash.warns_borrow());
        tv.press(Action::back);
        tv.run(0.1f);
        assert(!tv.dash.warns_borrow() && !tv.dash.asks_reload() && tv.count(R::settings) == 0);
        assert(tv.dash.settings().system_mib == 0);
        pick();
        tv.press(Action::confirm);  // use it anyway
        assert(tv.count(R::settings) == 1 && tv.dash.settings().system_mib == (uint32_t) mib);
        tv.dash.set_system_next(mib);
        tv.frame();
        assert(!tv.dash.warns_borrow() && tv.dash.asks_reload());
        tv.press(Action::confirm);
        assert(tv.count(R::reload) == 1);
    }
    // Up to 512 and back down from more: no warning. The same again, already accepted: only the reload.
    Tv tv;
    Settings s;
    s.system_mib = 1024;
    tv.dash.set_settings(s);
    to_borrow_row(tv);
    choose_borrow(tv, 0, 1024);
    assert(!tv.dash.warns_borrow() && tv.dash.asks_reload());
    tv.press(Action::back);
    tv.press(Action::confirm);
    tv.nav(hui::Direction::up);
    tv.nav(hui::Direction::up);
    tv.press(Action::confirm);
    assert(!tv.dash.warns_borrow() && tv.dash.settings().system_mib == 512);
}

}  // namespace

int main() {
    sends_by_itself();
    circle_stops_it();
    r2_is_at_once();
    talking_more_waits_for_all_of_it();
    anything_else_stops_it();
    nothing_said_nothing_sent();
    typed_text_waits_for_r2();
    switched_off();
    no_model_keeps_it();
    while_it_answers();
    circle_while_it_answers();
    guide();
    guide_offline();
    guide_take_stays_in_the_guide();
    guide_take_that_comes_late();
    offer();
    offer_waits_its_turn();
    empty_library();
    memory_total();
    the_large_speech_model();
    borrowing_offers_a_reload();
    borrowing_asks_only_when_it_helps();
    borrowing_a_lot_warns_first();
    std::puts("dashboard_test: ok");
    return 0;
}
