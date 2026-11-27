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

#pragma once

#include <shader/usse_types.h>

#include <cstdint>

namespace shacc::backend {

struct RegRef {
    shader::usse::RegisterBank bank = shader::usse::RegisterBank::TEMP;
    uint16_t num = 0;

    bool is_ext() const {
        return bank == shader::usse::RegisterBank::INTERNAL ||
               bank == shader::usse::RegisterBank::INDEX ||
               bank == shader::usse::RegisterBank::PREDICATE ||
               bank == shader::usse::RegisterBank::SPECIAL;
    }

    uint8_t bank_bits() const {
        return static_cast<uint8_t>(bank) & 0x3u;
    }
};

uint64_t encode_nop();
uint64_t encode_phas(bool end, uint8_t temp_count);
uint64_t encode_emit(bool end);
uint64_t encode_kill(shader::usse::ShortPredicate pred);
uint64_t encode_br(shader::usse::ExtPredicate pred, bool syncend, int32_t offset);
uint64_t encode_limm(shader::usse::ExtPredicate pred, bool end, RegRef dst, uint32_t imm);
uint64_t encode_limm_f32(shader::usse::ExtPredicate pred, bool end, RegRef dst, float val);

uint64_t encode_vmov(
    shader::usse::ExtPredicate pred,
    bool end,
    uint8_t write_mask,
    RegRef dst,
    RegRef src0,
    uint16_t swizzle4 = 0xE4);

uint64_t encode_vnmad(
    bool is_f16,
    shader::usse::ExtPredicate pred,
    shader::usse::VNMADOp2 op2,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    RegRef src2,
    uint16_t src1_swiz = 0xE4,
    uint8_t src2_swiz = 0xE4 & 0xF,
    uint8_t src1_mod = 0,
    uint8_t src2_mod = 0);

uint64_t encode_vmad2(
    shader::usse::ShortPredicate pred,
    bool is_f16,
    uint8_t write_mask,
    RegRef dst,
    RegRef src0,
    RegRef src1,
    RegRef src2);

uint64_t encode_vdp(
    shader::usse::ExtPredicate pred,
    bool end,
    bool repeat4,
    uint8_t write_mask,
    RegRef dst,
    uint8_t gpi0_num,
    RegRef src1,
    uint8_t repeat_count = 0);

uint64_t encode_vcomp(
    shader::usse::ExtPredicate pred,
    shader::usse::VCompOp2 op2,
    shader::usse::VCompOpExt op_ext,
    bool end,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    bool is_f16 = false);

uint64_t encode_vpck(
    shader::usse::ExtPredicate pred,
    bool end,
    shader::usse::PackFormat dst_fmt,
    shader::usse::PackFormat src_fmt,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    RegRef src2);

uint64_t encode_vtst(
    shader::usse::ExtPredicate pred,
    uint8_t pdst_n,
    shader::usse::VTstSign sign_test,
    shader::usse::VTstZero zero_test,
    RegRef dst,
    RegRef src1,
    RegRef src2,
    shader::usse::VTstAluOp alu_op = shader::usse::VTstAluOp::SUB);

uint64_t encode_smp(
    shader::usse::ExtPredicate pred,
    shader::usse::SmpDim dim,
    shader::usse::SmpLodMode lod_mode,
    RegRef dst,
    RegRef coords_src0,
    RegRef texstate_src1);

} // namespace shacc::backend
