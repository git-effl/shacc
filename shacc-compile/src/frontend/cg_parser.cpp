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

#include "cg_parser.h"

#include <cctype>
#include <cstdlib>

namespace shacc::frontend {

namespace {

std::string to_upper(std::string s) {
    for (char &c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

bool parse_builtin_vector_or_matrix(const std::string &name, TypeSpec &out) {
    struct Prefix {
        const char *pfx;
        BaseKind kind;
    };
    static const Prefix prefixes[] = {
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
    for (const auto &p : prefixes) {
        size_t plen = std::char_traits<char>::length(p.pfx);
        if (name.rfind(p.pfx, 0) != 0) {
            continue;
        }
        std::string suf = name.substr(plen);
        if (suf.empty()) {
            out.base = p.kind;
            out.rows = 1;
            out.cols = 1;
            return true;
        }
        if (suf.size() == 1 && suf[0] >= '1' && suf[0] <= '4') {
            out.base = p.kind;
            out.rows = 1;
            out.cols = static_cast<uint8_t>(suf[0] - '0');
            return true;
        }
        if (suf.size() == 3 && suf[0] >= '1' && suf[0] <= '4' && suf[1] == 'x' && suf[2] >= '1' && suf[2] <= '4') {
            out.base = p.kind;
            out.rows = static_cast<uint8_t>(suf[0] - '0');
            out.cols = static_cast<uint8_t>(suf[2] - '0');
            return true;
        }
    }
    return false;
}

} // namespace

SemanticInfo parse_semantic_name(const std::string &raw) {
    SemanticInfo info;
    std::string up = to_upper(raw);

    if (up.size() > 5 && up.compare(up.size() - 5, 5, "_HALF") == 0) {
        info.is_half = true;
        up.resize(up.size() - 5);
    } else if (up.size() > 5 && up.compare(up.size() - 5, 5, "_FX10") == 0) {
        up.resize(up.size() - 5);
    }

    // Split trailing digits
    size_t split = up.size();
    while (split > 0 && std::isdigit(static_cast<unsigned char>(up[split - 1]))) {
        --split;
    }
    std::string stem = up.substr(0, split);
    uint32_t idx = (split < up.size()) ? static_cast<uint32_t>(std::strtoul(up.substr(split).c_str(), nullptr, 10)) : 0;
    info.index = idx;

    if (stem == "POSITION" || stem == "SV_POSITION" || stem == "HPOS") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_POSITION;
    } else if (stem == "NORMAL") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_NORMAL;
    } else if (stem == "TEXCOORD") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD;
    } else if (stem == "SPRITECOORD" || stem == "PSPRITECOORD") {
        info.is_sprite_coord = true;
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD;
        info.index = 9;
    } else if (stem == "CLP" || stem == "CLIP") {
        info.is_clip = true;
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD;
        info.index = idx;
    } else if (stem == "VFACE" || stem == "FACE") {
        info.is_vface = true;
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_ATTR;
    } else if (stem == "COLOR" || stem == "COL" || stem == "SV_TARGET") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_COLOR;
    } else if (stem == "DIFFUSE") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_DIFFUSE;
    } else if (stem == "SPECULAR") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_SPECULAR;
    } else if (stem == "TANGENT") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_TANGENT;
    } else if (stem == "BINORMAL") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_BINORMAL;
    } else if (stem == "BLENDINDICES") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_BLENDINDICES;
    } else if (stem == "BLENDWEIGHT") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_BLENDWEIGHT;
    } else if (stem == "FOGCOORD") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_FOGCOORD;
    } else if (stem == "FOG") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_FOG;
    } else if (stem == "POINTSIZE" || stem == "PSIZE") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_POINTSIZE;
    } else if (stem == "ATTR") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_ATTR;
    } else if (stem == "BCOL") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_BCOL;
    } else if (stem == "INDEX") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_INDEX;
    } else if (stem == "INSTANCE") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_INSTANCE;
    } else if (stem == "WPOS") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_WPOS;
    } else if (stem == "VPOS") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_VPOS;
    } else if (stem == "DEPTH" || stem == "SV_DEPTH") {
        info.semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_DEPTH;
    } else if (stem == "TEXUNIT") {
        info.register_index = static_cast<int32_t>(idx);
    } else if (stem == "BUFFER") {
        info.register_index = static_cast<int32_t>(idx);
        info.is_uniform_buffer = true;
    }
    return info;
}

const Token &Parser::peek(size_t offset) const {
    static const Token eof_tok{};
    if (!tokens_ || pos_ + offset >= tokens_->size()) {
        return tokens_ && !tokens_->empty() ? tokens_->back() : eof_tok;
    }
    return (*tokens_)[pos_ + offset];
}

const Token &Parser::prev() const {
    static const Token empty_tok{};
    if (!tokens_ || pos_ == 0) {
        return empty_tok;
    }
    return (*tokens_)[pos_ - 1];
}

bool Parser::check(TokenKind kind) const {
    return peek().kind == kind;
}

bool Parser::match(TokenKind kind) {
    if (check(kind)) {
        ++pos_;
        return true;
    }
    return false;
}

void Parser::error_at(const Token &tok, const std::string &msg) {
    Diagnostic d;
    d.level = SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR;
    d.code = 2000;
    d.loc = tok.loc;
    d.message = msg;
    diagnostics_.push_back(std::move(d));
    has_errors_ = true;
}

