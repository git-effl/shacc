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

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <unordered_map>

namespace {

struct MemFile {
    std::string name;
    std::string text;
};

std::unordered_map<std::string, std::string> g_vfs;
size_t g_alloc_count = 0;
size_t g_free_count = 0;

void *test_alloc(void *user, size_t size) {
    (void)user;
    ++g_alloc_count;
    return std::malloc(size);
}

void test_free(void *user, void *ptr) {
    (void)user;
    if (ptr) {
        ++g_free_count;
        std::free(ptr);
    }
}

SceShaccCgSourceFile *vfs_open_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)includedFrom;
    (void)compileOptions;
    auto it = g_vfs.find(fileName ? fileName : "");
    if (it == g_vfs.end()) {
        if (errorString) *errorString = "virtual file not found";
        return nullptr;
    }
    auto *sf = new SceShaccCgSourceFile();
    auto *mf = new MemFile{it->first, it->second};
    sf->fileName = mf->name.c_str();
    sf->text = mf->text.c_str();
    sf->size = static_cast<uint32_t>(mf->text.size());
    (void)mf;
    return sf;
}

void vfs_release_file(const SceShaccCgSourceFile *file, const SceShaccCgCompileOptions *compileOptions) {
    (void)compileOptions;
    delete file;
}

const SceShaccCgCompileOutput *compile_mem(
    const std::string &name,
    const std::string &src,
    SceShaccCgTargetProfile profile,
    const char *entry = "main",
    const char *const *macros = nullptr,
    uint32_t macro_count = 0) {
    g_vfs[name] = src;

    SceShaccCgCompileOptions opts{};
    sceShaccCgInitializeCompileOptions(&opts);
    opts.mainSourceFile = name.c_str();
    opts.targetProfile = profile;
    opts.entryFunctionName = entry;
    opts.macroDefinitions = macros;
    opts.macroDefinitionCount = macro_count;

    SceShaccCgCallbackList cb{};
    sceShaccCgInitializeCallbackList(&cb, SCE_SHACCCG_TRIVIAL);
    cb.openFile = vfs_open_file;
    cb.releaseFile = vfs_release_file;

    return sceShaccCgCompileProgram(&opts, &cb, 0);
}

void verify_vertex_shader() {
    const char *vs = R"(
#define HAS_TINT 1
struct VSIn {
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
};
struct VSOut {
    float4 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};
uniform float4x4 u_mvp;
uniform float4 u_tint;

VSOut main(VSIn input) {
    VSOut o;
    o.pos = mul(u_mvp, float4(input.pos, 1.0));
    o.uv = input.uv;
#if HAS_TINT
    o.col = u_tint;
#else
    o.col = float4(1.0, 1.0, 1.0, 1.0);
#endif
    return o;
}
)";
    const SceShaccCgCompileOutput *out = compile_mem("basic_vs.cg", vs, SCE_SHACCCG_PROFILE_VP);
    assert(out != nullptr);
    assert(out->programData != nullptr);
    assert(out->programSize >= sizeof(SceGxmProgram));

    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
    assert(std::memcmp(&gxp->magic, "GXP\0", 4) == 0);
    assert(gxp->is_vertex());
    assert(!gxp->is_fragment());
    assert(gxp->size == out->programSize);
    assert(gxp->primary_program_instr_count > 0);
    assert(gxp->parameter_count >= 4); // pos, uv, u_mvp, u_tint

    SceShaccCgParameter mvp = sceShaccCgGetParameterByName(out, "u_mvp");
    assert(mvp != nullptr);
    assert(sceShaccCgGetParameterClass(mvp) == SCE_SHACCCG_PARAMETER_CLASS_MATRIX);
    assert(sceShaccCgGetParameterRows(mvp) == 4);
    assert(sceShaccCgGetParameterColumns(mvp) == 4);
    assert(sceShaccCgGetRowParameter(mvp, 2) != nullptr);

    SceShaccCgParameter inp = sceShaccCgGetParameterByName(out, "input");
    assert(inp != nullptr);
    assert(sceShaccCgGetParameterClass(inp) == SCE_SHACCCG_PARAMETER_CLASS_STRUCT);
    assert(sceShaccCgGetFirstStructParameter(inp) != nullptr);

    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_vertex_shader\n";
}

void verify_fragment_shader_and_include() {
    g_vfs["common.cgh"] = R"(
float3 apply_tint(float3 c, float3 tint) {
    return c * tint;
}
)";
    const char *fs = R"(
#include "common.cgh"
sampler2D tex0 : TEXUNIT0;
uniform float4 u_color;
float4 main(float2 uv : TEXCOORD0) : COLOR {
    float4 c = tex2D(tex0, uv);
    if (c.a < 0.1) {
        discard;
    }
    return float4(apply_tint(c.rgb, u_color.rgb), c.a);
}
)";
    const SceShaccCgCompileOutput *out = compile_mem("textured_fs.cg", fs, SCE_SHACCCG_PROFILE_FP);
    assert(out != nullptr);
    assert(out->programData != nullptr);

    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
    assert(std::memcmp(&gxp->magic, "GXP\0", 4) == 0);
    assert(gxp->is_fragment());
    assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_DISCARD_USED) != 0);
    assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_FRAGCOLOR_USED) != 0);
    assert(gxp->dependent_sampler_count == 1);

    SceShaccCgParameter smp = sceShaccCgGetParameterByName(out, "tex0");
    assert(smp != nullptr);
    assert(sceShaccCgGetParameterClass(smp) == SCE_SHACCCG_PARAMETER_CLASS_SAMPLER);
    assert(sceShaccCgGetParameterBaseType(smp) == SCE_SHACCCG_BASE_TYPE_SAMPLER2D);
    assert(sceShaccCgGetSamplerQueryFormatPrecisionCount(smp) == 1);

    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_fragment_shader_and_include\n";
}

void verify_error_reporting_and_cleanup() {
    const char *bad_cg = R"(
float4 main() : POSITION {
    return undeclared_var;
}
)";
    const SceShaccCgCompileOutput *out = compile_mem("bad.cg", bad_cg, SCE_SHACCCG_PROFILE_VP);
    assert(out != nullptr);
    assert(out->programData == nullptr);
    assert(out->diagnosticCount > 0);
    assert(out->diagnostics[0].level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR);
    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_error_reporting_and_cleanup\n";
}

} // namespace

int main() {
    sceShaccCgSetDefaultAllocator(test_alloc, test_free);
    verify_vertex_shader();
    verify_fragment_shader_and_include();
    verify_error_reporting_and_cleanup();
    assert(g_alloc_count > 0);
    assert(g_alloc_count == g_free_count);
    std::cout << "All SceShaccCg tests passed (allocs=" << g_alloc_count << ", frees=" << g_free_count << ").\n";
    return 0;
}
