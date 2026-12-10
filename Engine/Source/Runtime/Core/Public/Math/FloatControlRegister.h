// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if PLATFORM_ENABLE_VECTORINTRINSICS_NEON
	#include "Math/FloatControlRegisterNeon.h"
#elif PLATFORM_ENABLE_VECTORINTRINSICS
	#include "Math/FloatControlRegisterSSE.h"
#endif

#if PLATFORM_ENABLE_VECTORINTRINSICS && !PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS

	#define VectorGetControlRegister()		0
	#define VectorSetControlRegister(...)
	#define VECTOR_ROUND_TOWARD_ZERO
	#define VECTOR_DENORMALS_FLUSH_TO_ZERO
	#define VECTOR_ROUNDING_MASK
	#define VECTOR_ROUND_TO_NEAREST
	#define VECTOR_DENORMALS_FLUSH_TO_ZERO_MASK
	#define VECTOR_DENORMALS_KEEP
	#define VECTOR_DENORMAL_OPERANDS_ARE_ZERO_MASK
	#define VECTOR_DENORMAL_OPERANDS_KEEP
	#define VECTOR_EXCEPTIONS_MASKED

#endif
