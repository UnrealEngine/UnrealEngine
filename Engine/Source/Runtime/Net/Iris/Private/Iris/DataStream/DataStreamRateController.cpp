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
	ConnectionMaxBytesPerSecond = 0.0f;
	BytesPerSecond = FMath::Clamp(Config.InitialBytesPerSecond, Config.MinBytesPerSecond, GetMaxBytesPerSecond());
	CreditBytes = 0.0;
	LastRefillSeconds = -1.0;
	LastDecreaseSeconds = -1.0;
	MinRoundTripTimeSeconds = 0.0f;
	PacketsDelivered = 0U;
	PacketsLost = 0U;
	bHeldBack = false;
}

void FDataStreamRateController::Refill(double NowSeconds, float RoundTripTimeSeconds)
{
	if (NowSeconds <= 0.0)
	{
		return;
	}
	NoteRoundTripTime(RoundTripTimeSeconds);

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

	const double HoldSeconds = FMath::Max(static_cast<double>(RoundTripTimeSeconds), MinRateChangeIntervalSeconds);
	const bool bRecentlyDecreased = LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < HoldSeconds;
	if (bHeldBack && !bRecentlyDecreased)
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
	return FMath::Max(Ceiling, Config.MinBytesPerSecond);
}

double FDataStreamRateController::GetMaxCreditBytes() const
{
	return FMath::Max(static_cast<double>(BytesPerSecond) * Config.BurstSeconds, MinBurstBytes);
}

void FDataStreamRateController::NoteRoundTripTime(float RoundTripTimeSeconds)
{
	if (RoundTripTimeSeconds > 0.0f && (MinRoundTripTimeSeconds <= 0.0f || RoundTripTimeSeconds < MinRoundTripTimeSeconds))
	{
		MinRoundTripTimeSeconds = RoundTripTimeSeconds;
	}
}

float FDataStreamRateController::GetDecreaseFactor(float RoundTripTimeSeconds, float PacketLossRatio) const
{
	const float LossSeverity = Config.SevereLossRatio > 0.0f ? FMath::Clamp(PacketLossRatio / Config.SevereLossRatio, 0.0f, 1.0f) : 1.0f;

	float DelaySeverity = 0.0f;
	if (MinRoundTripTimeSeconds > 0.0f && RoundTripTimeSeconds > MinRoundTripTimeSeconds)
	{
		const float Inflation = RoundTripTimeSeconds / MinRoundTripTimeSeconds;
		DelaySeverity = Config.SevereRoundTripInflation > 1.0f ? FMath::Clamp((Inflation - 1.0f) / (Config.SevereRoundTripInflation - 1.0f), 0.0f, 1.0f) : 1.0f;
	}

	return FMath::Lerp(Config.MildDecreaseFactor, Config.SevereDecreaseFactor, FMath::Max(LossSeverity, DelaySeverity));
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
	NoteRoundTripTime(RoundTripTimeSeconds);

	// Losses within one round trip of a decrease were most likely caused by the rate before it.
	const double HoldSeconds = FMath::Max(static_cast<double>(RoundTripTimeSeconds), MinRateChangeIntervalSeconds);
	if (LastDecreaseSeconds >= 0.0 && NowSeconds - LastDecreaseSeconds < HoldSeconds)
	{
		return;
	}
	LastDecreaseSeconds = NowSeconds;
	BytesPerSecond = FMath::Max(BytesPerSecond * GetDecreaseFactor(RoundTripTimeSeconds, PacketLossRatio), Config.MinBytesPerSecond);
}

}
