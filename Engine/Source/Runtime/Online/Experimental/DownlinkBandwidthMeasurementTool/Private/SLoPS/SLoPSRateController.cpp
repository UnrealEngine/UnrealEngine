// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLoPS/SLoPSRateController.h"



DEFINE_LOG_CATEGORY_STATIC(LogSLoPS, Log, All);

FSLoPSRateController::FSLoPSRateController(const FSLoPSLimits& Limits, uint64 ServerMaxBytesPerSecond)
{
	const FSLoPSConfig& Config = Limits.GetConfig();
	Resolution = Config.ResolutionBytesPerSecond;
	GreyResolution = Config.GreyResolutionBytesPerSecond;
	MaxFleets = Config.MaxFleets;
	MaxBytesBudget = Config.MaxBytesBudget;

	// The search cannot go above what the stream shape can send, or above the server cap
	Ceiling = Limits.GetMaxMeasurableRate();
	if (ServerMaxBytesPerSecond > 0)
	{
		Ceiling = FMath::Min(Ceiling, ServerMaxBytesPerSecond);
	}

	StandardCeiling = FMath::Min(Limits.GetStandardMaxRate(), Ceiling);
	HighRateResolutionFraction = Config.HighRateResolutionFraction;
	HighRateGreyResolutionFraction = Config.HighRateGreyResolutionFraction;
	HighRateBudgetSeconds = Config.HighRateBudgetSeconds;

	uint64 InitialMax = Config.InitialMaxBytesPerSecond;
	if (InitialMax == 0)
	{
		// Start at the standard ceiling. Growth reaches the higher rates in a few rounds.
		UE_LOGF(LogSLoPS, Log, "SLoPS has no initial maximum rate. Starting at %llu B/s.", StandardCeiling);
		InitialMax = StandardCeiling;
	}

	Rmax = FMath::Clamp<uint64>(InitialMax, 1, Ceiling);
	NextRate = Rmax;
	PeakRmax = Rmax;
}

void FSLoPSRateController::ApplyVerdict(const FSLoPSFleetEvaluator& Evaluator)
{
	const TOptional<ESLoPSFleetVerdict> Verdict = Evaluator.GetVerdict();
	if (!ensureMsgf(Verdict.IsSet(), TEXT("SLoPS fleet %u applied without a verdict"), Evaluator.GetFleetId()))
	{
		return;
	}
	ApplyVerdict(Evaluator.GetRateBytesPerSecond(), Verdict.GetValue(), Evaluator.GetFleetBytes());
}

void FSLoPSRateController::ApplyVerdict(uint64 RateBytesPerSecond, ESLoPSFleetVerdict Verdict, uint64 FleetBytes)
{
	if (!ensureMsgf(!IsFinished(), TEXT("SLoPS verdict applied after the search finished")))
	{
		return;
	}

	++FleetsRun;
	BytesConsumed += FleetBytes;
	const bool bWasRepeated = bRepeatedInconclusive;
	bRepeatedInconclusive = false;
	bool bHitCeiling = false;
	bool bGrewRmax = false;

	switch (Verdict)
	{
	case ESLoPSFleetVerdict::RateAbove:
	case ESLoPSFleetVerdict::AbortedLoss:   // Loss shows that the rate is above A
	{
		Rmax = FMath::Max<uint64>(FMath::Min(Rmax, RateBytesPerSecond), 1);
		Rmin = FMath::Min(Rmin, Rmax);
		bRmaxMeasured = true;
		break;
	}

	case ESLoPSFleetVerdict::RateBelow:
	{
		Rmin = FMath::Max(Rmin, RateBytesPerSecond);
		const UE::SLoPS::ERmaxGrowth Growth = TryGrowRmax(Rmin);
		bGrewRmax = Growth == UE::SLoPS::ERmaxGrowth::Grew;
		bHitCeiling = Growth == UE::SLoPS::ERmaxGrowth::AtCeiling;
		Rmax = FMath::Max(Rmax, Rmin);
		break;
	}

	case ESLoPSFleetVerdict::GreyRegion:
	{
		if (!bGreyFound)
		{
			Gmin = Gmax = RateBytesPerSecond;
			bGreyFound = true;
		}
		else
		{
			Gmin = FMath::Min(Gmin, RateBytesPerSecond);
			Gmax = FMath::Max(Gmax, RateBytesPerSecond);
		}

		// Grey at the ceiling does not stop the search: A is near the ceiling, not above it
		bGrewRmax = TryGrowRmax(RateBytesPerSecond) == UE::SLoPS::ERmaxGrowth::Grew;
		break;
	}

	case ESLoPSFleetVerdict::Inconclusive:
	{
		if (!bWasRepeated)
		{
			// Repeat the same rate once
			bRepeatedInconclusive = true;
			break;
		}

		if (RateBytesPerSecond <= StandardCeiling || RateBytesPerSecond <= Rmin + 1)
		{
			TerminationReason = ESLoPSTerminationReason::Aborted;
			return;
		}

		// Above the standard ceiling, the sender cannot hold the short period at this rate. Keep the range and
		// search below the failed rate. Rmax is now a sender limit, so a RateBelow next to it stops with Ceiling.
		Ceiling = RateBytesPerSecond - 1;
		Rmax = Ceiling;
		bRmaxMeasured = false;
		bHitCeiling = Rmin + GetResolution() >= Rmax;
		break;
	}
	}

	// The budget follows the highest Rmax of the search, so it never shrinks
	PeakRmax = FMath::Max(PeakRmax, Rmax);

	ClampGreyToRange();
	UpdateTermination(bHitCeiling);

	if (!IsFinished())
	{
		ChooseNextRate(RateBytesPerSecond, Verdict, bGrewRmax);
	}
}

