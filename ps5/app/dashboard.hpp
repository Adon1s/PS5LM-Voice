// PS5LM's screen on the TV, five pages along a dock, switched with L1/R1:
//   - Home: the loaded model and how fast it runs, and where the network
//     reaches it.
//   - Models: the models on this console, the ones suggested for it, a
//     Hugging Face search, and the downloads.
//   - API: the endpoints the loaded model answers, and how to call them.
//   - Console: temperature, power and load over the last minutes or hour.
//   - Settings: categories of rows, with the logs under Diagnostics.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "chat_view.hpp"
#include "guide.hpp"
#include "market.hpp"
#include "settings.hpp"
#include "stats.hpp"
#include "usb_input.hpp"

#include "core/input.hpp"
#include "core/tween.hpp"
#include "gfx/backdrop_spec.hpp"
#include "gfx/draw_list.hpp"
#include "ui/components/input_prompt.hpp"
#include "ui/feedback.hpp"
#include "ui/fonts.hpp"
#include "ui/glyphs.hpp"
#include "ui/motion.hpp"

#include <string>
#include <vector>

namespace ps5lm {

struct DashboardFrame {
    hui::gfx::BackdropSpec backdrop;
    hui::gfx::DrawList     scene;
    hui::gfx::DrawList     overlay;
    bool                   glass         = false;
    std::uint32_t          glass_texture = 0;
};

// PS5LM Lean: what the screen costs, for Home's memory bar, the screen-off
// question and the Models page.
struct ScreenInfo {
    double cost_gib   = 360.0 / 1024;  // what the screen holds of the pool
    bool   measured   = false;         // measured on this console (screen-cost.txt)
    double budget_gib = 0;             // what a model may have with the screen on, from the planner
};

class Dashboard {
  public:
    static constexpr int kPages = 5;
    static constexpr int kHomePage = 0, kModelsPage = 1, kApiPage = 2, kConsolePage = 3, kSettingsPage = 4;
    // The Models page's sections.
    static constexpr int kSections = 4;
    static constexpr int kLocal = 0, kSuggested = 1, kSearch = 2, kDownloads = 3;

    explicit Dashboard(const hui::ui::Fonts & fonts);

