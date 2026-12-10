// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	Config.DelayDecreaseStep = FMath::Clamp(Config.DelayDecreaseStep, 0.0f, 1.0f);
	Config.DelaySustainSeconds = FMath::Clamp(Config.DelaySustainSeconds, 0.0f, FMath::Max(Config.RoundTripBaselineSeconds * MaxDelaySustainBaselineShare, 0.0f));
	Config.LossSustainSeconds = FMath::Clamp(Config.LossSustainSeconds, 0.0f, MaxLossSustainSeconds);
	Config.BackgroundLossRatio = FMath::Clamp(Config.BackgroundLossRatio, 0.0f, 1.0f);
	Config.CongestionRoundTripInflation = FMath::Max(Config.CongestionRoundTripInflation, 1.0f);
	Config.CongestionFrameTimeAllowance = FMath::Max(Config.CongestionFrameTimeAllowance, 0.0f);
	Config.SevereRoundTripInflation = FMath::Max(Config.SevereRoundTripInflation, Config.CongestionRoundTripInflation);
	ConnectionMaxBytesPerSecond = 0.0f;
	BytesPerSecond = FMath::Clamp(Config.InitialBytesPerSecond, GetMinBytesPerSecond(), GetMaxBytesPerSecond());
	CreditBytes = 0.0;
	LastRefillSeconds = -1.0;
	LastRefillRealTimeSeconds = 0.0;
	LastDecreaseSeconds = -1.0;
	LastDelayDecreaseSeconds = -1.0;
	SmoothedRoundTripTimeSeconds = 0.0f;
	bHasRoundTripSample = false;
	LastRoundTripSampleCount = 0U;
	LastRoundTripSeconds = -1.0;
	LowestRoundTripTimeSeconds[0] = -1.0f;
	LowestRoundTripTimeSeconds[1] = -1.0f;
	LowestRoundTripWindowStartSeconds = -1.0;
	LowestSustainRoundTripTimeSeconds[0] = -1.0f;
	LowestSustainRoundTripTimeSeconds[1] = -1.0f;
	SustainWindowStartSeconds = -1.0;
	LongestRefillIntervalSeconds[0] = 0.0f;
	LongestRefillIntervalSeconds[1] = 0.0f;
	RefillIntervalWindowStartSeconds = -1.0;
	LossFrames.Reset();
	LossWindowDelivered = 0U;
	LossWindowLost = 0U;
	bLostSinceWindowStart = false;
	PacketsDelivered = 0U;
	PacketsLost = 0U;
	bHeldBack = false;
}

void FDataStreamRateController::Refill(double NowSeconds, double RealTimeSeconds, float RoundTripTimeSeconds, uint32 RoundTripSampleCount)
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
		LastRefillRealTimeSeconds = RealTimeSeconds;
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
	NoteLossFrame(NowSeconds);
	// The round trip time is measured on the wall clock, so the frame time it may include is too.
	const bool bHasRealTime = RealTimeSeconds > 0.0 && LastRefillRealTimeSeconds > 0.0;
	const double IntervalSeconds = bHasRealTime ? FMath::Clamp(RealTimeSeconds - LastRefillRealTimeSeconds, 0.0, 1.0) : ElapsedSeconds;
	LastRefillRealTimeSeconds = RealTimeSeconds;
	NoteRefillInterval(NowSeconds, IntervalSeconds);

	const bool bRecentlyDecreased = LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < GetRateChangeIntervalSeconds(RoundTripTimeSeconds);
	if (bHeldBack && !bRecentlyDecreased)
	{
		const float Headroom = 1.0f - FMath::Max(GetCongestionSeverity(), GetLossSeverity());
		BytesPerSecond = FMath::Min(BytesPerSecond + static_cast<float>(Config.IncreaseBytesPerSecondPerSecond * ElapsedSeconds) * Headroom, GetMaxBytesPerSecond());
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
	NoteSustainedRoundTrip(NowSeconds);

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

	ApplyDelayDecrease(NowSeconds);
}

void FDataStreamRateController::NoteSustainedRoundTrip(double NowSeconds)
{
	const double WindowSeconds = static_cast<double>(Config.DelaySustainSeconds);
	if (WindowSeconds <= 0.0)
	{
		return;
	}
	if (SustainWindowStartSeconds < 0.0 || NowSeconds - SustainWindowStartSeconds >= WindowSeconds)
	{
		// The previous window only counts when it ran up to this one, so the sustained value always spans a whole window of samples.
		const bool bContiguous = SustainWindowStartSeconds >= 0.0 && NowSeconds - SustainWindowStartSeconds < 2.0 * WindowSeconds;
		LowestSustainRoundTripTimeSeconds[1] = bContiguous ? LowestSustainRoundTripTimeSeconds[0] : -1.0f;
		LowestSustainRoundTripTimeSeconds[0] = SmoothedRoundTripTimeSeconds;
		SustainWindowStartSeconds = NowSeconds;
	}
	else
	{
		LowestSustainRoundTripTimeSeconds[0] = FMath::Min(LowestSustainRoundTripTimeSeconds[0], SmoothedRoundTripTimeSeconds);
	}
}

