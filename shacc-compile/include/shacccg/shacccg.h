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

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SceGxmProgram SceGxmProgram;
typedef struct SceShaccCgCompileOptions SceShaccCgCompileOptions;
typedef struct SceShaccCgSourceFile SceShaccCgSourceFile;
typedef struct SceShaccCgSourceLocation SceShaccCgSourceLocation;
typedef struct SceShaccCgParameterImpl *SceShaccCgParameter;

typedef enum SceShaccCgTargetProfile {
    SCE_SHACCCG_PROFILE_VP = 0,
    SCE_SHACCCG_PROFILE_FP = 1
} SceShaccCgTargetProfile;

typedef enum SceShaccCgDiagnosticLevel {
    SCE_SHACCCG_DIAGNOSTIC_LEVEL_INFO = 0,
    SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING = 1,
    SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR = 2
} SceShaccCgDiagnosticLevel;

typedef enum SceShaccCgCallbackDefaults {
    SCE_SHACCCG_SYSTEM_FILES = 0,
    SCE_SHACCCG_TRIVIAL = 1
} SceShaccCgCallbackDefaults;

typedef enum SceShaccCgLocale {
    SCE_SHACCCG_ENGLISH = 0,
    SCE_SHACCCG_JAPANESE = 1
} SceShaccCgLocale;

typedef enum SceShaccCgParameterClass {
    SCE_SHACCCG_PARAMETER_CLASS_SCALAR = 0,
    SCE_SHACCCG_PARAMETER_CLASS_VECTOR = 1,
    SCE_SHACCCG_PARAMETER_CLASS_MATRIX = 2,
    SCE_SHACCCG_PARAMETER_CLASS_STRUCT = 3,
    SCE_SHACCCG_PARAMETER_CLASS_ARRAY = 4,
    SCE_SHACCCG_PARAMETER_CLASS_SAMPLER = 5,
    SCE_SHACCCG_PARAMETER_CLASS_OBJECT = 6,
    SCE_SHACCCG_PARAMETER_CLASS_UNIFORMBLOCK = 7
} SceShaccCgParameterClass;

typedef enum SceShaccCgParameterBaseType {
    SCE_SHACCCG_BASE_TYPE_UNKNOWN = 0,
    SCE_SHACCCG_BASE_TYPE_VOID = 1,
    SCE_SHACCCG_BASE_TYPE_FLOAT = 2,
    SCE_SHACCCG_BASE_TYPE_HALF = 3,
    SCE_SHACCCG_BASE_TYPE_FIXED = 4,
    SCE_SHACCCG_BASE_TYPE_INT = 5,
    SCE_SHACCCG_BASE_TYPE_UINT = 6,
    SCE_SHACCCG_BASE_TYPE_SHORT = 7,
    SCE_SHACCCG_BASE_TYPE_USHORT = 8,
    SCE_SHACCCG_BASE_TYPE_CHAR = 9,
    SCE_SHACCCG_BASE_TYPE_UCHAR = 10,
    SCE_SHACCCG_BASE_TYPE_BOOL = 11,
    SCE_SHACCCG_BASE_TYPE_SAMPLER1D = 12,
    SCE_SHACCCG_BASE_TYPE_SAMPLER2D = 13,
    SCE_SHACCCG_BASE_TYPE_SAMPLER3D = 14,
    SCE_SHACCCG_BASE_TYPE_SAMPLERCUBE = 15,
    SCE_SHACCCG_BASE_TYPE_STRUCT = 16,
    SCE_SHACCCG_BASE_TYPE_TEXTURE = 17
} SceShaccCgParameterBaseType;

typedef enum SceShaccCgParameterDirection {
    SCE_SHACCCG_PARAMETER_DIRECTION_IN = 0,
    SCE_SHACCCG_PARAMETER_DIRECTION_OUT = 1,
    SCE_SHACCCG_PARAMETER_DIRECTION_INOUT = 2
} SceShaccCgParameterDirection;

