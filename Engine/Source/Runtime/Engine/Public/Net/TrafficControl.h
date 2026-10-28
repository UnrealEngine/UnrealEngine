// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Includes
#include "CoreMinimal.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Timespan.h"
#include "Net/Core/Connection/ConnectionHandle.h"
#include "Net/Core/Misc/ResizableCircularQueue.h"
#include "Net/Util/SequenceNumber.h"
#include "EngineLogs.h"
#include "UObject/CoreNet.h"
#include "UObject/NameTypes.h"

#ifndef EXPLICIT_TESTS_TARGET
#define EXPLICIT_TESTS_TARGET 0
#endif

struct FAckSample;
struct FSeqSample;
class FNetworkTrafficAnalyzer;
class FNetworkCongestionControl;

struct FSeqSample
{
	double Timestamp;
	int32 Seq;
	int32 PacketSize;
};

struct FAckSample
{
	double Timestamp;
	int32 Ack;
};

/**
 * A Network traffic analyzer that keeps track of useful information
 * including the RTT and uplink bandwidth of the latest received packet
 * to help the congestion control module work. It uses seq and
 * ack mechanism to track packet and use timestamp and packet size to
 * calculate RTT and bandwidth.
 */
class FNetworkTrafficAnalyzer
{
public:
	ENGINE_API FNetworkTrafficAnalyzer(FNetworkCongestionControl* InTrafficControlModule);

	ENGINE_API void OnAck(const FAckSample& AckSample);
	ENGINE_API void OnSend(const FSeqSample& SeqSample);

	double GetLatestRTT() const { return LatestRTT; }
	uint32 GetBytesInFlight() const { return BytesInFlight; }
	uint32 GetPacketsInFlight() const { return (uint32)OutPacketRecords.Count(); }

private:
	FNetworkCongestionControl* TrafficControlModule;

	/**
	 * Circular queue that keeps track of useful data of all unacked packets.
	 * Invariant:
	 * The tail of the circular queue is the first unacked packet
	 * whose packet id is OutAckedSeq + 1. The head of the circular
	 * queue is the latest sent packet whose id is equal to OutSeq.
	 */
	TResizableCircularQueue<FSeqSample> OutPacketRecords;

	using SeqT = TSequenceNumber<8, uint8>;

	double LatestUplinkBandwidth;
	double LatestRTT;
	SeqT OutSeq;					// The seq number of last sent packet.
	SeqT OutAckedSeq;				// The seq number of last acked packet.
	// Number of unacked bytes which is the sum of all packet size in the OutPacketRecords.
	uint32 BytesInFlight;
	bool bInitialized;				// Whether the first packet has been sent.
};

/**
 *  One implementation of network traffic control based on the unacked bytes in flight
 *  and the estimated uplink bandwidth and propagation round-trip time. The idea is to
 *  keep the bytes in flight under the BDP(bandwidth round trip time product).
 */
class FNetworkCongestionControl
{
public:
	ENGINE_API FNetworkCongestionControl(double ConfiguredNetSpeed, uint32 MaxPackets);

	ENGINE_API void OnAck(const FAckSample& AckSample);
	ENGINE_API bool IsReadyToSend(double Timestamp) const;
	ENGINE_API void OnSend(const FSeqSample& SeqSample);

private:
	FNetworkTrafficAnalyzer Analyzer;

	double MinRTT;									// Estimated propagation round-trip time in s.
	double NetSpeed;								// Configured uplink bandwidth in bytes/sec.
	uint32 MaxPacketsAllowedInFlight;				// Max allowed packets in flight, typically the HistorySize of TSequenceHistory.

private:
	void UpdateMinRTT(double Timestamp);
	double GetMinRTT() const;
	double GetCongestionWindow() const;
};

namespace UE::Net
{
	/**
	 * Type-safe packet identifier. Internally uint64 but supports construction from int32 for interfacing with UNetConnection. Users are discouraged
	 * from trying to support wraparound of 64-bit packet identifiers, in accordance with modern internet protocols (eg. RFC 9000 § 12.3).
	 */
	class FPacketId
	{
	public:
		explicit constexpr FPacketId() noexcept = default;
		explicit constexpr FPacketId(uint64 InPacketId) noexcept
			: Id(InPacketId)
		{}
		explicit constexpr FPacketId(int32 NetConnectionPacketId) noexcept
			: Id(static_cast<uint64>(NetConnectionPacketId))
		{}

		explicit constexpr operator uint64() const noexcept { return Id; }

		constexpr FPacketId& operator++() noexcept { ++Id; return *this; }
		constexpr FPacketId operator++(int) noexcept { FPacketId Original(*this); ++Id; return Original; }
		constexpr FPacketId& operator--() noexcept { --Id; return *this; }
		constexpr FPacketId operator--(int) noexcept { FPacketId Original(*this); --Id; return Original; }
		[[nodiscard]] constexpr FPacketId operator+(uint64 Diff) const noexcept { return FPacketId(Id + Diff); }
		[[nodiscard]] constexpr FPacketId operator-(uint64 Diff) const noexcept { return FPacketId(Id - Diff); }
		constexpr FPacketId& operator+=(uint64 Diff) noexcept { Id += Diff; return *this; }
		constexpr FPacketId& operator-=(uint64 Diff) noexcept { Id -= Diff; return *this; }

		[[nodiscard]] friend constexpr bool operator==(FPacketId Left, FPacketId Right) noexcept { return Left.Id == Right.Id; }
		[[nodiscard]] friend constexpr bool operator!=(FPacketId Left, FPacketId Right) noexcept { return Left.Id != Right.Id; }
		[[nodiscard]] friend constexpr bool operator<(FPacketId Left, FPacketId Right) noexcept { return Left.Id < Right.Id; }
		[[nodiscard]] friend constexpr bool operator>(FPacketId Left, FPacketId Right) noexcept { return Left.Id > Right.Id; }
		[[nodiscard]] friend constexpr bool operator<=(FPacketId Left, FPacketId Right) noexcept { return Left.Id <= Right.Id; }
		[[nodiscard]] friend constexpr bool operator>=(FPacketId Left, FPacketId Right) noexcept { return Left.Id >= Right.Id; }

		friend void Swap(FPacketId& Left, FPacketId& Right) noexcept { Swap(Left.Id, Right.Id); }

		friend constexpr uint32 GetTypeHash(const FPacketId& PacketId) noexcept
		{
			return static_cast<uint32>(PacketId.Id >> 32) ^ static_cast<uint32>(PacketId.Id);
		}

	private:
		uint64 Id = 0;
	};

	/**
	 * Smoothed round-trip time per RFC 9002 § 5.3 and RFC 6298 § 2, and min_rtt after draft-ietf-ccwg-bbr § 2.9: the minimum over a trailing window.
	 * Departing from BBR, a sample taken while pushing on a send limit refreshes the window only if it lowers the minimum, and min_rtt rises by at
	 * most MaxMinRTTGrowthFactor per window, so sustained congestion cannot walk the baseline up and mute the delay signal.
	 */
	class FRoundTripTime final
	{
	public:
		explicit FRoundTripTime(const double Now);

		[[nodiscard]] inline FTimespan GetSmoothedRoundTripTime() const { return FTimespan::FromMilliseconds(SmoothedMS); }
		[[nodiscard]] inline FTimespan GetVariance() const { return FTimespan::FromMilliseconds(VarianceMS); }
		[[nodiscard]] inline FTimespan GetMinRTT() const { return CurrentMinRTT; }

		// bIsCleanSample: taken while not pushing on a send limit, so free of self-inflicted queueing.
		void AddSample(const FTimespan RTTSample, const bool bIsCleanSample, const double NowSeconds);

		[[nodiscard]] inline bool HasFirstSample() const { return bHasFirstSample; }

		// Time since a clean or lowering sample last refreshed MinRTT; a saturated flow can leave this growing.
		[[nodiscard]] FTimespan GetMinRTTAge(const double NowSeconds) const;

	private:
		static constexpr float Alpha = 1.0f / 8.0f;
		static constexpr float Beta = 1.0f / 4.0f;
		static const FTimespan MinRTTResetPeriod;
		static constexpr float MaxMinRTTGrowthFactor = 1.25f; // Most min_rtt may rise per MinRTTResetPeriod.

		float SmoothedMS = 333.0f; // SRTT in RFC 6298; initial value RFC 9002 § 6.2.2.
		float VarianceMS = 166.5f; // RTTVAR in RFC 6298; initial value RFC 9002 § 5.3.
		FTimespan CurrentMinRTT = FTimespan::FromMilliseconds(SmoothedMS);
		FTimespan NextMinRTT = CurrentMinRTT;
		double LastMinRTTSampleTime;
		double NextMinRTTResetTime;
		bool bHasFirstSample = false;
	};

	/**
	 * Windowed maximum over a trailing period, bucketed so storage is fixed. A sample is retained for between (BucketCount-1)/BucketCount of the
	 * window and the whole of it, since the bucket it lands in has partly elapsed. Timestamps are seconds on the caller's clock.
	 */
	template <typename ValueType, int32 BucketCount = 4>
	class TWindowedMax
	{
		static_assert(BucketCount >= 2, "A rotating window needs at least two buckets to retain anything.");

	public:
		explicit TWindowedMax() = default;

		explicit TWindowedMax(const ValueType InitialValue, const double NowSeconds)
		{
			Reset(InitialValue, NowSeconds);
		}

		// The maximum across all live buckets, or unset when nothing is retained.
		[[nodiscard]] TOptional<ValueType> Get() const
		{
			TOptional<ValueType> Highest;
			for (int32 Index = 0; Index < BucketCount; ++Index)
			{
				if (bBucketHasSample[Index])
				{
					Highest = Highest.IsSet() ? FMath::Max(Highest.GetValue(), Buckets[Index]) : Buckets[Index];
				}
			}

			return Highest;
		}

		/** Add a sample and return the new maximum. Window may differ between calls. */
		TOptional<ValueType> Update(const ValueType Value, const FTimespan Window, const double NowSeconds)
		{
			// Guard against a zero-length window collapsing the bucket duration to nothing.
			const double BucketSeconds = FMath::Max(Window.GetTotalSeconds() / BucketCount, UE_SMALL_NUMBER);
			const double Elapsed = NowSeconds - CurrentBucketStartSeconds;

			if (Elapsed >= BucketSeconds * BucketCount)
			{
				Empty(NowSeconds); // Nothing retained is still relevant, and the rotation count below would be unbounded.
			}
			else if (Elapsed >= BucketSeconds)
			{
				const int32 Rotations = static_cast<int32>(Elapsed / BucketSeconds); // In [1, BucketCount).
				for (int32 Index = 0; Index < Rotations; ++Index)
				{
					CurrentBucket = (CurrentBucket + 1) % BucketCount;
					bBucketHasSample[CurrentBucket] = false;
				}

				CurrentBucketStartSeconds += Rotations * BucketSeconds;
			}

			ValueType& Bucket = Buckets[CurrentBucket];
			Bucket = bBucketHasSample[CurrentBucket] ? FMath::Max(Bucket, Value) : Value;
			bBucketHasSample[CurrentBucket] = true;
			LastSampleSeconds = NowSeconds;
			return Get();
		}

		// Add a sample without letting time pass: it may raise the maximum but retires nothing.
		TOptional<ValueType> UpdateWithoutAging(const ValueType Value, const double NowSeconds)
		{
			ValueType& Bucket = Buckets[CurrentBucket];
			Bucket = bBucketHasSample[CurrentBucket] ? FMath::Max(Bucket, Value) : Value;
			bBucketHasSample[CurrentBucket] = true;

			const double IntervalSeconds = FMath::Max(0.0, NowSeconds - LastSampleSeconds);
			CurrentBucketStartSeconds = FMath::Min(CurrentBucketStartSeconds + IntervalSeconds, NowSeconds);
			LastSampleSeconds = NowSeconds;
			return Get();
		}

