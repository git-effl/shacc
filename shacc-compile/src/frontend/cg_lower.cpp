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

#include "cg_lower.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace shacc::frontend {

namespace {

bool parse_type_name(const std::string &name, TypeSpec &out) {
    struct Pfx { const char *name; BaseKind kind; };
    static const Pfx pfxs[] = {
        {"float", BaseKind::Float},
        {"double", BaseKind::Float},
        {"half", BaseKind::Half},
        {"fixed", BaseKind::Fixed},
        {"int", BaseKind::Int},
        {"uint", BaseKind::UInt},
        {"short", BaseKind::Int},
        {"ushort", BaseKind::UInt},
        {"char", BaseKind::Int},
        {"uchar", BaseKind::UInt},
        {"bool", BaseKind::Bool},
    };
    for (const auto &p : pfxs) {
        size_t plen = std::char_traits<char>::length(p.name);
        if (name.rfind(p.name, 0) != 0) {
            continue;
        }
        std::string suf = name.substr(plen);
        if (suf.empty()) {
            out = TypeSpec{p.kind, 1, 1, 0, {}};
            return true;
        }
        if (suf.size() == 1 && suf[0] >= '1' && suf[0] <= '4') {
            out = TypeSpec{p.kind, 1, static_cast<uint8_t>(suf[0] - '0'), 0, {}};
            return true;
        }
        if (suf.size() == 3 && suf[0] >= '1' && suf[0] <= '4' && suf[1] == 'x' && suf[2] >= '1' && suf[2] <= '4') {
            out = TypeSpec{p.kind, static_cast<uint8_t>(suf[0] - '0'), static_cast<uint8_t>(suf[2] - '0'), 0, {}};
            return true;
        }
    }
    return false;
}

std::string to_lower_str(std::string s) {
    for (char &c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

} // namespace

void Lowerer::error(const SourceLoc &loc, const std::string &msg) {
    Diagnostic d;
    d.level = SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR;
    d.code = 3000;
    d.loc = loc;
    d.message = msg;
    diagnostics_.push_back(std::move(d));
    has_errors_ = true;
}

uint32_t Lowerer::new_vreg() {
    return ir_.num_vregs++;
}

uint32_t Lowerer::new_label() {
    return ir_.num_labels++;
}

void Lowerer::push_scope() {
    scopes_.emplace_back();
}

void Lowerer::pop_scope() {
    if (!scopes_.empty()) {
        scopes_.pop_back();
    }
}

void Lowerer::bind_var(const std::string &name, VarSlot slot) {
    if (scopes_.empty()) {
        push_scope();
    }
    scopes_.back()[name] = std::move(slot);
}

Lowerer::VarSlot *Lowerer::lookup_var(const std::string &name) {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto f = it->find(name);
        if (f != it->end()) {
            return &f->second;
        }
    }
    return nullptr;
}

Precision Lowerer::prec_for(const TypeSpec &t) const {
    switch (t.base) {
    case BaseKind::Half: return Precision::Float16;
    case BaseKind::Fixed: return Precision::Fixed10;
    case BaseKind::Int: return Precision::Int32;
    case BaseKind::UInt: return Precision::UInt32;
    case BaseKind::Bool: return Precision::Bool;
    default: return Precision::Float32;
    }
}

Precision Lowerer::combine_prec(Precision a, Precision b) const {
    if (a == Precision::Float32 || b == Precision::Float32) {
        return Precision::Float32;
    }
    if (a == Precision::Float16 || b == Precision::Float16) {
        return Precision::Float16;
    }
    return a;
}

SceShaccCgParameterBaseType Lowerer::base_type_for(const TypeSpec &t) const {
    switch (t.base) {
    case BaseKind::Void: return SCE_SHACCCG_BASE_TYPE_VOID;
    case BaseKind::Bool: return SCE_SHACCCG_BASE_TYPE_BOOL;
    case BaseKind::Int: return SCE_SHACCCG_BASE_TYPE_INT;
    case BaseKind::UInt: return SCE_SHACCCG_BASE_TYPE_UINT;
    case BaseKind::Float: return SCE_SHACCCG_BASE_TYPE_FLOAT;
    case BaseKind::Half: return SCE_SHACCCG_BASE_TYPE_HALF;
    case BaseKind::Fixed: return SCE_SHACCCG_BASE_TYPE_FIXED;
    case BaseKind::Sampler1D: return SCE_SHACCCG_BASE_TYPE_SAMPLER1D;
    case BaseKind::Sampler2D: return SCE_SHACCCG_BASE_TYPE_SAMPLER2D;
    case BaseKind::Sampler3D: return SCE_SHACCCG_BASE_TYPE_SAMPLER3D;
    case BaseKind::SamplerCube: return SCE_SHACCCG_BASE_TYPE_SAMPLERCUBE;
    case BaseKind::Struct: return SCE_SHACCCG_BASE_TYPE_STRUCT;
    }
    return SCE_SHACCCG_BASE_TYPE_FLOAT;
}

Lowerer::VarSlot Lowerer::create_local_slot(const std::string &name, const TypeSpec &type) {
    VarSlot slot;
    slot.kind = VarSlot::Kind::Local;
    slot.type = type;

    if (type.is_struct() && ast_) {
        slot.kind = VarSlot::Kind::StructLocal;
        auto it = ast_->struct_lookup.find(type.struct_name);
        if (it != ast_->struct_lookup.end()) {
            const StructDecl &sd = ast_->structs[it->second];
            for (const auto &f : sd.fields) {
                slot.struct_fields[f.name] = create_local_slot(name + "." + f.name, f.type);
            }
        }
        return slot;
    }

    if (type.array_size > 0) {
        if (type.is_matrix()) {
            slot.array_matrix_vregs.resize(type.array_size);
            for (uint32_t i = 0; i < type.array_size; ++i) {
                slot.array_matrix_vregs[i].resize(type.rows);
                for (uint8_t r = 0; r < type.rows; ++r) {
                    slot.array_matrix_vregs[i][r] = new_vreg();
                }
            }
            slot.matrix_vregs = slot.array_matrix_vregs[0];
            slot.vreg = slot.matrix_vregs[0];
            return slot;
        }
        slot.array_vregs.resize(type.array_size);
        for (uint32_t i = 0; i < type.array_size; ++i) {
            slot.array_vregs[i] = new_vreg();
        }
        slot.vreg = slot.array_vregs[0];
        return slot;
    }

    if (type.is_matrix()) {
        slot.matrix_vregs.resize(type.rows);
        for (uint8_t r = 0; r < type.rows; ++r) {
            slot.matrix_vregs[r] = new_vreg();
        }
        slot.vreg = slot.matrix_vregs[0];
        return slot;
    }

    slot.vreg = new_vreg();
    return slot;
}

Lowerer::VarSlot Lowerer::create_input_slot(const std::string &name, const TypeSpec &type, const SemanticInfo &sem) {
    VarSlot slot;
    slot.type = type;

    if (type.is_struct() && ast_) {
        slot.kind = VarSlot::Kind::StructLocal;
        auto it = ast_->struct_lookup.find(type.struct_name);
        if (it != ast_->struct_lookup.end()) {
            const StructDecl &sd = ast_->structs[it->second];
            for (const auto &f : sd.fields) {
                slot.struct_fields[f.name] = create_input_slot(name + "." + f.name, f.type, f.semantic);
            }
        }
        return slot;
    }

    slot.kind = VarSlot::Kind::Input;
    slot.vreg = new_vreg();
    slot.io_index = static_cast<uint32_t>(ir_.inputs.size());

    IrInputVar iv;
    iv.name = name;
    iv.semantic = sem.semantic;
    iv.semantic_index = sem.index;
    ir_.total_pa_regs = (ir_.total_pa_regs + 1u) & ~1u;
    iv.pa_offset = ir_.total_pa_regs;
    iv.comp_count = type.cols > 0 ? type.cols : 4;
    iv.prec = (sem.is_half || type.base == BaseKind::Half) ? Precision::Float16 : prec_for(type);
    iv.is_fragment_varying = (ir_.profile == SCE_SHACCCG_PROFILE_FP);
    iv.resource_index = ir_.total_pa_regs;
    iv.is_sprite_coord = sem.is_sprite_coord;
    iv.is_half = sem.is_half || (type.base == BaseKind::Half);
    if (sem.is_sprite_coord && ir_.profile == SCE_SHACCCG_PROFILE_FP) {
        ir_.uses_sprite_coord = true;
    }
    ir_.total_pa_regs += iv.comp_count;
    ir_.inputs.push_back(iv);

    IrInstr load;
    load.op = IrOp::LoadInput;
    load.dst = slot.vreg;
    load.dst_mask = static_cast<uint8_t>((1u << iv.comp_count) - 1u);
    load.comp_count = iv.comp_count;
    load.prec = iv.prec;
    load.imm_index = slot.io_index;
    ir_.instrs.push_back(load);

    return slot;
}

Lowerer::VarSlot Lowerer::create_output_slot(const std::string &name, const TypeSpec &type, const SemanticInfo &sem) {
    VarSlot slot;
    slot.type = type;

    if (type.is_struct() && ast_) {
        slot.kind = VarSlot::Kind::StructLocal;
        auto it = ast_->struct_lookup.find(type.struct_name);
        if (it != ast_->struct_lookup.end()) {
            const StructDecl &sd = ast_->structs[it->second];
            for (const auto &f : sd.fields) {
                slot.struct_fields[f.name] = create_output_slot(name + "." + f.name, f.type, f.semantic);
            }
        }
        return slot;
    }

    auto alloc_single_output = [&](const std::string &oname, uint32_t elem_idx, uint32_t &out_vreg, uint32_t &out_io_idx) {
        out_vreg = new_vreg();
        out_io_idx = static_cast<uint32_t>(ir_.outputs.size());

        IrOutputVar ov;
        ov.name = oname;
        ov.semantic = sem.semantic;
        ov.semantic_index = sem.index + elem_idx;
        ov.comp_count = type.cols > 0 ? type.cols : 4;
        ov.prec = (sem.is_half || type.base == BaseKind::Half) ? Precision::Float16 : prec_for(type);
        ov.is_clip = sem.is_clip;
        ov.clip_index = sem.index + elem_idx;
        if (ir_.profile == SCE_SHACCCG_PROFILE_VP) {
            if (sem.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_POSITION && !sem.is_clip) {
                ov.out_offset = 0;
            } else {
                uint32_t next_off = 4;
                for (const auto &existing : ir_.outputs) {
                    if (!(existing.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_POSITION && !existing.is_clip)) {
                        uint32_t aligned = (static_cast<uint32_t>(existing.comp_count) + 3u) & ~3u;
                        next_off = std::max(next_off, existing.out_offset + std::max<uint32_t>(4u, aligned));
                    }
                }
                ov.out_offset = next_off;
            }
        } else {
            ov.out_offset = 0;
        }

        if (ir_.profile == SCE_SHACCCG_PROFILE_FP) {
            if (sem.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_DEPTH) {
                ir_.uses_depth = true;
            } else {
                ir_.uses_frag_color = true;
            }
        }

        ir_.outputs.push_back(ov);
    };

    slot.kind = VarSlot::Kind::Output;
    if (type.array_size > 0) {
        slot.array_vregs.resize(type.array_size);
        slot.array_io_indices.resize(type.array_size);
        for (uint32_t i = 0; i < type.array_size; ++i) {
            alloc_single_output(name + "[" + std::to_string(i) + "]", i, slot.array_vregs[i], slot.array_io_indices[i]);
        }
        slot.vreg = slot.array_vregs[0];
        slot.io_index = slot.array_io_indices[0];
    } else {
        alloc_single_output(name, 0, slot.vreg, slot.io_index);
    }
    return slot;
}

Lowerer::VarSlot Lowerer::create_uniform_slot(const std::string &name, const TypeSpec &type, const SemanticInfo &sem, uint32_t container_idx) {
    (void)sem;
    VarSlot slot;
    slot.kind = VarSlot::Kind::Uniform;
    slot.type = type;

    if (type.is_struct() && ast_) {
        slot.kind = VarSlot::Kind::StructLocal;
        auto it = ast_->struct_lookup.find(type.struct_name);
        if (it != ast_->struct_lookup.end()) {
            const StructDecl &sd = ast_->structs[it->second];
            for (const auto &f : sd.fields) {
                slot.struct_fields[f.name] = create_uniform_slot(name + "." + f.name, f.type, f.semantic, container_idx);
            }
        }
        return slot;
    }

    uint32_t cidx = (container_idx < 15u) ? container_idx : 14u;
    uint32_t arr_count = (type.array_size > 0) ? type.array_size : 1;
    uint32_t base_res = ir_.total_buffer_f32[cidx];
    uint32_t f32_per_elem = static_cast<uint32_t>(type.rows) * static_cast<uint32_t>(type.cols);

    IrUniformVar uv;
    uv.name = name;
    uv.container_index = cidx;
    uv.resource_index = base_res;
    uv.component_count = type.cols;
    uv.array_size = arr_count;
    uv.prec = prec_for(type);
    uv.is_buffer_member = (cidx < 14u);
    slot.io_index = static_cast<uint32_t>(ir_.uniforms.size());
    ir_.uniforms.push_back(uv);
    ir_.total_buffer_f32[cidx] += f32_per_elem * arr_count;

    if (type.array_size > 0 && type.is_matrix()) {
        slot.array_matrix_vregs.resize(arr_count);
        for (uint32_t a = 0; a < arr_count; ++a) {
            slot.array_matrix_vregs[a].resize(type.rows);
            for (uint8_t r = 0; r < type.rows; ++r) {
                uint32_t vr = new_vreg();
                slot.array_matrix_vregs[a][r] = vr;
                IrInstr ld;
                ld.op = IrOp::LoadUniform;
                ld.dst = vr;
                ld.dst_mask = static_cast<uint8_t>((1u << type.cols) - 1u);
                ld.comp_count = type.cols;
                ld.prec = uv.prec;
                ld.imm_index = slot.io_index;
                ld.imm_offset = a * f32_per_elem + static_cast<uint32_t>(r) * type.cols;
                ir_.instrs.push_back(ld);
            }
        }
        slot.matrix_vregs = slot.array_matrix_vregs[0];
        slot.vreg = slot.matrix_vregs[0];
    } else if (type.is_matrix()) {
        slot.matrix_vregs.resize(type.rows);
        for (uint8_t r = 0; r < type.rows; ++r) {
            uint32_t vr = new_vreg();
            slot.matrix_vregs[r] = vr;
            IrInstr ld;
            ld.op = IrOp::LoadUniform;
            ld.dst = vr;
            ld.dst_mask = static_cast<uint8_t>((1u << type.cols) - 1u);
            ld.comp_count = type.cols;
            ld.prec = uv.prec;
            ld.imm_index = slot.io_index;
            ld.imm_offset = static_cast<uint32_t>(r) * type.cols;
            ir_.instrs.push_back(ld);
        }
        slot.vreg = slot.matrix_vregs[0];
    } else if (type.array_size > 0) {
        slot.array_vregs.resize(arr_count);
        for (uint32_t a = 0; a < arr_count; ++a) {
            uint32_t vr = new_vreg();
            slot.array_vregs[a] = vr;
            IrInstr ld;
            ld.op = IrOp::LoadUniform;
            ld.dst = vr;
            ld.dst_mask = static_cast<uint8_t>((1u << type.cols) - 1u);
            ld.comp_count = type.cols;
            ld.prec = uv.prec;
            ld.imm_index = slot.io_index;
            ld.imm_offset = a * f32_per_elem;
            ir_.instrs.push_back(ld);
        }
        slot.vreg = slot.array_vregs[0];
    } else {
        slot.vreg = new_vreg();
        IrInstr ld;
        ld.op = IrOp::LoadUniform;
        ld.dst = slot.vreg;
        ld.dst_mask = static_cast<uint8_t>((1u << type.cols) - 1u);
        ld.comp_count = type.cols;
        ld.prec = uv.prec;
        ld.imm_index = slot.io_index;
        ld.imm_offset = 0;
        ir_.instrs.push_back(ld);
    }

    return slot;
}

Lowerer::VarSlot Lowerer::create_sampler_slot(const std::string &name, BaseKind sampler_kind, uint32_t array_size, const SemanticInfo &sem) {
    VarSlot slot;
    slot.kind = VarSlot::Kind::Sampler;
    slot.type.base = sampler_kind;
    slot.type.array_size = array_size;
    bool is_cube = (sampler_kind == BaseKind::SamplerCube);
    uint32_t count = (array_size > 0) ? array_size : 1u;
    uint32_t base_unit = (sem.register_index >= 0) ? static_cast<uint32_t>(sem.register_index)
                                                   : static_cast<uint32_t>(ir_.samplers.size());
    slot.sampler_indices.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t idx = static_cast<uint32_t>(ir_.samplers.size());
        slot.sampler_indices[i] = idx;
        IrSamplerVar sv;
        sv.name = (array_size > 0) ? (name + "[" + std::to_string(i) + "]") : name;
        sv.resource_index = base_unit + i;
        sv.is_cube = is_cube;
        ir_.samplers.push_back(sv);
    }
    slot.io_index = slot.sampler_indices[0];
    return slot;
}

