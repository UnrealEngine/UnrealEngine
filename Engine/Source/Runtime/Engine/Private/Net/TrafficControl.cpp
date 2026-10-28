// Copyright Epic Games, Inc. All Rights Reserved.

// Includes
#include "Net/TrafficControl.h"
#include "CoreGlobals.h"
#include "EngineLogs.h"
#include "HAL/IConsoleManager.h"
#include "Net/Core/Trace/NetTrace.h"

#include <cmath>
#include <inttypes.h>
#include <limits>

#if UE_BUILD_SHIPPING
# define LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL Verbose
#else
# define LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL VeryVerbose
#endif

DEFINE_LOG_CATEGORY_STATIC(LogNetCongestionControl, Log, LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL);
#undef LOG_NET_CONGESTION_CONTROL_MAX_LOG_LEVEL

#if defined(PVS_STUDIO)
// False positive, as for UE_LOGF in PvsStudioCodeAnalysis.h: V510 misses that FNameBuilder's operator* yields a TCHAR pointer.
//-V:LOG_CONGESTION_CONTROL(:510
#endif
#define LOG_CONGESTION_CONTROL(Level, Message, ...) \
	UE_LOGF( \
		LogNetCongestionControl, \
		Level, \
		"[%ls/%ls:%" PRIu32 ".%" PRIu32 "] " Message, \
		*FNameBuilder(DriverName), \
		*FNameBuilder(ConnectionName), \
		ConnectionHandle.GetParentConnectionId(), \
		ConnectionHandle.GetChildConnectionId() \
		__VA_OPT__(,) __VA_ARGS__)

FNetworkCongestionControl::FNetworkCongestionControl(double ConfiguredNetSpeed, uint32 MaxPackets) :
	Analyzer(this),
	MinRTT(10),
	NetSpeed(ConfiguredNetSpeed),
	MaxPacketsAllowedInFlight(MaxPackets)
{}

void FNetworkCongestionControl::UpdateMinRTT(double Timestamp)
{
	double LatestRTT = Analyzer.GetLatestRTT();
	if (LatestRTT <= MinRTT)
	{
		MinRTT = LatestRTT;
	}
	else
	{
		MinRTT = 0.9 * MinRTT + 0.1 * LatestRTT;
	}
}

double FNetworkCongestionControl::GetMinRTT() const
{
	return MinRTT;
}

void FNetworkCongestionControl::OnAck(const FAckSample& AckSample)
{
	Analyzer.OnAck(AckSample);
	UpdateMinRTT(AckSample.Timestamp);
}

bool FNetworkCongestionControl::IsReadyToSend(double Timestamp) const
{
	uint32 BytesInFlight = Analyzer.GetBytesInFlight();
	uint32 PacketsInFlight = Analyzer.GetPacketsInFlight();
	double CongestionWindow = GetCongestionWindow();
	if (BytesInFlight >= CongestionWindow || PacketsInFlight >= MaxPacketsAllowedInFlight)
	{
		UE_LOGF(LogNetTraffic, Verbose,
			"%" UINT64_FMT ": Not ready to send, BytesInFlight: %d, PacketsInFlight: %d, CongestionWindow: %f, MinRTT: %f",
			GFrameCounter, BytesInFlight, PacketsInFlight, CongestionWindow, GetMinRTT());
		return false;
	}

	UE_LOGF(LogNetTraffic, VeryVerbose,
		"BytesInFlight: %d, PacketsInFlight: %d, CongestionWindow: %f, MinRTT: %f",
		BytesInFlight, PacketsInFlight, CongestionWindow, GetMinRTT());
	return true;
}

void FNetworkCongestionControl::OnSend(const FSeqSample& SeqSample)
{
	Analyzer.OnSend(SeqSample);
}

double FNetworkCongestionControl::GetCongestionWindow() const
{
	return GetMinRTT() * NetSpeed;
}

FNetworkTrafficAnalyzer::FNetworkTrafficAnalyzer(FNetworkCongestionControl* InTrafficControlModule) :
	TrafficControlModule(InTrafficControlModule),
	OutPacketRecords(8),
	LatestUplinkBandwidth(0),
	LatestRTT(0),
	OutSeq(0),
	OutAckedSeq(0),
	BytesInFlight(0),
	bInitialized(false)
{}

void FNetworkTrafficAnalyzer::OnSend(const FSeqSample& SeqSample)
{
	SeqT Seq(SeqSample.Seq);

	if (!bInitialized || (Seq == OutSeq + SeqT(1)))
	{
		OutSeq = SeqT(Seq);

		// First packet sent
		if (!bInitialized)
		{
			OutAckedSeq = OutSeq - SeqT(1);
		}

		bInitialized = true;
		check(OutSeq != OutAckedSeq);
	}
	else
	{
		UE_LOGF(LogNet, Error, "Sending out of order packet, expected: %d, actual: %d", (OutSeq + SeqT(1)).Get(), Seq.Get());
		return;
	}

	BytesInFlight += SeqSample.PacketSize;
	OutPacketRecords.Enqueue(SeqSample);

	UE_LOGF(LogNet, VeryVerbose, "FNetworkTrafficAnalyzer::OnSend, BytesInFlight: %d, "
		"PacketsInFlight: %d, OutSeq: %d, OutAckedSeq: %d",
		BytesInFlight, GetPacketsInFlight(), OutSeq.Get(), OutAckedSeq.Get());
}

void FNetworkTrafficAnalyzer::OnAck(const FAckSample& AckSample)
{
	SeqT Ack(AckSample.Ack);

	int32 AckNum = SeqT::Diff(Ack, OutAckedSeq);
	if (AckNum <= 0)
	{
		return;
	}

	UE_LOGF(LogNet, VeryVerbose, "FNetworkTrafficAnalyzer::OnAck, Ack: %d, AckNum: %d",
		Ack.Get(), AckNum);

	check((OutAckedSeq + SeqT(1)) == SeqT(OutPacketRecords.Peek().Seq));

	// Process history acks
	for (int i = 1; i < AckNum; ++i)
	{
		const FSeqSample& PacketRecord = OutPacketRecords.Peek();
		BytesInFlight -= PacketRecord.PacketSize;
		OutPacketRecords.Pop();
	}

	// Process current ack
	const FSeqSample& PacketRecord = OutPacketRecords.Peek();
	check(Ack == SeqT(PacketRecord.Seq));
	BytesInFlight -= PacketRecord.PacketSize;
	LatestRTT = AckSample.Timestamp - PacketRecord.Timestamp;
	if (LatestRTT > 0)
	{
		LatestUplinkBandwidth = PacketRecord.PacketSize / LatestRTT;
	}
	OutPacketRecords.Pop();

	OutAckedSeq = Ack;

	UE_LOGF(LogNet, VeryVerbose, "FNetworkTrafficAnalyzer::OnAck, BytesInFlight: %d, "
		"PacketsInFlight: %d, LatestRTT: %f, LatestUplinkBandwidth: %f, OutSeq: %d, OutAckedSeq: %d",
		BytesInFlight, GetPacketsInFlight(), LatestRTT, LatestUplinkBandwidth, OutSeq.Get(), OutAckedSeq.Get());
}

namespace UE::Net
{
	static const char* StateString(FCongestionController::EState State)
	{
		switch (State)
		{
		case FCongestionController::EState::SlowStart:
			return "SlowStart";
		case FCongestionController::EState::RecoveryPeriod:
			return "Recovery";
		case FCongestionController::EState::CongestionAvoidance:
			return "CongAvoid";
		default:
			return "?";
		}
	}

	static char LimiterChar(const FCongestionController::ELimiter Limiter)
	{
		switch (Limiter)
		{
		case FCongestionController::ELimiter::CUBICWindow:
			return 'W';
		case FCongestionController::ELimiter::BDPCap:
			return 'B';
		case FCongestionController::ELimiter::PTOProbe:
			return 'P';
		case FCongestionController::ELimiter::ProportionalRateReduction:
			return 'R';
		default:
			return '?';
		}
	}

	/* static */ const FTimespan FRoundTripTime::MinRTTResetPeriod = FTimespan::FromSeconds(10); // Default inspired by draft-ietf-ccwg-bbr.

	FRoundTripTime::FRoundTripTime(const double Now)
		: LastMinRTTSampleTime(Now)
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

			if (bIsCleanSample || RTTSample < CurrentMinRTT) // Queueing only adds delay, so a lower sample is admitted whatever the flow was doing.
			{
				CurrentMinRTT = FMath::Min(CurrentMinRTT, RTTSample);
				NextMinRTT = FMath::Min(NextMinRTT, RTTSample);
				LastMinRTTSampleTime = NowSeconds;

				if (NextMinRTTResetTime <= NowSeconds) [[unlikely]]
				{
					NextMinRTTResetTime = NowSeconds + MinRTTResetPeriod.GetTotalSeconds();
					// Limit MinRTT growth during brief excursions.
					CurrentMinRTT = FMath::Min(NextMinRTT, CurrentMinRTT * MaxMinRTTGrowthFactor);
					NextMinRTT = RTTSample;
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
			NextMinRTTResetTime = NowSeconds + MinRTTResetPeriod.GetTotalSeconds();
			bHasFirstSample = true;
		}
	}

	FTimespan FRoundTripTime::GetMinRTTAge(const double NowSeconds) const
	{
		return FTimespan::FromSeconds(NowSeconds) - FTimespan::FromSeconds(LastMinRTTSampleTime);
	}

	static TAutoConsoleVariable<float> CVarCruiseGain(
		TEXT("net.CongestionControl.CruiseGain"),
		1.2f,
		TEXT("Gain on delivery rate times MinRTT for the in-flight cap between probes; the standing queue it permits is (gain - 1) x MinRTT. Must "
			 "exceed 1, or a cap below the path's rate measures only itself. Zero or less disables the cap, leaving the CUBIC window as the only limit."));

	/* static */ float FCongestionController::GetCruiseGain()
	{
		return CVarCruiseGain.GetValueOnAnyThread();
	}