		/** Seed every bucket, so this value is reported for a full window before it can age out. */
		ValueType Reset(const ValueType Value, const double NowSeconds)
		{
			for (int32 Index = 0; Index < BucketCount; ++Index)
			{
				Buckets[Index] = Value;
				bBucketHasSample[Index] = true;
			}

			CurrentBucket = 0;
			CurrentBucketStartSeconds = NowSeconds;
			LastSampleSeconds = NowSeconds;
			return Value;
		}

		/** Discard everything retained, so Get() reports unset until the next sample. */
		void Empty(const double NowSeconds)
		{
			for (int32 Index = 0; Index < BucketCount; ++Index)
			{
				bBucketHasSample[Index] = false;
			}

			CurrentBucket = 0;
			CurrentBucketStartSeconds = NowSeconds;
			LastSampleSeconds = NowSeconds;
		}

	private:
		ValueType Buckets[BucketCount] = {};
		bool bBucketHasSample[BucketCount] = {};
		double CurrentBucketStartSeconds = 0.0;
		double LastSampleSeconds = 0.0; // So a non-aging sample forgives its own interval and no more.
		int32 CurrentBucket = 0;
	};

	/** The time from the earliest to the latest send among a set of acknowledged packets. */
	class FSendSpan final
	{
	public:
		ENGINE_API void Add(const double SendTimeSeconds);
		void Reset() { bHasSample = false; }
		[[nodiscard]] double GetSeconds() const { return bHasSample ? LatestSeconds - EarliestSeconds : 0.0; }

	private:
		double EarliestSeconds = 0.0;
		double LatestSeconds = 0.0;
		bool bHasSample = false;
	};

	/**
	 * Delivered bytes per RTT, RFC 7661's pipeACK, and the same intervals as a rate; both windowed maxima over the sampling period (§ 4.2,
	 * bucketed as § 4.5.1 sketches), so one constrained interval cannot define the path's capacity. The rate's denominator is the longer of the
	 * interval's wall time and its acknowledged data's send span (draft-ietf-ccwg-bbr § 4.1's send_elapsed), so a backlog a paused receiver
	 * acknowledges in a batch reads as the rate it was sent at. The byte count keeps § 4.2's definition and carries such a batch whole.
	 */
	class FDeliveryRate final
	{
	public:
		explicit FDeliveryRate(const double NowSeconds);

		// Bytes delivered per RTT, or RFC 7661 § 4.2's "undefined value" while nothing has been measured.
		[[nodiscard]] TOptional<uint32> GetBytesDeliveredPerRTT() const { return DeliveredPerRTT.Get(); }

		// Delivery as a rate, from the same intervals, independent of the round trip each was measured over.
		[[nodiscard]] TOptional<double> GetBytesPerSecond() const { return RateBytesPerSecond.Get(); }

		// The send time, when known, extends the interval's send span; keep-alives do not count.
		void AddBytes(const uint32 Bytes, const double SendTimeSeconds = -1.0);

		// Ends the interval and enters its sample. The retained maxima age over SamplingPeriod on the bound clock NowSeconds; bMayRetire false lets
		// the sample raise them but not age an earlier one out. The rate's denominator is wall time to WallNowSeconds, or NowSeconds if unset.
		void OnSamplePeriodEnd(
			const FTimespan SamplingPeriod, const double NowSeconds, const bool bMayRetire = true, const double WallNowSeconds = -1.0);

		// Whether the interval now ending, measured to WallNowSeconds, delivered under half the retained rate. RFC 7661 § 4.4 uses the same half for
		// the converse test on cwnd.
		[[nodiscard]] bool IsIntervalBelowHalfRetained(const double WallNowSeconds) const;

		void BeginSamplePeriod(const double WallNowSeconds)
		{
			AckedBytesThisInterval = 0;
			IntervalStartSeconds = WallNowSeconds;
			AckedSendSpan.Reset();
		}

		// RFC 7661 § 4.4.1's discard after a reduction taken from pipeACK; the rate took no part in it and is kept.
		void ResetBytesDeliveredPerRTT(const double NowSeconds) { DeliveredPerRTT.Empty(NowSeconds); }

	private:
		uint64 AckedBytesThisInterval = 0;
		double IntervalStartSeconds = 0.0; // Wall clock.
		FSendSpan AckedSendSpan; // Of the data this interval acknowledged.
		// The rate denominator: the longer of the wall time to WallNowSeconds and the acknowledged data's send span.
		[[nodiscard]] double GetRateIntervalSeconds(const double WallNowSeconds) const;

		TWindowedMax<uint32, 5> DeliveredPerRTT; // 5 buckets as RFC 7661 § 4.5.1 works through.
		TWindowedMax<double, 5> RateBytesPerSecond;

#if EXPLICIT_TESTS_TARGET
		friend struct FCongestionControllerTestUtil;
#endif
	};

	/**
	 * Proportional Rate Reduction, RFC 9937: a recovery period sends a share of what is being delivered, so the flight size converges on the reduced
	 * window across the period instead of stalling until it drains. One instance covers one recovery period.
	 */
	class FProportionalRateReduction final
	{
	public:
		// FlightSizeBytes is RecoverFS. RFC 9937 § 6.1.
		void Begin(const uint32 FlightSizeBytes);

		// For each ACK, excluding the one that ends the period. TargetWindowBytes is ssthresh. RFC 9937 § 6.2.
		void OnDelivery(
			const uint32 NewlyDeliveredBytes,
			const uint32 InFlightBytes,
			const uint32 TargetWindowBytes,
			const uint32 SegmentSizeBytes);

		void OnSend(const uint32 SentBytes); // RFC 9937 § 6.3.

		// Holds the next refill to the conservative bound. RFC 9937 § 6.2.
		void OnLoss() { bLossSinceSend = true; }

		// SndCnt.
		[[nodiscard]] uint32 GetSendAllowance() const { return SendAllowanceBytes; }

		// RFC 9937 § 6.2's forced fast retransmit applies only before the period's first send.
		[[nodiscard]] bool IsAwaitingFirstSend() const { return OutBytes == 0; }

