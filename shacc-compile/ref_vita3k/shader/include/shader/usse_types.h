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

#include <cstdint>

namespace shader::usse {

enum class Opcode1 : uint8_t {
    VMAD2 = 0b00000,
    V32NMAD = 0b00001,
    V16NMAD = 0b00010,
    VMAD_VDP = 0b00011,
    VDUAL0 = 0b00100,
    VDUAL1 = 0b00101,
    VCOMP = 0b00110,
    VMOV = 0b00111,
    VPCK = 0b01000,
    VTST = 0b01001,
    VBW0 = 0b01010,
    VBW1 = 0b01011,
    VBW2 = 0b01100,
    VBW3 = 0b01101,
    VBW4 = 0b01110,
    VTSTMSK = 0b01111,
    SOP2 = 0b10000,
    SOP3 = 0b10001,
    SOP2M = 0b10010,
    I8MAD = 0b10011,
    I16MAD = 0b10100,
    I32MAD = 0b10101,
    I8MAD2 = 0b11001,
    I32MAD2 = 0b11010,
    SMP = 0b11100,
    VLD = 0b11101,
    VST = 0b11110,
    CTRL = 0b11111
};

// PowerVR SGX543 USSE hardware register bank encoding:
// ext == 0: 0=TEMP (r), 1=OUTPUT (o), 2=PRIMATTR (pa), 3=SECATTR (sa)
// ext == 1: 0=INTERNAL (i), 1=SPECIAL (spc), 2=GLOBAL (g), 3=INDEX (idx)
enum class RegisterBank : uint8_t {
    TEMP = 0,      // r0..r127
    OUTPUT = 1,    // o0..o127
    PRIMATTR = 2,  // pa0..pa127
    SECATTR = 3,   // sa0..sa127
    INTERNAL = 4,  // i0..i3 (ext=1, sel=0)
    SPECIAL = 5,   // spc0..spc127 (ext=1, sel=1)
    GLOBAL = 6,    // g0..g127 (ext=1, sel=2)
    INDEX = 7,     // idx0..idx3 (ext=1, sel=3)
    PREDICATE = 8  // logical predicate bank
};

inline constexpr RegisterBank decode_bank(uint8_t sel, bool ext) {
    return static_cast<RegisterBank>((ext ? 4u : 0u) | (sel & 0x3u));
}

inline constexpr const char *bank_prefix(RegisterBank bank) {
    switch (bank) {
    case RegisterBank::TEMP: return "r";
    case RegisterBank::OUTPUT: return "o";
    case RegisterBank::PRIMATTR: return "pa";
    case RegisterBank::SECATTR: return "sa";
    case RegisterBank::INTERNAL: return "i";
    case RegisterBank::SPECIAL: return "spc";
    case RegisterBank::GLOBAL: return "g";
    case RegisterBank::INDEX: return "idx";
    case RegisterBank::PREDICATE: return "p";
    }
    return "?";
}

inline constexpr uint64_t get_bits(uint64_t inst, uint32_t lsb, uint32_t width) {
    const uint64_t mask = (width >= 64) ? ~0ULL : ((1ULL << width) - 1ULL);
    return (inst >> lsb) & mask;
}

enum class ShortPredicate : uint8_t {
    NONE = 0,
    P0 = 1,
    P1 = 2,
    NEG_P0 = 3
};

enum class ExtPredicate : uint8_t {
    NONE = 0,
    P0 = 1,
    P1 = 2,
    P2 = 3,
    P3 = 4,
    NEG_P0 = 5,
    NEG_P1 = 6,
    NEG_P2 = 7
};

enum class ExtVecPredicate : uint8_t {
    NONE = 0,
    P0 = 1,
    P1 = 2,
    NEG_P0 = 3,
    PN = 4
};

// V32NMAD / V16NMAD op2 encoding (bits [14:12]) verified against SGX543 / native-tool GXPs:
// 0=FMUL, 1=FADD, 2=FSUB, 3=FMIN, 4=FMAX, 5=FFRC, 6=FMAD_SWIZ, 7=FABS
enum class VNMADOp2 : uint8_t {
    FMUL = 0,
    FADD = 1,
    FSUB = 2,
    FMIN = 3,
    FMAX = 4,
    FFRC = 5,
    FMAD_SWIZ = 6,
    FABS = 7
};

// VCOMP hardware op2 encoding (bits [42:41])
enum class VCompOp2 : uint8_t {
    FRCP = 0,
    FRSQ = 1,
    FLOG = 2,
    FEXP = 3
};

enum class PackFormat : uint8_t {
    U8 = 0,
    S8 = 1,
    O8 = 2,
    U16 = 3,
    S16 = 4,
    F16 = 5,
    F32 = 6,
    C10 = 7
};

enum class SmpDim : uint8_t {
    DIM_1D = 0,
    DIM_2D = 1,
    DIM_3D = 2,
    DIM_CUBE = 3
};

enum class SmpLodMode : uint8_t {
    NORMAL = 0,
    BIAS = 1,
    REPLACE = 2,
    GRADIENT = 3
};

enum class VTstSign : uint8_t {
    NONE = 0,
    NEG = 1,
    POS = 2
};

enum class VTstZero : uint8_t {
    NONE = 0,
    ZERO = 1,
    NONZERO = 2
};

enum class VTstAluOp : uint8_t {
    SUB = 0,
    ADD = 1,
    AND = 2,
    OR = 3,
    XOR = 4,
    MIN = 5,
    MAX = 6
};

} // namespace shader::usse
