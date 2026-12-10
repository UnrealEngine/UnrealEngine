// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsNetBreaker.h"

#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "VerseNativeCVars.h"

namespace UE::VersePredicts::Private
{
	FNetBreakerParams FNetBreakerParams::FromConsoleVariables()
	{
		FNetBreakerParams Params;
		Params.Capacity = FMath::Max(::Verse::GPredictsNetBreakerCapacity, 0.01f);
		Params.RearmHealthySeconds = FMath::Max(::Verse::GPredictsNetBreakerRearmHealthySeconds, 0.0f);
		if (::Verse::GPredictsNetBreakerDebugAssumeOverloadedLink >= 1)
		{
			Params.SampleSeconds = 0.0;
			Params.GraceSeconds = 0.0;
			Params.bAssumeOverloadedLink = true;
		}
		if (::Verse::GPredictsNetBreakerDebugAssumeOverloadedLink >= 2)
		{
			Params.MaxFieldLagSeconds = 0.0;
		}
		return Params;
	}

	double FPredictsNetBreaker::GetBacklogDrainSeconds(const FNetBreakerSample& Sample)
	{
		if (Sample.DefinitionsBacklogBytes <= 0)
		{
			return 0.0;
		}
		return Sample.SendBytesPerSecond > 0.0 ? static_cast<double>(Sample.DefinitionsBacklogBytes) / Sample.SendBytesPerSecond : TNumericLimits<double>::Max();
	}

	double FNetRoundTripBaseline::GetLowestSeconds() const
	{
		return PreviousHalfLowestSeconds > 0.0 ? FMath::Min(PreviousHalfLowestSeconds, CurrentHalfLowestSeconds) : CurrentHalfLowestSeconds;
	}

	void FNetRoundTripBaseline::AddSample(double NowSeconds, double RoundTripSeconds, double PacketLossRatio, const FNetBreakerParams& Params)
	{
		if (RoundTripSeconds <= 0.0)
		{
			return;
		}
		const double HalfSeconds = 0.5 * Params.RoundTripWindowSeconds;
		if (CurrentHalfStartSeconds < 0.0)
		{
			CurrentHalfStartSeconds = NowSeconds;
			CurrentHalfLowestSeconds = RoundTripSeconds;
		}
		else if (NowSeconds - CurrentHalfStartSeconds >= HalfSeconds && PacketLossRatio < Params.BaselineHoldLossRatio)
		{
			PreviousHalfLowestSeconds = CurrentHalfLowestSeconds;
			CurrentHalfLowestSeconds = RoundTripSeconds;
			CurrentHalfStartSeconds = NowSeconds;
		}
		else
		{
			CurrentHalfLowestSeconds = FMath::Min(CurrentHalfLowestSeconds, RoundTripSeconds);
		}
	}

	void FNetRearmHealth::Reset(const FNetRoundTripBaseline& Baseline)
	{
		RoundTripBaseline = Baseline;
		HealthySeconds = 0.0;
		LastSampleSeconds = -1.0;
	}

	void FNetRearmHealth::AddSample(double NowSeconds, double RoundTripSeconds, double PacketLossRatio, bool bNetReady, const FNetBreakerParams& Params)
	{
		const double ElapsedSeconds = LastSampleSeconds >= 0.0 ? FMath::Clamp(NowSeconds - LastSampleSeconds, 0.0, Params.MaxSampleSeconds) : 0.0;
		LastSampleSeconds = NowSeconds;
		RoundTripBaseline.AddSample(NowSeconds, RoundTripSeconds, PacketLossRatio, Params);
		const double LowestSeconds = RoundTripBaseline.GetLowestSeconds();
		const bool bHealthy = PacketLossRatio < Params.RearmMaxLossRatio
			&& bNetReady
			&& (LowestSeconds <= 0.0 || RoundTripSeconds - LowestSeconds < Params.MaxRoundTripRiseSeconds);
		HealthySeconds = FMath::Clamp(HealthySeconds + (bHealthy ? ElapsedSeconds : -2.0 * ElapsedSeconds), 0.0, Params.RearmHealthySeconds);
	}

	void FPredictsNetBreaker::KeepWatching()
	{
		if (Phase == EPhase::Tripped)
		{
			Phase = EPhase::Armed;
			Level = 0.0;
			bHardLimitLatched |= bLastTripWasHardLimit;
		}
	}