IrReflectParam Lowerer::build_reflect_param(
    const std::string &name,
    const TypeSpec &type,
    SceShaccCgParameterDirection dir,
    SceShaccCgParameterVariability var,
    const SemanticInfo &sem,
    uint32_t res_index,
    uint32_t container_idx) {
    IrReflectParam rp;
    rp.name = name;
    rp.direction = dir;
    rp.variability = var;
    rp.semantic = sem.semantic;
    rp.semantic_index = sem.index;
    rp.resource_index = res_index;
    rp.buffer_index = container_idx;
    rp.container_index = container_idx;
    rp.array_size = type.array_size;
    rp.base_type = base_type_for(type);
    rp.rows = type.rows;
    rp.cols = type.cols;
    rp.vector_width = type.cols;
    rp.referenced = true;
    rp.reg_format = (var == SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING);

    if (type.array_size > 0) {
        rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_ARRAY;
    } else if (type.is_sampler()) {
        rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_SAMPLER;
        rp.variability = SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM;
    } else if (type.is_struct()) {
        rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_STRUCT;
        rp.user_type = type.struct_name;
        if (ast_) {
            auto it = ast_->struct_lookup.find(type.struct_name);
            if (it != ast_->struct_lookup.end()) {
                uint32_t child_res = res_index;
                for (const auto &f : ast_->structs[it->second].fields) {
                    rp.children.push_back(build_reflect_param(
                        f.name, f.type, dir, var, f.semantic, child_res, container_idx));
                    child_res += f.type.total_components() * (f.type.array_size ? f.type.array_size : 1);
                }
            }
        }
    } else if (type.is_matrix()) {
        rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_MATRIX;
        rp.mem_layout = SCE_SHACCCG_PARAMETER_MEMLAYOUT_COLUMN_MAJOR;
    } else if (type.is_vector()) {
        rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_VECTOR;
    } else {
        rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_SCALAR;
    }

    return rp;
}

void Lowerer::flush_output_slot(const VarSlot &slot) {
    if (slot.kind == VarSlot::Kind::StructLocal) {
        for (const auto &kv : slot.struct_fields) {
            flush_output_slot(kv.second);
        }
        return;
    }
    if (slot.kind == VarSlot::Kind::Output) {
        if (!slot.array_vregs.empty() && !slot.array_io_indices.empty()) {
            size_t n = std::min(slot.array_vregs.size(), slot.array_io_indices.size());
            for (size_t i = 0; i < n; ++i) {
                uint32_t io_idx = slot.array_io_indices[i];
                const auto &ov = ir_.outputs[io_idx];
                IrInstr st;
                st.op = IrOp::StoreOutput;
                st.src0 = slot.array_vregs[i];
                st.dst_mask = static_cast<uint8_t>((1u << ov.comp_count) - 1u);
                st.comp_count = ov.comp_count;
                st.prec = ov.prec;
                st.imm_index = io_idx;
                ir_.instrs.push_back(st);
            }
            return;
        }
        const auto &ov = ir_.outputs[slot.io_index];
        IrInstr st;
        st.op = IrOp::StoreOutput;
        st.src0 = slot.vreg;
        st.dst_mask = static_cast<uint8_t>((1u << ov.comp_count) - 1u);
        st.comp_count = ov.comp_count;
        st.prec = ov.prec;
        st.imm_index = slot.io_index;
        ir_.instrs.push_back(st);
    }
}

Lowerer::Value Lowerer::read_slot(const VarSlot &slot) {
    Value v;
    v.type = slot.type;
    v.prec = prec_for(slot.type);
    v.vreg = slot.vreg;
    v.has_const_int = slot.has_const_int;
    v.const_int_val = slot.const_int_val;
    if (slot.kind == VarSlot::Kind::StructLocal) {
        v.struct_fields = std::make_shared<std::unordered_map<std::string, Value>>();
        for (const auto &kv : slot.struct_fields) {
            (*v.struct_fields)[kv.first] = read_slot(kv.second);
        }
        return v;
    }
    if (slot.kind == VarSlot::Kind::Sampler) {
        v.sampler_index = static_cast<int32_t>(slot.io_index);
        v.is_cube_sampler = (slot.type.base == BaseKind::SamplerCube);
    }
    if (slot.type.is_matrix()) {
        v.matrix_rows = slot.matrix_vregs;
    }
    return v;
}

void Lowerer::write_slot(VarSlot &slot, const Value &val, uint8_t mask) {
    if (slot.kind == VarSlot::Kind::StructLocal && val.struct_fields) {
        for (auto &kv : slot.struct_fields) {
            auto it = val.struct_fields->find(kv.first);
            if (it != val.struct_fields->end()) {
                write_slot(kv.second, it->second, mask);
            }
        }
        return;
    }
    if (slot.type.is_matrix() && !val.matrix_rows.empty()) {
        size_t n = std::min(slot.matrix_vregs.size(), val.matrix_rows.size());
        for (size_t r = 0; r < n; ++r) {
            IrInstr mv;
            mv.op = IrOp::Mov;
            mv.dst = slot.matrix_vregs[r];
            mv.dst_mask = static_cast<uint8_t>((1u << slot.type.cols) - 1u);
            mv.src0 = val.matrix_rows[r];
            mv.comp_count = slot.type.cols;
            mv.prec = prec_for(slot.type);
            ir_.instrs.push_back(mv);
        }
        return;
    }
    Value src = splat_or_broadcast(val, slot.type.cols);
    IrInstr mv;
    mv.op = IrOp::Mov;
    mv.dst = slot.vreg;
    mv.dst_mask = mask & static_cast<uint8_t>((1u << slot.type.cols) - 1u);
    mv.src0 = src.vreg;
    mv.comp_count = slot.type.cols;
    mv.prec = prec_for(slot.type);
    ir_.instrs.push_back(mv);
}

Lowerer::Value Lowerer::splat_or_broadcast(const Value &v, uint8_t target_cols) {
    if (v.type.cols == target_cols) {
        return v;
    }
    if (v.type.cols == 1 && target_cols > 1) {
        Value res = v;
        res.vreg = new_vreg();
        res.type.cols = target_cols;
        IrInstr mv;
        mv.op = IrOp::Mov;
        mv.dst = res.vreg;
        mv.dst_mask = static_cast<uint8_t>((1u << target_cols) - 1u);
        mv.src0 = v.vreg;
        mv.swizzle0[0] = 0;
        mv.swizzle0[1] = 0;
        mv.swizzle0[2] = 0;
        mv.swizzle0[3] = 0;
        mv.comp_count = target_cols;
        mv.prec = v.prec;
        ir_.instrs.push_back(mv);
        return res;
    }
    return v;
}

Lowerer::Value Lowerer::emit_const(float x, float y, float z, float w, uint8_t cols, Precision prec) {
    Value v;
    v.vreg = new_vreg();
    v.type = TypeSpec{BaseKind::Float, 1, cols, 0, {}};
    v.prec = prec;
    v.is_const = true;
    v.const_vals[0] = x;
    v.const_vals[1] = y;
    v.const_vals[2] = z;
    v.const_vals[3] = w;

    IrInstr ld;
    ld.op = IrOp::LoadConst;
    ld.dst = v.vreg;
    ld.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
    ld.comp_count = cols;
    ld.prec = prec;
    ld.const_vals[0] = x;
    ld.const_vals[1] = y;
    ld.const_vals[2] = z;
    ld.const_vals[3] = w;
    ir_.instrs.push_back(ld);
    return v;
}

Lowerer::Value Lowerer::emit_binop(IrOp op, const Value &a, const Value &b, const SourceLoc &loc) {
    (void)loc;
    uint8_t cols = std::max(a.type.cols, b.type.cols);
    Value va = splat_or_broadcast(a, cols);
    Value vb = splat_or_broadcast(b, cols);

    Value out;
    out.vreg = new_vreg();
    out.type = TypeSpec{a.type.base, 1, cols, 0, {}};
    out.prec = combine_prec(a.prec, b.prec);

    IrInstr ins;
    ins.op = op;
    ins.dst = out.vreg;
    ins.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
    ins.src0 = va.vreg;
    ins.src1 = vb.vreg;
    ins.comp_count = cols;
    ins.prec = out.prec;
    ir_.instrs.push_back(ins);
    return out;
}

Lowerer::Value Lowerer::emit_unop(IrOp op, const Value &a) {
    Value out;
    out.vreg = new_vreg();
    out.type = a.type;
    out.prec = a.prec;

    IrInstr ins;
    ins.op = op;
    ins.dst = out.vreg;
    ins.dst_mask = static_cast<uint8_t>((1u << a.type.cols) - 1u);
    ins.src0 = a.vreg;
    ins.comp_count = a.type.cols;
    ins.prec = a.prec;
    ir_.instrs.push_back(ins);
    return out;
}

Lowerer::Value Lowerer::swizzle_value(const Value &v, const uint8_t swiz[4], uint8_t cols) {
    Value out;
    out.vreg = new_vreg();
    out.type = TypeSpec{v.type.base, 1, cols, 0, {}};
    out.prec = v.prec;
    IrInstr mv;
    mv.op = IrOp::Mov;
    mv.dst = out.vreg;
    mv.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
    mv.src0 = v.vreg;
    for (int k = 0; k < 4; ++k) {
        mv.swizzle0[k] = swiz[k];
    }
    mv.comp_count = cols;
    mv.prec = v.prec;
    ir_.instrs.push_back(mv);
    return out;
}

Lowerer::Value Lowerer::emit_select(const Value &cond, const Value &t, const Value &f) {
    uint8_t cols = std::max(t.type.cols, f.type.cols);
    Value vt = splat_or_broadcast(t, cols);
    Value vf = splat_or_broadcast(f, cols);
    Value vc = splat_or_broadcast(cond, cols);

    Value out;
    out.vreg = new_vreg();
    out.type = vt.type;
    out.prec = combine_prec(vt.prec, vf.prec);
    IrInstr sel;
    sel.op = IrOp::Select;
    sel.dst = out.vreg;
    sel.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
    sel.src0 = vc.vreg;
    sel.src1 = vt.vreg;
    sel.src2 = vf.vreg;
    sel.comp_count = cols;
    sel.prec = out.prec;
    ir_.instrs.push_back(sel);
    return out;
}

bool Lowerer::parse_swizzle_indices(const std::string &swiz, uint8_t max_comp, std::vector<uint8_t> &out) {
    if (swiz.empty() || swiz.size() > 4) {
        return false;
    }
    out.clear();
    for (char c : swiz) {
        uint8_t idx = 0;
        switch (c) {
        case 'x': case 'r': case 's': idx = 0; break;
        case 'y': case 'g': case 't': idx = 1; break;
        case 'z': case 'b': case 'p': idx = 2; break;
        case 'w': case 'a': case 'q': idx = 3; break;
        default: return false;
        }
        if (idx >= max_comp) {
            idx = static_cast<uint8_t>(max_comp > 0 ? max_comp - 1 : 0);
        }
        out.push_back(idx);
    }
    return true;
}

const FuncDecl *Lowerer::find_function(const std::string &name, size_t arg_count) const {
    if (!ast_) {
        return nullptr;
    }
    for (const auto &fn : ast_->functions) {
        if (fn.name == name && fn.body && fn.params.size() == arg_count) {
            return &fn;
        }
    }
    for (const auto &fn : ast_->functions) {
        if (fn.name == name && fn.body) {
            return &fn;
        }
    }
    return nullptr;
}

