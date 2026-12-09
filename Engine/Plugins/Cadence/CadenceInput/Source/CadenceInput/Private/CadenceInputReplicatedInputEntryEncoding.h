// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CadenceInputReplicatedInputEntry.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

/**
 * The encoding FVerseReplicatedInputEntry::NetSerialize and FVerseReplicatedInputEntryNetSerializer share, so the receiver raises the bits
 * the owner raised. It is lossless; what the owner rounds to (FVerseReplicatedInputEntry::RoundToSentPrecision) decides how compact it is.
 * - An InputValue component is a zero bit; or a component up to 1 on the grid as its biased step count; or a float when the double
 *   survives the round trip; or the double.
 * - ElapsedTime is a zero bit; or its grid step count, packed; or the float.
 * - TriggerEvent is the index of its one bit, or an escape and the raw byte.
 */
namespace UE::CadenceInput::Private
{
	inline constexpr uint32 ValueGridBits = 17;
	inline constexpr int32 ValueGridBias = 32768;
	inline constexpr uint32 TriggerEventIndexBits = 3;
	inline constexpr uint32 TriggerEventEscapeIndex = 7;

	/** The range check comes first: converting a double outside a float's range is undefined. */
	inline bool IsFloatExact(double Component)
	{
		return FMath::Abs(Component) <= static_cast<double>(TNumericLimits<float>::Max()) && static_cast<double>(static_cast<float>(Component)) == Component;
	}

	/** Zero for a hold time that is negative or not finite, on both ends. */
	inline float SanitizeElapsedTime(float ElapsedTime)
	{
		return (FMath::IsFinite(ElapsedTime) && ElapsedTime > 0.0f) ? ElapsedTime : 0.0f;
	}

	/** True, with its step count, for a component that lies exactly on the value grid. */
	inline bool GetValueGridSteps(double Component, int32& OutSteps)
	{
		const double Magnitude = FMath::Abs(Component);
		if (!(Magnitude > 0.0 && Magnitude <= 1.0))
		{
			return false;
		}
		const double Scaled = Component * FVerseReplicatedInputEntry::ValueGridScale;
		const int32 Steps = static_cast<int32>(Scaled);
		if (static_cast<double>(Steps) != Scaled)
		{
			return false;
		}
		OutSteps = Steps;
		return true;
	}

	inline double GetValueFromGridSteps(int32 Steps)
	{
		return static_cast<double>(Steps) / FVerseReplicatedInputEntry::ValueGridScale;
	}

	/** True, with its step count, for a hold time that lies exactly on the hold time grid. */
	inline bool GetElapsedGridSteps(float ElapsedTime, uint32& OutSteps)
	{
		if (!(ElapsedTime > 0.0f && ElapsedTime <= FVerseReplicatedInputEntry::ElapsedGridMaxSeconds))
		{
			return false;
		}
		const double Scaled = static_cast<double>(ElapsedTime) * FVerseReplicatedInputEntry::ElapsedGridScale;
		const uint32 Steps = static_cast<uint32>(Scaled);
		if (static_cast<double>(Steps) != Scaled)
		{
			return false;
		}
		OutSteps = Steps;
		return true;
	}

	inline float GetElapsedFromGridSteps(uint32 Steps)
	{
		return static_cast<float>(static_cast<double>(Steps) / FVerseReplicatedInputEntry::ElapsedGridScale);
	}

	/** ETriggerEvent's single-bit values Triggered to Completed are 1 to 16: index 1 to 5, None 0, anything else the escape. */
	inline uint32 GetTriggerEventIndex(uint8 TriggerEvent)
	{
		if (TriggerEvent == 0)
		{
			return 0;
		}
		return (FMath::IsPowerOfTwo(TriggerEvent) && TriggerEvent <= 16) ? 1 + FMath::FloorLog2(TriggerEvent) : TriggerEventEscapeIndex;
	}

	inline uint8 GetTriggerEventFromIndex(uint32 Index)
	{
		return Index == 0 ? 0 : static_cast<uint8>(1U << (Index - 1));
	}
}
