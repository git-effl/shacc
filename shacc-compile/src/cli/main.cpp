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

#include <shacccg/shacccg.h>
#include <gxm/types.h>

#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void print_usage(const char *prog) {
    std::cerr << "Usage: " << prog << " [-vs | -fs] [-entry <name>] [-I <dir>] [-D <macro>] -o <out.gxp> <input.cg>\n";
}

void print_param(SceShaccCgParameter p, int indent) {
    for (int i = 0; i < indent; ++i) {
        std::cout << "  ";
    }
    const char *name = sceShaccCgGetParameterName(p);
    uint32_t sem_idx = 0;
    SceShaccCgParameterSemantic sem = sceShaccCgGetParameterSemantic(p, &sem_idx);
    std::cout << (name ? name : "<anon>")
              << " class=" << static_cast<int>(sceShaccCgGetParameterClass(p))
              << " type=" << static_cast<int>(sceShaccCgGetParameterBaseType(p))
              << " rows=" << sceShaccCgGetParameterRows(p)
              << " cols=" << sceShaccCgGetParameterColumns(p)
              << " res=" << sceShaccCgGetParameterResourceIndex(p)
              << " sem=" << static_cast<int>(sem) << ":" << sem_idx << "\n";

    if (SceShaccCgParameter child = sceShaccCgGetFirstStructParameter(p)) {
        for (; child; child = sceShaccCgGetNextParameter(child)) {
            print_param(child, indent + 1);
        }
    }
    if (SceShaccCgParameter child = sceShaccCgGetFirstUniformBlockParameter(p)) {
        for (; child; child = sceShaccCgGetNextParameter(child)) {
            print_param(child, indent + 1);
        }
    }
}

} // namespace

int main(int argc, char **argv) {
    SceShaccCgCompileOptions opts{};
    sceShaccCgInitializeCompileOptions(&opts);

    std::string input_path;
    std::string output_path;
    std::string entry_name = "main";
    std::vector<const char *> search_paths;
    std::vector<const char *> macro_defs;
    bool dump_info = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-vs" || arg == "-vp") {
            opts.targetProfile = SCE_SHACCCG_PROFILE_VP;
        } else if (arg == "-fs" || arg == "-fp") {
            opts.targetProfile = SCE_SHACCCG_PROFILE_FP;
        } else if (arg == "-entry" && i + 1 < argc) {
            entry_name = argv[++i];
        } else if (arg == "-o" && i + 1 < argc) {
            output_path = argv[++i];
        } else if (arg == "-I" && i + 1 < argc) {
            search_paths.push_back(argv[++i]);
        } else if (arg == "-D" && i + 1 < argc) {
            macro_defs.push_back(argv[++i]);
        } else if (arg == "-info") {
            dump_info = true;
        } else if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        } else if (arg[0] != '-') {
            input_path = arg;
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }

    if (input_path.empty()) {
        print_usage(argv[0]);
        return 1;
    }

    opts.mainSourceFile = input_path.c_str();
    opts.entryFunctionName = entry_name.c_str();
    opts.searchPathCount = static_cast<uint32_t>(search_paths.size());
    opts.searchPaths = search_paths.empty() ? nullptr : search_paths.data();
    opts.macroDefinitionCount = static_cast<uint32_t>(macro_defs.size());
    opts.macroDefinitions = macro_defs.empty() ? nullptr : macro_defs.data();

    SceShaccCgCallbackList callbacks{};
    sceShaccCgInitializeCallbackList(&callbacks, SCE_SHACCCG_SYSTEM_FILES);

    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&opts, &callbacks, 0);
    if (!out) {
        std::cerr << "Compilation failed: null output\n";
        return 1;
    }

    bool has_error = false;
    for (int32_t i = 0; i < out->diagnosticCount; ++i) {
        const auto &d = out->diagnostics[i];
        const char *lvl = (d.level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR)
                              ? "error"
                              : (d.level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING ? "warning" : "info");
        if (d.level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR) {
            has_error = true;
        }
        const char *fname = (d.location && d.location->file && d.location->file->fileName)
                                ? d.location->file->fileName
                                : "<unknown>";
        std::cerr << fname
                  << ":" << (d.location ? d.location->lineNumber : 0)
                  << ": " << lvl << " (" << d.code << "): "
                  << (d.message ? d.message : "") << "\n";
    }

    if (has_error || !out->programData || out->programSize == 0) {
        sceShaccCgDestroyCompileOutput(out);
        return 1;
    }

    if (dump_info) {
        const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
        std::cout << "GXP size=" << out->programSize
                  << " pa=" << gxp->primary_reg_count
                  << " sa=" << gxp->secondary_reg_count
                  << " temps=" << gxp->temp_reg_count1
                  << " primary_instrs=" << gxp->primary_program_instr_count
                  << " secondary_instrs=" << gxp->secondary_program_instr_count
                  << " params=" << gxp->parameter_count << "\n";
        for (SceShaccCgParameter p = sceShaccCgGetFirstParameter(out); p; p = sceShaccCgGetNextParameter(p)) {
            print_param(p, 0);
        }
    }

    if (!output_path.empty()) {
        std::ofstream ofs(output_path, std::ios::binary);
        if (!ofs) {
            std::cerr << "Failed to open output file: " << output_path << "\n";
            sceShaccCgDestroyCompileOutput(out);
            return 1;
        }
        ofs.write(reinterpret_cast<const char *>(out->programData), out->programSize);
    }

    sceShaccCgDestroyCompileOutput(out);
    return 0;
}
