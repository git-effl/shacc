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
#include <gxm/functions.h>
#include <gxm/types.h>
#include <shader/usse_disasm.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

struct MemFile {
    std::string name;
    std::string text;
};

std::unordered_map<std::string, std::string> g_vfs;
size_t g_alloc_count = 0;
size_t g_free_count = 0;

void *test_alloc(unsigned int size) {
    ++g_alloc_count;
    return std::malloc(static_cast<size_t>(size));
}

void test_free(void *ptr) {
    if (ptr) {
        ++g_free_count;
        std::free(ptr);
    }
}

struct MemVfsEntry {
    SceShaccCgSourceFile sf;
    MemFile mf;
};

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
    auto *entry = new MemVfsEntry{{nullptr, nullptr, 0}, MemFile{it->first, it->second}};
    entry->sf.fileName = entry->mf.name.c_str();
    entry->sf.text = entry->mf.text.c_str();
    entry->sf.size = static_cast<uint32_t>(entry->mf.text.size());
    return &entry->sf;
}

void vfs_release_file(const SceShaccCgSourceFile *file, const SceShaccCgCompileOptions *compileOptions) {
    (void)compileOptions;
    if (!file) return;
    delete reinterpret_cast<const MemVfsEntry *>(file);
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

void assert_valid_gxp_and_usse(const SceShaccCgCompileOutput *out, SceShaccCgTargetProfile profile, const char *label) {
    assert(out != nullptr);
    if (!out->programData) {
        std::cerr << label << " compile failed with " << out->diagnosticCount << " diagnostics:\n";
        for (int32_t i = 0; i < out->diagnosticCount; ++i) {
            std::cerr << "  line " << (out->diagnostics[i].location ? out->diagnostics[i].location->lineNumber : 0)
                      << ": " << (out->diagnostics[i].message ? out->diagnostics[i].message : "") << "\n";
        }
    }
    assert(out->programData != nullptr);
    const auto *data = reinterpret_cast<const uint8_t *>(out->programData);
    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(data);
    assert(std::memcmp(&gxp->magic, "GXP\0", 4) == 0);
    assert(gxp->size == out->programSize);
    assert(gxp->temp_reg_count1 <= 128);
    assert(gxp->secondary_reg_count <= 128);
    assert(gxp->primary_program_instr_count > 0);

    shader::usse::GxpValidationResult val = shader::usse::validate_and_disasm_gxp(data, out->programSize);
    if (!val.valid) {
        std::cerr << label << " GXP validation failed:\n";
        for (const auto &e : val.errors) {
            std::cerr << "  " << e << "\n";
        }
        assert(false && "validate_and_disasm_gxp failed");
    }
    assert(!val.disassembly.empty());

    const std::string &last_line = val.disassembly.back();
    if (profile == SCE_SHACCCG_PROFILE_VP) {
        assert(gxp->is_vertex());
        assert(last_line.find("emit.mte.end") != std::string::npos);
    } else {
        assert(gxp->is_fragment());
        assert(last_line.find(".end") != std::string::npos);
        for (const auto &line : val.disassembly) {
            assert(line.find("emit.mte") == std::string::npos);
        }
    }

    // Verify DATA buffer (container 19) is always present and within secondary_reg_count
    assert(gxp->data_buffer_count == 2u);
    const SceGxmProgramParameterContainer *data_c = gxp::get_container_by_index(*gxp, SCE_GXM_DATA_BUFFER);
    assert(data_c != nullptr);
    assert(data_c->size_in_f32 == 2u);
    assert(static_cast<uint32_t>(data_c->base_sa_offset) + data_c->size_in_f32 <= gxp->secondary_reg_count);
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
    assert_valid_gxp_and_usse(out, SCE_SHACCCG_PROFILE_VP, "verify_vertex_shader");

    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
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
    assert_valid_gxp_and_usse(out, SCE_SHACCCG_PROFILE_FP, "verify_fragment_shader_and_include");

    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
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
    assert(out->diagnostics[0].location != nullptr);
    assert(out->diagnostics[0].location->file != nullptr);
    assert(std::strcmp(out->diagnostics[0].location->file->fileName, "bad.cg") == 0);
    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_error_reporting_and_cleanup\n";
}

SceShaccCgSourceFile *vitashark_open_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)includedFrom;
    (void)compileOptions;
    (void)errorString;
    static const char *kSharkShader =
        "void main(float3 aPos : POSITION, float4 out vPos : POSITION) {\n"
        "    vPos = float4(aPos, 1.0f);\n"
        "}\n";
    static SceShaccCgSourceFile static_sf;
    static_sf.fileName = fileName ? fileName : "<vitashark>";
    static_sf.text = kSharkShader;
    static_sf.size = static_cast<uint32_t>(std::strlen(kSharkShader));
    return &static_sf;
}

