// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "CoreGlobals.h"
#include "Misc/Build.h"
#include "StatsCommon.h"

#ifndef UE_USE_LIGHTWEIGHT_STATS
#define UE_USE_LIGHTWEIGHT_STATS (!STATS && ENABLE_STATNAMEDEVENTS)
#endif

#if UE_USE_LIGHTWEIGHT_STATS

#include "AutoRTFM/AutoRTFM.h"
#include "Math/Color.h"
#include "Stats/HitchTrackingStatScope.h"

struct TStatId
{
	const PROFILER_CHAR* StatString;

	FORCEINLINE TStatId()
		: StatString(nullptr)
	{
	}

	FORCEINLINE TStatId(const PROFILER_CHAR* InString)
		: StatString(InString)
	{
	}

	FORCEINLINE bool IsValidStat() const
	{
		return StatString != nullptr;
	}

	FORCEINLINE bool operator==(TStatId Other) const
	{
		return StatString == Other.StatString;
	}

	FORCEINLINE bool operator!=(TStatId Other) const
	{
		return StatString != Other.StatString;
	}
};

class FScopeCycleCounter
{
public:
	FORCEINLINE FScopeCycleCounter(TStatId InStatId, EStatFlags StatFlags, bool bAlways = false)
		:
#if USE_LIGHTWEIGHT_STATS_FOR_HITCH_DETECTION && USE_HITCH_DETECTION
		StatScope(InStatId.StatString),
#endif

		bPop(false)
	{
		if (GCycleStatsShouldEmitNamedEvents && InStatId.IsValidStat())
		{
			// Memory validation disabled as this is hot code.
			UE_AUTORTFM_OPEN_NO_VALIDATION
			{
				bPop = true;
				FPlatformMisc::BeginNamedEvent(FColor(0), InStatId.StatString);
			};
			AutoRTFM::PushOnAbortHandler(this, []() { FPlatformMisc::EndNamedEvent(); });
		}
	}

	FORCEINLINE FScopeCycleCounter(TStatId InStatId, bool bAlways = false)
		: FScopeCycleCounter(InStatId, EStatFlags::None, bAlways)
	{
	}

	FORCEINLINE ~FScopeCycleCounter()
	{
		AutoRTFM::PopOnAbortHandler(this);

		// Memory validation disabled as this is hot code.
		UE_AUTORTFM_OPEN_NO_VALIDATION
		{
			if (bPop)
			{
				FPlatformMisc::EndNamedEvent();
			}
		};
	}
private:
#if USE_LIGHTWEIGHT_STATS_FOR_HITCH_DETECTION && USE_HITCH_DETECTION
	UE::Stats::FHitchTrackingStatScope StatScope;
#endif
	bool bPop;
};

#elif !STATS // UE_USE_LIGHTWEIGHT_STATS

struct TStatId {};

class FScopeCycleCounter
{
public:
	inline FScopeCycleCounter(TStatId, EStatFlags, bool bAlways = false)
	{
	}
	inline FScopeCycleCounter(TStatId, bool bAlways = false)
	{
	}
};
#endif // UE_USE_LIGHTWEIGHT_STATS