    void set_live(const Live & live) { live_ = live; }
    void set_screen(const ScreenInfo & s) { screen_ = s; }
    // PS5LM Lean: the sleep timer ran out: five seconds on the TV that any
    // button cancels, then Request::screen_sleep. False when something else
    // (a question, a countdown, slow work) is on the screen.
    bool start_sleep_countdown();
    bool screen_countdown() const { return countdown_ >= 0; }
    // Slow work in progress: a spinner and these lines over everything, and
    // no input until it is cleared (empty title).
    void set_busy(std::string title, std::string text = {}) {
        busy_title_ = std::move(title);
        busy_text_ = std::move(text);
    }
    bool busy() const { return !busy_title_.empty(); }
    void open_library();  // the models on this console, cursor on the loaded one
    void show_downloads();
    void set_settings(const Settings & s) { settings_ = s; }
    // PS5LM Voice: what this start of the app asked for of the system's memory, MiB, and whether env.txt set it
    // (PS5LM_SYSTEM_MIB, which wins over the Settings row).
    void set_system_memory(int mib, bool from_env) {
        system_now_mib_ = mib;
        system_from_env_ = from_env;
    }
    // PS5LM Voice: what the next load may borrow, MiB, once Settings changed it; -1 while it is what this start may.
    void set_system_next(int mib) { system_next_mib_ = mib; }
    // PS5LM Voice: why the app went back to 512: the PS5 ran short of memory with this much to borrow, MiB, or a load with
    // it did not finish. 0: it did not go back.
    void set_borrow_back(int had_mib, bool loading) {
        borrow_back_mib_ = had_mib;
        borrow_back_loading_ = loading;
    }
    std::string memory_note() const;  // beside "Memory": "12.8 GB after a reload", "with 512 MB extra", or empty
    bool asks_reload() const { return reload_dialog_; }
    bool warns_borrow() const { return borrow_warning_ != 0; }
    const Settings & settings() const { return settings_; }
    void set_logs(std::vector<std::string> app, std::vector<std::string> llama);
    bool wants_logs() const;  // the logs are on screen: keep them fresh
    void set_market(MarketView view) { market_ = std::move(view); }
    // PS5LM Lean: the Home chat's conversation and push-to-talk microphone
    // (chat_view.hpp), from the chat engine each frame.
    void set_chat(ChatView view) { chat_ = std::move(view); }
    // PS5LM Voice: the first-start guide (guide.hpp). restore_guide() at start with guide.txt, so a guide under way
    // is on the screen at once; begin_guide() once the library and the queue are known. `first`: nobody has used
    // the app on this console. main.cpp writes the note whenever take_guide_note() has a new one.
    void restore_guide(const GuideNote & note) { guide_.restore(note); }
    void begin_guide(bool first);
    bool guiding() const { return guide_.covers(); }
    bool wants_files() const { return guide_.waits_for_file(guide_world()); }  // a model copied from a PC may come any time
    bool take_guide_note(std::string * text) { return guide_.take_note(text); }
    // The guide's download was refused (no room, most often): back to the choice, with the reason.
    void refuse_guide(const std::string & why) { guide_.refuse(why); }
    // For a loop without a screen (the sleep timer): the model still loads when its download is done.
    void update_unseen(float dt) { tick_guide(dt, nullptr); }
    // Where the app keeps its files: full storage (/data), or its own, of
    // `app_gib`. `ask`: full storage is closed and no choice was made yet, so
    // the question comes up over whatever page is open.
    void set_storage(bool full, double app_gib, bool ask) {
        full_storage_ = full;
        app_storage_gib_ = app_gib;
        if (ask) {
            storage_dialog_ = true;
            storage_howto_ = false;
        }
    }
    // The debug report's row: being written, or where the last one went.
    void set_report_status(bool busy, std::string status) {
        report_busy_ = busy;
        report_status_ = std::move(status);
    }
    int       page() const { return page_; }
    bool      wants_text_input() const { return prompt_.is_open() && !busy(); }
    InputMode input_mode() const { return input_mode_; }
    void      update(const hui::InputFrame & input, float dt, hui::ui::Feedback & feedback,
                     const TextInput & text = {}, const PointerInput & pointer = {},
                     const InputActivity & activity = {});
    void      draw(DashboardFrame & frame) const;

    // What the user asked for, once: load or unload a model, or the settings
    // changed (read them with settings()).
    struct Request {
        enum Kind { none, load, unload, settings, clear_scratch, market_search, market_open, market_plan, market_download,
                    market_download_unload, download_pause, download_resume, download_remove, suggested_download, ask,
                    debug_report, storage_app, restart,
                    // PS5LM Lean, after the question and the countdown: the screen off in
                    // place and remembered; off and the model reloaded; a model that needs
                    // the screen's memory loaded without it (path). screen_off_now is the
                    // PC's test request (in place, not remembered); screen_sleep the
                    // sleep timer's (in place, not remembered, any button wakes it).
                    screen_off, screen_off_restart, load_screen_off, screen_off_now, screen_sleep,
                    // PS5LM Lean, the Home chat: the talk button went down (start
                    // recording), came up (stop and transcribe), or the take was
                    // abandoned (stop, transcribe nothing); start a new chat (forget
                    // the conversation). Sending, typed or spoken, stays `ask`.
                    talk_start, talk_stop, talk_cancel, chat_new,
                    // PS5LM Voice, the first-start guide: does huggingface.co answer.
                    check_online,
                    // PS5LM Voice: the running model again, as it is, so a changed setting counts.
                    reload } kind = none;
        std::string path;   // a model, a market query, the folder a download goes to (empty: the setting), or what to ask
        int repo = -1, file = -1;  // a market file, a download's index (repo), or a suggestion's (repo; file 1: for the guide)
        int drop = -1;             // PS5LM Voice: a stopped download this one replaces, by its index
        int drop2 = -1;            // ... and its second file, or the one that goes with a download_remove
    };
    Request take_request() {
        Request r = request_;
        request_ = {};
        return r;
    }

