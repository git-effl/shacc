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

#include <shacccg/shacccg.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace shacc::frontend {

struct SourceLoc {
    std::string file;
    uint32_t line = 1;
    uint32_t column = 1;
};

struct Diagnostic {
    SceShaccCgDiagnosticLevel level = SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR;
    uint32_t code = 0;
    SourceLoc loc;
    std::string message;
};

class Preprocessor {
public:
    struct Macro {
        std::string name;
        bool is_function = false;
        std::vector<std::string> params;
        std::string body;
    };

    struct Result {
        std::string source;
        std::vector<Diagnostic> diagnostics;
        bool has_errors = false;
    };

    Result run(
        const std::string &main_file,
        const std::string &main_text,
        const SceShaccCgCompileOptions *options,
        const SceShaccCgCallbackList *callbacks);

private:
    struct CondFrame {
        bool parent_active = true;
        bool this_branch_active = true;
        bool any_branch_taken = true;
        bool seen_else = false;
    };

    std::unordered_map<std::string, Macro> macros_;
    std::vector<CondFrame> cond_stack_;
    std::vector<Diagnostic> diagnostics_;
    std::unordered_set<std::string> active_expanding_;
    const SceShaccCgCompileOptions *options_ = nullptr;
    const SceShaccCgCallbackList *callbacks_ = nullptr;
    int include_depth_ = 0;
    bool has_errors_ = false;
    std::string output_;

    bool is_active() const;
    void add_diagnostic(SceShaccCgDiagnosticLevel level, uint32_t code, const std::string &file, uint32_t line, const std::string &msg);
    void add_error(const std::string &file, uint32_t line, const std::string &msg);

    void process_buffer(const std::string &file_name, const std::string &text);
    void handle_directive(const std::string &file_name, const std::string &line, uint32_t line_num);
    void parse_define(const std::string &file_name, const std::string &rest, uint32_t line_num);
    int64_t eval_if_expr(const std::string &file_name, const std::string &expr, uint32_t line_num);
    std::string expand_macros(const std::string &line, const std::string &file_name, uint32_t line_num, int depth = 0) const;

    static std::string strip_comments_and_splices(const std::string &input);
};

} // namespace shacc::frontend
