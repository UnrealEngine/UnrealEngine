// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"

namespace UE::Net
{
	/**
	 * Smoothed round-trip time per RFC 9002 § 5.3 and RFC 6298 § 2, and min_rtt after draft-ietf-ccwg-bbr § 2.9: the minimum over a trailing
	 * window.
	 * Departing from BBR, a sample taken while pushing on a send limit refreshes the window only if it lowers the minimum, and min_rtt rises by at
	 * most MaxMinRTTGrowthFactor per window, so sustained congestion cannot walk the baseline up and mute the delay signal.
	 *
	 * The connection feeds it; a congestion controller, if any, reports whether the flow is application limited and when a tick's sample measured
	 * a stall rather than the path.
	 */
	class FRoundTripTime final
	{
	public:
		ENGINE_API explicit FRoundTripTime(const double Now);

		[[nodiscard]] inline FTimespan GetSmoothedRoundTripTime() const { return FTimespan::FromMilliseconds(SmoothedMS); }
		[[nodiscard]] inline FTimespan GetVariance() const { return FTimespan::FromMilliseconds(VarianceMS); }
		[[nodiscard]] inline FTimespan GetMinRTT() const { return CurrentMinRTT; }

		// bIsCleanSample: taken while not pushing on a send limit, so free of self-inflicted queueing.
		ENGINE_API void AddSample(const FTimespan RTTSample, const bool bIsCleanSample, const double NowSeconds);

		[[nodiscard]] inline bool HasFirstSample() const { return bHasFirstSample; }

		// Time since a clean or lowering sample last refreshed MinRTT; a saturated flow, or one whose samples keep flooring at MinRTT, leaves this
		// growing.
		[[nodiscard]] ENGINE_API FTimespan GetMinRTTAge(const double NowSeconds) const;
		// When the sample that set the current MinRTT was taken (the one that lowered it, or re-based it after a window), on the clock the
		// samples came with. A later clean sample that did not lower it leaves this alone.
		[[nodiscard]] double GetMinRTTObservedSeconds() const { return MinRTTObservedTime; }

		// One round-trip sample per tick, from the largest packet the tick acknowledged. RFC 9002 § 5.1. Send and read times share a clock.
		ENGINE_API void ConsiderPacketRTT(const int32 PacketId, const double SendTimeSeconds, const double Now);

		// Call at the tick's first send and at its flush end, once the tick's acknowledgements are all in.
		ENGINE_API void CommitPendingRTTSample(const double Now);

		// The tick's acknowledgements ended a stall rather than measuring the path.
		void DiscardPendingRTTSample() { bDiscardPendingRTTSample = true; }

		// Whether the flow is sending less than its limits permit, so its samples are clean. Every sample is clean without a controller.
		void SetAppLimited(const bool bInAppLimited) { bAppLimited = bInAppLimited; }

		// This end's frame overran: ExcessSeconds is what it exceeded this end's typical frame by, delay added here rather than on the path.
		ENGINE_API void OnLocalFrameOverran(const double Now, const double ExcessSeconds);

		// Delay this end's own overrunning frames have added over the connection's life.
		[[nodiscard]] double GetLocalFrameExcessSeconds() const { return LocalOverrunExcessTotalSeconds; }

		// The peer reported congestion it experienced, in the packet header.
		ENGINE_API void OnPeerProcessingCongestion(const double Now);

		// Within one SRTT of the peer's last report.
		[[nodiscard]] ENGINE_API bool HasRecentPeerProcessingCongestion(const double Now) const;

	private:
		static constexpr float Alpha = 1.0f / 8.0f;
		static constexpr float Beta = 1.0f / 4.0f;
		static const FTimespan MinRTTResetPeriod;
		// Most min_rtt may rise per MinRTTResetPeriod.
		static constexpr float MaxMinRTTGrowthFactor = 1.25f;

		float SmoothedMS = 333.0f; // SRTT in RFC 6298; initial value RFC 9002 § 6.2.2.
		float VarianceMS = 166.5f; // RTTVAR in RFC 6298; initial value RFC 9002 § 5.3.
		FTimespan CurrentMinRTT = FTimespan::FromMilliseconds(SmoothedMS);
		FTimespan NextMinRTT = CurrentMinRTT;
		double LastMinRTTSampleTime;
		// When the samples that set CurrentMinRTT and NextMinRTT were taken.
		double MinRTTObservedTime;
		double NextMinRTTObservedTime;
		double NextMinRTTResetTime;
		bool bHasFirstSample = false;

		// The tick's round-trip sample, committed by the tick's first send or its flush end, once its acknowledgements are all in.
		TOptional<FTimespan> PendingRTTSample;
		int32 PendingRTTSamplePacketId = 0;
		double PendingRTTSampleSendSeconds = 0.0;
		double PendingRTTSampleSeconds = 0.0;
		bool bDiscardPendingRTTSample = false;
		// CommitPendingRTTSample sets this around AddSample for a sample the overrun subtraction floored at MinRTT; such a sample carries the old
		// minimum's date.
		bool bPendingSampleFloored = false;
		bool bAppLimited = true;
		TOptional<double> LastAdmittedRTTSampleSeconds;

		// When the peer last reported dropping our packets.
		TOptional<double> PeerProcessingCongestionSeconds;

		struct FLocalOverrun
		{
			double Seconds = 0.0;
			double ExcessSeconds = 0.0;
		};

		// Overruns that packets still awaiting acknowledgement may predate; the oldest are dropped when full.
		static constexpr int32 MaxLocalOverruns = 64;
		TArray<FLocalOverrun, TInlineAllocator<4>> LocalOverruns;
		double LocalOverrunExcessTotalSeconds = 0.0;

#if defined(EXPLICIT_TESTS_TARGET) && EXPLICIT_TESTS_TARGET
		friend struct FCongestionControllerTestUtil; // Defined by NetTrafficControlTests.
#endif
	};

} // namespace UE::Net