void verify_vitashark_abi_compat() {
    assert(static_cast<int>(SCE_SHACCCG_PROFILE_VP) == 0);
    assert(static_cast<int>(SCE_SHACCCG_PROFILE_FP) == 1);
    assert(static_cast<int>(SCE_SHACCCG_SYSTEM_FILES) == 0);
    assert(static_cast<int>(SCE_SHACCCG_TRIVIAL) == 1);
    const char *ver = sceShaccCgGetVersionString();
    assert(ver != nullptr && ver[0] != '\0');

    SceShaccCgCompileOptions opts{};
    assert(sceShaccCgInitializeCompileOptions(&opts) == 0);
    opts.mainSourceFile = "vitashark_inline.cg";
    opts.targetProfile = SCE_SHACCCG_PROFILE_VP;
    opts.entryFunctionName = "main";
    opts.useFastmath = 1;
    opts.useFastprecision = 1;

    SceShaccCgCallbackList cb{};
    sceShaccCgInitializeCallbackList(&cb, SCE_SHACCCG_TRIVIAL);
    cb.openFile = vitashark_open_file;

    assert(sceShaccCgInitializeCompiler() == 0);
    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&opts, &cb, 0);
    assert_valid_gxp_and_usse(out, SCE_SHACCCG_PROFILE_VP, "vitashark_inline");
    sceShaccCgDestroyCompileOutput(out);
    sceShaccCgReleaseCompiler();
    std::cout << "[PASS] verify_vitashark_abi_compat (ver=" << ver << ")\n";
}

void verify_mesa_math_and_control_flow() {
    const char *vs = R"(
struct VSIn {
    float3 pos  : POSITION;
    float3 nrm  : NORMAL;
    float4 tan  : TANGENT;
    float2 uv   : TEXCOORD0;
};
struct VSOut {
    float4 clip : POSITION;
    float3 tdir : TEXCOORD0;
};
uniform float4x4 uModel;
uniform float4x4 uViewProj;
uniform float3   uLight;

VSOut main(VSIn v) {
    VSOut o;
    float4x4 mvp = mul(uViewProj, uModel);
    o.clip = mul(mvp, float4(v.pos, 1.0f));
    float3x3 m3 = (float3x3)uModel;
    float3 N = normalize(mul(m3, v.nrm));
    float3 T = normalize(mul(m3, v.tan.xyz));
    float3 B = cross(N, T) * v.tan.w;
    float3x3 tbn = float3x3(T, B, N);
    o.tdir = mul(tbn, normalize(uLight));
    return o;
}
)";
    const SceShaccCgCompileOutput *vs_out = compile_mem("mesa_math_vs.cg", vs, SCE_SHACCCG_PROFILE_VP);
    assert_valid_gxp_and_usse(vs_out, SCE_SHACCCG_PROFILE_VP, "mesa_math_vs");
    sceShaccCgDestroyCompileOutput(vs_out);

    const char *fs = R"(
sampler2D uTex : TEXUNIT0;
sampler2D uShadow : TEXUNIT1;
uniform float4 uParams;
static const float kWeights[4] = { 0.4f, 0.3f, 0.2f, 0.1f };

void evalWave(float t, out float s, out float c) {
    sincos(t, s, c);
}

half4 main(float2 uv : TEXCOORD0, float4 shadowUv : TEXCOORD1, float3 N : TEXCOORD2, float3 V : TEXCOORD3) : COLOR {
    float s, c;
    evalWave(uParams.x, s, c);
    float4 base = tex2D(uTex, uv + float2(s, c) * 0.05f);
    clip(base.a - 0.1f);
    float sh = tex2Dproj(uShadow, shadowUv).r;
    float3 refr = refract(normalize(-V), normalize(N), 0.75f);
    float4 blinn = lit(dot(N, V), dot(N, refr), 16.0f);
    float edge = fwidth(blinn.y);
    float ang = atan2(refr.y, refr.x);
    float sum = 0.0f;
    for (int i = 0; i < 4; ++i) {
        sum += kWeights[i] * (float)(i + 1);
    }
    int dynIdx = (int)clamp(uParams.y, 0.0f, 3.0f);
    float w = kWeights[dynIdx];
    float3 rgb = base.rgb * (sh * blinn.y + blinn.z * 0.25f) + float3(edge, abs(ang) * 0.1f, w * sum * 0.1f);
    return (half4)float4(saturate(rgb), base.a);
}
)";
    const SceShaccCgCompileOutput *fs_out = compile_mem("mesa_math_fs.cg", fs, SCE_SHACCCG_PROFILE_FP);
    assert_valid_gxp_and_usse(fs_out, SCE_SHACCCG_PROFILE_FP, "mesa_math_fs");
    const auto *fs_gxp = reinterpret_cast<const SceGxmProgram *>(fs_out->programData);
    assert((fs_gxp->program_flags & SCE_GXM_PROGRAM_FLAG_DISCARD_USED) != 0);
    sceShaccCgDestroyCompileOutput(fs_out);
    std::cout << "[PASS] verify_mesa_math_and_control_flow\n";
}

bool read_disk_file(const char *const *prefixes, size_t prefix_count, const std::string &rel, std::string &out_text) {
    for (size_t i = 0; i < prefix_count; ++i) {
        std::string full = std::string(prefixes[i]) + rel;
        FILE *fp = std::fopen(full.c_str(), "rb");
        if (!fp) continue;
        std::fseek(fp, 0, SEEK_END);
        long sz = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);
        if (sz > 0) {
            out_text.resize(static_cast<size_t>(sz));
            size_t n = std::fread(&out_text[0], 1, static_cast<size_t>(sz), fp);
            out_text.resize(n);
            std::fclose(fp);
            return true;
        }
        std::fclose(fp);
    }
    return false;
}

void verify_reference_vita3k_gxps() {
    const char *prefixes[] = {
        "tools/native-tool/src/shaders/",
        "../tools/native-tool/src/shaders/",
        "../../tools/native-tool/src/shaders/",
    };
    const char *files[] = {
        "clear_f.gxp",
        "clear_v.gxp",
        "color_f.gxp",
        "color_v.gxp",
        "texture_f.gxp",
        "texture_tint_f.gxp",
        "texture_v.gxp",
    };
    for (const char *f : files) {
        std::string bin;
        bool ok = read_disk_file(prefixes, 3, f, bin);
        assert(ok && "failed to open reference .gxp");
        auto val = shader::usse::validate_and_disasm_gxp(reinterpret_cast<const uint8_t *>(bin.data()), bin.size());
        assert(val.valid && "reference .gxp failed validation");
        assert(val.errors.empty());
    }
    std::cout << "[PASS] verify_reference_vita3k_gxps (7/7 native-tool GXPs)\n";
}

