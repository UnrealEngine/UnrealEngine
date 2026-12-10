// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiles the zstd library as one translation unit, following upstream's build/single_file_libs/zstd-in.c. Of the library's source
// files, it leaves out:
// - common/zstd_common.c, whose functions are defined below: it undefines ZSTD_isError, which would drop the UE_ prefix
// - common/xxhash.c, which XXH_INLINE_ALL replaces
// - compress/zstdmt_compress.c, which is for ZSTD_MULTITHREAD
// - dictBuilder/fastcover.c, which ZstdLibFastCover.c compiles
// The dictionary trainer is for tools only.
//
// To update zstd:
// - Compare the sources listed here and the options in ZstdLibBegin.h with upstream's zstd-in.c, and the functions below with zstd_common.c.
// - Run GenerateZstdUEPrefix.py, next to the zstd sources. Its options repeat those in ZstdUE.h and ZstdLibBegin.h.
// - Rename the zstd157 module and change its Version.
// - Compare the training parameters in ZstdCompression.cpp with those of ZDICT_trainFromBuffer(), and check whether zstd's trainer still
//   reads out of bounds on the short samples that TrainDictionary() skips.
// - Check that a SpeedLevel context still fits MaxKeptContextSize in ZstdCompression.cpp.
// - Check that zstd still reads the CPU's features only through ZSTD_cpuid().
// - Change 10507 in the version check below.

#include "ZstdLibBegin.h"

// zstd checks the CPU's features with CPUID each time it creates a context. They don't change, so Core reads them once, with
// UE_ZstdReadCpuFeatures(). Before that, zstd sees a CPU without BMI2.
#include "common/cpu.h"

static ZSTD_cpuid_t GZstdCpuFeatures;

void UE_ZstdReadCpuFeatures(void)
{
// Arm64EC defines the x64 macros that make ZSTD_cpuid() call __cpuid, but it is ARM64 and has no BMI2.
#if !defined(_M_ARM64EC)
	GZstdCpuFeatures = ZSTD_cpuid();
#endif
}

static ZSTD_cpuid_t UE_ZstdCpuFeatures(void)
{
	return GZstdCpuFeatures;
}
#define ZSTD_cpuid UE_ZstdCpuFeatures

#include "common/debug.c"
#include "common/entropy_common.c"
#include "common/error_private.c"
#include "common/fse_decompress.c"
#include "common/threading.c"
#include "common/pool.c"

#include "common/error_private.h"
#include "common/zstd_internal.h"

#if ZSTD_VERSION_NUMBER != 10507
#error "zstd changed version: follow the update steps at the top of this file"
#endif
#if UE_ZSTD_PREFIX_VERSION != ZSTD_VERSION_NUMBER
#error "ZstdUEPrefix.h is from another zstd version: run GenerateZstdUEPrefix.py"
#endif

unsigned ZSTD_versionNumber(void) { return ZSTD_VERSION_NUMBER; }
const char* ZSTD_versionString(void) { return ZSTD_VERSION_STRING; }
unsigned UE_ZSTD_isError(size_t code) { return ERR_isError(code); }
const char* ZSTD_getErrorName(size_t code) { return ERR_getErrorName(code); }
ZSTD_ErrorCode ZSTD_getErrorCode(size_t code) { return ERR_getErrorCode(code); }
const char* ZSTD_getErrorString(ZSTD_ErrorCode code) { return ERR_getErrorString(code); }

#include "compress/fse_compress.c"
#include "compress/hist.c"
#include "compress/huf_compress.c"
#include "compress/zstd_compress_literals.c"
#include "compress/zstd_compress_sequences.c"
#include "compress/zstd_compress_superblock.c"
#include "compress/zstd_preSplit.c"
#include "compress/zstd_compress.c"
#include "compress/zstd_double_fast.c"
#include "compress/zstd_fast.c"
#include "compress/zstd_lazy.c"
#include "compress/zstd_ldm.c"
#include "compress/zstd_opt.c"

#include "decompress/huf_decompress.c"
#include "decompress/zstd_ddict.c"
#include "decompress/zstd_decompress.c"
#include "decompress/zstd_decompress_block.c"

#if WITH_ZSTD_DICTIONARY_TRAINING
#include "dictBuilder/cover.c"
#include "dictBuilder/divsufsort.c"
#include "dictBuilder/zdict.c"
#endif

#include "ZstdLibEnd.h"
