// Copyright Epic Games, Inc. All Rights Reserved.

/*================================================================================
	WasmPlatform.h: Setup for the Wasm platform
==================================================================================*/

#pragma once

//#include "Misc/Build.h"
#include "Clang/ClangPlatform.h"
#include "WasmAssertionMacros.h"

/**
 * Wasm specific types
 **/
struct FWasmTypes : public FGenericPlatformTypes
{
	typedef unsigned long					SIZE_T;
	typedef long							SSIZE_T;
	// Emscripten uses the musl libc implementation, where NULL is defined as '0L', which is of type long.
	typedef long							TYPE_OF_NULL;
	typedef char16_t						WIDECHAR;
	typedef WIDECHAR						TCHAR;
};
using FPlatformTypes = FWasmTypes;

// Platform defines, overrides from the default
#define PLATFORM_DESKTOP									0
#define PLATFORM_LITTLE_ENDIAN								1
#define PLATFORM_SUPPORTS_PRAGMA_PACK						1
#define PLATFORM_HAS_BSD_TIME								1
#define PLATFORM_MAX_FILEPATH_LENGTH_DEPRECATED				PATH_MAX
#define PLATFORM_TCHAR_IS_CHAR16							1
#define PLATFORM_WCHAR_IS_4_BYTES							1
#define PLATFORM_USE_GENERIC_STRING_IMPLEMENTATION			1
#define PLATFORM_COMPILER_HAS_IF_CONSTEXPR					0
#define PLATFORM_HAS_BSD_SOCKETS							1
#define PLATFORM_HAS_BSD_SOCKET_FEATURE_MSG_DONTWAIT		1
#define PLATFORM_HAS_BSD_SOCKET_FEATURE_GETHOSTNAME			1
#define PLATFORM_HAS_NO_EPROCLIM							1
#define PLATFORM_SUPPORTS_TEXTURE_STREAMING					1
#define PLATFORM_REQUIRES_FILESERVER						1
#define PLATFORM_SUPPORTS_TBB								0
#define PLATFORM_USES_ES2									1
#define PLATFORM_BUILTIN_VERTEX_HALF_FLOAT					0
#define PLATFORM_SUPPORTS_STACK_SYMBOLS						1
#define PLATFORM_USE_FULL_TASK_GRAPH						0
#define PLATFORM_SUPPORTS_LLM								0
#define PLATFORM_SUPPORTS_OPUS_CODEC						0
#define PLATFORM_SUPPORTS_VORBIS_CODEC						0
#define PLATFORM_HAS_FPlatformVirtualMemoryBlock			1
#define USE_NAIVE_TLockFreeFixedSizeAllocator_TLSCacheBase	1
#define PLATFORM_SUPPORTS_GEOMETRY_SHADERS					0

#ifndef PLATFORM_ENABLE_VECTORINTRINSICS
#define PLATFORM_ENABLE_VECTORINTRINSICS					1
#endif
#define PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS			0
#define PLATFORM_USE_SSE2_FOR_THREAD_YIELD					1
#ifdef __SSE4_1__ 
#define UE_PLATFORM_MATH_USE_SSE4_1							1
#endif
#ifdef __AVX__
#define UE_PLATFORM_MATH_USE_AVX							1
#endif
// defined in WasmToolchain.cs if we turn on neon
//#define PLATFORM_ENABLE_VECTORINTRINSICS_NEON				1

#define UE_ARCH_NAME										Wasm64

#ifndef ENABLE_WEBGPU_DEVTOOLS
#define ENABLE_WEBGPU_DEVTOOLS								0
#endif



// we need to check the stack cookie otherwise this will not result in an error. with the cookie call,
// a callstack will be logged out in the JS console
#define UE_FORCE_CRASH_AT_OFFSET(x) *(int32 *)x = 123; EM_ASM(checkStackCookie())

#define COOKIE() 	printf("Cookie %s:%d\n", __FILE__, __LINE__); EM_ASM(checkStackCookie());



// Ensure we can use this builtin - seems to be present on Clang 9, GCC 11 and MSVC 19.26,
// but gives spurious "non-void function 'BitCast' should return a value" errors on some
// Mac and Android toolchains when building PCHs, so avoid those.
#undef PLATFORM_COMPILER_SUPPORTS_BUILTIN_BITCAST
#define PLATFORM_COMPILER_SUPPORTS_BUILTIN_BITCAST (__clang_major__ >= 13)

#define PLATFORM_BREAK() \
	[] () -> void \
	{ \
			emscripten_log(255, "Debug breakpoint!"); \
			EM_ASM( \
				var callstack = new Error; \
				throw callstack.stack; \
			); \
	} ()

#ifdef __EMSCRIPTEN_PTHREADS__
	#define PLATFORM_USE_PTHREADS							1
	#if EXPERIMENTAL_OPENGL_RHITHREAD // see WasmToolChain.cs
		#define PLATFORM_RHITHREAD_DEFAULT_BYPASS			1
	#else
		#define PLATFORM_RHITHREAD_DEFAULT_BYPASS			0
		#define PLATFORM_SUPPORTS_EARLY_MOVIE_PLAYBACK		1 // movies will start before engine is initalized
	#endif
#else
	#define PLATFORM_USE_PTHREADS							0
#endif

// Function type macros.
#define FORCEINLINE								inline __attribute__((__always_inline__))	/* Force code to be inline */
#define FORCENOINLINE							__attribute__((noinline))					/* Force code to NOT be inline */
#define FUNCTION_CHECK_RETURN_END				__attribute__ ((warn_unused_result))		/* Warn that callers should not ignore the return value. */
#define FUNCTION_NO_RETURN_END					__attribute__ ((noreturn))					/* Indicate that the function never returns. */

// Optimization macros
#define PRAGMA_DISABLE_OPTIMIZATION_ACTUAL		_Pragma("clang optimize off")
#define PRAGMA_ENABLE_OPTIMIZATION_ACTUAL		_Pragma("clang optimize on")

#define ABSTRACT								abstract

// Alignment.
#define GCC_PACK(n)								__attribute__((packed,aligned(n)))
#define GCC_ALIGN(n)							__attribute__((aligned(n)))
#define RENDERCORE_ATTRIBUTE_UNALIGNED			GCC_ALIGN(1)

// Operator new/delete handling.
// operator new/delete operators
// As of 10.9 we need to use _NOEXCEPT & cxx_noexcept compatible definitions
#if __has_feature(cxx_noexcept)
#define OPERATOR_NEW_THROW_SPEC
#else
#define OPERATOR_NEW_THROW_SPEC					throw (std::bad_alloc)
#endif
#define OPERATOR_DELETE_THROW_SPEC				noexcept
#define OPERATOR_NEW_NOTHROW_SPEC				noexcept
#define OPERATOR_DELETE_NOTHROW_SPEC			noexcept


#define MAXUINT8								((uint8)~((uint8)0))
#define WASM_MAX_PATH							1024