typedef enum SceShaccCgParameterVariability {
    SCE_SHACCCG_PARAMETER_VARIABILITY_UNIFORM = 0,
    SCE_SHACCCG_PARAMETER_VARIABILITY_VARYING = 1,
    SCE_SHACCCG_PARAMETER_VARIABILITY_LITERAL = 2
} SceShaccCgParameterVariability;

typedef enum SceShaccCgParameterMemoryLayout {
    SCE_SHACCCG_PARAMETER_MEMLAYOUT_GENERIC = 0,
    SCE_SHACCCG_PARAMETER_MEMLAYOUT_ROW_MAJOR = 1,
    SCE_SHACCCG_PARAMETER_MEMLAYOUT_COLUMN_MAJOR = 2
} SceShaccCgParameterMemoryLayout;

typedef enum SceShaccCgParameterSemantic {
    SCE_SHACCCG_PARAMETER_SEMANTIC_NONE = 0,
    SCE_SHACCCG_PARAMETER_SEMANTIC_ATTR = 1,
    SCE_SHACCCG_PARAMETER_SEMANTIC_BCOL = 2,
    SCE_SHACCCG_PARAMETER_SEMANTIC_BINORMAL = 3,
    SCE_SHACCCG_PARAMETER_SEMANTIC_BLENDINDICES = 4,
    SCE_SHACCCG_PARAMETER_SEMANTIC_BLENDWEIGHT = 5,
    SCE_SHACCCG_PARAMETER_SEMANTIC_COLOR = 6,
    SCE_SHACCCG_PARAMETER_SEMANTIC_DIFFUSE = 7,
    SCE_SHACCCG_PARAMETER_SEMANTIC_FOGCOORD = 8,
    SCE_SHACCCG_PARAMETER_SEMANTIC_NORMAL = 9,
    SCE_SHACCCG_PARAMETER_SEMANTIC_POINTSIZE = 10,
    SCE_SHACCCG_PARAMETER_SEMANTIC_POSITION = 11,
    SCE_SHACCCG_PARAMETER_SEMANTIC_SPECULAR = 12,
    SCE_SHACCCG_PARAMETER_SEMANTIC_TANGENT = 13,
    SCE_SHACCCG_PARAMETER_SEMANTIC_TEXCOORD = 14,
    SCE_SHACCCG_PARAMETER_SEMANTIC_INDEX = 15,
    SCE_SHACCCG_PARAMETER_SEMANTIC_INSTANCE = 16,
    SCE_SHACCCG_PARAMETER_SEMANTIC_WPOS = 17,
    SCE_SHACCCG_PARAMETER_SEMANTIC_VPOS = 18,
    SCE_SHACCCG_PARAMETER_SEMANTIC_DEPTH = 19,
    SCE_SHACCCG_PARAMETER_SEMANTIC_FOG = 20
} SceShaccCgParameterSemantic;

typedef enum SceShaccCgSamplerQueryPrecision {
    SCE_SHACCCG_SAMPLER_PRECISION_F32 = 0,
    SCE_SHACCCG_SAMPLER_PRECISION_F16 = 1,
    SCE_SHACCCG_SAMPLER_PRECISION_FIXED10 = 2,
    SCE_SHACCCG_SAMPLER_PRECISION_U8 = 3,
    SCE_SHACCCG_SAMPLER_PRECISION_S8 = 4
} SceShaccCgSamplerQueryPrecision;

struct SceShaccCgSourceFile {
    const char *fileName;
    const char *text;
    uint32_t size;
};

struct SceShaccCgSourceLocation {
    const SceShaccCgSourceFile *file;
    uint32_t lineNumber;
    uint32_t columnNumber;
};

typedef struct SceShaccCgDiagnosticMessage {
    SceShaccCgDiagnosticLevel level;
    uint32_t code;
    const SceShaccCgSourceLocation *location;
    const char *message;
} SceShaccCgDiagnosticMessage;

