// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

// The SSE intrinsics only exist when targeting x86, so a standalone compile on another architecture must skip this header.
#if !PLATFORM_ENABLE_VECTORINTRINSICS_NEON && PLATFORM_ENABLE_VECTORINTRINSICS && PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS

#include "CoreTypes.h"

#include <pmmintrin.h>

/**
 * Returns the control register.
 *
 * @return			The uint32 control register
 */
[[nodiscard]] FORCEINLINE uint32 VectorGetControlRegister()
{
#if PLATFORM_COMPILER_CLANG
	// LLVM models _mm_getcsr() as only writing its result, not as reading MXCSR, so wrappers
	// around it are treated as pure and calls can be merged across a mode change.
	uint32 Result;
	__asm__ volatile("stmxcsr %0" : "=m"(Result));
	return Result;
#else
	return _mm_getcsr();
#endif
}

/**
 * Sets the control register.
 *
 * @param ControlStatus		The uint32 control status value to set
 */
FORCEINLINE void VectorSetControlRegister(uint32 ControlStatus)
{
	_mm_setcsr(ControlStatus);
}

// Rounding mode
#define VECTOR_ROUNDING_MASK					_MM_ROUND_MASK
#define VECTOR_ROUND_TO_NEAREST					_MM_ROUND_NEAREST
#define VECTOR_ROUND_TOWARD_ZERO				_MM_ROUND_TOWARD_ZERO

// Flush denormals results to zero
#define VECTOR_DENORMALS_FLUSH_TO_ZERO_MASK		_MM_FLUSH_ZERO_MASK
#define VECTOR_DENORMALS_KEEP					_MM_FLUSH_ZERO_OFF
#define VECTOR_DENORMALS_FLUSH_TO_ZERO			_MM_FLUSH_ZERO_ON

// Treat denormals operands as zero
#define VECTOR_DENORMAL_OPERANDS_ARE_ZERO_MASK	_MM_DENORMALS_ZERO_MASK
#define VECTOR_DENORMAL_OPERANDS_KEEP			_MM_DENORMALS_ZERO_OFF

#define VECTOR_EXCEPTIONS_MASKED				_MM_MASK_MASK

#endif	//!PLATFORM_ENABLE_VECTORINTRINSICS_NEON && PLATFORM_ENABLE_VECTORINTRINSICS && PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS
