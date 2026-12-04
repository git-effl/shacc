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
#include "cg_ir.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace shacc::frontend {

class Lowerer {
public:
    struct VarSlot {
        enum class Kind {
            Local,
            Input,
            Output,
            Uniform,
            Sampler,
            StructLocal
        };
        Kind kind = Kind::Local;
        TypeSpec type;
        uint32_t vreg = 0;
        uint32_t io_index = 0;
        bool is_const = false;
        bool has_const_int = false;
        int64_t const_int_val = 0;
        std::unordered_map<std::string, VarSlot> struct_fields;
        std::vector<uint32_t> matrix_vregs;                     // row vregs for matrices
        std::vector<uint32_t> array_vregs;                      // element vregs for scalar/vector arrays
        std::vector<std::vector<uint32_t>> array_matrix_vregs;  // [elem][row] for matrix arrays
        std::vector<uint32_t> sampler_indices;                  // sampler io_index per element for sampler arrays
        std::vector<uint32_t> array_io_indices;                 // output io_index per element for output arrays
    };

    struct Value {
        uint32_t vreg = 0;
        TypeSpec type;
        Precision prec = Precision::Float32;
        bool is_const = false;
        float const_vals[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        bool has_const_int = false;
        int64_t const_int_val = 0;
        std::vector<uint32_t> matrix_rows;
        int32_t sampler_index = -1;
        bool is_cube_sampler = false;
        std::shared_ptr<std::unordered_map<std::string, Value>> struct_fields;
    };

    IrModule lower(const AstModule &ast, const std::string &entry_name, SceShaccCgTargetProfile profile);

    const std::vector<Diagnostic> &diagnostics() const { return diagnostics_; }
    bool has_errors() const { return has_errors_; }

private:
    const AstModule *ast_ = nullptr;
    IrModule ir_;
    std::vector<Diagnostic> diagnostics_;
    bool has_errors_ = false;
    std::vector<std::unordered_map<std::string, VarSlot>> scopes_;
    std::vector<VarSlot> out_params_;
    std::vector<uint32_t> break_labels_;
    std::vector<uint32_t> continue_labels_;
    std::vector<uint32_t> inline_ret_labels_;
    uint32_t return_label_ = 0;
    VarSlot return_slot_;
    bool has_return_slot_ = false;
    int inline_depth_ = 0;

    void error(const SourceLoc &loc, const std::string &msg);
    uint32_t new_vreg();
    uint32_t new_label();
    void push_scope();
    void pop_scope();
    void bind_var(const std::string &name, VarSlot slot);
    VarSlot *lookup_var(const std::string &name);

    Precision prec_for(const TypeSpec &t) const;
    Precision combine_prec(Precision a, Precision b) const;
    SceShaccCgParameterBaseType base_type_for(const TypeSpec &t) const;

    VarSlot create_local_slot(const std::string &name, const TypeSpec &type);
    VarSlot create_input_slot(const std::string &name, const TypeSpec &type, const SemanticInfo &sem);
    VarSlot create_output_slot(const std::string &name, const TypeSpec &type, const SemanticInfo &sem);
    VarSlot create_uniform_slot(const std::string &name, const TypeSpec &type, const SemanticInfo &sem, uint32_t container_idx);
    VarSlot create_sampler_slot(const std::string &name, BaseKind sampler_kind, uint32_t array_size, const SemanticInfo &sem);

    IrReflectParam build_reflect_param(
        const std::string &name,
        const TypeSpec &type,
        SceShaccCgParameterDirection dir,
        SceShaccCgParameterVariability var,
        const SemanticInfo &sem,
        uint32_t res_index,
        uint32_t container_idx);

    void flush_output_slot(const VarSlot &slot);
    Value read_slot(const VarSlot &slot);
    void write_slot(VarSlot &slot, const Value &val, uint8_t mask = 0xF);
    Value splat_or_broadcast(const Value &v, uint8_t target_cols);
    Value swizzle_value(const Value &v, const uint8_t swiz[4], uint8_t cols);
    Value emit_const(float x, float y, float z, float w, uint8_t cols, Precision prec = Precision::Float32);
    Value emit_binop(IrOp op, const Value &a, const Value &b, const SourceLoc &loc);
    Value emit_unop(IrOp op, const Value &a);
    Value emit_select(const Value &cond, const Value &t, const Value &f);

    bool parse_swizzle_indices(const std::string &swiz, uint8_t max_comp, std::vector<uint8_t> &out);
    bool try_eval_const_int(const Expr &expr, int64_t &out);
    bool contains_break_or_continue(const Stmt &stmt) const;
    bool try_unroll_for(const Stmt &stmt);

    void lower_stmt(const Stmt &stmt);
    Value lower_expr(const Expr &expr);
    VarSlot *resolve_lvalue_slot(const Expr &expr);
    Value lower_lvalue_read(const Expr &expr, std::string *out_name = nullptr);
    void assign_to_lvalue(const Expr &lval, const std::string &op, const Value &rhs, const SourceLoc &loc);
    Value lower_mul(const Value &lhs, const Value &rhs, const SourceLoc &loc);
    Value lower_call(const Expr &call);
    Value lower_builtin_call(const std::string &name, const std::vector<Value> &args, const SourceLoc &loc);
    Value lower_trig(const Value &angle, bool is_cos, const SourceLoc &loc);
    Value lower_constructor(const TypeSpec &ty, const std::vector<Value> &args, const SourceLoc &loc);
    const FuncDecl *find_function(const std::string &name, size_t arg_count) const;
};

} // namespace shacc::frontend