IrModule Lowerer::lower(const AstModule &ast, const std::string &entry_name, SceShaccCgTargetProfile profile) {
    ast_ = &ast;
    ir_ = IrModule{};
    ir_.profile = profile;
    ir_.entry_name = entry_name.empty() ? "main" : entry_name;
    diagnostics_.clear();
    has_errors_ = false;
    scopes_.clear();
    out_params_.clear();
    break_labels_.clear();
    continue_labels_.clear();
    inline_ret_labels_.clear();
    has_return_slot_ = false;
    inline_depth_ = 0;

    push_scope();

    // Global cbuffers
    for (const auto &cb : ast.cbuffers) {
        uint32_t cidx = (cb.buffer_index >= 0 && cb.buffer_index < 14)
                            ? static_cast<uint32_t>(cb.buffer_index)
                            : 0;
        IrReflectParam block_rp;
        block_rp.name = cb.name;
        block_rp.param_class = SCE_SHACCCG_PARAMETER_CLASS_UNIFORMBLOCK;
        block_rp.base_type = SCE_SHACCCG_BASE_TYPE_STRUCT;
        block_rp.variability = SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM;
        block_rp.buffer_index = cidx;
        block_rp.container_index = cidx;
        block_rp.resource_index = cidx;
        for (const auto &f : cb.fields) {
            uint32_t res_before = ir_.total_buffer_f32[cidx];
            VarSlot slot = create_uniform_slot(f.name, f.type, f.semantic, cidx);
            bind_var(f.name, slot);
            block_rp.children.push_back(build_reflect_param(
                f.name, f.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, f.semantic, res_before, cidx));
        }
        ir_.reflect_params.push_back(std::move(block_rp));
    }

    // Global variables
    for (const auto &g : ast.globals) {
        if (g.type.is_sampler()) {
            VarSlot slot = create_sampler_slot(g.name, g.type.base, g.type.array_size, g.semantic);
            uint32_t unit = ir_.samplers[slot.io_index].resource_index;
            bind_var(g.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                g.name, g.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, g.semantic, unit, 15));
        } else if (g.is_uniform || (!g.is_const && !g.is_static)) {
            uint32_t cidx = (g.semantic.is_uniform_buffer && g.semantic.register_index >= 0 && g.semantic.register_index < 14)
                                ? static_cast<uint32_t>(g.semantic.register_index)
                                : 14u;
            uint32_t res_before = ir_.total_buffer_f32[cidx];
            VarSlot slot = create_uniform_slot(g.name, g.type, g.semantic, cidx);
            bind_var(g.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                g.name, g.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, g.semantic, res_before, cidx));
        } else {
            VarSlot slot = create_local_slot(g.name, g.type);
            slot.is_const = g.is_const;
            if (g.init_expr) {
                if (g.init_expr->kind == Expr::Kind::InitList && !slot.array_vregs.empty()) {
                    size_t n = std::min(slot.array_vregs.size(), g.init_expr->args.size());
                    for (size_t i = 0; i < n; ++i) {
                        Value ev = lower_expr(*g.init_expr->args[i]);
                        Value src = splat_or_broadcast(ev, slot.type.cols);
                        IrInstr mv;
                        mv.op = IrOp::Mov;
                        mv.dst = slot.array_vregs[i];
                        mv.dst_mask = static_cast<uint8_t>((1u << slot.type.cols) - 1u);
                        mv.src0 = src.vreg;
                        mv.comp_count = slot.type.cols;
                        mv.prec = prec_for(slot.type);
                        ir_.instrs.push_back(mv);
                    }
                } else {
                    Value iv = lower_expr(*g.init_expr);
                    if (g.is_const && iv.has_const_int) {
                        slot.has_const_int = true;
                        slot.const_int_val = iv.const_int_val;
                    }
                    write_slot(slot, iv);
                }
            }
            bind_var(g.name, slot);
        }
    }

    // Find entry function
    const FuncDecl *entry = nullptr;
    for (const auto &fn : ast.functions) {
        if (fn.name == ir_.entry_name && fn.body) {
            entry = &fn;
            break;
        }
    }
    if (!entry) {
        error(SourceLoc{"<module>", 1, 1}, "entry function '" + ir_.entry_name + "' not found");
        return ir_;
    }

    return_label_ = new_label();
    if (!entry->return_type.is_void()) {
        has_return_slot_ = true;
        SemanticInfo ret_sem = entry->return_semantic;
        if (ir_.profile == SCE_SHACCCG_PROFILE_FP && !entry->return_type.is_struct() &&
            ret_sem.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_NONE) {
            ret_sem.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_COLOR;
            ret_sem.index = 0;
        }
        return_slot_ = create_output_slot("$return", entry->return_type, ret_sem);
        if (!entry->return_type.is_struct()) {
            ir_.reflect_params.push_back(build_reflect_param(
                "$return", entry->return_type, SCE_SHACCCG_PARAMETER_DIRECTION_OUT,
                SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING, ret_sem,
                static_cast<uint32_t>(ir_.outputs.size() - 1), 0));
        }
    }

    // Bind entry parameters
    for (const auto &p : entry->params) {
        if (p.type.is_sampler()) {
            VarSlot slot = create_sampler_slot(p.name, p.type.base, p.type.array_size, p.semantic);
            uint32_t unit = ir_.samplers[slot.io_index].resource_index;
            bind_var(p.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                p.name, p.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, p.semantic, unit, 15));
        } else if (p.is_uniform) {
            uint32_t cidx = (p.semantic.is_uniform_buffer && p.semantic.register_index >= 0 && p.semantic.register_index < 14)
                                ? static_cast<uint32_t>(p.semantic.register_index)
                                : 14u;
            uint32_t res_before = ir_.total_buffer_f32[cidx];
            VarSlot slot = create_uniform_slot(p.name, p.type, p.semantic, cidx);
            bind_var(p.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                p.name, p.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, p.semantic, res_before, cidx));
        } else if (p.direction == SCE_SHACCCG_PARAMETER_DIRECTION_OUT) {
            VarSlot slot = create_output_slot(p.name, p.type, p.semantic);
            out_params_.push_back(slot);
            bind_var(p.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                p.name, p.type, SCE_SHACCCG_PARAMETER_DIRECTION_OUT,
                SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING, p.semantic, 0, 0));
        } else if (p.direction == SCE_SHACCCG_PARAMETER_DIRECTION_INOUT) {
            VarSlot in_slot = create_input_slot(p.name, p.type, p.semantic);
            VarSlot out_slot = create_output_slot(p.name, p.type, p.semantic);
            write_slot(out_slot, read_slot(in_slot));
            out_params_.push_back(out_slot);
            bind_var(p.name, out_slot);
            ir_.reflect_params.push_back(build_reflect_param(
                p.name, p.type, SCE_SHACCCG_PARAMETER_DIRECTION_INOUT,
                SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING, p.semantic, 0, 0));
        } else {
            uint32_t pa_before = (ir_.total_pa_regs + 1u) & ~1u;
            VarSlot slot = create_input_slot(p.name, p.type, p.semantic);
            bind_var(p.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                p.name, p.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING, p.semantic, pa_before, 0));
        }
    }

    if (entry->body) {
        lower_stmt(*entry->body);
    }

    IrInstr ret_lbl;
    ret_lbl.op = IrOp::Label;
    ret_lbl.imm_index = return_label_;
    ir_.instrs.push_back(ret_lbl);

    if (has_return_slot_) {
        flush_output_slot(return_slot_);
    }
    for (const auto &op : out_params_) {
        flush_output_slot(op);
    }

    IrInstr end_ins;
    end_ins.op = IrOp::End;
    ir_.instrs.push_back(end_ins);

    pop_scope();
    return ir_;
}

void Lowerer::lower_stmt(const Stmt &stmt) {
    switch (stmt.kind) {
    case Stmt::Kind::Block:
        if (stmt.is_scoped) {
            push_scope();
        }
        for (const auto &s : stmt.stmts) {
            if (s) {
                lower_stmt(*s);
            }
        }
        if (stmt.is_scoped) {
            pop_scope();
        }
        break;

    case Stmt::Kind::VarDecl: {
        VarSlot slot = create_local_slot(stmt.var_name, stmt.var_type);
        slot.is_const = stmt.is_const;
        if (stmt.init_expr) {
            if (stmt.init_expr->kind == Expr::Kind::InitList && !slot.array_vregs.empty()) {
                size_t n = std::min(slot.array_vregs.size(), stmt.init_expr->args.size());
                for (size_t i = 0; i < n; ++i) {
                    Value ev = lower_expr(*stmt.init_expr->args[i]);
                    Value src = splat_or_broadcast(ev, slot.type.cols);
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = slot.array_vregs[i];
                    mv.dst_mask = static_cast<uint8_t>((1u << slot.type.cols) - 1u);
                    mv.src0 = src.vreg;
                    mv.comp_count = slot.type.cols;
                    mv.prec = prec_for(slot.type);
                    ir_.instrs.push_back(mv);
                }
            } else {
                Value val = lower_expr(*stmt.init_expr);
                if (stmt.is_const && val.has_const_int) {
                    slot.has_const_int = true;
                    slot.const_int_val = val.const_int_val;
                }
                write_slot(slot, val);
            }
        }
        bind_var(stmt.var_name, std::move(slot));
        break;
    }

    case Stmt::Kind::ExprStmt:
        if (stmt.expr) {
            (void)lower_expr(*stmt.expr);
        }
        break;

    case Stmt::Kind::Return:
        if (stmt.expr && has_return_slot_) {
            Value v = lower_expr(*stmt.expr);
            write_slot(return_slot_, v);
        }
        {
            IrInstr jmp;
            jmp.op = IrOp::Jump;
            jmp.imm_index = (inline_depth_ > 0 && !inline_ret_labels_.empty())
                                ? inline_ret_labels_.back()
                                : return_label_;
            ir_.instrs.push_back(jmp);
        }
        break;

    case Stmt::Kind::Discard:
        ir_.uses_discard = true;
        {
            IrInstr disc;
            disc.op = IrOp::Discard;
            ir_.instrs.push_back(disc);
        }
        break;

    case Stmt::Kind::Break:
        if (!break_labels_.empty()) {
            IrInstr jmp;
            jmp.op = IrOp::Jump;
            jmp.imm_index = break_labels_.back();
            ir_.instrs.push_back(jmp);
        }
        break;

    case Stmt::Kind::Continue:
        if (!continue_labels_.empty()) {
            IrInstr jmp;
            jmp.op = IrOp::Jump;
            jmp.imm_index = continue_labels_.back();
            ir_.instrs.push_back(jmp);
        }
        break;

    case Stmt::Kind::If: {
        Value c = stmt.cond ? lower_expr(*stmt.cond) : emit_const(1, 1, 1, 1, 1);
        uint32_t else_lbl = new_label();
        uint32_t end_lbl = new_label();

        IrInstr br;
        br.op = IrOp::BranchIfZero;
        br.src0 = c.vreg;
        br.imm_index = stmt.else_branch ? else_lbl : end_lbl;
        ir_.instrs.push_back(br);

        if (stmt.then_branch) {
            lower_stmt(*stmt.then_branch);
        }
        if (stmt.else_branch) {
            IrInstr j;
            j.op = IrOp::Jump;
            j.imm_index = end_lbl;
            ir_.instrs.push_back(j);

            IrInstr el;
            el.op = IrOp::Label;
            el.imm_index = else_lbl;
            ir_.instrs.push_back(el);

            lower_stmt(*stmt.else_branch);
        }
        IrInstr end;
        end.op = IrOp::Label;
        end.imm_index = end_lbl;
        ir_.instrs.push_back(end);
        break;
    }

    case Stmt::Kind::While: {
        uint32_t head = new_label();
        uint32_t tail = new_label();
        continue_labels_.push_back(head);
        break_labels_.push_back(tail);

        IrInstr hl;
        hl.op = IrOp::Label;
        hl.imm_index = head;
        ir_.instrs.push_back(hl);

        Value c = stmt.cond ? lower_expr(*stmt.cond) : emit_const(1, 1, 1, 1, 1);
        IrInstr br;
        br.op = IrOp::BranchIfZero;
        br.src0 = c.vreg;
        br.imm_index = tail;
        ir_.instrs.push_back(br);

        if (stmt.then_branch) {
            lower_stmt(*stmt.then_branch);
        }

        IrInstr j;
        j.op = IrOp::Jump;
        j.imm_index = head;
        ir_.instrs.push_back(j);

        IrInstr tl;
        tl.op = IrOp::Label;
        tl.imm_index = tail;
        ir_.instrs.push_back(tl);

        continue_labels_.pop_back();
        break_labels_.pop_back();
        break;
    }

    case Stmt::Kind::DoWhile: {
        uint32_t body_lbl = new_label();
        uint32_t cond_lbl = new_label();
        uint32_t tail_lbl = new_label();
        continue_labels_.push_back(cond_lbl);
        break_labels_.push_back(tail_lbl);

        IrInstr bl;
        bl.op = IrOp::Label;
        bl.imm_index = body_lbl;
        ir_.instrs.push_back(bl);

        if (stmt.then_branch) {
            lower_stmt(*stmt.then_branch);
        }

        IrInstr cl;
        cl.op = IrOp::Label;
        cl.imm_index = cond_lbl;
        ir_.instrs.push_back(cl);

        Value c = stmt.cond ? lower_expr(*stmt.cond) : emit_const(0, 0, 0, 0, 1);
        IrInstr br;
        br.op = IrOp::BranchIfZero;
        br.src0 = c.vreg;
        br.imm_index = tail_lbl;
        ir_.instrs.push_back(br);

        IrInstr j;
        j.op = IrOp::Jump;
        j.imm_index = body_lbl;
        ir_.instrs.push_back(j);

        IrInstr tl;
        tl.op = IrOp::Label;
        tl.imm_index = tail_lbl;
        ir_.instrs.push_back(tl);

        continue_labels_.pop_back();
        break_labels_.pop_back();
        break;
    }

    case Stmt::Kind::For: {
        if (try_unroll_for(stmt)) {
            break;
        }
        push_scope();
        if (stmt.for_init) {
            if (stmt.for_init->kind == Stmt::Kind::Block) {
                for (const auto &s : stmt.for_init->stmts) {
                    if (s) {
                        lower_stmt(*s);
                    }
                }
            } else {
                lower_stmt(*stmt.for_init);
            }
        }
        uint32_t head = new_label();
        uint32_t step = new_label();
        uint32_t tail = new_label();
        continue_labels_.push_back(step);
        break_labels_.push_back(tail);

        IrInstr hl;
        hl.op = IrOp::Label;
        hl.imm_index = head;
        ir_.instrs.push_back(hl);

        if (stmt.cond) {
            Value c = lower_expr(*stmt.cond);
            IrInstr br;
            br.op = IrOp::BranchIfZero;
            br.src0 = c.vreg;
            br.imm_index = tail;
            ir_.instrs.push_back(br);
        }

        if (stmt.then_branch) {
            lower_stmt(*stmt.then_branch);
        }

        IrInstr sl;
        sl.op = IrOp::Label;
        sl.imm_index = step;
        ir_.instrs.push_back(sl);

        if (stmt.for_step) {
            (void)lower_expr(*stmt.for_step);
        }

        IrInstr j;
        j.op = IrOp::Jump;
        j.imm_index = head;
        ir_.instrs.push_back(j);

        IrInstr tl;
        tl.op = IrOp::Label;
        tl.imm_index = tail;
        ir_.instrs.push_back(tl);

        continue_labels_.pop_back();
        break_labels_.pop_back();
        pop_scope();
        break;
    }
    }
}

bool Lowerer::try_eval_const_int(const Expr &expr, int64_t &out) {
    switch (expr.kind) {
    case Expr::Kind::IntLit:
        out = expr.int_val;
        return true;
    case Expr::Kind::BoolLit:
        out = expr.bool_val ? 1 : 0;
        return true;
    case Expr::Kind::Ident: {
        VarSlot *s = lookup_var(expr.name);
        if (s && s->has_const_int) {
            out = s->const_int_val;
            return true;
        }
        return false;
    }
    case Expr::Kind::Cast:
        return expr.lhs ? try_eval_const_int(*expr.lhs, out) : false;
    case Expr::Kind::Unary: {
        int64_t v = 0;
        if (!expr.lhs || !try_eval_const_int(*expr.lhs, v)) return false;
        if (expr.op == "-") { out = -v; return true; }
        if (expr.op == "+") { out = v; return true; }
        if (expr.op == "!") { out = (v == 0) ? 1 : 0; return true; }
        if (expr.op == "~") { out = ~v; return true; }
        return false;
    }
    case Expr::Kind::Binary: {
        int64_t a = 0, b = 0;
        if (!expr.lhs || !expr.rhs) return false;
        if (!try_eval_const_int(*expr.lhs, a) || !try_eval_const_int(*expr.rhs, b)) return false;
        if (expr.op == "+") { out = a + b; return true; }
        if (expr.op == "-") { out = a - b; return true; }
        if (expr.op == "*") { out = a * b; return true; }
        if (expr.op == "/" && b != 0) { out = a / b; return true; }
        if (expr.op == "%" && b != 0) { out = a % b; return true; }
        if (expr.op == "<<" && b >= 0 && b < 63) { out = static_cast<int64_t>(static_cast<uint64_t>(a) << b); return true; }
        if (expr.op == ">>" && b >= 0 && b < 64) { out = a >> b; return true; }
        if (expr.op == "&") { out = a & b; return true; }
        if (expr.op == "|") { out = a | b; return true; }
        if (expr.op == "^") { out = a ^ b; return true; }
        if (expr.op == "<") { out = a < b ? 1 : 0; return true; }
        if (expr.op == "<=") { out = a <= b ? 1 : 0; return true; }
        if (expr.op == ">") { out = a > b ? 1 : 0; return true; }
        if (expr.op == ">=") { out = a >= b ? 1 : 0; return true; }
        if (expr.op == "==") { out = a == b ? 1 : 0; return true; }
        if (expr.op == "!=") { out = a != b ? 1 : 0; return true; }
        if (expr.op == "&&") { out = (a != 0 && b != 0) ? 1 : 0; return true; }
        if (expr.op == "||") { out = (a != 0 || b != 0) ? 1 : 0; return true; }
        return false;
    }
    default:
        return false;
    }
}

