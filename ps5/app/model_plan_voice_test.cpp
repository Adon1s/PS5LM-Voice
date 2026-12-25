// Host check for PS5LM Voice's parts of model_plan.cpp, at the fork's own
// calibration (model_plan_test.cpp is upstream's suite, built with upstream's):
//   c++ -std=c++17 -O1 -Wall -Wextra -Werror ps5/app/model_plan_voice_test.cpp ps5/app/model_plan.cpp -o build/model_plan_voice_test
//   build/model_plan_voice_test
// What it checks: the reserve that lean.22 fitted to the console, the MTP
// blocks llama.cpp does not load kept out of the weights, a projector paired
// by its header, a model too big with its projector planned text only, and a
// model too big either way saying the least it needs, its cache included.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model_plan.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

// A GGUF header with string and uint32 metadata, and tensor entries (one
// dimension, type 0) at data offsets.
struct Gguf {
    std::string kvs;
    uint64_t    n = 0;
    std::string tensors;
    uint64_t    n_tensors = 0;
    template <class T> static std::string raw(T v) { return std::string((const char *) &v, sizeof(v)); }
    static std::string str(const std::string & v) { return raw<uint64_t>(v.size()) + v; }
    Gguf & kv(const std::string & k, const std::string & v) { kvs += str(k) + raw<uint32_t>(8) + str(v); n++; return *this; }
    Gguf & kv(const std::string & k, uint32_t v) { kvs += str(k) + raw<uint32_t>(4) + raw(v); n++; return *this; }
    Gguf & tensor(const std::string & name, uint64_t offset) {
        tensors += str(name) + raw<uint32_t>(1) + raw<uint64_t>(1) + raw<uint32_t>(0) + raw(offset);
        n_tensors++;
        return *this;
    }
    // magic, version 3, tensor count, metadata count, metadata, tensor list
    std::string bytes() const { return "GGUF" + raw<uint32_t>(3) + raw(n_tensors) + raw(n) + kvs + tensors; }
};

bool has_args(const ps5lm::Plan & p, const char * flag, const char * value) {
    auto it = std::find(p.args.begin(), p.args.end(), flag);
    return it != p.args.end() && it + 1 != p.args.end() && *(it + 1) == value;
}

bool near(double a, double b) { return a > b - 1e-6 && a < b + 1e-6; }

}  // namespace

