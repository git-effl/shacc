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

#include "gxp_builder.h"

#include <util/types.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>

namespace shacc::backend {

namespace {

SceGxmParameterType map_param_type(frontend::Precision p) {
    switch (p) {
    case frontend::Precision::Float32: return SCE_GXM_PARAMETER_TYPE_F32;
    case frontend::Precision::Float16: return SCE_GXM_PARAMETER_TYPE_F16;
    case frontend::Precision::Fixed10: return SCE_GXM_PARAMETER_TYPE_C10;
    case frontend::Precision::Int32: return SCE_GXM_PARAMETER_TYPE_S32;
    case frontend::Precision::UInt32: return SCE_GXM_PARAMETER_TYPE_U32;
    case frontend::Precision::Bool: return SCE_GXM_PARAMETER_TYPE_U8;
    }
    return SCE_GXM_PARAMETER_TYPE_F32;
}

SceGxmParameterSemantic map_param_semantic(SceShaccCgParameterSemantic s) {
    switch (s) {
    case SCE_SHACCCG_PARAMETER_SEMANTIC_ATTR: return SCE_GXM_PARAMETER_SEMANTIC_ATTR;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_BCOL: return SCE_GXM_PARAMETER_SEMANTIC_BCOL;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_BINORMAL: return SCE_GXM_PARAMETER_SEMANTIC_BINORMAL;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_BLENDINDICES: return SCE_GXM_PARAMETER_SEMANTIC_BLENDINDICES;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_BLENDWEIGHT: return SCE_GXM_PARAMETER_SEMANTIC_BLENDWEIGHT;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_COLOR: return SCE_GXM_PARAMETER_SEMANTIC_COLOR;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_DIFFUSE: return SCE_GXM_PARAMETER_SEMANTIC_DIFFUSE;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_FOGCOORD: return SCE_GXM_PARAMETER_SEMANTIC_FOGCOORD;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_NORMAL: return SCE_GXM_PARAMETER_SEMANTIC_NORMAL;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_POINTSIZE: return SCE_GXM_PARAMETER_SEMANTIC_POINTSIZE;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_POSITION: return SCE_GXM_PARAMETER_SEMANTIC_POSITION;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_SPECULAR: return SCE_GXM_PARAMETER_SEMANTIC_SPECULAR;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_TANGENT: return SCE_GXM_PARAMETER_SEMANTIC_TANGENT;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD: return SCE_GXM_PARAMETER_SEMANTIC_TEXCOORD;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_INDEX: return SCE_GXM_PARAMETER_SEMANTIC_INDEX;
    case SCE_SHACCCG_PARAMETER_SEMANTIC_INSTANCE: return SCE_GXM_PARAMETER_SEMANTIC_INSTANCE;
    default: return SCE_GXM_PARAMETER_SEMANTIC_NONE;
    }
}

uint32_t encode_frag_attr_info(SceShaccCgParameterSemantic sem, uint32_t idx) {
    // Low nibble [3:0] and [15:12] encode texcoord / color / fog / pos per Vita3K gxp.cpp
    switch (sem) {
    case SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD: {
        uint32_t tc = idx & 0xFu;
        return (tc << 0) | (tc << 12);
    }
    case SCE_SHACCCG_PARAMETER_SEMANTIC_COLOR:
    case SCE_SHACCCG_PARAMETER_SEMANTIC_DIFFUSE:
    case SCE_SHACCCG_PARAMETER_SEMANTIC_SPECULAR:
        return 0xFu | ((idx == 0 ? 0xAu : 0xBu) << 12);
    case SCE_SHACCCG_PARAMETER_SEMANTIC_FOGCOORD:
    case SCE_SHACCCG_PARAMETER_SEMANTIC_FOG:
        return 0xFu | (0xCu << 12);
    case SCE_SHACCCG_PARAMETER_SEMANTIC_POSITION:
    case SCE_SHACCCG_PARAMETER_SEMANTIC_WPOS:
    case SCE_SHACCCG_PARAMETER_SEMANTIC_VPOS:
        return 0xFu | (0xDu << 12);
    default:
        return 0xF00Fu;
    }
}

class BinWriter {
public:
    std::vector<uint8_t> buf;

