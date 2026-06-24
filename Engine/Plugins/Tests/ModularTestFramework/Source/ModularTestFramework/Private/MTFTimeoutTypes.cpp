// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFTimeoutTypes.h"

#include "E2E/MTFEnv.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Timespan.h"
#include "MTFTimeoutSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFTimeoutTypes)

namespace UE::MTF
{
	bool AreTimeoutsSuppressed()
	{
		static const bool bCached = FParse::Param(FCommandLine::Get(), TEXT("MTF.NoTimeouts"));
		return bCached || FPlatformMisc::IsDebuggerPresent();
	}

	double GetEffectiveTimeoutScale()
	{
		static const double CmdlineScale = []() -> double
		{
			double Parsed = 1.0;
			if (FParse::Value(FCommandLine::Get(), TEXT("MTF.TimeoutScale="), Parsed) && Parsed > 0.0)
			{
				return Parsed;
			}
			return 1.0;
		}();

		const UMTFTimeoutSettings* Settings = UMTFTimeoutSettings::Get();
		const double SettingsScale = (Settings != nullptr && Settings->Scale > 0.0) ? Settings->Scale : 1.0;
		return FMath::Max(CmdlineScale, SettingsScale);
	}
}

bool FMTFTimeoutFailure::IsValid() const
{
	return !Stage.IsNone();
}

bool FMTFDeadline::IsActive() const
{
	return DeadlineWallClock > 0.0;
}

bool FMTFDeadline::Expired() const
{
	if (UE::MTF::AreTimeoutsSuppressed())
	{
		return false;
	}

	if (DeadlineWallClock <= 0.0)
	{
		return false;
	}

	return FPlatformTime::Seconds() >= DeadlineWallClock;
}

double FMTFDeadline::Remaining() const
{
	if (UE::MTF::AreTimeoutsSuppressed() || DeadlineWallClock <= 0.0)
	{
		// Unstamped: report a very-large finite value so FMath::Min in callers behaves like "no extra constraint".
		return FTimespan::MaxValue().GetTotalSeconds();
	}

	return FMath::Max(0.0, DeadlineWallClock - FPlatformTime::Seconds());
}

FMTFDeadlineScope::FMTFDeadlineScope(UMTFEnv* InEnv, double TightenedCapSeconds)
	: Env(InEnv)
	, Saved(InEnv != nullptr ? InEnv->Deadline() : FMTFDeadline{})
{
	if (Env == nullptr)
	{
		return;
	}
	const double NewDeadline = FPlatformTime::Seconds() + TightenedCapSeconds;
	// Only tighten - never relax an already-tighter outer deadline.
	const bool bShouldTighten = Saved.DeadlineWallClock <= 0.0
		|| NewDeadline < Saved.DeadlineWallClock;
	if (bShouldTighten)
	{
		Env->TestDeadline = FMTFDeadline{ NewDeadline };
	}
}

FMTFDeadlineScope::~FMTFDeadlineScope()
{
	if (Env != nullptr)
	{
		Env->TestDeadline = Saved;
	}
}
