// What the user can change on the Settings page, kept in
// /data/PS5LM/settings.json. Unknown or missing keys keep their defaults, so
// an old file still loads after a new setting is added.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace ps5lm {

// PS5LM Voice: MiB of the system's memory a model may borrow, 0 off: what the Settings row offers. Above the last safe
// one the PS5 can run short when its menus or Remote Play are open, so the app warns before it takes the choice.
inline constexpr uint32_t kSystemSteps[] = { 0, 128, 256, 512, 768, 1024 };
inline constexpr uint32_t kSystemSafeMib = 512;

struct Settings {
    bool        auto_load = false;  // load default_model at launch
    std::string default_model;      // a path from the library, or empty
    uint32_t    ctx_cap   = 65536;  // the planner's longest context
    std::string kv_type   = "auto"; // "auto", "f16", "q8_0", "q8_0/q4_0" or "q4_0"
    std::string disk_cache = "off"; // "off", "auto", or "on"
    uint32_t    disk_cache_mib = 4096; // SSD prompt cache limit (MiB)
    bool        sounds    = true;
    bool        tools     = true;   // file tools in the browser chat, inside the scratch folder
    bool        introspect = false;  // POST /v1/introspect: raw logits and activations (off by default)
    uint32_t    scratch_limit_gib = 2;  // warn when the scratch folder grows past this
    std::string download_dir = "/data/PS5LM/models";  // where the market saves models
    bool        report_kernel_log = false;  // the debug report includes the kernel log
    bool        report_explained  = false;  // what a debug report holds was shown before the first
    uint32_t    screen_sleep_min  = 0;      // PS5LM Lean: the screen sleeps after this many minutes without a button, 0 never
    uint32_t    system_mib        = 0;      // PS5LM Voice: MiB of the system's memory a model may borrow, one of
                                            // kSystemSteps, from the next load; PS5LM_SYSTEM_MIB in env.txt wins (sysmem.hpp)
    bool        send_on_release   = true;   // PS5LM Voice: what was said with L2 is sent by itself after a short wait;
                                            // off, R2 sends it

    bool operator==(const Settings &) const = default;
};

Settings load_settings(const char * path);
bool     save_settings(const char * path, const Settings & s);

}  // namespace ps5lm