		[[nodiscard]] bool IsArmed() const { return RecoverFlightSizeBytes > 0; }

	private:
		uint32 DeliveredBytes = 0; // prr_delivered
		uint32 OutBytes = 0; // prr_out
		uint32 RecoverFlightSizeBytes = 0; // RecoverFS
		uint32 SendAllowanceBytes = 0; // SndCnt
		// Cleared by the next send rather than the delivery that reads it, since one received packet can carry several ACKs and NAKs.
		bool bLossSinceSend = false;
	};

	// RFC 9438 § 4.2's clamp: one round trip adds at most half the window again. Shared with limit(maxFS), which must agree on what a round trip
	// can yield.
	[[nodiscard]] constexpr uint32 MaxWindowAfterRoundTripBytes(const uint32 FromBytes)
	{
		const uint64 GrownBytes = static_cast<uint64>(FromBytes) * 3 / 2;
		return GrownBytes < UINT32_MAX ? static_cast<uint32>(GrownBytes) : UINT32_MAX;
	}

	/**
	 * Rate-Limited Increase, draft-ietf-ccwg-ratelimited-increase § 3: cwnd grows while the sender is rate limited, capped at what one round trip of
	 * ACKs for maxFS bytes could have justified, where RFC 9438 § 5.8 and RFC 9002 § 7.8 withhold the increase entirely.
	 */
	class FRateLimitedIncrease final
	{
	public:
		explicit FRateLimitedIncrease(const uint32 InitialWindowBytes)
			: MaxFlightSizeBytes(InitialWindowBytes)
		{
		}

		void OnFlightSizeUpdated(const uint32 FlightSizeBytes)
		{
			MaxFlightSizeBytes = FMath::Max(MaxFlightSizeBytes, FlightSizeBytes);
		}

		// Any reduction of cwnd discards maxFS, which the next flight size reseeds.
		void OnWindowReduction() { MaxFlightSizeBytes = 0; }

		// maxFS: the largest flight size since cwnd was last reduced.
		[[nodiscard]] uint32 GetMaxFlightSizeBytes() const { return MaxFlightSizeBytes; }

		[[nodiscard]] uint32 GetSlowStartLimitBytes() const;
		[[nodiscard]] uint32 GetCongestionAvoidanceLimitBytes(const uint32 SegmentSizeBytes) const;

		// The cwnd to adopt when a growth law asks for RequestedWindowBytes; never less than CurrentWindowBytes.
		[[nodiscard]] static uint32 ApplyLimit(
			const uint32 CurrentWindowBytes,
			const uint32 RequestedWindowBytes,
			const uint32 LimitBytes);

	private:
		uint32 MaxFlightSizeBytes; // maxFS
	};

	// Accumulates the time a condition has held. The owner keeps the condition, so Get() is told whether it is open.
	template <typename TimestampType, typename DurationType = TimestampType>
	struct TOpenEndedTotal
	{
		DurationType ClosedDuration{};
		TimestampType OpenedAt{};

		void Close(const TimestampType Now) { ClosedDuration += Now - OpenedAt; }
		void Open(const TimestampType Now) { OpenedAt = Now; }

		[[nodiscard]] DurationType Get(const TimestampType Now, const bool bIsOpen) const
		{
			return bIsOpen ? ClosedDuration + (Now - OpenedAt) : ClosedDuration;
		}
	};

