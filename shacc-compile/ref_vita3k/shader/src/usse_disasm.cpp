// Vita3K emulator project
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

#include <shader/usse_disasm.h>
#include <gxm/functions.h>

#include <cstdio>
#include <cstring>
#include <sstream>

namespace shader::usse {

namespace {

std::string fmt_pred(uint8_t pred) {
    switch (static_cast<ExtPredicate>(pred & 0x7u)) {
    case ExtPredicate::NONE: return "";
    case ExtPredicate::P0: return "p0 ";
    case ExtPredicate::P1: return "p1 ";
    case ExtPredicate::P2: return "p2 ";
    case ExtPredicate::P3: return "p3 ";
    case ExtPredicate::NEG_P0: return "!p0 ";
    case ExtPredicate::NEG_P1: return "!p1 ";
    case ExtPredicate::NEG_P2: return "!p2 ";
    }
    return "";
}

std::string fmt_short_pred(uint8_t pred) {
    switch (static_cast<ShortPredicate>(pred & 0x3u)) {
    case ShortPredicate::NONE: return "";
    case ShortPredicate::P0: return "p0 ";
    case ShortPredicate::P1: return "p1 ";
    case ShortPredicate::NEG_P0: return "!p0 ";
    }
    return "";
}

std::string fmt_reg(RegisterBank bank, uint32_t num) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%s%u", bank_prefix(bank), num);
    return buf;
}

std::string fmt_mask(uint8_t mask) {
    if ((mask & 0xFu) == 0xFu)
        return "";
    if ((mask & 0xFu) == 0u)
        return ".none";
    std::string m = ".";
    if (mask & 1) m += 'x';
    if (mask & 2) m += 'y';
    if (mask & 4) m += 'z';
    if (mask & 8) m += 'w';
    return m;
}

std::string fmt_swiz4_3bit(uint16_t swiz12) {
    static const char *ch[8] = { "x", "y", "z", "w", "0", "1", "h", "?" };
    std::string s = ".";
    s += ch[(swiz12 >> 0) & 7u];
    s += ch[(swiz12 >> 3) & 7u];
    s += ch[(swiz12 >> 6) & 7u];
    s += ch[(swiz12 >> 9) & 7u];
    return s;
}

const char *vnmad_name(uint8_t op2, bool f16) {
    switch (static_cast<VNMADOp2>(op2 & 0x7u)) {
    case VNMADOp2::FMUL: return f16 ? "vmul.f16" : "vmul.f32";
    case VNMADOp2::FADD: return f16 ? "vadd.f16" : "vadd.f32";
    case VNMADOp2::FSUB: return f16 ? "vsub.f16" : "vsub.f32";
    case VNMADOp2::FMIN: return f16 ? "vmin.f16" : "vmin.f32";
    case VNMADOp2::FMAX: return f16 ? "vmax.f16" : "vmax.f32";
    case VNMADOp2::FFRC: return f16 ? "vfrc.f16" : "vfrc.f32";
    case VNMADOp2::FMAD_SWIZ: return f16 ? "vmad.f16" : "vmad.f32";
    case VNMADOp2::FABS: return f16 ? "vabs.f16" : "vabs.f32";
    }
    return "vnmad";
}

const char *pack_fmt_name(uint8_t fmt) {
    switch (static_cast<PackFormat>(fmt & 0x7u)) {
    case PackFormat::U8: return "u8";
    case PackFormat::S8: return "s8";
    case PackFormat::O8: return "o8";
    case PackFormat::U16: return "u16";
    case PackFormat::S16: return "s16";
    case PackFormat::F16: return "f16";
    case PackFormat::F32: return "f32";
    case PackFormat::C10: return "c10";
    }
    return "?";
}

} // namespace