	static TAutoConsoleVariable<float> CVarProbeGain(
		TEXT("net.CongestionControl.ProbeGain"),
		1.25f,
		TEXT("Multiplier on the cruise cap for a probe interval. Must add enough in flight to deliver measurably more when the path has it; BBR's "
			 "ProbeBW_UP adds a quarter. Values below 1 read as 1."));

	/* static */ float FCongestionController::GetProbeGain()
	{
		const float Gain = CVarProbeGain.GetValueOnAnyThread();
		return Gain >= 1.0f ? Gain : 1.0f; // A probe below the cruise cap would close it; NaN lands here too.
	}

	static TAutoConsoleVariable<bool> CVarReceiverPauseDetection(
		TEXT("net.CongestionControl.ReceiverPauseDetection"),
		true,
		TEXT("Whether an interval whose acknowledgements fall silent and resume with one for a packet older than the probe timeout is taken as the "
			 "receiver's pause and "
			 "excluded from startup's exit test, probe judgement and the rate estimate's retirement."));

	/* static */ bool FCongestionController::IsReceiverPauseDetectionEnabled()
	{
		return CVarReceiverPauseDetection.GetValueOnAnyThread();
	}

	// Per-round loss rate that counts as congestion; zero reduces on every loss, as CUBIC does. The default matches BBR.LossThresh's 2%,
	// draft-ietf-ccwg-bbr § 2.8.
	static TAutoConsoleVariable<float> CVarLossThresholdPercent(
		TEXT("net.CongestionControl.LossThresholdPercent"),
		2.0f,
		TEXT("Loss rate over a round trip, in percent, from which loss is congestion and reduces the window."));

	/* static */ float FCongestionController::GetLossThresholdPercent()
	{
		const float Threshold = CVarLossThresholdPercent.GetValueOnAnyThread();
		return Threshold > 0.0f ? Threshold : 0.0f; // NaN lands here too.
	}

	// Above RFC 7661 § 4.2's 1 second, so a single hitch cannot empty the window and define the measured capacity.
	/* static */ const FTimespan FCongestionController::PipeACKSamplingPeriodFloor = FTimespan::FromSeconds(3);
	/* static */ const FTimespan FCongestionController::NonValidatedPhaseLimit = FTimespan::FromMinutes(5);

	FDeliveryRate::FDeliveryRate(const double NowSeconds)
	{
		DeliveredPerRTT.Empty(NowSeconds); // Unmeasured, not seeded: no basis for a cap yet.
		RateBytesPerSecond.Empty(NowSeconds);
		IntervalStartSeconds = NowSeconds;
	}

	void FSendSpan::Add(const double SendTimeSeconds)
	{
		EarliestSeconds = bHasSample ? FMath::Min(EarliestSeconds, SendTimeSeconds) : SendTimeSeconds;
		LatestSeconds = bHasSample ? FMath::Max(LatestSeconds, SendTimeSeconds) : SendTimeSeconds;
		bHasSample = true;
	}

	void FDeliveryRate::AddBytes(const uint32 Bytes, const double SendTimeSeconds)
	{
		AckedBytesThisInterval += Bytes;
		if (Bytes > 0 && SendTimeSeconds >= 0.0)
		{
			AckedSendSpan.Add(SendTimeSeconds);
		}
	}

	void FDeliveryRate::OnSamplePeriodEnd(
		const FTimespan SamplingPeriod, const double NowSeconds, const bool bMayRetire, const double WallNowSeconds)
	{
		const uint32 Sample = static_cast<uint32>(
			FMath::Clamp<uint64>(AckedBytesThisInterval, 0, std::numeric_limits<uint32>::max()));
		const double WallNow = WallNowSeconds >= 0.0 ? WallNowSeconds : NowSeconds;
		const double IntervalSeconds = GetRateIntervalSeconds(WallNow);
		const double Rate = IntervalSeconds > 0.0 ? static_cast<double>(Sample) / IntervalSeconds : 0.0;

		if (bMayRetire)
		{
			DeliveredPerRTT.Update(Sample, SamplingPeriod, NowSeconds);
			RateBytesPerSecond.Update(Rate, SamplingPeriod, NowSeconds);
		}
		else
		{
			DeliveredPerRTT.UpdateWithoutAging(Sample, NowSeconds);
			RateBytesPerSecond.UpdateWithoutAging(Rate, NowSeconds);
		}

		AckedBytesThisInterval = 0;
		IntervalStartSeconds = WallNow;
		AckedSendSpan.Reset();
	}

	double FDeliveryRate::GetRateIntervalSeconds(const double WallNowSeconds) const
	{
		const double SendSpanSeconds = AckedSendSpan.GetSeconds();
		return FMath::Max(WallNowSeconds - IntervalStartSeconds, SendSpanSeconds);
	}

	bool FDeliveryRate::IsIntervalBelowHalfRetained(const double WallNowSeconds) const
	{
		// As a rate, so a round trip that shortened once a queue drained does not read as lean. draft-ietf-ccwg-bbr judges application-limited
		// intervals by delivery rate for the same reason.
		const TOptional<double> Retained = RateBytesPerSecond.Get();
		const double IntervalSeconds = GetRateIntervalSeconds(WallNowSeconds);
		return Retained.IsSet() && IntervalSeconds > 0.0 && (static_cast<double>(AckedBytesThisInterval) / IntervalSeconds) * 2.0 < Retained.GetValue();
	}

	FCongestionController::FCongestionController(
		const FName InDriverName,
		const FName InConnectionName,
		const FConnectionHandle InConnectionHandle,
		const uint32 InNetTraceId,
		const double Now)
		: RTTTracker(Now)
		, DeliveryRateTracker(Now)
		, Unbound{0.0, Now}
		, AppLimited{0.0, Now}
		, PTODeadlineTimeSeconds(Now + 1.0)
		, DriverName(InDriverName)
		, ConnectionName(InConnectionName)
		, ConnectionHandle(InConnectionHandle)
		, NetTraceId(InNetTraceId)
	{
	}

	FCongestionController::FSendAllowance FCongestionController::GetSendAllowance(const double Now) const
	{
		const uint32 CongestionWindowBytes = GetCongestionWindow();
		const TOptional<uint32> BDPCapBytes = GetBDPCap();
		const uint32 Window = BDPCapBytes.IsSet() ? FMath::Min(CongestionWindowBytes, BDPCapBytes.GetValue()) : CongestionWindowBytes;

		FSendAllowance Allowance;
		Allowance.Bytes = Window > BytesInFlight ? Window - BytesInFlight : 0;

		if (IsProportionalRateReductionActive())
		{
			// RFC 9937 replaces the window term during recovery; the cap stays, since it bounds queueing delay rather than reacting to loss.
			const uint32 CapBytes = BDPCapBytes.IsSet()
				? (BDPCapBytes.GetValue() > BytesInFlight ? BDPCapBytes.GetValue() - BytesInFlight : 0)
				: ProportionalRateReduction.GetSendAllowance();
			Allowance.Bytes = FMath::Min(ProportionalRateReduction.GetSendAllowance(), CapBytes);

			// One segment exempt from the cap until the period's first send, so RFC 9937 § 6.2's forced fast retransmit survives a cap tighter than
			// the flight size.
			bool bForcedRetransmit = false;
			if (ProportionalRateReduction.IsAwaitingFirstSend())
			{
				const uint32 ForcedBytes = FMath::Min(ProportionalRateReduction.GetSendAllowance(), SegmentSizeBytes);
				bForcedRetransmit = ForcedBytes > Allowance.Bytes;
				Allowance.Bytes = FMath::Max(Allowance.Bytes, ForcedBytes);
			}

			// The exemption is reported as itself rather than as the cap it overrode.
			Allowance.Limiter = !bForcedRetransmit && Allowance.Bytes < ProportionalRateReduction.GetSendAllowance()
				? ELimiter::BDPCap
				: ELimiter::ProportionalRateReduction;
		}
		else
		{
			Allowance.Limiter = BDPCapBytes.IsSet() && BDPCapBytes.GetValue() < CongestionWindowBytes
				? ELimiter::BDPCap
				: ELimiter::CUBICWindow;
		}

		if (Allowance.Bytes < SegmentSizeBytes && PTODeadlineTimeSeconds <= Now) [[unlikely]]
		{
			// OnSend() raises the backoff and re-arms the deadline when the probe actually sends.
			Allowance.Bytes = 2 * SegmentSizeBytes;
			Allowance.Limiter = ELimiter::PTOProbe;
		}

		return Allowance;
	}


	TOptional<uint32> FCongestionController::GetBDPCap() const
	{
		const TOptional<double> RateBytesPerSecond = DeliveryRateTracker.GetBytesPerSecond();
		if (!RateBytesPerSecond.IsSet())
		{
			return {}; // No measurement, no cap. RFC 7661 § 4.2.
		}

		const float CruiseGain = GetCruiseGain();
		if (!(CruiseGain > 0.0f))
		{
			return {}; // Disabled by configuration; NaN lands here too.
		}

		// A rate does not depend on the round trip it was measured over, so this is the BDP at MinRTT, without the queue a larger window built.
		// Floored at the initial window, which may be sent with no measurement at all: a cap below it would subtract throughput without adding
		// information, while a path whose product is that small still gets a bound.
		const double RateTimesMinRTT = RateBytesPerSecond.GetValue() * RTTTracker.GetMinRTT().GetTotalSeconds();
		const double Gain = bInStartup ? StartupGain : (bProbingBandwidth ? CruiseGain * GetProbeGain() : CruiseGain);
		return static_cast<uint32>(FMath::Clamp<double>(
			Gain * RateTimesMinRTT + ExtraAckedFilter.Get().Get(0u),
			InitialWindowBytes,
			static_cast<double>(std::numeric_limits<uint32>::max()))); // The gain is unbounded configuration.
	}

	void FCongestionController::BeginDeliveryInterval(const double Now)
	{
		DeliveryRateTracker.BeginSamplePeriod(Now);
		bDeliveryIntervalCloseDue = false;
		bSendingMeasuredPathThisInterval = false;
		bSendingMeasuredPathLastInterval = false;
		bSendingAtFloorThisInterval = false;
		bSendingAtFloorLastInterval = false;
		// The pause mark is kept: a restart in the acknowledgement that detected it would otherwise lose it before the sample it describes is judged.
	}

