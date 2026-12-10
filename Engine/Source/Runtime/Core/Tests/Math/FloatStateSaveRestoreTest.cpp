// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "CoreMinimal.h"
#include "Math/FloatStateSaveRestore.h"
#include "Math/VectorRegister.h"
#include "Tests/TestHarnessAdapter.h"

#include <float.h>

#if PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS

static_assert(VECTOR_ROUND_TOWARD_ZERO != 0 && VECTOR_DENORMALS_FLUSH_TO_ZERO != 0,
	"UnrealMathFPU.h stubs these to 0, which would make every register check below vacuously true.");

namespace
{

// VECTOR_ROUND_TOWARD_ZERO is the whole rounding field on both SSE and NEON, so it doubles
// as the mask: the field reads back as itself for round-toward-zero and as 0 for round-to-nearest.
uint32 RoundingField()
{
	return VectorGetControlRegister() & VECTOR_ROUND_TOWARD_ZERO;
}

uint32 FlushToZeroField()
{
	return VectorGetControlRegister() & VECTOR_DENORMALS_FLUSH_TO_ZERO;
}

// volatile keeps the multiply at runtime, under the active control register, instead of
// being folded at compile time.
double SmallestNormalHalved()
{
	volatile double SmallestNormal = DBL_MIN;
	volatile double Half = 0.5;
	return SmallestNormal * Half;
}

} // namespace

TEST_CASE_NAMED(FFloatStateSaveRestoreTest, "System::Core::Math::FloatStateSaveRestore::Smoke Test", "[Core][Math][SmokeFilter]")
{
	const uint32 StateOnEntry = VectorGetControlRegister();

	SECTION("guard imposes IEEE state, then restores the caller's")
	{
		UE::SetProblematicFloatingPointStateForTesting();

		CHECK(RoundingField() == VECTOR_ROUND_TOWARD_ZERO);
		CHECK(FlushToZeroField() == VECTOR_DENORMALS_FLUSH_TO_ZERO);
		CHECK(SmallestNormalHalved() == 0.0);

		{
			const UE::FFloatStateSaveRestoreGuard Guard;

			CHECK(RoundingField() == 0);
			CHECK(FlushToZeroField() == 0);
			CHECK(SmallestNormalHalved() > 0.0);
		}

		CHECK(RoundingField() == VECTOR_ROUND_TOWARD_ZERO);
		CHECK(FlushToZeroField() == VECTOR_DENORMALS_FLUSH_TO_ZERO);
	}

	SECTION("nested guard leaves the state alone")
	{
		UE::SetProblematicFloatingPointStateForTesting();

		const UE::FFloatStateSaveRestoreGuard Outer;
		const uint32 GuardedState = VectorGetControlRegister();

		{
			const UE::FFloatStateSaveRestoreGuard Inner;
			CHECK(VectorGetControlRegister() == GuardedState);
		}

		CHECK(VectorGetControlRegister() == GuardedState);
	}

	VectorSetControlRegister(StateOnEntry);
}

#endif // PLATFORM_SUPPORTS_VECTOR_CONTROL_REGISTERS

#endif // WITH_TESTS
