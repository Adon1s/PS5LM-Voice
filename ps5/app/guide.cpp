// SPDX-License-Identifier: GPL-3.0-or-later
#include "guide.hpp"

#include <algorithm>
#include <cstring>

namespace ps5lm {

namespace {

constexpr double kSpareGib = 1.0;        // what Market::enqueue keeps free on a drive
constexpr float  kGoneSeconds = 5;       // no download and no model: it was removed
constexpr float  kUnseenSeconds = 60;    // saved, but the library does not list it

constexpr const char * kStepNames[] = { "none", "pick", "mic", "screen", "wait", "welcome" };

const Suggestion * suggestion_of(int pick) {
    const int i = guide_suggestion(pick);
    return i < 0 ? nullptr : &kSuggestions[i];
}

// The model file's name on the console.
std::string file_of(int pick) {
    const Suggestion * s = suggestion_of(pick);
    return !s ? std::string() : s->model.save_as ? s->model.save_as : s->model.file;
}

double size_of(int pick) {
    const Suggestion * s = suggestion_of(pick);
    return !s ? 0 : (double) (s->model.bytes + (s->mmproj.file ? s->mmproj.bytes : 0)) / 1073741824.0;
}

std::string name_in(const std::string & path) { return path.substr(path.find_last_of('/') + 1); }

bool stopped(const Download & d) { return d.state == DownloadState::paused || d.state == DownloadState::failed; }

}  // namespace

int guide_suggestion(int pick) {
    if (pick < 0 || pick >= kGuidePickCount) {
        return -1;
    }
    for (int i = 0; i < kSuggestionCount; ++i) {
        if (std::strcmp(kSuggestions[i].name, kGuidePicks[pick].name) == 0) {
            return i;
        }
    }
    return -1;
}

std::string guide_text(const GuideNote & n) {
    return std::string("done=") + (n.done ? "1" : "0") + "\nstep=" + kStepNames[(int) n.step] + "\nmodel=" + n.model +
           "\ndir=" + n.dir + "\noffer=" + (n.offer ? "1" : "0") + "\n";
}

GuideNote parse_guide(const std::string & text) {
    GuideNote n;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        end = end == std::string::npos ? text.size() : end;
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "done") {
            n.done = value == "1";
        } else if (key == "offer") {
            n.offer = value == "1";
        } else if (key == "model") {
            n.model = value;
        } else if (key == "dir") {
            n.dir = value;
        } else if (key == "step") {
            for (int i = 0; i < (int) (sizeof(kStepNames) / sizeof(kStepNames[0])); ++i) {
                if (value == kStepNames[i]) {
                    n.step = (GuideStep) i;
                }
            }
        }
    }
    // A choice this version does not have (or none where one is needed): from the start.
    const bool known = std::any_of(std::begin(kGuidePicks), std::end(kGuidePicks),
                                   [&](const GuidePick & p) { return n.model == p.name; });
    if (!known) {
        n.model.clear();
        n.offer = false;
        if (n.step != GuideStep::none) {
            n.step = GuideStep::pick;
        }
    }
    return n;
}

void Guide::restore(const GuideNote & note) {
    note_ = told_ = note;
}

void Guide::ready(const World & w, bool first) {
    ready_ = true;
    if (note_.step == GuideStep::welcome && w.server == ServerState::no_model) {
        // The load it was waiting for did not come about, or the app was closed
        // before it was done. Not asked for again: a model that stops the app
        // would do it at every start.
        finish(false);
    } else if (note_.step == GuideStep::none && !note_.done) {
        if (first) {
            start();
        } else {
            note_.done = true;  // the app was in use before there was a guide
        }
    }
}

void Guide::start() {
    ready_ = true;
    note_.model.clear();
    note_.dir.clear();
    note_.offer = false;
    refusal_.clear();
    cursor_ = 0;
    moved_ = asked_online_ = proved_ = false;
    to(GuideStep::pick);
}

// This model, which is on the console: on to the microphone.
void Guide::choose(int pick, const World & w) {
    cursor_ = pick;
    refusal_.clear();
    note_.model = kGuidePicks[pick].name;
    note_.dir = folder(w);
    to(GuideStep::mic);
}

void Guide::to(GuideStep step) {
    note_.step = step;
    gone_ = 0;
    here_ = -1;
}

void Guide::finish(bool offer) {
    note_.done = true;
    note_.offer = offer;
    note_.step = GuideStep::none;
    refusal_.clear();
}

int Guide::picked() const {
    for (int i = 0; i < kGuidePickCount; ++i) {
        if (note_.model == kGuidePicks[i].name) {
            return i;
        }
    }
    return -1;
}

