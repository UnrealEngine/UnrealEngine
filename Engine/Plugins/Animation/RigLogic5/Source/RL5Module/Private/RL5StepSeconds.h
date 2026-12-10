// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"

namespace UE::RL5Module::Private
{
	inline double SecondsSince(uint64 StartCycles)
	{
		return FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
	}

	// Adds the seconds of its scope to a member of a test record, and raises Longest (optional) to them.
	struct FStepSeconds
	{
		explicit FStepSeconds(double& InSeconds, double* InLongest = nullptr)
			: Seconds(InSeconds)
			, Longest(InLongest)
			, StartCycles(FPlatformTime::Cycles64())
		{
		}
		FStepSeconds(const FStepSeconds&) = delete;
		FStepSeconds& operator=(const FStepSeconds&) = delete;
		~FStepSeconds()
		{
			const double Elapsed = SecondsSince(StartCycles);
			Seconds += Elapsed;
			if (Longest != nullptr)
			{
				*Longest = FMath::Max(*Longest, Elapsed);
			}
		}

		double& Seconds;
		double* const Longest;
		const uint64 StartCycles;
	};
}
