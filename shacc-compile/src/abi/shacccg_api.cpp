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

#include <shacccg/arena.h>
#include <shacccg/shacccg.h>

#include "../backend/gxp_builder.h"
#include "../backend/reg_alloc.h"
#include "../frontend/cg_lexer.h"
#include "../frontend/cg_lower.h"
#include "../frontend/cg_parser.h"
#include "../frontend/cg_preprocessor.h"

#include <util/types.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

struct SceShaccCgParameterImpl {
    const char *name = nullptr;
    SceShaccCgParameterClass param_class = SCE_SHACCCG_PARAMETER_CLASS_SCALAR;
    SceShaccCgParameterBaseType base_type = SCE_SHACCCG_BASE_TYPE_FLOAT;
    SceShaccCgParameterDirection direction = SCE_SHACCCG_PARAMETER_DIRECTION_IN;
    SceShaccCgParameterVariability variability = SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM;
    SceShaccCgParameterMemoryLayout mem_layout = SCE_SHACCCG_PARAMETER_MEMLAYOUT_GENERIC;
    SceShaccCgParameterSemantic semantic = SCE_SHACCCG_PARAMETER_SEMANTIC_NONE;
    uint32_t semantic_index = 0;
    uint32_t vector_width = 1;
    uint32_t rows = 1;
    uint32_t cols = 1;
    uint32_t array_size = 0;
    uint32_t resource_index = 0;
    uint32_t buffer_index = 14;
    const char *user_type = nullptr;
    int32_t referenced = 1;
    int32_t reg_format = 0;

    SceShaccCgParameterImpl *next = nullptr;
    SceShaccCgParameterImpl *first_child = nullptr;
    SceShaccCgParameterImpl **array_elems = nullptr;
    SceShaccCgParameterImpl **matrix_rows = nullptr;
};

namespace {

constexpr uint32_t COMPILE_RECORD_MAGIC = 0x53484347u; // 'SHCG'

struct CompileInternalState {
    shacc::Arena *arena = nullptr;
    SceShaccCgParameterImpl *first_param = nullptr;
    std::vector<SceShaccCgParameterImpl *> flat_params;
    std::unordered_map<std::string, const SceShaccCgSourceFile *> diag_files;
};

struct CompileOutputRecord {
    uint32_t magic = 0;
    CompileInternalState *state = nullptr;
    SceShaccCgCompileOutput public_output{};
};

CompileOutputRecord *recover_record(const SceShaccCgCompileOutput *output) {
    if (!output) {
        return nullptr;
    }
    const auto *base = reinterpret_cast<const uint8_t *>(output) - offsetof(CompileOutputRecord, public_output);
    auto *rec = const_cast<CompileOutputRecord *>(reinterpret_cast<const CompileOutputRecord *>(base));
    if (rec->magic != COMPILE_RECORD_MAGIC || !rec->state) {
        return nullptr;
    }
    return rec;
}

shacc::AllocatorCallbacks g_allocator{};

bool file_exists_readable(const char *path) {
    if (!path) {
        return false;
    }
    std::FILE *fp = std::fopen(path, "rb");
    if (!fp) {
        return false;
    }
    std::fclose(fp);
    return true;
}

bool read_file_bytes(const char *path, std::string &out) {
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

SceShaccCgSourceFile *default_open_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)includedFrom;
    (void)compileOptions;
    if (!fileName) {
        if (errorString) *errorString = "null filename";
        return nullptr;
    }
    std::string content;
    if (!read_file_bytes(fileName, content)) {
        if (errorString) *errorString = "unable to open source file";
        return nullptr;
    }

