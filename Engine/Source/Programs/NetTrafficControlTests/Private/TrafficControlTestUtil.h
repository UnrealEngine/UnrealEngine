// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Net/TrafficControl.h"

#include <limits>

namespace UE::Net
{

// Grants the tests access to the controller's internals, most of which the public surface does not expose.
struct FCongestionControllerTestUtil
{
	using EState = FCongestionController::EState;

	static EState& State(FCongestionController& C) { return C.State; }
	static uint32& Window(FCongestionController& C) { return C.WindowBytes; }
	static uint32& SlowStartThreshold(FCongestionController& C) { return C.SlowStartThresholdBytes; }
	static uint32& WindowMax(FCongestionController& C) { return C.WindowMaxBytes; }
	static uint32& WindowPrior(FCongestionController& C) { return C.WindowPriorBytes; }
	static uint32& WindowAtEpoch(FCongestionController& C) { return C.WindowAtEpochBytes; }
	static double& RenoWindowEstimate(FCongestionController& C) { return C.RenoWindowEstimateBytes; }
	static uint32& BytesInFlight(FCongestionController& C) { return C.BytesInFlight; }
	static double& TimeEpoch(FCongestionController& C) { return C.TimeEpochSeconds; }
	static double& UnboundSince(FCongestionController& C) { return C.Unbound.OpenedAt; }
	static double& TotalUnbound(FCongestionController& C) { return C.Unbound.ClosedDuration; }
	static double& UnboundAtEpoch(FCongestionController& C) { return C.UnboundSecondsAtEpoch; }
	static double& PTODeadline(FCongestionController& C) { return C.PTODeadlineTimeSeconds; }
	static uint8& PTOCount(FCongestionController& C) { return C.PTOCount; }
	static uint32& LossesSinceLastAck(FCongestionController& C) { return C.NumLossesSinceLastAck; }
	static FTimespan ProbeTimeout(const FCongestionController& C) { return C.CalculateProbeTimeout(); }
	static uint32 ExtraAcked(const FCongestionController& C) { return C.ExtraAckedFilter.Get().Get(0u); }
	static bool& ReceiverPaused(FCongestionController& C) { return C.bReceiverPausedThisInterval; }
	static uint8 StartupFlatIntervals(const FCongestionController& C) { return C.StartupIntervalsWithoutGrowth; }
	static void ClearExtraAcked(FCongestionController& C, const double Now) { C.ExtraAckedFilter.Empty(Now); }
	static bool& IsCwndBound(FCongestionController& C) { return C.bIsCwndBound; }
	static bool& IsAppLimited(FCongestionController& C) { return C.bIsAppLimited; }
	static double& TotalAppLimited(FCongestionController& C) { return C.AppLimited.ClosedDuration; }
	static double& AppLimitedSince(FCongestionController& C) { return C.AppLimited.OpenedAt; }
	static TOptional<FPacketId>& IntervalEndPacket(FCongestionController& C) { return C.DeliveryIntervalEndPacketId; }
	static FRoundTripTime& RTT(FCongestionController& C) { return C.RTTTracker; }
	static FDeliveryRate& DeliveryRate(FCongestionController& C) { return C.DeliveryRateTracker; }

