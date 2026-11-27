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
        {"half", BaseKind::Half},
        {"fixed", BaseKind::Fixed},
        {"int", BaseKind::Int},
        {"uint", BaseKind::UInt},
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
        TypeSpec elem = type;
        elem.array_size = 0;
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
    iv.pa_offset = ir_.total_pa_regs;
    iv.comp_count = type.cols > 0 ? type.cols : 4;
    iv.prec = prec_for(type);
    iv.is_fragment_varying = (ir_.profile == SCE_SHACCCG_PROFILE_FP);
    iv.resource_index = ir_.total_pa_regs;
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

    slot.kind = VarSlot::Kind::Output;
    slot.vreg = new_vreg();
    slot.io_index = static_cast<uint32_t>(ir_.outputs.size());

    IrOutputVar ov;
    ov.name = name;
    ov.semantic = sem.semantic;
    ov.semantic_index = sem.index;
    ov.comp_count = type.cols > 0 ? type.cols : 4;
    ov.prec = prec_for(type);
    ov.out_offset = static_cast<uint32_t>(ir_.outputs.size()) * 4;

    if (ir_.profile == SCE_SHACCCG_PROFILE_FP) {
        if (sem.semantic == SCE_SHACCCG_PARAMETER_SEMANTIC_DEPTH) {
            ir_.uses_depth = true;
        } else {
            ir_.uses_frag_color = true;
        }
    }

    ir_.outputs.push_back(ov);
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

    uint32_t arr_count = (type.array_size > 0) ? type.array_size : 1;
    uint32_t base_res = ir_.total_default_uniform_f32;
    uint32_t f32_per_elem = static_cast<uint32_t>(type.rows) * static_cast<uint32_t>(type.cols);

    IrUniformVar uv;
    uv.name = name;
    uv.container_index = container_idx;
    uv.resource_index = base_res;
    uv.component_count = type.cols;
    uv.array_size = arr_count;
    uv.prec = prec_for(type);
    uv.is_buffer_member = (container_idx < 14);
    slot.io_index = static_cast<uint32_t>(ir_.uniforms.size());
    ir_.uniforms.push_back(uv);
    ir_.total_default_uniform_f32 += f32_per_elem * arr_count;

    if (type.is_matrix()) {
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

Lowerer::VarSlot Lowerer::create_sampler_slot(const std::string &name, bool is_cube, const SemanticInfo &sem) {
    VarSlot slot;
    slot.kind = VarSlot::Kind::Sampler;
    slot.type.base = is_cube ? BaseKind::SamplerCube : BaseKind::Sampler2D;
    uint32_t unit = (sem.register_index >= 0) ? static_cast<uint32_t>(sem.register_index)
                                              : static_cast<uint32_t>(ir_.samplers.size());
    slot.io_index = static_cast<uint32_t>(ir_.samplers.size());

    IrSamplerVar sv;
    sv.name = name;
    sv.resource_index = unit;
    sv.is_cube = is_cube;
    ir_.samplers.push_back(sv);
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
        for (const auto &f : cb.fields) {
            uint32_t res_before = ir_.total_default_uniform_f32;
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
            bool is_cube = (g.type.base == BaseKind::SamplerCube);
            VarSlot slot = create_sampler_slot(g.name, is_cube, g.semantic);
            uint32_t unit = ir_.samplers[slot.io_index].resource_index;
            bind_var(g.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                g.name, g.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, g.semantic, unit, 15));
        } else if (g.is_uniform || (!g.is_const && !g.is_static)) {
            uint32_t res_before = ir_.total_default_uniform_f32;
            uint32_t cidx = (g.semantic.is_uniform_buffer && g.semantic.register_index >= 0)
                                ? static_cast<uint32_t>(g.semantic.register_index)
                                : 14;
            VarSlot slot = create_uniform_slot(g.name, g.type, g.semantic, cidx);
            bind_var(g.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                g.name, g.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, g.semantic, res_before, cidx));
        } else {
            VarSlot slot = create_local_slot(g.name, g.type);
            slot.is_const = g.is_const;
            if (g.init_expr) {
                Value iv = lower_expr(*g.init_expr);
                write_slot(slot, iv);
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
        return_slot_ = create_output_slot("$return", entry->return_type, entry->return_semantic);
        if (!entry->return_type.is_struct()) {
            ir_.reflect_params.push_back(build_reflect_param(
                "$return", entry->return_type, SCE_SHACCCG_PARAMETER_DIRECTION_OUT,
                SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING, entry->return_semantic,
                static_cast<uint32_t>(ir_.outputs.size() - 1), 0));
        }
    }

    // Bind entry parameters
    for (const auto &p : entry->params) {
        if (p.type.is_sampler()) {
            bool is_cube = (p.type.base == BaseKind::SamplerCube);
            VarSlot slot = create_sampler_slot(p.name, is_cube, p.semantic);
            uint32_t unit = ir_.samplers[slot.io_index].resource_index;
            bind_var(p.name, slot);
            ir_.reflect_params.push_back(build_reflect_param(
                p.name, p.type, SCE_SHACCCG_PARAMETER_DIRECTION_IN,
                SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM, p.semantic, unit, 15));
        } else if (p.is_uniform) {
            uint32_t res_before = ir_.total_default_uniform_f32;
            uint32_t cidx = 14;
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
            uint32_t pa_before = ir_.total_pa_regs;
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
        push_scope();
        for (const auto &s : stmt.stmts) {
            if (s) {
                lower_stmt(*s);
            }
        }
        pop_scope();
        break;

    case Stmt::Kind::VarDecl: {
        VarSlot slot = create_local_slot(stmt.var_name, stmt.var_type);
        slot.is_const = stmt.is_const;
        if (stmt.init_expr) {
            if (stmt.init_expr->kind == Expr::Kind::InitList && !slot.array_vregs.empty()) {
                size_t n = std::min(slot.array_vregs.size(), stmt.init_expr->args.size());
                for (size_t i = 0; i < n; ++i) {
                    Value ev = lower_expr(*stmt.init_expr->args[i]);
                    IrInstr mv;
                    mv.op = IrOp::Mov;
                    mv.dst = slot.array_vregs[i];
                    mv.dst_mask = static_cast<uint8_t>((1u << slot.type.cols) - 1u);
                    mv.src0 = ev.vreg;
                    mv.comp_count = slot.type.cols;
                    mv.prec = prec_for(slot.type);
                    ir_.instrs.push_back(mv);
                }
            } else {
                Value val = lower_expr(*stmt.init_expr);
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
        if (inline_depth_ == 0) {
            IrInstr jmp;
            jmp.op = IrOp::Jump;
            jmp.imm_index = return_label_;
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
        push_scope();
        if (stmt.for_init) {
            lower_stmt(*stmt.for_init);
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
        // Resolve struct field chain first
        if (expr.lhs->kind == Expr::Kind::Ident) {
            VarSlot *base = lookup_var(expr.lhs->name);
            if (base && base->kind == VarSlot::Kind::StructLocal) {
                auto fi = base->struct_fields.find(expr.name);
                if (fi != base->struct_fields.end()) {
                    return read_slot(fi->second);
                }
                error(expr.loc, "unknown struct field '" + expr.name + "'");
                return emit_const(0, 0, 0, 0, 4);
            }
        }
        Value base_val = lower_expr(*expr.lhs);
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
        if (expr.rhs->kind == Expr::Kind::IntLit) {
            const_idx = expr.rhs->int_val;
        } else {
            (void)lower_expr(*expr.rhs);
        }
        if (expr.lhs->kind == Expr::Kind::Ident) {
            VarSlot *base = lookup_var(expr.lhs->name);
            if (base) {
                if (!base->array_vregs.empty()) {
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
                if (base->type.is_matrix() && !base->matrix_vregs.empty()) {
                    size_t idx = (const_idx >= 0 && static_cast<size_t>(const_idx) < base->matrix_vregs.size())
                                     ? static_cast<size_t>(const_idx)
                                     : 0;
                    Value v;
                    v.vreg = base->matrix_vregs[idx];
                    v.type = TypeSpec{base->type.base, 1, base->type.cols, 0, {}};
                    v.prec = prec_for(v.type);
                    return v;
                }
            }
        }
        Value bv = lower_expr(*expr.lhs);
        uint8_t comp = static_cast<uint8_t>(std::clamp<int64_t>(const_idx, 0, 3));
        Value out;
        out.vreg = new_vreg();
        out.type = TypeSpec{bv.type.base, 1, 1, 0, {}};
        out.prec = bv.prec;
        IrInstr mv;
        mv.op = IrOp::Mov;
        mv.dst = out.vreg;
        mv.dst_mask = 1;
        mv.src0 = bv.vreg;
        mv.swizzle0[0] = comp;
        mv.swizzle0[1] = comp;
        mv.swizzle0[2] = comp;
        mv.swizzle0[3] = comp;
        mv.comp_count = 1;
        mv.prec = bv.prec;
        ir_.instrs.push_back(mv);
        return out;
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
        if (lval.lhs->kind == Expr::Kind::Ident) {
            VarSlot *base = lookup_var(lval.lhs->name);
            if (base && base->kind == VarSlot::Kind::StructLocal) {
                auto fi = base->struct_fields.find(lval.name);
                if (fi != base->struct_fields.end()) {
                    Value new_val = apply_compound(read_slot(fi->second));
                    write_slot(fi->second, new_val);
                    return;
                }
            }
        }
        // Swizzle write to base variable
        if (lval.lhs->kind == Expr::Kind::Ident) {
            VarSlot *base = lookup_var(lval.lhs->name);
            std::vector<uint8_t> swiz;
            if (base && parse_swizzle_indices(lval.name, base->type.cols, swiz)) {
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
        // Nested struct member e.g. out.pos.xy = ...
        if (lval.lhs->kind == Expr::Kind::Member && lval.lhs->lhs && lval.lhs->lhs->kind == Expr::Kind::Ident) {
            VarSlot *base = lookup_var(lval.lhs->lhs->name);
            if (base && base->kind == VarSlot::Kind::StructLocal) {
                auto fi = base->struct_fields.find(lval.lhs->name);
                if (fi != base->struct_fields.end()) {
                    std::vector<uint8_t> swiz;
                    if (parse_swizzle_indices(lval.name, fi->second.type.cols, swiz)) {
                        Value new_val = apply_compound(lower_lvalue_read(lval));
                        Value src = splat_or_broadcast(new_val, static_cast<uint8_t>(swiz.size()));
                        uint8_t mask = 0;
                        uint8_t inv_swiz[4] = {0, 1, 2, 3};
                        for (size_t k = 0; k < swiz.size(); ++k) {
                            mask |= static_cast<uint8_t>(1u << swiz[k]);
                            inv_swiz[swiz[k]] = static_cast<uint8_t>(k);
                        }
                        IrInstr mv;
                        mv.op = IrOp::Mov;
                        mv.dst = fi->second.vreg;
                        mv.dst_mask = mask;
                        mv.src0 = src.vreg;
                        for (int c = 0; c < 4; ++c) {
                            mv.swizzle0[c] = inv_swiz[c];
                        }
                        mv.comp_count = fi->second.type.cols;
                        mv.prec = prec_for(fi->second.type);
                        ir_.instrs.push_back(mv);
                        return;
                    }
                }
            }
        }
    }

    if (lval.kind == Expr::Kind::Index && lval.lhs && lval.rhs && lval.lhs->kind == Expr::Kind::Ident) {
        VarSlot *base = lookup_var(lval.lhs->name);
        int64_t idx = (lval.rhs->kind == Expr::Kind::IntLit) ? lval.rhs->int_val : 0;
        if (base && !base->array_vregs.empty()) {
            size_t i = (idx >= 0 && static_cast<size_t>(idx) < base->array_vregs.size()) ? static_cast<size_t>(idx) : 0;
            Value new_val = apply_compound(lower_lvalue_read(lval));
            IrInstr mv;
            mv.op = IrOp::Mov;
            mv.dst = base->array_vregs[i];
            mv.dst_mask = static_cast<uint8_t>((1u << base->type.cols) - 1u);
            mv.src0 = splat_or_broadcast(new_val, base->type.cols).vreg;
            mv.comp_count = base->type.cols;
            mv.prec = prec_for(base->type);
            ir_.instrs.push_back(mv);
            return;
        }
    }

    error(loc, "unsupported assignment target");
}

Lowerer::Value Lowerer::lower_mul(const Value &lhs, const Value &rhs, const SourceLoc &loc) {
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
    case Expr::Kind::IntLit:
        return emit_const(static_cast<float>(expr.int_val), 0, 0, 0, 1, Precision::Float32);
    case Expr::Kind::FloatLit:
        return emit_const(static_cast<float>(expr.float_val), 0, 0, 0, 1, Precision::Float32);
    case Expr::Kind::BoolLit:
        return emit_const(expr.bool_val ? 1.0f : 0.0f, 0, 0, 0, 1, Precision::Float32);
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
        if (expr.op == "*") return emit_binop(IrOp::Mul, a, b, expr.loc);
        if (expr.op == "/") return emit_binop(IrOp::Div, a, b, expr.loc);
        if (expr.op == "<") return emit_binop(IrOp::CmpLt, a, b, expr.loc);
        if (expr.op == "<=") return emit_binop(IrOp::CmpLe, a, b, expr.loc);
        if (expr.op == ">") return emit_binop(IrOp::CmpGt, a, b, expr.loc);
        if (expr.op == ">=") return emit_binop(IrOp::CmpGe, a, b, expr.loc);
        if (expr.op == "==") return emit_binop(IrOp::CmpEq, a, b, expr.loc);
        if (expr.op == "!=") return emit_binop(IrOp::CmpNe, a, b, expr.loc);
        if (expr.op == "&&" || expr.op == "&") return emit_binop(IrOp::BitAnd, a, b, expr.loc);
        if (expr.op == "||" || expr.op == "|") return emit_binop(IrOp::BitOr, a, b, expr.loc);
        if (expr.op == "^") return emit_binop(IrOp::BitXor, a, b, expr.loc);
        if (expr.op == ",") return b;
        return a;
    }

    case Expr::Kind::Ternary: {
        Value c = expr.cond ? lower_expr(*expr.cond) : emit_const(1, 1, 1, 1, 1);
        Value t = expr.lhs ? lower_expr(*expr.lhs) : emit_const(0, 0, 0, 0, 1);
        Value f = expr.rhs ? lower_expr(*expr.rhs) : emit_const(0, 0, 0, 0, 1);
        uint8_t cols = std::max(t.type.cols, f.type.cols);
        Value vt = splat_or_broadcast(t, cols);
        Value vf = splat_or_broadcast(f, cols);
        Value vc = splat_or_broadcast(c, cols);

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

    case Expr::Kind::Cast: {
        Value v = expr.lhs ? lower_expr(*expr.lhs) : emit_const(0, 0, 0, 0, 1);
        v.prec = prec_for(expr.cast_type);
        if (expr.cast_type.cols > 1 && v.type.cols == 1) {
            return splat_or_broadcast(v, expr.cast_type.cols);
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
                VarSlot ps = create_local_slot(fn->params[i].name, fn->params[i].type);
                write_slot(ps, args[i]);
                bind_var(fn->params[i].name, std::move(ps));
            }
            VarSlot saved_ret = return_slot_;
            bool saved_has_ret = has_return_slot_;
            if (!fn->return_type.is_void()) {
                return_slot_ = create_local_slot("$inline_ret", fn->return_type);
                has_return_slot_ = true;
            } else {
                has_return_slot_ = false;
            }
            if (fn->body) {
                lower_stmt(*fn->body);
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
        uint32_t a_yzx = new_vreg();
        uint32_t b_zxy = new_vreg();
        uint32_t a_zxy = new_vreg();
        uint32_t b_yzx = new_vreg();
        auto swiz3 = [&](uint32_t dst, uint32_t src, uint8_t s0, uint8_t s1, uint8_t s2) {
            IrInstr mv;
            mv.op = IrOp::Mov;
            mv.dst = dst;
            mv.dst_mask = 0x7;
            mv.src0 = src;
            mv.swizzle0[0] = s0; mv.swizzle0[1] = s1; mv.swizzle0[2] = s2; mv.swizzle0[3] = 3;
            mv.comp_count = 3;
            mv.prec = a.prec;
            ir_.instrs.push_back(mv);
        };
        swiz3(a_yzx, a.vreg, 1, 2, 0);
        swiz3(b_zxy, b.vreg, 2, 0, 1);
        swiz3(a_zxy, a.vreg, 2, 0, 1);
        swiz3(b_yzx, b.vreg, 1, 2, 0);

        Value t0 = a; t0.vreg = a_yzx; t0.type.cols = 3;
        Value t1 = b; t1.vreg = b_zxy; t1.type.cols = 3;
        Value t2 = a; t2.vreg = a_zxy; t2.type.cols = 3;
        Value t3 = b; t3.vreg = b_yzx; t3.type.cols = 3;
        return emit_binop(IrOp::Sub, emit_binop(IrOp::Mul, t0, t1, loc), emit_binop(IrOp::Mul, t2, t3, loc), loc);
    }
    if (lname == "normalize" && !args.empty()) {
        Value d = lower_builtin_call("dot", {args[0], args[0]}, loc);
        Value inv_len = emit_unop(IrOp::Rsq, d);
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
    if (lname == "ceil" && !args.empty()) {
        return emit_unop(IrOp::Neg, emit_unop(IrOp::Floor, emit_unop(IrOp::Neg, args[0])));
    }
    if (lname == "sqrt" && !args.empty()) return emit_unop(IrOp::Sqrt, args[0]);
    if ((lname == "rsqrt" || lname == "inversesqrt") && !args.empty()) return emit_unop(IrOp::Rsq, args[0]);
    if (lname == "sin" && !args.empty()) return emit_unop(IrOp::Sin, args[0]);
    if (lname == "cos" && !args.empty()) return emit_unop(IrOp::Cos, args[0]);
    if (lname == "exp2" && !args.empty()) return emit_unop(IrOp::Exp2, args[0]);
    if (lname == "log2" && !args.empty()) return emit_unop(IrOp::Log2, args[0]);
    if (lname == "pow" && args.size() >= 2) {
        return emit_unop(IrOp::Exp2, emit_binop(IrOp::Mul, emit_unop(IrOp::Log2, args[0]), args[1], loc));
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
    if ((lname == "tex2d" || lname == "tex2dproj" || lname == "tex2dbias" || lname == "tex2dlod" ||
         lname == "texcube" || lname == "texcubebias" || lname == "texcubelod") &&
        args.size() >= 2) {
        bool is_cube = (lname.find("cube") != std::string::npos);
        uint32_t smp_idx = (args[0].sampler_index >= 0) ? static_cast<uint32_t>(args[0].sampler_index) : 0;
        if (smp_idx < ir_.samplers.size()) {
            ir_.samplers[smp_idx].is_dependent = true;
        }
        Value out;
        out.vreg = new_vreg();
        out.type = TypeSpec{BaseKind::Float, 1, 4, 0, {}};
        out.prec = Precision::Float32;

        IrInstr smp;
        smp.op = is_cube ? IrOp::TexCube : IrOp::Tex2D;
        smp.dst = out.vreg;
        smp.dst_mask = 0xF;
        smp.src0 = args[1].vreg;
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

} // namespace shacc::frontend
