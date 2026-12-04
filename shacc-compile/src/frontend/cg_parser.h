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
#include "cg_lexer.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace shacc::frontend {

SemanticInfo parse_semantic_name(const std::string &raw);

class Parser {
public:
    AstModule parse(const std::vector<Token> &tokens);

    const std::vector<Diagnostic> &diagnostics() const { return diagnostics_; }
    bool has_errors() const { return has_errors_; }

private:
    const std::vector<Token> *tokens_ = nullptr;
    size_t pos_ = 0;
    AstModule *module_ = nullptr;
    std::unordered_map<std::string, int64_t> const_ints_;
    std::vector<Diagnostic> diagnostics_;
    bool has_errors_ = false;

    const Token &peek(size_t offset = 0) const;
    const Token &prev() const;
    bool check(TokenKind kind) const;
    bool match(TokenKind kind);
    bool expect(TokenKind kind, const std::string &msg);
    void error_at(const Token &tok, const std::string &msg);
    void sync_statement();

    bool is_type_token(const Token &tok) const;
    static bool is_ignored_qualifier_ident(const std::string &s);
    bool try_parse_type(TypeSpec &out);
    bool eval_const_int_expr(const Expr &expr, int64_t &out) const;
    void parse_qualifiers(bool &is_uniform, bool &is_const, bool &is_static);
    void parse_semantic_opt(SemanticInfo &out);
    uint32_t parse_array_suffix_opt();

    void parse_top_level(AstModule &mod);
    void parse_struct(AstModule &mod);
    void parse_typedef(AstModule &mod);
    void parse_cbuffer(AstModule &mod);
    void parse_global_or_func(AstModule &mod);

    std::unique_ptr<Stmt> parse_block();
    std::unique_ptr<Stmt> parse_stmt();
    std::unique_ptr<Stmt> parse_var_decl_stmt(bool require_semicolon);
    std::unique_ptr<Stmt> parse_if();
    std::unique_ptr<Stmt> parse_while();
    std::unique_ptr<Stmt> parse_do_while();
    std::unique_ptr<Stmt> parse_for();

    std::unique_ptr<Expr> parse_expr();
    std::unique_ptr<Expr> parse_assign();
    std::unique_ptr<Expr> parse_ternary();
    std::unique_ptr<Expr> parse_logical_or();
    std::unique_ptr<Expr> parse_logical_and();
    std::unique_ptr<Expr> parse_bit_or();
    std::unique_ptr<Expr> parse_bit_xor();
    std::unique_ptr<Expr> parse_bit_and();
    std::unique_ptr<Expr> parse_equality();
    std::unique_ptr<Expr> parse_relational();
    std::unique_ptr<Expr> parse_shift();
    std::unique_ptr<Expr> parse_additive();
    std::unique_ptr<Expr> parse_multiplicative();
    std::unique_ptr<Expr> parse_unary();
    std::unique_ptr<Expr> parse_postfix();
    std::unique_ptr<Expr> parse_primary();
    std::unique_ptr<Expr> parse_init_list();
};

} // namespace shacc::frontend