void verify_real_world_shader_suite() {
    const char *prefixes[] = {"", "shacc-compile/tests/real_world/", "tests/real_world/", "../tests/real_world/"};
    struct Case {
        const char *file;
        SceShaccCgTargetProfile profile;
    };
    const Case cases[] = {
        {"vitagl_2d_ui.cg", SCE_SHACCCG_PROFILE_VP},
        {"vitagl_ffp_sprite_v.cg", SCE_SHACCCG_PROFILE_VP},
        {"vitagl_ffp_sprite_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"sprite_batch_2d_v.cg", SCE_SHACCCG_PROFILE_VP},
        {"sdf_font_2d_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"gaussian_blur_2d_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"crt_scanline_2d_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"mvp_transform_v.cg", SCE_SHACCCG_PROFILE_VP},
        {"normal_map_tangent_v.cg", SCE_SHACCCG_PROFILE_VP},
        {"particle_billboard_v.cg", SCE_SHACCCG_PROFILE_VP},
        {"phong_lighting_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"multitex_lightmap_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"alpha_cutout_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"pbr_metallic_roughness_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"shadow_pcf_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"water_refraction_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"post_bloom_fx_f.cg", SCE_SHACCCG_PROFILE_FP},
        {"cel_toon_outline_f.cg", SCE_SHACCCG_PROFILE_FP},
    };

    const size_t total_cases = sizeof(cases) / sizeof(cases[0]);
    for (const auto &c : cases) {
        std::string src;
        bool loaded = read_disk_file(prefixes, 4, c.file, src);
        assert(loaded && "failed to open real-world shader file");
        const SceShaccCgCompileOutput *out = compile_mem(c.file, src, c.profile);
        if (!out || !out->programData) {
            if (out) {
                for (int32_t i = 0; i < out->diagnosticCount; ++i) {
                    const char *fn = (out->diagnostics[i].location && out->diagnostics[i].location->file &&
                                      out->diagnostics[i].location->file->fileName)
                                         ? out->diagnostics[i].location->file->fileName
                                         : c.file;
                    std::cerr << fn << ":" << (out->diagnostics[i].location ? out->diagnostics[i].location->lineNumber : 0)
                              << ": " << out->diagnostics[i].message << "\n";
                }
                sceShaccCgDestroyCompileOutput(out);
            }
            assert(false && "real-world shader failed to compile");
        }
        assert_valid_gxp_and_usse(out, c.profile, c.file);
        const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
        if (std::strcmp(c.file, "vitagl_ffp_sprite_v.cg") == 0) {
            const auto vo = gxp::get_vertex_outputs(*gxp);
            assert((vo & SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION) != 0);
            assert((vo & SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0) != 0);
            assert((vo & SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD0) != 0);
            assert((vo & SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE) != 0);
            assert((vo & SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP0) != 0);
            assert((gxp->vertex_varyings()->texcoord_pack_format & 1u) != 0);
        } else if (std::strcmp(c.file, "vitagl_ffp_sprite_f.cg") == 0) {
            const auto fi = gxp::get_fragment_inputs(*gxp);
            assert((fi & SCE_GXM_FRAGMENT_PROGRAM_INPUT_TEXCOORD0) != 0);
            assert((fi & SCE_GXM_FRAGMENT_PROGRAM_INPUT_COLOR0) != 0);
            assert((fi & SCE_GXM_FRAGMENT_PROGRAM_INPUT_SPRITECOORD) != 0);
            assert((gxp->vertex_varyings()->texcoord_pack_format & 1u) != 0);
            assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_SPRITECOORD_USED) != 0);
            assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_DISCARD_USED) != 0);
            assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_FRAGCOLOR_USED) != 0);
            const auto tex_used = gxp::get_textures_used(*gxp);
            assert(tex_used[0] && tex_used[1]);
            SceShaccCgParameter tex_arr = sceShaccCgGetParameterByName(out, "textures");
            assert(tex_arr != nullptr);
            assert(sceShaccCgGetParameterClass(tex_arr) == SCE_SHACCCG_PARAMETER_CLASS_ARRAY);
            assert(sceShaccCgGetArraySize(tex_arr) == 2);
            SceShaccCgParameter t1 = sceShaccCgGetArrayParameter(tex_arr, 1);
            assert(t1 != nullptr);
            assert(sceShaccCgGetParameterClass(t1) == SCE_SHACCCG_PARAMETER_CLASS_SAMPLER);
            assert(sceShaccCgGetParameterResourceIndex(t1) == 1);
        }
        std::cout << "  [OK] " << c.file << " (" << out->programSize << " bytes, "
                  << gxp->primary_program_instr_count << " USSE instrs, "
                  << gxp->temp_reg_count1 << " temps, "
                  << gxp->secondary_reg_count << " SA)\n";
        sceShaccCgDestroyCompileOutput(out);
    }
    std::cout << "[PASS] verify_real_world_shader_suite (" << total_cases << "/" << total_cases << " shaders)\n";
}

size_t g_locate_allocs = 0;
size_t g_locate_frees = 0;

const char *test_locate_file(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    uint32_t searchPathCount,
    const char *const *searchPaths,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString) {
    (void)includedFrom;
    (void)compileOptions;
    (void)errorString;
    if (!fileName) return nullptr;
    if (g_vfs.find(fileName) != g_vfs.end()) {
        return fileName;
    }
    for (uint32_t i = 0; i < searchPathCount; ++i) {
        if (!searchPaths || !searchPaths[i]) continue;
        std::string cand = std::string(searchPaths[i]) + "/" + fileName;
        if (g_vfs.find(cand) != g_vfs.end()) {
            char *heap_path = static_cast<char *>(std::malloc(cand.size() + 1));
            std::memcpy(heap_path, cand.c_str(), cand.size() + 1);
            ++g_locate_allocs;
            return heap_path;
        }
    }
    return fileName;
}

void test_release_file_name(const char *fileName, const SceShaccCgCompileOptions *compileOptions) {
    (void)compileOptions;
    if (!fileName) return;
    ++g_locate_frees;
    std::free(const_cast<char *>(fileName));
}

