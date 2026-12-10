// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/RoundTripTime.h"
#include "EngineLogs.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Net
{
	/* static */ const FTimespan FRoundTripTime::MinRTTResetPeriod = FTimespan::FromSeconds(10); // Default inspired by draft-ietf-ccwg-bbr.

	FRoundTripTime::FRoundTripTime(const double Now)
		: LastMinRTTSampleTime(Now)
		, MinRTTObservedTime(Now)
		, NextMinRTTObservedTime(Now)
		, NextMinRTTResetTime(Now + MinRTTResetPeriod.GetTotalSeconds())
	{
	}

	void FRoundTripTime::AddSample(const FTimespan RTTSample, const bool bIsCleanSample, const double NowSeconds)
	{
		const float RTTMS = RTTSample.GetTotalMilliseconds();

		if (HasFirstSample()) [[likely]]
		{
			// Variance first, from the previous SRTT: RFC 6298 § 2, and RFC 9002 § 5.3 as erratum 7539 corrects it.
			VarianceMS = (1 - Beta) * VarianceMS + Beta * FMath::Abs<float>(SmoothedMS - RTTMS);
			SmoothedMS = (1 - Alpha) * SmoothedMS + Alpha * RTTMS;

			// Queueing only adds delay, so a lower sample is admitted whatever the flow was doing.
			if (bIsCleanSample || RTTSample < CurrentMinRTT)
			{
				// Each minimum is dated by the sample that lowered it, so a later sample that did not cannot make it look fresh. A sample floored at
				// MinRTT after the overrun subtraction (CommitPendingRTTSample) equals the minimum without having measured it: it derives from the
				// old minimum and carries its date into the window.
				const double SampleObservedTime = bPendingSampleFloored ? MinRTTObservedTime : NowSeconds;
				if (RTTSample < CurrentMinRTT)
				{
					MinRTTObservedTime = NowSeconds;
				}
				if (RTTSample < NextMinRTT)
				{
					NextMinRTTObservedTime = SampleObservedTime;
				}
				CurrentMinRTT = FMath::Min(CurrentMinRTT, RTTSample);
				NextMinRTT = FMath::Min(NextMinRTT, RTTSample);
				// A floored sample measured nothing: the minimum's age stays.
				if (!bPendingSampleFloored)
				{
					LastMinRTTSampleTime = NowSeconds;
				}

				if (NextMinRTTResetTime <= NowSeconds) [[unlikely]]
				{
					NextMinRTTResetTime = NowSeconds + MinRTTResetPeriod.GetTotalSeconds();
					// Limit MinRTT growth during brief excursions. The window's own minimum brings its date; a clamped value derives from the old
					// minimum and keeps the old one.
					const FTimespan Clamped = CurrentMinRTT * MaxMinRTTGrowthFactor;
					if (NextMinRTT <= Clamped)
					{
						CurrentMinRTT = NextMinRTT;
						MinRTTObservedTime = NextMinRTTObservedTime;
					}
					else
					{
						CurrentMinRTT = Clamped;
					}
					NextMinRTT = RTTSample;
					NextMinRTTObservedTime = SampleObservedTime;
				}
			}
		}
		else
		{
			SmoothedMS = RTTMS;
			VarianceMS = SmoothedMS / 2.0f;
			CurrentMinRTT = RTTSample;
			NextMinRTT = RTTSample;
			LastMinRTTSampleTime = NowSeconds;
			MinRTTObservedTime = NowSeconds;
			NextMinRTTObservedTime = NowSeconds;
			NextMinRTTResetTime = NowSeconds + MinRTTResetPeriod.GetTotalSeconds();
			bHasFirstSample = true;
		}
	}

	FTimespan FRoundTripTime::GetMinRTTAge(const double NowSeconds) const
	{
		return FTimespan::FromSeconds(NowSeconds) - FTimespan::FromSeconds(LastMinRTTSampleTime);
	}

	void FRoundTripTime::ConsiderPacketRTT(const int32 PacketId, const double SendTimeSeconds, const double Now)
	{
		// The tick's acknowledgements are read together, so the largest packet among them, the most recently sent, carries the least of the tick's
		// quantization. RFC 9002 § 5.1 samples the largest newly acknowledged packet for the same reason.
		if (PendingRTTSample.IsSet() && PacketId < PendingRTTSamplePacketId)
		{
			return;
		}

		PendingRTTSample = FTimespan::FromSeconds(Now - SendTimeSeconds);
		PendingRTTSamplePacketId = PacketId;
		PendingRTTSampleSendSeconds = SendTimeSeconds;
		PendingRTTSampleSeconds = Now;
	}

	void FRoundTripTime::CommitPendingRTTSample(const double Now)
	{
		// A discard applies to this tick's sample only; with none pending it ends here rather than falling on a later tick's.
		const bool bDiscard = bDiscardPendingRTTSample;
		bDiscardPendingRTTSample = false;
		if (!PendingRTTSample.IsSet())
		{
			return;
		}
		FTimespan Sample = PendingRTTSample.GetValue();
		PendingRTTSample.Reset();

		// Frames of this end's own that overran between the send and the read delayed the acknowledgement here, not on the path: their excess is
		// subtracted, never below MinRTT, as RFC 9002 § 5.3 subtracts a reported acknowledgement delay.
		double ExcessSeconds = 0.0;
		for (const FLocalOverrun& Overrun : LocalOverruns)
		{
			if (Overrun.Seconds > PendingRTTSampleSendSeconds && Overrun.Seconds <= PendingRTTSampleSeconds)
			{
				ExcessSeconds += Overrun.ExcessSeconds;
			}
		}
		// Before the first sample MinRTT is RFC 9002's placeholder and no floor.
		const FTimespan Excess = FTimespan::FromSeconds(ExcessSeconds);
		const FTimespan Floor = HasFirstSample() ? GetMinRTT() : FTimespan::Zero();
		bool bFloored = false;
		if (Excess > FTimespan::Zero() && Sample > Floor)
		{
			Sample = FMath::Max(Sample - Excess, Floor);
			bFloored = Sample == Floor;
		}

		// Acknowledgements arrive in packet order, so no later sample was sent before this one.
		LocalOverruns.RemoveAll([this](const FLocalOverrun& Overrun) { return Overrun.Seconds <= PendingRTTSampleSendSeconds; });

		// RFC 9002 § 5.3 subtracts a reported acknowledgement delay, up to the peer's declared maximum; beyond that the delay counts as the path's.
		// This bit carries no duration, so a sample above SRTT is barred instead, and the excuse is bounded in time: one sample a second is admitted
		// however often the peer reports.
		const bool bReceiverDelayed = HasRecentPeerProcessingCongestion(PendingRTTSampleSeconds) && Sample > GetSmoothedRoundTripTime()
			&& LastAdmittedRTTSampleSeconds.IsSet() && PendingRTTSampleSeconds - LastAdmittedRTTSampleSeconds.GetValue() < 1.0;

		// Strictly positive: a zero MinRTT could never grow, since growth is multiplicative.
		if (Sample > FTimespan::Zero() && !bDiscard && !bReceiverDelayed)
		{
			bPendingSampleFloored = bFloored;
			AddSample(Sample, bAppLimited, PendingRTTSampleSeconds);
			bPendingSampleFloored = false;
			LastAdmittedRTTSampleSeconds = PendingRTTSampleSeconds;
		}

		UE_LOGF(
			LogNetTraffic,
			VeryVerbose,
			"RTT update: Smoothed=%3.0f ms, LatestSample=%3.0f ms, MinRTT=%3.0f ms, Stall=%c, ReceiverDelayed=%c",
			GetSmoothedRoundTripTime().GetTotalMilliseconds(),
			Sample.GetTotalMilliseconds(),
			GetMinRTT().GetTotalMilliseconds(),
			bDiscard ? 'Y' : 'n',
			bReceiverDelayed ? 'Y' : 'n');
	}

	void FRoundTripTime::OnLocalFrameOverran(const double Now, const double ExcessSeconds)
	{
		const double Excess = FMath::Max(0.0, ExcessSeconds);
		LocalOverrunExcessTotalSeconds += Excess;

		if (LocalOverruns.Num() >= MaxLocalOverruns)
		{
			LocalOverruns.RemoveAt(0, EAllowShrinking::No);
		}
		LocalOverruns.Add(FLocalOverrun{Now, Excess});
	}

	void FRoundTripTime::OnPeerProcessingCongestion(const double Now)
	{
		// Latched for the NAKs that follow in the same header, which open the recovery from a flight that still holds the dropped packets. A report
		// alone, perhaps about keep-alives, reduces nothing.
		PeerProcessingCongestionSeconds = Now;
	}

	bool FRoundTripTime::HasRecentPeerProcessingCongestion(const double Now) const
	{
		if (!PeerProcessingCongestionSeconds.IsSet())
		{
			return false;
		}

		// One round trip bridges a NAK and the congestion-experienced bit for the same drop without excusing a later one.
		const double ValiditySeconds = GetSmoothedRoundTripTime().GetTotalSeconds();
		return (Now - PeerProcessingCongestionSeconds.GetValue()) <= ValiditySeconds;
	}

} // namespace UE::Net