typedef SceShaccCgSourceFile *(*SceShaccCgCallbackOpenFile)(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString);

typedef void (*SceShaccCgCallbackReleaseFile)(
    const SceShaccCgSourceFile *file,
    const SceShaccCgCompileOptions *compileOptions);

typedef const char *(*SceShaccCgCallbackLocateFile)(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    uint32_t searchPathCount,
    const char *const *searchPaths,
    const SceShaccCgCompileOptions *compileOptions,
    const char **errorString);

typedef const char *(*SceShaccCgCallbackAbsolutePath)(
    const char *fileName,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions);

typedef void (*SceShaccCgCallbackReleaseFileName)(
    const char *fileName,
    const SceShaccCgCompileOptions *compileOptions);

typedef int32_t (*SceShaccCgCallbackFileDate)(
    const SceShaccCgSourceFile *file,
    const SceShaccCgSourceLocation *includedFrom,
    const SceShaccCgCompileOptions *compileOptions,
    int64_t *timeLastStatusChange,
    int64_t *timeLastModified);

typedef struct SceShaccCgCallbackList {
    SceShaccCgCallbackOpenFile openFile;
    SceShaccCgCallbackReleaseFile releaseFile;
    SceShaccCgCallbackLocateFile locateFile;
    SceShaccCgCallbackAbsolutePath absolutePath;
    SceShaccCgCallbackReleaseFileName releaseFileName;
    SceShaccCgCallbackFileDate fileDate;
} SceShaccCgCallbackList;

struct SceShaccCgCompileOptions {
    const char *mainSourceFile;
    SceShaccCgTargetProfile targetProfile;
    const char *entryFunctionName;
    uint32_t searchPathCount;
    const char *const *searchPaths;
    uint32_t macroDefinitionCount;
    const char *const *macroDefinitions;
    uint32_t includeFileCount;
    const char *const *includeFiles;
    uint32_t suppressedWarningsCount;
    const uint32_t *suppressedWarnings;
    SceShaccCgLocale locale;
    int32_t useFx;
    int32_t noStdlib;
    int32_t optimizationLevel;
    int32_t useFastmath;
    int32_t useFastprecision;
    int32_t useFastint;
    int32_t field_48;
    int32_t warningsAsErrors;
    int32_t performanceWarnings;
    int32_t warningLevel;
    int32_t pedantic;
    int32_t pedanticError;
    int32_t field_60;
    int32_t field_64;
};

typedef struct SceShaccCgCompileOutput {
    const uint8_t *programData;
    uint32_t programSize;
    int32_t diagnosticCount;
    const SceShaccCgDiagnosticMessage *diagnostics;
} SceShaccCgCompileOutput;

typedef void *(*SceShaccCgAllocFunc)(unsigned int size);
typedef void (*SceShaccCgFreeFunc)(void *ptr);

#if defined(__cplusplus) && (UINTPTR_MAX == 0xffffffffu)
static_assert(sizeof(SceShaccCgParameter) == 4, "ABI mismatch: SceShaccCgParameter");
static_assert(sizeof(SceShaccCgSourceFile) == 0xC, "ABI mismatch: SceShaccCgSourceFile");
static_assert(sizeof(SceShaccCgSourceLocation) == 0xC, "ABI mismatch: SceShaccCgSourceLocation");
static_assert(sizeof(SceShaccCgCallbackList) == 0x18, "ABI mismatch: SceShaccCgCallbackList");
static_assert(sizeof(SceShaccCgCompileOptions) == 0x68, "ABI mismatch: SceShaccCgCompileOptions");
static_assert(sizeof(SceShaccCgDiagnosticMessage) == 0x10, "ABI mismatch: SceShaccCgDiagnosticMessage");
static_assert(sizeof(SceShaccCgCompileOutput) == 0x10, "ABI mismatch: SceShaccCgCompileOutput");
#endif

