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

#include "usse_encoder.h"

#include <cstring>

namespace shacc::backend {

namespace {

inline uint64_t bits(uint64_t val, uint32_t shift, uint32_t width) {
    uint64_t mask = (width >= 64) ? ~0ULL : ((1ULL << width) - 1ULL);
    return (val & mask) << shift;
}

} // namespace

uint64_t encode_nop() {
    uint64_t inst = 0;
    inst |= bits(0b11111ULL, 59, 5); // op1
    inst |= bits(0ULL, 54, 1);       // opcat_extra
    inst |= bits(0b00ULL, 52, 2);    // op2_flow_ctrl
    inst |= bits(0b101ULL, 38, 3);   // nop
    return inst;
}

uint64_t encode_phas(bool end, uint8_t temp_count) {
    uint64_t inst = 0;
    inst |= bits(0b11111ULL, 59, 5); // op1
    inst |= bits(0b010ULL, 56, 3);   // op2
    inst |= bits(0b100ULL, 52, 3);   // phas
    inst |= bits(end ? 1ULL : 0ULL, 51, 1);
    inst |= bits(1ULL, 50, 1);       // imm
    inst |= bits(7ULL, 40, 3);       // wait_cond = 7 (matches SGX543 0xfa4407...)
    inst |= bits(temp_count, 32, 8);
    return inst;
}

uint64_t encode_emit(bool end) {
    // Matches SGX543 MTE vertex emit: 0xfb275000a0200000 when end=true
    uint64_t inst = 0;
    inst |= bits(0b11111ULL, 59, 5); // op1
    inst |= bits(0b011ULL, 56, 3);   // op2
    inst |= bits(0b10ULL, 52, 2);    // opcat
    inst |= bits(end ? 1ULL : 0ULL, 50, 1);
    inst |= bits(1ULL, 49, 1);       // src1_bank_ext
    inst |= bits(1ULL, 48, 1);       // src2_bank_ext
    inst |= bits(0b01ULL, 46, 2);    // target = 1 (MTE)
    inst |= bits(0ULL, 45, 1);       // task_start = 0
    inst |= bits(end ? 1ULL : 0ULL, 44, 1); // task_end
    inst |= bits(0b10ULL, 30, 2);    // src1_bank = 2
    inst |= bits(0b10ULL, 28, 2);    // src2_bank = 2
    inst |= bits(end ? 1ULL : 0ULL, 21, 1); // freep
    return inst;
}

uint64_t encode_kill(shader::usse::ShortPredicate pred) {
    uint64_t inst = 0;
    inst |= bits(0b11111ULL, 59, 5);        // op1
    inst |= bits(0b001ULL, 56, 3);          // op2
    inst |= bits(0b11ULL, 52, 2);           // opcat
    inst |= bits(0ULL, 43, 9);              // kill
    inst |= bits(static_cast<uint64_t>(pred), 41, 2);
    inst |= bits(0b0000001101111ULL, 28, 13); // kill2
    return inst;
}

uint64_t encode_br(shader::usse::ExtPredicate pred, bool syncend, int32_t offset) {
    uint64_t inst = 0;
    inst |= bits(0b11111ULL, 59, 5); // op1
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(syncend ? 1ULL : 0ULL, 55, 1);
    inst |= bits(0ULL, 54, 1);       // opcat_extra
    inst |= bits(0b00ULL, 52, 2);    // op2_flow_ctrl
    inst |= bits(0b00ULL, 39, 2);    // br_op
    inst |= bits(static_cast<uint32_t>(offset), 0, 20);
    return inst;
}

uint64_t encode_limm(shader::usse::ExtPredicate pred, bool end, RegRef dst, uint32_t imm) {
    uint64_t inst = 0;
    inst |= bits(0b11111ULL, 59, 5); // op1
    inst |= bits(0b100ULL, 56, 3);   // op2
    inst |= bits(0b10ULL, 52, 2);    // opcat
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits(end ? 1ULL : 0ULL, 50, 1);
    inst |= bits((imm >> 26) & 0x3FULL, 44, 6);
    inst |= bits(static_cast<uint64_t>(pred), 41, 3);
    inst |= bits((imm >> 21) & 0x1FULL, 36, 5);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(dst.reg7(), 21, 7);
    inst |= bits(imm & 0x1FFFFFULL, 0, 21);
    return inst;
}

uint64_t encode_limm_f32(shader::usse::ExtPredicate pred, bool end, RegRef dst, float val) {
    uint32_t raw = 0;
    std::memcpy(&raw, &val, sizeof(raw));
    return encode_limm(pred, end, dst, raw);
}

uint64_t encode_vmov(
    shader::usse::ExtPredicate pred,
    bool end,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    uint8_t move_data_type,
    uint8_t src0_swiz,
    uint8_t repeat_count) {
    uint64_t inst = 0;
    inst |= bits(0b00111ULL, 59, 5); // op1 = VMOV
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1);       // skipinv = 1
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits(end ? 1ULL : 0ULL, 50, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(0ULL, 46, 2);       // move_type = conditional/regular
    inst |= bits(repeat_count & 0x3ULL, 44, 2);
    inst |= bits(move_data_type & 0x7ULL, 40, 3);
    inst |= bits(src0_swiz & 0xFULL, 35, 4);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(write_mask & 0xFULL, 24, 4);
    inst |= bits(dst.reg6(), 18, 6);
    inst |= bits(src1.reg6(), 6, 6);
    return inst;
}

uint64_t encode_vnmad(
    bool is_f16,
    shader::usse::ExtPredicate pred,
    shader::usse::VNMADOp2 op2,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    RegRef src2,
    uint16_t src1_swiz,
    uint8_t src2_swiz,
    uint8_t src1_mod,
    uint8_t src2_mod) {
    uint64_t inst = 0;
    inst |= bits(is_f16 ? 0b00010ULL : 0b00001ULL, 59, 5); // V16NMAD / V32NMAD
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits((src1_swiz >> 10) & 0x3ULL, 53, 2);
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits((src1_swiz >> 9) & 0x1ULL, 50, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(src2.is_ext() ? 1ULL : 0ULL, 48, 1);
    inst |= bits(src2_swiz & 0xFULL, 44, 4);
    inst |= bits(write_mask & 0xFULL, 39, 4);
    inst |= bits(src1_mod & 0x3ULL, 37, 2);
    inst |= bits(src2_mod & 0x1ULL, 36, 1);
    inst |= bits((src1_swiz >> 7) & 0x3ULL, 34, 2);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(src2.bank_bits(), 28, 2);
    inst |= bits(dst.reg6(), 22, 6);
    inst |= bits(src1_swiz & 0x7FULL, 15, 7);
    inst |= bits(static_cast<uint64_t>(op2), 12, 3);
    inst |= bits(src1.reg6(), 6, 6);
    inst |= bits(src2.reg6(), 0, 6);
    return inst;
}

uint64_t encode_vmad2(
    shader::usse::ShortPredicate pred,
    bool is_f16,
    uint8_t write_mask,
    RegRef dst,
    RegRef src0,
    RegRef src1,
    RegRef src2,
    uint8_t src0_swiz,
    uint8_t src1_swiz,
    uint8_t src2_swiz) {
    uint64_t inst = 0;
    inst |= bits(0b00000ULL, 59, 5);
    inst |= bits(is_f16 ? 0ULL : 1ULL, 58, 1); // dat_fmt: 1 = F32, 0 = F16
    inst |= bits(static_cast<uint64_t>(pred), 56, 2);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits((src0_swiz >> 2) & 0x1ULL, 53, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(src2.is_ext() ? 1ULL : 0ULL, 48, 1);
    inst |= bits(src2_swiz & 0x7ULL, 45, 3);
    inst |= bits((src1_swiz >> 2) & 0x1ULL, 44, 1);
    inst |= bits(write_mask & 0xFULL, 39, 4);
    inst |= bits(src0.bank_bits() & 1u, 34, 1);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(src2.bank_bits(), 28, 2);
    inst |= bits(dst.reg6(), 22, 6);
    inst |= bits(src1_swiz & 0x3ULL, 20, 2);
    inst |= bits(src0_swiz & 0x3ULL, 18, 2);
    inst |= bits(src0.reg6(), 12, 6);
    inst |= bits(src1.reg6(), 6, 6);
    inst |= bits(src2.reg6(), 0, 6);
    return inst;
}

uint64_t encode_vdp(
    shader::usse::ExtPredicate pred,
    bool end,
    bool repeat4,
    uint8_t write_mask,
    RegRef dst,
    uint8_t gpi0_num,
    RegRef src1,
    uint8_t repeat_count) {
    uint64_t inst = 0;
    inst |= bits(0b00011ULL, 59, 5);
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits(0ULL, 53, 1); // present_bit_0 = 0 (VDP)
    inst |= bits(repeat4 ? 1ULL : 0ULL, 52, 1); // opcode2: 0=VDP3, 1=VDP4
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits(end ? 1ULL : 0ULL, 50, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(repeat_count & 0x3ULL, 44, 2);
    inst |= bits(write_mask & 0xFULL, 39, 4);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(gpi0_num & 0x3ULL, 28, 2);
    inst |= bits(dst.reg6(), 22, 6);
    inst |= bits(0x4ULL, 18, 4); // gpi0_swiz = xyzw
    inst |= bits(3ULL, 15, 3);   // w
    inst |= bits(2ULL, 12, 3);   // z
    inst |= bits(1ULL, 9, 3);    // y
    inst |= bits(0ULL, 6, 3);    // x
    inst |= bits(src1.reg6(), 0, 6);
    return inst;
}

uint64_t encode_vcomp(
    shader::usse::ExtPredicate pred,
    shader::usse::VCompOp2 op2,
    bool end,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    uint8_t src_comp,
    bool is_f16) {
    uint64_t inst = 0;
    inst |= bits(0b00110ULL, 59, 5);
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits(is_f16 ? 1ULL : 0ULL, 53, 2);
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits(end ? 1ULL : 0ULL, 50, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(static_cast<uint64_t>(op2), 41, 2);
    inst |= bits(is_f16 ? 1ULL : 0ULL, 39, 2);
    inst |= bits(src_comp & 0x3ULL, 35, 2);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(dst.reg7(), 21, 7);
    inst |= bits(src1.reg7(), 7, 7);
    inst |= bits(write_mask & 0xFULL, 0, 4);
    return inst;
}

uint64_t encode_vpck(
    shader::usse::ExtPredicate pred,
    bool end,
    shader::usse::PackFormat dst_fmt,
    shader::usse::PackFormat src_fmt,
    uint8_t write_mask,
    RegRef dst,
    RegRef src1,
    RegRef src2) {
    uint64_t inst = 0;
    inst |= bits(0b01000ULL, 59, 5);
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits(end ? 1ULL : 0ULL, 50, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(src2.is_ext() ? 1ULL : 0ULL, 48, 1);
    inst |= bits(static_cast<uint64_t>(src_fmt), 41, 3);
    inst |= bits(static_cast<uint64_t>(dst_fmt), 38, 3);
    inst |= bits(write_mask & 0xFULL, 34, 4);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(src2.bank_bits(), 28, 2);
    inst |= bits(dst.reg7(), 21, 7);
    inst |= bits(3ULL, 19, 2); // comp_sel_3
    inst |= bits(1ULL, 16, 2); // comp_sel_1
    inst |= bits(2ULL, 14, 2); // comp_sel_2
    inst |= bits(src1.reg6(), 8, 6);
    inst |= bits(src2.reg6(), 1, 6);
    return inst;
}

uint64_t encode_vtst(
    shader::usse::ExtPredicate pred,
    uint8_t pdst_n,
    shader::usse::VTstSign sign_test,
    shader::usse::VTstZero zero_test,
    RegRef dst,
    RegRef src1,
    RegRef src2,
    shader::usse::VTstAluOp alu_op) {
    uint64_t inst = 0;
    inst |= bits(0b01001ULL, 59, 5);
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits(dst.is_ext() ? 1ULL : 0ULL, 51, 1);
    inst |= bits(src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(src2.is_ext() ? 1ULL : 0ULL, 48, 1);
    inst |= bits(static_cast<uint64_t>(sign_test), 42, 2);
    inst |= bits(static_cast<uint64_t>(zero_test), 40, 2);
    inst |= bits(pdst_n & 0x3ULL, 34, 2);
    inst |= bits(dst.bank_bits(), 32, 2);
    inst |= bits(src1.bank_bits(), 30, 2);
    inst |= bits(src2.bank_bits(), 28, 2);
    inst |= bits(dst.reg7(), 21, 7);
    inst |= bits(1ULL, 20, 1); // test_wben
    inst |= bits(static_cast<uint64_t>(alu_op), 14, 4);
    inst |= bits(src1.reg7(), 7, 7);
    inst |= bits(src2.reg7(), 0, 7);
    return inst;
}

uint64_t encode_smp(
    shader::usse::ExtPredicate pred,
    shader::usse::SmpDim dim,
    shader::usse::SmpLodMode lod_mode,
    RegRef dst,
    RegRef coords_src0,
    RegRef texstate_src1) {
    uint64_t inst = 0;
    inst |= bits(0b11100ULL, 59, 5);
    inst |= bits(static_cast<uint64_t>(pred), 56, 3);
    inst |= bits(1ULL, 55, 1); // skipinv = 1
    inst |= bits(coords_src0.is_ext() ? 1ULL : 0ULL, 50, 1);
    inst |= bits(texstate_src1.is_ext() ? 1ULL : 0ULL, 49, 1);
    inst |= bits(static_cast<uint64_t>(dim), 42, 2);
    inst |= bits(static_cast<uint64_t>(lod_mode), 40, 2);
    inst |= bits(dst.bank == shader::usse::RegisterBank::PRIMATTR ? 1ULL : 0ULL, 39, 1);
    inst |= bits(coords_src0.bank_bits() & 1u, 34, 1);
    inst |= bits(texstate_src1.bank_bits(), 30, 2);
    inst |= bits(dst.reg7(), 21, 7);
    inst |= bits(coords_src0.reg7(), 14, 7);
    inst |= bits(texstate_src1.reg7(), 7, 7);
    return inst;
}

} // namespace shacc::backend
