// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

// The ARM64 status register intrinsics only exist when targeting ARM64, so a standalone compile on another architecture must skip this header.
#if PLATFORM_ENABLE_VECTORINTRINSICS_NEON && PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS

#include "CoreTypes.h"

#if PLATFORM_COMPILER_MSVC
	#include <intrin.h>
#endif

/**
 * Disable arm64ec FPCR warnings for the time being
 *
 * https://learn.microsoft.com/en-us/cpp/build/arm64ec-windows-abi-conventions
 * "...Avoid directly reading, writing, or computing mappings of FPCR and FPSR. These bits may be used in the future and are subject to change."
 */
#if PLATFORM_WINDOWS_ARM64EC
	#pragma warning(push)
	#pragma warning(disable:5076) // warning C5076: read from FPCR
	#pragma warning(disable:5077) // warning C5076: write to FPCR
#endif

/**
 * Returns the control register.
 *
 * @return			The uint32 control register
 */
FORCEINLINE uint32 VectorGetControlRegister()
{
#if PLATFORM_COMPILER_MSVC
	return static_cast<uint32>(_ReadStatusReg(ARM64_FPCR));
#elif PLATFORM_COMPILER_CLANG
	uint64 Value;
	// The system register read/write instructions use 64-bit registers
	__asm__ volatile("mrs %0, fpcr"
					 : "=r"(Value));
	return static_cast<uint32>(Value);
#else
	#error Unsupported compiler for AArch64!
#endif
}

/**
 * Sets the control register.
 *
 * @param ControlStatus		The uint32 control status value to set
 */
FORCEINLINE void VectorSetControlRegister(uint32 ControlStatus)
{
#if PLATFORM_COMPILER_MSVC
	_WriteStatusReg(ARM64_FPCR, ControlStatus);
#elif PLATFORM_COMPILER_CLANG
	uint64 State64 = ControlStatus; // Actual reg is 32b, instruction wants a 64b reg
	__asm__ volatile("msr fpcr, %0"
					 :
					 : "r"(State64));
#else
	#error Unsupported compiler for AArch64!
#endif
}

// Rounding mode, bits [23:22]
#define VECTOR_ROUNDING_MASK					(3 << 22)
#define VECTOR_ROUND_TO_NEAREST					(0 << 22)
#define VECTOR_ROUND_TOWARD_ZERO				(3 << 22)

// Flush denormals results to zero, bit 24
#define VECTOR_DENORMALS_FLUSH_TO_ZERO_MASK		(1 << 24)
#define VECTOR_DENORMALS_KEEP					(0 << 24)
#define VECTOR_DENORMALS_FLUSH_TO_ZERO			(1 << 24)

// Treat denormals operands as zero
#define VECTOR_DENORMAL_OPERANDS_ARE_ZERO_MASK	VECTOR_DENORMALS_FLUSH_TO_ZERO_MASK // no DAZ on AArch64, but FZ does both
#define VECTOR_DENORMAL_OPERANDS_KEEP			0
#define VECTOR_EXCEPTIONS_MASKED				0 // masked by default


/**
 * Restore arm64ec FPCR warnings
 */
#if PLATFORM_WINDOWS_ARM64EC
	#pragma warning(pop)
#endif

#endif	//PLATFORM_ENABLE_VECTORINTRINSICS_NEON && PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS