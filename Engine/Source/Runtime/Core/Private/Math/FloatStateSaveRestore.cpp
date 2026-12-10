// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Math/FloatStateSaveRestore.h"

#if PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS

#include "Math/FloatControlRegister.h"
#include "Misc/AssertionMacros.h"

#include "AutoRTFM.h"

// Our desired state is all floating point exceptions masked, round to nearest, no flush to zero.
static constexpr uint32 DesiredFloatingPointState = VECTOR_EXCEPTIONS_MASKED | VECTOR_ROUND_TO_NEAREST | VECTOR_DENORMALS_KEEP | VECTOR_DENORMAL_OPERANDS_KEEP;
// Our problematic state for x86-64 is FTZ enabled, DAZ off (it's SSE3+), rounding mode=RZ.
static constexpr uint32 ProblematicFloatingPointState = VECTOR_EXCEPTIONS_MASKED | VECTOR_ROUND_TOWARD_ZERO | VECTOR_DENORMALS_FLUSH_TO_ZERO | VECTOR_DENORMAL_OPERANDS_KEEP;
// Of these fields, we want to check the rounding mode, FTZ and DAZ fields, but don't care about exceptions.
static constexpr uint32 FloatingPointStateCheckMask = VECTOR_ROUNDING_MASK | VECTOR_DENORMALS_FLUSH_TO_ZERO_MASK | VECTOR_DENORMAL_OPERANDS_ARE_ZERO_MASK;

namespace UE
{

struct PreviousSavedStateAndWasSetPair final
{
	explicit PreviousSavedStateAndWasSetPair(uint32 PreviousSavedState, bool bWasSet)
		: PreviousSavedState(PreviousSavedState)
		, bWasSet(bWasSet) {}

	uint32 PreviousSavedState;
	bool bWasSet;

	static constexpr AutoRTFM::EReturnFromOpenMode AutoRTFMReturnFromOpenMode = AutoRTFM::EReturnFromOpenMode::CopyConstructInClosed;
};

void SetProblematicFloatingPointStateForTesting()
{
	VectorSetControlRegister(ProblematicFloatingPointState);
}

FFloatStateSaveRestoreGuard::FFloatStateSaveRestoreGuard()
{
	const PreviousSavedStateAndWasSetPair PreviousSavedStateAndWasSet = AutoRTFM::Open([&] {
		SavedState = VectorGetControlRegister();

		bWasSet = ((SavedState ^ DesiredFloatingPointState) & FloatingPointStateCheckMask) != 0;

		if (bWasSet)
		{
			VectorSetControlRegister(DesiredFloatingPointState);
		}

		return PreviousSavedStateAndWasSetPair(SavedState, bWasSet);
	});

	if (PreviousSavedStateAndWasSet.bWasSet)
	{
		AutoRTFM::PushOnAbortHandler(this, [PreviousSavedState = PreviousSavedStateAndWasSet.PreviousSavedState] {
			VectorSetControlRegister(PreviousSavedState);
		});
	}
}

FFloatStateSaveRestoreGuard::~FFloatStateSaveRestoreGuard()
{
	if (bWasSet)
	{
		AutoRTFM::Open([&] {
			// Check that the floating point state remained as we set it. Otherwise someone trashed the control register.
			checkSlow(((VectorGetControlRegister() ^ DesiredFloatingPointState) & FloatingPointStateCheckMask) == 0);
			VectorSetControlRegister(SavedState);
		});

		AutoRTFM::PopOnAbortHandler(this);
	}
}

} // namespace UE

#endif	//PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS
