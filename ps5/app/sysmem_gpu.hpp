// PS5LM Voice, test: the GPU's work in one kind of memory (sysmem.hpp decides which).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <functional>
#include <string>

struct ggml_backend_device;

namespace ps5lm {

struct GpuCheck {
    bool        ok = false;
    std::string error;        // what failed, when it did
    size_t      values = 0;   // results compared
    size_t      wrong  = 0;
    double      gb_s   = 0;   // read and written by the GPU, GB a second
};

// Takes a buffer of `bytes` from ggml's GPU, puts numbers in the first half, has the GPU write their doubles to the
// second, reads them back and compares them; then times 200 rounds of it. `allocated` runs right after the buffer
// exists. `device` null: the first GPU ggml has.
GpuCheck gpu_check(size_t bytes, const std::function<void()> & allocated = {}, ggml_backend_device * device = nullptr);

}  // namespace ps5lm