bool Lowerer::contains_break_or_continue(const Stmt &stmt) const {
    switch (stmt.kind) {
    case Stmt::Kind::Break:
    case Stmt::Kind::Continue:
        return true;
    case Stmt::Kind::Block:
        for (const auto &s : stmt.stmts) {
            if (s && contains_break_or_continue(*s)) return true;
        }
        return false;
    case Stmt::Kind::If:
        return (stmt.then_branch && contains_break_or_continue(*stmt.then_branch)) ||
               (stmt.else_branch && contains_break_or_continue(*stmt.else_branch));
    default:
        return false;
    }
}

bool Lowerer::try_unroll_for(const Stmt &stmt) {
    if (!stmt.for_init || !stmt.cond || !stmt.for_step || !stmt.then_branch) {
        return false;
    }
    if (contains_break_or_continue(*stmt.then_branch)) {
        return false;
    }

    // Match: int i = <const_start>
    if (stmt.for_init->kind != Stmt::Kind::VarDecl || !stmt.for_init->init_expr) {
        return false;
    }
    int64_t start_val = 0;
    if (!try_eval_const_int(*stmt.for_init->init_expr, start_val)) {
        return false;
    }
    const std::string &loop_var = stmt.for_init->var_name;

    // Match: i < N, i <= N, i > N, i >= N
    if (stmt.cond->kind != Expr::Kind::Binary || !stmt.cond->lhs || !stmt.cond->rhs) {
        return false;
    }
    if (stmt.cond->lhs->kind != Expr::Kind::Ident || stmt.cond->lhs->name != loop_var) {
        return false;
    }
    int64_t bound_val = 0;
    if (!try_eval_const_int(*stmt.cond->rhs, bound_val)) {
        return false;
    }
    const std::string &cmp_op = stmt.cond->op;

    // Match: ++i, i++, --i, i--, i += k, i -= k
    int64_t step_val = 0;
    const Expr &step = *stmt.for_step;
    if (step.kind == Expr::Kind::PostIncDec && step.lhs &&
        step.lhs->kind == Expr::Kind::Ident && step.lhs->name == loop_var) {
        step_val = step.is_inc ? 1 : -1;
    } else if (step.kind == Expr::Kind::Unary && step.lhs &&
               step.lhs->kind == Expr::Kind::Ident && step.lhs->name == loop_var &&
               (step.op == "++" || step.op == "--")) {
        step_val = (step.op == "++") ? 1 : -1;
    } else if (step.kind == Expr::Kind::Assign && step.lhs && step.rhs &&
               step.lhs->kind == Expr::Kind::Ident && step.lhs->name == loop_var &&
               (step.op == "+=" || step.op == "-=")) {
        int64_t d = 0;
        if (!try_eval_const_int(*step.rhs, d)) return false;
        step_val = (step.op == "+=") ? d : -d;
    } else {
        return false;
    }

    if (step_val == 0) {
        return false;
    }

    auto cond_holds = [&](int64_t cur) -> bool {
        if (cmp_op == "<") return cur < bound_val;
        if (cmp_op == "<=") return cur <= bound_val;
        if (cmp_op == ">") return cur > bound_val;
        if (cmp_op == ">=") return cur >= bound_val;
        if (cmp_op == "!=") return cur != bound_val;
        return false;
    };

    // Verify bounded iteration count <= 32
    int count = 0;
    for (int64_t v = start_val; cond_holds(v); v += step_val) {
        if (++count > 32) {
            return false;
        }
    }

    push_scope();
    VarSlot loop_slot = create_local_slot(loop_var, stmt.for_init->var_type);
    loop_slot.has_const_int = true;
    loop_slot.const_int_val = start_val;
    write_slot(loop_slot, emit_const(static_cast<float>(start_val), 0, 0, 0, 1, Precision::Float32));
    bind_var(loop_var, loop_slot);

    for (int64_t v = start_val; cond_holds(v); v += step_val) {
        VarSlot *cur_slot = lookup_var(loop_var);
        if (cur_slot) {
            cur_slot->has_const_int = true;
            cur_slot->const_int_val = v;
            write_slot(*cur_slot, emit_const(static_cast<float>(v), 0, 0, 0, 1, Precision::Float32));
        }
        lower_stmt(*stmt.then_branch);
    }

    pop_scope();
    return true;
}

Lowerer::VarSlot *Lowerer::resolve_lvalue_slot(const Expr &expr) {
    if (expr.kind == Expr::Kind::Ident) {
        return lookup_var(expr.name);
    }
    if (expr.kind == Expr::Kind::Member && expr.lhs) {
        VarSlot *base = resolve_lvalue_slot(*expr.lhs);
        if (base && base->kind == VarSlot::Kind::StructLocal) {
            auto fi = base->struct_fields.find(expr.name);
            if (fi != base->struct_fields.end()) {
                return &fi->second;
            }
        }
        return nullptr;
    }
    return nullptr;
}

Lowerer::Value Lowerer::lower_lvalue_read(const Expr &expr, std::string *out_name) {
    if (expr.kind == Expr::Kind::Ident) {
        if (out_name) {
            *out_name = expr.name;
        }
        VarSlot *slot = lookup_var(expr.name);
        if (!slot) {
            error(expr.loc, "undeclared identifier '" + expr.name + "'");
            return emit_const(0, 0, 0, 0, 4);
        }
        return read_slot(*slot);
    }

    if (expr.kind == Expr::Kind::Member && expr.lhs) {
        if (VarSlot *resolved = resolve_lvalue_slot(expr)) {
            return read_slot(*resolved);
        }
        if (VarSlot *lhs_slot = resolve_lvalue_slot(*expr.lhs)) {
            if (lhs_slot->kind == VarSlot::Kind::StructLocal) {
                error(expr.loc, "unknown struct field '" + expr.name + "'");
                return emit_const(0, 0, 0, 0, 4);
            }
        }
        Value base_val = lower_expr(*expr.lhs);
        if (base_val.struct_fields) {
            auto fi = base_val.struct_fields->find(expr.name);
            if (fi != base_val.struct_fields->end()) {
                return fi->second;
            }
            error(expr.loc, "unknown struct field '" + expr.name + "'");
            return emit_const(0, 0, 0, 0, 4);
        }
        std::vector<uint8_t> swiz;
        if (parse_swizzle_indices(expr.name, base_val.type.cols, swiz)) {
            Value out;
            out.vreg = new_vreg();
            out.type = TypeSpec{base_val.type.base, 1, static_cast<uint8_t>(swiz.size()), 0, {}};
            out.prec = base_val.prec;
            IrInstr mv;
            mv.op = IrOp::Mov;
            mv.dst = out.vreg;
            mv.dst_mask = static_cast<uint8_t>((1u << swiz.size()) - 1u);
            mv.src0 = base_val.vreg;
            for (size_t k = 0; k < 4; ++k) {
                mv.swizzle0[k] = (k < swiz.size()) ? swiz[k] : swiz.back();
            }
            mv.comp_count = static_cast<uint8_t>(swiz.size());
            mv.prec = base_val.prec;
            ir_.instrs.push_back(mv);
            return out;
        }
        error(expr.loc, "invalid member or swizzle '" + expr.name + "'");
        return base_val;
    }

    if (expr.kind == Expr::Kind::Index && expr.lhs && expr.rhs) {
        int64_t const_idx = 0;
        bool is_const_idx = try_eval_const_int(*expr.rhs, const_idx);
        Value dyn_idx;
        if (!is_const_idx) {
            dyn_idx = lower_expr(*expr.rhs);
        }

        if (VarSlot *base = resolve_lvalue_slot(*expr.lhs)) {
            if (!base->sampler_indices.empty()) {
                size_t idx = (is_const_idx && const_idx >= 0 &&
                              static_cast<size_t>(const_idx) < base->sampler_indices.size())
                                 ? static_cast<size_t>(const_idx)
                                 : 0;
                Value v;
                v.type = base->type;
                v.type.array_size = 0;
                v.prec = prec_for(v.type);
                v.sampler_index = static_cast<int32_t>(base->sampler_indices[idx]);
                v.is_cube_sampler = (base->type.base == BaseKind::SamplerCube);
                return v;
            }
            if (!base->array_matrix_vregs.empty()) {
                if (is_const_idx) {
                    size_t idx = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->array_matrix_vregs.size())
                                     ? static_cast<size_t>(const_idx)
                                     : 0;
                    Value v;
                    v.type = base->type;
                    v.type.array_size = 0;
                    v.prec = prec_for(v.type);
                    v.matrix_rows = base->array_matrix_vregs[idx];
                    v.vreg = v.matrix_rows.empty() ? 0 : v.matrix_rows[0];
                    return v;
                }
                Value acc;
                acc.type = base->type;
                acc.type.array_size = 0;
                acc.prec = prec_for(acc.type);
                acc.matrix_rows = base->array_matrix_vregs[0];
                for (size_t k = 1; k < base->array_matrix_vregs.size(); ++k) {
                    Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                    Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, expr.loc);
                    for (size_t r = 0; r < acc.matrix_rows.size(); ++r) {
                        Value cur_row;
                        cur_row.vreg = acc.matrix_rows[r];
                        cur_row.type = TypeSpec{acc.type.base, 1, acc.type.cols, 0, {}};
                        cur_row.prec = acc.prec;
                        Value cand_row = cur_row;
                        cand_row.vreg = base->array_matrix_vregs[k][r];
                        acc.matrix_rows[r] = emit_select(eq, cand_row, cur_row).vreg;
                    }
                }
                acc.vreg = acc.matrix_rows.empty() ? 0 : acc.matrix_rows[0];
                return acc;
            }
            if (!base->array_vregs.empty()) {
                if (is_const_idx) {
                    size_t idx = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->array_vregs.size())
                                     ? static_cast<size_t>(const_idx)
                                     : 0;
                    Value v;
                    v.vreg = base->array_vregs[idx];
                    v.type = base->type;
                    v.type.array_size = 0;
                    v.prec = prec_for(v.type);
                    return v;
                }
                Value acc;
                acc.vreg = base->array_vregs[0];
                acc.type = base->type;
                acc.type.array_size = 0;
                acc.prec = prec_for(acc.type);
                for (size_t k = 1; k < base->array_vregs.size(); ++k) {
                    Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                    Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, expr.loc);
                    Value cand = acc;
                    cand.vreg = base->array_vregs[k];
                    acc = emit_select(eq, cand, acc);
                }
                return acc;
            }
            if (base->type.is_matrix() && !base->matrix_vregs.empty()) {
                if (is_const_idx) {
                    size_t idx = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->matrix_vregs.size())
                                     ? static_cast<size_t>(const_idx)
                                     : 0;
                    Value v;
                    v.vreg = base->matrix_vregs[idx];
                    v.type = TypeSpec{base->type.base, 1, base->type.cols, 0, {}};
                    v.prec = prec_for(v.type);
                    return v;
                }
                Value acc;
                acc.vreg = base->matrix_vregs[0];
                acc.type = TypeSpec{base->type.base, 1, base->type.cols, 0, {}};
                acc.prec = prec_for(acc.type);
                for (size_t k = 1; k < base->matrix_vregs.size(); ++k) {
                    Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                    Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, expr.loc);
                    Value cand = acc;
                    cand.vreg = base->matrix_vregs[k];
                    acc = emit_select(eq, cand, acc);
                }
                return acc;
            }
        }

        Value bv = lower_expr(*expr.lhs);
        if (bv.type.is_matrix() && !bv.matrix_rows.empty()) {
            if (is_const_idx) {
                size_t idx = (const_idx >= 0 && static_cast<size_t>(const_idx) < bv.matrix_rows.size())
                                 ? static_cast<size_t>(const_idx)
                                 : 0;
                Value v;
                v.vreg = bv.matrix_rows[idx];
                v.type = TypeSpec{bv.type.base, 1, bv.type.cols, 0, {}};
                v.prec = bv.prec;
                return v;
            }
            Value acc;
            acc.vreg = bv.matrix_rows[0];
            acc.type = TypeSpec{bv.type.base, 1, bv.type.cols, 0, {}};
            acc.prec = bv.prec;
            for (size_t k = 1; k < bv.matrix_rows.size(); ++k) {
                Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, expr.loc);
                Value cand = acc;
                cand.vreg = bv.matrix_rows[k];
                acc = emit_select(eq, cand, acc);
            }
            return acc;
        }

        uint8_t ncomp = std::clamp<uint8_t>(bv.type.cols, 1, 4);
        if (is_const_idx) {
            uint8_t comp = static_cast<uint8_t>(std::clamp<int64_t>(const_idx, 0, static_cast<int64_t>(ncomp) - 1));
            uint8_t sw[4] = {comp, comp, comp, comp};
            return swizzle_value(bv, sw, 1);
        }
        uint8_t s0[4] = {0, 0, 0, 0};
        Value acc = swizzle_value(bv, s0, 1);
        for (uint8_t k = 1; k < ncomp; ++k) {
            Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
            Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, expr.loc);
            uint8_t sk[4] = {k, k, k, k};
            Value cand = swizzle_value(bv, sk, 1);
            acc = emit_select(eq, cand, acc);
        }
        return acc;
    }

    return lower_expr(expr);
}

