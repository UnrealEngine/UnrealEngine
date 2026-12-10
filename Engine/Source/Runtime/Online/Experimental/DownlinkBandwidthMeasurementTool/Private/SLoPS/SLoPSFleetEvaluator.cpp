// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLoPS/SLoPSFleetEvaluator.h"




void FSLoPSFleetEvaluator::Reset(const FSLoPSStreamParams& FleetParams, const FSLoPSLimits& Limits)
{
	const FSLoPSConfig& Config = Limits.GetConfig();
	FleetId = FleetParams.FleetId;
	// The rate the sender sends, which can be below the requested rate above the cap
	RateBytesPerSecond = FleetParams.EffectiveRateBytesPerSecond;
	StreamBytes = FleetParams.GetStreamBytes();
	StreamsPerFleet = Config.StreamsPerFleet;
	VerdictThreshold = Limits.GetVerdictThreshold();
	MaxAttempts = 2 * StreamsPerFleet;
	StreamLossAbort = Config.StreamLossAbort;
	ModerateLoss = Config.ModerateLoss;
	MaxModerateLossStreams = Config.MaxModerateLossStreams;

	NumAttempts = 0;
	NumIncreasing = 0;
	NumNonIncreasing = 0;
	NumDiscarded = 0;
	NumModerateLoss = 0;
	bAbortForLoss = false;
}

void FSLoPSFleetEvaluator::AddStream(const FSLoPSTrendResult& Result)
{
	++NumAttempts;

	// Loss counts for every stream, including discarded ones
	if (Result.LossRate > StreamLossAbort)
	{
		bAbortForLoss = true;
	}
	else if (Result.LossRate > ModerateLoss && ++NumModerateLoss > MaxModerateLossStreams)
	{
		bAbortForLoss = true;
	}

	switch (Result.Trend)
	{
	case ESLoPSStreamTrend::Increasing:    ++NumIncreasing; break;
	case ESLoPSStreamTrend::NonIncreasing: ++NumNonIncreasing; break;
	case ESLoPSStreamTrend::Discarded:     ++NumDiscarded; break;
	}
}

TOptional<ESLoPSFleetVerdict> FSLoPSFleetEvaluator::GetVerdict() const
{
	if (bAbortForLoss)
	{
		return ESLoPSFleetVerdict::AbortedLoss;
	}

	// Discarded streams do not count toward N
	if (NumIncreasing + NumNonIncreasing >= StreamsPerFleet)
	{
		if (NumIncreasing >= VerdictThreshold)
		{
			return ESLoPSFleetVerdict::RateAbove;
		}
		if (NumNonIncreasing >= VerdictThreshold)
		{
			return ESLoPSFleetVerdict::RateBelow;
		}
		return ESLoPSFleetVerdict::GreyRegion;
	}

	if (NumAttempts >= MaxAttempts)
	{
		return ESLoPSFleetVerdict::Inconclusive;
	}
	return {};
}

int32 FSLoPSFleetEvaluator::GetStreamsNeeded() const
{
	if (GetVerdict().IsSet())
	{
		return 0;
	}
	const int32 ValidStillNeeded = StreamsPerFleet - (NumIncreasing + NumNonIncreasing);
	return FMath::Min(ValidStillNeeded, MaxAttempts - NumAttempts);
}