	void FCongestionController::BeginUnsampledDeliveryInterval(const double Now)
	{
		// For an interval that will not be sampled: one in recovery, or the one open across a recovery period's end. A pause mark set during it
		// describes nothing that will be judged, and kept it would read the next ordinary interval as paused.
		BeginDeliveryInterval(Now);
		bReceiverPausedThisInterval = false;
	}

	void FCongestionController::EndPipeACKSamplePeriod(const double Now)
	{
		// The sample may age earlier ones out only if its interval measured the path rather than this sender: cap-limited, acknowledged with a queue
		// standing (without one the sender fell short of its own cap). Acknowledgements answer sends a round trip old, so the interval judged is the
		// one before.
		const bool bQueueStanding =
			RTTTracker.GetSmoothedRoundTripTime().GetTotalSeconds() - RTTTracker.GetMinRTT().GetTotalSeconds() > MaxAckDelaySeconds;
		const bool bMayRetire = bSendingMeasuredPathLastInterval && bQueueStanding && !bReceiverPausedThisInterval;
		const double BoundNow = GetBoundClockSeconds(Now);
		DeliveryRateTracker.OnSamplePeriodEnd(GetPipeACKSamplingPeriod(), BoundNow, bMayRetire, /*WallNowSeconds*/ Now);

		ScheduleBandwidthProbe(BoundNow, bQueueStanding);

		// Classify the interval now beginning, under the gain just chosen.
		const TOptional<uint32> CapNow = GetBDPCap();
		bSendingMeasuredPathLastInterval = bSendingMeasuredPathThisInterval;
		bSendingMeasuredPathThisInterval = CapNow.IsSet() && CapNow.GetValue() < WindowBytes;
		bSendingAtFloorLastInterval = bSendingAtFloorThisInterval;
		bSendingAtFloorThisInterval = !CapNow.IsSet() || CapNow.GetValue() <= InitialWindowBytes;
		bReceiverPausedThisInterval = false;
	}

