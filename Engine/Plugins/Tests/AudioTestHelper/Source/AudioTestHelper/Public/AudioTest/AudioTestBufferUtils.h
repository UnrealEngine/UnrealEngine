// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DSP/AlignedBuffer.h"

namespace AudioTest
{
	// Returns true when two equally-sized buffers match sample-for-sample within Tolerance, so tests stay robust against
	// the small per-platform floating-point differences that exact equality would trip over.
	AUDIOTESTHELPER_API bool BuffersAreNearlyEqual(const Audio::FAlignedFloatBuffer& BufferA, 
		const Audio::FAlignedFloatBuffer& BufferB, float Tolerance = UE_KINDA_SMALL_NUMBER);

	// Returns the largest absolute sample value in the span StartSample - EndSample. Includes the start sample but not the end sample. 
	AUDIOTESTHELPER_API float MaxAbsValueInRange(const Audio::FAlignedFloatBuffer& Buffer, int64 StartSampleOffset, int64 EndSampleOffset);
}