const Drive * Guide::drive(const World & w) const {
    const std::string dir = note_.dir.empty() ? w.settings.download_dir : note_.dir;
    for (const auto & d : w.drives) {
        if (d.models == dir) {
            return &d;
        }
    }
    return w.drives.empty() ? nullptr : &w.drives[0];
}

std::string Guide::folder(const World & w) const {
    const Drive * d = drive(w);
    return d ? d->models : note_.dir.empty() ? w.settings.download_dir : note_.dir;
}

// A download that stopped, to a drive that is not the one chosen now (or that
// is gone): starting over on this one is what was asked for.
bool Guide::elsewhere(const Download & d, const World & w) const {
    return !note_.dir.empty() && stopped(d) && d.dir != folder(w);
}

// As Market::enqueue counts it: the file, what is queued to the same drive before it, and 1 GiB to spare.
double Guide::room_needed(int pick, const World & w) const {
    const std::string dir = folder(w);
    double need = size_of(pick) + kSpareGib;
    for (const auto & d : w.downloads) {
        if (d.dir == dir && d.state != DownloadState::done) {
            need += (double) (d.bytes - std::min(d.done, d.bytes)) / 1073741824.0;
        }
    }
    return need;
}

bool Guide::has_room(int pick, const World & w) const {
    const Drive * d = drive(w);
    return !d || d->total <= 0 || d->free >= room_needed(pick, w);  // unknown: the download says so if it does not fit
}

// By its name, or by its exact size: a browser may have saved it under another
// name. All of it (`whole`), or a copy that is still growing.
const ModelRow * Guide::find(int pick, const World & w, bool whole) const {
    const std::string file = file_of(pick);
    const Suggestion * s = suggestion_of(pick);
    const ModelRow * found = nullptr;
    for (const auto & m : w.models) {
        const double bytes = m.size_gib * 1073741824.0;
        const bool same = !file.empty() && (name_in(m.file) == file || (uint64_t) (bytes + 0.5) == s->model.bytes);
        const bool all = m.whole_gib <= 0 && m.size_gib > 0;  // a header not there yet gives no size at all: neither
        if (same && (whole ? all : m.whole_gib > 0) && (!found || m.current || m.file == note_.dir + "/" + file)) {
            found = &m;
        }
    }
    return found;
}

const ModelRow * Guide::row(int pick, const World & w) const { return find(pick, w, true); }
const ModelRow * Guide::arriving(int pick, const World & w) const { return row(pick, w) ? nullptr : find(pick, w, false); }

const Download * Guide::entry(int pick, bool projector, const World & w) const {
    const Suggestion * s = suggestion_of(pick);
    const char * file = !s ? nullptr : projector ? s->mmproj.file : s->model.file;
    const Download * found = nullptr;
    for (const auto & d : w.downloads) {
        // The newest entry; one that is not finished wins.
        if (file && d.repo == s->repo && d.file == file && (!found || found->state == DownloadState::done ||
                                                            d.state != DownloadState::done)) {
            found = &d;
        }
    }
    return found;
}

// The two files download one after the other, the model first.
const Download * Guide::download(int pick, const World & w) const {
    const Download * a = entry(pick, false, w);
    const Download * b = entry(pick, true, w);
    const auto rank = [](const Download * d) {
        if (!d) {
            return 0;
        }
        switch (d->state) {
            case DownloadState::running:
            case DownloadState::retrying: return 5;
            case DownloadState::failed: return 4;
            case DownloadState::paused: return 3;
            case DownloadState::queued: return 2;
            default: return 1;
        }
    };
    return rank(b) > rank(a) ? b : a;
}

int Guide::other_entry(int pick, const World & w) const {
    const Download * d = download(pick, w);
    for (const bool projector : { false, true }) {
        const Download * e = entry(pick, projector, w);
        if (e && e != d && e->state != DownloadState::done) {
            return (int) (e - w.downloads.data());
        }
    }
    return -1;
}

float Guide::share(int pick, const World & w) const {
    double done = 0, bytes = 0;
    for (const bool projector : { false, true }) {
        if (const Download * d = entry(pick, projector, w)) {
            bytes += (double) d->bytes;
            done += d->state == DownloadState::done ? (double) d->bytes : (double) std::min(d->done, d->bytes);
        }
    }
    return bytes > 0 ? (float) (done / bytes) : 0.0f;
}

bool Guide::reads_images(int pick) const {
    const Suggestion * s = suggestion_of(pick);
    return s && s->mmproj.file;
}

bool Guide::settled(int pick, const World & w) const {
    const Download * p = entry(pick, true, w);
    return row(pick, w) && (!p || p->state == DownloadState::done || p->state == DownloadState::failed);
}

bool Guide::complete(int pick, const World & w) const {
    const ModelRow * m = row(pick, w);
    return m && (!reads_images(pick) || (m->projector_gib > 0 && m->projector_whole_gib <= 0));
}