	void FCongestionController::CloseDeliveryInterval(const double Now)
	{
		bDeliveryIntervalCloseDue = false;

		// RFC 7661 § 4.2: no pipeACK samples during recovery, except the first interval to end there; see bFirstIntervalInRecovery.
		if (!IsInRecoveryPeriod())
		{
			UpdatePipeACKRetention(Now); // Before the sample consumes this interval's bytes.
			UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);
			EndPipeACKSamplePeriod(Now);
		}
		else
		{
			if (bFirstIntervalInRecovery)
			{
				DeliveryRateTracker.OnSamplePeriodEnd(GetPipeACKSamplingPeriod(), GetBoundClockSeconds(Now), /*bMayRetire*/ false, Now);
			}
			bFirstIntervalInRecovery = false;
			BeginUnsampledDeliveryInterval(Now);
		}
	}

	void FCongestionController::ScheduleBandwidthProbe(const double BoundNow, const bool bQueueStanding)
	{
		// Cruising alone climbs by at most the cruise gain's margin per interval, and not at all once a queue stands. The probe is one interval at
		// the probe gain, at most once per sampling period, while pushing on a limit with no queue standing: a cruise gain above one queues at the
		// bottleneck whenever the cap is at the path. draft-ietf-ccwg-bbr's ProbeBW_UP, without the pacer or a DOWN phase.
		const double Rate = DeliveryRateTracker.GetBytesPerSecond().Get(0.0);
		if (bInStartup)
		{
			UpdateStartup(Rate);
		}
		else if (bProbingBandwidth)
		{
			bProbingBandwidth = false;
			bProbeSentLastInterval = true;
		}
		else if (bProbeSentLastInterval)
		{
			// The probe's acknowledgements land in this interval. More than half of what the probe added (an eighth above the estimate it set out from, at
			// the default gain) is followed at once: a tick-quantized interval need not deliver the whole addition.
			bProbeSentLastInterval = false;
			const double FollowThreshold = 1.0 + (GetProbeGain() - 1.0) / 2.0;
			if (bReceiverPausedThisInterval)
			{
				// Answered across the receiver's pause: inconclusive, and eligible again as soon as no queue stands.
			}
			else if (!bIsAppLimited && Rate > FollowThreshold * RateBeforeProbeBytesPerSecond)
			{
				BeginBandwidthProbe(Rate);
			}
			else
			{
				NextBandwidthProbeBoundSeconds = BoundNow + GetPipeACKSamplingPeriod().GetTotalSeconds();
			}
		}
		else if (!bIsAppLimited && !bQueueStanding && BoundNow >= NextBandwidthProbeBoundSeconds)
		{
			BeginBandwidthProbe(Rate);
		}
	}

	void FCongestionController::UpdateStartup(const double Rate)
	{
		// Ends when three pushing intervals in a row find less than a quarter more than the best so far; a flow the cap holds free of loss never
		// leaves slow start, so the state cannot mark the end. draft-ietf-ccwg-bbr's full_bw_count.
		if (bIsAppLimited)
		{
			return; // Measures demand, not the path.
		}
		// The interval this sample measures, as classified when it was sent. Window bound, as after a survived loss, the rate measures the window; at
		// the floor, nothing above the initial window. Either way the cap the gain sets is not what bound, so a flat reading says nothing about the
		// path; nor does one taken across the receiver's pause.
		if (!bSendingMeasuredPathLastInterval || bSendingAtFloorLastInterval || bReceiverPausedThisInterval)
		{
			return;
		}
		if (Rate >= 1.25 * StartupBestRateBytesPerSecond)
		{
			StartupBestRateBytesPerSecond = Rate;
			StartupIntervalsWithoutGrowth = 0;
		}
		else if (++StartupIntervalsWithoutGrowth >= 3)
		{
			// Judged like a probe, by the interval that acknowledges this one.
			bInStartup = false;
			RateBeforeProbeBytesPerSecond = Rate;
			bProbeSentLastInterval = true;
		}
	}

	void FCongestionController::BeginBandwidthProbe(const double Rate)
	{
		bProbingBandwidth = true;
		RateBeforeProbeBytesPerSecond = Rate;
	}

	void FCongestionController::OnSend(const FPacketId PacketId, const uint32 NumBytes, const bool bContainsData, const double Now)
	{
		if (!ensure(std::numeric_limits<uint32>::max() - BytesInFlight >= NumBytes))
		{
			return;
		}

		// The tick's acknowledgements are all in by the time it sends.
		CommitPendingRTTSample(Now);
		bExtraAckedSkipBatch = false;
		if (bDeliveryIntervalCloseDue)
		{
			CloseDeliveryInterval(Now);
		}

		if (!DeliveryIntervalEndPacketId.IsSet())
		{
			DeliveryIntervalEndPacketId = PacketId;
		}

		// Tracked and timed, but not in flight. RFC 9002 § B.2.
		const uint32 FlightBytes = bContainsData ? NumBytes : 0;
		const int32 MapSize = Packets.Num();
		Packets.Emplace(PacketId, FSentPacket{FlightBytes, Now, LocalOverrunExcessTotalSeconds, DataPacketsRetired});
		ensure(Packets.Num() == MapSize + 1);
		const bool bHadBytesInFlight = BytesInFlight > 0;
		BytesInFlight += FlightBytes;
		DataPacketsInFlight += FlightBytes > 0 ? 1 : 0;
		LastSentPacketId = PacketId;
		RateLimitedIncrease.OnFlightSizeUpdated(BytesInFlight);

		if (BytesInFlight > WindowBytes) [[unlikely]]
		{
			LOG_CONGESTION_CONTROL(
				Verbose,
				"Sent packet exceeds congestion window. Window:%7" PRIu32 ", In flight:%7" PRIu32,
				WindowBytes,
				BytesInFlight);
		}

		if (IsInRecoveryPeriod())
		{
			if (!FirstPacketIdDuringRecoveryPeriod.IsSet())
			{
				FirstPacketIdDuringRecoveryPeriod = PacketId;
			}

			if (FlightBytes > 0) // Only a transmission clears the SafeACK bound.
			{
				ProportionalRateReduction.OnSend(FlightBytes); // RFC 9937 § 6.3
			}
		}

		UpdateBoundedness(/*bIsSendOpportunity*/ false, Now); // A send can only bind; OnFlushEnd() judges whether the flush left the window unfilled.

		if (!bHadBytesInFlight)
		{
			PTODeadlineTimeSeconds = Now + CalculateProbeTimeout().GetTotalSeconds(); // Nothing in flight disarms the timer; this send arms it. RFC 9002 § A.8.
		}
		else if (PTODeadlineTimeSeconds <= Now)
		{
			UpdateProbeTimeout(/*bIsSending*/ true, Now);
		}
	}

	void FCongestionController::OnFlushEnd(const double Now)
	{
		CommitPendingRTTSample(Now);
		bExtraAckedSkipBatch = false;
		// An idle longer than the window retires the allowance, since it brings no acknowledgement to do so; a silence within the window, a hitch, keeps
		// it, as the draft's round-counted filter would.
		if (LastAckReceivedTimeSeconds.IsSet() && Now - LastAckReceivedTimeSeconds.GetValue() > GetExtraAckedWindowSeconds())
		{
			ExtraAckedFilter.Empty(Now);
		}
		if (bDeliveryIntervalCloseDue)
		{
			CloseDeliveryInterval(Now);
		}
		UpdateBoundedness(/*bIsSendOpportunity*/ true, Now);
	}

	void FCongestionController::OnLocalFrameOverran(const double Now, const double ExcessSeconds)
	{
		LocalOverrunExcessTotalSeconds += FMath::Max(0.0, ExcessSeconds);
	}

	void FCongestionController::OnAck(const FPacketId PacketId, double Now)
	{
		LOG_CONGESTION_CONTROL(VeryVerbose, "ACK Packet %" PRIu64, uint64(PacketId));

		FSentPacket Packet;
		if (!Packets.RemoveAndCopyValue(PacketId, Packet))
		{
			// Not outstanding: already acknowledged or declared lost.
			return;
		}
		const uint32 NumBytes = Packet.FlightBytes;
		CloseLossRoundIfPassed(PacketId);

		const bool bLossAcrossGap = NumLossesSinceLastAck >= 2; // RFC 9002 § 7.6.2.
		NumLossesSinceLastAck = 0;

		if (IsPersistentCongestion(NumBytes > 0 ? Packet.SendTimeSeconds : Now, Now)) // A keep-alive's silence is not data unacknowledged.
		{
			// A stalled receiver leaves the path healthy: reduce as for the receiver's own drops rather than collapse.
			const bool bPeerStall = !bLossAcrossGap || (HasRecentPeerProcessingCongestion(Now) && IsPathQueueingLow());
			bDiscardPendingRTTSample = true; // The stall is not path delay.

			LOG_CONGESTION_CONTROL(Verbose, "Detected Persistent Congestion; PeerStall=%c", bPeerStall ? 'Y' : 'n');

			if (!bPeerStall)
			{
				if (IsInRecoveryPeriod())
				{
					EndRecoveryPeriod(Now);
				}

				bInStartup = false; // A collapse leaves startup nothing to grow from.
				StartSlowStartPeriod(Now);
			}
			else if (!IsInRecoveryPeriod())
			{
				StartRecoveryPeriod(Now, "PeerStall", /*bAttributedToPeer*/ true);
			}
		}

		if (NumBytes > 0 && IsReceiverPause(Packet.SendTimeSeconds, bLossAcrossGap, Now))
		{
			bReceiverPausedThisInterval = true; // The batch's first acknowledgement sees the gap; the rest see none.
		}

		UpdateExtraAcked(NumBytes, Now); // Before the excess below is brought up to date: it tells a batch the sender's own frame made.

		LastAckReceivedTimeSeconds = Now;
		LocalOverrunExcessAtLastAckSeconds = LocalOverrunExcessTotalSeconds;

		DeliveryRateTracker.AddBytes(NumBytes, Packet.SendTimeSeconds);

		if (DeliveryIntervalEndPacketId.IsSet() && PacketId >= DeliveryIntervalEndPacketId.GetValue())
		{
			if (PacketId == DeliveryIntervalEndPacketId.GetValue())
			{
				bDeliveryIntervalCloseDue = true; // Closed once the tick's remaining acknowledgements are in, so none is credited to the next interval.
			}
			else
			{
				BeginDeliveryInterval(Now); // The tracked packet was lost.
			}
			DeliveryIntervalEndPacketId.Reset();
		}

		ConsiderPacketRTT(PacketId, Packet, Now);
		UpdateProbeTimeout(/*bIsSending*/ false, Now); // RFC 9002 § 6.2.1.

		if (ensure(NumBytes <= BytesInFlight))
		{
			BytesInFlight -= NumBytes;
			if (NumBytes > 0)
			{
				DataPacketsInFlight = DataPacketsInFlight > 0 ? DataPacketsInFlight - 1 : 0;
				++DataPacketsRetired;
			}
		}
		else
		{
			// Unexpected, but at least try to reset to a consistent state.
			Packets.Reset();
			BytesInFlight = 0;
			DataPacketsInFlight = 0;
		}

		RateLimitedIncrease.OnFlightSizeUpdated(BytesInFlight);

		UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);

		switch (GetState())
		{
		case EState::SlowStart: // RFC 9002 § 7.3.1
		{
			const uint32 IncreasedBytes =
				WindowBytes + FMath::Min<uint32>(NumBytes, std::numeric_limits<uint32>::max() - WindowBytes); // Saturating add
			// Grows whether or not the flow is window bound, limit(maxFS) bounding it. draft-ietf-ccwg-ratelimited-increase § 3.
			WindowBytes = FRateLimitedIncrease::ApplyLimit(WindowBytes, IncreasedBytes, RateLimitedIncrease.GetSlowStartLimitBytes());
			if (WindowBytes >= SlowStartThresholdBytes)
			{
				WindowPriorBytes = WindowBytes; // An exit without a loss event. RFC 9438 § 4.10.
				StartCongestionAvoidancePeriod(Now);
			}

			break;
		}

		case EState::RecoveryPeriod: // RFC 9002 § 7.3.2
			if (FirstPacketIdDuringRecoveryPeriod.IsSet() && PacketId >= FirstPacketIdDuringRecoveryPeriod.GetValue())
			{
				// RFC 9937 § 6.4 leaves the window on the target. Raise-only, and exempt from limit(maxFS), which bounds growth rather than a restore.
				if (IsProportionalRateReductionActive())
				{
					WindowBytes = FMath::Max(WindowBytes, SlowStartThresholdBytes);
				}

				EndRecoveryPeriod(Now);
				StartCongestionAvoidancePeriod(Now);
			}
			else
			{
				// RFC 9937 § 6.2; the ACK that ends the period is excluded.
				ProportionalRateReduction.OnDelivery(NumBytes, BytesInFlight, SlowStartThresholdBytes, SegmentSizeBytes);
			}

			break;

		case EState::CongestionAvoidance: // RFC 9438 § 4.3
			UpdateWindow(NumBytes, Now);
			break;
		}

		UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);

		UpdateWindowValidation(Now); // After both of its inputs: the window above, pipeACK earlier in this ACK.

		if (UE_LOG_ACTIVE(LogNetCongestionControl, VeryVerbose))
		{
			const FSendAllowance Allowance = GetSendAllowance(Now);

			const FTimespan SRTT = RTTTracker.GetSmoothedRoundTripTime();
			const FTimespan RTTVar = RTTTracker.GetVariance();
			const FTimespan MinRTT = RTTTracker.GetMinRTT();
			const FTimespan MinRTTAge = RTTTracker.GetMinRTTAge(Now);
			const FTimespan QueueTime = SRTT - MinRTT; // Can go negative, since the two are sampled differently.

			LOG_CONGESTION_CONTROL(
				VeryVerbose,
				"Window: "
				"State=%-9s"
				", Lim=%c"
				", Win=%6" PRIu32
				", BDPCap=%6" PRIu32
				", InFlight=%6" PRIu32
				", Avail=%6" PRIu32
				", PipeAck=%6" PRIu32
				", Rate=%7.0f"
				", Startup=%c"
				", Probe=%c"
				", Reno=%6.0f"
				", Wmax=%6" PRIu32
				", Prr=%6" PRIu32
				", Bound=%c"
				", AppLim=%c"
				", Retain=%c"
				", SRTT=%3.0fms"
				", Var=%2.0fms"
				", MinRTT=%3.0fms"
				", MinRTTAge=%3.1fs" // Seconds!
				", Queue=%3.0fms"
				", Measured=%c"
				", Validated=%c"
				", PTOCount=%" PRIu32,
				StateString(GetState()),
				LimiterChar(Allowance.Limiter),
				WindowBytes,
				GetBDPCap().Get(0),
				BytesInFlight,
				Allowance.Bytes,
				DeliveryRateTracker.GetBytesDeliveredPerRTT().Get(0),
				DeliveryRateTracker.GetBytesPerSecond().Get(0.0),
				bInStartup ? 'Y' : 'n',
				bProbingBandwidth ? 'Y' : 'n',
				RenoWindowEstimateBytes,
				WindowMaxBytes,
				IsProportionalRateReductionActive() ? ProportionalRateReduction.GetSendAllowance() : 0,
				bIsCwndBound ? 'Y' : 'n',
				bIsAppLimited ? 'Y' : 'n',
				bIsRetainingPipeACK ? 'Y' : 'n',
				SRTT.GetTotalMilliseconds(),
				RTTVar.GetTotalMilliseconds(),
				MinRTT.GetTotalMilliseconds(),
				MinRTTAge.GetTotalSeconds(), // This one is in seconds!
				QueueTime.GetTotalMilliseconds(),
				DeliveryRateTracker.GetBytesDeliveredPerRTT().IsSet() ? 'Y' : 'n',
				NonValidatedSinceSeconds.IsSet() ? 'n' : 'Y',
				PTOCount);
		}
	}

	void FCongestionController::TraceState(const double Now) const
	{
#if UE_NET_TRACE_ENABLED
		// The macro's own check is compile-time only.
		if (FNetTrace::GetTraceVerbosity() < static_cast<uint32>(ENetTraceVerbosity::Verbose))
		{
			return;
		}

		const uint16 TraceConnectionId = static_cast<uint16>(ConnectionHandle.GetParentConnectionId());
		const FSendAllowance Allowance = GetSendAllowance(Now);
		const FTimespan SRTT = RTTTracker.GetSmoothedRoundTripTime();
		const FTimespan MinRTT = RTTTracker.GetMinRTT();
		const double QueueMS = FMath::Max(0.0, (SRTT - MinRTT).GetTotalMilliseconds());

		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.WindowBytes,
			WindowBytes, ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.BDPCapBytes,
			GetBDPCap().Get(0), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.BytesInFlight,
			BytesInFlight, ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.SendAllowanceBytes,
			Allowance.Bytes, ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.PipeACKBytes,
			DeliveryRateTracker.GetBytesDeliveredPerRTT().Get(0), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.SmoothedRTTMs,
			static_cast<uint32>(SRTT.GetTotalMilliseconds()), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.MinRTTMs,
			static_cast<uint32>(MinRTT.GetTotalMilliseconds()), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.QueueDelayMs,
			static_cast<uint32>(QueueMS), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.Limiter,
			static_cast<uint32>(Allowance.Limiter), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.State,
			static_cast<uint32>(State), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.Phase,
			static_cast<uint32>(GetPhase()), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.ExtraAckedBytes,
			ExtraAckedFilter.Get().Get(0u), ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.PTOCount,
			PTOCount, ENetTraceVerbosity::Verbose);
		UE_NET_TRACE_PACKET_STATSCOUNTER(NetTraceId, TraceConnectionId, CongestionControl.ToleratedLosses,
			ToleratedLosses, ENetTraceVerbosity::Verbose);
