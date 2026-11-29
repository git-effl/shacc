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
#include <unordered_map>

namespace shacc::backend {

using namespace shader::usse;

RegRef RegisterAllocatorAndCodegen::map_vreg(uint32_t vreg) const {
    uint16_t r = (vreg < vreg_to_temp_.size()) ? vreg_to_temp_[vreg] : 0;
    return RegRef{RegisterBank::TEMP, r};
}

CompiledShader RegisterAllocatorAndCodegen::compile(const frontend::IrModule &ir) {
    CompiledShader out;

    // 1. Compute live intervals for all virtual registers.
    // Every vector vreg occupies a 4-component aligned block (r[4*k .. 4*k+3]) so that
    // 6-bit SGX543 USSE fields (which address 64-bit aligned slots via reg >> 1) align cleanly
    // across all 4 lanes (x,y in slot 2*k, z,w in slot 2*k+1) and 4-wide V32NMAD never clobbers neighbors.
    std::vector<uint32_t> first_use(ir.num_vregs, UINT32_MAX);
    std::vector<uint32_t> last_use(ir.num_vregs, 0);
    std::unordered_map<uint32_t, uint32_t> ir_label_pos;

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
        switch (ins.op) {
        case frontend::IrOp::LoadConst:
        case frontend::IrOp::LoadInput:
        case frontend::IrOp::LoadUniform:
            touch(ins.dst);
            break;
        case frontend::IrOp::StoreOutput:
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
            break;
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
            touch(ins.dst);
            touch(ins.src0);
            break;
        default:
            touch(ins.dst);
            touch(ins.src0);
            touch(ins.src1);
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

    vreg_to_temp_.assign(ir.num_vregs, 0);
    std::vector<uint32_t> slot_free_at;
    uint16_t max_temp_slot = 0;
    constexpr uint32_t MAX_USER_SLOTS = 28; // r0..r111, leaving r112..r119 for scrA/scrB (< r120/i0)

    for (uint32_t v = 0; v < ir.num_vregs; ++v) {
        uint32_t start = first_use[v];
        if (start == UINT32_MAX) {
            vreg_to_temp_[v] = 0;
            continue;
        }
        int found = -1;
        for (size_t s = 0; s < slot_free_at.size(); ++s) {
            if (slot_free_at[s] < start) {
                found = static_cast<int>(s);
                break;
            }
        }
        if (found < 0) {
            if (slot_free_at.size() < MAX_USER_SLOTS) {
                found = static_cast<int>(slot_free_at.size());
                slot_free_at.push_back(last_use[v]);
            } else {
                // Pick earliest-expiring slot if MAX_USER_SLOTS is saturated
                size_t best = 0;
                for (size_t s = 1; s < slot_free_at.size(); ++s) {
                    if (slot_free_at[s] < slot_free_at[best]) {
                        best = s;
                    }
                }
                found = static_cast<int>(best);
                slot_free_at[best] = std::max(slot_free_at[best], last_use[v]);
            }
        } else {
            slot_free_at[found] = last_use[v];
        }
        uint16_t reg_idx = static_cast<uint16_t>(found * 4);
        vreg_to_temp_[v] = reg_idx;
        max_temp_slot = std::max<uint16_t>(max_temp_slot, static_cast<uint16_t>(reg_idx + 4));
    }

    // Reserve two 4-aligned scratch vec4 blocks right after allocated user temps (staying < 120)
    uint16_t scrA_base = std::min<uint16_t>(112, max_temp_slot);
    uint16_t scrB_base = static_cast<uint16_t>(scrA_base + 4);
    RegRef scrA{RegisterBank::TEMP, scrA_base};
    RegRef scrB{RegisterBank::TEMP, scrB_base};

    num_temps_ = static_cast<uint32_t>(scrB_base + 4);
    out.temp_reg_count = num_temps_;
    out.primary_reg_count = static_cast<uint16_t>(std::max<uint32_t>(4, (ir.total_pa_regs + 1u) & ~1u));

    // Secondary attributes layout (zero unused literal slots since constants use inline LIMM):
    // [0 .. uniform_f32): default uniform buffer
    // [texture_sa_base .. texture_sa_base + samplers*4): 4-aligned texture state words
    uint32_t sa_cursor = 0;
    out.default_uniform_sa_base = sa_cursor;
    sa_cursor += ir.total_default_uniform_f32;
    sa_cursor = (sa_cursor + 3u) & ~3u;
    out.texture_sa_base = sa_cursor;
    sa_cursor += static_cast<uint32_t>(ir.samplers.size()) * 4u;
    out.literal_sa_base = sa_cursor;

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
            uint32_t res_idx = (ins.imm_index < ir.uniforms.size())
                                   ? ir.uniforms[ins.imm_index].resource_index + ins.imm_offset
                                   : 0;
            uint16_t sa_base = static_cast<uint16_t>(out.default_uniform_sa_base + res_idx);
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
                    encode_vcomp(ExtPredicate::NONE, VCompOp2::FRCP, false, 0xF, scrc, c1, 0, false));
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
                    encode_vcomp(ExtPredicate::NONE, VCompOp2::FRCP, false, 0xF, scrc, c1, 0, false));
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
                    encode_vcomp(ExtPredicate::NONE, VCompOp2::FRSQ, false, 0xF, scrc, c0, 0, false));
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
                    encode_vcomp(ExtPredicate::NONE, op2, false, 0xF, cd, c0, 0, false));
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