void FSLoPSRateController::ClampGreyToRange()
{
	if (!bGreyFound)
	{
		return;
	}

	// A changing A can move the range past an older grey region. If no measured grey rate is left inside the
	// range, drop the grey region: squeezing it onto the range edge would report a rate that was measured
	// RateAbove or RateBelow, and could stop the search early as GreyConverged.
	if (Gmax < Rmin || Gmin > Rmax)
	{
		bGreyFound = false;
		Gmin = 0;
		Gmax = 0;
		return;
	}

	// Partial overlap: keep Rmin <= Gmin <= Gmax <= Rmax
	Gmax = FMath::Min(Gmax, Rmax);
	Gmin = FMath::Max(Gmin, Rmin);
}

void FSLoPSRateController::UpdateTermination(bool bHitCeiling)
{
	if (bHitCeiling)
	{
		// A is at or above the highest rate we can probe
		TerminationReason = ESLoPSTerminationReason::Ceiling;
	}
	else if (Rmax - Rmin <= GetResolution())
	{
		TerminationReason = ESLoPSTerminationReason::Converged;
	}
	else if (bGreyFound && Rmax - Gmax <= GetGreyResolution() && Gmin - Rmin <= GetGreyResolution())
	{
		TerminationReason = ESLoPSTerminationReason::GreyConverged;
	}
	else if (FleetsRun >= MaxFleets)
	{
		TerminationReason = ESLoPSTerminationReason::MaxFleets;
	}
	else if (BytesConsumed >= GetBytesBudget())
	{
		TerminationReason = ESLoPSTerminationReason::ByteBudget;
	}
}

void FSLoPSRateController::ChooseNextRate(uint64 RateBytesPerSecond, ESLoPSFleetVerdict Verdict, bool bGrewRmax)
{
	uint64 Next = 0;
	if (bRepeatedInconclusive)
	{
		Next = RateBytesPerSecond;
	}
	else if (bGrewRmax)
	{
		// Rmax is still a guess, so probe it directly. Bisecting toward it needs about 4 fleets per doubling.
		Next = Rmax;
	}
	else if (!bGreyFound)
	{
		Next = Mid(Rmin, Rmax);
	}
	else
	{
		// Stay on the side of the last verdict while it is still wider than chi, then probe the other side
		const bool bUpperOpen = Rmax - Gmax > GetGreyResolution();
		const bool bLowerOpen = Gmin - Rmin > GetGreyResolution();
		const bool bPreferUpper = Verdict == ESLoPSFleetVerdict::RateAbove
			|| Verdict == ESLoPSFleetVerdict::AbortedLoss
			|| (Verdict == ESLoPSFleetVerdict::GreyRegion && RateBytesPerSecond >= Gmax);

		Next = (bUpperOpen && (bPreferUpper || !bLowerOpen)) ? Mid(Gmax, Rmax) : Mid(Rmin, Gmin);
	}
	NextRate = FMath::Clamp<uint64>(Next, 1, Ceiling);
}

void FSLoPSRateController::Stop(ESLoPSTerminationReason Reason)
{
	// Only the session stops the search from outside. The other reasons come from the search itself.
	if (!ensureMsgf(Reason == ESLoPSTerminationReason::Timeout || Reason == ESLoPSTerminationReason::Aborted,
		TEXT("SLoPS Stop() called with reason %d"), static_cast<int32>(Reason)))
	{
		return;
	}

	if (!IsFinished())
	{
		TerminationReason = Reason;
	}
}

bool FSLoPSRateController::IsConverged() const
{
	return TerminationReason == ESLoPSTerminationReason::Converged
		|| TerminationReason == ESLoPSTerminationReason::GreyConverged
		|| TerminationReason == ESLoPSTerminationReason::Ceiling;
}

TOptional<TPair<uint64, uint64>> FSLoPSRateController::GetGreyRegion() const
{
	if (!bGreyFound)
	{
		return {};
	}
	return TPair<uint64, uint64>(Gmin, Gmax);
}

uint64 FSLoPSRateController::GetResolution() const
{
	// The fixed omega up to the standard ceiling, then a fraction of Rmax
	return Rmax <= StandardCeiling
		? Resolution
		: FMath::Max(Resolution, static_cast<uint64>(HighRateResolutionFraction * static_cast<double>(Rmax)));
}

uint64 FSLoPSRateController::GetGreyResolution() const
{
	return Rmax <= StandardCeiling
		? GreyResolution
		: FMath::Max(GreyResolution, static_cast<uint64>(HighRateGreyResolutionFraction * static_cast<double>(Rmax)));
}

uint64 FSLoPSRateController::GetBytesBudget() const
{
	// The configured budget up to the standard ceiling, then at least HighRateBudgetSeconds at the peak Rmax
	if (PeakRmax <= StandardCeiling)
	{
		return MaxBytesBudget;
	}

	return FMath::Max(MaxBytesBudget, static_cast<uint64>(HighRateBudgetSeconds * static_cast<double>(PeakRmax)));
}

UE::SLoPS::ERmaxGrowth FSLoPSRateController::TryGrowRmax(uint64 ProbeRate)
{
	// While Rmax is only the initial guess, A can be above it. Raise Rmax toward the ceiling.
	if (bRmaxMeasured || ProbeRate + GetResolution() < Rmax)
	{
		return UE::SLoPS::ERmaxGrowth::None;
	}

	if (Rmax >= Ceiling)
	{
		return UE::SLoPS::ERmaxGrowth::AtCeiling;
	}

	Rmax = FMath::Min(Rmax * 2, Ceiling);
	return UE::SLoPS::ERmaxGrowth::Grew;
}