void Lowerer::assign_to_lvalue(const Expr &lval, const std::string &op, const Value &rhs, const SourceLoc &loc) {
    auto apply_compound = [&](const Value &cur) -> Value {
        if (op == "=") {
            return rhs;
        }
        if (op == "+=") return emit_binop(IrOp::Add, cur, rhs, loc);
        if (op == "-=") return emit_binop(IrOp::Sub, cur, rhs, loc);
        if (op == "*=") return lower_mul(cur, rhs, loc);
        if (op == "/=") return emit_binop(IrOp::Div, cur, rhs, loc);
        return rhs;
    };

    if (lval.kind == Expr::Kind::Ident) {
        VarSlot *slot = lookup_var(lval.name);
        if (!slot) {
            error(loc, "assignment to undeclared identifier '" + lval.name + "'");
            return;
        }
        Value new_val = apply_compound(read_slot(*slot));
        write_slot(*slot, new_val);
        return;
    }

    if (lval.kind == Expr::Kind::Member && lval.lhs) {
        if (VarSlot *field_slot = resolve_lvalue_slot(lval)) {
            Value new_val = apply_compound(read_slot(*field_slot));
            write_slot(*field_slot, new_val);
            return;
        }
        if (VarSlot *base = resolve_lvalue_slot(*lval.lhs)) {
            std::vector<uint8_t> swiz;
            if (parse_swizzle_indices(lval.name, base->type.cols, swiz)) {
                Value cur = lower_lvalue_read(lval);
                Value new_val = apply_compound(cur);
                Value src = splat_or_broadcast(new_val, static_cast<uint8_t>(swiz.size()));
                uint8_t mask = 0;
                uint8_t inv_swiz[4] = {0, 1, 2, 3};
                for (size_t k = 0; k < swiz.size(); ++k) {
                    mask |= static_cast<uint8_t>(1u << swiz[k]);
                    inv_swiz[swiz[k]] = static_cast<uint8_t>(k);
                }
                IrInstr mv;
                mv.op = IrOp::Mov;
                mv.dst = base->vreg;
                mv.dst_mask = mask;
                mv.src0 = src.vreg;
                for (int c = 0; c < 4; ++c) {
                    mv.swizzle0[c] = inv_swiz[c];
                }
                mv.comp_count = base->type.cols;
                mv.prec = prec_for(base->type);
                ir_.instrs.push_back(mv);
                return;
            }
        }
        if (lval.lhs->kind == Expr::Kind::Index) {
            Value cur_elem = lower_lvalue_read(*lval.lhs);
            std::vector<uint8_t> swiz;
            if (parse_swizzle_indices(lval.name, cur_elem.type.cols, swiz)) {
                Value new_swiz = apply_compound(lower_lvalue_read(lval));
                Value src = splat_or_broadcast(new_swiz, static_cast<uint8_t>(swiz.size()));
                uint8_t mask = 0;
                uint8_t inv_swiz[4] = {0, 1, 2, 3};
                for (size_t k = 0; k < swiz.size(); ++k) {
                    mask |= static_cast<uint8_t>(1u << swiz[k]);
                    inv_swiz[swiz[k]] = static_cast<uint8_t>(k);
                }
                Value patched = cur_elem;
                patched.vreg = new_vreg();
                IrInstr copy_mv;
                copy_mv.op = IrOp::Mov;
                copy_mv.dst = patched.vreg;
                copy_mv.dst_mask = static_cast<uint8_t>((1u << cur_elem.type.cols) - 1u);
                copy_mv.src0 = cur_elem.vreg;
                copy_mv.comp_count = cur_elem.type.cols;
                copy_mv.prec = cur_elem.prec;
                ir_.instrs.push_back(copy_mv);

                IrInstr patch_mv;
                patch_mv.op = IrOp::Mov;
                patch_mv.dst = patched.vreg;
                patch_mv.dst_mask = mask;
                patch_mv.src0 = src.vreg;
                for (int c = 0; c < 4; ++c) {
                    patch_mv.swizzle0[c] = inv_swiz[c];
                }
                patch_mv.comp_count = cur_elem.type.cols;
                patch_mv.prec = cur_elem.prec;
                ir_.instrs.push_back(patch_mv);

                assign_to_lvalue(*lval.lhs, "=", patched, loc);
                return;
            }
        }
    }

    if (lval.kind == Expr::Kind::Index && lval.lhs && lval.rhs) {
        int64_t const_idx = 0;
        bool is_const_idx = try_eval_const_int(*lval.rhs, const_idx);
        Value dyn_idx;
        if (!is_const_idx) {
            dyn_idx = lower_expr(*lval.rhs);
        }

        if (VarSlot *base = resolve_lvalue_slot(*lval.lhs)) {
            if (!base->array_matrix_vregs.empty()) {
                Value new_val = apply_compound(lower_lvalue_read(lval));
                size_t rows = base->array_matrix_vregs[0].size();
                if (is_const_idx) {
                    size_t i = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->array_matrix_vregs.size())
                                   ? static_cast<size_t>(const_idx)
                                   : 0;
                    for (size_t r = 0; r < rows && r < new_val.matrix_rows.size(); ++r) {
                        IrInstr mv;
                        mv.op = IrOp::Mov;
                        mv.dst = base->array_matrix_vregs[i][r];
                        mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
                        mv.src0 = new_val.matrix_rows[r];
                        mv.comp_count = base->type.cols;
                        mv.prec = prec_for(base->type);
                        ir_.instrs.push_back(mv);
                    }
                } else {
                    for (size_t k = 0; k < base->array_matrix_vregs.size(); ++k) {
                        Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                        Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, loc);
                        for (size_t r = 0; r < rows && r < new_val.matrix_rows.size(); ++r) {
                            Value cur_row;
                            cur_row.vreg = base->array_matrix_vregs[k][r];
                            cur_row.type = TypeSpec{base->type.base, 1, base->type.cols, 0, {}};
                            cur_row.prec = prec_for(base->type);
                            Value cand_row = cur_row;
                            cand_row.vreg = new_val.matrix_rows[r];
                            Value sel = emit_select(eq, cand_row, cur_row);
                            IrInstr mv;
                            mv.op = IrOp::Mov;
                            mv.dst = base->array_matrix_vregs[k][r];
                            mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
                            mv.src0 = sel.vreg;
                            mv.comp_count = base->type.cols;
                            mv.prec = cur_row.prec;
                            ir_.instrs.push_back(mv);
                        }
                    }
                }
                return;
            }
            if (!base->array_vregs.empty()) {
                Value new_val = apply_compound(lower_lvalue_read(lval));
                Value src = splat_or_broadcast(new_val, base->type.cols);
                if (is_const_idx) {
                    size_t i = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->array_vregs.size())
                                   ? static_cast<size_t>(const_idx)
                                   : 0;
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = base->array_vregs[i];
                    mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
                    mv.src0 = src.vreg;
                    mv.comp_count = base->type.cols;
                    mv.prec = prec_for(base->type);
                    ir_.instrs.push_back(mv);
                } else {
                    for (size_t k = 0; k < base->array_vregs.size(); ++k) {
                        Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                        Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, loc);
                        Value cur_elem;
                        cur_elem.vreg = base->array_vregs[k];
                        cur_elem.type = TypeSpec{base->type.base, 1, base->type.cols, 0, {}};
                        cur_elem.prec = prec_for(base->type);
                        Value sel = emit_select(eq, src, cur_elem);
                        IrInstr mv;
                        mv.op = IrOp::Mov;
                        mv.dst = base->array_vregs[k];
                        mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
                        mv.src0 = sel.vreg;
                        mv.comp_count = base->type.cols;
                        mv.prec = cur_elem.prec;
                        ir_.instrs.push_back(mv);
                    }
                }
                return;
            }
            if (base->type.is_matrix() && !base->matrix_vregs.empty()) {
                Value new_val = apply_compound(lower_lvalue_read(lval));
                Value src = splat_or_broadcast(new_val, base->type.cols);
                if (is_const_idx) {
                    size_t r = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->matrix_vregs.size())
                                   ? static_cast<size_t>(const_idx)
                                   : 0;
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = base->matrix_vregs[r];
                    mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
                    mv.src0 = src.vreg;
                    mv.comp_count = base->type.cols;
                    mv.prec = prec_for(base->type);
                    ir_.instrs.push_back(mv);
                } else {
                    for (size_t r = 0; r < base->matrix_vregs.size(); ++r) {
                        Value r_const = emit_const(static_cast<float>(r), 0, 0, 0, 1, Precision::Float32);
                        Value eq = emit_binop(IrOp::CmpEq, dyn_idx, r_const, loc);
                        Value cur_row;
                        cur_row.vreg = base->matrix_vregs[r];
                        cur_row.type = TypeSpec{base->type.base, 1, base->type.cols, 0, {}};
                        cur_row.prec = prec_for(base->type);
                        Value sel = emit_select(eq, src, cur_row);
                        IrInstr mv;
                        mv.op = IrOp::Mov;
                        mv.dst = base->matrix_vregs[r];
                        mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
                        mv.src0 = sel.vreg;
                        mv.comp_count = base->type.cols;
                        mv.prec = cur_row.prec;
                        ir_.instrs.push_back(mv);
                    }
                }
                return;
            }
            // Vector component write: v[i] = scalar
            uint8_t ncomp = std::clamp<uint8_t>(base->type.cols, 1, 4);
            Value cur_vec = read_slot(*base);
            Value new_scalar = apply_compound(lower_lvalue_read(lval));
            if (is_const_idx) {
                uint8_t comp = static_cast<uint8_t>(std::clamp<int64_t>(const_idx, 0, static_cast<int64_t>(ncomp) - 1));
                IrInstr mv;
                mv.op = IrOp::Mov;
                mv.dst = base->vreg;
                mv.dst_mask = static_cast<uint8_t>(1u << comp);
                mv.src0 = new_scalar.vreg;
                for (int c = 0; c < 4; ++c) {
                    mv.swizzle0[c] = 0;
                }
                mv.comp_count = ncomp;
                mv.prec = prec_for(base->type);
                ir_.instrs.push_back(mv);
            } else {
                for (uint8_t k = 0; k < ncomp; ++k) {
                    Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                    Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, loc);
                    uint8_t sk[4] = {k, k, k, k};
                    Value cur_k = swizzle_value(cur_vec, sk, 1);
                    Value sel = emit_select(eq, new_scalar, cur_k);
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = base->vreg;
                    mv.dst_mask = static_cast<uint8_t>(1u << k);
                    mv.src0 = sel.vreg;
                    for (int c = 0; c < 4; ++c) {
                        mv.swizzle0[c] = 0;
                    }
                    mv.comp_count = ncomp;
                    mv.prec = prec_for(base->type);
                    ir_.instrs.push_back(mv);
                }
            }
            return;
        }

        // Nested indexing e.g. m[i][j] = x or vec_arr[i][j] = x
        if (lval.lhs->kind == Expr::Kind::Index) {
            Value cur_row = lower_lvalue_read(*lval.lhs);
            uint8_t ncomp = std::clamp<uint8_t>(cur_row.type.cols, 1, 4);
            Value new_scalar = apply_compound(lower_lvalue_read(lval));
            Value patched = cur_row;
            patched.vreg = new_vreg();
            IrInstr copy_mv;
            copy_mv.op = IrOp::Mov;
            copy_mv.dst = patched.vreg;
            copy_mv.dst_mask = static_cast<uint8_t>((1u << ncomp) - 1u);
            copy_mv.src0 = cur_row.vreg;
            copy_mv.comp_count = ncomp;
            copy_mv.prec = cur_row.prec;
            ir_.instrs.push_back(copy_mv);

            if (is_const_idx) {
                uint8_t comp = static_cast<uint8_t>(std::clamp<int64_t>(const_idx, 0, static_cast<int64_t>(ncomp) - 1));
                IrInstr mv;
                mv.op = IrOp::Mov;
                mv.dst = patched.vreg;
                mv.dst_mask = static_cast<uint8_t>(1u << comp);
                mv.src0 = new_scalar.vreg;
                for (int c = 0; c < 4; ++c) {
                    mv.swizzle0[c] = 0;
                }
                mv.comp_count = ncomp;
                mv.prec = cur_row.prec;
                ir_.instrs.push_back(mv);
            } else {
                for (uint8_t k = 0; k < ncomp; ++k) {
                    Value k_const = emit_const(static_cast<float>(k), 0, 0, 0, 1, Precision::Float32);
                    Value eq = emit_binop(IrOp::CmpEq, dyn_idx, k_const, loc);
                    uint8_t sk[4] = {k, k, k, k};
                    Value cur_k = swizzle_value(cur_row, sk, 1);
                    Value sel = emit_select(eq, new_scalar, cur_k);
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = patched.vreg;
                    mv.dst_mask = static_cast<uint8_t>(1u << k);
                    mv.src0 = sel.vreg;
                    for (int c = 0; c < 4; ++c) {
                        mv.swizzle0[c] = 0;
                    }
                    mv.comp_count = ncomp;
                    mv.prec = cur_row.prec;
                    ir_.instrs.push_back(mv);
                }
            }
            assign_to_lvalue(*lval.lhs, "=", patched, loc);
            return;
        }
    }

    error(loc, "unsupported assignment target");
}

Lowerer::Value Lowerer::lower_mul(const Value &lhs, const Value &rhs, const SourceLoc &loc) {
    // Matrix * Matrix (row-major M[r] dot col[c])
    if (lhs.type.is_matrix() && rhs.type.is_matrix()) {
        uint8_t rows = lhs.type.rows;
        uint8_t cols = rhs.type.cols;
        uint8_t inner = std::min<uint8_t>(lhs.type.cols, rhs.type.rows);
        Value out;
        out.type = TypeSpec{lhs.type.base, rows, cols, 0, {}};
        out.prec = combine_prec(lhs.prec, rhs.prec);
        out.matrix_rows.resize(rows);
        for (uint8_t r = 0; r < rows && r < lhs.matrix_rows.size(); ++r) {
            Value row_acc = emit_const(0, 0, 0, 0, cols, out.prec);
            for (uint8_t k = 0; k < inner && k < rhs.matrix_rows.size(); ++k) {
                uint8_t swiz[4] = {k, k, k, k};
                Value lhs_rk_in;
                lhs_rk_in.vreg = lhs.matrix_rows[r];
                lhs_rk_in.type = TypeSpec{lhs.type.base, 1, lhs.type.cols, 0, {}};
                lhs_rk_in.prec = lhs.prec;
                Value lhs_rk = swizzle_value(lhs_rk_in, swiz, cols);
                Value rhs_row;
                rhs_row.vreg = rhs.matrix_rows[k];
                rhs_row.type = TypeSpec{rhs.type.base, 1, cols, 0, {}};
                rhs_row.prec = rhs.prec;
                uint32_t next_row = new_vreg();
                IrInstr mad;
                mad.op = IrOp::Mad;
                mad.dst = next_row;
                mad.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
                mad.src0 = lhs_rk.vreg;
                mad.src1 = rhs_row.vreg;
                mad.src2 = row_acc.vreg;
                mad.comp_count = cols;
                mad.prec = out.prec;
                ir_.instrs.push_back(mad);
                row_acc.vreg = next_row;
            }
            out.matrix_rows[r] = row_acc.vreg;
        }
        out.vreg = out.matrix_rows.empty() ? 0 : out.matrix_rows[0];
        return out;
    }

    // Matrix * Scalar / Scalar * Matrix (component-wise scale)
    if (lhs.type.is_matrix() && !rhs.type.is_matrix() && rhs.type.cols == 1) {
        Value out;
        out.type = TypeSpec{lhs.type.base, lhs.type.rows, lhs.type.cols, 0, {}};
        out.prec = combine_prec(lhs.prec, rhs.prec);
        out.matrix_rows.resize(lhs.matrix_rows.size());
        for (size_t r = 0; r < lhs.matrix_rows.size(); ++r) {
            Value row_v;
            row_v.vreg = lhs.matrix_rows[r];
            row_v.type = TypeSpec{lhs.type.base, 1, lhs.type.cols, 0, {}};
            row_v.prec = lhs.prec;
            out.matrix_rows[r] = emit_binop(IrOp::Mul, row_v, rhs, loc).vreg;
        }
        out.vreg = out.matrix_rows.empty() ? 0 : out.matrix_rows[0];
        return out;
    }
    if (!lhs.type.is_matrix() && lhs.type.cols == 1 && rhs.type.is_matrix()) {
        Value out;
        out.type = TypeSpec{rhs.type.base, rhs.type.rows, rhs.type.cols, 0, {}};
        out.prec = combine_prec(lhs.prec, rhs.prec);
        out.matrix_rows.resize(rhs.matrix_rows.size());
        for (size_t r = 0; r < rhs.matrix_rows.size(); ++r) {
            Value row_v;
            row_v.vreg = rhs.matrix_rows[r];
            row_v.type = TypeSpec{rhs.type.base, 1, rhs.type.cols, 0, {}};
            row_v.prec = rhs.prec;
            out.matrix_rows[r] = emit_binop(IrOp::Mul, lhs, row_v, loc).vreg;
        }
        out.vreg = out.matrix_rows.empty() ? 0 : out.matrix_rows[0];
        return out;
    }

    // Matrix * Vector
    if (lhs.type.is_matrix() && !rhs.type.is_matrix()) {
        uint8_t rows = lhs.type.rows;
        Value rvec = splat_or_broadcast(rhs, lhs.type.cols);
        Value out;
        out.vreg = new_vreg();
        out.type = TypeSpec{lhs.type.base, 1, rows, 0, {}};
        out.prec = combine_prec(lhs.prec, rhs.prec);
        for (uint8_t r = 0; r < rows && r < lhs.matrix_rows.size(); ++r) {
            IrInstr dp;
            dp.op = IrOp::Dot;
            dp.dst = out.vreg;
            dp.dst_mask = static_cast<uint8_t>(1u << r);
            dp.src0 = lhs.matrix_rows[r];
            dp.src1 = rvec.vreg;
            dp.comp_count = lhs.type.cols;
            dp.prec = out.prec;
            ir_.instrs.push_back(dp);
        }
        return out;
    }

    // Vector * Matrix
    if (!lhs.type.is_matrix() && rhs.type.is_matrix()) {
        uint8_t cols = rhs.type.cols;
        Value acc = emit_const(0, 0, 0, 0, cols, combine_prec(lhs.prec, rhs.prec));
        for (uint8_t r = 0; r < rhs.type.rows && r < rhs.matrix_rows.size(); ++r) {
            uint32_t bcast = new_vreg();
            IrInstr mv;
            mv.op = IrOp::Mov;
            mv.dst = bcast;
            mv.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
            mv.src0 = lhs.vreg;
            mv.swizzle0[0] = r;
            mv.swizzle0[1] = r;
            mv.swizzle0[2] = r;
            mv.swizzle0[3] = r;
            mv.comp_count = cols;
            mv.prec = acc.prec;
            ir_.instrs.push_back(mv);

            uint32_t next_acc = new_vreg();
            IrInstr mad;
            mad.op = IrOp::Mad;
            mad.dst = next_acc;
            mad.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
            mad.src0 = bcast;
            mad.src1 = rhs.matrix_rows[r];
            mad.src2 = acc.vreg;
            mad.comp_count = cols;
            mad.prec = acc.prec;
            ir_.instrs.push_back(mad);
            acc.vreg = next_acc;
        }
        return acc;
    }

    return emit_binop(IrOp::Mul, lhs, rhs, loc);
}