	/**
	 * Congestion controller: CUBIC, RFC 9438, bounds the bytes in flight by loss, and a cap modelled on BBR's bandwidth-delay product bounds them by
	 * queueing delay; the smaller applies. On a path that drops before it queues, this is CUBIC. On one that queues first, the cap binds and the
	 * controller cruises at the measured delivery rate, probing above it periodically, much as BBR does.
	 *
	 * The cap bounds queueing delay and the window reacts to loss, with low latency prioritized: detecting a standing queue and holding the data
	 * in flight near the bandwidth-delay product limits bufferbloat latency at bottlenecks without active queue management.
	 *
	 * Based on the following standards:
	 *
	 * - RFC 9438, CUBIC for Fast and Long-Distance Networks: cubic window growth, multiplicative decrease, Reno-friendly region, fast convergence.
	 * - RFC 9002, QUIC Loss Detection and Congestion Control: slow start, one-RTT recovery period, persistent congestion, probe timeout backoff,
	 *   two-segment minimum window, SRTT, RTTVAR.
	 * - RFC 9937, Proportional Rate Reduction: sends in proportion to delivery during recovery instead of stalling until the flight size drains.
	 * - RFC 7661, Updating TCP to Support Rate-Limited Traffic: pipeACK kept across quiet periods.
	 * - draft-ietf-ccwg-bbr, BBR Congestion Control: the in-flight bound from the bandwidth-delay product, Startup's gain and its two exit tests,
	 *   § 5.5.10.2's loss threshold, ProbeBW_UP's probe, and § 5.5.9's extra_acked, acknowledgement batching added to the bound. Without the
	 *   pacer, so the bound is a window rather than a rate, and without ProbeBW's cadence.
	 * - draft-ietf-ccwg-ratelimited-increase, Increase of the Congestion Window when the Sender Is Rate-Limited.
	 * - RFC 8511, TCP Alternative Backoff with ECN: smaller reduction when loss is receive-side overload rather than path congestion.
	 * - RFC 6928, Increasing TCP's Initial Window: ten-segment initial window.
	 * - RFC 6298, Computing TCP's Retransmission Timer: SRTT and RTTVAR smoothing constants.
	 *
	 * Departures:
	 *
	 * - RFC 7661 § 4.2's Sampling Period is wall-clock and floored at 1 second. Here it is floored at 3 seconds, and samples age out only across
	 *   intervals that measured the path (cap-limited, acknowledged with a queue standing), so idle time cannot expire the estimate and a sender
	 *   falling short of its own cap cannot lower it.
	 * - RFC 7661 § 4.2 takes no pipeACK sample during recovery. The first interval to end there is sampled, raise-only: it acknowledges what was
	 *   sent before the loss, which the loss says saturated the path.
	 * - RFC 7661 § 4.4.1 reduces to half of Max(pipeACK, LossFlightSize). The basis is used, scaled by this sender's beta rather than 7661's 0.5.
	 * - RFC 8511 § 4 does not recommend ABE while cwnd <= ssthresh. The reduced decrease applies from any state: 8511's caution concerns a CE mark on
	 *   a path not yet probed, whereas this signal says the receiver could not keep up.
	 * - RFC 9438 § 4.6 floors the ECN-triggered reduction at 1 SMSS; this floors at 2, RFC 9002 § 7.2's minimum window.
	 * - RFC 9438 § 4.6 reduces on every loss event. Here a round must lose more than the threshold (draft-ietf-ccwg-bbr § 5.5.10.2, two losses
	 *   at least) or a queue must stand (§ 3.2's in-flight above the BDP, read as delay), and the same test ends startup. The draft still steps
	 *   its short-term bound on every loss round (§ 5.5.10.3); here a sub-threshold loss changes nothing.
	 * - Slow start is RFC 9002 § 7.3.1's rather than HyStart++ (RFC 9438 § 4.10): the BDP cap bounds slow start's overshoot.
	 * - RFC 9002 § 7.6.2 establishes persistent congestion from the send times of the lost packets. Here it is two consecutive losses with no
	 *   acknowledgement for 3 probe timeouts of data sent since the last one, net of this end's own overrunning frames.
	 * - RFC 9002 leaves the window alone on silence without loss. Here it takes the NonCongestiveBeta reduction, as for the receiver's own drops.
	 * - RFC 9937 § 6.1's RecoverFS counts lost packets, which TCP retransmits and delivers; UE never does, so the opening loss is excluded.
	 * - RFC 9937 § 6.2 returns on an acknowledgement that delivered nothing. Its forced fast retransmit still applies to one here, since a period
	 *   whose whole flight was lost may be acknowledged nothing but ACK-only packets, and would otherwise wait for the probe timeout.
	 * - draft-ietf-ccwg-bbr probes again on ProbeBW's cadence; here a probe cut short by recovery defers the next a full period, since judging it
	 *   across the recovery would measure the reduction rather than the path.
	 * - draft-ietf-ccwg-bbr § 5.5.9 filters extra_acked over ten rounds; here the window is also floored, at 100 ms in startup and 3 s after, so
	 *   the allowance spans receiver pauses that recur within seconds at any round trip (GetExtraAckedWindowSeconds()).
	 * - draft-ietf-ccwg-ratelimited-increase defines limit() generically, but the definition works only for Reno; the form for CUBIC's two regions
	 *   is derived here from it (FRateLimitedIncrease::GetCongestionAvoidanceLimitBytes()).
	 * - Receiver pauses, this controller's rule: an interval whose acknowledgements fall silent beyond the receiver's cadence and resume with one
	 *   for a packet older than the probe timeout, without a loss episode across it, measured the receiver rather than the path, so it neither judges
	 *   startup or a probe nor retires the rate estimate (IsReceiverPause(), net.CongestionControl.ReceiverPauseDetection).
	 *
	 * No pacer is necessary: both ends run on ticks, so data leaves in tick-sized bursts clocked by acknowledgements, which fits the game engine's
	 * timing model, and one layered on the send path would leave the controller unchanged. Spreading a tick's burst across the tick would gain
	 * little when the receiver processes it all at its next frame anyway; a pacer would still spare a shallow bottleneck buffer that a burst within
	 * the bandwidth-delay product can overflow, which is left to CUBIC's loss response. Round trips are sampled once per tick from the largest
	 * packet acknowledged (RFC 9002 § 5.1), queueing delay under a tick (MaxAckDelaySeconds) is not attributed to the path, and extra_acked keeps
	 * the bound open through acknowledgement batching.
	 *
	 * Terminology: the flow is "window bound" while BytesInFlight is at or near the congestion window, and "unbound" otherwise. "Application
	 * limited" is narrower: pushing on neither the window nor the BDP cap, so a flow held at the cap is unbound but not application limited. RFC
	 * 9438 calls the unbound state "application limited"; RFC 7661 and draft-ietf-ccwg-ratelimited-increase call it "rate limited".
	 *
	 * Windows and per-round-trip budgets are uint32 bytes, as the rest of UE networking is, with intermediate arithmetic widened where needed.
	 */
	class FCongestionController
	{
	public:
		// RFC 9002 § 7.3.
		enum class EState : uint8
		{
			SlowStart,
			RecoveryPeriod,
			CongestionAvoidance,
		};

		// Which mechanism set the send allowance.
		enum class ELimiter : uint8
		{
			CUBICWindow,
			BDPCap,
			PTOProbe,
			ProportionalRateReduction, // Replaces the CUBIC window for a recovery period; the BDP cap still applies.
		};

		// The BDP cap's phase, traced as CongestionControl.Phase: 0 startup, 1 cruise, 2 probe.
		enum class EPhase : uint8
		{
			Startup,
			Cruise,
			Probe,
		};
		[[nodiscard]] EPhase GetPhase() const { return bInStartup ? EPhase::Startup : (bProbingBandwidth ? EPhase::Probe : EPhase::Cruise); }

		struct FSendAllowance
		{
			uint32 Bytes = 0;
			ELimiter Limiter = ELimiter::CUBICWindow;
		};

		explicit FCongestionController(
			const FName InDriverName,
			const FName InConnectionName,
			const FConnectionHandle InConnectionHandle,
			const uint32 InNetTraceId,
			const double Now);

		[[nodiscard]] FSendAllowance GetSendAllowance(const double Now) const;
		[[nodiscard]] uint32 BytesAvailable(const double Now) const { return GetSendAllowance(Now).Bytes; }
		// bContainsData is false for ACK-only and keep-alive packets.
		void OnSend(const FPacketId PacketId, const uint32 NumBytes, const bool bContainsData, const double Now);
		void OnAck(const FPacketId PacketId, const double Now);
		void OnNak(const FPacketId PacketId, const double Now);