std::string disasm_instruction(uint64_t inst, uint32_t pc) {
    const uint8_t op1 = static_cast<uint8_t>(get_bits(inst, 59, 5));
    std::ostringstream ss;

    switch (static_cast<Opcode1>(op1)) {
    case Opcode1::VMAD2: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 2));
        const bool f16 = get_bits(inst, 58, 1) == 0;
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), false);
        const auto s0b = decode_bank(static_cast<uint8_t>(get_bits(inst, 34, 1)), false);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const auto s2b = decode_bank(static_cast<uint8_t>(get_bits(inst, 28, 2)), get_bits(inst, 48, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 22, 6));
        const uint32_t s0n = static_cast<uint32_t>(get_bits(inst, 12, 6));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 6, 6));
        const uint32_t s2n = static_cast<uint32_t>(get_bits(inst, 0, 6));
        const uint8_t mask = static_cast<uint8_t>(get_bits(inst, 39, 4));
        ss << fmt_short_pred(pred) << (f16 ? "vmad2.f16 " : "vmad2.f32 ")
           << fmt_reg(db, dn) << fmt_mask(mask) << ", "
           << fmt_reg(s0b, s0n) << ", "
           << fmt_reg(s1b, s1n) << ", "
           << fmt_reg(s2b, s2n);
        break;
    }

    case Opcode1::V32NMAD:
    case Opcode1::V16NMAD: {
        const bool f16 = (op1 == static_cast<uint8_t>(Opcode1::V16NMAD));
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const uint8_t op2 = static_cast<uint8_t>(get_bits(inst, 12, 3));
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const auto s2b = decode_bank(static_cast<uint8_t>(get_bits(inst, 28, 2)), get_bits(inst, 48, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 22, 6));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 6, 6));
        const uint32_t s2n = static_cast<uint32_t>(get_bits(inst, 0, 6));
        const uint8_t mask = static_cast<uint8_t>(get_bits(inst, 39, 4));
        const uint8_t s1_mod = static_cast<uint8_t>(get_bits(inst, 37, 2));
        const uint8_t s2_mod = static_cast<uint8_t>(get_bits(inst, 36, 1));
        const uint16_t s1_swz = static_cast<uint16_t>(
            get_bits(inst, 15, 7) |
            (get_bits(inst, 34, 2) << 7) |
            (get_bits(inst, 50, 1) << 9) |
            (get_bits(inst, 53, 2) << 10));
        ss << fmt_pred(pred) << vnmad_name(op2, f16) << " "
           << fmt_reg(db, dn) << fmt_mask(mask) << ", "
           << (s1_mod == 1 ? "-" : (s1_mod == 2 ? "|" : ""))
           << fmt_reg(s1b, s1n) << fmt_swiz4_3bit(s1_swz)
           << (s1_mod == 2 ? "|" : "");
        if (op2 != static_cast<uint8_t>(VNMADOp2::FFRC) && op2 != static_cast<uint8_t>(VNMADOp2::FABS)) {
            ss << ", " << (s2_mod ? "-" : "") << fmt_reg(s2b, s2n);
        }
        break;
    }

    case Opcode1::VMAD_VDP: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const bool is_vmad = get_bits(inst, 53, 1) != 0;
        const bool op2 = get_bits(inst, 52, 1) != 0;
        const bool end = get_bits(inst, 50, 1) != 0;
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 22, 6));
        const uint32_t gpi0 = static_cast<uint32_t>(get_bits(inst, 28, 2));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 0, 6));
        const uint8_t mask = static_cast<uint8_t>(get_bits(inst, 39, 4));
        if (is_vmad) {
            const uint32_t gpi1 = static_cast<uint32_t>(get_bits(inst, 12, 2));
            ss << fmt_pred(pred) << (op2 ? "vmad.f32" : "vmad.f16") << (end ? ".end " : " ")
               << fmt_reg(db, dn) << fmt_mask(mask) << ", i" << gpi0 << ", "
               << fmt_reg(s1b, s1n) << ", i" << gpi1;
        } else {
            ss << fmt_pred(pred) << (op2 ? "vdp4" : "vdp3") << (end ? ".end " : " ")
               << fmt_reg(db, dn) << fmt_mask(mask) << ", i" << gpi0 << ", " << fmt_reg(s1b, s1n);
        }
        break;
    }

    case Opcode1::VCOMP: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const uint8_t dest_type = static_cast<uint8_t>(get_bits(inst, 53, 2));
        const bool end = get_bits(inst, 50, 1) != 0;
        const uint8_t op2 = static_cast<uint8_t>(get_bits(inst, 41, 2));
        const uint8_t src_type = static_cast<uint8_t>(get_bits(inst, 39, 2));
        const uint8_t src_comp = static_cast<uint8_t>(get_bits(inst, 35, 2));
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 21, 7));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 7, 7));
        const uint8_t mask = static_cast<uint8_t>(get_bits(inst, 0, 4));
        const char *opname = "vrcp";
        switch (static_cast<VCompOp2>(op2)) {
        case VCompOp2::FRCP: opname = (src_type == 1) ? "vrcp.f16" : "vrcp.f32"; break;
        case VCompOp2::FRSQ: opname = (src_type == 1) ? "vrsq.f16" : "vrsq.f32"; break;
        case VCompOp2::FLOG: opname = (src_type == 1) ? "vlog.f16" : "vlog.f32"; break;
        case VCompOp2::FEXP: opname = (src_type == 1) ? "vexp.f16" : "vexp.f32"; break;
        }
        (void)dest_type;
        static const char comp_ch[4] = { 'x', 'y', 'z', 'w' };
        ss << fmt_pred(pred) << opname << (end ? ".end " : " ")
           << fmt_reg(db, dn) << fmt_mask(mask) << ", " << fmt_reg(s1b, s1n)
           << "." << comp_ch[src_comp & 3u];
        break;
    }

    case Opcode1::VMOV: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const bool end = get_bits(inst, 50, 1) != 0;
        const uint8_t dtype = static_cast<uint8_t>(get_bits(inst, 40, 3));
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 18, 6));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 6, 6));
        const uint8_t mask = static_cast<uint8_t>(get_bits(inst, 24, 4));
        ss << fmt_pred(pred) << "vmov." << (dtype == 5 ? "f16" : (dtype == 4 ? "u32" : "f32"))
           << (end ? ".end " : " ")
           << fmt_reg(db, dn) << fmt_mask(mask) << ", " << fmt_reg(s1b, s1n);
        break;
    }

    case Opcode1::VPCK: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const bool end = get_bits(inst, 50, 1) != 0;
        const uint8_t sfmt = static_cast<uint8_t>(get_bits(inst, 41, 3));
        const uint8_t dfmt = static_cast<uint8_t>(get_bits(inst, 38, 3));
        const uint8_t mask = static_cast<uint8_t>(get_bits(inst, 34, 4));
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const auto s2b = decode_bank(static_cast<uint8_t>(get_bits(inst, 28, 2)), get_bits(inst, 48, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 21, 7));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 8, 6));
        const uint32_t s2n = static_cast<uint32_t>(get_bits(inst, 1, 6));
        ss << fmt_pred(pred) << "vpck." << pack_fmt_name(dfmt) << "." << pack_fmt_name(sfmt)
           << (end ? ".end " : " ") << fmt_reg(db, dn) << fmt_mask(mask) << ", "
           << fmt_reg(s1b, s1n) << ", " << fmt_reg(s2b, s2n);
        break;
    }

    case Opcode1::VTST: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const uint8_t sign_test = static_cast<uint8_t>(get_bits(inst, 42, 2));
        const uint8_t zero_test = static_cast<uint8_t>(get_bits(inst, 40, 2));
        const uint8_t pdst = static_cast<uint8_t>(get_bits(inst, 34, 2));
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const auto s2b = decode_bank(static_cast<uint8_t>(get_bits(inst, 28, 2)), get_bits(inst, 48, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 21, 7));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 7, 7));
        const uint32_t s2n = static_cast<uint32_t>(get_bits(inst, 0, 7));
        ss << fmt_pred(pred) << "vtst p" << unsigned(pdst) << ", "
           << fmt_reg(db, dn) << ", " << fmt_reg(s1b, s1n) << ", " << fmt_reg(s2b, s2n)
           << " (sign=" << unsigned(sign_test) << ", zero=" << unsigned(zero_test) << ")";
        break;
    }

    case Opcode1::SOP2:
    case Opcode1::SOP2M:
    case Opcode1::SOP3: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 57, 2));
        const bool end = get_bits(inst, 50, 1) != 0;
        const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const auto s2b = decode_bank(static_cast<uint8_t>(get_bits(inst, 28, 2)), get_bits(inst, 48, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 21, 7));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 7, 7));
        const uint32_t s2n = static_cast<uint32_t>(get_bits(inst, 0, 7));
        ss << fmt_short_pred(pred)
           << (op1 == static_cast<uint8_t>(Opcode1::SOP3) ? "sop3" : (op1 == static_cast<uint8_t>(Opcode1::SOP2M) ? "sop2m" : "sop2"))
           << (end ? ".end " : " ") << fmt_reg(db, dn) << ", " << fmt_reg(s1b, s1n) << ", " << fmt_reg(s2b, s2n);
        break;
    }

    case Opcode1::SMP: {
        const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const uint8_t dim = static_cast<uint8_t>(get_bits(inst, 42, 2));
        const uint8_t lod_mode = static_cast<uint8_t>(get_bits(inst, 40, 2));
        const bool dest_pa = get_bits(inst, 39, 1) != 0;
        const auto db = dest_pa ? RegisterBank::PRIMATTR : RegisterBank::TEMP;
        const auto s0b = (get_bits(inst, 50, 1) != 0)
            ? RegisterBank::INTERNAL
            : (get_bits(inst, 34, 1) ? RegisterBank::SECATTR : RegisterBank::TEMP);
        const auto s1b = decode_bank(static_cast<uint8_t>(get_bits(inst, 30, 2)), get_bits(inst, 49, 1) != 0);
        const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 21, 7));
        const uint32_t s0n = static_cast<uint32_t>(get_bits(inst, 14, 7));
        const uint32_t s1n = static_cast<uint32_t>(get_bits(inst, 7, 7));
        const char *dim_s = (dim == 3) ? "cube" : ((dim == 2) ? "3d" : ((dim == 1) ? "2d" : "1d"));
        const char *lod_s = (lod_mode == 1) ? ".bias" : ((lod_mode == 2) ? ".lod" : ((lod_mode == 3) ? ".grad" : ""));
        ss << fmt_pred(pred) << "smp" << dim_s << lod_s << " "
           << fmt_reg(db, dn) << ", " << fmt_reg(s0b, s0n) << ", " << fmt_reg(s1b, s1n);
        break;
    }

    case Opcode1::CTRL: {
        const uint8_t op2 = static_cast<uint8_t>(get_bits(inst, 56, 3));
        const uint8_t opcat = static_cast<uint8_t>(get_bits(inst, 52, 2));
        if (op2 == 0b010 && get_bits(inst, 52, 3) == 0b100) {
            const bool end = get_bits(inst, 51, 1) != 0;
            const uint32_t temps = static_cast<uint32_t>(get_bits(inst, 32, 8));
            ss << "phas" << (end ? ".end" : "") << " temps=" << temps;
        } else if (op2 == 0b011 && opcat == 0b10) {
            const bool end = get_bits(inst, 50, 1) != 0;
            const uint8_t target = static_cast<uint8_t>(get_bits(inst, 46, 2));
            ss << "emit" << (target == 1 ? ".mte" : "") << (end ? ".end" : "");
        } else if (op2 == 0b001 && opcat == 0b11 && get_bits(inst, 28, 13) == 0b0000001101111) {
            const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 41, 2));
            ss << fmt_short_pred(pred) << "kill";
        } else if (op2 == 0b100 && opcat == 0b10) {
            const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 41, 3));
            const bool end = get_bits(inst, 50, 1) != 0;
            const auto db = decode_bank(static_cast<uint8_t>(get_bits(inst, 32, 2)), get_bits(inst, 51, 1) != 0);
            const uint32_t dn = static_cast<uint32_t>(get_bits(inst, 21, 7));
            const uint32_t imm = static_cast<uint32_t>(
                get_bits(inst, 0, 21) | (get_bits(inst, 36, 5) << 21) | (get_bits(inst, 44, 6) << 26));
            float fval = 0.0f;
            std::memcpy(&fval, &imm, sizeof(float));
            ss << fmt_pred(pred) << "limm" << (end ? ".end " : " ")
               << fmt_reg(db, dn) << ", 0x" << std::hex << imm << std::dec << " (" << fval << ")";
        } else if (get_bits(inst, 54, 1) == 0 && opcat == 0b00 && get_bits(inst, 38, 3) == 0b101) {
            ss << "nop";
        } else if (get_bits(inst, 54, 1) == 0 && opcat == 0b00 && get_bits(inst, 39, 2) == 0b00) {
            const uint8_t pred = static_cast<uint8_t>(get_bits(inst, 56, 3));
            const bool syncend = get_bits(inst, 55, 1) != 0;
            int32_t off = static_cast<int32_t>(get_bits(inst, 0, 20));
            if (off & (1 << 19))
                off |= ~((1 << 20) - 1);
            ss << fmt_pred(pred) << (syncend ? "br.end " : "br ") << "pc" << (off >= 0 ? "+" : "") << (static_cast<int32_t>(pc) + off);
        } else if (op2 == 0b000 && opcat == 0b00) {
            ss << "spec";
        } else {
            ss << "ctrl (op2=" << unsigned(op2) << ", opcat=" << unsigned(opcat) << ")";
        }
        break;
    }

    default:
        ss << "UNKNOWN_OP(" << unsigned(op1) << ") 0x" << std::hex << inst << std::dec;
        break;
    }

    return ss.str();
}

