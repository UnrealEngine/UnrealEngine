// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Net::Private
{

struct FDataStreamRateControllerConfig
{
	float InitialBytesPerSecond = 65536.0f;
	/** The floor, kept under the ceiling. */
	float MinBytesPerSecond = 32768.0f;
	/** The ceiling; 0 uses the connection's rate limit, and the starting rate while that isn't known. */
	float MaxBytesPerSecond = 0.0f;
	/** How fast the rate rises while the rate group wants to send more than its credit allows. */
	float IncreaseBytesPerSecondPerSecond = 65536.0f;
	/** The rate is multiplied by this on a packet loss while the connection shows no sign of congestion: a loss its queue didn't cause. */
	float MildDecreaseFactor = 0.97f;
	/** The rate is multiplied by this on a packet loss once the loss ratio or the round trip inflation reaches its severe level. */
	float SevereDecreaseFactor = 0.5f;
	/** Connection packet loss ratio, 0 to 1, at which a loss gets the severe decrease even without round trip inflation. */
	float SevereLossRatio = 1.0f;
	/** The connection's smoothed round trip time, as a multiple of its recent lowest, at which it counts as congested: the rate stops rising, and a loss lowers it by more than MildDecreaseFactor. */
	float CongestionRoundTripInflation = 1.5f;
	/** The connection's smoothed round trip time, as a multiple of its recent lowest, at which a loss gets the severe decrease. */
	float SevereRoundTripInflation = 2.0f;
	/** Least rise of the smoothed round trip time over its recent lowest that counts as congestion, so a short round trip's jitter doesn't. */
	float MinCongestionDelaySeconds = 0.02f;
	/**
	 * Multiples of the longest recent interval between refills that the smoothed round trip time may also rise without counting as congestion.
	 * An acknowledgement waits for the next frame on both ends, so longer frames lengthen the round trip without any queue on the route.
	 */
	float CongestionFrameTimeAllowance = 2.0f;
	/** How long a lowest smoothed round trip time stays the baseline congestion is measured against, so a longer route sets a new one. While packets are lost the baseline keeps its lowest. */
	float RoundTripBaselineSeconds = 10.0f;
	/** The rate is multiplied by this once per round trip while the round trip inflation is at its severe level, lost packets or not. 1 leaves it to the losses. */
	float SevereDelayDecreaseFactor = 0.7f;
	/** The most credit the rate group can save while it has nothing to send, in seconds of its rate. */
	float BurstSeconds = 0.1f;
};

/**
 * The send rate of an independent data stream rate group: credit earned at the current rate, spent by what the group writes.
 * Additive increase while the group is held back by its credit and the connection isn't congested. Multiplicative decrease on packet loss,
 * at most once per round trip, by a factor that goes from mild to severe as the connection's packet loss and congestion grow.
 * Congestion is the connection's smoothed round trip time rising above its recent lowest by more than frame time explains: a queue filling up somewhere on the route.
 * Loss without it, on a lossy or jittery link, only gets the mild decrease.
 *
 * TEMP: independent bandwidth is an experiment for Verse <predicts> (SOL-10438), not the intended design for data stream rate control. Rate groups
 * are expected to get settings of their own and to work with the connection's congestion control rather than run a controller each.
 */
class FDataStreamRateController
{
public:
	void Init(const FDataStreamRateControllerConfig& InConfig);

	/**
	 * Adds the credit earned since the last refill, and raises the rate if the group wanted to send more than it could since then.
	 * RoundTripTimeSeconds is the connection's, smoothed over its acknowledged packets; RoundTripSampleCount counts those acknowledgements,
	 * so a refill that saw new ones takes the round trip time as a new measurement.
	 */
	void Refill(double NowSeconds, float RoundTripTimeSeconds, uint32 RoundTripSampleCount);

	/** The connection's configured rate limit in bytes per second, 0 if unknown. */
	void SetConnectionMaxBytesPerSecond(float InConnectionMaxBytesPerSecond);
	float GetMaxBytesPerSecond() const;
	float GetMinBytesPerSecond() const;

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
	float GetDecreaseFactor(float PacketLossRatio) const;

	/** The connection's smoothed round trip time is far enough above its recent lowest to show a queue building up. */
	bool IsCongested() const;

	/** 0 until the connection has measured one. */
	float GetSmoothedRoundTripTimeSeconds() const { return SmoothedRoundTripTimeSeconds; }
	/** The recent lowest smoothed round trip time, 0 until there is one. */
	float GetBaselineRoundTripTimeSeconds() const;
	/** How much of the smoothed round trip time's rise over its baseline is put down to frame time instead of a queue. */
	float GetFrameTimeAllowanceSeconds() const;

	uint32 GetPacketsDelivered() const { return PacketsDelivered; }
	uint32 GetPacketsLost() const { return PacketsLost; }

private:
	double GetMaxCreditBytes() const;
	double GetRateChangeIntervalSeconds(float RoundTripTimeSeconds) const;
	void NoteRoundTrip(double NowSeconds, float SmoothedSeconds, uint32 SampleCount);
	void NoteRefillInterval(double NowSeconds, double IntervalSeconds);
	/** The smoothed round trip time less the frame time allowance: what a queue on the route may account for. */
	float GetQueuedRoundTripTimeSeconds() const;
	/** 0 below congestion, rising to 1 at SevereRoundTripInflation. */
	float GetCongestionSeverity() const;
	void ApplySevereDelayDecrease(double NowSeconds);

	/** Credit a rate group can always save, so one record of a slow group isn't held back forever. */
	static constexpr double MinBurstBytes = 256.0;
	/** Shortest wait between two decreases, and after a decrease before increasing, when the round trip time is unknown or shorter. */
	static constexpr double MinRateChangeIntervalSeconds = 0.1;
	/** Acknowledgements before the connection's smoothed round trip time counts toward the baseline: its first sample's weight in it has then fallen under 5%. */
	static constexpr uint32 BaselineSettleSamples = 24U;
	/** Half of the window the longest refill interval is kept over. */
	static constexpr double RefillIntervalHalfWindowSeconds = 1.0;

	FDataStreamRateControllerConfig Config;
	float BytesPerSecond = 0.0f;
	float ConnectionMaxBytesPerSecond = 0.0f;
	double CreditBytes = 0.0;
	double LastRefillSeconds = -1.0;
	double LastDecreaseSeconds = -1.0;
	float SmoothedRoundTripTimeSeconds = 0.0f;
	bool bHasRoundTripSample = false;
	uint32 LastRoundTripSampleCount = 0U;
	double LastRoundTripSeconds = -1.0;
	/** The lowest smoothed round trip time of the current half of the baseline window and of the one before, negative for none. */
	float LowestRoundTripTimeSeconds[2] = {-1.0f, -1.0f};
	double LowestRoundTripWindowStartSeconds = -1.0;
	/** The longest refill interval of the current half window and of the one before. */
	float LongestRefillIntervalSeconds[2] = {0.0f, 0.0f};
	double RefillIntervalWindowStartSeconds = -1.0;
	/** A packet of the group was lost since the current half of the baseline window began: the baseline then keeps its lowest instead of rising. */
	bool bLostSinceWindowStart = false;
	uint32 PacketsDelivered = 0U;
	uint32 PacketsLost = 0U;
	bool bHeldBack = false;
};

}