void verify_cbuffers_matrix_mul_and_instancing() {
    const char *vs = R"(
cbuffer PerFrame : register(b0) {
    float4x4 uViewProj;
    float4   uTint;
};
cbuffer PerObject : register(b2) {
    float4x4 uModel;
    float    uScale;
};
uniform float4 uDefaultBias;

struct VSIn {
    float3 pos : POSITION;
    uint   vid : INDEX;
    uint   iid : INSTANCE;
};
struct Inner {
    float4 clip;
    float4 tint;
};
struct VSOut {
    float4 pos : POSITION;
    float4 col : COLOR0;
};

Inner compute_xform(float3 p, float4x4 m, float s) {
    Inner res;
    float4x4 scaled = m * s;
    float4x4 combined = uViewProj * scaled;
    res.clip = combined * float4(p, 1.0f) + uDefaultBias;
    res.tint = uTint;
    return res;
}

VSOut main(VSIn inp) {
    VSOut o;
    Inner x = compute_xform(inp.pos, uModel, uScale);
    o.pos = x.clip;
    o.col = x.tint;
    o.col.xy = o.col.xy + float2((float)inp.vid, (float)inp.iid) * 0.01f;
    return o;
}
)";
    const SceShaccCgCompileOutput *out = compile_mem("cbuf_inst_vs.cg", vs, SCE_SHACCCG_PROFILE_VP);
    assert_valid_gxp_and_usse(out, SCE_SHACCCG_PROFILE_VP, "verify_cbuffers_matrix_mul_and_instancing");

    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
    assert((gxp->buffer_flags & (0x1u << 0)) != 0);   // BUFFER0
    assert((gxp->buffer_flags & (0x1u << 4)) != 0);   // BUFFER2
    assert((gxp->buffer_flags & (0x1u << 28)) != 0);  // DEFAULT (14)
    assert(gxp->default_uniform_buffer_count == 4u);

    const auto *c0 = gxp::get_container_by_index(*gxp, 0);
    const auto *c2 = gxp::get_container_by_index(*gxp, 2);
    const auto *c14 = gxp::get_container_by_index(*gxp, SCE_GXM_DEFAULT_UNIFORM_BUFFER);
    assert(c0 && c0->size_in_f32 == 20u);
    assert(c2 && c2->size_in_f32 == 17u);
    assert(c14 && c14->size_in_f32 == 4u);
    // Disjoint SA ranges
    assert(c0->base_sa_offset + c0->size_in_f32 <= c2->base_sa_offset);
    assert(c2->base_sa_offset + c2->size_in_f32 <= c14->base_sa_offset);

    // INDEX + INSTANCE flags & offsets
    assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_INDEX_USED) != 0);
    assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_INSTANCE_USED) != 0);
    assert((gxp->program_flags & SCE_GXM_PROGRAM_FLAG_PER_INSTANCE_MODE) != 0);
    const auto *vv = gxp->vertex_varyings();
    assert(vv->semantic_index_offset != 0);
    assert(vv->semantic_instance_offset > vv->semantic_index_offset);

    SceShaccCgParameter pf = sceShaccCgGetParameterByName(out, "PerFrame");
    assert(pf != nullptr);
    assert(sceShaccCgGetParameterClass(pf) == SCE_SHACCCG_PARAMETER_CLASS_UNIFORMBLOCK);
    assert(sceShaccCgGetParameterBufferIndex(pf) == 0u);
    assert(sceShaccCgGetFirstUniformBlockParameter(pf) != nullptr);

    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_cbuffers_matrix_mul_and_instancing\n";
}