	ENetBreakerResult FPredictsNetBreaker::AddSample(const FNetBreakerSample& Sample, const FNetBreakerParams& Params)
	{
		if (Phase == EPhase::Tripped)
		{
			return ENetBreakerResult::Idle;
		}

		RoundTripBaseline.AddSample(Sample.NowSeconds, Sample.RoundTripSeconds, Sample.PacketLossRatio, Params);

		// A player joining the connection sends its own initial sync, which isn't overload either.
		if (!Sample.bAllHadInitialSync)
		{
			Phase = EPhase::WaitForInitialSync;
			AllSyncedSinceSeconds = -1.0;
			Level = 0.0;
			return ENetBreakerResult::Idle;
		}

		const bool bOverHardLimit = Params.HardBacklogFraction > 0.0 && Sample.DefinitionsMaxEnqueuedBytes > 0
			&& static_cast<double>(Sample.DefinitionsBacklogBytes) >= Params.HardBacklogFraction * static_cast<double>(Sample.DefinitionsMaxEnqueuedBytes);
		bHardLimitLatched &= bOverHardLimit;
		const bool bAtHardLimit = bOverHardLimit && !bHardLimitLatched;

		switch (Phase)
		{
		case EPhase::WaitForInitialSync:
			if (AllSyncedSinceSeconds < 0.0)
			{
				AllSyncedSinceSeconds = Sample.NowSeconds;
			}
			if (Sample.DefinitionsBacklogBytes <= Params.MinBacklogBytes || Sample.NowSeconds - AllSyncedSinceSeconds >= Params.MaxInitialDrainSeconds)
			{
				Phase = EPhase::Grace;
				GraceEndSeconds = Sample.NowSeconds + Params.GraceSeconds;
			}
			return ENetBreakerResult::Idle;

		case EPhase::Grace:
			if (bAtHardLimit)
			{
				Phase = EPhase::Tripped;
				bLastTripWasHardLimit = true;
				return ENetBreakerResult::TrippedHardLimit;
			}
			if (Sample.NowSeconds < GraceEndSeconds)
			{
				return ENetBreakerResult::Idle;
			}
			Phase = EPhase::Armed;
			LastSampleSeconds = Sample.NowSeconds;
			return ENetBreakerResult::Healthy;

		case EPhase::Armed:
		case EPhase::Tripped:
			break;
		}

		const double ElapsedSeconds = FMath::Max(Sample.NowSeconds - LastSampleSeconds, 0.0);
		LastSampleSeconds = Sample.NowSeconds;

		if (bAtHardLimit)
		{
			Phase = EPhase::Tripped;
			bLastTripWasHardLimit = true;
			return ENetBreakerResult::TrippedHardLimit;
		}

		const bool bDefinitionsFallingBehind = Sample.DefinitionsBacklogBytes >= Params.MinBacklogBytes && GetBacklogDrainSeconds(Sample) >= Params.MaxBacklogDrainSeconds;
		const bool bFallingBehind = bDefinitionsFallingBehind || Sample.FieldLagSeconds >= Params.MaxFieldLagSeconds;
		const bool bRateAtFloor = Params.bAssumeOverloadedLink
			|| (Sample.SendBytesPerSecond > 0.0 && Sample.MinSendBytesPerSecond > 0.0 && Sample.SendBytesPerSecond <= Params.RateFloorFactor * Sample.MinSendBytesPerSecond);
		const double LowestRoundTripSeconds = GetLowestRoundTripSeconds();
		const bool bLinkQueues = Params.bAssumeOverloadedLink
			|| (Sample.bHasCongestionVerdict ? Sample.bCongested : (LowestRoundTripSeconds > 0.0 && Sample.RoundTripSeconds - LowestRoundTripSeconds >= Params.MaxRoundTripRiseSeconds));

		Level = FMath::Max(0.0, Level - ElapsedSeconds * Params.LeakRate);
		if (!bFallingBehind || !bRateAtFloor || !bLinkQueues)
		{
			return ENetBreakerResult::Healthy;
		}

		Level += FMath::Min(ElapsedSeconds, Params.MaxSampleSeconds);
		if (Level < Params.Capacity)
		{
			return ENetBreakerResult::Overloaded;
		}

		Phase = EPhase::Tripped;
		bLastTripWasHardLimit = false;
		return ENetBreakerResult::Tripped;
	}
}
