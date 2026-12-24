// SPDX-License-Identifier: GPL-2.0-or-later
// Offline adapter for the resource-free, depth-only subset of GCN fragment
// programs. The stage registers come from the original linked PS header.
#include <gcn_recompiler.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

static void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

static std::vector<uint8_t> read(const char *path, size_t maximum) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    require(in.good(), "cannot open input");
    const auto n = in.tellg();
    require(n > 0 && static_cast<size_t>(n) <= maximum, "invalid input length");
    std::vector<uint8_t> bytes(static_cast<size_t>(n));
    in.seekg(0);
    in.read(reinterpret_cast<char *>(bytes.data()), n);
    require(in.good(), "cannot read input");
    return bytes;
}

static uint32_t word(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

int main(int argc, char **argv) try {
    require(argc == 5, "usage: g3-static-fragment ps-header code hash output");
    const auto h = read(argv[1], 4096);
    const auto code = read(argv[2], 65536);
    require(h.size() >= 60 && h[3] == 0 && h[56] == 0, "unsupported PS header resources or interpolants");
    require(word(&h[8]) == h.size() && word(&h[12]) == 0xffffffffu && h.size() == 60,
            "invalid PS header");
    require(code.size() >= 12 && code.size() % 4 == 0 && word(code.data()) == 0xbeeb03ffu &&
            word(&code[code.size() - 4]) == 0xbf810000u &&
            (uint64_t(word(&code[4])) + 1) * 8 >= code.size() &&
            (uint64_t(word(&code[4])) + 1) * 8 <= 65536, "invalid shader code");
    uint32_t regs[10];
    for (unsigned i = 0; i < 10; ++i) regs[i] = word(&h[16 + i * 4]);
    const uint32_t r1 = regs[0], r2 = regs[1], ena = regs[4], addr = regs[5], depth = regs[8];
    require(regs[2] == 1 && regs[3] == 0 && (regs[6] & 63) == 0 && (depth & 1) &&
            !(depth & ((1u << 1) | (1u << 2) | (1u << 7) | (1u << 8))) &&
            !(ena & addr & (1u << 14)), "unsupported attachment or sample state");

    gcn_profile profile{};
    gcn_profile_default_metal(&profile);
    gcn_runtime_info runtime{};
    runtime.hw_stage = GCN_HW_PS;
    runtime.sw_stage = GCN_SW_FRAGMENT;
    runtime.fp_round_mode32 = (r1 >> 12) & 3;
    runtime.fp_round_mode16_64 = (r1 >> 14) & 3;
    runtime.fp_denorm_mode32 = (r1 >> 16) & 3;
    runtime.fp_denorm_mode16_64 = (r1 >> 18) & 3;
    runtime.num_allocated_vgprs = ((r1 & 63) + 1) * 4;
    runtime.num_user_data = (r2 >> 1) & 31;
    runtime.num_input_vgprs = (r1 >> 24) & 3;
    runtime.dx10_clamp = (r1 >> 21) & 1;
    runtime.fs.en_flags = ena;
    runtime.fs.addr_flags = addr;
    runtime.fs.z_export_format = regs[2];
    runtime.fs.num_samples = 1; // The shader declares no sample-coverage input.
    runtime.fs.mrtz_mask = 1; // The validated header enables depth export only.
    runtime.fs.front_face_all_bits = (regs[7] >> 24) & 1;
    runtime.fs.depth_before_shader = (depth >> 12) & 1;

    std::vector<uint32_t> aligned(code.size() / 4);
    std::memcpy(aligned.data(), code.data(), code.size());
    gcn_compile_desc desc{};
    desc.hw_stage = GCN_HW_PS;
    desc.sw_stage = GCN_SW_FRAGMENT;
    desc.code = aligned.data();
    desc.code_size = static_cast<uint32_t>(code.size());
    desc.hash = std::stoull(argv[3], nullptr, 16);
    require(desc.hash, "invalid program ID");
    desc.flags = GCN_COMPILE_ALLOW_NO_FOOTER;
    desc.runtime = &runtime;
    desc.profile = &profile;
    // No guest-memory callback: any program needing one is outside this subset.
    gcn_shader *shader = nullptr;
    char error[1024]{};
    require(gcn_compile(&desc, &shader, error, sizeof(error)) == GCN_OK, error);
    gcn_shader_info info{};
    gcn_shader_get_info(shader, &info);
    const bool safe = !info.num_buffers && !info.num_images && !info.num_samplers &&
        !info.num_fmasks && !info.num_image_tables && !info.null_image_reads &&
        !info.uses_guest_memory && !info.translation_failed && !info.mrt_mask &&
        !info.has_discard && !info.zeroed_write_lanes && !info.unpredicated_wave_regions &&
        !info.per_subgroup_lane_ops && !info.per_lane_ends && info.flatbuf_size_dw == 16;
    if (!safe) {
        gcn_shader_destroy(shader);
        throw std::runtime_error("unsupported shader resources, exports or translation");
    }
    size_t count = 0;
    const uint32_t *spirv = gcn_shader_spirv(shader, &count);
    if (!spirv || !count) {
        gcn_shader_destroy(shader);
        throw std::runtime_error("empty shader");
    }
    std::ofstream out(argv[4], std::ios::binary);
    out.write(reinterpret_cast<const char *>(spirv), count * sizeof(uint32_t));
    out.close();
    const bool written = out.good();
    gcn_shader_destroy(shader);
    require(written, "cannot write shader");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "g3-static-fragment: %s\n", error.what());
    return 1;
}
