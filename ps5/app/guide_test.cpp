// Host check for guide.cpp, the first-start guide's rules: no console, no screen.
//   c++ -std=c++20 -O1 -Wall -Wextra -Werror ps5/app/guide_test.cpp ps5/app/guide.cpp -o build/guide_test
// SPDX-License-Identifier: GPL-3.0-or-later
#include "guide.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>

using namespace ps5lm;
using B = Guide::Button;
using A = Guide::Act;

namespace {

// A console: what the guide sees, to change between steps.
struct Console {
    std::vector<ModelRow> models;
    std::vector<Download> downloads;
    std::vector<Drive>    drives = { { "Internal storage", "/data/PS5LM/models", 400, 800 } };
    Settings              settings;
    ServerState           server = ServerState::no_model;
    std::string           running;
    int                   online = 1;
    bool                  chatted = false;
    Guide                 guide;

    Guide::World world() const { return { models, downloads, drives, settings, server, running, online, chatted }; }
    A press(B b) { return guide.press(b, world()); }
    A update(float dt = 1.0f / 60) { return guide.update(world(), dt); }

    void queue(int suggestion, const std::string & dir, DownloadState state, double share, bool projector = false) {
        const Suggestion & s = kSuggestions[suggestion];
        const SuggestedFile & f = projector ? s.mmproj : s.model;
        Download d;
        d.repo = s.repo;
        d.file = f.file;
        d.dir = dir;
        d.bytes = f.bytes;
        d.done = (uint64_t) (share * (double) d.bytes);
        d.state = state;
        downloads.push_back(d);
    }
    void save(int suggestion, const std::string & dir, bool fits = true) {
        ModelRow m;
        m.file = dir + "/" + kSuggestions[suggestion].model.file;
        m.size_gib = kSuggestions[suggestion].model.bytes / 1073741824.0;
        m.fits = fits;
        m.plan = fits ? "fits" : "needs 12.0 GiB";
        if (kSuggestions[suggestion].mmproj.file) {  // with its projector beside it; the tests of two files take it away
            m.projector_gib = kSuggestions[suggestion].mmproj.bytes / 1073741824.0;
        }
        models.push_back(m);
    }
    // What a restart keeps: the note, through its text.
    void restart() {
        std::string text;
        guide.take_note(&text);
        const GuideNote note = parse_guide(text.empty() ? last : text);
        last = guide_text(note);
        guide = Guide();
        guide.restore(note);
    }
    // main.cpp writes the note every frame it changed.
    void keep() {
        std::string text;
        if (guide.take_note(&text)) {
            last = text;
        }
    }
    std::string last;
};

void whole_guide() {
    Console c;
    c.guide.ready(c.world(), true);
    assert(c.guide.covers() && c.guide.step() == GuideStep::pick && c.guide.cursor() == 0);
    assert(c.update().kind == A::online);  // asked once
    assert(c.update().kind == A::none);
    // Left of the first and right of the last: nowhere to go.
    assert(c.press(B::left).kind == A::refused);
    assert(c.press(B::right).kind == A::moved && c.press(B::right).kind == A::moved && c.press(B::right).kind == A::refused);
    assert(c.guide.cursor() == 2 && c.press(B::left).kind == A::moved && c.press(B::left).kind == A::moved);
    assert(c.press(B::triangle).kind == A::refused);  // one drive
    assert(c.press(B::circle).kind == A::refused);
    const A get = c.press(B::cross);
    assert(get.kind == A::download && get.index == guide_suggestion(0) && get.path == "/data/PS5LM/models");
    assert(c.guide.step() == GuideStep::mic && c.guide.model_name() == "Qwen 3.8 27B" && c.guide.picked() == 0);
    // The queue is read a moment later: that is not a lost download.
    for (int i = 0; i < 60; ++i) {
        assert(c.update().kind == A::none);
    }
    c.queue(get.index, get.path, DownloadState::running, 0.1);
    assert(c.press(B::circle).kind == A::refused && c.guide.step() == GuideStep::mic);
    assert(c.press(B::cross).kind == A::turned && c.guide.step() == GuideStep::screen && c.guide.cursor() == 0);
    assert(c.press(B::circle).kind == A::turned && c.guide.step() == GuideStep::mic);
    assert(c.press(B::cross).kind == A::turned);
    assert(c.press(B::right).kind == A::moved && c.press(B::right).kind == A::refused);
    const A sleep = c.press(B::cross);
    assert(sleep.kind == A::save && sleep.settings.screen_sleep_min == 15 && !sleep.settings.auto_load);
    c.settings = sleep.settings;
    assert(c.guide.step() == GuideStep::wait);
    for (int i = 0; i < 600; ++i) {
        assert(c.update().kind == A::none);  // still coming
    }
    assert(c.press(B::cross).kind == A::refused);
    // Saved, but the library has not read it yet: wait for that.
    c.downloads[0].state = DownloadState::done;
    c.downloads[0].done = c.downloads[0].bytes;
    assert(c.update(10).kind == A::none && c.guide.step() == GuideStep::wait);
    c.save(get.index, get.path);
    const A load = c.update();
    assert(load.kind == A::load && load.path == "/data/PS5LM/models/Qwen3.8-27B-UD-Q2_K_XL.gguf");
    assert(c.update().kind == A::none && c.press(B::square).kind == A::none);  // the app is about to restart: once is enough
    assert(!c.guide.covers());

    // The new process: loading, then ready. Only then does it load at every start.
    c.restart();
    c.server = ServerState::loading;
    c.running = load.path;
    c.models[0].current = true;
    c.guide.ready(c.world(), false);
    assert(c.guide.welcomes() && c.update().kind == A::none);
    c.server = ServerState::ready;
    const A keep = c.update();
    assert(keep.kind == A::save && keep.settings.auto_load && keep.settings.default_model == load.path &&
           keep.settings.screen_sleep_min == 15);
    c.settings = keep.settings;
    assert(c.update().kind == A::none && c.guide.welcomes());
    c.chatted = true;  // the first message ends it
    assert(c.update().kind == A::none && !c.guide.welcomes() && !c.guide.covers());
    c.restart();
    c.models.clear();
    c.server = ServerState::no_model;
    c.guide.ready(c.world(), true);
    assert(!c.guide.covers());  // done: never by itself again, not even without a model
}

void who_sees_it() {
    // In use before there was a guide: never, and it is remembered.
    Console used;
    used.guide.ready(used.world(), false);
    assert(!used.guide.covers());
    std::string text;
    assert(used.guide.take_note(&text) && parse_guide(text).done && !used.guide.take_note(&text));
    // From Settings it always comes, and skipping it leaves everything alone.
    used.save(guide_suggestion(1), "/data/PS5LM/models");
    used.models[0].current = true;
    used.server = ServerState::ready;
    used.running = used.models[0].file;
    used.guide.start();
    assert(used.guide.covers());
    used.update();
    assert(used.press(B::square).kind == A::left && !used.guide.covers() && !used.guide.offers(used.world()));
    assert(used.guide.take_note(&text) == false || parse_guide(text).done);
}

void no_room() {
    Console c;
    c.drives = { { "Internal storage", "/data/PS5LM/models", 8.0, 800 }, { "USB drive", "/mnt/usb0/PS5LM/models", 300, 400 } };
    c.guide.ready(c.world(), true);
    c.update();
    c.update();
    // 9.2 GB does not fit in 8.0; 6.7 GB, its projector included, and the spare do.
    assert(!c.guide.can(0, c.world()) && c.guide.can(1, c.world()) && c.guide.cursor() == 1);
    assert(c.press(B::left).kind == A::refused);
    assert(c.press(B::triangle).kind == A::moved);  // the USB drive: everything fits, the best one again
    assert(c.guide.drive(c.world())->name == "USB drive" && c.guide.cursor() == 0);
    const A get = c.press(B::cross);
    assert(get.kind == A::download && get.path == "/mnt/usb0/PS5LM/models");

    // The spare GiB counts, as in Market::enqueue, and the projector: 6.50 + 0.16 + 1 against 7.6.
    Console tight;
    tight.drives[0].free = 7.6;
    tight.guide.ready(tight.world(), true);
    assert(!tight.guide.can(1, tight.world()) && tight.guide.can(2, tight.world()));
    // And what is queued to the same drive.
    Console queued;
    queued.drives[0].free = 12;
    queued.guide.ready(queued.world(), true);
    assert(queued.guide.can(0, queued.world()));
    queued.queue(guide_suggestion(1), "/data/PS5LM/models", DownloadState::queued, 0);
    assert(!queued.guide.can(0, queued.world()));
    // No room anywhere: nothing to choose.
    Console full;
    full.drives[0].free = 0.2;
    full.guide.ready(full.world(), true);
    full.update();
    full.update();
    assert(full.press(B::cross).kind == A::refused && full.guide.step() == GuideStep::pick);
    // Unknown space (no ps5-exporter), or no drive read yet: let the download find out.
    Console unknown;
    unknown.drives = { { "Internal storage", "/data/PS5LM/models" } };
    unknown.guide.ready(unknown.world(), true);
    assert(unknown.guide.can(0, unknown.world()));
    unknown.drives.clear();
    const A blind = unknown.press(B::cross);
    assert(blind.kind == A::download && blind.path == unknown.settings.download_dir);
    // ... and when it was refused, the choice again, with the reason.
    unknown.guide.refuse("Not enough space");
    assert(unknown.guide.step() == GuideStep::pick && unknown.guide.refusal() == "Not enough space");
    assert(unknown.press(B::cross).kind == A::download && unknown.guide.refusal().empty());
}

void offline() {
    Console c;
    c.online = 0;
    c.guide.ready(c.world(), true);
    assert(c.update().kind == A::online);
    // Any of them can come from a PC, so all three can be looked at; none can be downloaded.
    assert(!c.guide.can(0, c.world()) && c.press(B::right).kind == A::moved && c.guide.cursor() == 1);
    c.update();
    assert(c.guide.cursor() == 1 && c.press(B::left).kind == A::moved);
    assert(c.press(B::cross).kind == A::online && c.guide.step() == GuideStep::pick);
    c.online = 1;
    assert(c.press(B::cross).kind == A::download);
    // A model that is here needs no internet.
    Console here;
    here.online = 0;
    here.save(guide_suggestion(1), "/mnt/usb0/PS5LM/models");
    here.guide.ready(here.world(), false);
    here.guide.start();
    here.update();
    here.update();
    assert(here.guide.cursor() == 1 && here.press(B::cross).kind == A::turned && here.guide.step() == GuideStep::mic);
    assert(here.press(B::cross).kind == A::turned && here.press(B::cross).kind == A::turned);
    const A load = here.update();
    assert(load.kind == A::load && load.path == here.models[0].file);
}

// No internet: a model copied over from a PC, and the guide goes on by itself once all of it is here.
void from_a_pc() {
    Console c;
    c.online = 0;
    c.guide.ready(c.world(), true);
    c.update();
    c.update();
    assert(c.guide.waits_for_file(c.world()));
    c.press(B::right);
    // It grows; the card shows it, and nothing happens before the end.
    const int small = guide_suggestion(2);
    c.save(small, "/data/PS5LM/models", false);
    ModelRow & m = c.models[0];
    const double all = m.size_gib;
    m.size_gib = 0;  // not even its header yet
    c.update();
    assert(!c.guide.row(2, c.world()) && !c.guide.arriving(2, c.world()) && c.guide.step() == GuideStep::pick);
    m.whole_gib = all;
    for (const double part : { 0.1, 0.5, 0.99 }) {
        m.size_gib = all * part;
        c.update();
        assert(c.guide.arriving(2, c.world()) && !c.guide.row(2, c.world()) && c.guide.step() == GuideStep::pick);
        assert(c.guide.cursor() == 1 && c.press(B::cross).kind == A::online);
    }
    m.size_gib = all;
    m.whole_gib = 0;
    m.fits = true;
    assert(c.update().kind == A::turned && c.guide.step() == GuideStep::mic && c.guide.model_name() == "Gemma 4 E2B");
    c.press(B::cross);
    c.press(B::cross);
    const A load = c.update();
    assert(load.kind == A::load && load.path == m.file);

    // Saved by the browser under another name: its size says which one it is.
    Console renamed;
    renamed.online = 0;
    renamed.guide.ready(renamed.world(), true);
    renamed.update();
    renamed.update();
    renamed.save(small, "/mnt/usb0/PS5LM/models");
    renamed.models[0].file = "/mnt/usb0/PS5LM/models/gemma-4-E2B_q4_0-it (1).gguf";
    assert(renamed.update().kind == A::turned && renamed.guide.model_name() == "Gemma 4 E2B");
    // Some other model is not one of the three: the guide stays, and can be skipped.
    Console other;
    other.online = 0;
    other.guide.ready(other.world(), true);
    other.update();
    other.update();
    other.save(small, "/data/PS5LM/models");
    other.models[0].file = "/data/PS5LM/models/Other.gguf";
    other.models[0].size_gib = 3;
    assert(other.update().kind == A::none && other.guide.step() == GuideStep::pick && other.press(B::square).kind == A::left);

    // Copied while the app was closed, or there before the guide was opened from Settings: chosen, not taken.
    Console there;
    there.online = 0;
    there.save(small, "/data/PS5LM/models");
    there.guide.start();
    there.update();
    for (int i = 0; i < 100; ++i) {
        assert(there.update().kind == A::none);
    }
    assert(there.guide.step() == GuideStep::pick && there.guide.cursor() == 2);
    assert(there.press(B::cross).kind == A::turned && there.guide.step() == GuideStep::mic);

    // Cross before the answer was in: the download gets nothing, and the guide comes back to the PC's way.
    Console fast;
    fast.online = -1;
    fast.guide.ready(fast.world(), true);
    fast.update();
    const A get = fast.press(B::cross);
    assert(get.kind == A::download);
    fast.queue(get.index, get.path, DownloadState::retrying, 0);
    assert(fast.update().kind == A::none);
    fast.online = 0;
    const A back = fast.update();
    assert(back.kind == A::forget && back.index == 0 && fast.guide.waits_for_file(fast.world()));
    // A download that was already coming is only a dropped connection: it goes on trying.
    Console slow;
    slow.guide.ready(slow.world(), true);
    slow.press(B::cross);
    slow.queue(0, "/data/PS5LM/models", DownloadState::retrying, 0.4);
    slow.online = 0;
    assert(slow.update().kind == A::none && slow.guide.step() == GuideStep::mic);
}

void restarts() {
    // Closed in the middle of the download: the same step again, and the download too.
    Console c;
    c.guide.ready(c.world(), true);
    c.press(B::right);
    const A get = c.press(B::cross);
    c.queue(get.index, get.path, DownloadState::queued, 0.4);
    c.press(B::cross);
    c.restart();
    assert(c.guide.covers());  // at once, before the library is read
    assert(c.update().kind == A::none);  // ... and nothing by itself until it is
    c.guide.ready(c.world(), false);
    assert(c.guide.step() == GuideStep::screen && c.guide.model_name() == "Gemma 4 12B");
    c.press(B::cross);
    // Saved while the app was closing: it loads at once.
    c.downloads[0].state = DownloadState::done;
    c.save(get.index, get.path);
    c.restart();
    c.guide.ready(c.world(), false);
    assert(c.update().kind == A::load);
    // That load never came about (the app was closed, or it crashed): not again by itself.
    c.restart();
    c.guide.ready(c.world(), false);
    assert(!c.guide.covers() && !c.guide.welcomes() && c.update().kind == A::none);

    // The load failed: Home says so, the guide is over, and nothing loads at the next start.
    Console f;
    f.last = "done=0\nstep=welcome\nmodel=Gemma 4 12B\ndir=/data/PS5LM/models\noffer=0\n";
    f.save(guide_suggestion(1), "/data/PS5LM/models");
    f.guide.restore(parse_guide(f.last));
    f.server = ServerState::loading;
    f.running = f.models[0].file;
    f.guide.ready(f.world(), false);
    assert(f.guide.welcomes());
    f.server = ServerState::failed;
    assert(f.update().kind == A::none && !f.guide.welcomes() && !f.settings.auto_load);
}

void trouble_on_the_way() {
    Console c;
    c.guide.ready(c.world(), true);
    const A get = c.press(B::cross);
    c.queue(get.index, get.path, DownloadState::failed, 0.6);
    c.press(B::cross);
    c.press(B::cross);
    assert(c.guide.step() == GuideStep::wait && c.update().kind == A::none);
    const A again = c.press(B::cross);
    assert(again.kind == A::resume && again.index == 0);
    c.downloads[0].state = DownloadState::paused;
    assert(c.press(B::cross).kind == A::resume);
    // Removed on the way: after a moment, the choice again.
    c.downloads.clear();
    assert(c.update(3).kind == A::none);
    assert(c.update(3).kind == A::turned && c.guide.step() == GuideStep::pick && !c.guide.refusal().empty());
    // A failed one that is picked again goes on instead of starting over.
    c.queue(get.index, get.path, DownloadState::failed, 0.6);
    assert(c.press(B::cross).kind == A::resume && c.guide.step() == GuideStep::mic);
    // It is here, but does not fit in memory: pick another.
    c.downloads[0].state = DownloadState::done;
    c.save(get.index, get.path, false);
    c.press(B::cross);
    c.press(B::cross);
    assert(c.guide.stuck(c.world()) && c.update().kind == A::none);
    assert(c.press(B::cross).kind == A::turned && c.guide.step() == GuideStep::pick);
}

void pulled_out_drive() {
    // Chosen, then pulled out before Cross: the drive on the screen is the one it goes to.
    Console c;
    const Drive usb{ "USB drive", "/mnt/usb0/PS5LM/models", 300, 400 };
    c.drives.push_back(usb);
    c.guide.ready(c.world(), true);
    c.press(B::triangle);
    assert(c.guide.drive(c.world())->name == "USB drive");
    c.drives.pop_back();
    assert(c.guide.drive(c.world())->name == "Internal storage");
    const A get = c.press(B::cross);
    assert(get.kind == A::download && get.path == "/data/PS5LM/models" && get.drop == -1);

    // Pulled out during the download: it fails, and another choice starts over on the drive that is there.
    Console d;
    d.drives.push_back(usb);
    d.guide.ready(d.world(), true);
    d.press(B::triangle);
    const A first = d.press(B::cross);
    assert(first.path == usb.models);
    d.queue(0, first.path, DownloadState::running, 0.3);
    d.press(B::cross);
    d.press(B::cross);
    assert(d.press(B::triangle).kind == A::refused);  // it runs: nothing to change
    d.drives.pop_back();
    d.downloads[0].state = DownloadState::failed;
    assert(d.press(B::triangle).kind == A::turned && d.guide.step() == GuideStep::pick);
    const A again = d.press(B::cross);
    assert(again.kind == A::download && again.path == "/data/PS5LM/models" && again.drop == 0);

    // Still plugged in: it goes on where it was.
    Console e;
    e.drives.push_back(usb);
    e.guide.ready(e.world(), true);
    e.press(B::triangle);
    e.press(B::cross);
    e.queue(0, usb.models, DownloadState::failed, 0.3);
    e.press(B::cross);
    e.press(B::cross);
    e.press(B::triangle);
    assert(e.press(B::cross).kind == A::resume);
    // From Settings, with no drive chosen yet: a paused download on another drive is not thrown away.
    e.guide.start();
    assert(e.press(B::cross).kind == A::resume);
}

// /data was closed at the start: nothing until the app's own storage is chosen, and then the guide.
void storage_first() {
    Console c;
    assert(!c.guide.covers() && c.update().kind == A::none);
    std::string text;
    assert(!c.guide.take_note(&text));  // nothing is remembered about a console it does not know yet
    c.guide.start();                    // Settings works all the same
    assert(c.guide.covers() && c.update().kind == A::online);
    Console d;
    d.guide.ready(d.world(), true);
    assert(d.guide.covers());
}

void skipped() {
    // In the first step: nothing is coming, so nothing is asked later.
    Console first;
    first.guide.ready(first.world(), true);
    assert(first.press(B::square).kind == A::left && !first.guide.covers());
    first.save(guide_suggestion(0), "/data/PS5LM/models");
    assert(!first.guide.offers(first.world()));

    // With the download under way: once it is here, one question, kept through a restart.
    Console c;
    c.guide.ready(c.world(), true);
    const A get = c.press(B::cross);
    c.queue(get.index, get.path, DownloadState::running, 0.2);
    assert(c.press(B::square).kind == A::left && !c.guide.covers() && !c.guide.offers(c.world()));
    c.update();
    c.restart();
    c.guide.ready(c.world(), false);
    assert(!c.guide.covers());
    c.downloads[0].state = DownloadState::done;
    c.save(get.index, get.path);
    c.update();
    assert(c.guide.offers(c.world()));
    Console no = c;
    assert(no.guide.answer_offer(false, no.world()).kind == A::none && !no.guide.offers(no.world()));
    // Another model is in use: not asked.
    Console other = c;
    other.server = ServerState::ready;
    other.update();
    other.server = ServerState::no_model;
    assert(!other.guide.offers(other.world()));
    const A yes = c.guide.answer_offer(true, c.world());
    assert(yes.kind == A::load && yes.path == c.models[0].file && c.guide.welcomes() && !c.guide.offers(c.world()));

    // Removed after all: the question is forgotten.
    Console gone;
    gone.guide.ready(gone.world(), true);
    gone.press(B::cross);
    gone.queue(guide_suggestion(0), "/data/PS5LM/models", DownloadState::running, 0.2);
    gone.press(B::square);
    gone.downloads.clear();
    gone.update(3);
    gone.update(3);
    std::string text;
    assert(gone.guide.take_note(&text) && !parse_guide(text).offer);
}

void running_already() {
    // From Settings, with the choice loaded: no restart, straight to the welcome.
    Console c;
    c.save(guide_suggestion(0), "/data/PS5LM/models");
    c.models[0].current = true;
    c.server = ServerState::ready;
    c.running = c.models[0].file;
    c.settings.screen_sleep_min = 30;
    c.guide.ready(c.world(), false);
    c.guide.start();
    assert(c.press(B::cross).kind == A::turned);
    assert(c.press(B::cross).kind == A::turned && c.guide.cursor() == 1 && c.guide.sleep_minutes(c.settings) == 30);
    assert(c.press(B::cross).kind == A::turned);  // nothing changed: nothing to save
    assert(c.update().kind == A::turned && c.guide.welcomes());
    assert(c.update().kind == A::save);
}

void notes() {
    for (const GuideStep step : { GuideStep::none, GuideStep::pick, GuideStep::mic, GuideStep::screen, GuideStep::wait, GuideStep::welcome }) {
        const GuideNote n{ true, step, "Gemma 4 E2B", "/mnt/usb0/PS5LM/models", true };
        assert(parse_guide(guide_text(n)) == n);
    }
    assert(parse_guide("") == GuideNote{});
    assert(parse_guide("\x01garbage\n=\nstep=nowhere\ndone=yes") == GuideNote{});
    // A model this version does not offer: from the start; Windows line ends are fine.
    const GuideNote old = parse_guide("done=0\r\nstep=wait\r\nmodel=Qwen 2 7B\r\noffer=1\r\n");
    assert(old.step == GuideStep::pick && old.model.empty() && !old.offer);
}

// A model that reads images is two files. Downloaded: it loads once both are here.
void two_files_downloaded() {
    using D = DownloadState;
    const int twelve = guide_suggestion(1);
    const std::string dir = "/data/PS5LM/models";
    const double all = (double) (kSuggestions[twelve].model.bytes + kSuggestions[twelve].mmproj.bytes);
    const auto near = [](double a, double b) { return a - b < 0.001 && b - a < 0.001; };
    const auto waiting = [&] {
        Console c;
        c.guide.ready(c.world(), true);
        c.update();
        c.press(B::right);
        assert(c.press(B::cross).index == twelve);
        c.queue(twelve, dir, D::running, 0.5);
        c.queue(twelve, dir, D::queued, 0, true);
        c.press(B::cross);
        c.press(B::cross);
        assert(c.guide.step() == GuideStep::wait && c.guide.reads_images(1) && !c.guide.reads_images(0));
        return c;
    };
    const auto saved = [&](Console & c) {
        c.downloads[0].state = D::done;
        c.downloads[0].done = c.downloads[0].bytes;
        c.save(twelve, dir);
        c.models[0].projector_gib = 0;
    };
    {   // One bar for both, and no load while the second is on its way.
        Console c = waiting();
        assert(near(c.guide.share(1, c.world()), 0.5 * (double) kSuggestions[twelve].model.bytes / all));
        assert(c.guide.download(1, c.world()) == &c.downloads[0]);
        saved(c);
        c.downloads[1].state = D::running;
        assert(c.guide.download(1, c.world()) == &c.downloads[1] && !c.guide.settled(1, c.world()));
        assert(c.guide.share(1, c.world()) > 0.9f && c.guide.share(1, c.world()) < 1.0f);
        for (int i = 0; i < 60 * 90; ++i) {
            assert(c.update().kind == A::none);
        }
        c.downloads[1].state = D::done;
        c.downloads[1].done = c.downloads[1].bytes;
        assert(c.update().kind == A::load);
    }
    {   // The second stopped: paused waits for Cross, failed goes on without images.
        Console c = waiting();
        saved(c);
        c.downloads[1].state = D::paused;
        assert(c.update().kind == A::none);
        const A go = c.press(B::cross);
        assert(go.kind == A::resume && go.index == 1);
        c.downloads[1].state = D::failed;
        assert(c.update().kind == A::load);
    }
    {   // The first failed while the second runs: what runs is shown, then what failed.
        Console c = waiting();
        c.downloads[0].state = D::failed;
        c.downloads[1].state = D::running;
        assert(c.guide.download(1, c.world()) == &c.downloads[1]);
        c.downloads[1].state = D::done;
        assert(c.guide.download(1, c.world()) == &c.downloads[0] && c.press(B::cross).index == 0);
    }
    {   // Skipped: asked about only once both are here.
        Console c = waiting();
        c.press(B::square);
        saved(c);
        assert(!c.guide.offers(c.world()));
        c.downloads[1].state = D::done;
        assert(c.guide.offers(c.world()));
    }
    {   // No internet after all, and nothing came: both leave the queue.
        Console c = waiting();
        c.downloads[0].state = D::retrying;
        c.downloads[0].done = 0;
        c.online = 0;
        const A out = c.update();
        assert(out.kind == A::forget && out.index == 0 && out.drop2 == 1 && c.guide.step() == GuideStep::pick);
    }
    {   // Stopped on a drive that is gone: starting over here replaces both.
        Console c;
        c.drives.push_back({ "USB drive", "/mnt/usb0/PS5LM/models", 200, 256 });
        c.queue(twelve, "/mnt/usb9/PS5LM/models", D::failed, 0.2);
        c.queue(twelve, "/mnt/usb9/PS5LM/models", D::paused, 0, true);
        c.guide.ready(c.world(), true);
        c.update();
        c.press(B::triangle);
        c.press(B::triangle);
        c.press(B::right);
        const A get = c.press(B::cross);
        assert(get.kind == A::download && get.path == dir && get.drop == 0 && get.drop2 == 1);
    }
}

// Copied from a PC: on by itself with both, on Cross with the model alone.
void two_files_from_a_pc() {
    const int twelve = guide_suggestion(1);
    const auto offline = [] {
        Console c;
        c.online = 0;
        c.guide.ready(c.world(), true);
        c.update();
        c.update();
        c.press(B::right);
        assert(c.guide.step() == GuideStep::pick && c.guide.cursor() == 1);
        return c;
    };
    {
        Console c = offline();
        c.save(twelve, "/data/PS5LM/models");
        const double whole = c.models[0].projector_gib;
        c.models[0].projector_gib = 0;  // the model came first
        assert(c.update().kind == A::none && c.guide.step() == GuideStep::pick && !c.guide.complete(1, c.world()));
        c.models[0].projector_gib = whole / 2;  // the other is on its way
        c.models[0].projector_whole_gib = whole;
        assert(c.update().kind == A::none && !c.guide.complete(1, c.world()));
        c.models[0].projector_gib = whole;
        c.models[0].projector_whole_gib = 0;
        assert(c.update().kind == A::turned && c.guide.step() == GuideStep::mic && c.guide.model_name() == "Gemma 4 12B");
    }
    {
        Console c = offline();
        c.save(twelve, "/data/PS5LM/models");
        c.models[0].projector_gib = 0;
        assert(c.update().kind == A::none);
        assert(c.press(B::cross).kind == A::turned && c.guide.step() == GuideStep::mic);
        c.press(B::cross);
        c.press(B::cross);
        assert(c.update().kind == A::load);
    }
}

}  // namespace

int main() {
    two_files_downloaded();
    two_files_from_a_pc();
    for (int i = 0; i < kGuidePickCount; ++i) {
        assert(guide_suggestion(i) >= 0 && kSuggestions[guide_suggestion(i)].tps > 0 && !kSuggestions[guide_suggestion(i)].decision);
    }
    assert(guide_suggestion(-1) == -1 && guide_suggestion(kGuidePickCount) == -1);
    whole_guide();
    who_sees_it();
    no_room();
    offline();
    from_a_pc();
    restarts();
    trouble_on_the_way();
    pulled_out_drive();
    storage_first();
    skipped();
    running_already();
    notes();
    std::puts("guide_test: ok");
    return 0;
}
