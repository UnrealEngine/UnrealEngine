// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioTest/AudioTestBufferUtils.h"

#include "AudioTestHelper.h"
#include "Math/UnrealMathUtility.h"

namespace AudioTest
{
	bool BuffersAreNearlyEqual(const Audio::FAlignedFloatBuffer& BufferA, const Audio::FAlignedFloatBuffer& BufferB, float Tolerance)
	{
		// Mismatched lengths cannot be equal: report it and fail the comparison rather than crashing the test run.
		if (BufferA.Num() != BufferB.Num())
		{
			UE_LOGF(LogAudioTestHelper, Warning, "BuffersAreNearlyEqual: buffer sizes differ (%d vs %d), treating as not equal.", BufferA.Num(), BufferB.Num());
			return false;
		}

		for (int64 SampleIdx = 0; SampleIdx < BufferA.Num(); ++SampleIdx)
		{
			if (!FMath::IsNearlyEqual(BufferA[SampleIdx], BufferB[SampleIdx], Tolerance))
			{
				return false;
			}
		}

		return true;
	}

	float MaxAbsValueInRange(const Audio::FAlignedFloatBuffer& Buffer, int64 StartSampleOffset, int64 EndSampleOffset)
	{
		check(StartSampleOffset >= 0 && EndSampleOffset <= Buffer.Num() && StartSampleOffset <= EndSampleOffset);

		float MaxAbs = 0.f;

		for (int64 SampleIdx = StartSampleOffset; SampleIdx < EndSampleOffset; ++SampleIdx)
		{
			MaxAbs = FMath::Max(MaxAbs, FMath::Abs(Buffer[SampleIdx]));
		}

		return MaxAbs;
	}
}