#endif
	}

	void FCongestionController::UpdateWindow(const uint32 AckedBytes, const double Now)
	{
		// The target is the window one RTT ahead, clamped to at most half the window again. RFC 9438 § 4.2.
		const uint32 MaxTargetBytes = MaxWindowAfterRoundTripBytes(WindowBytes);
		uint32 TargetBytes = FMath::Clamp<uint32>(
			CalculateWindowBytes(Now + RTTTracker.GetSmoothedRoundTripTime().GetTotalSeconds(), Now),
			WindowBytes,
			MaxTargetBytes);

		// Saturating, matching the slow-start increase. RFC 9438 § 4.4 & 4.5.
		const uint32 CubicIncreaseBytes = static_cast<uint32>(FMath::RoundToInt64(
			static_cast<double>(AckedBytes) * (TargetBytes - WindowBytes) / WindowBytes));
		const uint32 NewCubicWindowBytes =
			WindowBytes + FMath::Min<uint32>(CubicIncreaseBytes, std::numeric_limits<uint32>::max() - WindowBytes);

		// Alpha becomes 1 once W_est reaches cwnd_prior. RFC 9438 § 4.3.
		const double UseAlpha = (RenoWindowEstimateBytes >= WindowPriorBytes) ? 1.0 : Alpha;
		const double RenoWindowEstimateNextBytes =
			RenoWindowEstimateBytes
			+ UseAlpha * SegmentSizeBytes * (static_cast<double>(AckedBytes) / WindowBytes);

		// limit(maxFS) bounds both, since W_est advances per ACK where W_cubic(t)'s clock already excludes unbound time. draft-ietf-ccwg-ratelimited-increase § 3.
		const uint32 LimitBytes = RateLimitedIncrease.GetCongestionAvoidanceLimitBytes(SegmentSizeBytes);

		RenoWindowEstimateBytes = FMath::Max(RenoWindowEstimateBytes, FMath::Min(RenoWindowEstimateNextBytes, static_cast<double>(LimitBytes)));

		// The higher of W_cubic(t) and W_est. RFC 9438 § 4.2, 4.3.
		const uint32 RenoWindowBytes = static_cast<uint32>(FMath::Min(RenoWindowEstimateBytes, static_cast<double>(std::numeric_limits<uint32>::max())));
		WindowBytes = FRateLimitedIncrease::ApplyLimit(WindowBytes, FMath::Max(NewCubicWindowBytes, RenoWindowBytes), LimitBytes);
	}

	uint32 FCongestionController::CalculateWindowBytes(const double TargetTimeSeconds, const double Now) const
	{
		// Two timestamps: asking about a future point on the curve must not accrue unbound duration.
		static_assert(CBytes > 0, "Cannot divide by zero, nor have a negative denominator");
		const double K = std::cbrt((static_cast<double>(WindowMaxBytes) - WindowAtEpochBytes) / CBytes);
		ensure(TargetTimeSeconds >= TimeEpochSeconds);
		double TimeSeconds = FMath::Max<double>(0.0, TargetTimeSeconds - TimeEpochSeconds);
		const double UnboundSeconds = GetUnboundDurationSeconds(Now);
		if (UnboundSeconds < TimeSeconds) [[likely]]
		{
			TimeSeconds -= UnboundSeconds;
		}
		else
		{
			TimeSeconds = 0.0;
		}

		const double WindowAtTimeBytes = CBytes * FMath::Pow<double>(TimeSeconds - K, 3) + WindowMaxBytes; // W_cubic(t)
		ensure(WindowAtTimeBytes >= 0.0);
		return static_cast<uint32>(FMath::Clamp<double>(WindowAtTimeBytes, 0.0, std::numeric_limits<uint32>::max()));
	}

	void FCongestionController::OnNak(const FPacketId PacketId, const double Now)
	{
		LOG_CONGESTION_CONTROL(VeryVerbose, "NAK Packet %" PRIu64, uint64(PacketId));

		FSentPacket Packet;
		if (!Packets.RemoveAndCopyValue(PacketId, Packet))
		{
			return; // Duplicate NAK.
		}
		const uint32 NumBytes = Packet.FlightBytes;

		// A packet that carried no data was never in flight, so its loss is not a congestion event; reducing from a flight of nothing would floor
		// the window on a lost keep-alive. RFC 9002 § B.8.
		const bool bWasInFlight = NumBytes > 0;
		if (bWasInFlight)
		{
			++NumLossesSinceLastAck;
		}

		if (DeliveryIntervalEndPacketId.IsSet() && DeliveryIntervalEndPacketId.GetValue() <= PacketId)
		{
			// The tracked packet was lost, and the interval its acknowledgement would have ended with it.
			DeliveryIntervalEndPacketId.Reset();
			BeginDeliveryInterval(Now);
		}

		UpdateProbeTimeout(/*bIsSending*/false, Now);
		CloseLossRoundIfPassed(PacketId); // A lost keep-alive sent after the round closes it as an acknowledged one would.

		if (!bWasInFlight)
		{
			return;
		}

		if (ensure(NumBytes <= BytesInFlight))
		{
			BytesInFlight -= NumBytes;
			DataPacketsInFlight = DataPacketsInFlight > 0 ? DataPacketsInFlight - 1 : 0;
			++DataPacketsRetired;
		}
		else
		{
			// Unlikely, but try to remain consistent.
			Packets.Reset();
			BytesInFlight = 0;
			DataPacketsInFlight = 0;
		}

		RateLimitedIncrease.OnFlightSizeUpdated(BytesInFlight);

		if (!JudgeLoss(PacketId, Packet))
		{
			// Nothing to adjust; an open recovery period keeps RFC 9937 § 6.2's bound.
			++ToleratedLosses;
			if (IsInRecoveryPeriod())
			{
				ProportionalRateReduction.OnLoss();
			}
			LOG_CONGESTION_CONTROL(Verbose, "Loss tolerated; LossRound=%" PRIu32 "/%" PRIu32, LossRoundLostPackets, LossRoundFlightPackets);
			UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);
			return;
		}

		bInStartup = false; // draft-ietf-ccwg-bbr § 5.3.1.3's loss exit, on the same test.

		if (!IsInRecoveryPeriod())
		{
			StartRecoveryPeriod(Now, "Nak");
		}
		else if (FirstPacketIdDuringRecoveryPeriod.IsSet() && PacketId >= FirstPacketIdDuringRecoveryPeriod.GetValue())
		{
			// Sent after the period began, so its loss is a new congestion event. RFC 9002 § B.6.
			EndRecoveryPeriod(Now);
			StartCongestionAvoidancePeriod(Now);
			StartRecoveryPeriod(Now, "NakInRecovery");
		}

		ProportionalRateReduction.OnLoss(); // After Begin(), which clears the flag on the opening path. RFC 9937 § 6.2.

		UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);
	}

	void FCongestionController::OnCongestionNotification(const double Now)
	{
		// Latched for the NAKs that follow in the same header, which open the recovery from a flight that still holds the dropped packets. A report
		// alone, perhaps about keep-alives, reduces nothing.
		PeerProcessingCongestionSeconds = Now;
	}

	void FCongestionController::CloseLossRoundIfPassed(const FPacketId PacketId)
	{
		// A packet sent after the round opened was acknowledged or lost: a round trip has passed. draft-ietf-ccwg-bbr § 5.5.10.3's loss_round_start.
		if (LossRoundLastPacketId.IsSet() && PacketId > LossRoundLastPacketId.GetValue())
		{
			LossRoundLastPacketId.Reset();
			LossRoundFlightPackets = 0;
			LossRoundLostPackets = 0;
		}
	}

	bool FCongestionController::JudgeLoss(const FPacketId PacketId, const FSentPacket& Packet)
	{
		// draft-ietf-ccwg-bbr § 5.5.10.2's IsInflightTooHigh() over the round, whose flight is everything in flight since the lost packet was sent:
		// outstanding now, plus retired since, the lost packet itself included. Two losses at least, since one is not a rate. A standing queue makes
		// any loss congestion; before the first round-trip sample the rate alone decides. Startup keeps the cruise gain's allowance, so a loss into
		// its own overshoot queue is congestion.
		CloseLossRoundIfPassed(PacketId);
		if (!LossRoundLastPacketId.IsSet())
		{
			LossRoundLastPacketId = LastSentPacketId;
			LossRoundFlightPackets = DataPacketsInFlight + (DataPacketsRetired - Packet.DataPacketsRetiredAtSend);
			LossRoundLostPackets = 0;
		}
		++LossRoundLostPackets;

		const float ThresholdPercent = GetLossThresholdPercent();
		if (ThresholdPercent <= 0.0f || (RTTTracker.HasFirstSample() && !IsPathQueueingLow()))
		{
			return true;
		}
		return LossRoundLostPackets >= LossMinimumPackets
			&& static_cast<double>(LossRoundLostPackets) * 100.0 > static_cast<double>(LossRoundFlightPackets) * ThresholdPercent;
	}

	void FCongestionController::UpdateExtraAcked(const uint32 AckedBytes, const double Now)
	{
		// draft-ietf-ccwg-bbr § 5.5.9's UpdateACKAggregation. An episode begins whenever acknowledgements fall behind the rate; what arrives beyond the
		// rate's prediction from then on is batching. A receiver's catch-up batch rides in one inbound packet, so it reads as a step at zero interval.
		if (LocalOverrunExcessTotalSeconds > LocalOverrunExcessAtLastAckSeconds)
		{
			bExtraAckedSkipBatch = true; // The tick's acknowledgements, over however many inbound packets, piled up during the sender's own long frame.
		}
		const TOptional<double> RateBytesPerSecond = DeliveryRateTracker.GetBytesPerSecond();
		const double WindowSeconds = GetExtraAckedWindowSeconds();
		if (bExtraAckedSkipBatch || !RateBytesPerSecond.IsSet())
		{
			ExtraAckedDeliveredBytes = 0;
			ExtraAckedIntervalStartSeconds = Now;
			ExtraAckedFilter.Update(0u, FTimespan::FromSeconds(WindowSeconds), Now); // Time passes for the allowance even when the batch is not a sample.
			return;
		}
		if (Now - ExtraAckedIntervalStartSeconds > WindowSeconds)
		{
			ExtraAckedDeliveredBytes = 0; // Older than the window: a batch is carried for at most two.
			ExtraAckedIntervalStartSeconds = Now;
		}

		double ExpectedBytes = RateBytesPerSecond.GetValue() * (Now - ExtraAckedIntervalStartSeconds);
		if (static_cast<double>(ExtraAckedDeliveredBytes) <= ExpectedBytes)
		{
			ExtraAckedDeliveredBytes = 0;
			ExtraAckedIntervalStartSeconds = Now;
			ExpectedBytes = 0.0;
		}
		ExtraAckedDeliveredBytes += AckedBytes;

		const double ExtraBytes = FMath::Min(static_cast<double>(ExtraAckedDeliveredBytes) - ExpectedBytes, static_cast<double>(WindowBytes));
		ExtraAckedFilter.Update(static_cast<uint32>(FMath::Max(0.0, ExtraBytes)), FTimespan::FromSeconds(WindowSeconds), Now);
	}

	double FCongestionController::GetExtraAckedWindowSeconds() const
	{
		const double RoundSeconds = RTTTracker.GetSmoothedRoundTripTime().GetTotalSeconds();
		return bInStartup
			? FMath::Max(RoundSeconds, 0.1)
			: FMath::Max(ExtraAckedFilterRounds * RoundSeconds, PipeACKSamplingPeriodFloor.GetTotalSeconds()); // Spans pauses recurring within seconds at any round trip.
	}

	bool FCongestionController::IsReceiverPause(const double SendTimeSeconds, const bool bLossAcrossGap, const double Now) const
	{
		// A silence in the acknowledgements beyond the receiver's cadence, ended by an acknowledgement of a packet older than the probe timeout (RFC 9002 § 6.2.1:
		// the smoothed round trip, four variances and the receiver's delay, so the path's own jitter is allowed), without a loss episode across it (two or
		// more losses, the count the peer-stall classification shares; one is tolerated, or a paused receiver's own drop would turn its pause into a path
		// sample) and not during this sender's own long frame, as far as the overrun threshold reports one. A queue this sender builds delays
		// acknowledgements smoothly, and a slow sender spaces them without a jump; a pause in the network path itself is indistinguishable from a
		// receiver pause and is treated the same way.
		if (!IsReceiverPauseDetectionEnabled() || bLossAcrossGap || !LastAckReceivedTimeSeconds.IsSet())
		{
			return false;
		}
		const bool bSilence = Now - LastAckReceivedTimeSeconds.GetValue() > ReceiverPauseGapSeconds;
		const bool bJump = Now - SendTimeSeconds > CalculateBaseProbeTimeout().GetTotalSeconds();
		const bool bOwnFrame = LocalOverrunExcessTotalSeconds > LocalOverrunExcessAtLastAckSeconds;
		return bSilence && bJump && !bOwnFrame;
	}

	void FCongestionController::EndRecoveryPeriod(const double Now)
	{
		if (bDeliveryIntervalCloseDue)
		{
			CloseDeliveryInterval(Now); // The acknowledgement ending the period may also end the first interval; its raise-only sample is taken first.
		}
		FirstPacketIdDuringRecoveryPeriod.Reset();

		if (bReducedFromPipeACK)
		{
			DeliveryRateTracker.ResetBytesDeliveredPerRTT(GetBoundClockSeconds(Now)); // RFC 7661 § 4.4.1.
			bReducedFromPipeACK = false;
		}
		// The interval open across the period counted delivery under the reduced window, so it cannot be the next sample.
		BeginUnsampledDeliveryInterval(Now);
		DeliveryIntervalEndPacketId.Reset();
	}

	void FCongestionController::StartSlowStartPeriod(const double Now)
	{
		LOG_CONGESTION_CONTROL(Verbose, "Slow Start period start");

		State = EState::SlowStart;
		constexpr uint32 SlowStartWindowSize = 2 * SegmentSizeBytes; // RFC 9002 § 7.2 & 7.6.2.
		WindowBytes = SlowStartWindowSize;
		RateLimitedIncrease.OnWindowReduction();
		RenoWindowEstimateBytes = SlowStartWindowSize;
		WindowMaxBytes = SlowStartWindowSize; // A full reset, watermarks included.
		WindowPriorBytes = SlowStartWindowSize;
		LossRoundLastPacketId.Reset(); // The collapse answered whatever the round had to say.
		LossRoundFlightPackets = 0;
		LossRoundLostPackets = 0;
		TimeEpochSeconds = Now;
	}

	void FCongestionController::StartCongestionAvoidancePeriod(const double Now)
	{
		if (!ensure(!IsInCongestionAvoidance()))
		{
			return;
		}

		LOG_CONGESTION_CONTROL(Verbose, "Congestion Avoidance period start");

		State = EState::CongestionAvoidance;
		TimeEpochSeconds = Now;
		WindowMaxBytes = FMath::Max(WindowMaxBytes, WindowBytes); // RFC 9438 § 4.8, § 4.10: a stage beginning at or above W_max starts flat, K = 0.
		WindowAtEpochBytes = WindowBytes;
		RenoWindowEstimateBytes = WindowAtEpochBytes;

		UnboundSecondsAtEpoch = GetTotalUnboundSeconds(Now); // Snapshot rather than zero: the running total also clocks pipeACK, across epochs.
	}

	FTimespan FCongestionController::GetPipeACKSamplingPeriod() const
	{
		return FMath::Max(3 * RTTTracker.GetSmoothedRoundTripTime(), PipeACKSamplingPeriodFloor);
	}

	void FCongestionController::StartRecoveryPeriod(const double Now, const char* Trigger, const bool bAttributedToPeer)
	{
		if (!ensure(!IsInRecoveryPeriod()))
		{
			return;
		}

		State = EState::RecoveryPeriod;
		FirstPacketIdDuringRecoveryPeriod.Reset();

		// Loss is evidence that the retained capacity may no longer exist.
		bIsRetainingPipeACK = false;
		PipeACKRetainedSinceSeconds.Reset();

		// RFC 8511 § 3: a loss the peer attributes to its own processing, on a path measured as uncongested, is evidence about the receiver.
		const bool bNonCongestive = bAttributedToPeer || (HasRecentPeerProcessingCongestion(Now) && IsPathQueueingLow());
		const float Reduction = bNonCongestive ? NonCongestiveBeta : Beta;

		// Fast convergence, RFC 9438 § 4.7, with βcubic whatever the reduction above: W_max shapes the curve and is not part of the reduction.
		WindowMaxBytes = (WindowBytes < WindowMaxBytes) ? static_cast<uint32>(static_cast<double>(WindowBytes) * ((1.0 + Beta) / 2.0)) : WindowBytes;

		// A rate-limited sender's flight size reflects how little it was sending rather than what the path carried. RFC 9438 § 4.6, RFC 7661 § 4.4.1.
		// The initial window floors that measurement: RFC 6928 lets it be sent unmeasured, so a loss from a flight of one packet while the window went
		// unused says nothing a collapse to two segments would. A window in use reduces from its flight as usual. Before the first delivery sample,
		// use is judged by the flight against the window as RFC 7661 § 4.4 judges it by pipeACK, so repeated losses on a window in use still shrink it.
		// That flight is a point sample: a loss reported after the round's earlier acknowledgements reads as unused and takes the floor, which errs
		// toward reducing less, never toward raising the window.
		const TOptional<uint32> DeliveredPerRTT = DeliveryRateTracker.GetBytesDeliveredPerRTT();
		bReducedFromPipeACK = DeliveredPerRTT.IsSet() ? !IsWindowValidated() : BytesInFlight < WindowBytes / 2;
		const uint32 ReduceFromBytes =
			bReducedFromPipeACK ? FMath::Max3(DeliveredPerRTT.Get(0), InitialWindowBytes, BytesInFlight) : BytesInFlight;
		SlowStartThresholdBytes = static_cast<uint32>(static_cast<double>(ReduceFromBytes) * Reduction);
		WindowPriorBytes = WindowBytes;
		// A decrease must not increase the window: pipeACK can outlive the window it was taken against.
		WindowBytes = FMath::Max<uint32>(FMath::Min(WindowBytes, SlowStartThresholdBytes), 2 * SegmentSizeBytes);
		// ssthresh likewise, since RFC 9937 § 6.4 restores to it a round trip later.
		SlowStartThresholdBytes =
			FMath::Max<uint32>(FMath::Min(SlowStartThresholdBytes, WindowPriorBytes), 2 * SegmentSizeBytes);
		RateLimitedIncrease.OnWindowReduction();

		// Ends the probe; the next waits a full period rather than following into a path that just entered recovery.
		bProbingBandwidth = false;
		bProbeSentLastInterval = false;
		bFirstIntervalInRecovery = true;
		NextBandwidthProbeBoundSeconds = GetBoundClockSeconds(Now) + GetPipeACKSamplingPeriod().GetTotalSeconds();

		LOG_CONGESTION_CONTROL(
			Verbose,
			"Recovery period start;"
			"Trigger=%s"
			", Reduction=%.2f"
			", NonCongestive=%c"
			", NonValidated=%c"
			", PipeAck=%" PRIu32
			", InFlight=%" PRIu32
			", SlowStartThreshold=%" PRIu32
			", WindowSize=%" PRIu32
			", Wmax=%" PRIu32
			", Wprior=%" PRIu32,
			Trigger,
			Reduction,
			bNonCongestive ? 'Y' : 'n',
			bReducedFromPipeACK ? 'Y' : 'n',
			DeliveryRateTracker.GetBytesDeliveredPerRTT().Get(0),
			BytesInFlight,
			SlowStartThresholdBytes,
			WindowBytes,
			WindowMaxBytes,
			WindowPriorBytes);

		ProportionalRateReduction.Begin(BytesInFlight); // After ssthresh, its target. RFC 9937 § 6.1.

		UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);
	}

	void FProportionalRateReduction::Begin(const uint32 FlightSizeBytes)
	{

		DeliveredBytes = 0;
		OutBytes = 0;
		RecoverFlightSizeBytes = FlightSizeBytes; // Nothing selectively ACKed to subtract: UE keeps no scoreboard.
		bLossSinceSend = false;
		SendAllowanceBytes = 0;
	}

	void FProportionalRateReduction::OnDelivery(
		const uint32 NewlyDeliveredBytes,
		const uint32 InFlightBytes,
		const uint32 TargetWindowBytes,
		const uint32 SegmentSizeBytes)
	{
		if (!IsArmed())
		{
			return;
		}
		if (NewlyDeliveredBytes == 0)
		{
			// Nothing to apportion, but RFC 9937 § 6.2's forced fast retransmit still applies: a period whose whole flight was lost may be acknowledged
			// nothing but ACK-only packets, and must not wait for the probe timeout.
			if (OutBytes == 0 && SendAllowanceBytes == 0)
			{
				SendAllowanceBytes = SegmentSizeBytes;
			}
			return;
		}

		// Capped at RecoverFS, so a peer acking more than it was sent cannot inflate the allowance. RFC 9937 § 6.2.
		DeliveredBytes = FMath::Min<uint32>(DeliveredBytes + NewlyDeliveredBytes, RecoverFlightSizeBytes);

		uint32 SendCount = 0;
		if (InFlightBytes > TargetWindowBytes)
		{
			const uint64 Permitted = FMath::DivideAndRoundUp<uint64>(
				static_cast<uint64>(DeliveredBytes) * TargetWindowBytes,
				RecoverFlightSizeBytes);
			SendCount = Permitted > OutBytes ? static_cast<uint32>(Permitted - OutBytes) : 0;
		}
		else
		{
			// Reduction Bound: the flight size is at or under target, so what remains is how fast it may be refilled. The forced retransmit below can
			// leave more sent than delivered.
			const uint32 Owed = DeliveredBytes > OutBytes ? DeliveredBytes - OutBytes : 0;
			SendCount = FMath::Max(Owed, NewlyDeliveredBytes);

			// SafeACK: a segment more once recovery is making progress. RFC 9937 § 6.2.
			if (!bLossSinceSend)
			{
				SendCount += SegmentSizeBytes; // PRR-SSRB
			}

			const uint32 Headroom = TargetWindowBytes > InFlightBytes ? TargetWindowBytes - InFlightBytes : 0;
			SendCount = FMath::Min(Headroom, SendCount);
		}

		// RFC 9937 § 6.2's forced fast retransmit: a period that sends nothing has no packet to end on, and outlasts its cause.
		if (OutBytes == 0 && SendCount == 0)
		{
			SendCount = SegmentSizeBytes;
		}

		SendAllowanceBytes = SendCount;
	}

	void FProportionalRateReduction::OnSend(const uint32 SentBytes)
	{
		bLossSinceSend = false; // So the bound holds for every delivery until the next send. RFC 9937 § 6.2.

		// RFC 9937 § 6.3, saturating.
		OutBytes += FMath::Min<uint32>(SentBytes, std::numeric_limits<uint32>::max() - OutBytes);
		SendAllowanceBytes -= FMath::Min(SentBytes, SendAllowanceBytes);
	}

	uint32 FRateLimitedIncrease::GetSlowStartLimitBytes() const
	{
		// A round trip of ACKs for maxFS each add their own size, ending at twice it.
		return MaxFlightSizeBytes > std::numeric_limits<uint32>::max() / 2
			? std::numeric_limits<uint32>::max()
			: MaxFlightSizeBytes * 2;
	}

	uint32 FRateLimitedIncrease::GetCongestionAvoidanceLimitBytes(const uint32 SegmentSizeBytes) const
	{
		// The draft works limit() only for Reno. RFC 9438 § 4.2 clamps a round trip's target to half the window again, § 4.3 adds at most a segment,
		// and cwnd takes the larger.
		const uint32 RenoFriendlyBytes = static_cast<uint32>(FMath::Min<uint64>(
			static_cast<uint64>(MaxFlightSizeBytes) + SegmentSizeBytes,
			std::numeric_limits<uint32>::max()));
		return FMath::Max(MaxWindowAfterRoundTripBytes(MaxFlightSizeBytes), RenoFriendlyBytes);
	}

	uint32 FRateLimitedIncrease::ApplyLimit(
		const uint32 CurrentWindowBytes,
		const uint32 RequestedWindowBytes,
		const uint32 LimitBytes)
	{
		// The limit caps growth rather than forcing a decrease: maxFS reads zero from a reduction until the next send.
		return FMath::Max(CurrentWindowBytes, FMath::Min(RequestedWindowBytes, LimitBytes));
	}

	bool FCongestionController::IsProportionalRateReductionActive() const
	{
		return IsInRecoveryPeriod() && ProportionalRateReduction.IsArmed();
	}

	void FCongestionController::ConsiderPacketRTT(const FPacketId PacketId, const FSentPacket& Packet, const double Now)
	{
		// The tick's acknowledgements are read together, so the largest packet among them, the most recently sent, carries the least of the tick's
		// quantization. RFC 9002 § 5.1 samples the largest newly acknowledged packet for the same reason.
		if (PendingRTTSample.IsSet() && PacketId < PendingRTTSamplePacketId)
		{
			return;
		}

		PendingRTTSample = FTimespan::FromSeconds(Now - Packet.SendTimeSeconds);
		PendingRTTSamplePacketId = PacketId;
		PendingRTTSampleExcessAtSendSeconds = Packet.LocalOverrunExcessAtSendSeconds;
		PendingRTTSampleSeconds = Now;
	}

	void FCongestionController::CommitPendingRTTSample(const double Now)
	{
		if (!PendingRTTSample.IsSet())
		{
			return;
		}
		FTimespan Sample = PendingRTTSample.GetValue();
		const bool bDiscard = bDiscardPendingRTTSample;
		PendingRTTSample.Reset();
		bDiscardPendingRTTSample = false;

		// Frames of this end's own that overran between the send and the read delayed the acknowledgement here, not on the path: their excess is
		// subtracted, never below MinRTT, as RFC 9002 § 5.3 subtracts a reported acknowledgement delay.
		const FTimespan Excess = FTimespan::FromSeconds(LocalOverrunExcessTotalSeconds - PendingRTTSampleExcessAtSendSeconds);
		if (Excess > FTimespan::Zero() && Sample > RTTTracker.GetMinRTT())
		{
			Sample = FMath::Max(Sample - Excess, RTTTracker.GetMinRTT());
		}

		// RFC 9002 § 5.3 subtracts a reported acknowledgement delay, up to the peer's declared maximum; beyond that the delay counts as the path's.
		// This bit carries no duration, so a sample above SRTT is barred instead, and the excuse is bounded in time: one sample a second is admitted
		// however often the peer reports.
		const bool bReceiverDelayed = HasRecentPeerProcessingCongestion(PendingRTTSampleSeconds) && Sample > RTTTracker.GetSmoothedRoundTripTime()
			&& LastAdmittedRTTSampleSeconds.IsSet() && PendingRTTSampleSeconds - LastAdmittedRTTSampleSeconds.GetValue() < 1.0;

		// Strictly positive: a zero MinRTT could never grow, since growth is multiplicative.
		if (Sample > FTimespan::Zero() && !bDiscard && !bReceiverDelayed)
		{
			RTTTracker.AddSample(Sample, bIsAppLimited, PendingRTTSampleSeconds);
			LastAdmittedRTTSampleSeconds = PendingRTTSampleSeconds;
		}

		LOG_CONGESTION_CONTROL(
			VeryVerbose,
			"RTT update: Smoothed=%3.0f ms, LatestSample=%3.0f ms, MinRTT=%3.0f ms, Stall=%c, ReceiverDelayed=%c",
			RTTTracker.GetSmoothedRoundTripTime().GetTotalMilliseconds(),
			Sample.GetTotalMilliseconds(),
			RTTTracker.GetMinRTT().GetTotalMilliseconds(),
			bDiscard ? 'Y' : 'n',
			bReceiverDelayed ? 'Y' : 'n');
	}

	bool FCongestionController::IsPushingOnLimit(const uint32 LimitBytes) const
	{
		return static_cast<uint64>(BytesInFlight) + SegmentSizeBytes > LimitBytes;
	}

	bool FCongestionController::HasDrainedBelowLimit(const uint32 LimitBytes) const
	{
		// A wider band would be unsatisfiable at a small window.
		const uint32 BandBytes = FMath::Min(BoundDebouncePackets * SegmentSizeBytes, LimitBytes / 2);
		return static_cast<uint64>(BytesInFlight) + BandBytes < LimitBytes;
	}

	void FCongestionController::UpdateBoundedness(const bool bIsSendOpportunity, const double Now)
	{
		// cwnd only: the CUBIC curve may advance only on evidence that cwnd itself was the limit, and being held by the BDP cap is, from cwnd's point
		// of view, no different from being application limited.
		if (!bIsCwndBound && IsPushingOnLimit(WindowBytes))
		{
			bIsCwndBound = true;
			Unbound.Close(Now);
		}
		// Only the end of a flush unbinds: ACKs arrive in batches wider than the band, and the sends that refill the window come in a burst, so
		// judging either mid-way flips the state within one tick.
		else if (bIsSendOpportunity && bIsCwndBound && HasDrainedBelowLimit(WindowBytes))
		{
			bIsCwndBound = false;
			Unbound.Open(Now);
		}

		// Either limit: only idle or application-limited time may freeze the pipeACK window.
		const TOptional<uint32> BDPCapBytes = GetBDPCap();
		const uint32 LimitBytes = BDPCapBytes.IsSet() ? FMath::Min(WindowBytes, BDPCapBytes.GetValue()) : WindowBytes;

		// A held pipeACK reads as application limited whatever the flight size: the interval is measuring demand, and must not age the proof out.
		if (bIsAppLimited && !bIsRetainingPipeACK && IsPushingOnLimit(LimitBytes))
		{
			bIsAppLimited = false;
			AppLimited.Close(Now);
		}
		else if (!bIsAppLimited && (bIsRetainingPipeACK || (bIsSendOpportunity && HasDrainedBelowLimit(LimitBytes))))
		{
			bIsAppLimited = true;
			AppLimited.Open(Now);
		}
	}

	double FCongestionController::GetUnboundDurationSeconds(const double Now) const
	{
		return GetTotalUnboundSeconds(Now) - UnboundSecondsAtEpoch;
	}

	double FCongestionController::GetTotalUnboundSeconds(const double Now) const
	{
		return Unbound.Get(Now, !bIsCwndBound);
	}

	double FCongestionController::GetTotalAppLimitedSeconds(const double Now) const
	{
		return AppLimited.Get(Now, bIsAppLimited);
	}

	double FCongestionController::GetBoundClockSeconds(const double Now) const
	{
		return Now - GetTotalAppLimitedSeconds(Now);
	}

	bool FCongestionController::IsPersistentCongestion(const double AckedSendTimeSeconds, const double Now) const
	{
		if (!LastAckReceivedTimeSeconds.IsSet())
		{
			return false;
		}
		const double LastAck = LastAckReceivedTimeSeconds.GetValue();
		const double ThresholdSeconds = PersistentCongestionThreshold * CalculateBaseProbeTimeout().GetTotalSeconds();
		if (LastAck + ThresholdSeconds >= Now)
		{
			return false;
		}
		const double OwnStallSeconds = LocalOverrunExcessTotalSeconds - LocalOverrunExcessAtLastAckSeconds; // Not the peer's silence.

		// RFC 9002 § 7.6 spans the period with packets that went unacknowledged throughout, so it runs from the oldest data sent since the last
		// acknowledgement: silence from a peer this end was not talking to is not congestion. Rarely reached, so the scan is affordable.
		double OldestSendSeconds = AckedSendTimeSeconds >= LastAck ? AckedSendTimeSeconds : Now;
		for (const TPair<FPacketId, FSentPacket>& Pair : Packets)
		{
			if (Pair.Value.FlightBytes > 0 && Pair.Value.SendTimeSeconds >= LastAck)
			{
				OldestSendSeconds = FMath::Min(OldestSendSeconds, Pair.Value.SendTimeSeconds);
			}
		}
		return OldestSendSeconds + ThresholdSeconds + OwnStallSeconds < Now;
	}

	bool FCongestionController::IsPathQueueingLow() const
	{
		if (!RTTTracker.HasFirstSample())
		{
			return false; // No baseline, no basis for presuming the path healthy.
		}

		const double MinRTTSeconds = RTTTracker.GetMinRTT().GetTotalSeconds();
		if (MinRTTSeconds <= 0.0)
		{
			return false;
		}

		const double QueueingSeconds =
			FMath::Max(0.0, RTTTracker.GetSmoothedRoundTripTime().GetTotalSeconds() - MinRTTSeconds);

		// The cap at gain G permits (G - 1) * MinRTT of standing queue; beyond that is queue this flow did not ask for. One MinRTT at a gain of 1 or less.
		const float CapGain = GetCruiseGain();
		const double GainAllowanceSeconds = (CapGain > 1.0f) ? (CapGain - 1.0f) * MinRTTSeconds : MinRTTSeconds;

		// Floored at the quantization, below which no queue can be told from none.
		return QueueingSeconds <= FMath::Max(GainAllowanceSeconds, MaxAckDelaySeconds);
	}

	void FCongestionController::UpdatePipeACKRetention(const double Now)
	{
		// Low delivery on an uncongested path is evidence about demand, not capacity, so it must not retire a measurement of capacity.
		const bool bLean = DeliveryRateTracker.IsIntervalBelowHalfRetained(Now) && IsPathQueueingLow();

		if (!bLean)
		{
			bIsRetainingPipeACK = false;
			PipeACKRetainedSinceSeconds.Reset();
			return;
		}

		if (!PipeACKRetainedSinceSeconds.IsSet())
		{
			PipeACKRetainedSinceSeconds = Now;
		}

		// Timed from the hold itself, since a held estimate keeps the window validated and the non-validated phase closed. RFC 7661 § 4.4's 5 minutes
		// is borrowed: an estimate may be preserved as long as the RFC allows an unjustified window to persist.
		const bool bWasRetaining = bIsRetainingPipeACK;
		bIsRetainingPipeACK = (Now - PipeACKRetainedSinceSeconds.GetValue()) < NonValidatedPhaseLimit.GetTotalSeconds();
		if (bWasRetaining && !bIsRetainingPipeACK)
		{
			// As RFC 7661 § 4.4.3 returns the window to slow start when that period ends, the cap returns to startup: what demand comes next is
			// measured afresh at the startup gain rather than ratcheted from a stale cruise cap.
			bInStartup = true;
			StartupBestRateBytesPerSecond = 0.0;
			StartupIntervalsWithoutGrowth = 0;
		}
	}

	bool FCongestionController::HasRecentPeerProcessingCongestion(const double Now) const
	{
		if (!PeerProcessingCongestionSeconds.IsSet())
		{
			return false;
		}

		// One round trip bridges a NAK and the congestion-experienced bit for the same drop without excusing a later one.
		const double ValiditySeconds = RTTTracker.GetSmoothedRoundTripTime().GetTotalSeconds();
		return (Now - PeerProcessingCongestionSeconds.GetValue()) <= ValiditySeconds;
	}

	bool FCongestionController::IsWindowValidated() const
	{
		const TOptional<uint32> DeliveredPerRTT = DeliveryRateTracker.GetBytesDeliveredPerRTT();
		if (!DeliveredPerRTT.IsSet())
		{
			return true; // The undefined value inhibits the non-validated phase. RFC 7661 § 4.2.
		}

		return DeliveredPerRTT.GetValue() >= WindowBytes / 2; // RFC 7661 § 4.4.
	}

	void FCongestionController::UpdateWindowValidation(const double Now)
	{
		if (IsWindowValidated())
		{
			NonValidatedSinceSeconds.Reset();
			return;
		}

		if (!NonValidatedSinceSeconds.IsSet())
		{
			NonValidatedSinceSeconds = Now;
			return;
		}

		// Wall time, not the bound clock: the path's capacity goes stale whether or not this sender was pushing on its window.
		if (Now - NonValidatedSinceSeconds.GetValue() < NonValidatedPhaseLimit.GetTotalSeconds())
		{
			return;
		}

		if (IsInRecoveryPeriod())
		{
			return; // Deferred to the first ACK after recovery, which the state assignment below would otherwise abandon.
		}

		// RFC 7661 § 4.4.3, in this order: ssthresh from the window about to be halved.
		const uint32 PriorWindowBytes = WindowBytes;
		SlowStartThresholdBytes = FMath::Max<uint32>(SlowStartThresholdBytes, static_cast<uint32>(static_cast<uint64>(WindowBytes) * 3 / 4));
		// "No greater than": the initial window floors the reduction, and a window already below it stays.
		WindowBytes = FMath::Min<uint32>(WindowBytes, FMath::Max<uint32>(WindowBytes / 2, InitialWindowBytes));
		RateLimitedIncrease.OnWindowReduction();

		// Assigned rather than StartSlowStartPeriod(), which would collapse the window to 2 segments: this is a stale estimate, not a congestion signal.
		State = EState::SlowStart;
		RenoWindowEstimateBytes = WindowBytes;

		// Another full period before the next reduction, so repeated halving settles at twice the measured delivery.
		NonValidatedSinceSeconds = Now;

		LOG_CONGESTION_CONTROL(
			Verbose,
			"Non-validated period elapsed;"
			"PipeAck=%" PRIu32
			", WindowWas=%" PRIu32
			", WindowSize=%" PRIu32
			", SlowStartThreshold=%" PRIu32,
			DeliveryRateTracker.GetBytesDeliveredPerRTT().Get(0),
			PriorWindowBytes,
			WindowBytes,
			SlowStartThresholdBytes);

		UpdateBoundedness(/*bIsSendOpportunity*/ false, Now);
	}

	void FCongestionController::UpdateProbeTimeout(const bool bIsSending, const double Now)
	{
		if (bIsSending)
		{
			if (Now >= PTODeadlineTimeSeconds) // The same test GetSendAllowance() grants the probe under.
			{
				if (PTOCount < 31) // Saturates at the shift CalculateProbeTimeout() clamps to.
				{
					++PTOCount;
				}

				LOG_CONGESTION_CONTROL(
					Verbose,
					"PTO Timeout. Count=%" PRIu32 ", Window=%" PRIu32 ", InFlight=%" PRIu32,
					PTOCount,
					WindowBytes,
					BytesInFlight);
			}
		}
		else
		{
			PTOCount = 0;
		}

		PTODeadlineTimeSeconds = Now + CalculateProbeTimeout().GetTotalSeconds();
	}

	FTimespan FCongestionController::CalculateProbeTimeout() const
	{
		// False positive: the clamp keeps the shift inside 32 bits before it widens to double.
		CA_SUPPRESS(6297)
		return CalculateBaseProbeTimeout() * (1u << FMath::Clamp<uint32>(PTOCount, 0u, 31u));
	}

	FTimespan FCongestionController::CalculateBaseProbeTimeout() const
	{
		// RFC 9002 § 6.2.1. QUIC negotiates max_ack_delay; UE does not, so one nominal tick is assumed, with UNetDriver::bSendImmediateAcks.
		static const FTimespan MaxAckDelay = FTimespan::FromSeconds(MaxAckDelaySeconds);
		static const FTimespan Granularity = FTimespan::FromMilliseconds(1); // RFC 9002 § 6.1.2.
		static constexpr int K = 4; // RFC 6298, also 4 in RFC 9002 without being named.
		const FTimespan SmoothedRTT = RTTTracker.GetSmoothedRoundTripTime();
		const FTimespan Variance = RTTTracker.GetVariance();

		return (SmoothedRTT + FMath::Max(Variance * K, Granularity) + MaxAckDelay);
	}

} // namespace UE::Net
