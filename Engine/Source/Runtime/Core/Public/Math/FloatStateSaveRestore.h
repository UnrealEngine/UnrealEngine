// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "AutoRTFM/Defines.h"
#include "CoreTypes.h"

namespace UE
{

// Scope guard that saves current FP state (rounding mode, flush-to-zero etc.) and puts us into fully IEEE compliant mode for the duration of the scope.
class FFloatStateSaveRestoreGuard final
{
public:
#if PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS
	CORE_API FFloatStateSaveRestoreGuard();
	CORE_API ~FFloatStateSaveRestoreGuard();

private:
	// The relevant control register is 32-bit on all current targets.
	uint32 SavedState;

	// If we actually had to write the control register during construction.
	bool bWasSet;
#else
	FFloatStateSaveRestoreGuard() {}
	~FFloatStateSaveRestoreGuard() {}
#endif
};

// Sets machine floating point state to problematic values (round to zero, flush-to-zero on). Intended for FP state save/restore tests.
#if PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS
	AUTORTFM_DISABLE CORE_API void SetProblematicFloatingPointStateForTesting();
#else
	inline void SetProblematicFloatingPointStateForTesting() {}
#endif

} // namespace UE
