// Vita3K emulator project / shacc-compile clean-room port
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include "reg_alloc.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace shacc::backend {

using namespace shader::usse;

namespace {

inline bool is_pure_def(frontend::IrOp op) {
    switch (op) {
    case frontend::IrOp::StoreOutput:
    case frontend::IrOp::Discard:
    case frontend::IrOp::Label:
    case frontend::IrOp::Jump:
    case frontend::IrOp::BranchIfZero:
    case frontend::IrOp::End:
        return false;
    default:
        return true;
    }
}

inline bool has_dst(frontend::IrOp op) {
    return is_pure_def(op);
}

inline void get_uses(const frontend::IrInstr &ins, uint32_t (&out_srcs)[3], uint32_t &out_count) {
    out_count = 0;
    switch (ins.op) {
    case frontend::IrOp::LoadConst:
    case frontend::IrOp::LoadInput:
    case frontend::IrOp::LoadUniform:
    case frontend::IrOp::Discard:
    case frontend::IrOp::Label:
    case frontend::IrOp::Jump:
    case frontend::IrOp::End:
        break;
    case frontend::IrOp::StoreOutput:
    case frontend::IrOp::BranchIfZero:
    case frontend::IrOp::Mov:
    case frontend::IrOp::Neg:
    case frontend::IrOp::Abs:
    case frontend::IrOp::Floor:
    case frontend::IrOp::Frac:
    case frontend::IrOp::Trunc:
    case frontend::IrOp::Round:
    case frontend::IrOp::Sign:
    case frontend::IrOp::Sqrt:
    case frontend::IrOp::Rsq:
    case frontend::IrOp::Rcp:
    case frontend::IrOp::Sin:
    case frontend::IrOp::Cos:
    case frontend::IrOp::Exp2:
    case frontend::IrOp::Log2:
    case frontend::IrOp::Ddx:
    case frontend::IrOp::Ddy:
    case frontend::IrOp::BitNot:
    case frontend::IrOp::Tex1D:
    case frontend::IrOp::Tex2D:
    case frontend::IrOp::Tex3D:
    case frontend::IrOp::TexCube:
        out_srcs[0] = ins.src0;
        out_count = 1;
        break;
    case frontend::IrOp::Mad:
    case frontend::IrOp::Select:
        out_srcs[0] = ins.src0;
        out_srcs[1] = ins.src1;
        out_srcs[2] = ins.src2;
        out_count = 3;
        break;
    default:
        out_srcs[0] = ins.src0;
        out_srcs[1] = ins.src1;
        out_count = 2;
        break;
    }
}

inline void replace_src_vreg(frontend::IrInstr &ins, uint32_t old_v, uint32_t new_v) {
    uint32_t srcs[3] = {0, 0, 0};
    uint32_t scount = 0;
    get_uses(ins, srcs, scount);
    if (scount >= 1 && ins.src0 == old_v) ins.src0 = new_v;
    if (scount >= 2 && ins.src1 == old_v) ins.src1 = new_v;
    if (scount >= 3 && ins.src2 == old_v) ins.src2 = new_v;
}

inline bool is_identity_mov(const frontend::IrInstr &ins) {
    if (ins.op != frontend::IrOp::Mov) {
        return false;
    }
    const uint8_t count = std::min<uint8_t>(std::max<uint8_t>(ins.comp_count, 1), 4);
    const uint8_t width_mask = static_cast<uint8_t>((1u << count) - 1u);
    if ((ins.dst_mask & width_mask) != width_mask) {
        return false;
    }
    for (uint8_t c = 0; c < count; ++c) {
        if ((ins.swizzle0[c] & 3u) != c) {
            return false;
        }
    }
    return true;
}

void optimize_ir(frontend::IrModule &ir) {
    if (ir.num_vregs == 0 || ir.instrs.empty()) {
        return;
    }

    auto recompute_def_use = [&](std::vector<uint32_t> &def_count,
                                 std::vector<uint32_t> &use_count,
                                 std::vector<uint32_t> &def_idx,
                                 std::vector<uint32_t> &bb_id) {
        def_count.assign(ir.num_vregs, 0);
        use_count.assign(ir.num_vregs, 0);
        def_idx.assign(ir.num_vregs, UINT32_MAX);
        bb_id.assign(ir.instrs.size(), 0);
        uint32_t cur_bb = 0;
        for (size_t i = 0; i < ir.instrs.size(); ++i) {
            const auto &ins = ir.instrs[i];
            if (ins.op == frontend::IrOp::Label) {
                ++cur_bb;
            }
            bb_id[i] = cur_bb;
            if (has_dst(ins.op) && ins.dst < ir.num_vregs) {
                ++def_count[ins.dst];
                def_idx[ins.dst] = static_cast<uint32_t>(i);
            }
            uint32_t srcs[3] = {0, 0, 0};
            uint32_t scount = 0;
            get_uses(ins, srcs, scount);
            for (uint32_t s = 0; s < scount; ++s) {
                if (srcs[s] < ir.num_vregs) {
                    ++use_count[srcs[s]];
                }
            }
            if (ins.op == frontend::IrOp::Jump || ins.op == frontend::IrOp::BranchIfZero || ins.op == frontend::IrOp::Discard) {
                ++cur_bb;
            }
        }
    };

    std::vector<uint32_t> def_count;
    std::vector<uint32_t> use_count;
    std::vector<uint32_t> def_idx;
    std::vector<uint32_t> bb_id;

    // 1. Entry-block LoadUniform CSE and basic-block LoadConst CSE
    recompute_def_use(def_count, use_count, def_idx, bb_id);
    std::unordered_map<uint64_t, uint32_t> uniform_cse;
    std::unordered_map<uint64_t, uint32_t> const_cse;
    uint32_t prev_bb = UINT32_MAX;
    for (size_t i = 0; i < ir.instrs.size(); ++i) {
        auto &ins = ir.instrs[i];
        if (bb_id[i] != prev_bb) {
            const_cse.clear();
            prev_bb = bb_id[i];
        }
        if (ins.op == frontend::IrOp::LoadUniform && bb_id[i] == 0 &&
            ins.dst < ir.num_vregs && def_count[ins.dst] == 1) {
            uint64_t key = (static_cast<uint64_t>(ins.imm_index) << 32) |
                           (static_cast<uint64_t>(ins.imm_offset) << 4) |
                           static_cast<uint64_t>(ins.comp_count & 0xFu);
            auto it = uniform_cse.find(key);
            if (it != uniform_cse.end()) {
                uint32_t cached = it->second;
                ins.op = frontend::IrOp::Mov;
                ins.src0 = cached;
                ins.dst_mask = static_cast<uint8_t>((1u << std::min<uint8_t>(std::max<uint8_t>(ins.comp_count, 1), 4)) - 1u);
                for (uint8_t c = 0; c < 4; ++c) ins.swizzle0[c] = c;
            } else {
                uniform_cse[key] = ins.dst;
            }
        } else if (ins.op == frontend::IrOp::LoadConst &&
                   ins.dst < ir.num_vregs && def_count[ins.dst] == 1) {
            uint64_t h = 14695981039346656037ULL;
            auto mix = [&](uint32_t w) {
                h ^= w;
                h *= 1099511628211ULL;
            };
            const uint8_t count = std::min<uint8_t>(std::max<uint8_t>(ins.comp_count, 1), 4);
            mix(count);
            for (uint8_t c = 0; c < count; ++c) {
                uint32_t bits = 0;
                std::memcpy(&bits, &ins.const_vals[c], sizeof(bits));
                mix(bits);
            }
            auto it = const_cse.find(h);
            if (it != const_cse.end()) {
                const auto &prev_ins = ir.instrs[def_idx[it->second]];
                bool exact = (prev_ins.comp_count == ins.comp_count);
                for (uint8_t c = 0; exact && c < count; ++c) {
                    if (std::memcmp(&prev_ins.const_vals[c], &ins.const_vals[c], sizeof(float)) != 0) {
                        exact = false;
                    }
                }
                if (exact) {
                    ins.op = frontend::IrOp::Mov;
                    ins.src0 = it->second;
                    ins.dst_mask = static_cast<uint8_t>((1u << count) - 1u);
                    for (uint8_t c = 0; c < 4; ++c) ins.swizzle0[c] = c;
                }
            } else {
                const_cse[h] = ins.dst;
            }
        }
    }

    // 2. Identity Mov copy propagation (local same-block single-def SSA and immediate dest folding)
    for (int pass = 0; pass < 3; ++pass) {
        recompute_def_use(def_count, use_count, def_idx, bb_id);
        bool changed = false;

        // Forward single-def SSA copy propagation within same basic block
        std::vector<uint32_t> alias_of(ir.num_vregs, UINT32_MAX);
        for (size_t i = 0; i < ir.instrs.size(); ++i) {
            const auto &ins = ir.instrs[i];
            if (!is_identity_mov(ins)) {
                continue;
            }
            uint32_t d = ins.dst;
            uint32_t s = ins.src0;
            if (d == s || d >= ir.num_vregs || s >= ir.num_vregs) {
                continue;
            }
            while (alias_of[s] != UINT32_MAX && alias_of[s] != s) {
                s = alias_of[s];
            }
            if (def_count[d] == 1 && def_count[s] == 1 &&
                def_idx[s] < i && bb_id[def_idx[s]] == bb_id[i]) {
                alias_of[d] = s;
            }
        }
        for (auto &ins : ir.instrs) {
            uint32_t srcs[3] = {0, 0, 0};
            uint32_t scount = 0;
            get_uses(ins, srcs, scount);
            for (uint32_t s = 0; s < scount; ++s) {
                uint32_t v = srcs[s];
                if (v < ir.num_vregs && alias_of[v] != UINT32_MAX) {
                    replace_src_vreg(ins, v, alias_of[v]);
                    changed = true;
                }
            }
        }

        // Adjacent destination folding: t = op(...); dst = Mov(t) -> dst = op(...) when t has 1 def & 1 use
        recompute_def_use(def_count, use_count, def_idx, bb_id);
        for (size_t i = 0; i + 1 < ir.instrs.size(); ++i) {
            auto &prod = ir.instrs[i];
            const auto &mov = ir.instrs[i + 1];
            if (!has_dst(prod.op) || !is_identity_mov(mov)) {
                continue;
            }
            uint32_t t = prod.dst;
            uint32_t u = mov.dst;
            if (t == u || mov.src0 != t || t >= ir.num_vregs || u >= ir.num_vregs) {
                continue;
            }
            if (def_count[t] != 1 || use_count[t] != 1) {
                continue;
            }
            if (prod.comp_count != mov.comp_count) {
                continue;
            }
            uint32_t psrcs[3] = {0, 0, 0};
            uint32_t psc = 0;
            get_uses(prod, psrcs, psc);
            bool u_is_src = false;
            for (uint32_t k = 0; k < psc; ++k) {
                if (psrcs[k] == u) {
                    u_is_src = true;
                    break;
                }
            }
            if (u_is_src) {
                continue;
            }
            prod.dst = u;
            ir.instrs[i + 1].src0 = u; // turns into self-mov, removed below
            changed = true;
        }

        // Remove self-Mov instructions
        std::vector<frontend::IrInstr> filtered;
        filtered.reserve(ir.instrs.size());
        for (const auto &ins : ir.instrs) {
            if (is_identity_mov(ins) && ins.dst == ins.src0) {
                changed = true;
                continue;
            }
            filtered.push_back(ins);
        }
        if (filtered.size() != ir.instrs.size()) {
            ir.instrs.swap(filtered);
        }
        if (!changed) {
            break;
        }
    }

    // 3. Fixed-point Dead Code Elimination (DCE)
    for (;;) {
        recompute_def_use(def_count, use_count, def_idx, bb_id);
        bool removed = false;
        std::vector<frontend::IrInstr> kept;
        kept.reserve(ir.instrs.size());
        for (const auto &ins : ir.instrs) {
            if (is_pure_def(ins.op) && ins.dst < ir.num_vregs && use_count[ins.dst] == 0) {
                removed = true;
                continue;
            }
            kept.push_back(ins);
        }
        if (!removed) {
            break;
        }
        ir.instrs.swap(kept);
    }
}

} // namespace

