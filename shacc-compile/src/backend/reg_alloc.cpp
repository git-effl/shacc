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

    // 1. Compute physical register layout:
    // Each vector vreg occupies a 4-component aligned block in r0..r127 (up to 32 vec4s = r0..r124).
    // For shaders with >30 vregs, perform simple linear-scan interval reuse across r0..r124.
    std::vector<uint32_t> first_use(ir.num_vregs, UINT32_MAX);
    std::vector<uint32_t> last_use(ir.num_vregs, 0);
    for (uint32_t idx = 0; idx < static_cast<uint32_t>(ir.instrs.size()); ++idx) {
        const auto &ins = ir.instrs[idx];
        auto touch = [&](uint32_t v) {
            if (v < ir.num_vregs) {
                first_use[v] = std::min(first_use[v], idx);
                last_use[v] = std::max(last_use[v], idx);
            }
        };
        touch(ins.dst);
        touch(ins.src0);
        touch(ins.src1);
        touch(ins.src2);
    }

    // Also keep backward branch targets alive
    for (uint32_t idx = 0; idx < static_cast<uint32_t>(ir.instrs.size()); ++idx) {
        if (ir.instrs[idx].op == frontend::IrOp::Jump || ir.instrs[idx].op == frontend::IrOp::BranchIfZero) {
            for (uint32_t v = 0; v < ir.num_vregs; ++v) {
                if (first_use[v] <= idx && last_use[v] >= idx) {
                    last_use[v] = std::max(last_use[v], idx + 1);
                }
            }
        }
    }

    vreg_to_temp_.assign(ir.num_vregs, 0);
    std::vector<uint32_t> slot_free_at;
    uint16_t max_temp_slot = 0;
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
            found = static_cast<int>(slot_free_at.size());
            slot_free_at.push_back(last_use[v]);
        } else {
            slot_free_at[found] = last_use[v];
        }
        uint16_t reg_idx = static_cast<uint16_t>((found % 31) * 4);
        vreg_to_temp_[v] = reg_idx;
        max_temp_slot = std::max<uint16_t>(max_temp_slot, static_cast<uint16_t>(reg_idx + 4));
    }

    // Reserve scratch r124..r127 (4 scalars)
    uint16_t scratch_base = std::min<uint16_t>(124, max_temp_slot);
    num_temps_ = std::max<uint16_t>(4, static_cast<uint16_t>(scratch_base + 4));
    out.temp_reg_count = num_temps_;
    out.primary_reg_count = static_cast<uint16_t>(std::max<uint32_t>(4, ir.total_pa_regs));

    // Secondary attributes layout:
    // [0 .. uniform_f32): default uniform buffer
    // [texture_sa_base .. texture_sa_base + samplers*4): texture state words
    // [literal_sa_base .. ): inline literal constants
    uint32_t sa_cursor = 0;
    out.default_uniform_sa_base = sa_cursor;
    sa_cursor += ir.total_default_uniform_f32;
    out.texture_sa_base = sa_cursor;
    sa_cursor += static_cast<uint32_t>(ir.samplers.size()) * 4u;
    out.literal_sa_base = sa_cursor;

    // Emit initial PHAS for fragment/vertex primary program
    out.primary_instrs.push_back(encode_phas(false, static_cast<uint8_t>(std::min<uint32_t>(num_temps_, 128))));

    // Track label positions for branch patching
    std::unordered_map<uint32_t, size_t> label_positions;
    struct PendingBranch {
        size_t instr_idx;
        uint32_t label_id;
        ExtPredicate pred;
    };
    std::vector<PendingBranch> pending_branches;

    for (const auto &ins : ir.instrs) {
        bool is_f16 = (ins.prec == frontend::Precision::Float16);
        RegRef dst = map_vreg(ins.dst);
        RegRef s0 = map_vreg(ins.src0);
        RegRef s1 = map_vreg(ins.src1);
        RegRef s2 = map_vreg(ins.src2);

        switch (ins.op) {
        case frontend::IrOp::LoadConst: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, cd, ins.const_vals[c]));
                LiteralEntry le;
                le.sa_offset = sa_cursor++;
                le.value = ins.const_vals[c];
                out.literals.push_back(le);
            }
            break;
        }
        case frontend::IrOp::LoadInput: {
            uint16_t pa_base = (ins.imm_index < ir.inputs.size())
                                   ? static_cast<uint16_t>(ir.inputs[ins.imm_index].pa_offset)
                                   : 0;
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef pa{RegisterBank::PRIMATTR, static_cast<uint16_t>(pa_base + c)};
                out.primary_instrs.push_back(encode_vmov(ExtPredicate::NONE, false, 0xF, cd, pa));
            }
            break;
        }
        case frontend::IrOp::LoadUniform: {
            uint32_t res_idx = (ins.imm_index < ir.uniforms.size())
                                   ? ir.uniforms[ins.imm_index].resource_index + ins.imm_offset
                                   : 0;
            uint16_t sa_base = static_cast<uint16_t>(out.default_uniform_sa_base + res_idx);
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef sa{RegisterBank::SECATTR, static_cast<uint16_t>(sa_base + c)};
                out.primary_instrs.push_back(encode_vmov(ExtPredicate::NONE, false, 0xF, cd, sa));
            }
            break;
        }
        case frontend::IrOp::StoreOutput: {
            uint16_t o_base = (ins.imm_index < ir.outputs.size())
                                  ? static_cast<uint16_t>(ir.outputs[ins.imm_index].out_offset)
                                  : 0;
            if (ir.profile == SCE_SHACCCG_PROFILE_FP && ins.comp_count > 1) {
                // Pack RGBA F32 -> F16 into o0 / pa0 and emit
                RegRef pa_out{RegisterBank::OUTPUT, o_base};
                out.primary_instrs.push_back(encode_vpck(
                    ExtPredicate::NONE, false, PackFormat::F16, PackFormat::F32, ins.dst_mask, pa_out, s0, s0));
            } else {
                for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                    RegRef od{RegisterBank::OUTPUT, static_cast<uint16_t>(o_base + c)};
                    RegRef rs{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                    out.primary_instrs.push_back(encode_vmov(ExtPredicate::NONE, false, 0xF, od, rs));
                }
            }
            break;
        }
        case frontend::IrOp::Mov: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                if ((ins.dst_mask & (1u << c)) == 0) {
                    continue;
                }
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef cs{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + ins.swizzle0[c])};
                out.primary_instrs.push_back(encode_vmov(ExtPredicate::NONE, false, 0xF, cd, cs));
            }
            break;
        }
        case frontend::IrOp::Add:
        case frontend::IrOp::Sub:
        case frontend::IrOp::Mul:
        case frontend::IrOp::Min:
        case frontend::IrOp::Max: {
            VNMADOp2 op2 = VNMADOp2::ADD;
            if (ins.op == frontend::IrOp::Sub) op2 = VNMADOp2::SUB;
            else if (ins.op == frontend::IrOp::Mul) op2 = VNMADOp2::MUL;
            else if (ins.op == frontend::IrOp::Min) op2 = VNMADOp2::MIN;
            else if (ins.op == frontend::IrOp::Max) op2 = VNMADOp2::MAX;
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                if ((ins.dst_mask & (1u << c)) == 0) {
                    continue;
                }
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c2{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, op2, 0xF, cd, c1, c2));
            }
            break;
        }
        case frontend::IrOp::Mad: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                if ((ins.dst_mask & (1u << c)) == 0) {
                    continue;
                }
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                RegRef c2{RegisterBank::TEMP, static_cast<uint16_t>(s2.num + c)};
                out.primary_instrs.push_back(encode_vmad2(ShortPredicate::NONE, is_f16, 0xF, cd, c0, c1, c2));
            }
            break;
        }
        case frontend::IrOp::Div: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef scr{RegisterBank::TEMP, scratch_base};
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(encode_vcomp(ExtPredicate::NONE, VCompOp2::RCP, VCompOpExt::NONE, false, 0xF, scr, c1, is_f16));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MUL, 0xF, cd, c0, scr));
            }
            break;
        }
        case frontend::IrOp::Neg: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MUL, 0xF, cd, c0, c0, 0xE4, 0xE4 & 0xF, 1, 0));
            }
            break;
        }
        case frontend::IrOp::Abs: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MAX, 0xF, cd, c0, c0, 0xE4, 0xE4 & 0xF, 2, 2));
            }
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
            RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + dst_c)};
            RegRef i0{RegisterBank::INTERNAL, 0};
            uint8_t count = std::min<uint8_t>(std::max<uint8_t>(ins.comp_count, 1), 4);
            for (uint8_t c = 0; c < count; ++c) {
                RegRef cs{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(
                    encode_vmov(ExtPredicate::NONE, false, static_cast<uint8_t>(1u << c), i0, cs));
            }
            out.primary_instrs.push_back(encode_vdp(
                ExtPredicate::NONE, false, count == 4, 0xF, cd, 0, s1, static_cast<uint8_t>(count - 1)));
            break;
        }
        case frontend::IrOp::Frac: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::FRC, 0xF, cd, c0, c0));
            }
            break;
        }
        case frontend::IrOp::Floor: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef scr{RegisterBank::TEMP, scratch_base};
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::FRC, 0xF, scr, c0, c0));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::SUB, 0xF, cd, c0, scr));
            }
            break;
        }
        case frontend::IrOp::Trunc: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef scr0{RegisterBank::TEMP, scratch_base};
                RegRef scr1{RegisterBank::TEMP, static_cast<uint16_t>(scratch_base + 1)};
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                // scr0 = floor(|c0|)
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MAX, 0xF, scr0, c0, c0, 0xE4, 0xE4 & 0xF, 2, 0));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::FRC, 0xF, scr1, scr0, scr0));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::SUB, 0xF, scr0, scr0, scr1));
                // p0 = (c0 < 0)
                out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NEG, VTstZero::NONE, scr1, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_vmov(ExtPredicate::NEG_P0, false, 0xF, cd, scr0));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, scr1, -1.0f));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::P0, VNMADOp2::MUL, 0xF, cd, scr0, scr1));
            }
            break;
        }
        case frontend::IrOp::Round: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef scr0{RegisterBank::TEMP, scratch_base};
                RegRef scr1{RegisterBank::TEMP, static_cast<uint16_t>(scratch_base + 1)};
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, scr0, 0.5f));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::ADD, 0xF, scr0, c0, scr0));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::FRC, 0xF, scr1, scr0, scr0));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::SUB, 0xF, cd, scr0, scr1));
            }
            break;
        }
        case frontend::IrOp::Sign: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef scr0{RegisterBank::TEMP, scratch_base};
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::POS, VTstZero::NONE, scr0, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, cd, 0.0f));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NEG, VTstZero::NONE, scr0, c0, c0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, -1.0f));
            }
            break;
        }
        case frontend::IrOp::Mod: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef scr0{RegisterBank::TEMP, scratch_base};
                RegRef scr1{RegisterBank::TEMP, static_cast<uint16_t>(scratch_base + 1)};
                RegRef scr2{RegisterBank::TEMP, static_cast<uint16_t>(scratch_base + 2)};
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                // q = c0 / c1
                out.primary_instrs.push_back(encode_vcomp(ExtPredicate::NONE, VCompOp2::RCP, VCompOpExt::NONE, false, 0xF, scr0, c1, is_f16));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MUL, 0xF, scr0, c0, scr0));
                // scr1 = floor(|q|)
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MAX, 0xF, scr1, scr0, scr0, 0xE4, 0xE4 & 0xF, 2, 0));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::FRC, 0xF, scr2, scr1, scr1));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::SUB, 0xF, scr1, scr1, scr2));
                // scr1 = trunc(q)
                out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NEG, VTstZero::NONE, scr2, scr0, scr0, VTstAluOp::ADD));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, scr2, -1.0f));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::P0, VNMADOp2::MUL, 0xF, scr1, scr1, scr2));
                // cd = c0 - scr1 * c1
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::MUL, 0xF, scr1, scr1, c1));
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::SUB, 0xF, cd, c0, scr1));
            }
            break;
        }
        case frontend::IrOp::Ddx:
        case frontend::IrOp::Ddy: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vnmad(is_f16, ExtPredicate::NONE, VNMADOp2::DSX, 0xF, cd, c0, c0));
            }
            break;
        }
        case frontend::IrOp::Sqrt:
        case frontend::IrOp::Rsq:
        case frontend::IrOp::Rcp:
        case frontend::IrOp::Sin:
        case frontend::IrOp::Cos:
        case frontend::IrOp::Exp2:
        case frontend::IrOp::Log2: {
            VCompOp2 op2 = VCompOp2::RCP;
            VCompOpExt op_ext = VCompOpExt::NONE;
            if (ins.op == frontend::IrOp::Rsq) op2 = VCompOp2::RSQ;
            else if (ins.op == frontend::IrOp::Log2) op2 = VCompOp2::LOG;
            else if (ins.op == frontend::IrOp::Exp2) op2 = VCompOp2::EXP;
            else if (ins.op == frontend::IrOp::Sqrt) op_ext = VCompOpExt::SQRT;
            else if (ins.op == frontend::IrOp::Sin) op_ext = VCompOpExt::SIN;
            else if (ins.op == frontend::IrOp::Cos) op_ext = VCompOpExt::COS;
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                out.primary_instrs.push_back(encode_vcomp(ExtPredicate::NONE, op2, op_ext, false, 0xF, cd, c0, is_f16));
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
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, sgn, zro, cd, c0, c1, VTstAluOp::SUB));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
            }
            break;
        }
        case frontend::IrOp::BitAnd:
        case frontend::IrOp::BitOr:
        case frontend::IrOp::BitXor:
        case frontend::IrOp::BitNot:
        case frontend::IrOp::Select: {
            for (uint8_t c = 0; c < ins.comp_count && c < 4; ++c) {
                RegRef cd{RegisterBank::TEMP, static_cast<uint16_t>(dst.num + c)};
                RegRef c0{RegisterBank::TEMP, static_cast<uint16_t>(s0.num + c)};
                RegRef c1{RegisterBank::TEMP, static_cast<uint16_t>(s1.num + c)};
                RegRef c2{RegisterBank::TEMP, static_cast<uint16_t>(s2.num + c)};
                if (ins.op == frontend::IrOp::Select) {
                    RegRef scr{RegisterBank::TEMP, scratch_base};
                    out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::NONZERO, scr, c0, c0, VTstAluOp::ADD));
                    out.primary_instrs.push_back(encode_vmov(ExtPredicate::P0, false, 0xF, cd, c1));
                    out.primary_instrs.push_back(encode_vmov(ExtPredicate::NEG_P0, false, 0xF, cd, c2));
                } else if (ins.op == frontend::IrOp::BitNot) {
                    RegRef scr{RegisterBank::TEMP, scratch_base};
                    out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::ZERO, scr, c0, c0, VTstAluOp::ADD));
                    out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                    out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
                } else if (ins.op == frontend::IrOp::BitOr) {
                    out.primary_instrs.push_back(encode_vnmad(false, ExtPredicate::NONE, VNMADOp2::MAX, 0xF, cd, c0, c1));
                } else if (ins.op == frontend::IrOp::BitXor) {
                    RegRef scr{RegisterBank::TEMP, scratch_base};
                    out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::NONZERO, scr, c0, c1, VTstAluOp::SUB));
                    out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::P0, false, cd, 1.0f));
                    out.primary_instrs.push_back(encode_limm_f32(ExtPredicate::NEG_P0, false, cd, 0.0f));
                } else {
                    out.primary_instrs.push_back(encode_vnmad(false, ExtPredicate::NONE, VNMADOp2::MIN, 0xF, cd, c0, c1));
                }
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
            RegRef scr{RegisterBank::TEMP, scratch_base};
            out.primary_instrs.push_back(encode_vtst(ExtPredicate::NONE, 0, VTstSign::NONE, VTstZero::ZERO, scr, s0, s0, VTstAluOp::ADD));
            PendingBranch pb{out.primary_instrs.size(), ins.imm_index, ExtPredicate::P0};
            pending_branches.push_back(pb);
            out.primary_instrs.push_back(encode_br(ExtPredicate::P0, false, 0));
            break;
        }
        case frontend::IrOp::End: {
            if (ir.profile == SCE_SHACCCG_PROFILE_FP) {
                out.primary_instrs.push_back(encode_emit(true));
            } else {
                out.primary_instrs.push_back(encode_nop());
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

    // Secondary program: load literal constants into SA registers and terminate
    if (!out.literals.empty()) {
        for (const auto &lit : out.literals) {
            RegRef sa{RegisterBank::SECATTR, static_cast<uint16_t>(lit.sa_offset)};
            out.secondary_instrs.push_back(encode_limm_f32(ExtPredicate::NONE, false, sa, lit.value));
        }
        out.secondary_instrs.push_back(encode_nop());
    }

    out.secondary_reg_count = static_cast<uint16_t>(sa_cursor);
    return out;
}

} // namespace shacc::backend