	// A delivery sample of Bytes over one MinRTT ending at Now, so the cap reads at least the gain in force times Bytes.
	static void SeedDelivery(FCongestionController& C, const uint32 Bytes, const double Now = StartTime)
	{
		C.DeliveryRateTracker.BeginSamplePeriod(Now - C.RTTTracker.GetMinRTT().GetTotalSeconds());
		C.DeliveryRateTracker.AddBytes(Bytes);
		C.DeliveryRateTracker.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), C.GetBoundClockSeconds(Now), /*bMayRetire*/ true, Now);
	}
	static double IntervalStart(const FCongestionController& C) { return C.DeliveryRateTracker.IntervalStartSeconds; }
	static bool SendingMeasuredPathLastInterval(const FCongestionController& C) { return C.bSendingMeasuredPathLastInterval; }
	static bool& MeasuredPathLastInterval(FCongestionController& C) { return C.bSendingMeasuredPathLastInterval; }
	static bool& MeasuredPathThisInterval(FCongestionController& C) { return C.bSendingMeasuredPathThisInterval; }
	static bool& AtFloorLastInterval(FCongestionController& C) { return C.bSendingAtFloorLastInterval; }
	static bool& AtFloorThisInterval(FCongestionController& C) { return C.bSendingAtFloorThisInterval; }
	static FCongestionController::EPhase Phase(const FCongestionController& C) { return C.GetPhase(); }

	static uint32 CalculateWindow(const FCongestionController& C, double TargetTime, double Now)
	{
		return C.CalculateWindowBytes(TargetTime, Now);
	}
	static TOptional<uint32> BDPCap(const FCongestionController& C) { return C.GetBDPCap(); }
	static FTimespan BaseProbeTimeout(const FCongestionController& C) { return C.CalculateBaseProbeTimeout(); }
	static void UpdateBoundedness(FCongestionController& C, double Now, bool bIsSendOpportunity = true)
	{
		C.UpdateBoundedness(bIsSendOpportunity, Now);
	}
	static double BoundClock(const FCongestionController& C, double Now) { return C.GetBoundClockSeconds(Now); }
	static void StartCongestionAvoidance(FCongestionController& C, double Now) { C.StartCongestionAvoidancePeriod(Now); }
	static void UpdateWindowValidation(FCongestionController& C, double Now) { C.UpdateWindowValidation(Now); }
	static bool IsWindowValidated(const FCongestionController& C) { return C.IsWindowValidated(); }
	static bool IsInRecovery(const FCongestionController& C) { return C.IsInRecoveryPeriod(); }

	static constexpr uint32 InitialWindow = FCongestionController::InitialWindowBytes;
	static double NonValidatedLimitSeconds() { return FCongestionController::NonValidatedPhaseLimit.GetTotalSeconds(); }
	static void UpdateWindow(FCongestionController& C, uint32 AckedBytes, double Now) { C.UpdateWindow(AckedBytes, Now); }

	static TOptional<double>& PeerProcessingCongestion(FCongestionController& C) { return C.PeerProcessingCongestionSeconds; }
	static bool IsPathQueueingLow(const FCongestionController& C) { return C.IsPathQueueingLow(); }
	static bool& IsRetainingPipeACK(FCongestionController& C) { return C.bIsRetainingPipeACK; }
	static TOptional<double>& PipeACKRetainedSince(FCongestionController& C) { return C.PipeACKRetainedSinceSeconds; }
	static void UpdatePipeACKRetention(FCongestionController& C, double Now) { C.UpdatePipeACKRetention(Now); }
	static void EndPipeACKSamplePeriod(FCongestionController& C, double Now) { C.EndPipeACKSamplePeriod(Now); }
	static bool HasRecentPeerProcessingCongestion(const FCongestionController& C, double Now)
	{
		return C.HasRecentPeerProcessingCongestion(Now);
	}
	static FProportionalRateReduction& ProportionalRateReduction(FCongestionController& C) { return C.ProportionalRateReduction; }
	static FRateLimitedIncrease& RateLimitedIncrease(FCongestionController& C) { return C.RateLimitedIncrease; }
	static bool IsProportionalRateReductionActive(const FCongestionController& C) { return C.IsProportionalRateReductionActive(); }
	static void StartRecovery(FCongestionController& C, double Now) { C.StartRecoveryPeriod(Now, "Test"); }
	static void EndRecovery(FCongestionController& C, double Now) { C.EndRecoveryPeriod(Now); }
	static bool& ProbingBandwidth(FCongestionController& C) { return C.bProbingBandwidth; }
	static bool& ProbeSentLastInterval(FCongestionController& C) { return C.bProbeSentLastInterval; }
	static bool& InStartup(FCongestionController& C) { return C.bInStartup; }
	static uint32 LossRoundLost(const FCongestionController& C) { return C.LossRoundLostPackets; }
	static uint32 LossRoundFlight(const FCongestionController& C) { return C.LossRoundFlightPackets; }
	static uint32 ToleratedLosses(const FCongestionController& C) { return C.ToleratedLosses; }
	static uint32 DataPacketsInFlight(const FCongestionController& C) { return C.DataPacketsInFlight; }
	// A loss already seen this round, so the next makes a rate: for tests about the reduction rather than the gate.
	static void PrimeLossRound(FCongestionController& C)
	{
		C.LossRoundLastPacketId = FPacketId(std::numeric_limits<uint64>::max());
		C.LossRoundFlightPackets = 2;
		C.LossRoundLostPackets = 1;
	}
	static double& NextBandwidthProbe(FCongestionController& C) { return C.NextBandwidthProbeBoundSeconds; }
	static void StartSlowStart(FCongestionController& C, double Now) { C.StartSlowStartPeriod(Now); }

	static constexpr float Beta = FCongestionController::Beta;
	static constexpr float NonCongestiveBeta = FCongestionController::NonCongestiveBeta;

	static constexpr uint32 SegmentSize = FCongestionController::SegmentSizeBytes;

	static constexpr double StartTime = 1000.0; // non-zero, so an unset timestamp stands out

	static FCongestionController Make()
	{
		return FCongestionController(FName("TestNetDriver"), FName("TestConnection"), FConnectionHandle(1), /*NetTraceId*/ 0, StartTime);
	}

	// A flow in congestion avoidance, for tests about reductions. Size the window well clear of the two-segment floor, where a reduction cannot be
	// told from a reset; stage every limit far enough apart that the answer names which one bound it.
	static FCongestionController MakeFlowInCongestionAvoidance(
		const uint32 WindowSegments,
		const TOptional<uint32> FlightSegments = {},
		const FTimespan MinRTT = FTimespan::FromMilliseconds(200))
	{
		FCongestionController Controller = Make();
		State(Controller) = EState::CongestionAvoidance;
		Window(Controller) = WindowSegments * SegmentSize;
		WindowMax(Controller) = WindowSegments * SegmentSize;
		// The epoch StartCongestionAvoidancePeriod() would have opened.
		WindowAtEpoch(Controller) = WindowSegments * SegmentSize;
		RenoWindowEstimate(Controller) = WindowSegments * SegmentSize;
		TimeEpoch(Controller) = StartTime;
		BytesInFlight(Controller) = FlightSegments.Get(WindowSegments) * SegmentSize;
		RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartTime);
		Controller.UpdateBoundedness(/*bIsSendOpportunity*/ true, StartTime); // so the bound and application-limited flags match the flight
		return Controller;
	}
};

} // namespace UE::Net