  private:
    void go_to(int page, hui::ui::Feedback * feedback);
    void update_home(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_models(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_local(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_suggested(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_market(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_downloads(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_settings(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_picker(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_logs(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_prompt_text(const TextInput & text, hui::ui::Feedback & feedback);
    void handle_pointer(const PointerInput & pointer, hui::InputFrame * input, hui::ui::Feedback & feedback);
    void start_download(hui::ui::Feedback & feedback);
    void refilter_logs();
    const std::vector<std::string> & log_view() const { return log_llama_ ? llama_view_ : app_view_; }

    void draw_status(hui::gfx::DrawList & list) const;
    void draw_dock(hui::gfx::DrawList & list) const;
    void draw_cursor(hui::gfx::DrawList & list) const;
    void draw_home(hui::gfx::DrawList & list) const;
    void draw_requests(hui::gfx::DrawList & list, const hui::gfx::Rect & panel) const;
    void draw_feed(hui::gfx::DrawList & list, float x, float w, float top, float bottom, bool self = false) const;
    // PS5LM Lean, the Home chat: the conversation, the message box under it,
    // the line over the box that says why nothing was transcribed or sent,
    // and the talk button, the box's buttons and the scroll.
    void draw_chat(hui::gfx::DrawList & list, const hui::gfx::Rect & view) const;
    void draw_box(hui::gfx::DrawList & list) const;
    void draw_chat_note(hui::gfx::DrawList & list, float x, float w, float y) const;
    hui::gfx::Rect chat_box() const;   // the message box, as tall as its text
    hui::gfx::Rect chat_view() const;  // where the conversation shows, over the box
    float chat_height(float w) const;  // the whole conversation laid out, for the scroll's end
    void update_chat(const hui::InputFrame & input, float dt, hui::ui::Feedback & feedback);
    void send_box(hui::ui::Feedback & feedback);
    bool can_count_down() const;  // PS5LM Voice: what was said may send itself
    void say(std::string head, std::string detail, bool fault = false, float seconds = 5);
    void draw_models(hui::gfx::DrawList & list) const;
    void draw_local(hui::gfx::DrawList & list, const hui::gfx::Rect & area) const;
    void draw_suggested(hui::gfx::DrawList & list, const hui::gfx::Rect & area) const;
    void draw_market(hui::gfx::DrawList & list, const hui::gfx::Rect & area) const;
    void draw_downloads(hui::gfx::DrawList & list, const hui::gfx::Rect & area) const;
    void draw_api(hui::gfx::DrawList & list) const;
    void draw_console(hui::gfx::DrawList & list) const;
    void draw_settings(hui::gfx::DrawList & list) const;
    void draw_picker(hui::gfx::DrawList & list) const;
    void draw_speech_models(hui::gfx::DrawList & l, float y) const;  // PS5LM Voice
    void draw_logs(hui::gfx::DrawList & list, const hui::gfx::Rect & area) const;
    void draw_dialogs(hui::gfx::DrawList & list) const;
    void draw_report_dialog(hui::gfx::DrawList & list) const;
    void draw_reload_dialog(hui::gfx::DrawList & list) const;
    void draw_borrow_warning(hui::gfx::DrawList & list) const;
    bool borrow_question() const { return reload_dialog_ || borrow_warning_ != 0; }
    const ModelRow * reloads() const;  // the running model, when it still fits with what the next load gets
    void draw_storage_dialog(hui::gfx::DrawList & list) const;
    void update_storage_dialog(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void draw_busy(hui::gfx::DrawList & list) const;
    // PS5LM Voice: the first-start guide, a whole screen for each step, and the
    // question that comes when it was skipped with the download under way.
    Guide::World guide_world() const;
    void update_guide(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void update_offer(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void tick_guide(float dt, hui::ui::Feedback * feedback);
    void do_guide(const Guide::Act & act, hui::ui::Feedback * feedback);
    bool offering() const;  // the "Load it now?" question is open
    void draw_guide(hui::gfx::DrawList & list) const;
    void draw_guide_pick(hui::gfx::DrawList & list) const;
    void draw_guide_mic(hui::gfx::DrawList & list) const;
    void draw_guide_screen(hui::gfx::DrawList & list) const;
    void draw_guide_wait(hui::gfx::DrawList & list) const;
    void draw_guide_welcome(hui::gfx::DrawList & list, const hui::gfx::Rect & view) const;
    void draw_offer(hui::gfx::DrawList & list) const;
    void press_talk(const hui::InputFrame & input, hui::ui::Feedback & feedback);
    void draw_hints(hui::gfx::DrawList & list) const;

    // PS5LM Voice: the screen-off question, the countdown after it, and the
    // memory bar that shows the screen's share.
    enum class ScreenAsk { none, off, off_reload, load, load_images, sleep };
    void ask_screen_off(ScreenAsk what, std::string model, hui::ui::Feedback & feedback);
    void update_screen_off(const hui::InputFrame & input, float dt, hui::ui::Feedback & feedback);
    void draw_screen_question(hui::gfx::DrawList & list) const;
    void draw_countdown(hui::gfx::DrawList & list) const;
    void draw_memory(hui::gfx::DrawList & list, float x, float y, float w) const;
    std::string screen_mb() const;  // "370 MB"
    float wake_line(hui::gfx::DrawList & list, float x, float y, float size, hui::gfx::Color c, bool center) const;
    struct ActionHint {
        hui::ui::Hint hint;
        hui::Action   action = hui::Action::count;
    };
    std::vector<ActionHint> current_hints() const;
    void draw_action_hints(hui::gfx::DrawList & list, const hui::ui::Hint * hints, int count, float right_x,
                           const hui::ui::HintLayout & layout) const;
    int  hit_action_hints(float px, float py, const hui::ui::Hint * hints, int count, float right_x,
                          const hui::ui::HintLayout & layout) const;

    const hui::ui::Fonts & fonts_;
    Live        live_;
    ScreenInfo  screen_;
    Request     request_;
    ChatView    chat_;  // PS5LM Lean: set_chat
    Guide       guide_;  // PS5LM Voice: the first-start guide
    std::string guide_heard_;            // what the microphone step's last take said
    bool        guide_take_ = false;     // a take was made in this step: what the microphone says is about it
    bool        guide_talk_ = false;     // the last take was the guide's: its words never go into the box
    // PS5LM Lean, the Home chat's own state.
    std::string box_;                    // the message box: a transcript or typed text, until it is sent
    bool        box_spoken_ = false;     // ... some of it came from the microphone
    uint32_t    taken_seq_ = 0;          // the last transcript the box took
    bool        talking_ = false;        // the talk button is down and talk_start was asked
    bool        send_waits_ = false;     // R2 while a reply comes: sent when it ends
    float       send_in_ = -1;           // PS5LM Voice: seconds before what was said sends itself, or < 0
    float       chat_scroll_ = 0;        // pixels up from the newest message
    float       new_chat_armed_ = 0;     // seconds left for a second Square to start a new chat
    bool        devices_ = false;        // the panel shows the other devices' requests, not the chat
    MicState    mic_seen_ = MicState::off;  // the microphone's state last frame
    float       level_clock_ = 0;        // since the meter last took a level
    std::vector<float> levels_;          // the take's levels, newest last, for the meter
    std::string note_head_, note_detail_;  // the line over the box
    bool        note_fault_ = false;
    float       note_left_ = 0;          // seconds it stays
    ScreenAsk   screen_ask_ = ScreenAsk::none;  // the question is open
    std::string screen_model_;                  // ... for this model (ScreenAsk::load)
    float       countdown_ = -1;                // seconds left before the screen goes off, or < 0

    float age_   = 0;  // seconds since start
    float clock_ = 0;  // idle motion
    std::string busy_title_, busy_text_;
    hui::ui::InputPrompt prompt_;          // a message typed on Home
    int   demo_ = 0;                       // the next demo to send
    float load_shown_ = 0;                 // the load's share as drawn, eased between samples
    bool  was_serving_ = false;              // for the sound when a model becomes ready
    std::vector<std::string> unfinished_;    // downloads not saved yet, for the sound when one is

    int   page_ = 0;
    int   page_from_ = 0;
    float page_age_ = 10;           // seconds since the page changed
    hui::tween::Spring dock_x_;     // the current tab's marker
    hui::tween::Spring rows_y_;     // the focused row's highlight, on the Models and Settings pages

    // Models.
    int   section_ = kLocal;
    bool  in_list_ = false;         // the focus is on the list, not the sections
    int   local_cursor_ = 0;
    int   suggested_cursor_ = 0;
    int   market_chip_ = 0;         // which search the chips select
    int   market_repo_ = 0;         // cursor in the repositories
    int   market_file_ = 0;         // cursor in the open repository's files
    bool  market_files_ = false;    // the cursor is in the files
    bool  market_searched_ = false;
    bool  market_confirm_ = false;  // asking whether to unload the model first
    bool  market_space_ = false;    // telling that the download does not fit where it would go
    std::string market_dir_;        // where this download goes instead of the setting, or empty
    int   dl_cursor_ = 0;
    int   dl_confirm_ = -1;         // the row Square was pressed on once (a second press deletes)
    MarketView market_;

    // Settings.
    Settings settings_;
    int   setting_category_ = 0;
    int   setting_row_ = 0;
    bool  in_rows_ = false;         // the focus is on the rows, not the categories
    bool  picker_ = false;          // a row's choices are open in a list under it
    int   picker_cursor_ = 0;
    bool  full_storage_ = true;     // /data is open to the app
    int   system_now_mib_ = 0;      // PS5LM Voice: set_system_memory()
    int   system_next_mib_ = -1;    // PS5LM Voice: set_system_next()
    int   borrow_back_mib_ = 0;     // PS5LM Voice: set_borrow_back()
    bool  borrow_back_loading_ = false;
    uint32_t borrow_warning_ = 0;   // PS5LM Voice: this much may freeze the PS5: not saved until it is accepted
    bool  ask_reload_ = false;      // PS5LM Voice: an amount to borrow was just chosen
    bool  reload_dialog_ = false;   // ... and only counts once the model loads again: now, or later
    bool  system_from_env_ = false;
    double app_storage_gib_ = 16;
    bool  storage_dialog_ = false;  // full storage is closed: use the app's own, or how to open it
    bool  storage_howto_ = false;   // ... showing how to open it
    bool  report_dialog_ = false;   // what a debug report holds, before the first
    bool  report_busy_ = false;     // one is being written
    std::string report_status_;     // "Saved to ...", or why it failed

    // Console.
    bool  console_hour_ = false;    // the charts show the last hour, not the last two minutes

    // Diagnostics.
    std::vector<std::string> app_log_, llama_log_;    // as read
    std::vector<std::string> app_view_, llama_view_;  // after the filter
    bool  log_llama_ = false;
    bool  log_errors_ = false;
    int   log_scroll_ = 0;          // lines up from the newest

    InputMode    input_mode_ = InputMode::controller;
    PointerInput pointer_{};
};

}  // namespace ps5lm
