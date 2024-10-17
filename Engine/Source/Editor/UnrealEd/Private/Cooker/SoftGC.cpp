// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/SoftGC.h"

#include "CookOnTheSide/CookOnTheFlyServer.h"

namespace UE::Cook
{

void FSoftGCHistory::AddDurationMeasurement(float DurationSeconds)
{
	int32 HistoryLength = DurationHistory.Num();
	while (HistoryLength >= MaxHistoryLength)
	{
		if (HistoryLength <= 1)
		{
			if (HistoryLength > 0)
			{
				DurationHistory.PopFront();
			}
			AverageDurationSeconds = 0.0;
			HistoryLength = 0;
		}
		else
		{
			AverageDurationSeconds = (AverageDurationSeconds * HistoryLength - DurationHistory.PopFrontValue()) / (HistoryLength - 1);
			--HistoryLength;
		}
	}
	if (HistoryLength < MaxHistoryLength)
	{
		if (HistoryLength == 0)
		{
			AverageDurationSeconds = DurationSeconds;
		}
		else
		{
			AverageDurationSeconds = (AverageDurationSeconds * HistoryLength + DurationSeconds) / (HistoryLength + 1);
		}
		DurationHistory.Add(DurationSeconds);
	}
}

bool FSoftGCHistory::IsTriggeringWithinBudget(UCookOnTheFlyServer& COTFS, double CurrentTimeSeconds, FString* OutDiagnostics)
{
	if (OutDiagnostics)
	{
		OutDiagnostics->Reset();
	}
	if (COTFS.CookedPackageCountSinceLastGC == 0)
	{
		return false;
	}
	if (DurationHistory.Num() == 0)
	{
		if (OutDiagnostics)
		{
			*OutDiagnostics = TEXT("No duration data");
		}
		return true;
	}
	// TimeBudget/(Time + TimeBudget) == BudgetFraction
	// TimeBudget == (BudgetFraction/(1 - BudgetFraction))*Time
	if (COTFS.SoftGCTimeFractionBudget > .99f)
	{
		if (OutDiagnostics)
		{
			*OutDiagnostics = FString::Printf(
				TEXT("SoftGCTimeFractionBudget == %.3f, above threshold to always trigger"),
				COTFS.SoftGCTimeFractionBudget);
		}
		return true;
	}
	float TimeSinceLastGCSeconds = CurrentTimeSeconds - COTFS.LastSoftGCTime;
	float CurrentTimeBudget = TimeSinceLastGCSeconds *
		COTFS.SoftGCTimeFractionBudget / (1 - COTFS.SoftGCTimeFractionBudget);
	if (CurrentTimeBudget >= AverageDurationSeconds)
	{
		if (OutDiagnostics)
		{
			*OutDiagnostics = FString::Printf(
				TEXT("SoftGCTimeFractionBudget == %.3f. TimeSinceLastGCSeconds == %.3f. CurrentTimeBudget == %.3f. ExpectedDuration == %.3f"),
				COTFS.SoftGCTimeFractionBudget, TimeSinceLastGCSeconds, CurrentTimeBudget, AverageDurationSeconds);
		}
		return true;
	}
	return false;
}

}

