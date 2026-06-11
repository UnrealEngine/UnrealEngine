// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityTimerFragment.h"

#include "IEntityTimerInterface.h"
#include "MassExecutionContext.h"
#include "Verse.Verse.gen.h"

FEntityTimerFragment::FEntityTimerFragment(TNonNullPtr<IEntityTimerInterface> InTimer)
	: Timer(InTimer)
{
	check(IsInGameThread());
	StartTime = verse::Verse::GetSecondsSinceEpoch();
	TOptional<double> MaybeLifetime = InTimer->GetLifetime();
	if (MaybeLifetime.IsSet())
	{
		EndTime = StartTime + MaybeLifetime.GetValue();
	}
	else
	{
		EndTime = std::numeric_limits<double>::infinity();
	}
}

void FEntityTimerFragment::SetEndTime(double InEndTime)
{
	EndTime = InEndTime;
}
