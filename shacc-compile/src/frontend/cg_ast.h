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

#include "cg_preprocessor.h"

#include <shacccg/shacccg.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace shacc::frontend {

enum class Precision : uint8_t {
    Float32 = 0,
    Float16 = 1,
    Fixed10 = 2,
    Int32 = 3,
    UInt32 = 4,
    Bool = 5
};

enum class BaseKind : uint8_t {
    Void = 0,
    Bool,
    Int,
    UInt,
    Float,
    Half,
    Fixed,
    Sampler1D,
    Sampler2D,
    Sampler3D,
    SamplerCube,
    Struct
};

struct TypeSpec {
    BaseKind base = BaseKind::Void;
    uint8_t rows = 1; // >1 for matrices (rows x cols)
    uint8_t cols = 1; // vector width or matrix cols
    uint32_t array_size = 0; // 0 = not an array
    std::string struct_name;

    bool is_void() const { return base == BaseKind::Void; }
    bool is_sampler() const {
        return base == BaseKind::Sampler1D || base == BaseKind::Sampler2D ||
               base == BaseKind::Sampler3D || base == BaseKind::SamplerCube;
    }
    bool is_struct() const { return base == BaseKind::Struct; }
    bool is_matrix() const { return rows > 1; }
    bool is_vector() const { return rows == 1 && cols > 1; }
    bool is_scalar() const { return rows == 1 && cols == 1 && !is_struct() && !is_sampler() && !is_void(); }
    uint32_t total_components() const { return static_cast<uint32_t>(rows) * static_cast<uint32_t>(cols); }
};

struct SemanticInfo {
    SceShaccCgParameterSemantic semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_NONE;
    uint32_t index = 0;
    int32_t register_index = -1; // For register(tN) / register(bN) / TEXUNITN / BUFFERN
    bool is_uniform_buffer = false;
    bool is_half = false;
    bool is_sprite_coord = false;
    bool is_clip = false;
    bool is_vface = false;
};

struct Expr {
    enum class Kind {
        IntLit,
        FloatLit,
        BoolLit,
        Ident,
        Unary,
        Binary,
        Ternary,
        Assign,
        Call,
        Cast,
        Member,
        Index,
        InitList,
        PostIncDec
    };

    Kind kind = Kind::IntLit;
    SourceLoc loc;

    int64_t int_val = 0;
    double float_val = 0.0;
    bool bool_val = false;
    std::string name;
    std::string op;
    TypeSpec cast_type;
    bool is_inc = true;

    std::unique_ptr<Expr> lhs;
    std::unique_ptr<Expr> rhs;
    std::unique_ptr<Expr> cond;
    std::vector<std::unique_ptr<Expr>> args;
};

struct Stmt {
    enum class Kind {
        Block,
        VarDecl,
        ExprStmt,
        If,
        While,
        DoWhile,
        For,
        Return,
        Break,
        Continue,
        Discard
    };

    Kind kind = Kind::Block;
    SourceLoc loc;

    // Block
    std::vector<std::unique_ptr<Stmt>> stmts;

    // VarDecl / Block
    TypeSpec var_type;
    std::string var_name;
    bool is_const = false;
    bool is_scoped = true;
    std::unique_ptr<Expr> init_expr;

    // ExprStmt / Return
    std::unique_ptr<Expr> expr;

    // If / Loops
    std::unique_ptr<Expr> cond;
    std::unique_ptr<Stmt> then_branch;
    std::unique_ptr<Stmt> else_branch;
    std::unique_ptr<Stmt> for_init;
    std::unique_ptr<Expr> for_step;
};

struct StructField {
    TypeSpec type;
    std::string name;
    SemanticInfo semantic;
    SourceLoc loc;
};

struct StructDecl {
    std::string name;
    std::vector<StructField> fields;
    SourceLoc loc;
};

struct ParamDecl {
    TypeSpec type;
    std::string name;
    SceShaccCgParameterDirection direction = SCE_SHACCCG_PARAMETER_DIRECTION_IN;
    bool is_uniform = false;
    bool is_const = false;
    SemanticInfo semantic;
    SourceLoc loc;
};

struct FuncDecl {
    TypeSpec return_type;
    std::string name;
    std::vector<ParamDecl> params;
    SemanticInfo return_semantic;
    std::unique_ptr<Stmt> body;
    SourceLoc loc;
};

struct GlobalVarDecl {
    TypeSpec type;
    std::string name;
    bool is_uniform = false;
    bool is_const = false;
    bool is_static = false;
    SemanticInfo semantic;
    std::unique_ptr<Expr> init_expr;
    SourceLoc loc;
};

struct CBufferDecl {
    std::string name;
    int32_t buffer_index = -1;
    std::vector<StructField> fields;
    SourceLoc loc;
};

struct AstModule {
    std::vector<StructDecl> structs;
    std::unordered_map<std::string, size_t> struct_lookup;
    std::unordered_map<std::string, TypeSpec> typedefs;
    std::vector<CBufferDecl> cbuffers;
    std::vector<GlobalVarDecl> globals;
    std::vector<FuncDecl> functions;
};

} // namespace shacc::frontend