void verify_dynamic_indexing_vcomp_and_qualifiers() {
    const char *fs = R"(
precision mediump float;
sampler2D uTex : TEXUNIT0;
uniform highp float4 uDyn;

inline float4 helper_calc(lowp float4 a, float smooth) {
    float4 v = a;
    int idx = (int)clamp(uDyn.x, 0.0f, 3.0f);
    v[idx] = v[idx] + smooth;

    float4x4 m = float4x4(
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 2.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 3.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 4.0f
    );
    int r = (int)clamp(uDyn.y, 0.0f, 3.0f);
    int c = (int)clamp(uDyn.z, 0.0f, 3.0f);
    m[r][c] = m[r][c] + 0.5f;

    float4 arr[2] = { float4(1,1,1,1), float4(2,2,2,2) };
    int ai = (int)clamp(uDyn.w, 0.0f, 1.0f);
    arr[ai].xy = float2(0.25f, 0.75f);

    float4 s = sqrt(max(v, float4(0.01f, 0.01f, 0.01f, 0.01f)));
    float4 q = s / float4(2.0f, 3.0f, 4.0f, 5.0f);
    return q + m[r] * 0.1f + arr[ai] * 0.1f;
}

flat float4 main(noperspective float2 uv : TEXCOORD0, centroid float4 col : COLOR0) : COLOR {
    float4 t = tex2Dgrad(uTex, uv, float2(0.01f, 0.0f), float2(0.0f, 0.01f));
    return helper_calc(t * col, 0.25f);
}
)";
    const SceShaccCgCompileOutput *out = compile_mem("dyn_vcomp_qual_fs.cg", fs, SCE_SHACCCG_PROFILE_FP);
    assert_valid_gxp_and_usse(out, SCE_SHACCCG_PROFILE_FP, "verify_dynamic_indexing_vcomp_and_qualifiers");

    const auto *gxp = reinterpret_cast<const SceGxmProgram *>(out->programData);
    auto val = shader::usse::validate_and_disasm_gxp(out->programData, out->programSize);
    assert(val.valid);
    size_t vcomp_count = 0;
    for (const auto &line : val.disassembly) {
        if (line.find("vrcp") != std::string::npos || line.find("vrsq") != std::string::npos) {
            ++vcomp_count;
            assert(line.find(".xyzw") == std::string::npos);
            assert(line.find(".x,") != std::string::npos);
        }
    }
    assert(vcomp_count > 0);
    assert(gxp->dependent_sampler_count == 1u);

    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_dynamic_indexing_vcomp_and_qualifiers (vcomp_x=" << vcomp_count << ")\n";
}

void verify_include_files_macros_and_locate_release() {
    g_vfs["inc/prelude.cgh"] = "uniform float4 uPreScale;\n";
    g_vfs["inc/helpers.cgh"] = "float4 scale_col(float4 c) { return c * uPreScale * GAIN_VAL; }\n";
    g_vfs["main_inc.cg"] = R"(
#include "helpers.cgh"
float4 main(float4 col : COLOR0) : COLOR {
    return scale_col(col);
}
)";

    const char *search_paths[] = {"inc"};
    const char *include_files[] = {"prelude.cgh"};
    const char *macros[] = {"GAIN_VAL=0.5f"};

    SceShaccCgCompileOptions opts{};
    sceShaccCgInitializeCompileOptions(&opts);
    opts.mainSourceFile = "main_inc.cg";
    opts.targetProfile = SCE_SHACCCG_PROFILE_FP;
    opts.entryFunctionName = "main";
    opts.searchPaths = search_paths;
    opts.searchPathCount = 1;
    opts.includeFiles = include_files;
    opts.includeFileCount = 1;
    opts.macroDefinitions = macros;
    opts.macroDefinitionCount = 1;

    SceShaccCgCallbackList cb{};
    sceShaccCgInitializeCallbackList(&cb, SCE_SHACCCG_TRIVIAL);
    cb.openFile = vfs_open_file;
    cb.releaseFile = vfs_release_file;
    cb.locateFile = test_locate_file;
    cb.releaseFileName = test_release_file_name;

    g_locate_allocs = 0;
    g_locate_frees = 0;
    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&opts, &cb, 0);
    assert_valid_gxp_and_usse(out, SCE_SHACCCG_PROFILE_FP, "verify_include_files_macros_and_locate_release");
    assert(g_locate_allocs == 2u);
    assert(g_locate_frees == g_locate_allocs);

    SceShaccCgParameter ps = sceShaccCgGetParameterByName(out, "uPreScale");
    assert(ps != nullptr);
    sceShaccCgDestroyCompileOutput(out);
    std::cout << "[PASS] verify_include_files_macros_and_locate_release\n";
}

} // namespace

int main() {
    sceShaccCgSetDefaultAllocator(test_alloc, test_free);
    verify_reference_vita3k_gxps();
    verify_vertex_shader();
    verify_fragment_shader_and_include();
    verify_error_reporting_and_cleanup();
    verify_vitashark_abi_compat();
    verify_mesa_math_and_control_flow();
    verify_real_world_shader_suite();
    verify_cbuffers_matrix_mul_and_instancing();
    verify_dynamic_indexing_vcomp_and_qualifiers();
    verify_include_files_macros_and_locate_release();
    assert(g_alloc_count > 0);
    assert(g_alloc_count == g_free_count);
    std::cout << "All SceShaccCg tests passed (allocs=" << g_alloc_count << ", frees=" << g_free_count << ").\n";
    return 0;
}
