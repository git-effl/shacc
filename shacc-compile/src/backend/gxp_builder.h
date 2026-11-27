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
#include "reg_alloc.h"

#include <gxm/types.h>

#include <cstdint>
#include <vector>

namespace shacc::backend {

class GxpBuilder {
public:
    std::vector<uint8_t> build(
        const frontend::IrModule &ir,
        const CompiledShader &shader,
        uint32_t source_guid);
};

} // namespace shacc::backend