		// The peer reported congestion it experienced, in the packet header. Read before the header's NAKs, which open the recovery.
		void OnCongestionNotification(const double Now);

		// This end's frame overran: ExcessSeconds is what it exceeded this end's typical frame by, delay added here rather than on the path.
		void OnLocalFrameOverran(const double Now, const double ExcessSeconds);

		// Call once per tick after the tick's sends: closes the round-trip sample and the delivery interval the tick's acknowledgements completed, and
		// judges whether the sends left the window unfilled.
		void OnFlushEnd(const double Now);

		// Emits Network Insights per-connection counters. Call immediately before tracing an outgoing packet, which the counters attach to.
		void TraceState(const double Now) const;

	private:
		[[nodiscard]] EState GetState() const { return State; }
		[[nodiscard]] bool IsInRecoveryPeriod() const { return GetState() == EState::RecoveryPeriod; }
		[[nodiscard]] bool IsInCongestionAvoidance() const { return GetState() == EState::CongestionAvoidance; }

		// Resets to the minimum window, below the initial window: not for initial setup.
		void StartSlowStartPeriod(const double Now);
		void StartCongestionAvoidancePeriod(const double Now);
		// Trigger names the loss signal for the log.
		void StartRecoveryPeriod(const double Now, const char* Trigger, const bool bAttributedToPeer = false);
		void EndRecoveryPeriod(const double Now);

		// The growth algorithm's window alone; BytesInFlight may exceed it.
		[[nodiscard]] uint32 GetCongestionWindow() const { return WindowBytes; }

		// Cap on bytes in flight from measured delivery, floored at the initial window; unset while delivery is unmeasured or the cap is disabled.
		[[nodiscard]] TOptional<uint32> GetBDPCap() const;

		// Folds the completed interval into the delivery estimates, then schedules the probe.
		void EndPipeACKSamplePeriod(const double Now);
		// The tracked packet's acknowledgement marks the interval's end; the close waits for the tick's remaining acknowledgements.
		void CloseDeliveryInterval(const double Now);
		void ScheduleBandwidthProbe(const double BoundNow, const bool bQueueStanding);
		void UpdateStartup(const double Rate);
		void BeginBandwidthProbe(const double Rate);
		// Discards the interval in progress.
		void BeginDeliveryInterval(const double Now);
		void BeginUnsampledDeliveryInterval(const double Now); // As above, for an interval that will not be sampled: the pause mark goes too.

		[[nodiscard]] bool IsProportionalRateReductionActive() const;

		void UpdateWindow(const uint32 AckedBytes, const double Now);

		// W_cubic(t), with unbound time excluded. TargetTimeSeconds is now, or now plus one RTT for the target.
		[[nodiscard]] uint32 CalculateWindowBytes(const double TargetTimeSeconds, const double Now) const;

		struct FSentPacket
		{
			uint32 FlightBytes = 0; // Zero for ACK-only packets.
			double SendTimeSeconds = 0.0;
			double LocalOverrunExcessAtSendSeconds = 0.0; // LocalOverrunExcessTotalSeconds when sent.
			uint32 DataPacketsRetiredAtSend = 0;          // DataPacketsRetired when sent.
		};

		// One round-trip sample per tick, from the largest packet the tick acknowledged. RFC 9002 § 5.1.
		void ConsiderPacketRTT(const FPacketId PacketId, const FSentPacket& Packet, const double Now);
		void CommitPendingRTTSample(const double Now);

		// Call after any change to BytesInFlight or WindowBytes. Only the end of a flush may find the flow unbound.
		void UpdateBoundedness(const bool bIsSendOpportunity, const double Now);

		// Counting one more segment: a sender with room for another packet is not being held.
		[[nodiscard]] bool IsPushingOnLimit(const uint32 LimitBytes) const;

		// With BoundDebouncePackets of hysteresis, so the state does not flap while a burst of sends refills.
		[[nodiscard]] bool HasDrainedBelowLimit(const uint32 LimitBytes) const;

		[[nodiscard]] bool IsWindowValidated() const; // RFC 7661 § 4.4.

		// Reduces the window once it has gone unjustified by measured delivery for NonValidatedPhaseLimit. RFC 7661 § 4.4.3.
		void UpdateWindowValidation(const double Now);

		// Unbound time since TimeEpochSeconds, excluded from (t). Includes the open period.
		[[nodiscard]] double GetUnboundDurationSeconds(const double Now) const;

		// Over the connection's life, including the open period.
		[[nodiscard]] double GetTotalUnboundSeconds(const double Now) const;
		[[nodiscard]] double GetTotalAppLimitedSeconds(const double Now) const;

		// Wall time less application-limited time, so a quiet period does not age the delivery estimates.
		[[nodiscard]] double GetBoundClockSeconds(const double Now) const;

		void UpdateProbeTimeout(const bool bIsSending, const double Now);
		[[nodiscard]] FTimespan CalculateProbeTimeout() const; // With the backoff multiple.
		[[nodiscard]] FTimespan CalculateBaseProbeTimeout() const;

		static constexpr uint32 SegmentSizeBytes = MAX_PACKET_SIZE;

		// IW, RFC 6928 § 2. The byte cap would bind at a path MTU near 1500.
		static constexpr uint32 InitialWindowBytes =
			FMath::Min<uint32>(10 * SegmentSizeBytes, FMath::Max<uint32>(2 * SegmentSizeBytes, 14600));

		static constexpr uint32 PersistentCongestionThreshold = 3; // kPersistentCongestionThreshold, RFC 9002 § 7.6.1.
		// Hysteresis for HasDrainedBelowLimit(). Wider declares the flow unbound further from the limit, costing CUBIC growth it had earned.
		static constexpr uint32 BoundDebouncePackets = 3;