/* Allocator & Initialization */
int32_t sceShaccCgSetDefaultAllocator(SceShaccCgAllocFunc allocFunc, SceShaccCgFreeFunc freeFunc);
int32_t sceShaccCgInitializeCompileOptions(SceShaccCgCompileOptions *options);
void sceShaccCgInitializeCallbackList(SceShaccCgCallbackList *callbacks, SceShaccCgCallbackDefaults defaults);
int32_t sceShaccCgInitializeCompiler(void);
void sceShaccCgReleaseCompiler(void);
int32_t sceShaccCgSetDefaultOptions(SceShaccCgCompileOptions *options);
const char *sceShaccCgGetVersionString(void);

/* Compilation & Lifetime */
const SceShaccCgCompileOutput *sceShaccCgCompileProgram(
    const SceShaccCgCompileOptions *options,
    const SceShaccCgCallbackList *callbacks,
    int32_t unk);
void sceShaccCgDestroyCompileOutput(const SceShaccCgCompileOutput *output);

/* Reflection & Parameter Inspection */
SceShaccCgParameter sceShaccCgGetFirstParameter(const SceShaccCgCompileOutput *output);
SceShaccCgParameter sceShaccCgGetNextParameter(SceShaccCgParameter param);
SceShaccCgParameter sceShaccCgGetParameterByName(const SceShaccCgCompileOutput *output, const char *name);
SceShaccCgParameter sceShaccCgGetFirstStructParameter(SceShaccCgParameter param);
SceShaccCgParameter sceShaccCgGetFirstUniformBlockParameter(SceShaccCgParameter param);
SceShaccCgParameter sceShaccCgGetArrayParameter(SceShaccCgParameter param, uint32_t index);
SceShaccCgParameter sceShaccCgGetRowParameter(SceShaccCgParameter param, uint32_t index);

const char *sceShaccCgGetParameterName(SceShaccCgParameter param);
SceShaccCgParameterClass sceShaccCgGetParameterClass(SceShaccCgParameter param);
SceShaccCgParameterBaseType sceShaccCgGetParameterBaseType(SceShaccCgParameter param);
SceShaccCgParameterDirection sceShaccCgGetParameterDirection(SceShaccCgParameter param);
SceShaccCgParameterVariability sceShaccCgGetParameterVariability(SceShaccCgParameter param);
SceShaccCgParameterMemoryLayout sceShaccCgGetParameterMemoryLayout(SceShaccCgParameter param);
SceShaccCgParameterSemantic sceShaccCgGetParameterSemantic(SceShaccCgParameter param, uint32_t *semanticIndex);

uint32_t sceShaccCgGetParameterVectorWidth(SceShaccCgParameter param);
uint32_t sceShaccCgGetParameterRows(SceShaccCgParameter param);
uint32_t sceShaccCgGetParameterColumns(SceShaccCgParameter param);
uint32_t sceShaccCgGetArraySize(SceShaccCgParameter param);
uint32_t sceShaccCgGetParameterResourceIndex(SceShaccCgParameter param);
uint32_t sceShaccCgGetParameterBufferIndex(SceShaccCgParameter param);
const char *sceShaccCgGetParameterUserType(SceShaccCgParameter param);
int32_t sceShaccCgIsParameterReferenced(SceShaccCgParameter param);
int32_t sceShaccCgIsParameterRegFormat(SceShaccCgParameter param);

uint32_t sceShaccCgGetSamplerQueryFormatPrecisionCount(SceShaccCgParameter param);
SceShaccCgSamplerQueryPrecision sceShaccCgGetSamplerQueryFormatPrecision(SceShaccCgParameter param, uint32_t index);
uint32_t sceShaccCgGetSamplerQueryFormatWidth(SceShaccCgParameter param, uint32_t index);

#ifdef __cplusplus
}
#endif