Lowerer::Value Lowerer::lower_expr(const Expr &expr) {
    switch (expr.kind) {
    case Expr::Kind::IntLit: {
        Value v = emit_const(static_cast<float>(expr.int_val), 0, 0, 0, 1, Precision::Float32);
        v.has_const_int = true;
        v.const_int_val = expr.int_val;
        return v;
    }
    case Expr::Kind::FloatLit:
        return emit_const(static_cast<float>(expr.float_val), 0, 0, 0, 1, Precision::Float32);
    case Expr::Kind::BoolLit: {
        Value v = emit_const(expr.bool_val ? 1.0f : 0.0f, 0, 0, 0, 1, Precision::Float32);
        v.has_const_int = true;
        v.const_int_val = expr.bool_val ? 1 : 0;
        return v;
    }
    case Expr::Kind::Ident:
    case Expr::Kind::Member:
    case Expr::Kind::Index:
        return lower_lvalue_read(expr);

    case Expr::Kind::Assign:
        if (expr.lhs && expr.rhs) {
            Value rv = lower_expr(*expr.rhs);
            assign_to_lvalue(*expr.lhs, expr.op, rv, expr.loc);
            return rv;
        }
        return emit_const(0, 0, 0, 0, 1);

    case Expr::Kind::PostIncDec:
        if (expr.lhs) {
            Value old_v = lower_lvalue_read(*expr.lhs);
            Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, old_v.type.cols, old_v.prec);
            Value nxt = emit_binop(expr.is_inc ? IrOp::Add : IrOp::Sub, old_v, one, expr.loc);
            assign_to_lvalue(*expr.lhs, "=", nxt, expr.loc);
            return old_v;
        }
        return emit_const(0, 0, 0, 0, 1);

    case Expr::Kind::Unary: {
        Value a = expr.lhs ? lower_expr(*expr.lhs) : emit_const(0, 0, 0, 0, 1);
        if (expr.op == "-") {
            return emit_unop(IrOp::Neg, a);
        }
        if (expr.op == "+") {
            return a;
        }
        if (expr.op == "!") {
            Value zero = emit_const(0, 0, 0, 0, a.type.cols, a.prec);
            return emit_binop(IrOp::CmpEq, a, zero, expr.loc);
        }
        if (expr.op == "~") {
            return emit_unop(IrOp::BitNot, a);
        }
        if (expr.op == "++" || expr.op == "--") {
            Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, a.type.cols, a.prec);
            Value nxt = emit_binop(expr.op == "++" ? IrOp::Add : IrOp::Sub, a, one, expr.loc);
            if (expr.lhs) {
                assign_to_lvalue(*expr.lhs, "=", nxt, expr.loc);
            }
            return nxt;
        }
        return a;
    }

    case Expr::Kind::Binary: {
        Value a = expr.lhs ? lower_expr(*expr.lhs) : emit_const(0, 0, 0, 0, 1);
        Value b = expr.rhs ? lower_expr(*expr.rhs) : emit_const(0, 0, 0, 0, 1);
        if (expr.op == "+") return emit_binop(IrOp::Add, a, b, expr.loc);
        if (expr.op == "-") return emit_binop(IrOp::Sub, a, b, expr.loc);
        if (expr.op == "*") return lower_mul(a, b, expr.loc);
        if (expr.op == "/") return emit_binop(IrOp::Div, a, b, expr.loc);
        if (expr.op == "%") return emit_binop(IrOp::Mod, a, b, expr.loc);
        if (expr.op == "<") return emit_binop(IrOp::CmpLt, a, b, expr.loc);
        if (expr.op == "<=") return emit_binop(IrOp::CmpLe, a, b, expr.loc);
        if (expr.op == ">") return emit_binop(IrOp::CmpGt, a, b, expr.loc);
        if (expr.op == ">=") return emit_binop(IrOp::CmpGe, a, b, expr.loc);
        if (expr.op == "==") return emit_binop(IrOp::CmpEq, a, b, expr.loc);
        if (expr.op == "!=") return emit_binop(IrOp::CmpNe, a, b, expr.loc);
        if (expr.op == "&&") {
            Value za = emit_const(0, 0, 0, 0, a.type.cols, a.prec);
            Value zb = emit_const(0, 0, 0, 0, b.type.cols, b.prec);
            Value ba = emit_binop(IrOp::CmpNe, a, za, expr.loc);
            Value bb = emit_binop(IrOp::CmpNe, b, zb, expr.loc);
            return emit_binop(IrOp::Min, ba, bb, expr.loc);
        }
        if (expr.op == "||") {
            Value za = emit_const(0, 0, 0, 0, a.type.cols, a.prec);
            Value zb = emit_const(0, 0, 0, 0, b.type.cols, b.prec);
            Value ba = emit_binop(IrOp::CmpNe, a, za, expr.loc);
            Value bb = emit_binop(IrOp::CmpNe, b, zb, expr.loc);
            return emit_binop(IrOp::Max, ba, bb, expr.loc);
        }
        if (expr.op == "&") return emit_binop(IrOp::BitAnd, a, b, expr.loc);
        if (expr.op == "|") return emit_binop(IrOp::BitOr, a, b, expr.loc);
        if (expr.op == "^") return emit_binop(IrOp::BitXor, a, b, expr.loc);
        if (expr.op == ",") return b;
        return a;
    }

    case Expr::Kind::Ternary: {
        Value c = expr.cond ? lower_expr(*expr.cond) : emit_const(1, 1, 1, 1, 1);
        Value t = expr.lhs ? lower_expr(*expr.lhs) : emit_const(0, 0, 0, 0, 1);
        Value f = expr.rhs ? lower_expr(*expr.rhs) : emit_const(0, 0, 0, 0, 1);
        return emit_select(c, t, f);
    }

    case Expr::Kind::Cast: {
        Value v = expr.lhs ? lower_expr(*expr.lhs) : emit_const(0, 0, 0, 0, 1);
        if (expr.cast_type.is_matrix()) {
            return lower_constructor(expr.cast_type, {v}, expr.loc);
        }
        v.prec = prec_for(expr.cast_type);
        if (expr.cast_type.cols > 1 && v.type.cols == 1) {
            return splat_or_broadcast(v, expr.cast_type.cols);
        }
        if (expr.cast_type.cols >= 1 && expr.cast_type.cols < v.type.cols) {
            uint8_t swiz[4] = {0, 1, 2, 3};
            return swizzle_value(v, swiz, expr.cast_type.cols);
        }
        return v;
    }

    case Expr::Kind::Call:
        return lower_call(expr);

    case Expr::Kind::InitList:
        if (!expr.args.empty()) {
            return lower_expr(*expr.args[0]);
        }
        return emit_const(0, 0, 0, 0, 1);
    }
    return emit_const(0, 0, 0, 0, 1);
}

Lowerer::Value Lowerer::lower_constructor(const TypeSpec &ty, const std::vector<Value> &args, const SourceLoc &loc) {
    if (ty.is_matrix()) {
        Value out;
        out.type = ty;
        out.prec = prec_for(ty);
        out.matrix_rows.resize(ty.rows);
        for (uint8_t r = 0; r < ty.rows; ++r) {
            out.matrix_rows[r] = new_vreg();
        }
        // Matrix-from-matrix narrowing/widening (e.g. float3x3(float4x4))
        if (args.size() == 1 && args[0].type.is_matrix() && !args[0].matrix_rows.empty()) {
            for (uint8_t r = 0; r < ty.rows; ++r) {
                if (r < args[0].matrix_rows.size()) {
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = out.matrix_rows[r];
                    mv.dst_mask = static_cast<uint8_t>((1u << ty.cols) - 1u);
                    mv.src0 = args[0].matrix_rows[r];
                    mv.comp_count = ty.cols;
                    mv.prec = out.prec;
                    ir_.instrs.push_back(mv);
                } else {
                    Value row_id = emit_const(r == 0 ? 1.0f : 0.0f, r == 1 ? 1.0f : 0.0f,
                                              r == 2 ? 1.0f : 0.0f, r == 3 ? 1.0f : 0.0f, ty.cols, out.prec);
                    out.matrix_rows[r] = row_id.vreg;
                }
            }
            out.vreg = out.matrix_rows[0];
            return out;
        }
        // Row-vector arguments e.g. float3x3(T, B, N)
        if (args.size() == ty.rows && args[0].type.cols >= ty.cols) {
            for (uint8_t r = 0; r < ty.rows; ++r) {
                Value row = splat_or_broadcast(args[r], ty.cols);
                IrInstr mv;
                mv.op = IrOp::Mov;
                mv.dst = out.matrix_rows[r];
                mv.dst_mask = static_cast<uint8_t>((1u << ty.cols) - 1u);
                mv.src0 = row.vreg;
                mv.comp_count = ty.cols;
                mv.prec = out.prec;
                ir_.instrs.push_back(mv);
            }
            out.vreg = out.matrix_rows[0];
            return out;
        }
        // Scalar/flat stream of matrix elements
        uint8_t cur_r = 0;
        uint8_t cur_c = 0;
        for (const auto &a : args) {
            for (uint8_t c = 0; c < a.type.cols && cur_r < ty.rows; ++c) {
                IrInstr mv;
                mv.op = IrOp::Mov;
                mv.dst = out.matrix_rows[cur_r];
                mv.dst_mask = static_cast<uint8_t>(1u << cur_c);
                mv.src0 = a.vreg;
                for (int k = 0; k < 4; ++k) {
                    mv.swizzle0[k] = c;
                }
                mv.comp_count = ty.cols;
                mv.prec = out.prec;
                ir_.instrs.push_back(mv);
                if (++cur_c >= ty.cols) {
                    cur_c = 0;
                    ++cur_r;
                }
            }
        }
        out.vreg = out.matrix_rows[0];
        return out;
    }

    if (args.empty()) {
        return emit_const(0, 0, 0, 0, ty.cols, prec_for(ty));
    }
    if (args.size() == 1 && args[0].type.cols == 1) {
        Value res = splat_or_broadcast(args[0], ty.cols);
        res.type = ty;
        res.prec = prec_for(ty);
        return res;
    }

    Value out;
    out.vreg = new_vreg();
    out.type = ty;
    out.prec = prec_for(ty);

    uint8_t cur_comp = 0;
    for (const auto &a : args) {
        for (uint8_t c = 0; c < a.type.cols && cur_comp < ty.cols; ++c) {
            IrInstr mv;
            mv.op = IrOp::Mov;
            mv.dst = out.vreg;
            mv.dst_mask = static_cast<uint8_t>(1u << cur_comp);
            mv.src0 = a.vreg;
            for (int k = 0; k < 4; ++k) {
                mv.swizzle0[k] = c;
            }
            mv.comp_count = ty.cols;
            mv.prec = out.prec;
            ir_.instrs.push_back(mv);
            ++cur_comp;
        }
    }
    if (cur_comp < ty.cols) {
        (void)loc;
    }
    return out;
}

Lowerer::Value Lowerer::lower_call(const Expr &call) {
    // Handle intrinsic with out-parameters before argument evaluation writeback
    if (to_lower_str(call.name) == "sincos" && call.args.size() >= 3) {
        Value angle = lower_expr(*call.args[0]);
        Value s = lower_trig(angle, false, call.loc);
        Value c = lower_trig(angle, true, call.loc);
        assign_to_lvalue(*call.args[1], "=", s, call.loc);
        assign_to_lvalue(*call.args[2], "=", c, call.loc);
        return emit_const(0, 0, 0, 0, 1);
    }

    std::vector<Value> args;
    args.reserve(call.args.size());
    for (const auto &a : call.args) {
        args.push_back(lower_expr(*a));
    }

    TypeSpec ctor_ty;
    if (parse_type_name(call.name, ctor_ty)) {
        return lower_constructor(ctor_ty, args, call.loc);
    }

    if (const FuncDecl *fn = find_function(call.name, args.size())) {
        if (inline_depth_ < 16) {
            ++inline_depth_;
            push_scope();
            for (size_t i = 0; i < fn->params.size() && i < args.size(); ++i) {
                if (fn->params[i].type.is_sampler() || args[i].sampler_index >= 0) {
                    VarSlot ps;
                    ps.kind = VarSlot::Kind::Sampler;
                    ps.type = fn->params[i].type;
                    uint32_t sidx = (args[i].sampler_index >= 0) ? static_cast<uint32_t>(args[i].sampler_index) : 0;
                    ps.io_index = sidx;
                    ps.sampler_indices = {sidx};
                    bind_var(fn->params[i].name, std::move(ps));
                } else {
                    VarSlot ps = create_local_slot(fn->params[i].name, fn->params[i].type);
                    if (fn->params[i].direction != SCE_SHACCCG_PARAMETER_DIRECTION_OUT) {
                        write_slot(ps, args[i]);
                    }
                    bind_var(fn->params[i].name, std::move(ps));
                }
            }
            VarSlot saved_ret = return_slot_;
            bool saved_has_ret = has_return_slot_;
            uint32_t inline_ret_lbl = new_label();
            inline_ret_labels_.push_back(inline_ret_lbl);
            if (!fn->return_type.is_void()) {
                return_slot_ = create_local_slot("$inline_ret", fn->return_type);
                has_return_slot_ = true;
            } else {
                has_return_slot_ = false;
            }
            if (fn->body) {
                lower_stmt(*fn->body);
            }
            IrInstr ret_lbl_ins;
            ret_lbl_ins.op = IrOp::Label;
            ret_lbl_ins.imm_index = inline_ret_lbl;
            ir_.instrs.push_back(ret_lbl_ins);
            inline_ret_labels_.pop_back();
            // Write back out / inout parameters to caller lvalues
            for (size_t i = 0; i < fn->params.size() && i < call.args.size(); ++i) {
                if (fn->params[i].direction == SCE_SHACCCG_PARAMETER_DIRECTION_OUT ||
                    fn->params[i].direction == SCE_SHACCCG_PARAMETER_DIRECTION_INOUT) {
                    VarSlot *ps = lookup_var(fn->params[i].name);
                    if (ps) {
                        assign_to_lvalue(*call.args[i], "=", read_slot(*ps), call.loc);
                    }
                }
            }
            Value ret_val = has_return_slot_ ? read_slot(return_slot_) : emit_const(0, 0, 0, 0, 1);
            return_slot_ = saved_ret;
            has_return_slot_ = saved_has_ret;
            pop_scope();
            --inline_depth_;
            return ret_val;
        }
    }

    return lower_builtin_call(call.name, args, call.loc);
}

