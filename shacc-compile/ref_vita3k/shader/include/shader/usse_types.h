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

enum class RegisterBank : uint8_t {
    TEMP = 0,     // r0..r127
    PRIMATTR = 1, // pa0..pa127
    SECATTR = 2,  // sa0..sa127
    OUTPUT = 3,   // o0..o127
    INTERNAL = 4, // i0..i3 (with ext bit)
    INDEX = 5,
    PREDICATE = 6,
    SPECIAL = 7
};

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

enum class VNMADOp2 : uint8_t {
    MAD = 0,
    ADD = 1,
    MUL = 2,
    SUB = 3,
    MIN = 4,
    MAX = 5,
    FRC = 6,
    DSX = 7
};

enum class VCompOp2 : uint8_t {
    RCP = 0,
    RSQ = 1,
    LOG = 2,
    EXP = 3
};

enum class VCompOpExt : uint8_t {
    NONE = 0,
    SQRT = 1,
    SIN = 2,
    COS = 3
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