float FDataStreamRateController::GetSustainedRoundTripTimeSeconds() const
{
	if (Config.DelaySustainSeconds <= 0.0f)
	{
		return bHasRoundTripSample ? SmoothedRoundTripTimeSeconds : -1.0f;
	}
	if (LowestSustainRoundTripTimeSeconds[1] < 0.0f)
	{
		return -1.0f;
	}
	return FMath::Min(LowestSustainRoundTripTimeSeconds[0], LowestSustainRoundTripTimeSeconds[1]);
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

void FDataStreamRateController::NoteLossFrame(double NowSeconds)
{
	if (Config.LossSustainSeconds <= 0.0f)
	{
		return;
	}
	const double WindowStartSeconds = NowSeconds - static_cast<double>(Config.LossSustainSeconds);
	while (!LossFrames.IsEmpty() && LossFrames.Peek().StartSeconds < WindowStartSeconds)
	{
		const FLossFrame& Oldest = LossFrames.Peek();
		LossWindowDelivered -= Oldest.Delivered;
		LossWindowLost -= Oldest.Lost;
		LossFrames.Pop();
	}
	if (LossFrames.IsEmpty() || LossFrames.PeekAtOffset(LossFrames.Count() - 1U).StartSeconds < NowSeconds)
	{
		LossFrames.EnqueueDefaulted_GetRef().StartSeconds = NowSeconds;
	}
}

void FDataStreamRateController::NoteDeliveryStatus(double NowSeconds, bool bLost)
{
	if (Config.LossSustainSeconds <= 0.0f)
	{
		return;
	}
	if (LossFrames.IsEmpty())
	{
		NoteLossFrame(NowSeconds);
	}
	FLossFrame& Frame = LossFrames.PokeAtOffset(LossFrames.Count() - 1U);
	if (bLost)
	{
		++Frame.Lost;
		++LossWindowLost;
	}
	else
	{
		++Frame.Delivered;
		++LossWindowDelivered;
	}
}

float FDataStreamRateController::GetSustainedLossRatio() const
{
	if (LossWindowLost == 0U || LossWindowLost + LossWindowDelivered < MinSustainedLossOutcomes)
	{
		return 0.0f;
	}
	const double Total = static_cast<double>(LossWindowLost) + static_cast<double>(LossWindowDelivered);
	const double Ratio = static_cast<double>(LossWindowLost) / Total;
	const double ZSquared = LossConfidenceZ * LossConfidenceZ;
	const double Center = Ratio + ZSquared / (2.0 * Total);
	const double Margin = LossConfidenceZ * FMath::Sqrt(Ratio * (1.0 - Ratio) / Total + ZSquared / (4.0 * Total * Total));
	return static_cast<float>(FMath::Max((Center - Margin) / (1.0 + ZSquared / Total), 0.0));
}

float FDataStreamRateController::GetFrameTimeAllowanceSeconds() const
{
	return Config.CongestionFrameTimeAllowance * FMath::Max(LongestRefillIntervalSeconds[0], LongestRefillIntervalSeconds[1]);
}

float FDataStreamRateController::GetQueuedRoundTripTimeSeconds() const
{
	return GetSustainedRoundTripTimeSeconds() - GetFrameTimeAllowanceSeconds();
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
	if (!bHasRoundTripSample || LowestRoundTripTimeSeconds[0] < 0.0f || GetSustainedRoundTripTimeSeconds() < 0.0f)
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

float FDataStreamRateController::GetLossSeverity() const
{
	const float SustainedLossRatio = GetSustainedLossRatio();
	if (SustainedLossRatio <= Config.BackgroundLossRatio)
	{
		return 0.0f;
	}
	if (Config.SevereLossRatio <= Config.BackgroundLossRatio)
	{
		return 1.0f;
	}
	return FMath::Clamp((SustainedLossRatio - Config.BackgroundLossRatio) / (Config.SevereLossRatio - Config.BackgroundLossRatio), 0.0f, 1.0f);
}

float FDataStreamRateController::GetDecreaseFactor() const
{
	return FMath::Lerp(Config.MildDecreaseFactor, Config.SevereDecreaseFactor, FMath::Max(GetLossSeverity(), GetCongestionSeverity()));
}

void FDataStreamRateController::ApplyDelayDecrease(double NowSeconds)
{
	const float Severity = GetCongestionSeverity();
	if (Config.DelayDecreaseStep <= 0.0f || Severity <= 0.0f)
	{
		return;
	}
	// Spaced on its own clock so the rise keeps working alongside it, and held off for a round trip after a loss decrease, which already answered the same queue.
	const double IntervalSeconds = GetRateChangeIntervalSeconds(0.0f);
	if ((LastDelayDecreaseSeconds >= 0.0 && NowSeconds - LastDelayDecreaseSeconds < IntervalSeconds) || (LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < IntervalSeconds))
	{
		return;
	}
	LastDelayDecreaseSeconds = NowSeconds;
	const float Floor = GetMinBytesPerSecond();
	BytesPerSecond = FMath::Max(BytesPerSecond - Severity * Config.DelayDecreaseStep * (BytesPerSecond - Floor), Floor);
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

void FDataStreamRateController::OnPacketDelivered(double NowSeconds)
{
	++PacketsDelivered;
	NoteDeliveryStatus(NowSeconds, false);
}

void FDataStreamRateController::OnPacketLost(double NowSeconds, float RoundTripTimeSeconds)
{
	++PacketsLost;
	bLostSinceWindowStart = true;
	NoteDeliveryStatus(NowSeconds, true);

	// Losses within one round trip of a decrease were most likely caused by the rate before it.
	if (LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < GetRateChangeIntervalSeconds(RoundTripTimeSeconds))
	{
		return;
	}
	LastDecreaseSeconds = NowSeconds;
	BytesPerSecond = FMath::Max(BytesPerSecond * GetDecreaseFactor(), GetMinBytesPerSecond());
}

}