Lowerer::Value Lowerer::lower_builtin_call(const std::string &name, const std::vector<Value> &args, const SourceLoc &loc) {
    std::string lname = to_lower_str(name);

    if (lname == "mul" && args.size() >= 2) {
        return lower_mul(args[0], args[1], loc);
    }
    if (lname == "transpose" && !args.empty() && args[0].type.is_matrix()) {
        const Value &m = args[0];
        Value out;
        out.type = TypeSpec{m.type.base, m.type.cols, m.type.rows, 0, {}};
        out.prec = m.prec;
        out.matrix_rows.resize(out.type.rows);
        for (uint8_t r = 0; r < out.type.rows; ++r) {
            out.matrix_rows[r] = new_vreg();
            for (uint8_t c = 0; c < out.type.cols && c < m.matrix_rows.size(); ++c) {
                IrInstr mv;
                mv.op = IrOp::Mov;
                mv.dst = out.matrix_rows[r];
                mv.dst_mask = static_cast<uint8_t>(1u << c);
                mv.src0 = m.matrix_rows[c];
                for (int k = 0; k < 4; ++k) {
                    mv.swizzle0[k] = r;
                }
                mv.comp_count = out.type.cols;
                mv.prec = out.prec;
                ir_.instrs.push_back(mv);
            }
        }
        out.vreg = out.matrix_rows.empty() ? 0 : out.matrix_rows[0];
        return out;
    }
    if ((lname == "mad" || lname == "fma") && args.size() >= 3) {
        uint8_t cols = std::max({args[0].type.cols, args[1].type.cols, args[2].type.cols});
        Value va = splat_or_broadcast(args[0], cols);
        Value vb = splat_or_broadcast(args[1], cols);
        Value vc = splat_or_broadcast(args[2], cols);
        Value out;
        out.vreg = new_vreg();
        out.type = va.type;
        out.prec = combine_prec(combine_prec(va.prec, vb.prec), vc.prec);
        IrInstr ins;
        ins.op = IrOp::Mad;
        ins.dst = out.vreg;
        ins.dst_mask = static_cast<uint8_t>((1u << cols) - 1u);
        ins.src0 = va.vreg;
        ins.src1 = vb.vreg;
        ins.src2 = vc.vreg;
        ins.comp_count = cols;
        ins.prec = out.prec;
        ir_.instrs.push_back(ins);
        return out;
    }
    if (lname == "dot" && args.size() >= 2) {
        uint8_t cols = std::max(args[0].type.cols, args[1].type.cols);
        Value a = splat_or_broadcast(args[0], cols);
        Value b = splat_or_broadcast(args[1], cols);
        Value out;
        out.vreg = new_vreg();
        out.type = TypeSpec{BaseKind::Float, 1, 1, 0, {}};
        out.prec = combine_prec(a.prec, b.prec);
        IrInstr dp;
        dp.op = IrOp::Dot;
        dp.dst = out.vreg;
        dp.dst_mask = 1;
        dp.src0 = a.vreg;
        dp.src1 = b.vreg;
        dp.comp_count = cols;
        dp.prec = out.prec;
        ir_.instrs.push_back(dp);
        return out;
    }
    if (lname == "cross" && args.size() >= 2) {
        // (a.yzx * b.zxy) - (a.zxy * b.yzx)
        Value a = splat_or_broadcast(args[0], 3);
        Value b = splat_or_broadcast(args[1], 3);
        const uint8_t yzx[4] = {1, 2, 0, 3};
        const uint8_t zxy[4] = {2, 0, 1, 3};
        Value a_yzx = swizzle_value(a, yzx, 3);
        Value b_zxy = swizzle_value(b, zxy, 3);
        Value a_zxy = swizzle_value(a, zxy, 3);
        Value b_yzx = swizzle_value(b, yzx, 3);
        return emit_binop(IrOp::Sub, emit_binop(IrOp::Mul, a_yzx, b_zxy, loc),
                          emit_binop(IrOp::Mul, a_zxy, b_yzx, loc), loc);
    }
    if (lname == "normalize" && !args.empty()) {
        Value d = lower_builtin_call("dot", {args[0], args[0]}, loc);
        Value eps = emit_const(1e-8f, 1e-8f, 1e-8f, 1e-8f, 1, d.prec);
        Value inv_len = emit_unop(IrOp::Rsq, emit_binop(IrOp::Max, d, eps, loc));
        return emit_binop(IrOp::Mul, args[0], inv_len, loc);
    }
    if (lname == "length" && !args.empty()) {
        Value d = lower_builtin_call("dot", {args[0], args[0]}, loc);
        return emit_unop(IrOp::Sqrt, d);
    }
    if (lname == "distance" && args.size() >= 2) {
        return lower_builtin_call("length", {emit_binop(IrOp::Sub, args[0], args[1], loc)}, loc);
    }
    if (lname == "reflect" && args.size() >= 2) {
        // I - 2.0 * dot(I, N) * N
        Value d = lower_builtin_call("dot", {args[0], args[1]}, loc);
        Value two = emit_const(2.0f, 2.0f, 2.0f, 2.0f, 1);
        Value k = emit_binop(IrOp::Mul, two, d, loc);
        return emit_binop(IrOp::Sub, args[0], emit_binop(IrOp::Mul, k, args[1], loc), loc);
    }
    if (lname == "refract" && args.size() >= 3) {
        // Mesa 3D / GLSL clean-room Snell refraction:
        // ndoti = dot(N, I); k = 1 - eta*eta*(1 - ndoti*ndoti); k < 0 ? 0 : eta*I - (eta*ndoti + sqrt(max(k,0)))*N
        Value ndoti = lower_builtin_call("dot", {args[1], args[0]}, loc);
        Value eta = args[2];
        Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, 1);
        Value zero = emit_const(0.0f, 0.0f, 0.0f, 0.0f, 1);
        Value eta2 = emit_binop(IrOp::Mul, eta, eta, loc);
        Value ndoti2 = emit_binop(IrOp::Mul, ndoti, ndoti, loc);
        Value k = emit_binop(IrOp::Sub, one, emit_binop(IrOp::Mul, eta2, emit_binop(IrOp::Sub, one, ndoti2, loc), loc), loc);
        Value k_clamped = emit_binop(IrOp::Max, k, zero, loc);
        Value sqrt_k = emit_unop(IrOp::Sqrt, k_clamped);
        Value eta_ndoti = emit_binop(IrOp::Mul, eta, ndoti, loc);
        Value term = emit_binop(IrOp::Add, eta_ndoti, sqrt_k, loc);
        Value refr = emit_binop(IrOp::Sub, emit_binop(IrOp::Mul, eta, args[0], loc),
                                emit_binop(IrOp::Mul, term, args[1], loc), loc);
        Value valid = emit_binop(IrOp::CmpGe, k, zero, loc);
        Value zvec = emit_const(0.0f, 0.0f, 0.0f, 0.0f, refr.type.cols, refr.prec);
        return emit_select(valid, refr, zvec);
    }
    if (lname == "faceforward" && args.size() >= 3) {
        Value d = lower_builtin_call("dot", {args[2], args[1]}, loc);
        Value zero = emit_const(0.0f, 0.0f, 0.0f, 0.0f, 1);
        Value cond = emit_binop(IrOp::CmpLt, d, zero, loc);
        return emit_select(cond, args[0], emit_unop(IrOp::Neg, args[0]));
    }
    if (lname == "lit" && args.size() >= 3) {
        Value zero = emit_const(0.0f, 0.0f, 0.0f, 0.0f, 1);
        Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, 1);
        Value diff = emit_binop(IrOp::Max, args[0], zero, loc);
        Value spec_cond = emit_binop(IrOp::Min,
                                     emit_binop(IrOp::CmpGt, args[0], zero, loc),
                                     emit_binop(IrOp::CmpGt, args[1], zero, loc), loc);
        Value spec_pow = lower_builtin_call("pow", {emit_binop(IrOp::Max, args[1], zero, loc), args[2]}, loc);
        Value spec = emit_select(spec_cond, spec_pow, zero);
        return lower_constructor(TypeSpec{BaseKind::Float, 1, 4, 0, {}}, {one, diff, spec, one}, loc);
    }
    if ((lname == "lerp" || lname == "mix") && args.size() >= 3) {
        // a + t * (b - a)
        Value diff = emit_binop(IrOp::Sub, args[1], args[0], loc);
        return emit_binop(IrOp::Add, args[0], emit_binop(IrOp::Mul, args[2], diff, loc), loc);
    }
    if (lname == "clamp" && args.size() >= 3) {
        return emit_binop(IrOp::Min, emit_binop(IrOp::Max, args[0], args[1], loc), args[2], loc);
    }
    if (lname == "saturate" && !args.empty()) {
        Value z = emit_const(0.0f, 0.0f, 0.0f, 0.0f, args[0].type.cols, args[0].prec);
        Value o = emit_const(1.0f, 1.0f, 1.0f, 1.0f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Min, emit_binop(IrOp::Max, args[0], z, loc), o, loc);
    }
    if (lname == "min" && args.size() >= 2) return emit_binop(IrOp::Min, args[0], args[1], loc);
    if (lname == "max" && args.size() >= 2) return emit_binop(IrOp::Max, args[0], args[1], loc);
    if (lname == "abs" && !args.empty()) return emit_unop(IrOp::Abs, args[0]);
    if (lname == "floor" && !args.empty()) return emit_unop(IrOp::Floor, args[0]);
    if ((lname == "frac" || lname == "fract") && !args.empty()) return emit_unop(IrOp::Frac, args[0]);
    if (lname == "trunc" && !args.empty()) return emit_unop(IrOp::Trunc, args[0]);
    if (lname == "round" && !args.empty()) return emit_unop(IrOp::Round, args[0]);
    if (lname == "sign" && !args.empty()) return emit_unop(IrOp::Sign, args[0]);
    if (lname == "ceil" && !args.empty()) {
        return emit_unop(IrOp::Neg, emit_unop(IrOp::Floor, emit_unop(IrOp::Neg, args[0])));
    }
    if ((lname == "fmod" || lname == "mod") && args.size() >= 2) {
        if (lname == "mod") {
            // GLSL mod(x, y) = x - y * floor(x / y)
            Value q = emit_unop(IrOp::Floor, emit_binop(IrOp::Div, args[0], args[1], loc));
            return emit_binop(IrOp::Sub, args[0], emit_binop(IrOp::Mul, args[1], q, loc), loc);
        }
        return emit_binop(IrOp::Mod, args[0], args[1], loc);
    }
    if (lname == "sqrt" && !args.empty()) return emit_unop(IrOp::Sqrt, args[0]);
    if ((lname == "rsqrt" || lname == "inversesqrt") && !args.empty()) return emit_unop(IrOp::Rsq, args[0]);
    if (lname == "rcp" && !args.empty()) return emit_unop(IrOp::Rcp, args[0]);
    if (lname == "sin" && !args.empty()) return lower_trig(args[0], false, loc);
    if (lname == "cos" && !args.empty()) return lower_trig(args[0], true, loc);
    if (lname == "tan" && !args.empty()) {
        return emit_binop(IrOp::Div, lower_trig(args[0], false, loc), lower_trig(args[0], true, loc), loc);
    }
    if (lname == "exp2" && !args.empty()) return emit_unop(IrOp::Exp2, args[0]);
    if (lname == "log2" && !args.empty()) return emit_unop(IrOp::Log2, args[0]);
    if (lname == "exp" && !args.empty()) {
        Value log2e = emit_const(1.44269504089f, 1.44269504089f, 1.44269504089f, 1.44269504089f, args[0].type.cols, args[0].prec);
        return emit_unop(IrOp::Exp2, emit_binop(IrOp::Mul, args[0], log2e, loc));
    }
    if (lname == "log" && !args.empty()) {
        Value ln2 = emit_const(0.69314718056f, 0.69314718056f, 0.69314718056f, 0.69314718056f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Mul, emit_unop(IrOp::Log2, args[0]), ln2, loc);
    }
    if (lname == "log10" && !args.empty()) {
        Value l10_2 = emit_const(0.30102999566f, 0.30102999566f, 0.30102999566f, 0.30102999566f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Mul, emit_unop(IrOp::Log2, args[0]), l10_2, loc);
    }
    if (lname == "pow" && args.size() >= 2) {
        Value eps = emit_const(1e-6f, 1e-6f, 1e-6f, 1e-6f, args[0].type.cols, args[0].prec);
        Value base = emit_binop(IrOp::Max, emit_unop(IrOp::Abs, args[0]), eps, loc);
        return emit_unop(IrOp::Exp2, emit_binop(IrOp::Mul, emit_unop(IrOp::Log2, base), args[1], loc));
    }
    if (lname == "asin" && !args.empty()) {
        // Standard Mesa 3D / Abramowitz-Stegun polynomial minimax approximation
        uint8_t c = args[0].type.cols;
        Precision p = args[0].prec;
        Value x = args[0];
        Value ax = emit_unop(IrOp::Abs, x);
        Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, c, p);
        Value c0 = emit_const(1.5707288f, 1.5707288f, 1.5707288f, 1.5707288f, c, p);
        Value c1 = emit_const(-0.2121144f, -0.2121144f, -0.2121144f, -0.2121144f, c, p);
        Value c2 = emit_const(0.0742610f, 0.0742610f, 0.0742610f, 0.0742610f, c, p);
        Value c3 = emit_const(-0.0187293f, -0.0187293f, -0.0187293f, -0.0187293f, c, p);
        Value half_pi = emit_const(1.57079632679f, 1.57079632679f, 1.57079632679f, 1.57079632679f, c, p);
        Value poly = emit_binop(IrOp::Add, c2, emit_binop(IrOp::Mul, c3, ax, loc), loc);
        poly = emit_binop(IrOp::Add, c1, emit_binop(IrOp::Mul, poly, ax, loc), loc);
        poly = emit_binop(IrOp::Add, c0, emit_binop(IrOp::Mul, poly, ax, loc), loc);
        Value r = emit_binop(IrOp::Sub, half_pi, emit_binop(IrOp::Mul, emit_unop(IrOp::Sqrt, emit_binop(IrOp::Sub, one, ax, loc)), poly, loc), loc);
        return emit_binop(IrOp::Mul, emit_unop(IrOp::Sign, x), r, loc);
    }
    if (lname == "acos" && !args.empty()) {
        uint8_t c = args[0].type.cols;
        Precision p = args[0].prec;
        Value half_pi = emit_const(1.57079632679f, 1.57079632679f, 1.57079632679f, 1.57079632679f, c, p);
        return emit_binop(IrOp::Sub, half_pi, lower_builtin_call("asin", args, loc), loc);
    }
    if (lname == "atan" && !args.empty()) {
        uint8_t c = args[0].type.cols;
        Precision p = args[0].prec;
        Value x = args[0];
        Value x2 = emit_binop(IrOp::Mul, x, x, loc);
        Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, c, p);
        return lower_builtin_call("asin", {emit_binop(IrOp::Mul, x, emit_unop(IrOp::Rsq, emit_binop(IrOp::Add, one, x2, loc)), loc)}, loc);
    }
    if (lname == "atan2" && args.size() >= 2) {
        // Standard Mesa 3D quadrant-aware atan2(y, x)
        uint8_t c = std::max(args[0].type.cols, args[1].type.cols);
        Precision p = combine_prec(args[0].prec, args[1].prec);
        Value y = splat_or_broadcast(args[0], c);
        Value x = splat_or_broadcast(args[1], c);
        Value ax = emit_unop(IrOp::Abs, x);
        Value ay = emit_unop(IrOp::Abs, y);
        Value eps = emit_const(1e-7f, 1e-7f, 1e-7f, 1e-7f, c, p);
        Value zero = emit_const(0.0f, 0.0f, 0.0f, 0.0f, c, p);
        Value pi = emit_const(3.14159265359f, 3.14159265359f, 3.14159265359f, 3.14159265359f, c, p);
        Value half_pi = emit_const(1.57079632679f, 1.57079632679f, 1.57079632679f, 1.57079632679f, c, p);
        Value t0 = emit_binop(IrOp::Min, ax, ay, loc);
        Value t1 = emit_binop(IrOp::Max, emit_binop(IrOp::Max, ax, ay, loc), eps, loc);
        Value a = emit_binop(IrOp::Div, t0, t1, loc);
        Value s = emit_binop(IrOp::Mul, a, a, loc);
        Value k1 = emit_const(-0.0464964749f, -0.0464964749f, -0.0464964749f, -0.0464964749f, c, p);
        Value k2 = emit_const(0.15931422f, 0.15931422f, 0.15931422f, 0.15931422f, c, p);
        Value k3 = emit_const(-0.327622764f, -0.327622764f, -0.327622764f, -0.327622764f, c, p);
        Value r = emit_binop(IrOp::Add, k2, emit_binop(IrOp::Mul, k1, s, loc), loc);
        r = emit_binop(IrOp::Add, k3, emit_binop(IrOp::Mul, r, s, loc), loc);
        r = emit_binop(IrOp::Add, a, emit_binop(IrOp::Mul, emit_binop(IrOp::Mul, r, s, loc), a, loc), loc);
        Value swap_cond = emit_binop(IrOp::CmpGt, ay, ax, loc);
        r = emit_select(swap_cond, emit_binop(IrOp::Sub, half_pi, r, loc), r);
        Value xneg = emit_binop(IrOp::CmpLt, x, zero, loc);
        r = emit_select(xneg, emit_binop(IrOp::Sub, pi, r, loc), r);
        Value yneg = emit_binop(IrOp::CmpLt, y, zero, loc);
        return emit_select(yneg, emit_unop(IrOp::Neg, r), r);
    }
    if (lname == "sinh" && !args.empty()) {
        Value half = emit_const(0.5f, 0.5f, 0.5f, 0.5f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Mul, half,
                          emit_binop(IrOp::Sub, lower_builtin_call("exp", args, loc),
                                     lower_builtin_call("exp", {emit_unop(IrOp::Neg, args[0])}, loc), loc), loc);
    }
    if (lname == "cosh" && !args.empty()) {
        Value half = emit_const(0.5f, 0.5f, 0.5f, 0.5f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Mul, half,
                          emit_binop(IrOp::Add, lower_builtin_call("exp", args, loc),
                                     lower_builtin_call("exp", {emit_unop(IrOp::Neg, args[0])}, loc), loc), loc);
    }
    if (lname == "tanh" && !args.empty()) {
        Value two = emit_const(2.0f, 2.0f, 2.0f, 2.0f, args[0].type.cols, args[0].prec);
        Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, args[0].type.cols, args[0].prec);
        Value e2x = lower_builtin_call("exp", {emit_binop(IrOp::Mul, two, args[0], loc)}, loc);
        return emit_binop(IrOp::Div, emit_binop(IrOp::Sub, e2x, one, loc), emit_binop(IrOp::Add, e2x, one, loc), loc);
    }
    if (lname == "radians" && !args.empty()) {
        Value k = emit_const(0.01745329252f, 0.01745329252f, 0.01745329252f, 0.01745329252f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Mul, args[0], k, loc);
    }
    if (lname == "degrees" && !args.empty()) {
        Value k = emit_const(57.2957795131f, 57.2957795131f, 57.2957795131f, 57.2957795131f, args[0].type.cols, args[0].prec);
        return emit_binop(IrOp::Mul, args[0], k, loc);
    }
    if (lname == "step" && args.size() >= 2) {
        return emit_binop(IrOp::CmpGe, args[1], args[0], loc);
    }
    if (lname == "smoothstep" && args.size() >= 3) {
        Value diff = emit_binop(IrOp::Sub, args[1], args[0], loc);
        Value t = lower_builtin_call("saturate", {emit_binop(IrOp::Div, emit_binop(IrOp::Sub, args[2], args[0], loc), diff, loc)}, loc);
        Value three = emit_const(3.0f, 3.0f, 3.0f, 3.0f, t.type.cols, t.prec);
        Value two = emit_const(2.0f, 2.0f, 2.0f, 2.0f, t.type.cols, t.prec);
        return emit_binop(IrOp::Mul, emit_binop(IrOp::Mul, t, t, loc),
                          emit_binop(IrOp::Sub, three, emit_binop(IrOp::Mul, two, t, loc), loc), loc);
    }
    if ((lname == "any" || lname == "all") && !args.empty()) {
        const Value &v = args[0];
        Value zero = emit_const(0.0f, 0.0f, 0.0f, 0.0f, v.type.cols, v.prec);
        Value nonzero = emit_binop(IrOp::CmpNe, v, zero, loc);
        uint8_t s0[4] = {0, 0, 0, 0};
        Value acc = swizzle_value(nonzero, s0, 1);
        for (uint8_t c = 1; c < v.type.cols; ++c) {
            uint8_t sc[4] = {c, c, c, c};
            Value elem = swizzle_value(nonzero, sc, 1);
            acc = emit_binop(lname == "any" ? IrOp::Max : IrOp::Min, acc, elem, loc);
        }
        return acc;
    }
    if (lname == "clip" && !args.empty()) {
        // Discard pixel if any component of x < 0
        Value zero = emit_const(0.0f, 0.0f, 0.0f, 0.0f, args[0].type.cols, args[0].prec);
        Value neg_mask = emit_binop(IrOp::CmpLt, args[0], zero, loc);
        Value any_neg = lower_builtin_call("any", {neg_mask}, loc);
        uint32_t keep_lbl = new_label();
        IrInstr br;
        br.op = IrOp::BranchIfZero;
        br.src0 = any_neg.vreg;
        br.imm_index = keep_lbl;
        ir_.instrs.push_back(br);

        ir_.uses_discard = true;
        IrInstr disc;
        disc.op = IrOp::Discard;
        ir_.instrs.push_back(disc);

        IrInstr kl;
        kl.op = IrOp::Label;
        kl.imm_index = keep_lbl;
        ir_.instrs.push_back(kl);
        return emit_const(0, 0, 0, 0, 1);
    }
    if ((lname == "ddx" || lname == "dfdx") && !args.empty()) {
        return emit_unop(IrOp::Ddx, args[0]);
    }
    if ((lname == "ddy" || lname == "dfdy") && !args.empty()) {
        return emit_unop(IrOp::Ddy, args[0]);
    }
    if (lname == "fwidth" && !args.empty()) {
        return emit_binop(IrOp::Add, emit_unop(IrOp::Abs, emit_unop(IrOp::Ddx, args[0])),
                          emit_unop(IrOp::Abs, emit_unop(IrOp::Ddy, args[0])), loc);
    }
    if ((lname == "isfinite" || lname == "isinf" || lname == "isnan") && !args.empty()) {
        Value eq = emit_binop(IrOp::CmpEq, args[0], args[0], loc);
        if (lname == "isnan") {
            Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, eq.type.cols, eq.prec);
            return emit_binop(IrOp::Sub, one, eq, loc);
        }
        if (lname == "isinf") {
            return emit_const(0.0f, 0.0f, 0.0f, 0.0f, eq.type.cols, eq.prec);
        }
        return eq;
    }
    if ((lname == "asfloat" || lname == "asint" || lname == "asuint") && !args.empty()) {
        return args[0];
    }
    if ((lname == "tex1d" || lname == "tex1dproj" || lname == "tex1dlod" || lname == "tex1dgrad" ||
         lname == "tex2d" || lname == "tex2dproj" || lname == "tex2dbias" || lname == "tex2dlod" || lname == "tex2dgrad" || lname == "tex2dfetch" ||
         lname == "tex3d" || lname == "tex3dproj" || lname == "tex3dlod" || lname == "tex3dgrad" ||
         lname == "texcube" || lname == "texcubebias" || lname == "texcubelod" || lname == "texcubegrad" ||
         lname == "texture1d" || lname == "texture2d" || lname == "texture2dproj" || lname == "texture2dlod" ||
         lname == "texture3d" || lname == "texturecube") &&
        args.size() >= 2) {
        bool is_cube = (lname.find("cube") != std::string::npos);
        bool is_1d = (lname.find("1d") != std::string::npos);
        bool is_3d = (lname.find("3d") != std::string::npos);
        bool is_proj = (lname.find("proj") != std::string::npos);
        uint8_t lod_mode = 0;
        if (lname.find("bias") != std::string::npos) lod_mode = 1;
        else if (lname.find("lod") != std::string::npos) lod_mode = 2;
        else if (lname.find("grad") != std::string::npos || args.size() >= 4) lod_mode = 3;

        uint32_t smp_idx = (args[0].sampler_index >= 0) ? static_cast<uint32_t>(args[0].sampler_index) : 0;
        if (smp_idx < ir_.samplers.size()) {
            ir_.samplers[smp_idx].is_dependent = true;
        }

        Value coords = args[1];
        if (is_proj && !is_cube) {
            uint8_t denom_comp = (coords.type.cols >= 4) ? 3 : (coords.type.cols >= 3 ? 2 : 1);
            uint8_t sw_w[4] = {denom_comp, denom_comp, denom_comp, denom_comp};
            Value denom = swizzle_value(coords, sw_w, is_1d ? 1 : (is_3d ? 3 : 2));
            uint8_t sw_xy[4] = {0, 1, 2, 3};
            Value numer = swizzle_value(coords, sw_xy, is_1d ? 1 : (is_3d ? 3 : 2));
            coords = emit_binop(IrOp::Div, numer, denom, loc);
        }

        Value out;
        out.vreg = new_vreg();
        out.type = TypeSpec{BaseKind::Float, 1, 4, 0, {}};
        out.prec = Precision::Float32;

        IrInstr smp;
        if (is_cube) {
            smp.op = IrOp::TexCube;
            smp.tex_dim = 3;
        } else if (is_3d) {
            smp.op = IrOp::Tex3D;
            smp.tex_dim = 2;
        } else if (is_1d) {
            smp.op = IrOp::Tex1D;
            smp.tex_dim = 0;
        } else {
            smp.op = IrOp::Tex2D;
            smp.tex_dim = 1;
        }
        smp.tex_lod_mode = lod_mode;
        smp.dst = out.vreg;
        smp.dst_mask = 0xF;
        smp.src0 = coords.vreg;
        smp.comp_count = 4;
        smp.prec = Precision::Float32;
        smp.imm_index = smp_idx;
        smp.is_cube_tex = is_cube;
        ir_.instrs.push_back(smp);
        return out;
    }

    error(loc, "unsupported function or intrinsic '" + name + "'");
    return emit_const(0, 0, 0, 0, 4);
}

