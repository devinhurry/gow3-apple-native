// SPDX-License-Identifier: GPL-2.0-or-later
// Offline-only adapter for ps4-native-mac's GCN recompiler.  All addresses in
// the reader are synthetic: no guest memory or runtime capture is consulted.
#include <gcn_recompiler.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

static void need(bool ok, const char *why) {
    if (!ok) throw std::runtime_error(why);
}

static std::vector<uint8_t> read(const char *path, size_t limit) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    auto n = f.tellg();
    need(n >= 0 && static_cast<uint64_t>(n) <= limit, "bad input length");
    std::vector<uint8_t> result(static_cast<size_t>(n));
    f.seekg(0);
    f.read(reinterpret_cast<char *>(result.data()), n);
    need(f.good(), "cannot read input");
    return result;
}

static uint32_t word(const std::vector<uint8_t> &b, size_t at) {
    need(at + 4 <= b.size(), "short job");
    uint32_t v;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

struct Memory {
    static constexpr uint64_t fetch = 0x1000000, vertices = 0x2000000;
    std::array<uint8_t, 4096> code{};
    std::array<uint32_t, 128> table{};
};

static bool readGuest(void *context, uint64_t address, void *out, uint64_t size) {
    auto &m = *static_cast<Memory *>(context);
    auto copy = [&](uint64_t base, const void *src, size_t bytes) {
        if (address < base || address - base > bytes || size > bytes - (address - base)) return false;
        std::memcpy(out, static_cast<const uint8_t *>(src) + (address - base), size);
        return true;
    };
    return copy(Memory::fetch, m.code.data(), m.code.size()) ||
           copy(Memory::vertices, m.table.data(), sizeof(m.table));
}

int main(int argc, char **argv) try {
    need(argc == 5, "usage: gcn-static-vertex job shader output.spv attributes.txt");
    auto job = read(argv[1], 4096);
    auto input = read(argv[2], 65536);
    need(job.size() >= 100 && !std::memcmp(job.data(), "G3SV", 4) && word(job, 4) == 1,
         "bad job header");
    uint64_t id;
    std::memcpy(&id, job.data() + 8, 8);
    const uint32_t rsrc1 = word(job, 16), rsrc2 = word(job, 20);
    const uint32_t fetchReg = word(job, 24), tableReg = word(job, 28);
    const uint32_t count = word(job, 32), fetchWords = word(job, 36);
    need(input.size() >= 8 && input.size() % 4 == 0 && id && count <= 12 &&
         fetchWords <= 256 && job.size() == 104 + fetchWords * 4, "bad job sizes");
    need((count && fetchReg <= 14 && tableReg == 2 && fetchWords) ||
         (!count && fetchReg == 255 && tableReg == 255 && !fetchWords), "bad fetch pointers");

    Memory memory{};
    for (unsigned i = 0; i < 16; ++i) {
        // The only compile-time information taken from these neutral V#s is
        // their static number class/swizzle; the address and stride merely
        // select Metal stage-in fetch, never enter the emitted recipe.
        memory.table[4*i] = 0x20000;
        memory.table[4*i+1] = 16u << 16;
        memory.table[4*i+2] = 65536;
        memory.table[4*i+3] = word(job, 40 + 4*i);
    }
    std::memcpy(memory.code.data(), job.data()+104, fetchWords*4);
    std::vector<uint32_t> code(input.size()/4);
    std::memcpy(code.data(), input.data(), input.size());
    std::vector<uint32_t> regs(0xd000);
    regs[0x2c4a] = rsrc1;
    regs[0x2c4b] = rsrc2;
    gcn_profile profile{};
    gcn_profile_default_metal(&profile);
    gcn_runtime_info rt{};
    need(gcn_runtime_info_from_regs(regs.data(), regs.size(), GCN_HW_VS, GCN_SW_VERTEX,
                                    &profile, &rt), "invalid VS registers");
    // The WAD does not contain the draw's clip mode. Emit raw GCN position;
    // the existing dynamic clip wrapper must apply the actual draw state.
    rt.vs.emulate_depth_negative_one_to_one = false;
    rt.vs.clip_disable = false;
    gcn_compile_desc desc{};
    desc.hw_stage = GCN_HW_VS;
    desc.sw_stage = GCN_SW_VERTEX;
    desc.code = code.data();
    desc.code_size = static_cast<uint32_t>(input.size());
    desc.hash = id;
    desc.flags = GCN_COMPILE_ALLOW_NO_FOOTER;
    desc.runtime = &rt;
    desc.profile = &profile;
    desc.read_guest = readGuest;
    desc.read_ctx = &memory;
    if (count) {
        desc.user_data[fetchReg] = static_cast<uint32_t>(Memory::fetch);
        desc.user_data[tableReg] = static_cast<uint32_t>(Memory::vertices);
    }
    char error[1024]{};
    gcn_shader *shader = nullptr;
    need(gcn_compile(&desc, &shader, error, sizeof(error)) == GCN_OK, error);
    gcn_shader_info info{};
    gcn_shader_get_info(shader, &info);
    std::fprintf(stderr, "buffers=%u images=%u samplers=%u attributes=%u flat=%u "
                 "fetch=%u inline=%u failed=%u guest=%u image_tables=%u null_reads=%u\n",
                 info.num_buffers, info.num_images, info.num_samplers, info.num_vertex_attribs,
                 info.flatbuf_size_dw, info.has_fetch_shader, info.fetch_shader_inlined,
                 info.translation_failed, info.uses_guest_memory, info.num_image_tables,
                 info.null_image_reads);
    // The upstream pass unconditionally declares a clip-plane buffer even
    // with mask zero. No instructions read it in this specialization.
    gcn_buffer_binding clip{};
    const bool unusedClip = info.num_buffers == 1 &&
        gcn_shader_get_buffer(shader, 0, &clip) && clip.type == GCN_BUFFER_CLIP_PLANES &&
        !clip.is_written && rt.vs.user_clip_plane_mask == 0;
    // G3L2/G3V1 do not encode buffer or texture specializations. Reject even
    // read-only buffers until a runtime can prove those specializations.
    need(!info.translation_failed && !info.uses_guest_memory && !info.null_image_reads &&
         !info.num_image_tables && unusedClip && !info.num_images && !info.num_samplers &&
         !info.num_fmasks && !info.fetch_shader_inlined && info.flatbuf_size_dw == 16 &&
         info.num_vertex_attribs == count && info.has_fetch_shader == bool(count) &&
         (!count || info.fetch_shader_sgpr_base == fetchReg),
         "unsupported vertex resource or fetch specialization");
    need(info.vertex_offset_sgpr == -1 && info.instance_offset_sgpr == -1,
         "fetch offset SGPR requires an unsupported layout");
    std::ofstream attrs(argv[4]);
    for (unsigned i = 0; i < count; ++i) {
        gcn_vertex_attrib a{};
        need(gcn_shader_get_vertex_attrib(shader, i, &a) && a.location == i &&
             a.sgpr_base == tableReg && a.dword_offset % 4 == 0 && a.dword_offset / 4 < 16 &&
             !a.divisor && !a.step_rate && !a.inst_offset && !a.data_format && !a.num_format,
             "unsupported vertex attribute");
        attrs << a.location << ' ' << unsigned(a.dest_vgpr) << ' ' << unsigned(a.num_elements)
              << ' ' << unsigned(a.sgpr_base) << ' ' << unsigned(a.dword_offset) << '\n';
    }
    attrs.close();
    need(attrs.good(), "cannot write attribute description");
    size_t n = 0;
    const uint32_t *spirv = gcn_shader_spirv(shader, &n);
    need(spirv && n, "empty SPIR-V");
    std::ofstream out(argv[3], std::ios::binary);
    out.write(reinterpret_cast<const char *>(spirv), n*4);
    out.close();
    gcn_shader_destroy(shader);
    need(out.good(), "cannot write shader");
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "gcn-static-vertex: %s\n", e.what());
    return 1;
}