    size_t pos() const { return buf.size(); }

    void align(size_t a) {
        size_t target = shacc::util::align_up(buf.size(), a);
        if (target > buf.size()) {
            buf.resize(target, 0);
        }
    }

    size_t reserve(size_t bytes) {
        size_t p = buf.size();
        buf.resize(p + bytes, 0);
        return p;
    }

    template <typename T>
    size_t append(const T &val) {
        size_t p = buf.size();
        buf.resize(p + sizeof(T));
        std::memcpy(buf.data() + p, &val, sizeof(T));
        return p;
    }

    size_t append_cstr(const std::string &s) {
        size_t p = buf.size();
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back('\0');
        return p;
    }

    void patch_u32(size_t offset, uint32_t val) {
        std::memcpy(buf.data() + offset, &val, sizeof(val));
    }

    void patch_i32(size_t offset, int32_t val) {
        std::memcpy(buf.data() + offset, &val, sizeof(val));
    }

    template <typename T>
    void patch_struct(size_t offset, const T &val) {
        std::memcpy(buf.data() + offset, &val, sizeof(T));
    }
};

} // namespace

std::vector<uint8_t> GxpBuilder::build(
    const frontend::IrModule &ir,
    const CompiledShader &shader,
    uint32_t source_guid) {
    BinWriter w;

    // 1. Reserve SceGxmProgram header
    const size_t hdr_off = w.reserve(sizeof(SceGxmProgram));
    SceGxmProgram hdr{};
    std::memcpy(&hdr.magic, "GXP\0", 4);
    hdr.major_version = 1;
    hdr.minor_version = 4;
    hdr.sdk_version = 0x350;
    hdr.source_guid = source_guid;
    hdr.compiler_version = (0x0350u << 4);

    if (ir.profile == SCE_SHACCCG_PROFILE_FP) {
        hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_FRAGMENT;
        if (ir.uses_discard) hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_DISCARD_USED;
        if (ir.uses_depth) hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_DEPTH_USED;
        if (ir.uses_frag_color) hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_FRAGCOLOR_USED;
        if (ir.uses_sprite_coord) hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_SPRITECOORD_USED;
        if (ir.uses_native_color) hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_USED;
    }

    hdr.primary_reg_count = shader.primary_reg_count;
    hdr.secondary_reg_count = shader.secondary_reg_count;
    hdr.temp_reg_count1 = shader.temp_reg_count;
    hdr.temp_reg_count2 = 0;
    hdr.primary_program_phase_count = 1;

    // Texture unit flags (4 bits per unit, 0x1 = non-dependent, 0x2 = dependent)
    for (const auto &smp : ir.samplers) {
        if (smp.resource_index < 16) {
            uint32_t word = smp.resource_index / 8;
            uint32_t shift = (smp.resource_index % 8) * 4;
            uint32_t flag = smp.is_dependent ? 0x2u : 0x1u;
            hdr.texunit_flags[word] |= (flag << shift);
        }
    }

    // Buffer flags: 2 bits per buffer (0..13 = BUFFER0..13, 14 = DEFAULT); 0x1 = loaded into SA registers
    for (uint32_t b = 0; b < 15u; ++b) {
        if (ir.total_buffer_f32[b] > 0) {
            hdr.buffer_flags |= (0x1u << (b * 2u));
        }
    }
    hdr.default_uniform_buffer_count = ir.total_buffer_f32[SCE_GXM_DEFAULT_UNIFORM_BUFFER];
    hdr.data_buffer_count = 2u;
    if (!ir.samplers.empty()) {
        hdr.texture_buffer_count = static_cast<uint32_t>(ir.samplers.size()) * 4u;
    }
    if (!shader.literals.empty()) {
        hdr.literal_buffer_count = static_cast<uint32_t>(shader.literals.size());
    }

    // 2. Primary program USSE instructions (8-byte aligned)
    w.align(8);
    const size_t primary_off = w.pos();
    for (uint64_t inst : shader.primary_instrs) {
        w.append(inst);
    }
    hdr.primary_program_instr_count = static_cast<uint32_t>(shader.primary_instrs.size());
    hdr.primary_program_offset = static_cast<uint32_t>(primary_off - offsetof(SceGxmProgram, primary_program_offset));

    // 3. Secondary program USSE instructions (8-byte aligned)
    w.align(8);
    const size_t secondary_off = w.pos();
    for (uint64_t inst : shader.secondary_instrs) {
        w.append(inst);
    }
    const size_t secondary_end_off = w.pos();
    hdr.secondary_program_instr_count = static_cast<uint32_t>(shader.secondary_instrs.size());
    if (!shader.secondary_instrs.empty()) {
        hdr.secondary_program_offset = static_cast<uint32_t>(secondary_off - offsetof(SceGxmProgram, secondary_program_offset));
        hdr.secondary_program_offset_end = static_cast<uint32_t>(secondary_end_off - offsetof(SceGxmProgram, secondary_program_offset_end));
    } else {
        // Ensures secondary_program_offset == secondary_program_offset_end + 4 so is_secondary_program_available() is false
        hdr.secondary_program_offset = static_cast<uint32_t>(secondary_off - offsetof(SceGxmProgram, secondary_program_offset));
        hdr.secondary_program_offset_end = static_cast<uint32_t>(secondary_off - offsetof(SceGxmProgram, secondary_program_offset_end) - 4);
    }

    // 4. Vertex varyings / Fragment attribute descriptors
    w.align(4);
    const size_t varyings_off = w.pos();
    SceGxmProgramVertexVaryings vv{};
    if (ir.profile == SCE_SHACCCG_PROFILE_VP) {
        uint64_t pa_mask = 0;
        for (const auto &in : ir.inputs) {
            if (in.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_INDEX) {
                hdr.program_flags |= SCE_GXM_PROGRAM_FLAG_INDEX_USED;
                vv.semantic_index_offset = static_cast<uint16_t>(in.pa_offset);
            } else if (in.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_INSTANCE) {
                hdr.program_flags |= (SCE_GXM_PROGRAM_FLAG_INSTANCE_USED | SCE_GXM_PROGRAM_FLAG_PER_INSTANCE_MODE);
                vv.semantic_instance_offset = static_cast<uint16_t>(in.pa_offset);
            }
            for (uint8_t c = 0; c < in.comp_count; ++c) {
                uint32_t bit = in.pa_offset + c;
                if (bit < 64) {
                    pa_mask |= (1ULL << bit);
                }
            }
        }
        vv.attrib_pa_regs = pa_mask;
        vv.untyped_pa_regs = pa_mask;

        uint32_t vo1 = 0;
        uint32_t vo2 = 0;
        uint32_t pack_fmt = 0;
        for (const auto &ov : ir.outputs) {
            if (ov.is_clip) {
                vo1 |= (1u << (ov.clip_index & 7u));
            } else if (ov.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_COLOR) {
                vo1 |= (ov.semantic_index == 0) ? 0x800u : 0x400u;
            } else if (ov.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_FOGCOORD ||
                       ov.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_FOG) {
                vo1 |= 0x200u;
            } else if (ov.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_POINTSIZE) {
                vo1 |= 0x100u;
            } else if (ov.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD && ov.semantic_index < 10) {
                uint32_t comp_bits = std::min<uint32_t>(ov.comp_count, 4u);
                vo2 |= (comp_bits << (ov.semantic_index * 3u));
                if (ov.prec == frontend::Precision::Float16) {
                    pack_fmt |= (1u << ov.semantic_index);
                }
            }
        }
        vv.vertex_outputs1 = vo1;
        vv.vertex_outputs2 = vo2;
        vv.texcoord_pack_format = pack_fmt;
        w.append(vv);
    } else {
        vv.output_param_type = (ir.uses_depth && !ir.uses_frag_color)
                                   ? SCE_GXM_PARAMETER_TYPE_F32
                                   : SCE_GXM_PARAMETER_TYPE_F16;
        vv.output_comp_count = ir.outputs.empty() ? 4 : ir.outputs[0].comp_count;
        vv.varyings_count = static_cast<uint16_t>(ir.inputs.size());
        uint32_t frag_pack_fmt = 0;
        for (const auto &in : ir.inputs) {
            if (in.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD && in.semantic_index < 10 && in.is_half) {
                frag_pack_fmt |= (1u << in.semantic_index);
            }
        }
        vv.texcoord_pack_format = frag_pack_fmt;
        const size_t vv_pos = w.append(vv);
        if (!ir.inputs.empty()) {
            const size_t desc_pos = w.pos();
            uint32_t rel_to_vo1 = static_cast<uint32_t>(desc_pos - (vv_pos + offsetof(SceGxmProgramVertexVaryings, vertex_outputs1)));
            w.patch_u32(vv_pos + offsetof(SceGxmProgramVertexVaryings, vertex_outputs1), rel_to_vo1);
            for (const auto &in : ir.inputs) {
                SceGxmProgramAttributeDescriptor desc{};
                if (in.is_sprite_coord) {
                    desc.attribute_info = 0x40000400u;
                    desc.resource_index = 0u;
                } else {
                    desc.attribute_info = encode_frag_attr_info(in.semantic, in.semantic_index);
                    desc.resource_index = (in.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD)
                                              ? (in.semantic_index & 0xFu)
                                              : 0u;
                }
                desc.size = in.comp_count;
                desc.component_info = (static_cast<uint32_t>(map_param_type(in.prec)) & 0xFu) |
                                      ((static_cast<uint32_t>(in.comp_count) & 0xFu) << 4);
                w.append(desc);
            }
        }
    }
    hdr.varyings_offset = static_cast<uint32_t>(varyings_off - offsetof(SceGxmProgram, varyings_offset));

    // 5. Containers
    w.align(4);
    std::vector<SceGxmProgramParameterContainer> containers;
    for (uint16_t b = 0; b < 15u; ++b) {
        if (ir.total_buffer_f32[b] > 0) {
            SceGxmProgramParameterContainer c{};
            c.container_index = b;
            c.base_sa_offset = static_cast<uint16_t>(shader.buffer_sa_base[b]);
            c.size_in_f32 = static_cast<uint16_t>(ir.total_buffer_f32[b]);
            containers.push_back(c);
        }
    }
    if (!ir.samplers.empty()) {
        SceGxmProgramParameterContainer c{};
        c.container_index = SCE_GXM_TEXTURE_BUFFER;
        c.base_sa_offset = static_cast<uint16_t>(shader.texture_sa_base);
        c.size_in_f32 = static_cast<uint16_t>(ir.samplers.size() * 4);
        containers.push_back(c);
    }
    if (!shader.literals.empty()) {
        SceGxmProgramParameterContainer c{};
        c.container_index = SCE_GXM_LITERAL_BUFFER;
        c.base_sa_offset = static_cast<uint16_t>(shader.literal_sa_base);
        c.size_in_f32 = static_cast<uint16_t>(shader.literals.size());
        containers.push_back(c);
    }
    {
        SceGxmProgramParameterContainer c{};
        c.container_index = SCE_GXM_DATA_BUFFER;
        c.base_sa_offset = static_cast<uint16_t>(shader.data_sa_base);
        c.size_in_f32 = 2u;
        containers.push_back(c);
    }

    const size_t container_off = w.pos();
    for (const auto &c : containers) {
        w.append(c);
    }
    hdr.container_count = static_cast<uint32_t>(containers.size());
    hdr.container_offset = containers.empty() ? 0 : static_cast<uint32_t>(container_off - offsetof(SceGxmProgram, container_offset));

    // 6. Literals table
    w.align(4);
    const size_t lit_off = w.pos();
    for (const auto &lit : shader.literals) {
        SceGxmProgramLiteral gl{};
        gl.offset = lit.sa_offset;
        gl.data = lit.value;
        w.append(gl);
    }
    hdr.literals_count = static_cast<uint32_t>(shader.literals.size());
    hdr.literals_offset = shader.literals.empty() ? 0 : static_cast<uint32_t>(lit_off - offsetof(SceGxmProgram, literals_offset));
    hdr.literal_buffer_data_offset = shader.literals.empty() ? 0 : static_cast<uint32_t>(lit_off - offsetof(SceGxmProgram, literal_buffer_data_offset));

    // 7. Dependent samplers
    w.align(4);
    const size_t dep_off = w.pos();
    uint32_t dep_count = 0;
    for (size_t i = 0; i < ir.samplers.size(); ++i) {
        if (ir.samplers[i].is_dependent) {
            SceGxmDependentSampler ds{};
            ds.resource_index_layout_offset = static_cast<uint16_t>(ir.samplers[i].resource_index * 4u);
            ds.sa_offset = static_cast<uint16_t>(shader.texture_sa_base + i * 4u);
            w.append(ds);
            ++dep_count;
        }
    }
    hdr.dependent_sampler_count = dep_count;
    hdr.dependent_sampler_offset = (dep_count == 0) ? 0 : static_cast<uint32_t>(dep_off - offsetof(SceGxmProgram, dependent_sampler_offset));

    // 8. Program parameters + name strings
    struct ParamBuild {
        SceGxmProgramParameter param;
        std::string name;
    };
    std::vector<ParamBuild> params;
    if (ir.profile == SCE_SHACCCG_PROFILE_VP) {
        for (const auto &in : ir.inputs) {
            ParamBuild pb{};
            pb.param.category = SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE;
            pb.param.type = map_param_type(in.prec);
            pb.param.component_count = in.comp_count;
            pb.param.container_index = 0;
            pb.param.semantic = map_param_semantic(in.semantic);
            pb.param.semantic_index = static_cast<uint8_t>(in.semantic_index);
            pb.param.array_size = 1;
            pb.param.resource_index = in.resource_index;
            pb.name = in.name;
            params.push_back(std::move(pb));
        }
    }
    for (const auto &u : ir.uniforms) {
        ParamBuild pb{};
        pb.param.category = SCE_GXM_PARAMETER_CATEGORY_UNIFORM;
        pb.param.type = map_param_type(u.prec);
        pb.param.component_count = static_cast<uint8_t>(u.component_count);
        pb.param.container_index = static_cast<uint8_t>(u.container_index);
        pb.param.semantic = SCE_GXM_PARAMETER_SEMANTIC_NONE;
        pb.param.semantic_index = 0;
        pb.param.array_size = u.array_size;
        pb.param.resource_index = u.resource_index;
        pb.name = u.name;
        params.push_back(std::move(pb));
    }
    for (const auto &s : ir.samplers) {
        ParamBuild pb{};
        pb.param.category = SCE_GXM_PARAMETER_CATEGORY_SAMPLER;
        pb.param.type = SCE_GXM_PARAMETER_TYPE_F32;
        pb.param.component_count = 4;
        pb.param.container_index = SCE_GXM_TEXTURE_BUFFER;
        pb.param.semantic = SCE_GXM_PARAMETER_SEMANTIC_NONE;
        pb.param.semantic_index = s.is_cube ? (1u << 4) : 0u;
        pb.param.array_size = 1;
        pb.param.resource_index = s.resource_index;
        pb.name = s.name;
        params.push_back(std::move(pb));
    }

    w.align(4);
    const size_t params_off = w.pos();
    std::vector<size_t> param_offsets;
    param_offsets.reserve(params.size());
    for (const auto &pb : params) {
        param_offsets.push_back(w.append(pb.param));
    }
    for (size_t i = 0; i < params.size(); ++i) {
        size_t str_off = w.append_cstr(params[i].name);
        int32_t rel = static_cast<int32_t>(str_off - (param_offsets[i] + offsetof(SceGxmProgramParameter, name_offset)));
        w.patch_i32(param_offsets[i] + offsetof(SceGxmProgramParameter, name_offset), rel);
    }
    hdr.parameter_count = static_cast<uint32_t>(params.size());
    hdr.parameters_offset = params.empty() ? 0 : static_cast<uint32_t>(params_off - offsetof(SceGxmProgram, parameters_offset));

    // Finalize size and binary GUID
    hdr.size = static_cast<uint32_t>(w.pos());
    w.patch_struct(hdr_off, hdr);
    hdr.binary_guid = shacc::util::fnv1a_32(w.buf.data(), w.buf.size());
    w.patch_struct(hdr_off, hdr);

    return w.buf;
}

} // namespace shacc::backend