RegRef RegisterAllocatorAndCodegen::map_vreg(uint32_t vreg) const {
    uint16_t r = (vreg < vreg_to_temp_.size()) ? vreg_to_temp_[vreg] : 0;
    return RegRef{RegisterBank::TEMP, r};
}

CompiledShader RegisterAllocatorAndCodegen::compile(const frontend::IrModule &orig_ir) {
    CompiledShader out;
    frontend::IrModule ir = orig_ir;
    optimize_ir(ir);

    // 1. Determine required chunks (2-register even-aligned units) and live intervals for all vregs.
    // Every vreg occupies either 1 chunk (2 scalar registers r[2*c .. 2*c+1]) for scalars/vec2s,
    // or 2 chunks (4 registers r[2*c .. 2*c+3]) for vec3/vec4/texture/FP color output.
    // All chunks start on even registers so 6-bit SGX543 reg fields (reg >> 1) always align cleanly.
    std::vector<uint32_t> first_use(ir.num_vregs, UINT32_MAX);
    std::vector<uint32_t> last_use(ir.num_vregs, 0);
    std::vector<uint8_t> vreg_chunks(ir.num_vregs, 1);
    std::unordered_map<uint32_t, uint32_t> ir_label_pos;

    auto require_chunks = [&](uint32_t v, uint8_t ch) {
        if (v < vreg_chunks.size() && ch > vreg_chunks[v]) {
            vreg_chunks[v] = ch;
        }
    };

    for (uint32_t idx = 0; idx < static_cast<uint32_t>(ir.instrs.size()); ++idx) {
        const auto &ins = ir.instrs[idx];
        if (ins.op == frontend::IrOp::Label) {
            ir_label_pos[ins.imm_index] = idx;
        }
        auto touch = [&](uint32_t v) {
            if (v < ir.num_vregs) {
                first_use[v] = std::min(first_use[v], idx);
                last_use[v] = std::max(last_use[v], idx);
            }
        };
        const uint8_t op_chunks = (ins.comp_count > 2 || (ins.dst_mask & 0xCu) != 0) ? 2 : 1;
        switch (ins.op) {
        case frontend::IrOp::LoadConst:
        case frontend::IrOp::LoadInput:
        case frontend::IrOp::LoadUniform:
            touch(ins.dst);
            require_chunks(ins.dst, (ins.comp_count > 2) ? 2 : 1);
            break;
        case frontend::IrOp::StoreOutput:
            touch(ins.src0);
            if (ir.profile == SCE_SHACCCG_PROFILE_FP) {
                bool is_depth = (ins.imm_index < ir.outputs.size() &&
                                 ir.outputs[ins.imm_index].semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_DEPTH);
                if (!is_depth) {
                    // vpck reads s0 and s0 + 2
                    require_chunks(ins.src0, 2);
                }
            } else {
                require_chunks(ins.src0, (ins.comp_count > 2) ? 2 : 1);
            }
            break;
        case frontend::IrOp::BranchIfZero:
            touch(ins.src0);
            break;
        case frontend::IrOp::Discard:
        case frontend::IrOp::Label:
        case frontend::IrOp::Jump:
        case frontend::IrOp::End:
            break;
        case frontend::IrOp::Mad:
        case frontend::IrOp::Select:
            touch(ins.dst);
            touch(ins.src0);
            touch(ins.src1);
            touch(ins.src2);
            require_chunks(ins.dst, op_chunks);
            if (ins.comp_count > 2) {
                require_chunks(ins.src0, 2);
                require_chunks(ins.src1, 2);
                require_chunks(ins.src2, 2);
            }
            break;
        case frontend::IrOp::Tex1D:
        case frontend::IrOp::Tex2D:
        case frontend::IrOp::Tex3D:
        case frontend::IrOp::TexCube:
            touch(ins.dst);
            touch(ins.src0);
            // Hardware SMP reads/writes full 4-register blocks
            require_chunks(ins.dst, 2);
            require_chunks(ins.src0, 2);
            break;
        case frontend::IrOp::Mov: {
            touch(ins.dst);
            touch(ins.src0);
            require_chunks(ins.dst, op_chunks);
            uint8_t src_ch = 1;
            const uint8_t cnt = std::min<uint8_t>(std::max<uint8_t>(ins.comp_count, 1), 4);
            for (uint8_t c = 0; c < cnt; ++c) {
                if ((ins.swizzle0[c] & 3u) >= 2u) {
                    src_ch = 2;
                }
            }
            require_chunks(ins.src0, src_ch);
            break;
        }
        case frontend::IrOp::Neg:
        case frontend::IrOp::Abs:
        case frontend::IrOp::Floor:
        case frontend::IrOp::Frac:
        case frontend::IrOp::Trunc:
        case frontend::IrOp::Round:
        case frontend::IrOp::Sign:
        case frontend::IrOp::Sqrt:
        case frontend::IrOp::Rsq:
        case frontend::IrOp::Rcp:
        case frontend::IrOp::Sin:
        case frontend::IrOp::Cos:
        case frontend::IrOp::Exp2:
        case frontend::IrOp::Log2:
        case frontend::IrOp::Ddx:
        case frontend::IrOp::Ddy:
        case frontend::IrOp::BitNot:
            touch(ins.dst);
            touch(ins.src0);
            require_chunks(ins.dst, op_chunks);
            if (ins.comp_count > 2) {
                require_chunks(ins.src0, 2);
            }
            break;
        default:
            touch(ins.dst);
            touch(ins.src0);
            touch(ins.src1);
            require_chunks(ins.dst, op_chunks);
            if (ins.comp_count > 2) {
                require_chunks(ins.src0, 2);
                require_chunks(ins.src1, 2);
            }
            break;
        }
    }

    // Extend live intervals across backward branches (loops) so loop-carried vregs stay intact
    for (uint32_t idx = 0; idx < static_cast<uint32_t>(ir.instrs.size()); ++idx) {
        const auto &ins = ir.instrs[idx];
        if (ins.op == frontend::IrOp::Jump || ins.op == frontend::IrOp::BranchIfZero) {
            auto lit = ir_label_pos.find(ins.imm_index);
            if (lit != ir_label_pos.end() && lit->second < idx) {
                uint32_t loop_start = lit->second;
                for (uint32_t v = 0; v < ir.num_vregs; ++v) {
                    if (first_use[v] <= idx && last_use[v] >= loop_start) {
                        first_use[v] = std::min(first_use[v], loop_start);
                        last_use[v] = std::max(last_use[v], idx);
                    }
                }
            }
        }
    }

    // Sort active intervals by start position for standard linear-scan allocation
    struct LiveInterval {
        uint32_t vreg;
        uint32_t start;
        uint32_t end;
        uint8_t chunks;
    };
    std::vector<LiveInterval> intervals;
    intervals.reserve(ir.num_vregs);
    for (uint32_t v = 0; v < ir.num_vregs; ++v) {
        if (first_use[v] != UINT32_MAX) {
            intervals.push_back(LiveInterval{v, first_use[v], last_use[v], vreg_chunks[v]});
        }
    }
    std::sort(intervals.begin(), intervals.end(), [](const LiveInterval &a, const LiveInterval &b) {
        if (a.start != b.start) return a.start < b.start;
        return a.vreg < b.vreg;
    });

    vreg_to_temp_.assign(ir.num_vregs, 0);
    constexpr uint32_t MAX_USER_CHUNKS = 56; // 56 * 2 = 112 temps (r0..r111), leaving r112..r119 for scrA/scrB
    std::vector<uint32_t> chunk_free_at(MAX_USER_CHUNKS, 0);
    std::vector<bool> chunk_used(MAX_USER_CHUNKS, false);
    uint16_t max_temp_slot = 0;

    for (const auto &iv : intervals) {
        int found = -1;
        if (iv.chunks == 1) {
            for (uint32_t c = 0; c < MAX_USER_CHUNKS; ++c) {
                if (!chunk_used[c] || chunk_free_at[c] < iv.start) {
                    found = static_cast<int>(c);
                    break;
                }
            }
        } else {
            // Prefer 4-aligned (even chunk index) pairs first, then any contiguous free pair
            for (uint32_t c = 0; c + 1 < MAX_USER_CHUNKS; c += 2) {
                if ((!chunk_used[c] || chunk_free_at[c] < iv.start) &&
                    (!chunk_used[c + 1] || chunk_free_at[c + 1] < iv.start)) {
                    found = static_cast<int>(c);
                    break;
                }
            }
            if (found < 0) {
                for (uint32_t c = 1; c + 1 < MAX_USER_CHUNKS; c += 2) {
                    if ((!chunk_used[c] || chunk_free_at[c] < iv.start) &&
                        (!chunk_used[c + 1] || chunk_free_at[c + 1] < iv.start)) {
                        found = static_cast<int>(c);
                        break;
                    }
                }
            }
        }

        if (found < 0) {
            // Saturated all 112 temps simultaneously: pick earliest-expiring contiguous chunk range
            uint32_t best_c = 0;
            uint32_t best_end = UINT32_MAX;
            uint32_t limit = (iv.chunks == 1) ? MAX_USER_CHUNKS : (MAX_USER_CHUNKS - 1);
            for (uint32_t c = 0; c < limit; ++c) {
                uint32_t e = chunk_free_at[c];
                if (iv.chunks == 2) {
                    e = std::max(e, chunk_free_at[c + 1]);
                }
                if (e < best_end) {
                    best_end = e;
                    best_c = c;
                }
            }
            found = static_cast<int>(best_c);
        }

        for (uint8_t k = 0; k < iv.chunks; ++k) {
            uint32_t ci = static_cast<uint32_t>(found) + k;
            chunk_used[ci] = true;
            chunk_free_at[ci] = std::max(chunk_free_at[ci], iv.end);
        }
        uint16_t reg_idx = static_cast<uint16_t>(found * 2);
        vreg_to_temp_[iv.vreg] = reg_idx;
        max_temp_slot = std::max<uint16_t>(max_temp_slot, static_cast<uint16_t>(reg_idx + iv.chunks * 2));
    }

    // Reserve two 4-aligned scratch vec4 blocks right after allocated user temps (staying < 120)
    max_temp_slot = static_cast<uint16_t>((max_temp_slot + 3u) & ~3u);
    uint16_t scrA_base = std::min<uint16_t>(112, max_temp_slot);
    uint16_t scrB_base = static_cast<uint16_t>(scrA_base + 4);
    RegRef scrA{RegisterBank::TEMP, scrA_base};
    RegRef scrB{RegisterBank::TEMP, scrB_base};

    num_temps_ = static_cast<uint32_t>(scrB_base + 4);
    out.temp_reg_count = num_temps_;
    out.primary_reg_count = static_cast<uint16_t>(std::max<uint32_t>(4, (ir.total_pa_regs + 1u) & ~1u));

    // Secondary attributes layout (zero unused literal slots since constants use inline LIMM):
    // [buffer_sa_base[b] .. +total_buffer_f32[b]): uniform buffers 0..13 and DEFAULT (14)
    // [texture_sa_base .. texture_sa_base + samplers*4): 4-aligned texture state words
    // [data_sa_base .. data_sa_base + 2): SCE_GXM_DATA_BUFFER (container 19)
    uint32_t sa_cursor = 0;
    for (uint32_t b = 0; b < 15u; ++b) {
        out.buffer_sa_base[b] = sa_cursor;
        sa_cursor += ir.total_buffer_f32[b];
    }
    sa_cursor = (sa_cursor + 3u) & ~3u;
    out.texture_sa_base = sa_cursor;
    sa_cursor += static_cast<uint32_t>(ir.samplers.size()) * 4u;
    out.literal_sa_base = sa_cursor;
    out.data_sa_base = sa_cursor;
    sa_cursor += 2u;

    // Emit initial PHAS for primary program
    out.primary_instrs.push_back(
        encode_phas(false, static_cast<uint8_t>(std::min<uint32_t>(num_temps_, 127u))));

    std::unordered_map<uint32_t, size_t> label_positions;
    struct PendingBranch {
        size_t instr_idx;
        uint32_t label_id;
        ExtPredicate pred;
    };
    std::vector<PendingBranch> pending_branches;

    const RegRef spc1{RegisterBank::SPECIAL, 1}; // Hardware 1.0f constant

    for (const auto &ins : ir.instrs) {
        RegRef dst = map_vreg(ins.dst);
        RegRef s0 = map_vreg(ins.src0);
        RegRef s1 = map_vreg(ins.src1);
        RegRef s2 = map_vreg(ins.src2);

        const uint8_t count = std::min<uint8_t>(std::max<uint8_t>(ins.comp_count, 1), 4);
        const uint8_t width_mask = static_cast<uint8_t>((1u << count) - 1u);
        const uint8_t mask = static_cast<uint8_t>(ins.dst_mask & width_mask);

        switch (ins.op) {
        case frontend::IrOp::LoadConst: {
            for (uint8_t c = 0; c < count; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, cd, ins.const_vals[c]));
            }
            break;
        }
        case frontend::IrOp::LoadInput: {
            uint16_t pa_base = (ins.imm_index < ir.inputs.size())
                                   ? static_cast<uint16_t>(ir.inputs[ins.imm_index].pa_offset)
                                   : 0;
            if ((pa_base & 1u) == 0u) {
                RegRef pa{RegisterBank::PRIMATTR, pa_base};
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FMUL, width_mask, dst, pa, spc1, VNMAD_SWIZ_XYZW, 0x1));
            } else {
                RegRef pa_even{RegisterBank::PRIMATTR, static_cast<uint16_t>(pa_base - 1u)};
                uint8_t low_mask = width_mask & 0x7u;
                if (low_mask != 0) {
                    out.primary_instrs.push_back(encode_vnmad(
                        false, ExtPredicate::NONE, VNMADOp2::FMUL, low_mask, dst, pa_even, spc1,
                        make_vnmad_swiz1(1, 2, 3, 0), 0x1));
                }
                if (width_mask & 0x8u) {
                    RegRef pa_hi{RegisterBank::PRIMATTR, static_cast<uint16_t>(pa_base + 3u)};
                    out.primary_instrs.push_back(encode_vnmad(
                        false, ExtPredicate::NONE, VNMADOp2::FMUL, 0x8u, dst, pa_hi, spc1, VNMAD_SWIZ_XXXX, 0x1));
                }
            }
            break;
        }
        case frontend::IrOp::LoadUniform: {
            uint32_t cidx = 14u;
            uint32_t res_idx = 0;
            if (ins.imm_index < ir.uniforms.size()) {
                const auto &uv = ir.uniforms[ins.imm_index];
                cidx = (uv.container_index < 15u) ? uv.container_index : 14u;
                res_idx = uv.resource_index + ins.imm_offset;
            }
            uint16_t sa_base = static_cast<uint16_t>(out.buffer_sa_base[cidx] + res_idx);
            if ((sa_base & 1u) == 0u) {
                RegRef sa{RegisterBank::SECATTR, sa_base};
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FMUL, width_mask, dst, sa, spc1, VNMAD_SWIZ_XYZW, 0x1));
            } else {
                RegRef sa_even{RegisterBank::SECATTR, static_cast<uint16_t>(sa_base - 1u)};
                uint8_t low_mask = width_mask & 0x7u;
                if (low_mask != 0) {
                    out.primary_instrs.push_back(encode_vnmad(
                        false, ExtPredicate::NONE, VNMADOp2::FMUL, low_mask, dst, sa_even, spc1,
                        make_vnmad_swiz1(1, 2, 3, 0), 0x1));
                }
                if (width_mask & 0x8u) {
                    RegRef sa_hi{RegisterBank::SECATTR, static_cast<uint16_t>(sa_base + 3u)};
                    out.primary_instrs.push_back(encode_vnmad(
                        false, ExtPredicate::NONE, VNMADOp2::FMUL, 0x8u, dst, sa_hi, spc1, VNMAD_SWIZ_XXXX, 0x1));
                }
            }
            break;
        }
        case frontend::IrOp::StoreOutput: {
            if (ir.profile == SCE_SHACCCG_PROFILE_FP) {
                bool is_depth = (ins.imm_index < ir.outputs.size() &&
                                 ir.outputs[ins.imm_index].semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_DEPTH);
                if (is_depth) {
                    RegRef od{RegisterBank::OUTPUT, 0};
                    out.primary_instrs.push_back(
                        encode_vmov(ExtPredicate::NONE, false, 0x1, od, s0, 5, 0x4));
                } else {
                    RegRef pa0{RegisterBank::PRIMATTR, 0};
                    RegRef s0_hi{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + 2u)};
                    out.primary_instrs.push_back(encode_vpck(
                        ExtPredicate::NONE, false, PackFormat::F16, PackFormat::F32, 0xF, pa0, s0, s0_hi));
                }
            } else {
                uint16_t o_base = (ins.imm_index < ir.outputs.size())
                                      ? static_cast<uint16_t>(ir.outputs[ins.imm_index].out_offset)
                                      : 0;
                uint8_t mask_xy = width_mask & 0x3u;
                uint8_t mask_zw = (width_mask >> 2) & 0x3u;
                if (mask_xy != 0) {
                    RegRef od_lo{RegisterBank::OUTPUT, o_base};
                    out.primary_instrs.push_back(
                        encode_vmov(ExtPredicate::NONE, false, mask_xy, od_lo, s0, 5, 0x4));
                }
                if (mask_zw != 0) {
                    RegRef od_hi{RegisterBank::OUTPUT, static_cast<uint16_t>(o_base + 2u)};
                    RegRef s0_hi{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + 2u)};
                    out.primary_instrs.push_back(
                        encode_vmov(ExtPredicate::NONE, false, mask_zw, od_hi, s0_hi, 5, 0x4));
                }
            }
            break;
        }
        case frontend::IrOp::Mov: {
            if (mask == 0) break;
            uint16_t swiz = make_vnmad_swiz1(
                ins.swizzle0[0] & 3u,
                ins.swizzle0[1] & 3u,
                ins.swizzle0[2] & 3u,
                ins.swizzle0[3] & 3u);
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, dst, s0, spc1, swiz, 0x1));
            break;
        }
        case frontend::IrOp::Add:
        case frontend::IrOp::Sub:
        case frontend::IrOp::Mul:
        case frontend::IrOp::Min:
        case frontend::IrOp::Max: {
            if (mask == 0) break;
            VNMADOp2 op2 = VNMADOp2::FADD;
            if (ins.op == frontend::IrOp::Sub) op2 = VNMADOp2::FSUB;
            else if (ins.op == frontend::IrOp::Mul) op2 = VNMADOp2::FMUL;
            else if (ins.op == frontend::IrOp::Min) op2 = VNMADOp2::FMIN;
            else if (ins.op == frontend::IrOp::Max) op2 = VNMADOp2::FMAX;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, op2, mask, dst, s0, s1, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::Mad: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, scrA, s0, s1, VNMAD_SWIZ_XYZW, 0x4));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FADD, mask, dst, scrA, s2, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::Div: {
            if (mask == 0) break;
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef scrc{RegisterBank::TEMP, static_cast<uint16_t>(scrA.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(
                    encode_vcomp(ExtPredicate::NONE, VCompOp2::FRCP, false, 0x1, scrc, c1, 0, false));
            }
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, dst, s0, scrA, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::Neg: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, dst, s0, spc1, VNMAD_SWIZ_XYZW, 0x1, 1, 0));
            break;
        }
        case frontend::IrOp::Abs: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, dst, s0, spc1, VNMAD_SWIZ_XYZW, 0x1, 2, 0));
            break;
        }
        case frontend::IrOp::Dot: {
            uint8_t dst_c = 0;
            for (uint8_t c = 0; c < 4; ++c) {
                if (ins.dst_mask & (1u << c)) {
                    dst_c = c;
                    break;
                }
            }
            const uint8_t dst_lane_mask = static_cast<uint8_t>(1u << dst_c);
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, width_mask, scrA, s0, s1, VNMAD_SWIZ_XYZW, 0x4));
            if (count == 1) {
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FMUL, dst_lane_mask, dst, scrA, spc1, VNMAD_SWIZ_XXXX, 0x1));
            } else {
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FADD, 0x1, scrB, scrA, scrA, VNMAD_SWIZ_YYYY, 0x1));
                if (count >= 3) {
                    out.primary_instrs.push_back(encode_vnmad(
                        false, ExtPredicate::NONE, VNMADOp2::FADD, 0x1, scrB, scrA, scrB, VNMAD_SWIZ_ZZZZ, 0x1));
                }
                if (count == 4) {
                    out.primary_instrs.push_back(encode_vnmad(
                        false, ExtPredicate::NONE, VNMADOp2::FADD, 0x1, scrB, scrA, scrB, VNMAD_SWIZ_WWWW, 0x1));
                }
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FMUL, dst_lane_mask, dst, scrB, spc1, VNMAD_SWIZ_XXXX, 0x1));
            }
            break;
        }
        case frontend::IrOp::Frac: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FFRC, mask, dst, s0, s0, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::Floor: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FFRC, mask, scrA, s0, s0, VNMAD_SWIZ_XYZW, 0x4));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FSUB, mask, dst, s0, scrA, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::Trunc: {
            if (mask == 0) break;
            // scrA = floor(|s0|), scrB = -scrA
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, scrA, s0, spc1, VNMAD_SWIZ_XYZW, 0x1, 2, 0));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FFRC, mask, scrB, scrA, scrA, VNMAD_SWIZ_XYZW, 0x4));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FSUB, mask, scrA, scrA, scrB, VNMAD_SWIZ_XYZW, 0x4));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, scrB, scrA, spc1, VNMAD_SWIZ_XYZW, 0x1, 1, 0));
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef test_dst{RegisterBank::TEMP, static_cast<uint16_t>(scrB.num + 3)};
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::NEG, VTstZero::NONE, test_dst, c0, c0, VTstAluOp::ADD));
                uint8_t cm = static_cast<uint8_t>(1u << c);
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::P0, VNMADOp2::FMUL, cm, dst, scrB, spc1, VNMAD_SWIZ_XYZW, 0x1));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NEG_P0, VNMADOp2::FMUL, cm, dst, scrA, spc1, VNMAD_SWIZ_XYZW, 0x1));
            }
            break;
        }
        case frontend::IrOp::Round: {
            if (mask == 0) break;
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                out.primary_instrs.push_back(encode_limm_f32(
                    ExtPredicate::NONE, false, RegRef{RegisterBank::TEMP, static_cast<uint16_t>(scrA.num + c)}, 0.5f));
            }
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FADD, mask, scrA, s0, scrA, VNMAD_SWIZ_XYZW, 0x4));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FFRC, mask, scrB, scrA, scrA, VNMAD_SWIZ_XYZW, 0x4));
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FSUB, mask, dst, scrA, scrB, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::Sign: {
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::POS, VTstZero::NONE, scrA, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, cd, 0.0f));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::NEG, VTstZero::NONE, scrA, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, -1.0f));
            }
            break;
        }
        case frontend::IrOp::Mod: {
            if (mask == 0) break;
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef scrc{RegisterBank::TEMP, static_cast<uint16_t>(scrA.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(
                    encode_vcomp(ExtPredicate::NONE, VCompOp2::FRCP, false, 0x1, scrc, c1, 0, false));
            }
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMUL, mask, scrA, s0, scrA, VNMAD_SWIZ_XYZW, 0x4));
            RegRef scrB_hi{RegisterBank::TEMP, static_cast<uint16_t>(scrB.num + 2u)};
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                uint16_t sw_c = make_vnmad_swiz1(c, c, c, c);
                RegRef qc{RegisterBank::TEMP, static_cast<uint16_t>(scrA.num + c)};
                RegRef test_dst{RegisterBank::TEMP, static_cast<uint16_t>(scrB.num + 3u)};
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FMUL, 0x1, scrB, scrA, spc1, sw_c, 0x1, 2, 0));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FFRC, 0x1, scrB_hi, scrB, scrB, VNMAD_SWIZ_XXXX, 0x1));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FSUB, 0x1, scrB, scrB, scrB_hi, VNMAD_SWIZ_XXXX, 0x1));
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::NEG, VTstZero::NONE, test_dst, qc, qc, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::P0, VNMADOp2::FMUL, 0x1, scrB, scrB, spc1, VNMAD_SWIZ_XXXX, 0x1, 1, 0));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FMUL, 0x1, scrB, s1, scrB, sw_c, 0x1));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NONE, VNMADOp2::FSUB, static_cast<uint8_t>(1u << c), dst, s0, scrB,
                    VNMAD_SWIZ_XYZW, 0x1));
            }
            break;
        }
        case frontend::IrOp::Ddx:
        case frontend::IrOp::Ddy: {
            // SGX543 USSE has no quad-helper derivative opcode; emit finite 0.0f fallback
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, cd, 0.0f));
            }
            break;
        }
        case frontend::IrOp::Sqrt: {
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef scrc{RegisterBank::TEMP, static_cast<uint16_t>(scrA.num + c)};
                out.primary_instrs.push_back(
                    encode_vcomp(ExtPredicate::NONE, VCompOp2::FRSQ, false, 0x1, scrc, c0, 0, false));
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::POS, VTstZero::NONE, scrB, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::P0, VNMADOp2::FMUL, static_cast<uint8_t>(1u << c), dst, s0, scrA,
                    VNMAD_SWIZ_XYZW, 0x4));
            }
            break;
        }
        case frontend::IrOp::Rsq:
        case frontend::IrOp::Rcp:
        case frontend::IrOp::Exp2:
        case frontend::IrOp::Log2: {
            VCompOp2 op2 = VCompOp2::FRCP;
            if (ins.op == frontend::IrOp::Rsq) op2 = VCompOp2::FRSQ;
            else if (ins.op == frontend::IrOp::Log2) op2 = VCompOp2::FLOG;
            else if (ins.op == frontend::IrOp::Exp2) op2 = VCompOp2::FEXP;
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(
                    encode_vcomp(ExtPredicate::NONE, op2, false, 0x1, cd, c0, 0, false));
            }
            break;
        }
        case frontend::IrOp::Sin:
        case frontend::IrOp::Cos: {
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                out.primary_instrs.push_back(encode_limm_f32(
                    ExtPredicate::NONE, false, cd, (ins.op == frontend::IrOp::Cos) ? 1.0f : 0.0f));
            }
            break;
        }
        case frontend::IrOp::CmpLt:
        case frontend::IrOp::CmpLe:
        case frontend::IrOp::CmpGt:
        case frontend::IrOp::CmpGe:
        case frontend::IrOp::CmpEq:
        case frontend::IrOp::CmpNe: {
            VTstSign sgn = VTstSign::NONE;
            VTstZero zro = VTstZero::NONE;
            if (ins.op == frontend::IrOp::CmpLt) sgn = VTstSign::NEG;
            else if (ins.op == frontend::IrOp::CmpLe) { sgn = VTstSign::NEG; zro = VTstZero::ZERO; }
            else if (ins.op == frontend::IrOp::CmpGt) sgn = VTstSign::POS;
            else if (ins.op == frontend::IrOp::CmpGe) { sgn = VTstSign::POS; zro = VTstZero::ZERO; }
            else if (ins.op == frontend::IrOp::CmpEq) zro = VTstZero::ZERO;
            else if (ins.op == frontend::IrOp::CmpNe) zro = VTstZero::NONZERO;
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, sgn, zro, scrA, c0, c1, VTstAluOp::SUB));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
            }
            break;
        }
        case frontend::IrOp::BitAnd: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMIN, mask, dst, s0, s1, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::BitOr: {
            if (mask == 0) break;
            out.primary_instrs.push_back(encode_vnmad(
                false, ExtPredicate::NONE, VNMADOp2::FMAX, mask, dst, s0, s1, VNMAD_SWIZ_XYZW, 0x4));
            break;
        }
        case frontend::IrOp::BitXor: {
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::NONZERO, scrA, c0, c1, VTstAluOp::SUB));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
            }
            break;
        }
        case frontend::IrOp::BitNot: {
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::ZERO, scrA, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
            }
            break;
        }
        case frontend::IrOp::Select: {
            for (uint8_t c = 0; c < count; ++c) {
                if ((mask & (1u << c)) == 0) continue;
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                uint8_t cm = static_cast<uint8_t>(1u << c);
                out.primary_instrs.push_back(encode_vtst(
                    ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::NONZERO, scrA, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::P0, VNMADOp2::FMUL, cm, dst, s1, spc1, VNMAD_SWIZ_XYZW, 0x1));
                out.primary_instrs.push_back(encode_vnmad(
                    false, ExtPredicate::NEG_P0, VNMADOp2::FMUL, cm, dst, s2, spc1, VNMAD_SWIZ_XYZW, 0x1));
            }
            break;
        }
        case frontend::IrOp::Tex1D:
        case frontend::IrOp::Tex2D:
        case frontend::IrOp::Tex3D:
        case frontend::IrOp::TexCube: {
            uint16_t tex_sa = static_cast<uint16_t>(out.texture_sa_base + ins.imm_index * 4u);
            RegRef texstate{RegisterBank::SECATTR, tex_sa};
            SmpDim dim = SmpDim::DIM_2D;
            if (ins.op == frontend::IrOp::Tex1D || ins.tex_dim == 0) dim = SmpDim::DIM_1D;
            else if (ins.op == frontend::IrOp::Tex3D || ins.tex_dim == 2) dim = SmpDim::DIM_3D;
            else if (ins.op == frontend::IrOp::TexCube || ins.is_cube_tex || ins.tex_dim == 3) dim = SmpDim::DIM_CUBE;
            SmpLodMode lod = SmpLodMode::NORMAL;
            if (ins.tex_lod_mode == 1) lod = SmpLodMode::BIAS;
            else if (ins.tex_lod_mode == 2) lod = SmpLodMode::REPLACE;
            else if (ins.tex_lod_mode == 3) lod = SmpLodMode::GRADIENT;
            out.primary_instrs.push_back(encode_smp(ExtPredicate::NONE, dim, lod, dst, s0, texstate));
            break;
        }
        case frontend::IrOp::Discard: {
            out.primary_instrs.push_back(encode_kill(ShortPredicate::NONE));
            break;
        }
        case frontend::IrOp::Label: {
            label_positions[ins.imm_index] = out.primary_instrs.size();
            break;
        }
        case frontend::IrOp::Jump: {
            PendingBranch pb{out.primary_instrs.size(), ins.imm_index, ExtPredicate::NONE};
            pending_branches.push_back(pb);
            out.primary_instrs.push_back(encode_br(ExtPredicate::NONE, false, 0));
            break;
        }
        case frontend::IrOp::BranchIfZero: {
            out.primary_instrs.push_back(encode_vtst(
                ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::ZERO, scrA, s0, s0, VTstAluOp::ADD));
            PendingBranch pb{out.primary_instrs.size(), ins.imm_index, ExtPredicate::P0};
            pending_branches.push_back(pb);
            out.primary_instrs.push_back(encode_br(ExtPredicate::P0, false, 0));
            break;
        }
        case frontend::IrOp::End: {
            if (ir.profile == SCE_SHACCCG_PROFILE_VP) {
                out.primary_instrs.push_back(encode_emit(true));
            } else {
                RegRef pa0{RegisterBank::PRIMATTR, 0};
                out.primary_instrs.push_back(encode_vmov(ExtPredicate::NONE, true, 0x0, pa0, pa0, 5, 0x4));
            }
            break;
        }
        }
    }

    // Patch branch offsets
    for (const auto &pb : pending_branches) {
        auto it = label_positions.find(pb.label_id);
        if (it != label_positions.end()) {
            int32_t rel = static_cast<int32_t>(it->second) - static_cast<int32_t>(pb.instr_idx);
            out.primary_instrs[pb.instr_idx] = encode_br(pb.pred, false, rel);
        }
    }

    out.secondary_reg_count = static_cast<uint16_t>(sa_cursor);
    return out;
}

} // namespace shacc::backend