bool Guide::can(int pick, const World & w) const {
    if (row(pick, w)) {
        return true;
    }
    const Download * d = download(pick, w);
    return w.online != 0 && ((d && d->state != DownloadState::done && !elsewhere(*d, w)) || has_room(pick, w));
}

bool Guide::stuck(const World & w) const {
    const ModelRow * m = row(picked(), w);
    return m && !m->fits;
}

void Guide::first_possible(const World & w) {
    for (int i = 0; i < kGuidePickCount; ++i) {
        if (can(i, w)) {
            cursor_ = i;
            return;
        }
    }
}

void Guide::refuse(const std::string & why) {
    if (covers()) {
        refusal_ = why;
        note_.model.clear();
        moved_ = false;
        to(GuideStep::pick);
    }
}

Guide::Act Guide::press(Button b, const World & w) {
    if (!covers() || restarting_) {
        return {};
    }
    if (b == Button::square) {
        const int p = picked();
        const Download * d = download(p, w);
        // A model that is on its way, or here and not in use, is asked about later.
        finish(note_.step != GuideStep::pick && ((d && d->state != DownloadState::done) || (row(p, w) && !row(p, w)->current)));
        return { Act::left };
    }
    const int turn = b == Button::right ? 1 : b == Button::left ? -1 : 0;
    switch (note_.step) {
        case GuideStep::pick: {
            if (turn != 0) {
                for (int i = cursor_ + turn; i >= 0 && i < kGuidePickCount; i += turn) {
                    if (can(i, w) || w.online == 0) {  // no internet: any of them can come from a PC
                        cursor_ = i;
                        moved_ = true;
                        return { Act::moved };
                    }
                }
                return { Act::refused };
            }
            if (b == Button::triangle) {
                const Drive * now = drive(w);
                if (w.drives.size() < 2 || w.online == 0) {
                    return { Act::refused };
                }
                const size_t next = ((size_t) (now - w.drives.data()) + 1) % w.drives.size();
                note_.dir = w.drives[next].models;
                refusal_.clear();
                if (!moved_ || !can(cursor_, w)) {
                    first_possible(w);
                }
                return { Act::moved };
            }
            if (b != Button::cross) {
                return { Act::refused };
            }
            if (!can(cursor_, w)) {
                return { w.online == 0 ? Act::online : Act::refused };
            }
            refusal_.clear();
            note_.model = kGuidePicks[cursor_].name;
            const bool       here = row(cursor_, w) != nullptr;
            const Download * d = download(cursor_, w);
            const bool       queued = d && d->state != DownloadState::done && !elsewhere(*d, w);
            const int        drop = d && elsewhere(*d, w) ? (int) (d - w.downloads.data()) : -1;
            const int        drop2 = drop >= 0 ? other_entry(cursor_, w) : -1;
            note_.dir = queued ? d->dir : folder(w);  // the drive on the screen, whatever was chosen before
            to(GuideStep::mic);
            if (here) {
                return { Act::turned };
            }
            if (queued) {
                return stopped(*d) ? Act{ Act::resume, (int) (d - w.downloads.data()) } : Act{ Act::turned };
            }
            Act get{ Act::download, guide_suggestion(cursor_), note_.dir };
            get.drop = drop;
            get.drop2 = drop2;
            return get;
        }
        case GuideStep::mic:
            if (b == Button::cross) {
                cursor_ = w.settings.screen_sleep_min > 0 ? 1 : 0;
                to(GuideStep::screen);
                return { Act::turned };
            }
            return { Act::refused };
        case GuideStep::screen: {
            if (turn != 0) {
                const int next = cursor_ + turn;
                if (next < 0 || next > 1) {
                    return { Act::refused };
                }
                cursor_ = next;
                return { Act::moved };
            }
            if (b == Button::circle) {
                to(GuideStep::mic);
                return { Act::turned };
            }
            if (b != Button::cross) {
                return { Act::refused };
            }
            const uint32_t minutes = cursor_ == 1 ? sleep_minutes(w.settings) : 0;
            to(GuideStep::wait);
            if (minutes == w.settings.screen_sleep_min) {
                return { Act::turned };
            }
            Act a{ Act::save };
            a.settings = w.settings;
            a.settings.screen_sleep_min = minutes;
            return a;
        }
        case GuideStep::wait: {
            if (b == Button::circle) {
                cursor_ = w.settings.screen_sleep_min > 0 ? 1 : 0;
                to(GuideStep::screen);
                return { Act::turned };
            }
            const Download * d = download(picked(), w);
            // Another choice: the model does not fit in memory, or its download
            // failed (its drive was pulled out, say) and trying again is no use.
            if ((b == Button::cross && stuck(w)) || (b == Button::triangle && d && d->state == DownloadState::failed)) {
                note_.model.clear();
                moved_ = false;
                to(GuideStep::pick);
                return { Act::turned };
            }
            if (b != Button::cross) {
                return { Act::refused };
            }
            if (d && stopped(*d)) {
                return { Act::resume, (int) (d - w.downloads.data()) };
            }
            return { Act::refused };
        }
        default: return {};
    }
}