    auto *sf = static_cast<SceShaccCgSourceFile *>(g_allocator.allocate(sizeof(SceShaccCgSourceFile)));
    if (!sf) {
        if (errorString) *errorString = "out of memory";
        return nullptr;
    }
    size_t name_len = std::strlen(fileName);
    char *name_buf = static_cast<char *>(g_allocator.allocate(name_len + 1));
    char *text_buf = static_cast<char *>(g_allocator.allocate(content.size() + 1));
    if (!name_buf || !text_buf) {
        g_allocator.deallocate(name_buf);
        g_allocator.deallocate(text_buf);
        g_allocator.deallocate(sf);
        if (errorString) *errorString = "out of memory";
        return nullptr;
    }
    std::memcpy(name_buf, fileName, name_len + 1);
    if (!content.empty()) {
        std::memcpy(text_buf, content.data(), content.size());
    }
    text_buf[content.size()] = '\0';
    sf->fileName = name_buf;
    sf->text = text_buf;
    sf->size = static_cast<uint32_t>(content.size());
    return sf;
}

void default_release_file(
    const SceShaccCgSourceFile *file,
    const SceShaccCgCompileOptions *compileOptions) {
    (void)compileOptions;
    if (!file) {
        return;
    }
    g_allocator.deallocate(const_cast<char *>(file->fileName));
    g_allocator.deallocate(const_cast<char *>(file->text));
    g_allocator.deallocate(const_cast<SceShaccCgSourceFile *>(file));
}

const char *default_locate_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    uint32_t searchPathCount,
    const char *const *searchPaths,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)includedFrom;
    (void)compileOptions;
    (void)errorString;
    if (!fileName) {
        return nullptr;
    }
    if (file_exists_readable(fileName)) {
        return fileName;
    }
    if (searchPaths) {
        size_t fname_len = std::strlen(fileName);
        for (uint32_t i = 0; i < searchPathCount; ++i) {
            if (!searchPaths[i]) {
                continue;
            }
            thread_local char resolved_buf[1024];
            size_t dir_len = std::strlen(searchPaths[i]);
            bool need_slash = (dir_len > 0 && searchPaths[i][dir_len - 1] != '/' && searchPaths[i][dir_len - 1] != '\\');
            size_t total_len = dir_len + (need_slash ? 1u : 0u) + fname_len;
            if (total_len + 1 > sizeof(resolved_buf)) {
                continue;
            }
            std::memcpy(resolved_buf, searchPaths[i], dir_len);
            size_t pos = dir_len;
            if (need_slash) {
                resolved_buf[pos++] = '/';
            }
            std::memcpy(resolved_buf + pos, fileName, fname_len + 1);
            if (file_exists_readable(resolved_buf)) {
                return resolved_buf;
            }
        }
    }
    return fileName;
}

const char *default_absolute_path(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions) {
    (void)includedFrom;
    (void)compileOptions;
    return fileName;
}

void default_release_file_name(
    const char *fileName,
    const SceShaccCgCompileOptions *compileOptions) {
    (void)fileName;
    (void)compileOptions;
}

int32_t default_file_date(
    const SceShaccCgSourceFile *file,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    int64_t *timeLastStatusChange,
    int64_t *timeLastModified) {
    (void)file;
    (void)includedFrom;
    (void)compileOptions;
    if (timeLastStatusChange) *timeLastStatusChange = 0;
    if (timeLastModified) *timeLastModified = 0;
    return 0;
}

SceShaccCgSourceFile *trivial_open_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)fileName;
    (void)includedFrom;
    (void)compileOptions;
    if (errorString) {
        *errorString = "no file system callback configured";
    }
    return nullptr;
}

void trivial_release_file(
    const SceShaccCgSourceFile *file,
    const SceShaccCgCompileOptions *compileOptions) {
    (void)file;
    (void)compileOptions;
}

const char *trivial_locate_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    uint32_t searchPathCount,
    const char *const *searchPaths,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)includedFrom;
    (void)searchPathCount;
    (void)searchPaths;
    (void)compileOptions;
    (void)errorString;
    return fileName;
}

