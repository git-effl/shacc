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

#include <cstdint>
#include <string>
#include <vector>

namespace shacc::frontend {

enum class TokenKind {
    Eof,
    Ident,
    IntLit,
    FloatLit,
    BoolLit,

    // Keywords
    KwVoid,
    KwBool,
    KwChar,
    KwUChar,
    KwShort,
    KwUShort,
    KwInt,
    KwUInt,
    KwUnsigned,
    KwFloat,
    KwDouble,
    KwHalf,
    KwFixed,
    KwStruct,
    KwTypedef,
    KwUniform,
    KwVarying,
    KwIn,
    KwOut,
    KwInOut,
    KwConst,
    KwStatic,
    KwIf,
    KwElse,
    KwFor,
    KwWhile,
    KwDo,
    KwReturn,
    KwBreak,
    KwContinue,
    KwDiscard,
    KwSampler,
    KwSampler1D,
    KwSampler2D,
    KwSampler3D,
    KwSamplerCube,
    KwSamplerRect,
    KwSampler2DShadow,
    KwCBuffer,
    KwPackOffset,
    KwRegister,

    // Punctuation & Operators
    LParen,
    RParen,
    LBrace,
    RBrace,
    LBracket,
    RBracket,
    Semicolon,
    Colon,
    Comma,
    Dot,
    Question,
    Assign,
    PlusAssign,
    MinusAssign,
    MulAssign,
    DivAssign,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    PlusPlus,
    MinusMinus,
    Bang,
    Tilde,
    Amp,
    Pipe,
    Caret,
    AmpAmp,
    PipePipe,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Shl,
    Shr
};

struct Token {
    TokenKind kind = TokenKind::Eof;
    std::string text;
    SourceLoc loc;
    double float_val = 0.0;
    int64_t int_val = 0;
    bool bool_val = false;
};

class Lexer {
public:
    std::vector<Token> tokenize(const std::string &source, std::vector<Diagnostic> &diagnostics);
};

} // namespace shacc::frontend