GxpValidationResult validate_and_disasm_gxp(const uint8_t *data, size_t size) {
    GxpValidationResult res;
    if (!data || size < sizeof(SceGxmProgram)) {
        res.errors.push_back("Buffer smaller than SceGxmProgram header");
        return res;
    }

    const auto *prog = reinterpret_cast<const SceGxmProgram *>(data);
    if (prog->magic != 0x00505847u) { // "GXP\0" little-endian
        res.errors.push_back("Invalid GXP magic (expected 'GXP\\0')");
        return res;
    }
    if (prog->size > size) {
        res.errors.push_back("GXP header size exceeds buffer length");
        return res;
    }
    if (prog->primary_program_offset == 0) {
        res.errors.push_back("Missing primary USSE program offset");
        return res;
    }

    const uint8_t *prim_ptr = reinterpret_cast<const uint8_t *>(prog->primary_program_start());
    if (prim_ptr < data || prim_ptr + prog->primary_program_instr_count * 8 > data + size) {
        res.errors.push_back("Primary USSE instruction range out of bounds");
        return res;
    }

    if (prog->parameters_offset != 0 && prog->parameter_count > 0) {
        const uint8_t *param_ptr = reinterpret_cast<const uint8_t *>(prog->program_parameters());
        if (param_ptr < data || param_ptr + prog->parameter_count * sizeof(SceGxmProgramParameter) > data + size) {
            res.errors.push_back("Parameter table out of bounds");
            return res;
        }
        const auto *params = prog->program_parameters();
        for (uint32_t i = 0; i < prog->parameter_count; ++i) {
            const char *nm = params[i].name();
            if (reinterpret_cast<const uint8_t *>(nm) < data || reinterpret_cast<const uint8_t *>(nm) >= data + size) {
                res.errors.push_back("Parameter name offset out of bounds");
                return res;
            }
            if (params[i].category > SCE_GXM_PARAMETER_CATEGORY_UNIFORM_BUFFER) {
                res.errors.push_back("Invalid parameter category");
                return res;
            }
        }
    }

    // Exercise Vita3K gxp:: parsers to verify structural integrity
    if (prog->is_vertex()) {
        (void)gxp::get_vertex_outputs(*prog);
    } else {
        (void)gxp::get_fragment_inputs(*prog);
        (void)gxp::get_textures_used(*prog);
    }

    const uint64_t *instrs = prog->primary_program_start();
    for (uint32_t i = 0; i < prog->primary_program_instr_count; ++i) {
        char line[256];
        const std::string asm_str = disasm_instruction(instrs[i], i);
        if (asm_str.rfind("UNKNOWN_OP", 0) == 0) {
            res.errors.push_back("Unknown USSE opcode at instruction " + std::to_string(i));
            return res;
        }
        std::snprintf(line, sizeof(line), "%04u: %016llx  %s",
            i, static_cast<unsigned long long>(instrs[i]), asm_str.c_str());
        res.disassembly.emplace_back(line);
    }

    if (prog->primary_program_instr_count == 0) {
        res.warnings.push_back("Primary USSE instruction count is 0");
    }

    res.valid = true;
    return res;
}

} // namespace shader::usse
