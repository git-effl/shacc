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

#include "cg_ast.h"

#include <shacccg/shacccg.h>

#include <cstdint>
#include <string>
#include <vector>

namespace shacc::frontend {

enum class IrOp {
    LoadConst,
    LoadInput,
    LoadUniform,
    StoreOutput,
    Mov,
    Add,
    Sub,
    Mul,
    Div,
    Mad,
    Neg,
    Abs,
    Dot,
    Min,
    Max,
    Floor,
    Frac,
    Trunc,
    Round,
    Sign,
    Mod,
    Sqrt,
    Rsq,
    Rcp,
    Sin,
    Cos,
    Exp2,
    Log2,
    Ddx,
    Ddy,
    CmpLt,
    CmpLe,
    CmpGt,
    CmpGe,
    CmpEq,
    CmpNe,
    BitAnd,
    BitOr,
    BitXor,
    BitNot,
    Select,
    Tex1D,
    Tex2D,
    Tex3D,
    TexCube,
    Discard,
    Label,
    Jump,
    BranchIfZero,
    End
};

struct IrInputVar {
    std::string name;
    SceShaccCgParameterSemantic semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_NONE;
    uint32_t semantic_index = 0;
    uint32_t pa_offset = 0; // base PA register index
    uint8_t comp_count = 4;
    Precision prec = Precision::Float32;
    bool is_fragment_varying = false;
    uint32_t resource_index = 0;
    bool is_sprite_coord = false;
    bool is_half = false;
};

struct IrOutputVar {
    std::string name;
    SceShaccCgParameterSemantic semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_NONE;
    uint32_t semantic_index = 0;
    uint32_t out_offset = 0; // base output slot
    uint8_t comp_count = 4;
    Precision prec = Precision::Float32;
    bool is_clip = false;
    uint32_t clip_index = 0;
};

struct IrUniformVar {
    std::string name;
    uint32_t container_index = 14; // 14 = DEFAULT, 0..13 = BUFFER0..13
    uint32_t resource_index = 0;   // float4/scalar offset in container
    uint32_t component_count = 4;
    uint32_t array_size = 1;
    Precision prec = Precision::Float32;
    bool is_buffer_member = false;
};

struct IrSamplerVar {
    std::string name;
    uint32_t resource_index = 0; // texture unit 0..15
    bool is_cube = false;
    bool is_dependent = false;
};

struct IrReflectParam {
    std::string name;
    SceShaccCgParameterClass param_class = SCE_SHACCCG_PARAMETER_CLASS_SCALAR;
    SceShaccCgParameterBaseType base_type = SCE_SHACCCG_BASE_TYPE_FLOAT;
    SceShaccCgParameterDirection direction = SCE_SHACCCG_PARAMETER_DIRECTION_IN;
    SceShaccCgParameterVariability variability = SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM;
    SceShaccCgParameterMemoryLayout mem_layout = SCE_SHACCCG_PARAMETER_MEMLAYOUT_GENERIC;
    SceShaccCgParameterSemantic semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_NONE;
    uint32_t semantic_index = 0;
    uint32_t vector_width = 1;
    uint32_t rows = 1;
    uint32_t cols = 1;
    uint32_t array_size = 0;
    uint32_t resource_index = 0;
    uint32_t buffer_index = 14; // 14 = default uniform buffer
    std::string user_type;
    bool referenced = true;
    bool reg_format = false;
    uint32_t container_index = 14;
    std::vector<IrReflectParam> children;
};

struct IrInstr {
    IrOp op = IrOp::Mov;
    uint32_t dst = 0;
    uint8_t dst_mask = 0xF;
    uint32_t src0 = 0;
    uint32_t src1 = 0;
    uint32_t src2 = 0;
    uint8_t swizzle0[4] = {0, 1, 2, 3};
    uint8_t swizzle1[4] = {0, 1, 2, 3};
    uint8_t swizzle2[4] = {0, 1, 2, 3};
    uint8_t comp_count = 4;
    Precision prec = Precision::Float32;
    float const_vals[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t imm_index = 0; // input/output/uniform/sampler/label index
    uint32_t imm_offset = 0;
    bool is_cube_tex = false;
    uint8_t tex_dim = 1;      // 0=1D, 1=2D, 2=3D, 3=Cube
    uint8_t tex_lod_mode = 0; // 0=normal, 1=bias, 2=lod, 3=grad
};

struct IrModule {
    SceShaccCgTargetProfile profile = SCE_SHACCCG_PROFILE_VP;
    std::string entry_name;
    uint32_t num_vregs = 0;
    uint32_t num_labels = 0;
    uint32_t total_pa_regs = 0;
    uint32_t total_buffer_f32[15] = {}; // 0..13 = BUFFER0..13, 14 = DEFAULT
    bool uses_discard = false;
    bool uses_depth = false;
    bool uses_frag_color = false;
    bool uses_sprite_coord = false;
    bool uses_native_color = false;

    std::vector<IrInputVar> inputs;
    std::vector<IrOutputVar> outputs;
    std::vector<IrUniformVar> uniforms;
    std::vector<IrSamplerVar> samplers;
    std::vector<IrReflectParam> reflect_params;
    std::vector<IrInstr> instrs;
};

} // namespace shacc::frontend
