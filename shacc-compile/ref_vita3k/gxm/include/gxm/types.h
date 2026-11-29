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

#define SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX 0
#define SCE_GXM_MAX_VERTEX_STREAMS 16
#define SCE_GXM_MAX_TEXTURE_UNITS 16
#define SCE_GXM_MAX_UNIFORM_BUFFERS 14
#define SCE_GXM_DEFAULT_UNIFORM_BUFFER 14
#define SCE_GXM_TEXTURE_BUFFER 15
#define SCE_GXM_LITERAL_BUFFER 16
#define SCE_GXM_SCRATCH_BUFFER 17
#define SCE_GXM_THREAD_BUFFER 18
#define SCE_GXM_DATA_BUFFER 19

enum SceGxmParameterCategory : uint8_t {
    SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE = 0,
    SCE_GXM_PARAMETER_CATEGORY_UNIFORM = 1,
    SCE_GXM_PARAMETER_CATEGORY_SAMPLER = 2,
    SCE_GXM_PARAMETER_CATEGORY_AUXILIARY_SURFACE = 3,
    SCE_GXM_PARAMETER_CATEGORY_UNIFORM_BUFFER = 4
};

enum SceGxmParameterType : uint8_t {
    SCE_GXM_PARAMETER_TYPE_F32 = 0,
    SCE_GXM_PARAMETER_TYPE_F16 = 1,
    SCE_GXM_PARAMETER_TYPE_C10 = 2,
    SCE_GXM_PARAMETER_TYPE_U32 = 3,
    SCE_GXM_PARAMETER_TYPE_S32 = 4,
    SCE_GXM_PARAMETER_TYPE_U16 = 5,
    SCE_GXM_PARAMETER_TYPE_S16 = 6,
    SCE_GXM_PARAMETER_TYPE_U8 = 7,
    SCE_GXM_PARAMETER_TYPE_S8 = 8,
    SCE_GXM_PARAMETER_TYPE_AGGREGATE = 9
};

enum SceGxmParameterSemantic : uint8_t {
    SCE_GXM_PARAMETER_SEMANTIC_NONE = 0,
    SCE_GXM_PARAMETER_SEMANTIC_ATTR = 1,
    SCE_GXM_PARAMETER_SEMANTIC_BCOL = 2,
    SCE_GXM_PARAMETER_SEMANTIC_BINORMAL = 3,
    SCE_GXM_PARAMETER_SEMANTIC_BLENDINDICES = 4,
    SCE_GXM_PARAMETER_SEMANTIC_BLENDWEIGHT = 5,
    SCE_GXM_PARAMETER_SEMANTIC_COLOR = 6,
    SCE_GXM_PARAMETER_SEMANTIC_DIFFUSE = 7,
    SCE_GXM_PARAMETER_SEMANTIC_FOGCOORD = 8,
    SCE_GXM_PARAMETER_SEMANTIC_NORMAL = 9,
    SCE_GXM_PARAMETER_SEMANTIC_POINTSIZE = 10,
    SCE_GXM_PARAMETER_SEMANTIC_POSITION = 11,
    SCE_GXM_PARAMETER_SEMANTIC_SPECULAR = 12,
    SCE_GXM_PARAMETER_SEMANTIC_TANGENT = 13,
    SCE_GXM_PARAMETER_SEMANTIC_TEXCOORD = 14,
    SCE_GXM_PARAMETER_SEMANTIC_INDEX = 15,
    SCE_GXM_PARAMETER_SEMANTIC_INSTANCE = 16
};

enum SceGxmProgramType : uint8_t {
    Vertex = 0,
    Fragment = 1
};

enum SceGxmVertexProgramOutputs : int {
    _SCE_GXM_VERTEX_PROGRAM_OUTPUT_INVALID = 0,

    SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION = 1 << 0,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_FOG = 1 << 1,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0 = 1 << 2,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR1 = 1 << 3,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD0 = 1 << 4,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD1 = 1 << 5,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD2 = 1 << 6,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD3 = 1 << 7,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD4 = 1 << 8,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD5 = 1 << 9,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD6 = 1 << 10,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD7 = 1 << 11,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD8 = 1 << 12,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD9 = 1 << 13,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE = 1 << 14,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP0 = 1 << 15,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP1 = 1 << 16,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP2 = 1 << 17,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP3 = 1 << 18,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP4 = 1 << 19,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP5 = 1 << 20,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP6 = 1 << 21,
    SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP7 = 1 << 22,