Lowerer::Value Lowerer::lower_trig(const Value &angle, bool is_cos, const SourceLoc &loc) {
    // Clean-room triangle-wave domain fold to [-pi/2, pi/2] + degree-9 odd minimax polynomial
    // (derived from Mesa 3D range reduction + Cephes/minimax odd sin approximation).
    const uint8_t c = angle.type.cols > 0 ? angle.type.cols : 1;
    const Precision p = angle.prec;
    Value inv_2pi = emit_const(0.159154943f, 0.159154943f, 0.159154943f, 0.159154943f, c, p);
    Value two_pi = emit_const(6.283185307f, 6.283185307f, 6.283185307f, 6.283185307f, c, p);
    Value qtr = emit_const(0.25f, 0.25f, 0.25f, 0.25f, c, p);
    Value half = emit_const(0.5f, 0.5f, 0.5f, 0.5f, c, p);

    Value u = emit_binop(IrOp::Mul, angle, inv_2pi, loc);
    if (!is_cos) {
        u = emit_binop(IrOp::Sub, u, qtr, loc);
    }
    Value f = emit_unop(IrOp::Frac, u);
    Value tri = emit_binop(IrOp::Sub, emit_unop(IrOp::Abs, emit_binop(IrOp::Sub, f, half, loc)), qtr, loc);
    Value x = emit_binop(IrOp::Mul, tri, two_pi, loc);
    Value x2 = emit_binop(IrOp::Mul, x, x, loc);

    Value c4 = emit_const(2.6019030e-6f, 2.6019030e-6f, 2.6019030e-6f, 2.6019030e-6f, c, p);
    Value c3 = emit_const(-1.9807419e-4f, -1.9807419e-4f, -1.9807419e-4f, -1.9807419e-4f, c, p);
    Value c2 = emit_const(8.3330251e-3f, 8.3330251e-3f, 8.3330251e-3f, 8.3330251e-3f, c, p);
    Value c1 = emit_const(-0.16666657f, -0.16666657f, -0.16666657f, -0.16666657f, c, p);
    Value one = emit_const(1.0f, 1.0f, 1.0f, 1.0f, c, p);

    Value poly = emit_binop(IrOp::Add, c3, emit_binop(IrOp::Mul, c4, x2, loc), loc);
    poly = emit_binop(IrOp::Add, c2, emit_binop(IrOp::Mul, poly, x2, loc), loc);
    poly = emit_binop(IrOp::Add, c1, emit_binop(IrOp::Mul, poly, x2, loc), loc);
    poly = emit_binop(IrOp::Add, one, emit_binop(IrOp::Mul, poly, x2, loc), loc);
    return emit_binop(IrOp::Mul, x, poly, loc);
}

} // namespace shacc::frontend
