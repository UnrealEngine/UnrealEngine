// Copyright Epic Games, Inc. All Rights Reserved.

#include "Iris/DataStream/DataStreamRateController.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Net::Private
{

void FDataStreamRateController::Init(const FDataStreamRateControllerConfig& InConfig)
{
	Config = InConfig;
	Config.MinBytesPerSecond = FMath::Max(Config.MinBytesPerSecond, 1.0f);
	Config.MaxBytesPerSecond = FMath::Max(Config.MaxBytesPerSecond, 0.0f);
	Config.MildDecreaseFactor = FMath::Clamp(Config.MildDecreaseFactor, 0.0f, 1.0f);
	Config.SevereDecreaseFactor = FMath::Clamp(Config.SevereDecreaseFactor, 0.0f, Config.MildDecreaseFactor);
	Config.SevereDelayDecreaseFactor = FMath::Clamp(Config.SevereDelayDecreaseFactor, 0.0f, 1.0f);
	Config.CongestionRoundTripInflation = FMath::Max(Config.CongestionRoundTripInflation, 1.0f);
	Config.CongestionFrameTimeAllowance = FMath::Max(Config.CongestionFrameTimeAllowance, 0.0f);
	Config.SevereRoundTripInflation = FMath::Max(Config.SevereRoundTripInflation, Config.CongestionRoundTripInflation);
	ConnectionMaxBytesPerSecond = 0.0f;
	BytesPerSecond = FMath::Clamp(Config.InitialBytesPerSecond, GetMinBytesPerSecond(), GetMaxBytesPerSecond());
	CreditBytes = 0.0;
	LastRefillSeconds = -1.0;
	LastDecreaseSeconds = -1.0;
	SmoothedRoundTripTimeSeconds = 0.0f;
	bHasRoundTripSample = false;
	LastRoundTripSampleCount = 0U;
	LastRoundTripSeconds = -1.0;
	LowestRoundTripTimeSeconds[0] = -1.0f;
	LowestRoundTripTimeSeconds[1] = -1.0f;
	LowestRoundTripWindowStartSeconds = -1.0;
	LongestRefillIntervalSeconds[0] = 0.0f;
	LongestRefillIntervalSeconds[1] = 0.0f;
	RefillIntervalWindowStartSeconds = -1.0;
	bLostSinceWindowStart = false;
	PacketsDelivered = 0U;
	PacketsLost = 0U;
	bHeldBack = false;
}

void FDataStreamRateController::Refill(double NowSeconds, float RoundTripTimeSeconds, uint32 RoundTripSampleCount)
{
	if (NowSeconds <= 0.0)
	{
		return;
	}
	if (RoundTripSampleCount != LastRoundTripSampleCount)
	{
		LastRoundTripSampleCount = RoundTripSampleCount;
		NoteRoundTrip(NowSeconds, RoundTripTimeSeconds, RoundTripSampleCount);
	}

	if (LastRefillSeconds < 0.0)
	{
		LastRefillSeconds = NowSeconds;
		CreditBytes = GetMaxCreditBytes();
		return;
	}

	// A hitch earns at most one burst, so the group doesn't send seconds of data at once.
	const double ElapsedSeconds = FMath::Clamp(NowSeconds - LastRefillSeconds, 0.0, 1.0);
	if (ElapsedSeconds <= 0.0)
	{
		return;
	}
	LastRefillSeconds = NowSeconds;
	NoteRefillInterval(NowSeconds, ElapsedSeconds);

	const bool bRecentlyDecreased = LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < GetRateChangeIntervalSeconds(RoundTripTimeSeconds);
	if (bHeldBack && !bRecentlyDecreased && !IsCongested())
	{
		BytesPerSecond = FMath::Min(BytesPerSecond + static_cast<float>(Config.IncreaseBytesPerSecondPerSecond * ElapsedSeconds), GetMaxBytesPerSecond());
	}
	bHeldBack = false;

	CreditBytes = FMath::Min(CreditBytes + static_cast<double>(BytesPerSecond) * ElapsedSeconds, GetMaxCreditBytes());
}

void FDataStreamRateController::SetConnectionMaxBytesPerSecond(float InConnectionMaxBytesPerSecond)
{
	if (InConnectionMaxBytesPerSecond == ConnectionMaxBytesPerSecond)
	{
		return;
	}
	ConnectionMaxBytesPerSecond = FMath::Max(InConnectionMaxBytesPerSecond, 0.0f);
	BytesPerSecond = FMath::Min(BytesPerSecond, GetMaxBytesPerSecond());
}

float FDataStreamRateController::GetMaxBytesPerSecond() const
{
	const float Ceiling = Config.MaxBytesPerSecond > 0.0f ? Config.MaxBytesPerSecond : (ConnectionMaxBytesPerSecond > 0.0f ? ConnectionMaxBytesPerSecond : Config.InitialBytesPerSecond);
	return FMath::Max(Ceiling, 1.0f);
}

float FDataStreamRateController::GetMinBytesPerSecond() const
{
	return FMath::Min(Config.MinBytesPerSecond, GetMaxBytesPerSecond());
}

double FDataStreamRateController::GetMaxCreditBytes() const
{
	return FMath::Max(static_cast<double>(BytesPerSecond) * Config.BurstSeconds, MinBurstBytes);
}

double FDataStreamRateController::GetRateChangeIntervalSeconds(float RoundTripTimeSeconds) const
{
	const float RoundTrip = bHasRoundTripSample ? SmoothedRoundTripTimeSeconds : RoundTripTimeSeconds;
	return FMath::Max(static_cast<double>(RoundTrip), MinRateChangeIntervalSeconds);
}

void FDataStreamRateController::NoteRoundTrip(double NowSeconds, float SmoothedSeconds, uint32 SampleCount)
{
	if (SmoothedSeconds < 0.0f)
	{
		return;
	}
	SmoothedRoundTripTimeSeconds = SmoothedSeconds;
	bHasRoundTripSample = true;

	// Until then the smoothed round trip time still leans on its first sample, which jitter makes as likely a low as not.
	if (SampleCount < BaselineSettleSamples)
	{
		return;
	}

	// The lowest of two half windows, so the baseline always covers between half a window and a whole one of the latest samples.
	const double HalfWindowSeconds = FMath::Max(static_cast<double>(Config.RoundTripBaselineSeconds) * 0.5, MinRateChangeIntervalSeconds);
	const bool bSampledLastWindow = LastRoundTripSeconds >= 0.0 && NowSeconds - LastRoundTripSeconds < 2.0 * HalfWindowSeconds;
	LastRoundTripSeconds = NowSeconds;
	if (LowestRoundTripWindowStartSeconds < 0.0 || NowSeconds - LowestRoundTripWindowStartSeconds >= HalfWindowSeconds)
	{
		// A longer route raises the baseline, a queue that stays full doesn't: only a standing queue loses packets.
		// After a whole window without a measurement the old lowest says nothing about the route now.
		LowestRoundTripTimeSeconds[1] = !bSampledLastWindow ? -1.0f
			: (bLostSinceWindowStart && LowestRoundTripTimeSeconds[0] >= 0.0f ? GetBaselineRoundTripTimeSeconds() : LowestRoundTripTimeSeconds[0]);
		LowestRoundTripTimeSeconds[0] = SmoothedRoundTripTimeSeconds;
		LowestRoundTripWindowStartSeconds = NowSeconds;
		bLostSinceWindowStart = false;
	}
	else
	{
		LowestRoundTripTimeSeconds[0] = FMath::Min(LowestRoundTripTimeSeconds[0], SmoothedRoundTripTimeSeconds);
	}

	ApplySevereDelayDecrease(NowSeconds);
}

void FDataStreamRateController::NoteRefillInterval(double NowSeconds, double IntervalSeconds)
{
	if (RefillIntervalWindowStartSeconds < 0.0 || NowSeconds - RefillIntervalWindowStartSeconds >= RefillIntervalHalfWindowSeconds)
	{
		LongestRefillIntervalSeconds[1] = LongestRefillIntervalSeconds[0];
		LongestRefillIntervalSeconds[0] = static_cast<float>(IntervalSeconds);
		RefillIntervalWindowStartSeconds = NowSeconds;
	}
	else
	{
		LongestRefillIntervalSeconds[0] = FMath::Max(LongestRefillIntervalSeconds[0], static_cast<float>(IntervalSeconds));
	}
}

float FDataStreamRateController::GetFrameTimeAllowanceSeconds() const
{
	return Config.CongestionFrameTimeAllowance * FMath::Max(LongestRefillIntervalSeconds[0], LongestRefillIntervalSeconds[1]);
}

float FDataStreamRateController::GetQueuedRoundTripTimeSeconds() const
{
	return SmoothedRoundTripTimeSeconds - GetFrameTimeAllowanceSeconds();
}

float FDataStreamRateController::GetBaselineRoundTripTimeSeconds() const
{
	const float Current = LowestRoundTripTimeSeconds[0];
	const float Previous = LowestRoundTripTimeSeconds[1];
	if (Current < 0.0f)
	{
		return 0.0f;
	}
	return Previous < 0.0f ? Current : FMath::Min(Current, Previous);
}

bool FDataStreamRateController::IsCongested() const
{
	if (!bHasRoundTripSample || LowestRoundTripTimeSeconds[0] < 0.0f)
	{
		return false;
	}
	const float Baseline = GetBaselineRoundTripTimeSeconds();
	const float QueuedRoundTrip = GetQueuedRoundTripTimeSeconds();
	if (QueuedRoundTrip - Baseline < Config.MinCongestionDelaySeconds)
	{
		return false;
	}
	return Baseline <= 0.0f || QueuedRoundTrip >= Baseline * Config.CongestionRoundTripInflation;
}

float FDataStreamRateController::GetCongestionSeverity() const
{
	if (!IsCongested())
	{
		return 0.0f;
	}
	const float Baseline = GetBaselineRoundTripTimeSeconds();
	if (Baseline <= 0.0f || Config.SevereRoundTripInflation <= Config.CongestionRoundTripInflation)
	{
		return 1.0f;
	}
	const float Inflation = GetQueuedRoundTripTimeSeconds() / Baseline;
	return FMath::Clamp((Inflation - Config.CongestionRoundTripInflation) / (Config.SevereRoundTripInflation - Config.CongestionRoundTripInflation), 0.0f, 1.0f);
}

float FDataStreamRateController::GetDecreaseFactor(float PacketLossRatio) const
{
	const float LossSeverity = Config.SevereLossRatio > 0.0f ? FMath::Clamp(PacketLossRatio / Config.SevereLossRatio, 0.0f, 1.0f) : 1.0f;
	return FMath::Lerp(Config.MildDecreaseFactor, Config.SevereDecreaseFactor, FMath::Max(LossSeverity, GetCongestionSeverity()));
}

void FDataStreamRateController::ApplySevereDelayDecrease(double NowSeconds)
{
	if (Config.SevereDelayDecreaseFactor >= 1.0f || GetCongestionSeverity() < 1.0f)
	{
		return;
	}
	if (LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < GetRateChangeIntervalSeconds(0.0f))
	{
		return;
	}
	LastDecreaseSeconds = NowSeconds;
	BytesPerSecond = FMath::Max(BytesPerSecond * Config.SevereDelayDecreaseFactor, GetMinBytesPerSecond());
}

uint32 FDataStreamRateController::GetCreditBits() const
{
	return CreditBytes > 0.0 ? static_cast<uint32>(CreditBytes * 8.0) : 0U;
}

uint32 FDataStreamRateController::GetCreditBytes() const
{
	return CreditBytes > 0.0 ? static_cast<uint32>(CreditBytes) : 0U;
}

void FDataStreamRateController::Spend(uint32 Bits)
{
	CreditBytes -= Bits / 8.0;
}

void FDataStreamRateController::OnPacketDelivered()
{
	++PacketsDelivered;
}

void FDataStreamRateController::OnPacketLost(double NowSeconds, float RoundTripTimeSeconds, float PacketLossRatio)
{
	++PacketsLost;
	bLostSinceWindowStart = true;

	// Losses within one round trip of a decrease were most likely caused by the rate before it.
	if (LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < GetRateChangeIntervalSeconds(RoundTripTimeSeconds))
	{
		return;
	}
	LastDecreaseSeconds = NowSeconds;
	BytesPerSecond = FMath::Max(BytesPerSecond * GetDecreaseFactor(PacketLossRatio), GetMinBytesPerSecond());
}

}
