// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreTypes.h"

namespace UE
{

/// Scope guard that saves current FP state (rounding mode, flush-to-zero etc.)
/// and puts us into fully IEEE compliant mode for the duration of the scope.
class FFloatStateSaveRestoreGuard final
{
public:
	CORE_API FFloatStateSaveRestoreGuard();
	CORE_API ~FFloatStateSaveRestoreGuard();

private:
	// The relevant control register is 32-bit on all current targets.
	uint32 SavedState;

	// If we actually had to write the control register during construction.
	bool bWasSet;
};

/// Sets machine floating point state to problematic values (round to zero, flush-to-zero on).
/// Intended for FP state save/restore tests.
AUTORTFM_DISABLE CORE_API void SetProblematicFloatingPointStateForTesting();

} // namespace UE
