// The GPU's side of the system-memory test (sysmem_gpu.hpp), through ggml.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sysmem_gpu.hpp"

#include "ggml-backend.h"
#include "ggml.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <memory>
#include <vector>

namespace ps5lm {
namespace {

constexpr int kPasses = 200;  // for the timing: each pass reads one half and writes the other

struct FreeContext { void operator()(ggml_context * c) const { ggml_free(c); } };
struct FreeBackend { void operator()(ggml_backend * b) const { ggml_backend_free(b); } };
struct FreeBuffer { void operator()(ggml_backend_buffer * b) const { ggml_backend_buffer_free(b); } };

using Context = std::unique_ptr<ggml_context, FreeContext>;
using Backend = std::unique_ptr<ggml_backend, FreeBackend>;
using Buffer = std::unique_ptr<ggml_backend_buffer, FreeBuffer>;

// Called before the GPU's work (done false, to fill `in`) and after it (done true, to read `out`).
using Data = std::function<void(ggml_tensor * in, ggml_tensor * out, bool done)>;

// Doubles `n` floats at the start of `buffer` into its second half, `passes` times. Seconds taken, or -1.
double run_doubling(ggml_backend * backend, ggml_backend_buffer * buffer, int64_t n, size_t half, int passes,
                    const Data & data) {
    ggml_init_params params = {};
    params.mem_size = ggml_tensor_overhead() * (size_t) (passes + 4) + ggml_graph_overhead_custom((size_t) passes + 8, false);
    params.no_alloc = true;
    Context ctx(ggml_init(params));
    if (!ctx) {
        return -1;
    }
    char * const  base = (char *) ggml_backend_buffer_get_base(buffer);
    ggml_tensor * in = ggml_new_tensor_1d(ctx.get(), GGML_TYPE_F32, n);
    if (ggml_backend_tensor_alloc(buffer, in, base) != GGML_STATUS_SUCCESS) {
        return -1;
    }
    ggml_cgraph * graph = ggml_new_graph_custom(ctx.get(), (size_t) passes + 8, false);
    ggml_tensor * last = nullptr;
    for (int i = 0; i < passes; ++i) {
        ggml_tensor * out = ggml_add(ctx.get(), in, in);
        if (ggml_backend_tensor_alloc(buffer, out, base + half) != GGML_STATUS_SUCCESS) {
            return -1;
        }
        ggml_build_forward_expand(graph, out);
        last = out;
    }
    if (data) {
        data(in, last, false);
    }
    const auto t = std::chrono::steady_clock::now();
    if (ggml_backend_graph_compute(backend, graph) != GGML_STATUS_SUCCESS) {
        return -1;
    }
    ggml_backend_synchronize(backend);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    if (data) {
        data(in, last, true);
    }
    return seconds;
}

GpuCheck check(size_t bytes, const std::function<void()> & allocated, ggml_backend_device * device) {
    GpuCheck r;
    for (size_t i = 0; !device && i < ggml_backend_dev_count(); ++i) {
        ggml_backend_dev_t d = ggml_backend_dev_get(i);
        const auto         type = ggml_backend_dev_type(d);
        if (type == GGML_BACKEND_DEVICE_TYPE_GPU || type == GGML_BACKEND_DEVICE_TYPE_IGPU) {
            device = d;
        }
    }
    if (!device) {
        r.error = "no GPU";
        return r;
    }
    const size_t  half = bytes / 2;
    const int64_t n = (int64_t) (half / sizeof(float));
    Buffer        buffer(ggml_backend_buft_alloc_buffer(ggml_backend_dev_buffer_type(device), bytes));
    if (!buffer) {
        r.error = "no buffer";
        return r;
    }
    if (allocated) {
        allocated();
    }
    Backend backend(ggml_backend_dev_init(device, nullptr));
    if (!backend) {
        r.error = "no GPU queue for the test";
        return r;
    }
    const auto value = [](int64_t i) { return (float) (i % 8388607) + 0.5f; };  // exact as floats, doubled too
    if (run_doubling(backend.get(), buffer.get(), n, half, 1, [&](ggml_tensor * in, ggml_tensor * out, bool done) {
            constexpr int64_t  kPiece = 1 << 18;  // a MiB at a time: the app's own memory is short
            std::vector<float> piece((size_t) std::min(kPiece, n));
            for (int64_t at = 0; at < n; at += kPiece) {
                const int64_t count = std::min(kPiece, n - at);
                const size_t  offset = (size_t) at * sizeof(float), size = (size_t) count * sizeof(float);
                if (!done) {
                    for (int64_t i = 0; i < count; ++i) {
                        piece[(size_t) i] = value(at + i);
                    }
                    ggml_backend_tensor_set(in, piece.data(), offset, size);
                } else {
                    ggml_backend_tensor_get(out, piece.data(), offset, size);
                    for (int64_t i = 0; i < count; ++i) {
                        r.wrong += piece[(size_t) i] != 2.0f * value(at + i);
                    }
                }
            }
        }) < 0) {
        r.error = "the GPU's work failed";
        return r;
    }
    r.values = (size_t) n;
    const double s = run_doubling(backend.get(), buffer.get(), n, half, kPasses, {});
    if (s <= 0) {
        r.error = "the GPU's timed work failed";
        return r;
    }
    r.gb_s = (double) bytes * kPasses / 1e9 / s;
    r.ok = r.wrong == 0;
    if (!r.ok) {
        r.error = "the GPU's results are wrong";
    }
    return r;
}

}  // namespace

GpuCheck gpu_check(size_t bytes, const std::function<void()> & allocated, ggml_backend_device * device) {
    try {
        return check(bytes, allocated, device);
    } catch (const std::exception & e) {  // ggml-vulkan throws the driver's errors
        GpuCheck r;
        r.error = std::string("the GPU driver failed: ") + e.what();
        return r;
    }
}

}  // namespace ps5lm
