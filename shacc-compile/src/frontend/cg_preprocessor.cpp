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

#include "cg_preprocessor.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace shacc::frontend {

namespace {

inline bool is_ident_start(char c) {
    return (std::isalpha(static_cast<unsigned char>(c)) != 0) || c == '_';
}

inline bool is_ident_char(char c) {
    return (std::isalnum(static_cast<unsigned char>(c)) != 0) || c == '_';
}

inline std::string trim_ws(const std::string &s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r')) {
        ++b;
    }
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) {
        --e;
    }
    return s.substr(b, e - b);
}

bool read_file_binary(const char *path, std::string &out) {
    if (!path) {
        return false;
    }
    std::FILE *fp = std::fopen(path, "rb");
    if (!fp) {
        return false;
    }
    out.clear();
    if (std::fseek(fp, 0, SEEK_END) == 0) {
        long sz = std::ftell(fp);
        if (sz > 0) {
            out.reserve(static_cast<size_t>(sz));
        }
        std::rewind(fp);
    }
    char buf[4096];
    while (true) {
        size_t n = std::fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            out.append(buf, n);
        }
        if (n < sizeof(buf)) {
            break;
        }
    }
    bool err = (std::ferror(fp) != 0);
    std::fclose(fp);
    return !err;
}

class ExprParser {
public:
    ExprParser(const std::string &expr, const std::unordered_map<std::string, Preprocessor::Macro> &macros)
        : expr_(expr), macros_(macros) {}

