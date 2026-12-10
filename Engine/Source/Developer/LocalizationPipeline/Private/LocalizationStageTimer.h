// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"

#define UE_API LOCALIZATIONPIPELINE_API

LOCALIZATIONPIPELINE_API DECLARE_LOG_CATEGORY_EXTERN(LogLocalizationTiming, Log, All);

namespace UE::Localization::Pipeline
{

/** Reports how long a stage took, when it ends. A run is a dozen stages, and without this, finding where the time
 * went means subtracting the few that report from the total and guessing. Logged under its own category so a
 * whole run's shape can be read with one filter. */
class FStageTimer
{
public:
	explicit FStageTimer(FString InStageName)
		: StageName(MoveTemp(InStageName))
		, StartTime(FPlatformTime::Seconds())
	{
	}

	~FStageTimer()
	{
		Report();
	}

	FStageTimer(const FStageTimer&) = delete;
	FStageTimer& operator=(const FStageTimer&) = delete;

	/** Seconds since this timer started. */
	double Elapsed() const
	{
		return FPlatformTime::Seconds() - StartTime;
	}

	/** Reports now rather than at end of scope, and stops the destructor repeating it. For a stage whose scope
	 * outlives the work, where the timer has to be declared early so a later branch can see it. */
	void Report()
	{
		if (!bHasReported)
		{
			bHasReported = true;
			UE_LOGF(LogLocalizationTiming, Display, "Stage '%ls' took %.2f seconds.", *StageName, Elapsed());
		}
	}

private:
	FString StageName;
	double StartTime;
	bool bHasReported = false;
};

}

#undef UE_API