Guide::Act Guide::update(const World & w, float dt) {
    if (!ready_ || restarting_) {
        return {};
    }
    const int        p = picked();
    const ModelRow * m = row(p, w);
    const Download * d = download(p, w);
    // The download and the model both gone (removed on the Downloads page, a
    // drive pulled out). A moment's grace: the queue and the library are read
    // a few times a second, and a saved file's header takes a while.
    if (p < 0 || m || (d && d->state != DownloadState::done)) {
        gone_ = 0;
    } else {
        gone_ += dt;
    }
    const bool lost = gone_ > (d ? kUnseenSeconds : kGoneSeconds);
    // Chosen before the answer was in that there is no internet, and nothing came: back, to bring it from a PC.
    if (covers() && note_.step != GuideStep::pick && w.online == 0 && !m && d && d->done == 0 &&
        (d->state == DownloadState::retrying || d->state == DownloadState::failed)) {
        Act forget{ Act::forget, (int) (d - w.downloads.data()) };
        forget.drop2 = other_entry(p, w);
        note_.model.clear();
        cursor_ = std::max(0, p);
        moved_ = true;
        to(GuideStep::pick);
        return forget;
    }

    switch (note_.step) {
        case GuideStep::none:
            if (note_.offer && (lost || (m && (!m->fits || m->current)) || w.server == ServerState::ready ||
                                w.server == ServerState::generating)) {
                note_.offer = false;  // nothing to ask any more
            }
            return {};
        case GuideStep::pick:
            if (!asked_online_) {
                asked_online_ = true;
                return { Act::online };
            }
            if (!moved_ || (!can(cursor_, w) && w.online != 0)) {
                first_possible(w);
            }
            // No internet, and one of the three came in from a PC, all of it: on with that one, whichever was chosen here.
            if (waits_for_file(w)) {
                int now = 0;
                for (int i = 0; i < kGuidePickCount; ++i) {
                    now |= complete(i, w) ? 1 << i : 0;
                }
                const int came = here_ < 0 ? 0 : now & ~here_;
                here_ = now;
                for (int i = 0; i < kGuidePickCount; ++i) {
                    if (came & 1 << i) {
                        choose(i, w);
                        return { Act::turned };
                    }
                }
            }
            return {};
        case GuideStep::mic:
        case GuideStep::screen:
            if (lost) {
                refuse("The download is no longer there. Pick a model again.");
                return { Act::turned };
            }
            return {};
        case GuideStep::wait:
            if (lost) {
                refuse("The download is no longer there. Pick a model again.");
                return { Act::turned };
            }
            if (m && m->current) {
                to(GuideStep::welcome);  // it runs already
                return { Act::turned };
            }
            if (m && m->fits && settled(p, w)) {
                to(GuideStep::welcome);
                restarting_ = true;
                return { Act::load, -1, m->file };
            }
            return {};
        case GuideStep::welcome: {
            const bool serving = w.server == ServerState::ready || w.server == ServerState::generating;
            const bool ours = m && m->file == w.running;
            if (w.server == ServerState::failed || w.server == ServerState::no_model || (serving && !ours) || w.chatted) {
                finish(false);
                return {};
            }
            // Only now is it known to load: from here on it does at every start.
            if (serving && !proved_) {
                proved_ = true;
                if (!w.settings.auto_load || w.settings.default_model != w.running) {
                    Act a{ Act::save };
                    a.settings = w.settings;
                    a.settings.auto_load = true;
                    a.settings.default_model = w.running;
                    return a;
                }
            }
            return {};
        }
    }
    return {};
}

bool Guide::offers(const World & w) const {
    const ModelRow * m = note_.offer && !restarting_ ? row(picked(), w) : nullptr;
    return m && m->fits && !m->current && settled(picked(), w) && w.server == ServerState::no_model;
}

Guide::Act Guide::answer_offer(bool yes, const World & w) {
    const ModelRow * m = offers(w) ? row(picked(), w) : nullptr;
    note_.offer = false;
    if (!m || !yes) {
        return {};
    }
    to(GuideStep::welcome);
    restarting_ = true;
    return { Act::load, -1, m->file };
}

bool Guide::take_note(std::string * text) {
    if (note_ == told_) {
        return false;
    }
    told_ = note_;
    *text = guide_text(note_);
    return true;
}

}  // namespace ps5lm