    _SCE_GXM_VERTEX_PROGRAM_OUTPUT_LAST = 1 << 23
};

enum SceGxmFragmentProgramInputs : int {
    _SCE_GXM_FRAGMENT_PROGRAM_INPUT_NONE = 0,

    SCE_GXM_FRAGMENT_PROGRAM_INPUT_POSITION = 1 << 0,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_FOG = 1 << 1,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_COLOR0 = 1 << 2,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_COLOR1 = 1 << 3,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD0 = 1 << 4,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD1 = 1 << 5,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD2 = 1 << 6,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD3 = 1 << 7,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD4 = 1 << 8,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD5 = 1 << 9,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD6 = 1 << 10,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD7 = 1 << 11,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD8 = 1 << 12,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD9 = 1 << 13,
    SCE_GXM_FRAGMENT_PROGRAM_INPUT_SPRITECOORD = 1 << 14,

    _SCE_GXM_FRAGMENT_PROGRAM_INPUT_LAST = 1 << 15
};

enum SceGxmProgramFlags : uint32_t {
    SCE_GXM_PROGRAM_FLAG_FRAGMENT = 1u << 0,
    SCE_GXM_PROGRAM_FLAG_PER_INSTANCE_MODE = 1u << 1,
    SCE_GXM_PROGRAM_FLAG_DISCARD_USED = 1u << 3,
    SCE_GXM_PROGRAM_FLAG_DEPTH_USED = 1u << 4,
    SCE_GXM_PROGRAM_FLAG_SPRITECOORD_USED = 1u << 5,
    SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_USED = 1u << 6,
    SCE_GXM_PROGRAM_FLAG_FRAGCOLOR_USED = 1u << 7,
    SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_MSAA2X = 1u << 8,
    SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_MSAA4X = 1u << 9,
    SCE_GXM_PROGRAM_FLAG_BUFFER_STORE = 1u << 14,
    SCE_GXM_PROGRAM_FLAG_OUTPUT_UNDEFINED = 1u << 16,
    SCE_GXM_PROGRAM_FLAG_INDEX_USED = 1u << 17,
    SCE_GXM_PROGRAM_FLAG_INSTANCE_USED = 1u << 18
};

#define OFFSET_FUNCTION(type, name, field)                                                        \
    const type *name() const {                                                                    \
        return reinterpret_cast<const type *>(reinterpret_cast<const uint8_t *>(&field) + field); \
    }
#define OFFSET_FUNCTION_CHECKED(type, name, field)                                                                  \
    const type *name() const {                                                                                      \
        return reinterpret_cast<const type *>(field ? reinterpret_cast<const uint8_t *>(&field) + field : nullptr); \
    }

struct SceGxmProgramAttributeDescriptor {
    uint32_t attribute_info;
    uint32_t resource_index;
    uint32_t size;
    uint32_t component_info;
};
static_assert(sizeof(SceGxmProgramAttributeDescriptor) == 16, "Incorrect SceGxmProgramAttributeDescriptor size.");

#pragma pack(push, 1)
struct SceGxmProgramVertexVaryings {
    union {
        struct {
            uint64_t attrib_pa_regs;
            uint64_t untyped_pa_regs;
        };
        struct {
            uint8_t unk0[8];
            uint8_t fragment_output_start;
            uint8_t unk1;
            SceGxmParameterType output_param_type;
            uint8_t output_comp_count;
            uint16_t varyings_count;
            uint16_t pad0;
        };
    };

    uint32_t vertex_outputs1;
    uint32_t vertex_outputs2;
    uint32_t texcoord_pack_format;
    uint16_t semantic_index_offset;
    uint16_t semantic_instance_offset;

    OFFSET_FUNCTION_CHECKED(SceGxmProgramAttributeDescriptor, frag_attribute_descriptor, vertex_outputs1)
};
#pragma pack(pop)
static_assert(sizeof(SceGxmProgramVertexVaryings) == 32, "Incorrect SceGxmProgramVertexVaryings size.");

struct SceGxmDependentSampler {
    uint16_t resource_index_layout_offset;
    uint16_t sa_offset;
};
static_assert(sizeof(SceGxmDependentSampler) == 4, "Incorrect SceGxmDependentSampler size.");

struct SceGxmUniformBufferInfo {
    uint16_t reside_buffer;
    uint16_t ldst_base_offset;
    int32_t ldst_base_value;
};
static_assert(sizeof(SceGxmUniformBufferInfo) == 8, "Incorrect SceGxmUniformBufferInfo size.");