bool Parser::expect(TokenKind kind, const std::string &msg) {
    if (match(kind)) {
        return true;
    }
    error_at(peek(), msg);
    return false;
}

void Parser::sync_statement() {
    while (!check(TokenKind::Eof)) {
        if (prev().kind == TokenKind::Semicolon || prev().kind == TokenKind::RBrace) {
            return;
        }
        if (check(TokenKind::RBrace)) {
            return;
        }
        ++pos_;
    }
}

bool Parser::is_type_token(const Token &tok) const {
    switch (tok.kind) {
    case TokenKind::KwVoid:
    case TokenKind::KwBool:
    case TokenKind::KwChar:
    case TokenKind::KwUChar:
    case TokenKind::KwShort:
    case TokenKind::KwUShort:
    case TokenKind::KwInt:
    case TokenKind::KwUInt:
    case TokenKind::KwUnsigned:
    case TokenKind::KwFloat:
    case TokenKind::KwDouble:
    case TokenKind::KwHalf:
    case TokenKind::KwFixed:
    case TokenKind::KwSampler:
    case TokenKind::KwSampler1D:
    case TokenKind::KwSampler2D:
    case TokenKind::KwSampler3D:
    case TokenKind::KwSamplerCube:
    case TokenKind::KwSamplerRect:
    case TokenKind::KwSampler2DShadow:
        return true;
    case TokenKind::Ident: {
        TypeSpec tmp;
        if (parse_builtin_vector_or_matrix(tok.text, tmp)) {
            return true;
        }
        if (module_ && (module_->struct_lookup.count(tok.text) || module_->typedefs.count(tok.text))) {
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

bool Parser::try_parse_type(TypeSpec &out) {
    out = TypeSpec{};
    if (match(TokenKind::KwUnsigned)) {
        const Token &nxt = peek();
        if (nxt.kind == TokenKind::KwInt || nxt.kind == TokenKind::KwShort || nxt.kind == TokenKind::KwChar) {
            out.base = BaseKind::UInt;
            ++pos_;
            return true;
        }
        if (nxt.kind == TokenKind::Ident && parse_builtin_vector_or_matrix(nxt.text, out)) {
            if (out.base == BaseKind::Int) {
                out.base = BaseKind::UInt;
            }
            ++pos_;
            return true;
        }
        out.base = BaseKind::UInt;
        return true;
    }
    const Token &tok = peek();
    switch (tok.kind) {
    case TokenKind::KwVoid: out.base = BaseKind::Void; ++pos_; return true;
    case TokenKind::KwBool: out.base = BaseKind::Bool; ++pos_; return true;
    case TokenKind::KwChar:
    case TokenKind::KwShort:
    case TokenKind::KwInt: out.base = BaseKind::Int; ++pos_; return true;
    case TokenKind::KwUChar:
    case TokenKind::KwUShort:
    case TokenKind::KwUInt: out.base = BaseKind::UInt; ++pos_; return true;
    case TokenKind::KwDouble:
    case TokenKind::KwFloat: out.base = BaseKind::Float; ++pos_; return true;
    case TokenKind::KwHalf: out.base = BaseKind::Half; ++pos_; return true;
    case TokenKind::KwFixed: out.base = BaseKind::Fixed; ++pos_; return true;
    case TokenKind::KwSampler1D: out.base = BaseKind::Sampler1D; ++pos_; return true;
    case TokenKind::KwSampler:
    case TokenKind::KwSamplerRect:
    case TokenKind::KwSampler2DShadow:
    case TokenKind::KwSampler2D: out.base = BaseKind::Sampler2D; ++pos_; return true;
    case TokenKind::KwSampler3D: out.base = BaseKind::Sampler3D; ++pos_; return true;
    case TokenKind::KwSamplerCube: out.base = BaseKind::SamplerCube; ++pos_; return true;
    case TokenKind::Ident: {
        if (parse_builtin_vector_or_matrix(tok.text, out)) {
            ++pos_;
            return true;
        }
        if (module_) {
            auto td = module_->typedefs.find(tok.text);
            if (td != module_->typedefs.end()) {
                out = td->second;
                ++pos_;
                return true;
            }
            if (module_->struct_lookup.count(tok.text)) {
                out.base = BaseKind::Struct;
                out.struct_name = tok.text;
                ++pos_;
                return true;
            }
        }
        return false;
    }
    default:
        return false;
    }
}

bool Parser::eval_const_int_expr(const Expr &expr, int64_t &out) const {
    switch (expr.kind) {
    case Expr::Kind::IntLit:
        out = expr.int_val;
        return true;
    case Expr::Kind::BoolLit:
        out = expr.bool_val ? 1 : 0;
        return true;
    case Expr::Kind::Ident: {
        auto it = const_ints_.find(expr.name);
        if (it != const_ints_.end()) {
            out = it->second;
            return true;
        }
        return false;
    }
    case Expr::Kind::Cast:
        return expr.lhs ? eval_const_int_expr(*expr.lhs, out) : false;
    case Expr::Kind::Unary: {
        int64_t v = 0;
        if (!expr.lhs || !eval_const_int_expr(*expr.lhs, v)) return false;
        if (expr.op == "-") { out = -v; return true; }
        if (expr.op == "+") { out = v; return true; }
        if (expr.op == "!") { out = (v == 0) ? 1 : 0; return true; }
        if (expr.op == "~") { out = ~v; return true; }
        return false;
    }
    case Expr::Kind::Binary: {
        int64_t a = 0, b = 0;
        if (!expr.lhs || !expr.rhs) return false;
        if (!eval_const_int_expr(*expr.lhs, a) || !eval_const_int_expr(*expr.rhs, b)) return false;
        if (expr.op == "+") { out = a + b; return true; }
        if (expr.op == "-") { out = a - b; return true; }
        if (expr.op == "*") { out = a * b; return true; }
        if (expr.op == "/" && b != 0) { out = a / b; return true; }
        if (expr.op == "%" && b != 0) { out = a % b; return true; }
        if (expr.op == "<<") { out = a << b; return true; }
        if (expr.op == ">>") { out = a >> b; return true; }
        if (expr.op == "&") { out = a & b; return true; }
        if (expr.op == "|") { out = a | b; return true; }
        if (expr.op == "^") { out = a ^ b; return true; }
        if (expr.op == "<") { out = a < b ? 1 : 0; return true; }
        if (expr.op == "<=") { out = a <= b ? 1 : 0; return true; }
        if (expr.op == ">") { out = a > b ? 1 : 0; return true; }
        if (expr.op == ">=") { out = a >= b ? 1 : 0; return true; }
        if (expr.op == "==") { out = a == b ? 1 : 0; return true; }
        if (expr.op == "!=") { out = a != b ? 1 : 0; return true; }
        if (expr.op == "&&") { out = (a && b) ? 1 : 0; return true; }
        if (expr.op == "||") { out = (a || b) ? 1 : 0; return true; }
        return false;
    }
    case Expr::Kind::Ternary: {
        int64_t c = 0;
        if (!expr.cond || !eval_const_int_expr(*expr.cond, c)) return false;
        return c ? (expr.lhs && eval_const_int_expr(*expr.lhs, out))
                 : (expr.rhs && eval_const_int_expr(*expr.rhs, out));
    }
    default:
        return false;
    }
}

bool Parser::is_ignored_qualifier_ident(const std::string &s) {
    return s == "inline" || s == "__inline" || s == "forceinline" ||
           s == "lowp" || s == "mediump" || s == "highp" ||
           s == "flat" || s == "noperspective" || s == "centroid" || s == "smooth" ||
           s == "precise" || s == "shared" || s == "volatile" || s == "packed" ||
           s == "row_major" || s == "column_major";
}

void Parser::parse_qualifiers(bool &is_uniform, bool &is_const, bool &is_static) {
    while (true) {
        if (match(TokenKind::KwUniform)) {
            is_uniform = true;
        } else if (match(TokenKind::KwConst)) {
            is_const = true;
        } else if (match(TokenKind::KwStatic)) {
            is_static = true;
        } else if (match(TokenKind::KwVarying)) {
            // Accepted for GLSL/Cg compatibility
        } else if (check(TokenKind::Ident) && is_ignored_qualifier_ident(peek().text)) {
            ++pos_;
        } else {
            break;
        }
    }
}

void Parser::parse_semantic_opt(SemanticInfo &out) {
    while (match(TokenKind::Colon)) {
        if (match(TokenKind::KwRegister)) {
            if (match(TokenKind::LParen)) {
                if (check(TokenKind::Ident)) {
                    std::string reg = peek().text;
                    ++pos_;
                    if (reg.size() >= 2 && (reg[0] == 'b' || reg[0] == 'B' || reg[0] == 't' || reg[0] == 'T' || reg[0] == 'c' || reg[0] == 'C' || reg[0] == 's' || reg[0] == 'S')) {
                        out.register_index = static_cast<int32_t>(std::strtol(reg.c_str() + 1, nullptr, 10));
                        if (reg[0] == 'b' || reg[0] == 'B') {
                            out.is_uniform_buffer = true;
                        }
                    }
                }
                expect(TokenKind::RParen, "expected ')' after register binding");
            }
        } else if (match(TokenKind::KwPackOffset)) {
            if (match(TokenKind::LParen)) {
                while (!check(TokenKind::RParen) && !check(TokenKind::Eof)) {
                    ++pos_;
                }
                match(TokenKind::RParen);
            }
        } else if (check(TokenKind::Ident)) {
            SemanticInfo parsed = parse_semantic_name(peek().text);
            if (parsed.semantic != SCE_SHACCCG_PARAMETER_SEMANTIC_NONE) {
                out.semantic = parsed.semantic;
                out.index = parsed.index;
            }
            if (parsed.register_index >= 0) {
                out.register_index = parsed.register_index;
                out.is_uniform_buffer = parsed.is_uniform_buffer;
            }
            if (parsed.is_half) out.is_half = true;
            if (parsed.is_sprite_coord) out.is_sprite_coord = true;
            if (parsed.is_clip) {
                out.is_clip = true;
                out.index = parsed.index;
            }
            if (parsed.is_vface) out.is_vface = true;
            ++pos_;
        } else {
            error_at(peek(), "expected semantic identifier after ':'");
            break;
        }
    }
}

uint32_t Parser::parse_array_suffix_opt() {
    uint32_t count = 0;
    if (match(TokenKind::LBracket)) {
        if (!check(TokenKind::RBracket)) {
            auto sz_expr = parse_ternary();
            int64_t val = 0;
            if (sz_expr && eval_const_int_expr(*sz_expr, val) && val > 0) {
                count = static_cast<uint32_t>(val);
            } else {
                count = 1;
            }
        } else {
            count = 1;
        }
        expect(TokenKind::RBracket, "expected ']' after array size");
    }
    return count;
}

AstModule Parser::parse(const std::vector<Token> &tokens) {
    tokens_ = &tokens;
    pos_ = 0;
    const_ints_.clear();
    diagnostics_.clear();
    has_errors_ = false;

    AstModule mod;
    module_ = &mod;
    while (!check(TokenKind::Eof)) {
        parse_top_level(mod);
    }
    module_ = nullptr;
    return mod;
}

void Parser::parse_top_level(AstModule &mod) {
    if (match(TokenKind::Semicolon)) {
        return;
    }
    if (check(TokenKind::Ident) && peek().text == "precision") {
        while (!check(TokenKind::Semicolon) && !check(TokenKind::Eof)) {
            ++pos_;
        }
        match(TokenKind::Semicolon);
        return;
    }
    if (check(TokenKind::KwStruct)) {
        parse_struct(mod);
    } else if (check(TokenKind::KwTypedef)) {
        parse_typedef(mod);
    } else if (check(TokenKind::KwCBuffer)) {
        parse_cbuffer(mod);
    } else {
        parse_global_or_func(mod);
    }
}

void Parser::parse_struct(AstModule &mod) {
    SourceLoc loc = peek().loc;
    expect(TokenKind::KwStruct, "expected 'struct'");
    if (!check(TokenKind::Ident)) {
        error_at(peek(), "expected struct name");
        sync_statement();
        return;
    }
    std::string name = peek().text;
    ++pos_;
    if (!expect(TokenKind::LBrace, "expected '{' in struct definition")) {
        sync_statement();
        return;
    }

    StructDecl decl;
    decl.name = name;
    decl.loc = loc;
    while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
        bool u = false, c = false, s = false;
        parse_qualifiers(u, c, s);
        TypeSpec ft;
        if (!try_parse_type(ft)) {
            error_at(peek(), "expected field type in struct '" + name + "'");
            sync_statement();
            continue;
        }
        if (!check(TokenKind::Ident)) {
            error_at(peek(), "expected field name in struct '" + name + "'");
            sync_statement();
            continue;
        }
        StructField field;
        field.loc = peek().loc;
        field.name = peek().text;
        ++pos_;
        uint32_t arr = parse_array_suffix_opt();
        if (arr > 0) {
            ft.array_size = arr;
        }
        field.type = ft;
        parse_semantic_opt(field.semantic);
        expect(TokenKind::Semicolon, "expected ';' after struct field");
        decl.fields.push_back(std::move(field));
    }
    expect(TokenKind::RBrace, "expected '}' after struct body");
    expect(TokenKind::Semicolon, "expected ';' after struct declaration");

    mod.struct_lookup[decl.name] = mod.structs.size();
    mod.structs.push_back(std::move(decl));
}

void Parser::parse_typedef(AstModule &mod) {
    expect(TokenKind::KwTypedef, "expected 'typedef'");
    TypeSpec base_type;
    if (!try_parse_type(base_type)) {
        error_at(peek(), "expected type in typedef");
        sync_statement();
        return;
    }
    if (!check(TokenKind::Ident)) {
        error_at(peek(), "expected alias name in typedef");
        sync_statement();
        return;
    }
    std::string alias = peek().text;
    ++pos_;
    uint32_t arr = parse_array_suffix_opt();
    if (arr > 0) {
        base_type.array_size = arr;
    }
    expect(TokenKind::Semicolon, "expected ';' after typedef");
    mod.typedefs[alias] = std::move(base_type);
}

void Parser::parse_cbuffer(AstModule &mod) {
    SourceLoc loc = peek().loc;
    expect(TokenKind::KwCBuffer, "expected 'cbuffer'");
    CBufferDecl cb;
    cb.loc = loc;
    if (check(TokenKind::Ident)) {
        cb.name = peek().text;
        ++pos_;
    } else {
        cb.name = "cbuffer_" + std::to_string(mod.cbuffers.size());
    }
    SemanticInfo sem;
    parse_semantic_opt(sem);
    cb.buffer_index = sem.register_index;

    if (!expect(TokenKind::LBrace, "expected '{' in cbuffer")) {
        sync_statement();
        return;
    }
    while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
        bool u = false, c = false, s = false;
        parse_qualifiers(u, c, s);
        TypeSpec ft;
        if (!try_parse_type(ft)) {
            error_at(peek(), "expected field type in cbuffer");
            sync_statement();
            continue;
        }
        if (!check(TokenKind::Ident)) {
            error_at(peek(), "expected field name in cbuffer");
            sync_statement();
            continue;
        }
        StructField field;
        field.loc = peek().loc;
        field.name = peek().text;
        ++pos_;
        uint32_t arr = parse_array_suffix_opt();
        if (arr > 0) {
            ft.array_size = arr;
        }
        field.type = ft;
        parse_semantic_opt(field.semantic);
        expect(TokenKind::Semicolon, "expected ';' after cbuffer field");
        cb.fields.push_back(std::move(field));
    }
    expect(TokenKind::RBrace, "expected '}' after cbuffer");
    match(TokenKind::Semicolon);
    mod.cbuffers.push_back(std::move(cb));
}

void Parser::parse_global_or_func(AstModule &mod) {
    bool is_uniform = false;
    bool is_const = false;
    bool is_static = false;
    parse_qualifiers(is_uniform, is_const, is_static);

    TypeSpec ty;
    if (!try_parse_type(ty)) {
        error_at(peek(), "expected type specifier at top level");
        ++pos_;
        return;
    }

    if (!check(TokenKind::Ident)) {
        error_at(peek(), "expected identifier after type");
        sync_statement();
        return;
    }
    SourceLoc name_loc = peek().loc;
    std::string name = peek().text;
    ++pos_;

    if (check(TokenKind::LParen)) {
        // Function declaration / definition
        ++pos_;
        FuncDecl fn;
        fn.return_type = ty;
        fn.name = name;
        fn.loc = name_loc;

        if (!check(TokenKind::RParen)) {
            while (true) {
                ParamDecl p;
                p.loc = peek().loc;
                bool pu = false, pc = false, ps = false;
                auto consume_param_quals = [&](bool post_type) {
                    while (true) {
                        if (match(TokenKind::KwIn)) {
                            p.direction = SCE_SHACCCG_PARAMETER_DIRECTION_IN;
                        } else if (match(TokenKind::KwOut)) {
                            p.direction = SCE_SHACCCG_PARAMETER_DIRECTION_OUT;
                        } else if (match(TokenKind::KwInOut)) {
                            p.direction = SCE_SHACCCG_PARAMETER_DIRECTION_INOUT;
                        } else if (match(TokenKind::KwUniform)) {
                            pu = true;
                        } else if (match(TokenKind::KwConst)) {
                            pc = true;
                        } else if (match(TokenKind::KwStatic)) {
                            ps = true;
                        } else if (match(TokenKind::KwVarying)) {
                            // Accepted for GLSL/Cg compatibility
                        } else if (check(TokenKind::Ident) && is_ignored_qualifier_ident(peek().text) &&
                                   (!post_type || peek(1).kind == TokenKind::Ident)) {
                            ++pos_;
                        } else {
                            break;
                        }
                    }
                };
                consume_param_quals(false);
                if (!try_parse_type(p.type)) {
                    error_at(peek(), "expected parameter type");
                    break;
                }
                consume_param_quals(true);
                (void)ps;
                p.is_uniform = pu;
                p.is_const = pc;
                if (check(TokenKind::Ident)) {
                    p.name = peek().text;
                    ++pos_;
                }
                uint32_t arr = parse_array_suffix_opt();
                if (arr > 0) {
                    p.type.array_size = arr;
                }
                parse_semantic_opt(p.semantic);
                if (!(p.type.is_void() && p.name.empty())) {
                    fn.params.push_back(std::move(p));
                }
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        expect(TokenKind::RParen, "expected ')' after parameter list");
        parse_semantic_opt(fn.return_semantic);
        if (match(TokenKind::Semicolon)) {
            // Prototype
            mod.functions.push_back(std::move(fn));
        } else {
            fn.body = parse_block();
            mod.functions.push_back(std::move(fn));
        }
        return;
    }

    // Global variable(s)
    while (true) {
        GlobalVarDecl g;
        g.type = ty;
        g.name = name;
        g.is_uniform = is_uniform;
        g.is_const = is_const;
        g.is_static = is_static;
        g.loc = name_loc;

        uint32_t arr = parse_array_suffix_opt();
        if (arr > 0) {
            g.type.array_size = arr;
        }
        parse_semantic_opt(g.semantic);
        if (match(TokenKind::Assign)) {
            g.init_expr = parse_assign();
            if (g.is_const && g.init_expr) {
                int64_t cval = 0;
                if (eval_const_int_expr(*g.init_expr, cval)) {
                    const_ints_[g.name] = cval;
                }
            }
        }
        mod.globals.push_back(std::move(g));

        if (!match(TokenKind::Comma)) {
            break;
        }
        if (!check(TokenKind::Ident)) {
            error_at(peek(), "expected variable name after ','");
            break;
        }
        name_loc = peek().loc;
        name = peek().text;
        ++pos_;
    }
    expect(TokenKind::Semicolon, "expected ';' after global declaration");
}

std::unique_ptr<Stmt> Parser::parse_block() {
    auto block = std::make_unique<Stmt>();
    block->kind = Stmt::Kind::Block;
    block->loc = peek().loc;
    if (!expect(TokenKind::LBrace, "expected '{'")) {
        return block;
    }
    while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
        block->stmts.push_back(parse_stmt());
    }
    expect(TokenKind::RBrace, "expected '}'");
    return block;
}

std::unique_ptr<Stmt> Parser::parse_stmt() {
    if (check(TokenKind::LBrace)) {
        return parse_block();
    }
    if (check(TokenKind::KwIf)) {
        return parse_if();
    }
    if (check(TokenKind::KwWhile)) {
        return parse_while();
    }
    if (check(TokenKind::KwDo)) {
        return parse_do_while();
    }
    if (check(TokenKind::KwFor)) {
        return parse_for();
    }
    if (match(TokenKind::KwReturn)) {
        auto st = std::make_unique<Stmt>();
        st->kind = Stmt::Kind::Return;
        st->loc = prev().loc;
        if (!check(TokenKind::Semicolon)) {
            st->expr = parse_expr();
        }
        expect(TokenKind::Semicolon, "expected ';' after return");
        return st;
    }
    if (match(TokenKind::KwBreak)) {
        auto st = std::make_unique<Stmt>();
        st->kind = Stmt::Kind::Break;
        st->loc = prev().loc;
        expect(TokenKind::Semicolon, "expected ';' after break");
        return st;
    }
    if (match(TokenKind::KwContinue)) {
        auto st = std::make_unique<Stmt>();
        st->kind = Stmt::Kind::Continue;
        st->loc = prev().loc;
        expect(TokenKind::Semicolon, "expected ';' after continue");
        return st;
    }
    if (match(TokenKind::KwDiscard)) {
        auto st = std::make_unique<Stmt>();
        st->kind = Stmt::Kind::Discard;
        st->loc = prev().loc;
        expect(TokenKind::Semicolon, "expected ';' after discard");
        return st;
    }
    if (match(TokenKind::Semicolon)) {
        auto st = std::make_unique<Stmt>();
        st->kind = Stmt::Kind::Block;
        st->loc = prev().loc;
        return st;
    }

    // Check local variable declaration (optional const/static/qualifiers + type + ident)
    if (check(TokenKind::KwConst) || check(TokenKind::KwStatic) || is_type_token(peek()) ||
        (check(TokenKind::Ident) && is_ignored_qualifier_ident(peek().text))) {
        size_t save = pos_;
        bool u = false, c = false, s = false;
        parse_qualifiers(u, c, s);
        TypeSpec tmp;
        if (try_parse_type(tmp) && check(TokenKind::Ident)) {
            pos_ = save;
            return parse_var_decl_stmt(true);
        }
        pos_ = save;
    }

    auto st = std::make_unique<Stmt>();
    st->kind = Stmt::Kind::ExprStmt;
    st->loc = peek().loc;
    st->expr = parse_expr();
    expect(TokenKind::Semicolon, "expected ';' after expression");
    return st;
}

std::unique_ptr<Stmt> Parser::parse_var_decl_stmt(bool require_semicolon) {
    bool is_uniform = false, is_const = false, is_static = false;
    parse_qualifiers(is_uniform, is_const, is_static);
    (void)is_uniform;
    (void)is_static;

    TypeSpec ty;
    try_parse_type(ty);

    auto block = std::make_unique<Stmt>();
    block->kind = Stmt::Kind::Block;
    block->is_scoped = false;
    block->loc = peek().loc;

    while (true) {
        if (!check(TokenKind::Ident)) {
            error_at(peek(), "expected variable name");
            break;
        }
        auto decl = std::make_unique<Stmt>();
        decl->kind = Stmt::Kind::VarDecl;
        decl->loc = peek().loc;
        decl->var_name = peek().text;
        decl->is_const = is_const;
        ++pos_;

        TypeSpec cur_ty = ty;
        uint32_t arr = parse_array_suffix_opt();
        if (arr > 0) {
            cur_ty.array_size = arr;
        }
        decl->var_type = cur_ty;

        if (match(TokenKind::Assign)) {
            decl->init_expr = parse_assign();
        }
        block->stmts.push_back(std::move(decl));
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (require_semicolon) {
        expect(TokenKind::Semicolon, "expected ';' after variable declaration");
    }
    if (block->stmts.size() == 1) {
        return std::move(block->stmts[0]);
    }
    return block;
}

std::unique_ptr<Stmt> Parser::parse_if() {
    auto st = std::make_unique<Stmt>();
    st->kind = Stmt::Kind::If;
    st->loc = peek().loc;
    expect(TokenKind::KwIf, "expected 'if'");
    expect(TokenKind::LParen, "expected '(' after 'if'");
    st->cond = parse_expr();
    expect(TokenKind::RParen, "expected ')' after if condition");
    st->then_branch = parse_stmt();
    if (match(TokenKind::KwElse)) {
        st->else_branch = parse_stmt();
    }
    return st;
}

std::unique_ptr<Stmt> Parser::parse_while() {
    auto st = std::make_unique<Stmt>();
    st->kind = Stmt::Kind::While;
    st->loc = peek().loc;
    expect(TokenKind::KwWhile, "expected 'while'");
    expect(TokenKind::LParen, "expected '(' after 'while'");
    st->cond = parse_expr();
    expect(TokenKind::RParen, "expected ')' after while condition");
    st->then_branch = parse_stmt();
    return st;
}

std::unique_ptr<Stmt> Parser::parse_do_while() {
    auto st = std::make_unique<Stmt>();
    st->kind = Stmt::Kind::DoWhile;
    st->loc = peek().loc;
    expect(TokenKind::KwDo, "expected 'do'");
    st->then_branch = parse_stmt();
    expect(TokenKind::KwWhile, "expected 'while' after do body");
    expect(TokenKind::LParen, "expected '('");
    st->cond = parse_expr();
    expect(TokenKind::RParen, "expected ')'");
    expect(TokenKind::Semicolon, "expected ';'");
    return st;
}

std::unique_ptr<Stmt> Parser::parse_for() {
    auto st = std::make_unique<Stmt>();
    st->kind = Stmt::Kind::For;
    st->loc = peek().loc;
    expect(TokenKind::KwFor, "expected 'for'");
    expect(TokenKind::LParen, "expected '(' after 'for'");

    if (!check(TokenKind::Semicolon)) {
        if (check(TokenKind::KwConst) || is_type_token(peek()) ||
            (check(TokenKind::Ident) && is_ignored_qualifier_ident(peek().text))) {
            size_t save = pos_;
            bool u = false, c = false, s = false;
            parse_qualifiers(u, c, s);
            TypeSpec tmp;
            if (try_parse_type(tmp) && check(TokenKind::Ident)) {
                pos_ = save;
                st->for_init = parse_var_decl_stmt(false);
            } else {
                pos_ = save;
                auto es = std::make_unique<Stmt>();
                es->kind = Stmt::Kind::ExprStmt;
                es->expr = parse_expr();
                st->for_init = std::move(es);
            }
        } else {
            auto es = std::make_unique<Stmt>();
            es->kind = Stmt::Kind::ExprStmt;
            es->expr = parse_expr();
            st->for_init = std::move(es);
        }
    }
    expect(TokenKind::Semicolon, "expected ';' after for initializer");

    if (!check(TokenKind::Semicolon)) {
        st->cond = parse_expr();
    }
    expect(TokenKind::Semicolon, "expected ';' after for condition");

    if (!check(TokenKind::RParen)) {
        st->for_step = parse_expr();
    }
    expect(TokenKind::RParen, "expected ')' after for step");
    st->then_branch = parse_stmt();
    return st;
}

std::unique_ptr<Expr> Parser::parse_expr() {
    auto e = parse_assign();
    while (match(TokenKind::Comma)) {
        auto comma = std::make_unique<Expr>();
        comma->kind = Expr::Kind::Binary;
        comma->op = ",";
        comma->loc = prev().loc;
        comma->lhs = std::move(e);
        comma->rhs = parse_assign();
        e = std::move(comma);
    }
    return e;
}

std::unique_ptr<Expr> Parser::parse_assign() {
    auto lhs = parse_ternary();
    if (check(TokenKind::Assign) || check(TokenKind::PlusAssign) || check(TokenKind::MinusAssign) ||
        check(TokenKind::MulAssign) || check(TokenKind::DivAssign)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Assign;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_assign();
        return e;
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_ternary() {
    auto cond = parse_logical_or();
    if (match(TokenKind::Question)) {
        SourceLoc loc = prev().loc;
        auto t = parse_expr();
        expect(TokenKind::Colon, "expected ':' in ternary expression");
        auto f = parse_ternary();
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Ternary;
        e->loc = loc;
        e->cond = std::move(cond);
        e->lhs = std::move(t);
        e->rhs = std::move(f);
        return e;
    }
    return cond;
}

std::unique_ptr<Expr> Parser::parse_logical_or() {
    auto lhs = parse_logical_and();
    while (match(TokenKind::PipePipe)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = "||";
        e->loc = prev().loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_logical_and();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_logical_and() {
    auto lhs = parse_bit_or();
    while (match(TokenKind::AmpAmp)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = "&&";
        e->loc = prev().loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_bit_or();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_bit_or() {
    auto lhs = parse_bit_xor();
    while (match(TokenKind::Pipe)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = "|";
        e->loc = prev().loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_bit_xor();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_bit_xor() {
    auto lhs = parse_bit_and();
    while (match(TokenKind::Caret)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = "^";
        e->loc = prev().loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_bit_and();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_bit_and() {
    auto lhs = parse_equality();
    while (match(TokenKind::Amp)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = "&";
        e->loc = prev().loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_equality();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_equality() {
    auto lhs = parse_relational();
    while (check(TokenKind::Eq) || check(TokenKind::Ne)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_relational();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_relational() {
    auto lhs = parse_shift();
    while (check(TokenKind::Lt) || check(TokenKind::Le) || check(TokenKind::Gt) || check(TokenKind::Ge)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_shift();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_shift() {
    auto lhs = parse_additive();
    while (check(TokenKind::Shl) || check(TokenKind::Shr)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_additive();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_additive() {
    auto lhs = parse_multiplicative();
    while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_multiplicative();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_multiplicative() {
    auto lhs = parse_unary();
    while (check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = std::move(lhs);
        e->rhs = parse_unary();
        lhs = std::move(e);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parse_unary() {
    if (check(TokenKind::Plus) || check(TokenKind::Minus) || check(TokenKind::Bang) ||
        check(TokenKind::Tilde) || check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
        Token op = peek();
        ++pos_;
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Unary;
        e->op = op.text;
        e->loc = op.loc;
        e->lhs = parse_unary();
        return e;
    }
    if (check(TokenKind::LParen) && is_type_token(peek(1)) && peek(2).kind == TokenKind::RParen) {
        SourceLoc loc = peek().loc;
        ++pos_;
        TypeSpec ct;
        try_parse_type(ct);
        expect(TokenKind::RParen, "expected ')' in cast");
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Cast;
        e->loc = loc;
        e->cast_type = ct;
        e->lhs = parse_unary();
        return e;
    }
    return parse_postfix();
}

std::unique_ptr<Expr> Parser::parse_postfix() {
    auto expr = parse_primary();
    while (true) {
        if (match(TokenKind::Dot)) {
            if (!check(TokenKind::Ident)) {
                error_at(peek(), "expected field or swizzle after '.'");
                break;
            }
            auto m = std::make_unique<Expr>();
            m->kind = Expr::Kind::Member;
            m->loc = peek().loc;
            m->name = peek().text;
            m->lhs = std::move(expr);
            ++pos_;
            expr = std::move(m);
        } else if (match(TokenKind::LBracket)) {
            SourceLoc loc = prev().loc;
            auto idx = parse_expr();
            expect(TokenKind::RBracket, "expected ']'");
            auto arr = std::make_unique<Expr>();
            arr->kind = Expr::Kind::Index;
            arr->loc = loc;
            arr->lhs = std::move(expr);
            arr->rhs = std::move(idx);
            expr = std::move(arr);
        } else if (match(TokenKind::PlusPlus) || match(TokenKind::MinusMinus)) {
            auto p = std::make_unique<Expr>();
            p->kind = Expr::Kind::PostIncDec;
            p->loc = prev().loc;
            p->is_inc = (prev().kind == TokenKind::PlusPlus);
            p->lhs = std::move(expr);
            expr = std::move(p);
        } else {
            break;
        }
    }
    return expr;
}

std::unique_ptr<Expr> Parser::parse_primary() {
    if (match(TokenKind::IntLit)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::IntLit;
        e->loc = prev().loc;
        e->int_val = prev().int_val;
        e->float_val = prev().float_val;
        return e;
    }
    if (match(TokenKind::FloatLit)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::FloatLit;
        e->loc = prev().loc;
        e->float_val = prev().float_val;
        return e;
    }
    if (match(TokenKind::BoolLit)) {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::BoolLit;
        e->loc = prev().loc;
        e->bool_val = prev().bool_val;
        e->int_val = prev().int_val;
        return e;
    }
    if (check(TokenKind::LBrace)) {
        return parse_init_list();
    }
    if (match(TokenKind::LParen)) {
        auto e = parse_expr();
        expect(TokenKind::RParen, "expected ')'");
        return e;
    }

    // bit_cast<T>(expr)
    if (check(TokenKind::Ident) && peek().text == "bit_cast" && peek(1).kind == TokenKind::Lt) {
        SourceLoc loc = peek().loc;
        ++pos_;
        expect(TokenKind::Lt, "expected '<'");
        TypeSpec ct;
        if (!try_parse_type(ct)) {
            error_at(peek(), "expected target type in bit_cast");
        }
        expect(TokenKind::Gt, "expected '>'");
        expect(TokenKind::LParen, "expected '('");
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Cast;
        e->loc = loc;
        e->cast_type = ct;
        e->lhs = parse_expr();
        expect(TokenKind::RParen, "expected ')'");
        return e;
    }

    // Type constructor call e.g. float4(x, y, z, 1.0)
    if (is_type_token(peek()) && peek(1).kind == TokenKind::LParen) {
        SourceLoc loc = peek().loc;
        std::string name = peek().text;
        ++pos_;
        expect(TokenKind::LParen, "expected '('");
        auto call = std::make_unique<Expr>();
        call->kind = Expr::Kind::Call;
        call->loc = loc;
        call->name = name;
        if (!check(TokenKind::RParen)) {
            do {
                call->args.push_back(parse_assign());
            } while (match(TokenKind::Comma));
        }
        expect(TokenKind::RParen, "expected ')'");
        return call;
    }

    if (match(TokenKind::Ident)) {
        SourceLoc loc = prev().loc;
        std::string name = prev().text;
        if (match(TokenKind::LParen)) {
            auto call = std::make_unique<Expr>();
            call->kind = Expr::Kind::Call;
            call->loc = loc;
            call->name = name;
            if (!check(TokenKind::RParen)) {
                do {
                    call->args.push_back(parse_assign());
                } while (match(TokenKind::Comma));
            }
            expect(TokenKind::RParen, "expected ')'");
            return call;
        }
        auto id = std::make_unique<Expr>();
        id->kind = Expr::Kind::Ident;
        id->loc = loc;
        id->name = name;
        return id;
    }

    error_at(peek(), "expected expression, got '" + peek().text + "'");
    auto err = std::make_unique<Expr>();
    err->kind = Expr::Kind::FloatLit;
    err->loc = peek().loc;
    if (!check(TokenKind::Eof)) {
        ++pos_;
    }
    return err;
}

std::unique_ptr<Expr> Parser::parse_init_list() {
    auto list = std::make_unique<Expr>();
    list->kind = Expr::Kind::InitList;
    list->loc = peek().loc;
    expect(TokenKind::LBrace, "expected '{'");
    if (!check(TokenKind::RBrace)) {
        do {
            if (check(TokenKind::RBrace)) {
                break;
            }
            list->args.push_back(parse_assign());
        } while (match(TokenKind::Comma));
    }
    expect(TokenKind::RBrace, "expected '}'");
    return list;
}

} // namespace shacc::frontend
