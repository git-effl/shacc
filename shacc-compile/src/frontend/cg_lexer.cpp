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

#include "cg_lexer.h"

#include <cctype>
#include <cstdlib>
#include <unordered_map>

namespace shacc::frontend {

namespace {

const std::unordered_map<std::string, TokenKind> &keyword_map() {
    static const std::unordered_map<std::string, TokenKind> kws = {
        {"void", TokenKind::KwVoid},
        {"bool", TokenKind::KwBool},
        {"char", TokenKind::KwChar},
        {"uchar", TokenKind::KwUChar},
        {"short", TokenKind::KwShort},
        {"ushort", TokenKind::KwUShort},
        {"int", TokenKind::KwInt},
        {"uint", TokenKind::KwUInt},
        {"unsigned", TokenKind::KwUnsigned},
        {"float", TokenKind::KwFloat},
        {"double", TokenKind::KwDouble},
        {"half", TokenKind::KwHalf},
        {"fixed", TokenKind::KwFixed},
        {"struct", TokenKind::KwStruct},
        {"typedef", TokenKind::KwTypedef},
        {"uniform", TokenKind::KwUniform},
        {"varying", TokenKind::KwVarying},
        {"in", TokenKind::KwIn},
        {"out", TokenKind::KwOut},
        {"inout", TokenKind::KwInOut},
        {"const", TokenKind::KwConst},
        {"static", TokenKind::KwStatic},
        {"if", TokenKind::KwIf},
        {"else", TokenKind::KwElse},
        {"for", TokenKind::KwFor},
        {"while", TokenKind::KwWhile},
        {"do", TokenKind::KwDo},
        {"return", TokenKind::KwReturn},
        {"break", TokenKind::KwBreak},
        {"continue", TokenKind::KwContinue},
        {"discard", TokenKind::KwDiscard},
        {"sampler", TokenKind::KwSampler},
        {"sampler1D", TokenKind::KwSampler1D},
        {"sampler2D", TokenKind::KwSampler2D},
        {"sampler3D", TokenKind::KwSampler3D},
        {"samplerCUBE", TokenKind::KwSamplerCube},
        {"samplerCube", TokenKind::KwSamplerCube},
        {"samplerRECT", TokenKind::KwSamplerRect},
        {"sampler2DShadow", TokenKind::KwSampler2DShadow},
        {"cbuffer", TokenKind::KwCBuffer},
        {"packoffset", TokenKind::KwPackOffset},
        {"register", TokenKind::KwRegister},
    };
    return kws;
}

} // namespace

std::vector<Token> Lexer::tokenize(const std::string &source, std::vector<Diagnostic> &diagnostics) {
    std::vector<Token> tokens;
    std::string cur_file = "<source>";
    uint32_t line = 1;
    uint32_t col = 1;
    size_t i = 0;

    auto make_loc = [&]() -> SourceLoc {
        return SourceLoc{cur_file, line, col};
    };

    while (i < source.size()) {
        char c = source[i];
        if (c == '\n') {
            ++line;
            col = 1;
            ++i;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++col;
            ++i;
            continue;
        }

        // Handle #line directives inserted by preprocessor
        if (c == '#' && col == 1) {
            size_t line_end = source.find('\n', i);
            if (line_end == std::string::npos) {
                line_end = source.size();
            }
            std::string dir = source.substr(i, line_end - i);
            if (dir.rfind("#line ", 0) == 0) {
                size_t p = 6;
                while (p < dir.size() && std::isspace(static_cast<unsigned char>(dir[p]))) {
                    ++p;
                }
                char *endp = nullptr;
                uint32_t new_line = static_cast<uint32_t>(std::strtoul(dir.c_str() + p, &endp, 10));
                if (endp != dir.c_str() + p) {
                    line = new_line;
                }
                size_t q1 = dir.find('"');
                if (q1 != std::string::npos) {
                    size_t q2 = dir.find('"', q1 + 1);
                    if (q2 != std::string::npos) {
                        cur_file = dir.substr(q1 + 1, q2 - q1 - 1);
                    }
                }
                col = 1;
                i = (line_end < source.size()) ? (line_end + 1) : line_end;
                continue;
            }
            col = 1;
            i = (line_end < source.size()) ? (line_end + 1) : line_end;
            continue;
        }

        // Identifiers / keywords
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            SourceLoc loc = make_loc();
            size_t start = i;
            while (i < source.size() && (std::isalnum(static_cast<unsigned char>(source[i])) || source[i] == '_')) {
                ++i;
                ++col;
            }
            std::string text = source.substr(start, i - start);
            if (text == "true") {
                Token t;
                t.kind = TokenKind::BoolLit;
                t.text = text;
                t.loc = loc;
                t.bool_val = true;
                t.int_val = 1;
                tokens.push_back(std::move(t));
                continue;
            }
            if (text == "false") {
                Token t;
                t.kind = TokenKind::BoolLit;
                t.text = text;
                t.loc = loc;
                t.bool_val = false;
                t.int_val = 0;
                tokens.push_back(std::move(t));
                continue;
            }
            auto it = keyword_map().find(text);
            Token t;
            t.kind = (it != keyword_map().end()) ? it->second : TokenKind::Ident;
            t.text = std::move(text);
            t.loc = loc;
            tokens.push_back(std::move(t));
            continue;
        }

        // Numeric literals
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1 < source.size() && std::isdigit(static_cast<unsigned char>(source[i + 1])))) {
            SourceLoc loc = make_loc();
            size_t start = i;
            bool is_float = false;
            if (c == '0' && i + 1 < source.size() && (source[i + 1] == 'x' || source[i + 1] == 'X')) {
                i += 2;
                col += 2;
                while (i < source.size() && std::isxdigit(static_cast<unsigned char>(source[i]))) {
                    ++i;
                    ++col;
                }
            } else {
                while (i < source.size() && std::isdigit(static_cast<unsigned char>(source[i]))) {
                    ++i;
                    ++col;
                }
                if (i < source.size() && source[i] == '.') {
                    is_float = true;
                    ++i;
                    ++col;
                    while (i < source.size() && std::isdigit(static_cast<unsigned char>(source[i]))) {
                        ++i;
                        ++col;
                    }
                }
                if (i < source.size() && (source[i] == 'e' || source[i] == 'E')) {
                    is_float = true;
                    ++i;
                    ++col;
                    if (i < source.size() && (source[i] == '+' || source[i] == '-')) {
                        ++i;
                        ++col;
                    }
                    while (i < source.size() && std::isdigit(static_cast<unsigned char>(source[i]))) {
                        ++i;
                        ++col;
                    }
                }
            }
            if (i < source.size() && (source[i] == 'f' || source[i] == 'F' || source[i] == 'h' || source[i] == 'H' ||
                                      source[i] == 'x' || source[i] == 'X')) {
                is_float = true;
                ++i;
                ++col;
            } else if (!is_float && i < source.size() && (source[i] == 'u' || source[i] == 'U')) {
                ++i;
                ++col;
            }
            std::string raw = source.substr(start, i - start);
            Token t;
            t.loc = loc;
            t.text = raw;
            if (is_float) {
                t.kind = TokenKind::FloatLit;
                t.float_val = std::strtod(raw.c_str(), nullptr);
            } else {
                t.kind = TokenKind::IntLit;
                t.int_val = std::strtoll(raw.c_str(), nullptr, 0);
                t.float_val = static_cast<double>(t.int_val);
            }
            tokens.push_back(std::move(t));
            continue;
        }

        // Operators and punctuation
        SourceLoc loc = make_loc();
        char next = (i + 1 < source.size()) ? source[i + 1] : '\0';
        auto push_tok = [&](TokenKind k, size_t len) {
            Token t;
            t.kind = k;
            t.text = source.substr(i, len);
            t.loc = loc;
            tokens.push_back(std::move(t));
            i += len;
            col += static_cast<uint32_t>(len);
        };

        if (c == '<' && next == '<') { push_tok(TokenKind::Shl, 2); continue; }
        if (c == '>' && next == '>') { push_tok(TokenKind::Shr, 2); continue; }
        if (c == '=' && next == '=') { push_tok(TokenKind::Eq, 2); continue; }
        if (c == '!' && next == '=') { push_tok(TokenKind::Ne, 2); continue; }
        if (c == '<' && next == '=') { push_tok(TokenKind::Le, 2); continue; }
        if (c == '>' && next == '=') { push_tok(TokenKind::Ge, 2); continue; }
        if (c == '&' && next == '&') { push_tok(TokenKind::AmpAmp, 2); continue; }
        if (c == '|' && next == '|') { push_tok(TokenKind::PipePipe, 2); continue; }
        if (c == '+' && next == '+') { push_tok(TokenKind::PlusPlus, 2); continue; }
        if (c == '-' && next == '-') { push_tok(TokenKind::MinusMinus, 2); continue; }
        if (c == '+' && next == '=') { push_tok(TokenKind::PlusAssign, 2); continue; }
        if (c == '-' && next == '=') { push_tok(TokenKind::MinusAssign, 2); continue; }
        if (c == '*' && next == '=') { push_tok(TokenKind::MulAssign, 2); continue; }
        if (c == '/' && next == '=') { push_tok(TokenKind::DivAssign, 2); continue; }

        switch (c) {
        case '(': push_tok(TokenKind::LParen, 1); continue;
        case ')': push_tok(TokenKind::RParen, 1); continue;
        case '{': push_tok(TokenKind::LBrace, 1); continue;
        case '}': push_tok(TokenKind::RBrace, 1); continue;
        case '[': push_tok(TokenKind::LBracket, 1); continue;
        case ']': push_tok(TokenKind::RBracket, 1); continue;
        case ';': push_tok(TokenKind::Semicolon, 1); continue;
        case ':': push_tok(TokenKind::Colon, 1); continue;
        case ',': push_tok(TokenKind::Comma, 1); continue;
        case '.': push_tok(TokenKind::Dot, 1); continue;
        case '?': push_tok(TokenKind::Question, 1); continue;
        case '=': push_tok(TokenKind::Assign, 1); continue;
        case '+': push_tok(TokenKind::Plus, 1); continue;
        case '-': push_tok(TokenKind::Minus, 1); continue;
        case '*': push_tok(TokenKind::Star, 1); continue;
        case '/': push_tok(TokenKind::Slash, 1); continue;
        case '%': push_tok(TokenKind::Percent, 1); continue;
        case '!': push_tok(TokenKind::Bang, 1); continue;
        case '~': push_tok(TokenKind::Tilde, 1); continue;
        case '&': push_tok(TokenKind::Amp, 1); continue;
        case '|': push_tok(TokenKind::Pipe, 1); continue;
        case '^': push_tok(TokenKind::Caret, 1); continue;
        case '<': push_tok(TokenKind::Lt, 1); continue;
        case '>': push_tok(TokenKind::Gt, 1); continue;
        default: {
            Diagnostic d;
            d.level = SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR;
            d.code = 1002;
            d.loc = loc;
            d.message = std::string("unexpected character '") + c + "'";
            diagnostics.push_back(std::move(d));
            ++i;
            ++col;
            break;
        }
        }
    }

    Token eof;
    eof.kind = TokenKind::Eof;
    eof.loc = make_loc();
    tokens.push_back(std::move(eof));
    return tokens;
}

} // namespace shacc::frontend
