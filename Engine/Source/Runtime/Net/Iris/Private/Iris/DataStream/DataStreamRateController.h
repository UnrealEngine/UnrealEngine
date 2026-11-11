// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Net::Private
{

struct FDataStreamRateControllerConfig
{
	float InitialBytesPerSecond = 65536.0f;
	float MinBytesPerSecond = 8192.0f;
	/** The ceiling; 0 uses the connection's rate limit, and the starting rate while that isn't known. */
	float MaxBytesPerSecond = 0.0f;
	/** How fast the rate rises while the rate group wants to send more than its credit allows. */
	float IncreaseBytesPerSecondPerSecond = 16384.0f;
	/** The rate is multiplied by this on a packet loss while the connection shows no sign of congestion. */
	float MildDecreaseFactor = 0.9f;
	/** The rate is multiplied by this on a packet loss once the loss ratio or the round trip inflation reaches its severe level. */
	float SevereDecreaseFactor = 0.5f;
	/** Connection packet loss ratio, 0 to 1, at which a loss gets the severe decrease. */
	float SevereLossRatio = 0.1f;
	/** Round trip time as a multiple of the lowest one seen, at which a loss gets the severe decrease. */
	float SevereRoundTripInflation = 2.0f;
	/** The most credit the rate group can save while it has nothing to send, in seconds of its rate. */
	float BurstSeconds = 0.1f;
};

/**
 * The send rate of an independent data stream rate group: credit earned at the current rate, spent by what the group writes.
 * Additive increase while the group is held back by its credit. Multiplicative decrease on packet loss, at most once per round trip,
 * by a factor that goes from mild to severe as the connection's packet loss and round trip inflation grow.
 *
 * TEMP: independent bandwidth is an experiment for Verse <predicts> (SOL-10438), not the intended design for data stream rate control. Rate groups
 * are expected to get settings of their own and to work with the connection's congestion control rather than run a controller each.
 */
class FDataStreamRateController
{
public:
	void Init(const FDataStreamRateControllerConfig& InConfig);

	/** Adds the credit earned since the last refill, and raises the rate if the group wanted to send more than it could since then. */
	void Refill(double NowSeconds, float RoundTripTimeSeconds);

	/** The connection's configured rate limit in bytes per second, 0 if unknown. */
	void SetConnectionMaxBytesPerSecond(float InConnectionMaxBytesPerSecond);
	float GetMaxBytesPerSecond() const;

	uint32 GetCreditBits() const;
	uint32 GetCreditBytes() const;
	float GetBytesPerSecond() const { return BytesPerSecond; }

	/** Can take the credit below zero, a debt later refills pay back before the group writes again. */
	void Spend(uint32 Bits);

	/** The group had more to write than its credit allowed. */
	void NoteHeldBack() { bHeldBack = true; }

	void OnPacketDelivered();
	/** PacketLossRatio is the connection's recent loss ratio, 0 to 1. */
	void OnPacketLost(double NowSeconds, float RoundTripTimeSeconds, float PacketLossRatio);

	/** The factor the rate would be multiplied by on a packet loss now. */
	float GetDecreaseFactor(float RoundTripTimeSeconds, float PacketLossRatio) const;

	uint32 GetPacketsDelivered() const { return PacketsDelivered; }
	uint32 GetPacketsLost() const { return PacketsLost; }

private:
	double GetMaxCreditBytes() const;
	void NoteRoundTripTime(float RoundTripTimeSeconds);

	/** Credit a rate group can always save, so one record of a slow group isn't held back forever. */
	static constexpr double MinBurstBytes = 256.0;
	/** Shortest wait between two decreases, and after a decrease before increasing, when the round trip time is unknown or shorter. */
	static constexpr double MinRateChangeIntervalSeconds = 0.1;

	FDataStreamRateControllerConfig Config;
	float BytesPerSecond = 0.0f;
	float ConnectionMaxBytesPerSecond = 0.0f;
	double CreditBytes = 0.0;
	double LastRefillSeconds = -1.0;
	double LastDecreaseSeconds = -1.0;
	/** Lowest round trip time seen, 0 until one is known: the baseline round trip inflation is measured against. */
	float MinRoundTripTimeSeconds = 0.0f;
	uint32 PacketsDelivered = 0U;
	uint32 PacketsLost = 0U;
	bool bHeldBack = false;
};

}