int main() {
    const double budget = 11.79;  // the console's GPU free before loading, screen on (lean.21-24)

    Gguf chat;
    chat.kv("general.architecture", "qwen35").kv("general.name", "Qwen3.5 9B")
        .kv("qwen35.block_count", 32u).kv("qwen35.attention.head_count", 16u)
        .kv("qwen35.attention.head_count_kv", 4u).kv("qwen35.embedding_length", 4096u)
        .kv("qwen35.feed_forward_length", 12288u).kv("qwen35.context_length", 262144u);
    const ps5lm::ModelInfo c = ps5lm::read_model_header("Qwen3.5-9B-Q4_K_M.gguf", chat.bytes(), 5ull << 30);
    assert(c.ok && c.decision.empty());

    // lean.22's reserve: 0.35 beyond weights, cache and state at -ub 64 (and the
    // checkpoint's state), 0.25 for a projector's encoder and 0.3 for photos with
    // a causal one; a wide encoder keeps upstream's 0.5 for its 2048 ubatch.
    {
        const ps5lm::Plan t = ps5lm::plan_model(c, 64.0, 8192, "f16", ps5lm::kPromptUbatch);
        assert(t.fits && has_args(t, "-ub", "64") && near(t.reserve_gib, 0.35 + t.state_gib));
        ps5lm::ModelInfo v = c;
        v.mmproj         = "/nowhere/mmproj-F16.gguf";
        v.mmproj_bytes   = 1ull << 30;
        v.projector_type = "qwen3vl_merger";
        const ps5lm::Plan vp = ps5lm::plan_model(v, 64.0, 8192, "f16");
        assert(vp.fits && has_args(vp, "-ub", "256") && has_args(vp, "--image-max-tokens", "1280"));
        const double ub_extra = (256 - 64) * 12288.0 * 38.0 / 1073741824.0;
        assert(near(vp.reserve_gib, 0.35 + vp.state_gib + 0.25 + 0.3 + ub_extra));
        v.projector_type = "gemma3";
        const ps5lm::Plan gp = ps5lm::plan_model(v, 64.0, 8192, "f16");
        assert(gp.fits && has_args(gp, "-ub", "2048") && near(gp.reserve_gib, 0.35 + gp.state_gib + 0.25 + 0.5));
    }

    // A model that does not fit says the least it needs, its cache at 4k
    // included, and fits once the screen's memory is added.
    {
        const ps5lm::Plan q4 = ps5lm::plan_model(c, 64.0, 4096, "q4_0", ps5lm::kPromptUbatch);
        assert(q4.fits && q4.ctx == 4096);
        const double least = q4.total_gib;  // 4k, q4_0, -ub 64: the least this model can run with
        assert(least > q4.weights_gib + q4.state_gib + q4.reserve_gib);
        const ps5lm::Plan short_by = ps5lm::plan_model(c, least - 0.2);
        assert(!short_by.fits && near(short_by.total_gib, least));  // the cache is counted
        assert(short_by.why.find("needs") == 0);
        assert(ps5lm::plan_model(c, least - 0.2 + 0.36).fits);  // the screen's memory makes it fit
    }

    // Tensors llama.cpp does not load (the MTP block a file declares with
    // nextn_predict_layers) stay out of the weights; a header cut before the
    // end of its tensor list leaves them counted.
    {
        Gguf mtp;
        mtp.kv("general.architecture", "qwen35").kv("general.name", "Qwen3.8-27B")
            .kv("qwen35.block_count", 3u).kv("qwen35.nextn_predict_layers", 1u)
            .kv("qwen35.attention.head_count", 16u).kv("qwen35.attention.head_count_kv", 4u)
            .kv("qwen35.embedding_length", 4096u).kv("qwen35.context_length", 262144u)
            .tensor("blk.0.ffn_up.weight", 0).tensor("blk.1.ffn_up.weight", 1000)
            .tensor("blk.2.nextn.eh_proj.weight", 2000).tensor("blk.2.ffn_up.weight", 2500)
            .tensor("output.weight", 3000);
        const std::string head = mtp.bytes();
        const uint64_t    file = (head.size() + 31) / 32 * 32 + 4000;
        const ps5lm::ModelInfo q = ps5lm::read_model_header("Qwen3.8-27B-UD-Q2_K_XL.gguf", head, file);
        assert(q.ok && q.n_layer == 2 && q.unloaded_bytes == 1000);
        const ps5lm::ModelInfo cut =
            ps5lm::read_model_header("Qwen3.8-27B-UD-Q2_K_XL.gguf", head.substr(0, head.size() - 9), file);
        assert(cut.ok && cut.unloaded_bytes == 0);
        // They count once the draft is on, since it loads them, and it needs more room to spare here than upstream's.
        const ps5lm::Plan all = ps5lm::plan_model(cut, budget), drafts = ps5lm::plan_model(q, budget);
        assert(!all.mtp && drafts.mtp && near(all.weights_gib, drafts.weights_gib));
        ps5lm::ModelInfo plain = q;
        plain.has_mtp = false;
        const double base = ps5lm::plan_model(plain, budget, 8192, "f16", ps5lm::kPromptUbatch).total_gib;
        const double extra = 2.0 * 4 * 256 * 8192 * 2 / 1073741824.0 + 0.15 + 1000 / 1073741824.0;  // cache, buffers, the layers
        const auto at = [&](double gib) { return ps5lm::plan_model(q, gib, 8192, "f16", ps5lm::kPromptUbatch); };
        const ps5lm::Plan off = at(base + extra + 0.39), on = at(base + extra + 0.41);
        assert(off.fits && !off.mtp && on.fits && on.mtp);
        const double less = on.weights_gib - off.weights_gib;
        assert(less > 999 / 1073741824.0 && less < 1001 / 1073741824.0);
        assert(c.unloaded_bytes == 0);
    }

    // How long the whole file must be, from its tensors (here f32, one value each: 4 bytes at 3000), so half a copy
    // is told from a model. A list with a type unknown here says nothing.
    {
        Gguf g;
        g.kv("general.architecture", "llama").kv("llama.block_count", 2u).tensor("blk.0.a.weight", 0).tensor("blk.1.a.weight", 3000);
        const std::string head = g.bytes();
        const uint64_t    data = (head.size() + 31) / 32 * 32;
        const auto info = [&](uint64_t file) { return ps5lm::read_model_header("m.gguf", head, file); };
        assert(info(data + 3004).whole_bytes == data + 3004 && !info(data + 3004).cut_short);
        assert(!info(data + 3020).cut_short);  // padding after the last tensor is fine
        assert(info(data + 3003).cut_short && info(data + 100).cut_short && info(head.size()).cut_short);
        std::string odd = head;
        odd[odd.size() - 12] = 99;  // the last tensor's type
        assert(ps5lm::read_model_header("m.gguf", odd, data).whole_bytes == 0);
        assert(!ps5lm::read_model_header("m.gguf", odd, data).cut_short);
    }

    // A projector pairs by its header when its name does not ("mmproj-F16.gguf",
    // as Unsloth names every one), the larger of two matches wins, another
    // model's projector never pairs, and the name rule still comes first.
    {
        char dir[] = "/tmp/model_plan_voice_test.XXXXXX";
        assert(mkdtemp(dir));
        const std::string at = dir;
        const auto write = [&](const std::string & name, const Gguf & g, size_t pad) {
            std::ofstream(at + "/" + name, std::ios::binary) << g.bytes() << std::string(pad, '\0');
        };
        Gguf qwen = chat;
        qwen.kv("general.type", "model").kv("general.basename", "Qwen3.8-27B")
            .kv("general.base_model.0.repo_url", "https://huggingface.co/Qwen/Qwen3.8-27B");
        Gguf f16;
        f16.kv("general.architecture", "clip").kv("general.type", "mmproj").kv("clip.projector_type", "qwen3vl_merger")
            .kv("general.basename", "Qwen3.8-27B")
            .kv("general.base_model.0.repo_url", "https://huggingface.co/Qwen/Qwen3.8-27B");
        Gguf other;
        other.kv("general.architecture", "clip").kv("general.type", "mmproj").kv("general.basename", "gemma-4-31B");
        write("Qwen3.8-27B-UD-IQ2_S.gguf", qwen, 0);
        write("mmproj-F16.gguf", f16, 4096);
        write("mmproj-small.gguf", f16, 1024);   // the same base, smaller: loses to F16
        write("mmproj-other.gguf", other, 8192);  // another model's: never pairs
        const ps5lm::ModelInfo m = ps5lm::read_model_info(at + "/Qwen3.8-27B-UD-IQ2_S.gguf");
        assert(m.basename == "Qwen3.8-27B" && m.gguf_type == "model");
        assert(m.mmproj == at + "/mmproj-F16.gguf" && m.mmproj_bytes > 4096);
        assert(m.projector_type == "qwen3vl_merger");
        write("mmproj-Qwen3.8-27B-Q8_0.gguf", f16, 0);
        assert(ps5lm::read_model_info(at + "/Qwen3.8-27B-UD-IQ2_S.gguf").mmproj == at + "/mmproj-Qwen3.8-27B-Q8_0.gguf");
        write("Plain-7B.gguf", chat, 0);  // no base-model keys: by name only
        assert(ps5lm::read_model_info(at + "/Plain-7B.gguf").mmproj.empty());
        for (const char * n : { "Qwen3.8-27B-UD-IQ2_S.gguf", "mmproj-F16.gguf", "mmproj-small.gguf", "mmproj-other.gguf",
                                "mmproj-Qwen3.8-27B-Q8_0.gguf", "Plain-7B.gguf" }) {
            unlink((at + "/" + n).c_str());
        }
        rmdir(dir);
    }

    // A copy under way, whatever there is of it: a projector is not the model's before all of it is here, and a model
    // that ends inside its header or its tensor list is not one yet.
    {
        char dir[] = "/tmp/model_plan_voice_test.XXXXXX";
        assert(mkdtemp(dir));
        const std::string at = dir, model = at + "/gemma-4-12b.gguf", projector = at + "/mmproj-gemma-4-12b.gguf";
        Gguf p;
        p.kv("general.architecture", "clip").kv("general.type", "mmproj").tensor("v.a.weight", 0).tensor("v.b.weight", 3000);
        const std::string head = p.bytes();
        const uint64_t    whole = (head.size() + 31) / 32 * 32 + 3004;
        const std::string all = head + std::string(whole - head.size(), '\0');
        const auto put = [](const std::string & path, const std::string & bytes) { std::ofstream(path, std::ios::binary) << bytes; };
        put(model, chat.bytes());
        for (const size_t n : { (size_t) 0, (size_t) 20, p.kvs.size() + 24, head.size() - 1 }) {
            put(projector, all.substr(0, n));  // not even its header, or its tensor list, yet
            const ps5lm::ModelInfo m = ps5lm::read_model_info(model);
            assert(m.ok && m.mmproj.empty() && m.mmproj_bytes == 0 && m.mmproj_part_bytes == 0 && m.mmproj_whole_bytes == 0);
        }
        for (const size_t n : { head.size(), (size_t) whole / 2, (size_t) whole - 1 }) {
            put(projector, all.substr(0, n));
            const ps5lm::ModelInfo m = ps5lm::read_model_info(model);
            assert(m.ok && m.mmproj.empty() && m.mmproj_part_bytes == n && m.mmproj_whole_bytes == whole);
        }
        put(projector, all);
        const ps5lm::ModelInfo m = ps5lm::read_model_info(model);
        assert(m.mmproj == projector && m.mmproj_bytes == whole && m.mmproj_part_bytes == 0 && m.mmproj_whole_bytes == 0);
        const std::string before = ps5lm::list_ggufs({ at });
        assert(before.find("mmproj-gemma-4-12b.gguf " + std::to_string(whole)) != std::string::npos);
        put(projector, all + "x");
        assert(ps5lm::list_ggufs({ at }) != before);
        // The model itself, cut off inside its tensor list.
        Gguf t = chat;
        t.tensor("blk.0.a.weight", 0).tensor("blk.1.a.weight", 3000);
        put(model, t.bytes().substr(0, t.bytes().size() - 5));
        assert(!ps5lm::read_model_info(model).ok);
        unlink(model.c_str());
        unlink(projector.c_str());
        rmdir(dir);
    }

    // A model too big with its projector but not without it is planned text
    // only (Qwen 3.8 27B UD-IQ3_XXS, measured text only at 8k with the screen
    // on, was listed as too big); with room for images, images; with room for
    // neither, what it needs.
    {
        ps5lm::ModelInfo v = c;
        v.mmproj         = "/nowhere/mmproj-F16.gguf";
        v.mmproj_bytes   = 1ull << 30;
        v.projector_type = "qwen3vl_merger";
        const double text_least   = ps5lm::plan_model(c, 64.0, 4096, "q4_0", ps5lm::kPromptUbatch).total_gib;
        const double images_least = ps5lm::plan_model(v, 64.0, 4096, "q4_0").total_gib;
        assert(images_least > text_least + 1.0);
        const double      between = (text_least + images_least) / 2;
        const ps5lm::Plan t       = ps5lm::plan_model(v, between);
        assert(t.fits && t.text_only && t.images_gib > between);
        assert(t.why.rfind("text only (images need ", 0) == 0 && t.why.find("GiB free") != std::string::npos);
        assert(std::find(t.args.begin(), t.args.end(), "--mmproj") == t.args.end());
        const ps5lm::Plan room = ps5lm::plan_model(v, images_least + 0.01);
        assert(room.fits && !room.text_only && has_args(room, "--mmproj", "/nowhere/mmproj-F16.gguf"));
        const ps5lm::Plan none = ps5lm::plan_model(v, text_least - 0.2);
        assert(!none.fits && !none.text_only && none.why.find("needs") == 0);
    }

    std::puts("model_plan_voice_test: ok");
    return 0;
}
