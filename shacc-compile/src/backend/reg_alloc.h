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

#include "../frontend/cg_ir.h"
#include "usse_encoder.h"

#include <cstdint>
#include <vector>

namespace shacc::backend {

struct LiteralEntry {
    uint32_t sa_offset = 0;
    float value = 0.0f;
};

struct CompiledShader {
    std::vector<uint64_t> primary_instrs;
    std::vector<uint64_t> secondary_instrs;
    uint16_t primary_reg_count = 0;   // PA count
    uint16_t secondary_reg_count = 0; // SA count
    uint32_t temp_reg_count = 4;      // r0..rN
    std::vector<LiteralEntry> literals;
    uint32_t buffer_sa_base[15] = {};
    uint32_t texture_sa_base = 0;
    uint32_t literal_sa_base = 0;
    uint32_t data_sa_base = 0;
};

class RegisterAllocatorAndCodegen {
public:
    CompiledShader compile(const frontend::IrModule &ir);

private:
    RegRef map_vreg(uint32_t vreg) const;
    uint32_t num_temps_ = 0;
    std::vector<uint16_t> vreg_to_temp_;
};

} // namespace shacc::backend