struct SceGxmProgramParameterContainer {
    uint16_t container_index;
    uint16_t unk02;
    uint16_t base_sa_offset;
    uint16_t size_in_f32;
};
static_assert(sizeof(SceGxmProgramParameterContainer) == 8, "Incorrect SceGxmProgramParameterContainer size.");

struct SceGxmProgramLiteral {
    uint32_t offset;
    float data;
};
static_assert(sizeof(SceGxmProgramLiteral) == 8, "Incorrect SceGxmProgramLiteral size.");

struct SceGxmProgramParameter {
    int32_t name_offset;

    struct {
        uint8_t category : 4;
        uint8_t type : 4;
        uint8_t component_count : 4;
        uint8_t container_index : 4;
    };

    uint8_t semantic;
    uint8_t semantic_index;
    uint32_t array_size;
    uint32_t resource_index;

    OFFSET_FUNCTION(char, name, name_offset)
};
static_assert(sizeof(SceGxmProgramParameter) == 16, "Incorrect SceGxmProgramParameter size.");

struct SceGxmProgram {
    uint32_t magic;

    uint8_t major_version;
    uint8_t minor_version;
    uint16_t sdk_version;

    uint32_t size;

    uint32_t binary_guid;
    uint32_t source_guid;

    uint32_t program_flags;
    uint32_t buffer_flags;
    uint32_t texunit_flags[2];

    uint32_t parameter_count;
    uint32_t parameters_offset;
    uint32_t varyings_offset;

    uint16_t primary_reg_count;
    uint16_t secondary_reg_count;
    uint32_t temp_reg_count1;
    uint16_t temp_reg_count2;

    uint16_t primary_program_phase_count;
    uint32_t primary_program_instr_count;
    uint32_t primary_program_offset;

    uint32_t secondary_program_instr_count;
    uint32_t secondary_program_offset;
    uint32_t secondary_program_offset_end;

    uint32_t scratch_buffer_count;
    uint32_t thread_buffer_count;
    uint32_t literal_buffer_count;

    uint32_t data_buffer_count;
    uint32_t texture_buffer_count;
    uint32_t default_uniform_buffer_count;

    uint32_t literal_buffer_data_offset;
    uint32_t compiler_version;

    uint32_t literals_count;
    uint32_t literals_offset;
    uint32_t uniform_buffer_count;
    uint32_t uniform_buffer_offset;

    uint32_t dependent_sampler_count;
    uint32_t dependent_sampler_offset;
    uint32_t texture_buffer_dependent_sampler_count;
    uint32_t texture_buffer_dependent_sampler_offset;
    uint32_t container_count;
    uint32_t container_offset;
    uint32_t sampler_query_info_offset;

    SceGxmProgramType get_type() const {
        return static_cast<SceGxmProgramType>(program_flags & SCE_GXM_PROGRAM_FLAG_FRAGMENT);
    }
    bool is_vertex() const {
        return get_type() == SceGxmProgramType::Vertex;
    }
    bool is_fragment() const {
        return get_type() == SceGxmProgramType::Fragment;
    }

    OFFSET_FUNCTION(uint64_t, primary_program_start, primary_program_offset)
    OFFSET_FUNCTION(uint64_t, secondary_program_start, secondary_program_offset)
    OFFSET_FUNCTION(uint64_t, secondary_program_end, secondary_program_offset_end)
    OFFSET_FUNCTION_CHECKED(SceGxmProgramParameter, program_parameters, parameters_offset)
    OFFSET_FUNCTION_CHECKED(SceGxmProgramVertexVaryings, vertex_varyings, varyings_offset)
    OFFSET_FUNCTION(uint8_t, literal_buffer_data, literal_buffer_data_offset)
    OFFSET_FUNCTION(SceGxmProgramLiteral, literals, literals_offset)
    OFFSET_FUNCTION(SceGxmUniformBufferInfo, uniform_buffer, uniform_buffer_offset)
    OFFSET_FUNCTION(SceGxmDependentSampler, dependent_sampler, dependent_sampler_offset)
    OFFSET_FUNCTION(SceGxmDependentSampler, texture_buffer_dependent_sampler, texture_buffer_dependent_sampler_offset)
    OFFSET_FUNCTION(SceGxmProgramParameterContainer, container, container_offset)
};
static_assert(sizeof(SceGxmProgram) == 156, "Incorrect SceGxmProgram header size.");

#undef OFFSET_FUNCTION
#undef OFFSET_FUNCTION_CHECKED