const SceShaccCgSourceFile *intern_diag_file(CompileInternalState &state, const std::string &name) {
    auto it = state.diag_files.find(name);
    if (it != state.diag_files.end()) {
        return it->second;
    }
    auto *sf = state.arena->make<SceShaccCgSourceFile>();
    if (!sf) {
        return nullptr;
    }
    sf->fileName = state.arena->strdup(name.empty() ? "<unknown>" : name);
    sf->text = nullptr;
    sf->size = 0;
    state.diag_files.emplace(name, sf);
    return sf;
}

bool is_warning_suppressed(const SceShaccCgCompileOptions *options, uint32_t code) {
    if (!options) {
        return false;
    }
    if (options->suppressedWarnings && options->suppressedWarningsCount > 0) {
        for (uint32_t i = 0; i < options->suppressedWarningsCount; ++i) {
            if (options->suppressedWarnings[i] == code) {
                return true;
            }
        }
    }
    return false;
}

SceShaccCgParameterImpl *materialize_param(
    shacc::Arena &arena,
    const shacc::frontend::IrReflectParam &src,
    std::vector<SceShaccCgParameterImpl *> &flat_list) {
    auto *p = arena.make<SceShaccCgParameterImpl>();
    p->name = arena.strdup(src.name);
    p->param_class = src.param_class;
    p->base_type = src.base_type;
    p->direction = src.direction;
    p->variability = src.variability;
    p->mem_layout = src.mem_layout;
    p->semantic = src.semantic;
    p->semantic_index = src.semantic_index;
    p->vector_width = src.vector_width;
    p->rows = src.rows;
    p->cols = src.cols;
    p->array_size = src.array_size;
    p->resource_index = src.resource_index;
    p->buffer_index = src.buffer_index;
    p->user_type = src.user_type.empty() ? nullptr : arena.strdup(src.user_type);
    p->referenced = src.referenced ? 1 : 0;
    p->reg_format = src.reg_format ? 1 : 0;
    flat_list.push_back(p);

    // Children (struct or uniform block members)
    SceShaccCgParameterImpl *prev_child = nullptr;
    for (const auto &ch : src.children) {
        SceShaccCgParameterImpl *cp = materialize_param(arena, ch, flat_list);
        if (!p->first_child) {
            p->first_child = cp;
        } else if (prev_child) {
            prev_child->next = cp;
        }
        prev_child = cp;
    }

    // Array elements
    if (src.array_size > 0) {
        p->array_elems = arena.alloc_array<SceShaccCgParameterImpl *>(src.array_size);
        bool elem_is_sampler = (src.base_type == SCE_SHACCCG_BASE_TYPE_SAMPLER1D ||
                                src.base_type == SCE_SHACCCG_BASE_TYPE_SAMPLER2D ||
                                src.base_type == SCE_SHACCCG_BASE_TYPE_SAMPLER3D ||
                                src.base_type == SCE_SHACCCG_BASE_TYPE_SAMPLERCUBE);
        uint32_t stride = elem_is_sampler ? 1u : (src.rows * src.cols);
        for (uint32_t i = 0; i < src.array_size; ++i) {
            auto *elem = arena.make<SceShaccCgParameterImpl>(*p);
            elem->array_size = 0;
            elem->array_elems = nullptr;
            elem->next = nullptr;
            elem->param_class = elem_is_sampler
                                    ? SCE_SHACCCG_PARAMETER_CLASS_SAMPLER
                                    : ((src.rows > 1)
                                           ? SCE_SHACCCG_PARAMETER_CLASS_MATRIX
                                           : (src.cols > 1 ? SCE_SHACCCG_PARAMETER_CLASS_VECTOR : SCE_SHACCCG_PARAMETER_CLASS_SCALAR));
            elem->resource_index = src.resource_index + i * stride;
            std::string ename = src.name + "[" + std::to_string(i) + "]";
            elem->name = arena.strdup(ename);
            p->array_elems[i] = elem;
        }
    }

    // Matrix rows
    if (src.rows > 1) {
        p->matrix_rows = arena.alloc_array<SceShaccCgParameterImpl *>(src.rows);
        for (uint32_t r = 0; r < src.rows; ++r) {
            auto *row = arena.make<SceShaccCgParameterImpl>(*p);
            row->rows = 1;
            row->matrix_rows = nullptr;
            row->next = nullptr;
            row->param_class = (src.cols > 1) ? SCE_SHACCCG_PARAMETER_CLASS_VECTOR : SCE_SHACCCG_PARAMETER_CLASS_SCALAR;
            row->resource_index = src.resource_index + r * src.cols;
            std::string rname = src.name + "[" + std::to_string(r) + "]";
            row->name = arena.strdup(rname);
            p->matrix_rows[r] = row;
        }
    }

    return p;
}

} // namespace