		static constexpr float Beta = 0.7f; // βcubic, RFC 9438 § 4.6.
		// Applied instead when loss is attributed to the receiver rather than the path, after RFC 8511 (ABE); § 3.1 reports 0.85 for CUBIC.
		static constexpr float NonCongestiveBeta = 0.85f;
		static_assert(NonCongestiveBeta >= Beta && NonCongestiveBeta < 1.0f,
			"Attributing loss to the receiver must not make the response more severe.");
		static constexpr float Alpha = 3.0f * ((1.0f - Beta) / (1.0f + Beta)); // αcubic, RFC 9438 § 4.3.

		// QUIC's max_ack_delay, one nominal 30 Hz tick: acknowledgements are read once per tick, so round trips carry up to this much quantization and
		// a queue shorter than it cannot be told from none.
		static constexpr double MaxAckDelaySeconds = 0.033;

		// Whether queueing delay is within what the BDP cap itself permits, floored at MaxAckDelaySeconds.
		[[nodiscard]] bool IsPathQueueingLow() const;

		[[nodiscard]] bool HasRecentPeerProcessingCongestion(const double Now) const;

		// No acknowledgement for 3 probe timeouts of data sent since the last one, with no stall of this end's own. RFC 9002 § 7.6. AckedSendTimeSeconds
		// is when the packet being acknowledged was sent.
		[[nodiscard]] bool IsPersistentCongestion(const double AckedSendTimeSeconds, const double Now) const;

		// Call as an interval completes, while its accumulated bytes are still available.
		void UpdatePipeACKRetention(const double Now);

		static constexpr float C = 0.4f; // RFC 9438 § 5.1.
		static constexpr float CBytes = C * SegmentSizeBytes; // RFC 9438 states C in segments/s³; the window here is in bytes.

		[[nodiscard]] static float GetCruiseGain(); // net.CongestionControl.CruiseGain
		[[nodiscard]] static float GetProbeGain(); // net.CongestionControl.ProbeGain
		[[nodiscard]] static bool IsReceiverPauseDetectionEnabled(); // net.CongestionControl.ReceiverPauseDetection
		[[nodiscard]] static float GetLossThresholdPercent(); // net.CongestionControl.LossThresholdPercent

		static const FTimespan PipeACKSamplingPeriodFloor; // Raised above RFC 7661 § 4.2's 1 second; see the definition.
		[[nodiscard]] FTimespan GetPipeACKSamplingPeriod() const; // Max(3*RTT, floor). RFC 7661 § 4.2.

		static const FTimespan NonValidatedPhaseLimit; // RFC 7661 § 4.4: "The NVP SHOULD NOT exceed five minutes."

		FRoundTripTime RTTTracker;
		FDeliveryRate DeliveryRateTracker; // pipeACK. RFC 7661 § 4.2.

		TMap<FPacketId, FSentPacket> Packets; // Outstanding packets.

		uint32 BytesInFlight = 0;

		uint32 WindowBytes = InitialWindowBytes; // cwnd, the CUBIC algorithm's alone; the BDP cap may hold the flow below it.
		uint32 SlowStartThresholdBytes = UINT32_MAX; // ssthresh
		uint32 WindowPriorBytes = 0; // cwnd_prior
		uint32 WindowMaxBytes = 0; // W_max
		double TimeEpochSeconds = 0.0; // t_epoch
		uint32 WindowAtEpochBytes = 0; // cwnd_epoch
		double RenoWindowEstimateBytes = 0.0; // W_est, fractional so sub-byte increments from small packets accrue. RFC 9438 § 4.3.

		// Seconds the flow was not pushing on cwnd. Subtracted from t in W_cubic(t), and the basis for the bound clock.
		TOpenEndedTotal<double> Unbound;

		// The unbound total as of t_epoch, so earlier epochs' unbound time is not charged against this one.
		double UnboundSecondsAtEpoch = 0.0;

		// As above but for pushing on neither limit, which freezes the pipeACK window rather than suspending cwnd growth.
		TOpenEndedTotal<double> AppLimited;

		TOptional<double> NonValidatedSinceSeconds; // Unset while the window is validated. RFC 7661 § 4.4.

		TOptional<double> PeerProcessingCongestionSeconds; // When the peer last reported dropping our packets.

		TOptional<double> PipeACKRetainedSinceSeconds; // Bounds how long an un-refreshed estimate may be held.

		// The period ends when this is acknowledged; losing it or a later packet is a new congestion event. RFC 9002 § 7.3.2, § B.6.
		TOptional<FPacketId> FirstPacketIdDuringRecoveryPeriod;
		TOptional<FPacketId> LastSentPacketId;
		// Loss round, draft-ietf-ccwg-bbr § 5.5.10.2's NoteLoss(): the data in flight since its first lost packet was sent, whether acknowledged
		// since or still outstanding; closed by a later packet's ack or loss.
		TOptional<FPacketId> LossRoundLastPacketId;
		uint32 LossRoundFlightPackets = 0;
		uint32 LossRoundLostPackets = 0;
		uint32 DataPacketsInFlight = 0; // Outstanding packets that carried data, FSentPacket::FlightBytes > 0.
		uint32 DataPacketsRetired = 0;  // Data packets acknowledged or lost, cumulative.
		uint32 ToleratedLosses = 0;     // Judged non-congestive; cumulative, for the trace.
		static constexpr uint32 LossMinimumPackets = 2; // One loss is not a rate. The draft's count is six, for rounds of thousands.
		// Whether a loss is congestion: the round's loss rate above the threshold, or a queue standing. Opens or extends the round.
		[[nodiscard]] bool JudgeLoss(const FPacketId PacketId, const FSentPacket& Packet);
		void CloseLossRoundIfPassed(const FPacketId PacketId);

		FProportionalRateReduction ProportionalRateReduction; // RFC 9937.

		FRateLimitedIncrease RateLimitedIncrease{InitialWindowBytes}; // draft-ietf-ccwg-ratelimited-increase.

		// Whether the reduction in progress took RFC 7661 § 4.4.1's form, the one that obliges a pipeACK discard when the period ends.
		bool bReducedFromPipeACK = false;

