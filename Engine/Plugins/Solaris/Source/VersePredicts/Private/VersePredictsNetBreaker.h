// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::VersePredicts::Private
{
	/** Thresholds of FPredictsNetBreaker. Verse.Predicts.NetBreaker.Capacity and RearmHealthySeconds can be tuned live; the rest are fixed unless a test sets them. */
	struct FNetBreakerParams
	{
		/** Seconds of net driver time between two health samples of a connection. */
		double SampleSeconds = 0.25;
		/** Seconds a connection goes unwatched once the backlog its initial sync left has drained to MinBacklogBytes. */
		double GraceSeconds = 10.0;
		/** Longest wait for the initial sync's backlog to drain before the breaker watches the connection anyway. */
		double MaxInitialDrainSeconds = 30.0;
		/** Seconds of overload that trip, and how many of them drain away per second: a connection overloaded less than that share of the time never trips. */
		double Capacity = 15.0;
		double LeakRate = 0.25;
		/** Unacknowledged definition bytes below which the definitions stream never counts as falling behind. */
		int64 MinBacklogBytes = 64 * 1024;
		/** Seconds the definitions backlog would take to drain at the streams' send rate from which it counts as falling behind. */
		double MaxBacklogDrainSeconds = 2.0;
		double MaxFieldLagSeconds = 0.5;
		/** The streams' send rate counts as at its floor up to this multiple of the floor: above it the rate controller is still adapting to the link. */
		double RateFloorFactor = 1.25;
		/**
		 * Round trip time above the lowest of the recent window from which the link counts as queuing, when the streams' rate controller gives no
		 * congestion verdict, and from which a connection cut off for overload doesn't look healthy. Generous, since the round trip includes both ends' frame time.
		 */
		double MaxRoundTripRiseSeconds = 0.2;
		/** Seconds FNetRoundTripBaseline takes the lowest round trip time over. */
		double RoundTripWindowSeconds = 10.0;
		double BaselineHoldLossRatio = 0.05;
		/** Share of Verse.Predicts.Definitions.MaxEnqueuedBytes the backlog may reach after the initial sync before the connection trips at once; 0 disables. */
		double HardBacklogFraction = 0.75;
		/** Most seconds of overload one sample adds, so a long gap between samples can't fill the bucket at once. */
		double MaxSampleSeconds = 1.0;
		/** Seconds a connection cut off for overload must look healthy before a reset may re-arm it, and the most packet loss healthy allows. */
		double RearmHealthySeconds = 10.0;
		double RearmMaxLossRatio = 0.05;
		/** For tests (Verse.Predicts.NetBreaker.Debug.AssumeOverloadedLink): every sample's send rate counts as at its floor and its route as congested. */
		bool bAssumeOverloadedLink = false;

		static FNetBreakerParams FromConsoleVariables();
	};

	/** One health sample of a connection's <predicts> data streams. */
	struct FNetBreakerSample
	{
		double NowSeconds = 0.0;
		/** Every player on the connection had its initial <predicts> sync. */
		bool bAllHadInitialSync = false;
		/** Definition bytes queued on the connection and not yet acknowledged, and the most the stream holds before the connection is closed. */
		int64 DefinitionsBacklogBytes = 0;
		int64 DefinitionsMaxEnqueuedBytes = 0;
		/** Age of the oldest field change queued for the connection and not yet written, as a queued frame or a coalesced change. */
		double FieldLagSeconds = 0.0;
		/** The streams' shared send rate and the lowest one packet loss can bring it to, in bytes per second; 0 when unknown. */
		double SendBytesPerSecond = 0.0;
		double MinSendBytesPerSecond = 0.0;
		/** The connection's round trip time; 0 when unknown. */
		double RoundTripSeconds = 0.0;
		/** The share, 0 to 1, of the connection's outgoing packets recently lost. */
		double PacketLossRatio = 0.0;
		/** The streams' rate controller found the route congested, when it judged at all. */
		bool bHasCongestionVerdict = false;
		bool bCongested = false;
	};

	/**
	 * The lowest round trip time of a recent window of RoundTripWindowSeconds, kept as two halves so it follows a lasting route change.
	 * It can't rise while the connection loses at least BaselineHoldLossRatio of its packets: a standing queue loses packets, a longer route doesn't.
	 */
	class FNetRoundTripBaseline
	{
	public:
		/** Ignores a sample without a round trip. */
		void AddSample(double NowSeconds, double RoundTripSeconds, double PacketLossRatio, const FNetBreakerParams& Params);
		/** 0 before a sample had a round trip. */
		double GetLowestSeconds() const;

	private:
		double CurrentHalfLowestSeconds = 0.0;
		double PreviousHalfLowestSeconds = 0.0;
		/** Negative before any sample. */
		double CurrentHalfStartSeconds = -1.0;
	};

	/**
	 * Whether a connection cut off for overload looks able to carry a resync, judged with <predicts> off: its loss is low, it is ready to send,
	 * and its round trip is near the lowest of the recent window. Healthy seconds add up, each unhealthy second taking two back,
	 * so a brief bad moment, as at a round transition, only sets it back.
	 */
	class FNetRearmHealth
	{
	public:
		/** Starts over from the round trip baseline the connection had when it tripped, which samples keep up from then on. */
		void Reset(const FNetRoundTripBaseline& Baseline);
		void AddSample(double NowSeconds, double RoundTripSeconds, double PacketLossRatio, bool bNetReady, const FNetBreakerParams& Params);
		/** Time that passes without a sample, as while the connection has its streams back, doesn't count. */
		void SkipTo(double NowSeconds) { LastSampleSeconds = NowSeconds; }
		bool IsHealthy(const FNetBreakerParams& Params) const { return HealthySeconds >= Params.RearmHealthySeconds; }
		double GetLowestRoundTripSeconds() const { return RoundTripBaseline.GetLowestSeconds(); }

	private:
		FNetRoundTripBaseline RoundTripBaseline;
		double HealthySeconds = 0.0;
		/** Negative before the first sample. */
		double LastSampleSeconds = -1.0;
	};

	/** What one sample did to FPredictsNetBreaker. */
	enum class ENetBreakerResult : uint8
	{
		/** Not watching yet (initial sync, grace), or already tripped. */
		Idle,
		Healthy,
		/** The sample counted against the connection and the bucket hasn't filled. */
		Overloaded,
		/** The bucket filled. */
		Tripped,
		/** The definitions backlog reached FNetBreakerParams::HardBacklogFraction of the stream's limit. */
		TrippedHardLimit,
	};

	/**
	 * Decides, one sample at a time, that a connection can't carry its <predicts> data streams.
	 * A sample counts against the connection only when <predicts> falls behind (a definitions backlog that would take too long to drain,
	 * or old unsent field frames) while the streams' rate controller has already brought their send rate down to its floor and the link queues
	 * (the rate controller found it congested, or without its verdict, the round trip is well above the lowest seen): random packet loss alone also
	 * holds the rate at its floor.
	 * Overloaded seconds fill a leaky bucket, so outages the connection recovers from drain away; a full bucket trips.
	 */
	class FPredictsNetBreaker
	{
	public:
		ENetBreakerResult AddSample(const FNetBreakerSample& Sample, const FNetBreakerParams& Params);

		/** After a trip that only logged: empties the bucket and keeps watching. */
		void KeepWatching();

		/** The connection tripped without a sample, at a payload the definitions stream couldn't take. */
		void MarkTripped() { Phase = EPhase::Tripped; }

		bool IsTripped() const { return Phase == EPhase::Tripped; }
		/** Past the initial sync: a backlog at the hard limit trips. */
		bool IsPastInitialSync() const { return Phase == EPhase::Grace || Phase == EPhase::Armed; }
		double GetLevel() const { return Level; }
		/** The lowest round trip time of the recent window; 0 before a sample had one. */
		double GetLowestRoundTripSeconds() const { return RoundTripBaseline.GetLowestSeconds(); }
		const FNetRoundTripBaseline& GetRoundTripBaseline() const { return RoundTripBaseline; }

		/** Seconds the backlog would take to drain at the send rate; infinite with no send rate. */
		static double GetBacklogDrainSeconds(const FNetBreakerSample& Sample);

	private:
		enum class EPhase : uint8
		{
			/** Until every player had its initial sync and the backlog it left drained. */
			WaitForInitialSync,
			Grace,
			Armed,
			Tripped,
		};

		EPhase Phase = EPhase::WaitForInitialSync;
		/** When every player last had its initial sync, the wait for the backlog to drain starts; negative while one hasn't. */
		double AllSyncedSinceSeconds = -1.0;
		double GraceEndSeconds = 0.0;
		double LastSampleSeconds = 0.0;
		double Level = 0.0;
		FNetRoundTripBaseline RoundTripBaseline;
		/** A logged hard-limit trip trips again only once the backlog has dropped below the limit. */
		bool bHardLimitLatched = false;
		bool bLastTripWasHardLimit = false;

	};
}