extern "C" {

int32_t sceShaccCgSetDefaultAllocator(SceShaccCgAllocFunc allocFunc, SceShaccCgFreeFunc freeFunc) {
    g_allocator.alloc_fn = allocFunc;
    g_allocator.free_fn = freeFunc;
    return 0;
}

int32_t sceShaccCgInitializeCompileOptions(SceShaccCgCompileOptions *options) {
    if (!options) {
        return -1;
    }
    std::memset(options, 0, sizeof(SceShaccCgCompileOptions));
    options->targetProfile = SCE_SHACCCG_PROFILE_VP;
    options->entryFunctionName = "main";
    options->locale = SCE_SHACCCG_ENGLISH;
    options->optimizationLevel = 3;
    options->warningLevel = 1;
    return 0;
}

int32_t sceShaccCgSetDefaultOptions(SceShaccCgCompileOptions *options) {
    return sceShaccCgInitializeCompileOptions(options);
}

void sceShaccCgInitializeCallbackList(SceShaccCgCallbackList *callbacks, SceShaccCgCallbackDefaults defaults) {
    if (!callbacks) {
        return;
    }
    std::memset(callbacks, 0, sizeof(SceShaccCgCallbackList));
    if (defaults == SCE_SHACCCG_SYSTEM_FILES) {
        callbacks->openFile = default_open_file;
        callbacks->releaseFile = default_release_file;
        callbacks->locateFile = default_locate_file;
        callbacks->absolutePath = default_absolute_path;
        callbacks->releaseFileName = default_release_file_name;
        callbacks->fileDate = default_file_date;
    } else {
        callbacks->openFile = trivial_open_file;
        callbacks->releaseFile = trivial_release_file;
        callbacks->locateFile = trivial_locate_file;
        callbacks->absolutePath = default_absolute_path;
        callbacks->releaseFileName = default_release_file_name;
        callbacks->fileDate = default_file_date;
    }
}

int32_t sceShaccCgInitializeCompiler(void) {
    return 0;
}

void sceShaccCgReleaseCompiler(void) {
}

const char *sceShaccCgGetVersionString(void) {
    return "3.50 (shacc-compile clean-room)";
}

const SceShaccCgCompileOutput *sceShaccCgCompileProgram(
    const SceShaccCgCompileOptions *options,
    const SceShaccCgCallbackList *callbacks,
    int32_t unk) {
    (void)unk;
    void *arena_mem = g_allocator.allocate(sizeof(shacc::Arena));
    if (!arena_mem) {
        return nullptr;
    }
    auto *arena = new (arena_mem) shacc::Arena(g_allocator);
    auto *state = arena->make<CompileInternalState>();
    auto *record = arena->make<CompileOutputRecord>();
    if (!state || !record) {
        if (state) state->~CompileInternalState();
        arena->~Arena();
        g_allocator.deallocate(arena);
        return nullptr;
    }
    state->arena = arena;
    record->magic = COMPILE_RECORD_MAGIC;
    record->state = state;

    std::vector<shacc::frontend::Diagnostic> all_diags;
    auto finalize_with_diags = [&](bool success, const uint8_t *prog_bytes, uint32_t prog_size) -> const SceShaccCgCompileOutput * {
        bool promoted_error = false;
        std::vector<shacc::frontend::Diagnostic> emitted;
        emitted.reserve(all_diags.size());
        for (auto d : all_diags) {
            if (d.level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING) {
                if ((options && options->warningLevel == 0) || is_warning_suppressed(options, d.code)) {
                    continue;
                }
                if (options && options->warningsAsErrors) {
                    d.level = SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR;
                    promoted_error = true;
                }
            }
            emitted.push_back(std::move(d));
        }

        if (success && !promoted_error && prog_bytes && prog_size > 0) {
            record->public_output.programData = arena->copy_bytes(prog_bytes, prog_size, 16);
            record->public_output.programSize = prog_size;
        }
        record->public_output.diagnosticCount = static_cast<int32_t>(emitted.size());
        if (!emitted.empty()) {
            auto *diag_arr = arena->alloc_array<SceShaccCgDiagnosticMessage>(emitted.size());
            for (size_t wi = 0; wi < emitted.size(); ++wi) {
                const auto &d = emitted[wi];
                auto *loc = arena->make<SceShaccCgSourceLocation>();
                loc->file = intern_diag_file(*state, d.loc.file);
                loc->lineNumber = d.loc.line;
                loc->columnNumber = d.loc.column;
                diag_arr[wi].level = d.level;
                diag_arr[wi].code = d.code;
                diag_arr[wi].location = loc;
                diag_arr[wi].message = arena->strdup(d.message);
            }
            record->public_output.diagnostics = diag_arr;
        }
        return &record->public_output;
    };

    if (!options || !options->mainSourceFile) {
        all_diags.push_back(shacc::frontend::Diagnostic{
            SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR, 1, shacc::frontend::SourceLoc{"<none>", 0, 0}, "missing mainSourceFile"});
        return finalize_with_diags(false, nullptr, 0);
    }

    SceShaccCgCallbackList effective_cb{};
    if (callbacks) {
        effective_cb = *callbacks;
    } else {
        sceShaccCgInitializeCallbackList(&effective_cb, SCE_SHACCCG_SYSTEM_FILES);
    }

    SceShaccCgSourceFile root_file{options->mainSourceFile, nullptr, 0};
    SceShaccCgSourceLocation root_loc{&root_file, 1, 1};
    const char *err_str = nullptr;
    SceShaccCgSourceFile *src_file = nullptr;
    if (effective_cb.openFile) {
        src_file = effective_cb.openFile(options->mainSourceFile, &root_loc, options, &err_str);
    } else {
        src_file = default_open_file(options->mainSourceFile, &root_loc, options, &err_str);
    }

    if (!src_file || !src_file->text) {
        all_diags.push_back(shacc::frontend::Diagnostic{
            SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR,
            2,
            shacc::frontend::SourceLoc{options->mainSourceFile, 1, 1},
            err_str ? err_str : "failed to open main source file"});
        return finalize_with_diags(false, nullptr, 0);
    }

    std::string main_name = src_file->fileName ? src_file->fileName : options->mainSourceFile;
    std::string main_text(src_file->text, src_file->size ? src_file->size : std::strlen(src_file->text));
    if (effective_cb.releaseFile) {
        effective_cb.releaseFile(src_file, options);
    } else if (!callbacks) {
        default_release_file(src_file, options);
    }

    // 1. Preprocess
    shacc::frontend::Preprocessor pp;
    auto pp_res = pp.run(main_name, main_text, options, &effective_cb);
    all_diags.insert(all_diags.end(), pp_res.diagnostics.begin(), pp_res.diagnostics.end());
    if (pp_res.has_errors) {
        return finalize_with_diags(false, nullptr, 0);
    }

    // 2. Lex
    shacc::frontend::Lexer lexer;
    auto tokens = lexer.tokenize(pp_res.source, all_diags);
    for (const auto &d : all_diags) {
        if (d.level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR) {
            return finalize_with_diags(false, nullptr, 0);
        }
    }

    // 3. Parse
    shacc::frontend::Parser parser;
    auto ast = parser.parse(tokens);
    all_diags.insert(all_diags.end(), parser.diagnostics().begin(), parser.diagnostics().end());
    if (parser.has_errors()) {
        return finalize_with_diags(false, nullptr, 0);
    }

    // 4. Lower to IR
    shacc::frontend::Lowerer lowerer;
    std::string entry = (options->entryFunctionName && options->entryFunctionName[0])
                            ? options->entryFunctionName
                            : "main";
    auto ir = lowerer.lower(ast, entry, options->targetProfile);
    all_diags.insert(all_diags.end(), lowerer.diagnostics().begin(), lowerer.diagnostics().end());
    if (lowerer.has_errors()) {
        return finalize_with_diags(false, nullptr, 0);
    }

    // 5. Register Allocation & USSE Codegen
    shacc::backend::RegisterAllocatorAndCodegen codegen;
    auto compiled = codegen.compile(ir);

    // 6. GXP Binary Serialization
    uint32_t src_guid = shacc::util::fnv1a_32(main_text.data(), main_text.size());
    shacc::backend::GxpBuilder gxp;
    auto binary = gxp.build(ir, compiled, src_guid);

    // 7. Materialize reflection parameters into compile Arena
    SceShaccCgParameterImpl *prev_p = nullptr;
    for (const auto &rp : ir.reflect_params) {
        SceShaccCgParameterImpl *mp = materialize_param(*arena, rp, state->flat_params);
        if (!state->first_param) {
            state->first_param = mp;
        } else if (prev_p) {
            prev_p->next = mp;
        }
        prev_p = mp;
    }

    return finalize_with_diags(true, binary.data(), static_cast<uint32_t>(binary.size()));
}

void sceShaccCgDestroyCompileOutput(const SceShaccCgCompileOutput *output) {
    CompileOutputRecord *rec = recover_record(output);
    if (!rec) {
        return;
    }
    CompileInternalState *state = rec->state;
    shacc::Arena *arena = state->arena;
    shacc::AllocatorCallbacks cb = arena->callbacks();
    rec->magic = 0;
    rec->state = nullptr;
    state->~CompileInternalState();
    arena->~Arena();
    cb.deallocate(arena);
}

SceShaccCgParameter sceShaccCgGetFirstParameter(const SceShaccCgCompileOutput *output) {
    CompileOutputRecord *rec = recover_record(output);
    return rec ? rec->state->first_param : nullptr;
}

SceShaccCgParameter sceShaccCgGetNextParameter(SceShaccCgParameter param) {
    return param ? param->next : nullptr;
}

SceShaccCgParameter sceShaccCgGetParameterByName(const SceShaccCgCompileOutput *output, const char *name) {
    CompileOutputRecord *rec = recover_record(output);
    if (!rec || !name) {
        return nullptr;
    }
    for (auto *p : rec->state->flat_params) {
        if (p->name && std::strcmp(p->name, name) == 0) {
            return p;
        }
    }
    return nullptr;
}

SceShaccCgParameter sceShaccCgGetFirstStructParameter(SceShaccCgParameter param) {
    if (!param || param->param_class != SCE_SHACCCG_PARAMETER_CLASS_STRUCT) {
        return nullptr;
    }
    return param->first_child;
}

SceShaccCgParameter sceShaccCgGetFirstUniformBlockParameter(SceShaccCgParameter param) {
    if (!param || param->param_class != SCE_SHACCCG_PARAMETER_CLASS_UNIFORMBLOCK) {
        return nullptr;
    }
    return param->first_child;
}

SceShaccCgParameter sceShaccCgGetArrayParameter(SceShaccCgParameter param, uint32_t index) {
    if (!param || !param->array_elems || index >= param->array_size) {
        return nullptr;
    }
    return param->array_elems[index];
}

SceShaccCgParameter sceShaccCgGetRowParameter(SceShaccCgParameter param, uint32_t index) {
    if (!param || !param->matrix_rows || index >= param->rows) {
        return nullptr;
    }
    return param->matrix_rows[index];
}

const char *sceShaccCgGetParameterName(SceShaccCgParameter param) {
    return param ? param->name : nullptr;
}

SceShaccCgParameterClass sceShaccCgGetParameterClass(SceShaccCgParameter param) {
    return param ? param->param_class : SCE_SHACCCG_PARAMETER_CLASS_SCALAR;
}

SceShaccCgParameterBaseType sceShaccCgGetParameterBaseType(SceShaccCgParameter param) {
    return param ? param->base_type : SCE_SHACCCG_BASE_TYPE_UNKNOWN;
}

SceShaccCgParameterDirection sceShaccCgGetParameterDirection(SceShaccCgParameter param) {
    return param ? param->direction : SCE_SHACCCG_PARAMETER_DIRECTION_IN;
}

SceShaccCgParameterVariability sceShaccCgGetParameterVariability(SceShaccCgParameter param) {
    return param ? param->variability : SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM;
}

SceShaccCgParameterMemoryLayout sceShaccCgGetParameterMemoryLayout(SceShaccCgParameter param) {
    return param ? param->mem_layout : SCE_SHACCCG_PARAMETER_MEMLAYOUT_GENERIC;
}

SceShaccCgParameterSemantic sceShaccCgGetParameterSemantic(SceShaccCgParameter param, uint32_t *semanticIndex) {
    if (!param) {
        if (semanticIndex) *semanticIndex = 0;
        return SCE_SHACCCG_PARAMETER_SEMANTIC_NONE;
    }
    if (semanticIndex) {
        *semanticIndex = param->semantic_index;
    }
    return param->semantic;
}

uint32_t sceShaccCgGetParameterVectorWidth(SceShaccCgParameter param) {
    return param ? param->vector_width : 0;
}

uint32_t sceShaccCgGetParameterRows(SceShaccCgParameter param) {
    return param ? param->rows : 0;
}

uint32_t sceShaccCgGetParameterColumns(SceShaccCgParameter param) {
    return param ? param->cols : 0;
}

uint32_t sceShaccCgGetArraySize(SceShaccCgParameter param) {
    return param ? param->array_size : 0;
}

uint32_t sceShaccCgGetParameterResourceIndex(SceShaccCgParameter param) {
    return param ? param->resource_index : 0;
}

uint32_t sceShaccCgGetParameterBufferIndex(SceShaccCgParameter param) {
    return param ? param->buffer_index : 0;
}

const char *sceShaccCgGetParameterUserType(SceShaccCgParameter param) {
    return param ? param->user_type : nullptr;
}

int32_t sceShaccCgIsParameterReferenced(SceShaccCgParameter param) {
    return param ? param->referenced : 0;
}

int32_t sceShaccCgIsParameterRegFormat(SceShaccCgParameter param) {
    return param ? param->reg_format : 0;
}

uint32_t sceShaccCgGetSamplerQueryFormatPrecisionCount(SceShaccCgParameter param) {
    if (!param || param->param_class != SCE_SHACCCG_PARAMETER_CLASS_SAMPLER) {
        return 0;
    }
    return 1;
}

SceShaccCgSamplerQueryPrecision sceShaccCgGetSamplerQueryFormatPrecision(SceShaccCgParameter param, uint32_t index) {
    (void)param;
    (void)index;
    return SCE_SHACCCG_SAMPLER_PRECISION_F16;
}

uint32_t sceShaccCgGetSamplerQueryFormatWidth(SceShaccCgParameter param, uint32_t index) {
    (void)param;
    (void)index;
    return 4;
}

} // extern "C"