    int64_t parse() {
        return parse_logical_or();
    }

private:
    const std::string &expr_;
    const std::unordered_map<std::string, Preprocessor::Macro> &macros_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < expr_.size() && std::isspace(static_cast<unsigned char>(expr_[pos_]))) {
            ++pos_;
        }
    }

    bool match(const char *tok) {
        skip_ws();
        size_t len = std::char_traits<char>::length(tok);
        if (expr_.compare(pos_, len, tok) == 0) {
            if (is_ident_char(tok[0]) && pos_ + len < expr_.size() && is_ident_char(expr_[pos_ + len])) {
                return false;
            }
            pos_ += len;
            return true;
        }
        return false;
    }

    std::string read_ident() {
        skip_ws();
        size_t start = pos_;
        while (pos_ < expr_.size() && is_ident_char(expr_[pos_])) {
            ++pos_;
        }
        return expr_.substr(start, pos_ - start);
    }

    int64_t parse_logical_or() {
        int64_t lhs = parse_logical_and();
        while (match("||")) {
            int64_t rhs = parse_logical_and();
            lhs = (lhs != 0 || rhs != 0) ? 1 : 0;
        }
        return lhs;
    }

    int64_t parse_logical_and() {
        int64_t lhs = parse_bit_or();
        while (match("&&")) {
            int64_t rhs = parse_bit_or();
            lhs = (lhs != 0 && rhs != 0) ? 1 : 0;
        }
        return lhs;
    }

    int64_t parse_bit_or() {
        int64_t lhs = parse_bit_xor();
        while (true) {
            skip_ws();
            if (pos_ < expr_.size() && expr_[pos_] == '|' && (pos_ + 1 >= expr_.size() || expr_[pos_ + 1] != '|')) {
                ++pos_;
                lhs = lhs | parse_bit_xor();
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_bit_xor() {
        int64_t lhs = parse_bit_and();
        while (match("^")) {
            lhs = lhs ^ parse_bit_and();
        }
        return lhs;
    }

    int64_t parse_bit_and() {
        int64_t lhs = parse_equality();
        while (true) {
            skip_ws();
            if (pos_ < expr_.size() && expr_[pos_] == '&' && (pos_ + 1 >= expr_.size() || expr_[pos_ + 1] != '&')) {
                ++pos_;
                lhs = lhs & parse_equality();
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_equality() {
        int64_t lhs = parse_relational();
        while (true) {
            if (match("==")) {
                lhs = (lhs == parse_relational()) ? 1 : 0;
            } else if (match("!=")) {
                lhs = (lhs != parse_relational()) ? 1 : 0;
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_relational() {
        int64_t lhs = parse_shift();
        while (true) {
            if (match("<=")) {
                lhs = (lhs <= parse_shift()) ? 1 : 0;
            } else if (match(">=")) {
                lhs = (lhs >= parse_shift()) ? 1 : 0;
            } else if (match("<")) {
                if (pos_ < expr_.size() && expr_[pos_] == '<') {
                    --pos_;
                    break;
                }
                lhs = (lhs < parse_shift()) ? 1 : 0;
            } else if (match(">")) {
                if (pos_ < expr_.size() && expr_[pos_] == '>') {
                    --pos_;
                    break;
                }
                lhs = (lhs > parse_shift()) ? 1 : 0;
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_shift() {
        int64_t lhs = parse_add();
        while (true) {
            if (match("<<")) {
                lhs = lhs << parse_add();
            } else if (match(">>")) {
                lhs = lhs >> parse_add();
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_add() {
        int64_t lhs = parse_mul();
        while (true) {
            if (match("+")) {
                lhs += parse_mul();
            } else if (match("-")) {
                lhs -= parse_mul();
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_mul() {
        int64_t lhs = parse_unary();
        while (true) {
            if (match("*")) {
                lhs *= parse_unary();
            } else if (match("/")) {
                int64_t rhs = parse_unary();
                lhs = (rhs != 0) ? (lhs / rhs) : 0;
            } else if (match("%")) {
                int64_t rhs = parse_unary();
                lhs = (rhs != 0) ? (lhs % rhs) : 0;
            } else {
                break;
            }
        }
        return lhs;
    }

    int64_t parse_unary() {
        if (match("!")) {
            return parse_unary() == 0 ? 1 : 0;
        }
        if (match("~")) {
            return ~parse_unary();
        }
        if (match("-")) {
            return -parse_unary();
        }
        if (match("+")) {
            return +parse_unary();
        }
        if (match("defined")) {
            skip_ws();
            bool paren = match("(");
            std::string id = read_ident();
            if (paren) {
                match(")");
            }
            return macros_.count(id) ? 1 : 0;
        }
        return parse_primary();
    }

    int64_t parse_primary() {
        skip_ws();
        if (match("(")) {
            int64_t v = parse_logical_or();
            match(")");
            return v;
        }
        if (pos_ < expr_.size() && std::isdigit(static_cast<unsigned char>(expr_[pos_]))) {
            char *endp = nullptr;
            int64_t val = std::strtoll(expr_.c_str() + pos_, &endp, 0);
            pos_ = static_cast<size_t>(endp - expr_.c_str());
            while (pos_ < expr_.size() && (expr_[pos_] == 'u' || expr_[pos_] == 'U' || expr_[pos_] == 'l' || expr_[pos_] == 'L')) {
                ++pos_;
            }
            return val;
        }
        if (pos_ < expr_.size() && is_ident_start(expr_[pos_])) {
            std::string id = read_ident();
            auto it = macros_.find(id);
            if (it != macros_.end() && !it->second.is_function) {
                ExprParser sub(it->second.body, macros_);
                return sub.parse();
            }
            return 0;
        }
        if (pos_ < expr_.size()) {
            ++pos_;
        }
        return 0;
    }
};

} // namespace

std::string Preprocessor::strip_comments_and_splices(const std::string &input) {
    // Pass 1: join line splices while preserving line count by tracking newlines
    std::string spliced;
    spliced.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '\r') {
            continue;
        }
        if (input[i] == '\\' && i + 1 < input.size() && input[i + 1] == '\n') {
            ++i;
            continue;
        }
        if (input[i] == '\\' && i + 2 < input.size() && input[i + 1] == '\r' && input[i + 2] == '\n') {
            i += 2;
            continue;
        }
        spliced.push_back(input[i]);
    }

    // Pass 2: strip // and /* ... */ comments outside string/char literals
    std::string out;
    out.reserve(spliced.size());
    bool in_str = false;
    bool in_chr = false;
    bool in_line_comment = false;
    bool in_block_comment = false;

    for (size_t i = 0; i < spliced.size(); ++i) {
        char c = spliced[i];
        char next = (i + 1 < spliced.size()) ? spliced[i + 1] : '\0';

        if (in_line_comment) {
            if (c == '\n') {
                in_line_comment = false;
                out.push_back('\n');
            }
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && next == '/') {
                in_block_comment = false;
                out.push_back(' ');
                ++i;
            } else if (c == '\n') {
                out.push_back('\n');
            }
            continue;
        }
        if (in_str) {
            out.push_back(c);
            if (c == '\\' && i + 1 < spliced.size()) {
                out.push_back(spliced[++i]);
            } else if (c == '"') {
                in_str = false;
            }
            continue;
        }
        if (in_chr) {
            out.push_back(c);
            if (c == '\\' && i + 1 < spliced.size()) {
                out.push_back(spliced[++i]);
            } else if (c == '\'') {
                in_chr = false;
            }
            continue;
        }

        if (c == '/' && next == '/') {
            in_line_comment = true;
            ++i;
            continue;
        }
        if (c == '/' && next == '*') {
            in_block_comment = true;
            ++i;
            continue;
        }
        if (c == '"') {
            in_str = true;
            out.push_back(c);
            continue;
        }
        if (c == '\'') {
            in_chr = true;
            out.push_back(c);
            continue;
        }
        out.push_back(c);
    }
    return out;
}

bool Preprocessor::is_active() const {
    for (const auto &frame : cond_stack_) {
        if (!frame.this_branch_active) {
            return false;
        }
    }
    return true;
}

void Preprocessor::add_diagnostic(SceShaccCgDiagnosticLevel level, uint32_t code, const std::string &file, uint32_t line, const std::string &msg) {
    Diagnostic d;
    d.level = level;
    d.code = code;
    d.loc.file = file;
    d.loc.line = line;
    d.loc.column = 1;
    d.message = msg;
    diagnostics_.push_back(std::move(d));
    if (level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR) {
        has_errors_ = true;
    }
}

void Preprocessor::add_error(const std::string &file, uint32_t line, const std::string &msg) {
    add_diagnostic(SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR, 1000, file, line, msg);
}

Preprocessor::Result Preprocessor::run(
    const std::string &main_file,
    const std::string &main_text,
    const SceShaccCgCompileOptions *options,
    const SceShaccCgCallbackList *callbacks) {
    macros_.clear();
    cond_stack_.clear();
    diagnostics_.clear();
    output_.clear();
    include_depth_ = 0;
    has_errors_ = false;
    options_ = options;
    callbacks_ = callbacks;

    // Predefined Vita / Cg macros
    macros_["__PSP2__"] = Macro{"__PSP2__", false, {}, "1"};
    macros_["__SNC__"] = Macro{"__SNC__", false, {}, "0"};
    macros_["__SHACCCG__"] = Macro{"__SHACCCG__", false, {}, "1"};
    macros_["CG_VERSION"] = Macro{"CG_VERSION", false, {}, "310"};
    if (options) {
        if (options->targetProfile == SCE_SHACCCG_PROFILE_VP) {
            macros_["__VERTEX_PROGRAM__"] = Macro{"__VERTEX_PROGRAM__", false, {}, "1"};
        } else if (options->targetProfile == SCE_SHACCCG_PROFILE_FP) {
            macros_["__FRAGMENT_PROGRAM__"] = Macro{"__FRAGMENT_PROGRAM__", false, {}, "1"};
        }
        if (options->macroDefinitions) {
            for (uint32_t i = 0; i < options->macroDefinitionCount; ++i) {
                if (!options->macroDefinitions[i]) {
                    continue;
                }
                std::string def = options->macroDefinitions[i];
                size_t eq = def.find('=');
                if (eq == std::string::npos) {
                    macros_[trim_ws(def)] = Macro{trim_ws(def), false, {}, "1"};
                } else {
                    std::string name = trim_ws(def.substr(0, eq));
                    std::string val = trim_ws(def.substr(eq + 1));
                    macros_[name] = Macro{name, false, {}, val};
                }
            }
        }
        if (options->includeFiles) {
            for (uint32_t i = 0; i < options->includeFileCount; ++i) {
                if (options->includeFiles[i]) {
                    handle_directive(main_file, std::string("#include \"") + options->includeFiles[i] + "\"", 1);
                }
            }
        }
    }

    process_buffer(main_file, main_text);

    if (!cond_stack_.empty()) {
        add_error(main_file, 1, "unterminated conditional directive (#if/#ifdef/#ifndef)");
    }

    Result res;
    res.source = std::move(output_);
    res.diagnostics = std::move(diagnostics_);
    res.has_errors = has_errors_;
    return res;
}

void Preprocessor::process_buffer(const std::string &file_name, const std::string &text) {
    std::string cleaned = strip_comments_and_splices(text);
    uint32_t line_num = 1;
    output_ += "#line 1 \"" + file_name + "\"\n";

    size_t pos = 0;
    while (pos < cleaned.size()) {
        size_t nl = cleaned.find('\n', pos);
        std::string line;
        if (nl == std::string::npos) {
            line = cleaned.substr(pos);
            pos = cleaned.size();
        } else {
            line = cleaned.substr(pos, nl - pos);
            pos = nl + 1;
        }
        std::string trimmed = trim_ws(line);
        if (!trimmed.empty() && trimmed[0] == '#') {
            handle_directive(file_name, trimmed, line_num);
            output_.push_back('\n');
        } else if (is_active()) {
            output_ += expand_macros(line, file_name, line_num, 0);
            output_.push_back('\n');
        } else {
            output_.push_back('\n');
        }
        ++line_num;
    }
}

void Preprocessor::handle_directive(const std::string &file_name, const std::string &line, uint32_t line_num) {
    size_t i = 1;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    size_t start = i;
    while (i < line.size() && is_ident_char(line[i])) {
        ++i;
    }
    std::string dir = line.substr(start, i - start);
    std::string rest = trim_ws(line.substr(i));

    if (dir == "ifdef" || dir == "ifndef") {
        bool parent_ok = is_active();
        bool cond = false;
        if (parent_ok) {
            std::string sym = trim_ws(rest);
            bool defined = macros_.count(sym) > 0;
            cond = (dir == "ifdef") ? defined : !defined;
        }
        cond_stack_.push_back(CondFrame{parent_ok, parent_ok && cond, cond, false});
        return;
    }
    if (dir == "if") {
        bool parent_ok = is_active();
        bool cond = false;
        if (parent_ok) {
            cond = (eval_if_expr(file_name, rest, line_num) != 0);
        }
        cond_stack_.push_back(CondFrame{parent_ok, parent_ok && cond, cond, false});
        return;
    }
    if (dir == "elif") {
        if (cond_stack_.empty()) {
            add_error(file_name, line_num, "#elif without matching #if");
            return;
        }
        CondFrame &top = cond_stack_.back();
        if (top.seen_else) {
            add_error(file_name, line_num, "#elif after #else");
            return;
        }
        if (!top.parent_active || top.any_branch_taken) {
            top.this_branch_active = false;
        } else {
            bool cond = (eval_if_expr(file_name, rest, line_num) != 0);
            top.this_branch_active = cond;
            if (cond) {
                top.any_branch_taken = true;
            }
        }
        return;
    }
    if (dir == "else") {
        if (cond_stack_.empty()) {
            add_error(file_name, line_num, "#else without matching #if");
            return;
        }
        CondFrame &top = cond_stack_.back();
        if (top.seen_else) {
            add_error(file_name, line_num, "duplicate #else");
            return;
        }
        top.seen_else = true;
        top.this_branch_active = top.parent_active && !top.any_branch_taken;
        top.any_branch_taken = true;
        return;
    }
    if (dir == "endif") {
        if (cond_stack_.empty()) {
            add_error(file_name, line_num, "#endif without matching #if");
            return;
        }
        cond_stack_.pop_back();
        return;
    }

    if (!is_active()) {
        return;
    }

    if (dir == "define") {
        parse_define(file_name, rest, line_num);
    } else if (dir == "undef") {
        macros_.erase(trim_ws(rest));
    } else if (dir == "error") {
        add_error(file_name, line_num, "#error " + rest);
    } else if (dir == "warning") {
        add_diagnostic(SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING, 1001, file_name, line_num, "#warning " + rest);
    } else if (dir == "pragma" || dir == "line" || dir.empty()) {
        // Handled or ignored cleanly
    } else if (dir == "include") {
        if (include_depth_ >= 32) {
            add_error(file_name, line_num, "maximum #include nesting depth exceeded");
            return;
        }
        std::string target = trim_ws(rest);
        if (target.size() >= 2 && ((target.front() == '"' && target.back() == '"') || (target.front() == '<' && target.back() == '>'))) {
            target = target.substr(1, target.size() - 2);
        } else {
            add_error(file_name, line_num, "malformed #include directive");
            return;
        }

        SceShaccCgSourceFile inc_from_file{file_name.c_str(), nullptr, 0};
        SceShaccCgSourceLocation loc{&inc_from_file, line_num, 1};
        const char *located = nullptr;
        std::string resolved = target;
        const char *err_str = nullptr;
        if (callbacks_ && callbacks_->locateFile && options_) {
            located = callbacks_->locateFile(
                target.c_str(), &loc, options_->searchPathCount, options_->searchPaths, options_, &err_str);
            if (located) {
                resolved = located;
            }
        }
        auto release_located = [&]() {
            if (located && located != target.c_str() && callbacks_ && callbacks_->releaseFileName) {
                callbacks_->releaseFileName(located, options_);
                located = nullptr;
            }
        };

        if (callbacks_ && callbacks_->openFile) {
            SceShaccCgSourceFile *inc_file = callbacks_->openFile(resolved.c_str(), &loc, options_, &err_str);
            release_located();
            if (!inc_file || !inc_file->text) {
                add_error(file_name, line_num, err_str ? err_str : ("failed to open include file: " + target));
                return;
            }
            ++include_depth_;
            std::string inc_name = inc_file->fileName ? inc_file->fileName : target;
            std::string inc_text(inc_file->text, inc_file->size ? inc_file->size : std::char_traits<char>::length(inc_file->text));
            process_buffer(inc_name, inc_text);
            --include_depth_;
            if (callbacks_->releaseFile) {
                callbacks_->releaseFile(inc_file, options_);
            }
            output_ += "#line " + std::to_string(line_num + 1) + " \"" + file_name + "\"\n";
        } else {
            release_located();
            // Fallback filesystem search via searchPaths
            std::string content;
            bool loaded = false;
            std::vector<std::string> candidates;
            candidates.push_back(target);
            if (options_ && options_->searchPaths) {
                for (uint32_t s = 0; s < options_->searchPathCount; ++s) {
                    if (options_->searchPaths[s]) {
                        std::string dir_path = options_->searchPaths[s];
                        if (!dir_path.empty() && dir_path.back() != '/' && dir_path.back() != '\\') {
                            dir_path.push_back('/');
                        }
                        candidates.push_back(dir_path + target);
                    }
                }
            }
            for (const auto &cand : candidates) {
                if (read_file_binary(cand.c_str(), content)) {
                    loaded = true;
                    break;
                }
            }
            if (!loaded) {
                add_error(file_name, line_num, "cannot open include file: " + target);
                return;
            }
            ++include_depth_;
            process_buffer(target, content);
            --include_depth_;
            output_ += "#line " + std::to_string(line_num + 1) + " \"" + file_name + "\"\n";
        }
    } else {
        add_error(file_name, line_num, "unknown preprocessor directive #" + dir);
    }
}

void Preprocessor::parse_define(const std::string &file_name, const std::string &rest, uint32_t line_num) {
    size_t i = 0;
    while (i < rest.size() && is_ident_char(rest[i])) {
        ++i;
    }
    if (i == 0) {
        add_error(file_name, line_num, "expected macro name after #define");
        return;
    }
    Macro m;
    m.name = rest.substr(0, i);
    if (i < rest.size() && rest[i] == '(') {
        m.is_function = true;
        ++i;
        while (i < rest.size() && rest[i] != ')') {
            while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i]))) {
                ++i;
            }
            size_t ps = i;
            while (i < rest.size() && is_ident_char(rest[i])) {
                ++i;
            }
            if (i > ps) {
                m.params.push_back(rest.substr(ps, i - ps));
            }
            while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i]))) {
                ++i;
            }
            if (i < rest.size() && rest[i] == ',') {
                ++i;
            }
        }
        if (i < rest.size() && rest[i] == ')') {
            ++i;
        }
    }
    m.body = trim_ws(rest.substr(i));
    macros_[m.name] = std::move(m);
}

int64_t Preprocessor::eval_if_expr(const std::string &file_name, const std::string &expr, uint32_t line_num) {
    // Expand macros while leaving `defined(X)` / `defined X` identifiers intact
    std::string expanded;
    for (size_t i = 0; i < expr.size();) {
        if (is_ident_start(expr[i])) {
            size_t start = i;
            while (i < expr.size() && is_ident_char(expr[i])) {
                ++i;
            }
            std::string tok = expr.substr(start, i - start);
            if (tok == "defined") {
                expanded += "defined";
                while (i < expr.size() && std::isspace(static_cast<unsigned char>(expr[i]))) {
                    expanded.push_back(expr[i++]);
                }
                if (i < expr.size() && expr[i] == '(') {
                    expanded.push_back(expr[i++]);
                    while (i < expr.size() && expr[i] != ')') {
                        expanded.push_back(expr[i++]);
                    }
                    if (i < expr.size() && expr[i] == ')') {
                        expanded.push_back(expr[i++]);
                    }
                } else {
                    while (i < expr.size() && is_ident_char(expr[i])) {
                        expanded.push_back(expr[i++]);
                    }
                }
            } else {
                expanded += expand_macros(tok, file_name, line_num, 0);
            }
        } else {
            expanded.push_back(expr[i++]);
        }
    }
    ExprParser parser(expanded, macros_);
    return parser.parse();
}

std::string Preprocessor::expand_macros(const std::string &line, const std::string &file_name, uint32_t line_num, int depth) const {
    if (depth > 32) {
        return line;
    }
    std::string out;
    out.reserve(line.size());
    bool in_str = false;

    for (size_t i = 0; i < line.size();) {
        char c = line[i];
        if (in_str) {
            out.push_back(c);
            if (c == '\\' && i + 1 < line.size()) {
                out.push_back(line[++i]);
            } else if (c == '"') {
                in_str = false;
            }
            ++i;
            continue;
        }
        if (c == '"') {
            in_str = true;
            out.push_back(c);
            ++i;
            continue;
        }
        if (is_ident_start(c)) {
            size_t start = i;
            while (i < line.size() && is_ident_char(line[i])) {
                ++i;
            }
            std::string id = line.substr(start, i - start);
            if (id == "__LINE__") {
                out += std::to_string(line_num);
                continue;
            }
            if (id == "__FILE__") {
                out += "\"" + file_name + "\"";
                continue;
            }

            auto it = macros_.find(id);
            if (it == macros_.end()) {
                out += id;
                continue;
            }
            const Macro &m = it->second;
            if (!m.is_function) {
                out += expand_macros(m.body, file_name, line_num, depth + 1);
                continue;
            }

            // Function-like macro: expect '('
            size_t save_i = i;
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
                ++i;
            }
            if (i >= line.size() || line[i] != '(') {
                i = save_i;
                out += id;
                continue;
            }
            ++i;
            std::vector<std::string> args;
            int paren_depth = 1;
            std::string cur;
            while (i < line.size() && paren_depth > 0) {
                char ac = line[i++];
                if (ac == '(') {
                    ++paren_depth;
                    cur.push_back(ac);
                } else if (ac == ')') {
                    --paren_depth;
                    if (paren_depth == 0) {
                        if (!cur.empty() || !args.empty()) {
                            args.push_back(trim_ws(cur));
                        }
                        break;
                    }
                    cur.push_back(ac);
                } else if (ac == ',' && paren_depth == 1) {
                    args.push_back(trim_ws(cur));
                    cur.clear();
                } else {
                    cur.push_back(ac);
                }
            }

            // Substitute parameters in macro body
            std::string subst;
            for (size_t bi = 0; bi < m.body.size();) {
                if (m.body[bi] == '#' && bi + 1 < m.body.size() && m.body[bi + 1] == '#') {
                    while (!subst.empty() && subst.back() == ' ') {
                        subst.pop_back();
                    }
                    bi += 2;
                    while (bi < m.body.size() && m.body[bi] == ' ') {
                        ++bi;
                    }
                    continue;
                }
                if (m.body[bi] == '#') {
                    size_t si = bi + 1;
                    while (si < m.body.size() && (m.body[si] == ' ' || m.body[si] == '\t')) {
                        ++si;
                    }
                    if (si < m.body.size() && is_ident_start(m.body[si])) {
                        size_t se = si;
                        while (se < m.body.size() && is_ident_char(m.body[se])) {
                            ++se;
                        }
                        std::string ptok = m.body.substr(si, se - si);
                        bool stringized = false;
                        for (size_t p = 0; p < m.params.size(); ++p) {
                            if (m.params[p] == ptok) {
                                std::string raw = (p < args.size()) ? args[p] : "";
                                subst.push_back('"');
                                for (char rc : raw) {
                                    if (rc == '\\' || rc == '"') {
                                        subst.push_back('\\');
                                    }
                                    subst.push_back(rc);
                                }
                                subst.push_back('"');
                                bi = se;
                                stringized = true;
                                break;
                            }
                        }
                        if (stringized) {
                            continue;
                        }
                    }
                }
                if (is_ident_start(m.body[bi])) {
                    size_t bs = bi;
                    while (bi < m.body.size() && is_ident_char(m.body[bi])) {
                        ++bi;
                    }
                    std::string tok = m.body.substr(bs, bi - bs);
                    bool replaced = false;
                    for (size_t p = 0; p < m.params.size(); ++p) {
                        if (m.params[p] == tok) {
                            if (p < args.size()) {
                                subst += expand_macros(args[p], file_name, line_num, depth + 1);
                            }
                            replaced = true;
                            break;
                        }
                    }
                    if (!replaced) {
                        subst += tok;
                    }
                } else {
                    subst.push_back(m.body[bi++]);
                }
            }
            out += expand_macros(subst, file_name, line_num, depth + 1);
        } else {
            out.push_back(c);
            ++i;
        }
    }
    return out;
}

} // namespace shacc::frontend