		// An interval is one pipeACK sample interval, a round trip ended by the tracked packet's acknowledgement; the sampling period is several. A
		// probe interval runs at ProbeGain times the cruise cap and is judged at the end of the interval after it, where its acknowledgements land,
		// against RateBeforeProbeBytesPerSecond. draft-ietf-ccwg-bbr's ProbeBW_UP and CRUISE.
		bool bProbingBandwidth = false;
		bool bProbeSentLastInterval = false;
		double NextBandwidthProbeBoundSeconds = 0.0;
		double RateBeforeProbeBytesPerSecond = 0.0;

		// Startup doubles the cap with the rate each round trip, and ends after three cap-bound intervals without a quarter's growth, or when
		// a loss round's losses exceed the threshold, two at least, or on persistent congestion. Growth is not judged while the window binds or the cap sits at the
		// initial window floor. It begins again when a held estimate expires. draft-ietf-ccwg-bbr's Startup, with its cwnd gain, full_bw_count
		// and loss exit.
		static constexpr float StartupGain = 2.0f;
		bool bInStartup = true;
		double StartupBestRateBytesPerSecond = 0.0;
		uint8 StartupIntervalsWithoutGrowth = 0;

		// Whether the interval's sending was cap-limited, so its acknowledgements measure the path. Those land a round trip later, so the sample at
		// an interval's end is judged by the interval before it.
		bool bSendingMeasuredPathThisInterval = false;
		bool bSendingMeasuredPathLastInterval = false;
		// Likewise whether the cap sat at the initial window floor, or was off: bound there, the flow measured nothing above the floor.
		bool bSendingAtFloorThisInterval = false;
		bool bSendingAtFloorLastInterval = false;
		// Whether the receiver paused in the interval, by IsReceiverPause(): its sample then measures the receiver, not the path, and neither judges
		// startup or a probe nor retires the estimate. Distinct from the stall persistent congestion attributes to the peer, which is silence past
		// three probe timeouts.
		bool bReceiverPausedThisInterval = false;
		static constexpr double ReceiverPauseGapSeconds = 3.5 * MaxAckDelaySeconds; // Three of the receiver's acknowledgements missing, at its nominal cadence.
		[[nodiscard]] bool IsReceiverPause(const double SendTimeSeconds, const bool bLossAcrossGap, const double Now) const;

		// The first interval to end in recovery acknowledges what was sent before the loss, which the loss says saturated the path: sampled, to
		// raise only. Without it a loss in slow start leaves the estimate two intervals behind.
		bool bFirstIntervalInRecovery = false;

		// Clocks DeliveryRateTracker's intervals: one ends when this packet is acknowledged.
		TOptional<FPacketId> DeliveryIntervalEndPacketId;
		bool bDeliveryIntervalCloseDue = false;

		// The tick's round-trip sample, committed by the tick's first send or its flush end, once its acknowledgements are all in. Discarded if the
		// tick found persistent congestion.
		TOptional<FTimespan> PendingRTTSample;
		FPacketId PendingRTTSamplePacketId;
		double PendingRTTSampleExcessAtSendSeconds = 0.0;
		double PendingRTTSampleSeconds = 0.0;
		bool bDiscardPendingRTTSample = false;
		TOptional<double> LastAdmittedRTTSampleSeconds;

		TOptional<double> LastAckReceivedTimeSeconds; // Unset until the first ACK, so the gap is never measured from construction.

		// Delay this end's own overrunning frames have added over the connection's life. What accrued since a packet
		// was sent comes off its round-trip sample, and what accrued since the last acknowledgement comes off the silence persistent congestion is
		// judged by, as RFC 9002 § 5.3 subtracts a reported acknowledgement delay.
		double LocalOverrunExcessTotalSeconds = 0.0;
		double LocalOverrunExcessAtLastAckSeconds = 0.0;

		// Data acknowledged beyond what the rate predicts since acknowledgements last fell behind it: the receiver's batching, here its tick and its
		// long frames. The largest batch of the last ten round trips, or of the sampling period's 3 s if longer, is added to the cap, so the sender
		// keeps sending through a silence of the size recently seen: a receiver's hitches come in runs on their own timescale, not the path's. One
		// round trip in startup, where the rate's own doubling reads as a batch. An episode is ended at the window's age, since without a pacer
		// delivery at the rate would keep one, and its batch, alive indefinitely. draft-ietf-ccwg-bbr § 5.5.9.
		double ExtraAckedIntervalStartSeconds = 0.0;
		uint64 ExtraAckedDeliveredBytes = 0;
		bool bExtraAckedSkipBatch = false; // The tick's acknowledgements piled up during the sender's own long frame; cleared at its first send or flush end.
		TWindowedMax<uint32, 5> ExtraAckedFilter;
		static constexpr double ExtraAckedFilterRounds = 10.0; // BBR.ExtraAckedFilterLen.
		void UpdateExtraAcked(const uint32 AckedBytes, const double Now);
		[[nodiscard]] double GetExtraAckedWindowSeconds() const;

		double PTODeadlineTimeSeconds; // RFC 9002 § 6.2.
		uint8 PTOCount = 0; // Probes sent, unacknowledged.

		uint32 NumLossesSinceLastAck = 0; // Persistent congestion needs two; a lone loss is an ordinary recovery. RFC 9002 § 7.6.2.

		EState State = EState::SlowStart;

		// Gates (t): the curve may only advance on evidence about cwnd itself. Growth while unbound is bounded by limit(maxFS).
		bool bIsCwndBound = false;

		// Sending less than this controller permits, whatever the reason. Freezes the pipeACK window and admits clean MinRTT samples.
		bool bIsAppLimited = true;

		// Recent delivery is too far below the retained pipeACK, on too healthy a path, to be evidence about capacity; holds the flow application
		// limited meanwhile.
		bool bIsRetainingPipeACK = false;

		// For logs.
		FName DriverName;
		FName ConnectionName;
		FConnectionHandle ConnectionHandle;
		uint32 NetTraceId = 0;

#if EXPLICIT_TESTS_TARGET
		friend struct FCongestionControllerTestUtil; // Defined by NetTrafficControlTests.
#endif
	};

} // namespace UE::Net
