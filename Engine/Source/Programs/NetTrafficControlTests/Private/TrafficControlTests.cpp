// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "CoreMinimal.h"
#include "Misc/ScopeExit.h"
#include "Net/TrafficControl.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

#include "TrafficControlTestUtil.h"

namespace
{
	// The controller with the connection's round-trip tracker.
	using FCongestionController = UE::Net::FTestCongestionController;
	using UE::Net::FPacketId;
	using UE::Net::FRoundTripTime;
	using Util = UE::Net::FCongestionControllerTestUtil;

	constexpr uint32 SegmentBytes = Util::SegmentSize;
	constexpr double StartSeconds = Util::StartTime;
}

TEST_CASE("Net::TrafficControl::RoundTripTime", "[Net][TrafficControl]")
{
	// min_rtt, RFC 9002 § 5.2, plus this controller's reset period, growth cap and under-load rule.

	const FTimespan Fast = FTimespan::FromMilliseconds(200);
	const FTimespan Slow = FTimespan::FromMilliseconds(1600);

	SECTION("A lower sample takes effect immediately, without waiting for the window to expire")
	{
		// RFC 9002 § 5.2: min_rtt is the lesser of itself and the latest sample.
		FRoundTripTime Tracker(StartSeconds);
		Tracker.AddSample(Slow, /*bIsCleanSample*/ true, StartSeconds);
		Tracker.AddSample(Fast, /*bIsCleanSample*/ true, StartSeconds + 0.1);

		CHECK(Tracker.GetMinRTT() == Fast);
	}

	SECTION("A sustained excursion cannot redefine MinRTT outright")
	{
		// One inflated window adopting its value outright is what blinded the BDP cap in testing. The loop spans more than one reset period, since
		// the pending minimum holds the good sample through the first.
		FRoundTripTime Tracker(StartSeconds);
		Tracker.AddSample(Fast, /*bIsCleanSample*/ true, StartSeconds);

		double Now = StartSeconds;
		for (int32 Index = 0; Index < 300; ++Index)
		{
			Now += 0.1;
			Tracker.AddSample(Slow, /*bIsCleanSample*/ true, Now);
		}

		CHECK(Tracker.GetMinRTT() > Fast);
		CHECK(Tracker.GetMinRTT() < Slow);

		// And it recovers as soon as the path does.
		Tracker.AddSample(Fast, /*bIsCleanSample*/ true, Now + 0.1);
		CHECK(Tracker.GetMinRTT() == Fast);
	}

	SECTION("A sample taken while pushing on the window counts only if it lowers the minimum")
	{
		// A lower sample bounds propagation whatever the flow was doing; a higher one carries the queueing the flow inflicted on itself.
		const FTimespan Faster = FTimespan::FromMilliseconds(50);
		FRoundTripTime Tracker(StartSeconds);
		Tracker.AddSample(Fast, /*bIsCleanSample*/ true, StartSeconds);
		Tracker.AddSample(Faster, /*bIsCleanSample*/ false, StartSeconds + 0.1);
		CHECK(Tracker.GetMinRTT() == Faster);

		// Across more than a reset period, where clean samples would have raised the minimum.
		double Now = StartSeconds + 0.1;
		for (int32 Index = 0; Index < 300; ++Index)
		{
			Now += 0.1;
			Tracker.AddSample(Slow, /*bIsCleanSample*/ false, Now);
		}

		CHECK(Tracker.GetMinRTT() == Faster);
		CHECK(FMath::IsNearlyEqual(Tracker.GetMinRTTAge(Now).GetTotalSeconds(), Now - (StartSeconds + 0.1), 1e-6));
	}

	SECTION("Age reports staleness")
	{
		FRoundTripTime Tracker(StartSeconds);
		Tracker.AddSample(Fast, /*bIsCleanSample*/ true, StartSeconds);

		CHECK(Tracker.GetMinRTTAge(StartSeconds) == FTimespan::Zero());
		CHECK(Tracker.GetMinRTTAge(StartSeconds + 5.0) == FTimespan::FromSeconds(5.0));
	}
}

TEST_CASE("Net::TrafficControl::CubicCurve", "[Net][TrafficControl]")
{
	// RFC 9438's window increase function, in isolation from the rest of the controller.

	FCongestionController Controller = Util::Make();
	Util::State(Controller) = Util::EState::CongestionAvoidance;
	Util::TimeEpoch(Controller) = StartSeconds;

	SECTION("W_cubic(0) is cwnd_epoch")
	{
		// RFC 9438 § 4.2. A wrong sign or parenthesization in K still yields a plausible window; this pins them.
		Util::WindowAtEpoch(Controller) = 6 * SegmentBytes;
		Util::WindowMax(Controller) = 10 * SegmentBytes;
		CHECK(Util::CalculateWindow(Controller, StartSeconds, StartSeconds) == 6 * SegmentBytes);
	}

	SECTION("A stage that begins above W_max starts flat")
	{
		// RFC 9438 § 4.8, § 4.10: W_max = cwnd_epoch and K = 0. Left below cwnd, K is negative and the curve is convex from the first ack.
		Util::State(Controller) = Util::EState::SlowStart;
		Util::Window(Controller) = 20 * SegmentBytes;
		Util::WindowMax(Controller) = 2 * SegmentBytes;
		Util::IsCwndBound(Controller) = true;
		Util::StartCongestionAvoidance(Controller, StartSeconds);

		CHECK(Util::WindowMax(Controller) == 20 * SegmentBytes);
		// C * (0.2 s)^3 is a few bytes; the convex curve would add kilobytes.
		CHECK(Util::CalculateWindow(Controller, StartSeconds + 0.2, StartSeconds + 0.2) < 21 * SegmentBytes);
	}

	SECTION("The curve is non-decreasing in t and eventually passes W_max")
	{
		// K is the time to climb from cwnd_epoch back to W_max (RFC 9438 § 4.2), so a curve that never arrives has the wrong K or C.
		Util::WindowAtEpoch(Controller) = 6 * SegmentBytes;
		Util::WindowMax(Controller) = 10 * SegmentBytes;
		Util::IsCwndBound(Controller) = true; // a controller starts unbound, and unbound time is excluded from t

		uint32 Previous = 0;
		for (int32 Index = 0; Index <= 40; ++Index)
		{
			const double Target = StartSeconds + 0.25 * Index;
			const uint32 Current = Util::CalculateWindow(Controller, Target, Target);
			CHECK(Current >= Previous);
			Previous = Current;
		}

		CHECK(Previous > 10 * SegmentBytes);
	}

	SECTION("Unbound time is excluded from t")
	{
		// RFC 9438 § 4.2's MUST NOT; § 5.8 gives the reason.
		Util::WindowAtEpoch(Controller) = 6 * SegmentBytes;
		Util::WindowMax(Controller) = 10 * SegmentBytes;

		Util::IsCwndBound(Controller) = true;
		const uint32 FullyBound = Util::CalculateWindow(Controller, StartSeconds + 5.0, StartSeconds + 5.0);

		// Two of the five seconds below the window, so that zeroing t outright would not pass.
		Util::IsCwndBound(Controller) = false;
		Util::UnboundSince(Controller) = StartSeconds + 3.0;
		const uint32 PartlyUnbound = Util::CalculateWindow(Controller, StartSeconds + 5.0, StartSeconds + 5.0);

		Util::UnboundSince(Controller) = StartSeconds;
		const uint32 FullyUnbound = Util::CalculateWindow(Controller, StartSeconds + 5.0, StartSeconds + 5.0);

		CHECK(FullyUnbound == 6 * SegmentBytes);
		CHECK(PartlyUnbound > FullyUnbound);
		CHECK(PartlyUnbound < FullyBound);
	}

	SECTION("cwnd follows the Reno estimate in the Reno-friendly region")
	{
		// RFC 9438 § 4.2, § 4.3. Left at the cubic value, the understatement is snapshotted into W_max and compounds across epochs.
		Util::Window(Controller) = 4 * SegmentBytes;
		Util::WindowAtEpoch(Controller) = 4 * SegmentBytes;
		Util::WindowMax(Controller) = 4 * SegmentBytes;
		Util::WindowPrior(Controller) = 0;
		Util::RenoWindowEstimate(Controller) = 8 * SegmentBytes;
		Util::IsCwndBound(Controller) = true;

		Util::UpdateWindow(Controller, SegmentBytes, StartSeconds);

		CHECK(Util::Window(Controller) >= 8 * SegmentBytes);
	}
}

TEST_CASE("Net::TrafficControl::ProbeTimeout", "[Net][TrafficControl]")
{
	// RFC 9002's probe timeout.

	SECTION("The backoff saturates rather than wrapping")
	{
		// PTOCount is a uint8 feeding a shift clamped at 31; a bare increment would wrap to a zero backoff.
		FCongestionController Controller = Util::Make();
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);

		double Now = StartSeconds;
		for (int32 Index = 0; Index < 300; ++Index)
		{
			// Each send lands past the deadline, so each counts as a probe.
			Util::PTODeadline(Controller) = Now;
			Now += 0.001;
			Controller.OnSend(FPacketId(Index + 2), SegmentBytes, /*bContainsData*/ true, Now);
		}

		CHECK(Util::PTOCount(Controller) == 31);
		CHECK(Util::ProbeTimeout(Controller) > Util::BaseProbeTimeout(Controller));
	}

	SECTION("Progress arms the deadline, and a send past it takes the backoff")
	{
		// Keep-alives recur more often than any plausible PTO, so arming on transmission deferred the deadline forever in the field.
		FCongestionController Controller = Util::Make();
		const double Armed = Util::PTODeadline(Controller);

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		const double ArmedBySend = Util::PTODeadline(Controller);
		CHECK(ArmedBySend > Armed); // the first send after idle arms the timer, RFC 9002 section A.8
		Controller.OnSend(FPacketId(2), 41, /*bContainsData*/ false, StartSeconds + 0.2);
		CHECK(Util::PTODeadline(Controller) == ArmedBySend); // with data in flight a transmission does not defer it

		Controller.OnAck(FPacketId(1), StartSeconds + 0.3);
		CHECK(Util::PTODeadline(Controller) > ArmedBySend);

		// With data in flight the probe takes the backoff whatever it carries.
		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.35);
		Util::PTODeadline(Controller) = StartSeconds + 1.0;
		REQUIRE(Util::PTOCount(Controller) == 0);
		Controller.OnSend(FPacketId(4), 41, /*bContainsData*/ false, StartSeconds + 1.5);
		CHECK(Util::PTOCount(Controller) == 1);
		CHECK(Util::PTODeadline(Controller) > StartSeconds + 1.5);
	}

	SECTION("A send with nothing in flight arms the deadline without a backoff")
	{
		// RFC 9002 § A.8 disarms the timer with nothing in flight, so an expired deadline says nothing about the path.
		FCongestionController Controller = Util::Make();
		Util::PTODeadline(Controller) = StartSeconds - 1.0;
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		CHECK(Util::PTOCount(Controller) == 0);
		CHECK(Util::PTODeadline(Controller) > StartSeconds);
	}

	SECTION("An expired deadline releases a probe even when over-committed")
	{
		// RFC 9002 § 7.5 puts probe packets outside the congestion controller, so a stalled sender can still elicit acks.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 2 * SegmentBytes;
		Util::BytesInFlight(Controller) = 8 * SegmentBytes;

		CHECK(Controller.BytesAvailable(Util::PTODeadline(Controller) - 1.0) == 0u);

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(Util::PTODeadline(Controller) + 1.0);
		CHECK(Allowance.Bytes == 2 * SegmentBytes);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::PTOProbe);
	}

	SECTION("A window that can already send ignores an expired deadline")
	{
		// Applied to a flow that is not stalled, the probe would cut a healthy allowance to two segments.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 40 * SegmentBytes;
		Util::BytesInFlight(Controller) = 0;

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(Util::PTODeadline(Controller) + 1.0);
		CHECK(Allowance.Bytes == 40 * SegmentBytes);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::CUBICWindow);
	}
}

TEST_CASE("Net::TrafficControl::PersistentCongestion", "[Net][TrafficControl]")
{
	// RFC 9002 § 7.6, observable only once the silence ends, since UE deduces loss from the peer's acknowledgements. Attributing a stall to the peer
	// is this controller's rule; the reduced decrease it takes is RFC 8511 § 3's.
	SECTION("Ack silence past the threshold collapses the window and returns to slow start")
	{
		// RFC 9002 § 7.6.2 and § 7.3.1.
		FCongestionController Controller = Util::Make();
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		CHECK(Util::Window(Controller) > 2 * SegmentBytes);

		const double AfterOutage = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21); // outstanding across the silence
		Util::LossesSinceLastAck(Controller) = 2; // loss across the gap, which separates it from a peer that stopped reading
		Controller.OnAck(FPacketId(2), AfterOutage);

		CHECK(Util::Window(Controller) == 2 * SegmentBytes);
		CHECK(Util::State(Controller) == Util::EState::SlowStart);
		CHECK_FALSE(Util::InStartup(Controller)); // nothing left to grow from

		// Otherwise UpdateWindow's Max() restores the pre-outage window on this very ack.
		CHECK(Util::RenoWindowEstimate(Controller) == 2 * SegmentBytes);
		CHECK(Util::WindowMax(Controller) == 2 * SegmentBytes);
	}

	SECTION("Silence shorter than the threshold is ordinary quiet traffic")
	{
		FCongestionController Controller = Util::Make();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);
		Controller.OnFlushEnd(StartSeconds + 0.2);
		const uint32 WindowBefore = Util::Window(Controller);

		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds(); // after the first sample, which sets SRTT (RFC 6298 § 2)

		const double Quiet = StartSeconds + 0.2 + Threshold * 0.5;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, Quiet);
		Controller.OnAck(FPacketId(2), Quiet + 0.2);

		CHECK(Util::Window(Controller) >= WindowBefore);
	}

	SECTION("Silence while sending only keep-alives is not congestion")
	{
		// RFC 9002 § 7.6 requires ack-eliciting packets across the period; without that, every client load screen collapsed the window.
		FCongestionController Controller = Util::Make();
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);
		const uint32 WindowBefore = Util::Window(Controller);

		const double AfterStall = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), 41, /*bContainsData*/ false, AfterStall - 0.1);
		Controller.OnAck(FPacketId(2), AfterStall);

		// A fresh controller is already in slow start, so the window is what shows a reset.
		CHECK(Util::Window(Controller) >= WindowBefore);
		CHECK(Util::Window(Controller) > 2 * SegmentBytes);
	}

	SECTION("A stall the peer attributes to itself reduces the window instead of resetting it")
	{
		// The peer describes its own processing, not the path, so the curve keeps its history; rate-matching a stalled receiver is the BDP cap's job.
		constexpr uint32 WindowSegments = 30;
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(200), /*bIsCleanSample*/ true, StartSeconds);
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		// Data outstanding, so the reduction from the flight size lands above the two-segment floor, where it could not be told from a reset.
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = WindowSegments * SegmentBytes;
		Util::WindowMax(Controller) = WindowSegments * SegmentBytes;
		Util::WindowAtEpoch(Controller) = WindowSegments * SegmentBytes;
		Util::WindowPrior(Controller) = WindowSegments * SegmentBytes;
		Util::RenoWindowEstimate(Controller) = WindowSegments * SegmentBytes;
		Util::TimeEpoch(Controller) = StartSeconds;
		Util::DeliveryRate(Controller).AddBytes(20 * SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);

		REQUIRE(Util::IsPathQueueingLow(Controller));

		const double AfterStall = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21); // outstanding across the silence
		Util::BytesInFlight(Controller) = 21 * SegmentBytes;
		Util::LossesSinceLastAck(Controller) = 2; // silence with nothing lost across it is already a stalled peer, so the attribution is never reached
		Controller.OnCongestionNotification(AfterStall);
		Controller.OnAck(FPacketId(2), AfterStall);

		CHECK(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) == static_cast<uint32>(21.0 * SegmentBytes * Util::NonCongestiveBeta));
		CHECK(Util::WindowMax(Controller) > 2 * SegmentBytes); // the watermark survives, unlike a slow-start reset
		CHECK(Util::InStartup(Controller));                     // the receiver's own stall says nothing about the path
	}

	SECTION("The peer's attribution is disbelieved while the path shows queueing")
	{
		// A standing queue beyond what the cap permits says something other than the peer's frame budget is involved.
		const FTimespan MinRTT = FTimespan::FromMilliseconds(200);
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);
		Controller.OnFlushEnd(StartSeconds + 0.2); // so the sample lands before the probe timeout is read below

		Util::Window(Controller) = 30 * SegmentBytes;
		Util::DeliveryRate(Controller).AddBytes(20 * SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Util::RTT(Controller).AddSample(MinRTT * 6, /*bIsCleanSample*/ false, StartSeconds);
		}
		REQUIRE_FALSE(Util::IsPathQueueingLow(Controller));

		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds(); // after the queueing samples, which raise the PTO

		const double AfterStall = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21); // outstanding across the silence
		Util::BytesInFlight(Controller) = 21 * SegmentBytes;

		Controller.OnCongestionNotification(AfterStall);
		Util::LossesSinceLastAck(Controller) = 2;
		Controller.OnAck(FPacketId(2), AfterStall);

		CHECK(Util::Window(Controller) == 3 * SegmentBytes); // the collapse plus the acked segment
		CHECK(Util::State(Controller) != Util::EState::RecoveryPeriod); // the collapse, not a reduction
	}

	SECTION("Silence with no loss across it is a stalled peer, not the path")
	{
		// RFC 9002 § 7.6.2 declares persistent congestion from packets declared lost; a peer that stopped reading drops nothing.
		FCongestionController Controller = Util::Make();
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		// Enough in flight that a reduction lands above the two-segment floor.
		Util::Window(Controller) = 40 * SegmentBytes;
		Util::BytesInFlight(Controller) = 30 * SegmentBytes;

		const double AfterStall = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21); // outstanding across the silence
		Controller.OnAck(FPacketId(2), AfterStall);

		CHECK(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) == static_cast<uint32>(31.0 * SegmentBytes * Util::NonCongestiveBeta));
	}

	SECTION("A congestive loss across the silence is an ordinary recovery, not persistent congestion")
	{
		// RFC 9002 § 7.6.2 needs two losses; one with deliveries around it says nothing about the span between.
		FCongestionController Controller = Util::Make();
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		Util::Window(Controller) = 40 * SegmentBytes;
		Util::BytesInFlight(Controller) = 30 * SegmentBytes;

		const double AfterStall = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21); // outstanding across the silence
		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(2), AfterStall);
		Controller.OnAck(FPacketId(3), AfterStall);

		CHECK(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) == static_cast<uint32>(31.0 * SegmentBytes * Util::Beta));
	}

	SECTION("Silence while nothing was sent is not persistent congestion")
	{
		// RFC 9002 § 7.6 requires ack-eliciting packets across the period.
		FCongestionController Controller = Util::Make();
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		const uint32 WindowBefore = Util::Window(Controller);

		// Only a keep-alive crosses the gap.
		const double AfterSilence = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ false, AfterSilence - 0.1);
		Controller.OnAck(FPacketId(2), AfterSilence);

		CHECK(Util::Window(Controller) >= WindowBefore);
		CHECK(Util::Window(Controller) > 2 * SegmentBytes);
	}

	SECTION("An attribution older than the silence does not excuse it")
	{
		// A report from before the silence has long since stopped describing the present.
		FCongestionController Controller = Util::Make();
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		Util::PeerProcessingCongestion(Controller) = StartSeconds + 0.2; // as the silence began, never renewed

		const double AfterOutage = StartSeconds + 0.2 + Threshold + 1.0;
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21); // outstanding across the silence
		Util::BytesInFlight(Controller) = 21 * SegmentBytes;
		Util::LossesSinceLastAck(Controller) = 2;
		Controller.OnAck(FPacketId(2), AfterOutage);

		CHECK(Util::State(Controller) == Util::EState::SlowStart);
		CHECK(Util::Window(Controller) == 3 * SegmentBytes); // the collapse plus the acked segment
	}

	SECTION("Slow start exits at ssthresh")
	{
		// RFC 9002 § 7.3.1 into § 7.3.3, from the minimum window, where the debounce band is tightest.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::SlowStart;
		Util::Window(Controller) = 2 * SegmentBytes;
		Util::SlowStartThreshold(Controller) = 4 * SegmentBytes;

		double Now = StartSeconds;
		uint64 NextPacketId = 1;
		for (int32 Round = 0; Round < 32 && Util::State(Controller) == Util::EState::SlowStart; ++Round)
		{
			while (Controller.BytesAvailable(Now) >= SegmentBytes) // an unbound flow may not grow the window
			{
				Controller.OnSend(FPacketId(NextPacketId++), SegmentBytes, /*bContainsData*/ true, Now);
			}

			Now += 0.05;
			Controller.OnAck(FPacketId(NextPacketId - 1), Now);
		}

		CAPTURE(Util::Window(Controller), Util::SlowStartThreshold(Controller), Util::BytesInFlight(Controller),
			Util::IsCwndBound(Controller), NextPacketId);
		CHECK(Util::State(Controller) == Util::EState::CongestionAvoidance);
		CHECK(Util::Window(Controller) >= 4 * SegmentBytes);
	}
}

TEST_CASE("Net::TrafficControl::WindowBound", "[Net][TrafficControl]")
{
	// The latch gates window growth, pipeACK aging and the exclusion of time from t (RFC 9438 § 4.2, RFC 7661 § 4.2); a wrong hysteresis band has
	// made it unsatisfiable before, and has unlatched the flow at the minimum window.
	auto BoundAfter = [](FCongestionController& Controller, uint32 InFlight, bool bStartBound)
	{
		Util::IsCwndBound(Controller) = bStartBound;
		Util::BytesInFlight(Controller) = InFlight;
		Util::UpdateBoundedness(Controller, StartSeconds);
		return Util::IsCwndBound(Controller);
	};

	SECTION("ACK-only packets are tracked but not in flight")
	{
		// RFC 9002 § B.2; tracked so that their acknowledgements are still progress.
		FCongestionController Controller = Util::Make();
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), 41, /*bContainsData*/ false, StartSeconds + 0.001);
		CHECK(Util::BytesInFlight(Controller) == SegmentBytes);

		const double Armed = Util::PTODeadline(Controller);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.2);
		CHECK(Util::BytesInFlight(Controller) == SegmentBytes);
		CHECK(Util::PTODeadline(Controller) > Armed);
	}

	SECTION("A lost packet that carried no data is not a congestion event")
	{
		// RFC 9002 § B.8; reducing from a flight of nothing would floor the window on a lost keep-alive.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 40 * SegmentBytes;
		Controller.OnSend(FPacketId(1), 41, /*bContainsData*/ false, StartSeconds);
		REQUIRE(Util::IntervalEndPacket(Controller) == FPacketId(1));

		const double Armed = Util::PTODeadline(Controller);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == 40 * SegmentBytes);
		CHECK(Util::LossesSinceLastAck(Controller) == 0);
		CHECK(Util::PTODeadline(Controller) > Armed); // still progress from the peer
		CHECK_FALSE(Util::IntervalEndPacket(Controller).IsSet());
	}

	SECTION("At the minimum window the band clamps to half the window")
	{
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 2 * SegmentBytes;

		CHECK(BoundAfter(Controller, 2 * SegmentBytes, false));
		CHECK(BoundAfter(Controller, SegmentBytes, true));
		CHECK_FALSE(BoundAfter(Controller, 0, true));
	}

	SECTION("At a larger window the band is the full three segments")
	{
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 10 * SegmentBytes;

		CHECK(BoundAfter(Controller, 10 * SegmentBytes, false));
		CHECK(BoundAfter(Controller, 9 * SegmentBytes, true));
		CHECK(BoundAfter(Controller, 7 * SegmentBytes, true)); // the band's edge
		CHECK_FALSE(BoundAfter(Controller, 6 * SegmentBytes, true));
	}

	SECTION("Unbound time accrues only while unbound")
	{
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 10 * SegmentBytes;
		Util::IsCwndBound(Controller) = false;
		Util::UnboundSince(Controller) = StartSeconds;
		Util::TotalUnbound(Controller) = 0.0;

		// Filling the window banks the open unbound period.
		Util::BytesInFlight(Controller) = 10 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 3.0);
		CHECK(FMath::IsNearlyEqual(Util::TotalUnbound(Controller), 3.0, UE_KINDA_SMALL_NUMBER));

		Util::UpdateBoundedness(Controller, StartSeconds + 8.0);
		CHECK(FMath::IsNearlyEqual(Util::TotalUnbound(Controller), 3.0, UE_KINDA_SMALL_NUMBER));
	}

	SECTION("The pipeACK clock stops while application limited and runs while bound")
	{
		// On wall time a quiet period would expire the measurement taken before it.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 10 * SegmentBytes;
		Util::SetAppLimited(Controller, true);
		Util::AppLimitedSince(Controller) = StartSeconds;
		Util::TotalAppLimited(Controller) = 0.0;

		const double Idle = Util::BoundClock(Controller, StartSeconds + 60.0);
		CHECK(FMath::IsNearlyEqual(Idle, Util::BoundClock(Controller, StartSeconds), UE_KINDA_SMALL_NUMBER));

		Util::BytesInFlight(Controller) = 10 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 60.0);
		CHECK(FMath::IsNearlyEqual(Util::BoundClock(Controller, StartSeconds + 64.0), Idle + 4.0, UE_KINDA_SMALL_NUMBER));
	}

	SECTION("Unbound time from an earlier epoch is not charged against the current one")
	{
		// Otherwise entering congestion avoidance after a quiet period starts t already spent.
		FCongestionController Controller = Util::Make();
		Util::TotalUnbound(Controller) = 30.0;
		Util::IsCwndBound(Controller) = true;
		Util::State(Controller) = Util::EState::SlowStart;
		Util::Window(Controller) = 10 * SegmentBytes;

		Util::StartCongestionAvoidance(Controller, StartSeconds);
		CHECK(FMath::IsNearlyEqual(Util::UnboundAtEpoch(Controller), 30.0, UE_KINDA_SMALL_NUMBER));

		// Compared against a flow with no history, since without the offset t would read 35 s here, which also grows the window.
		FCongestionController Fresh = Util::Make();
		Util::TotalUnbound(Fresh) = 0.0;
		Util::IsCwndBound(Fresh) = true;
		Util::State(Fresh) = Util::EState::SlowStart;
		Util::Window(Fresh) = 10 * SegmentBytes;
		Util::StartCongestionAvoidance(Fresh, StartSeconds);

		CHECK(Util::CalculateWindow(Controller, StartSeconds + 5.0, StartSeconds + 5.0)
			== Util::CalculateWindow(Fresh, StartSeconds + 5.0, StartSeconds + 5.0));
	}

	SECTION("The BDP cap binds the flow just as the congestion window does")
	{
		// Reading a flow held at the cap as unbound froze pipeACK, which held the cap down.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 64 * SegmentBytes;

		Util::SeedDelivery(Controller, 10 * SegmentBytes); // above the initial-window floor at the cruise gain
		const uint32 Cap = Util::BDPCap(Controller).GetValue();
		REQUIRE(Cap < 64 * SegmentBytes);

		Util::BytesInFlight(Controller) = Cap;
		Util::UpdateBoundedness(Controller, StartSeconds);
		CHECK_FALSE(Util::IsAppLimited(Controller));
		CHECK_FALSE(Util::IsCwndBound(Controller)); // cwnd has been given no evidence about itself

		// Below the cap by more than the debounce band.
		Util::BytesInFlight(Controller) = Cap > 5 * SegmentBytes ? Cap - 5 * SegmentBytes : 0;
		Util::UpdateBoundedness(Controller, StartSeconds + 1.0);
		CHECK(Util::IsAppLimited(Controller));
	}

	SECTION("The CUBIC curve does not advance while only the BDP cap is the limit, but the pipeACK clock still runs")
	{
		// An ack that arrived while the cap held the flow back says nothing about cwnd, but delivery at the cap still measures the path. Nothing is
		// sent here, so limit(maxFS) holds the window too; W_est may still grow under it.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 64 * SegmentBytes;
		Util::WindowMax(Controller) = 64 * SegmentBytes;
		Util::WindowAtEpoch(Controller) = 64 * SegmentBytes;
		Util::WindowPrior(Controller) = 64 * SegmentBytes;
		Util::RenoWindowEstimate(Controller) = 64 * SegmentBytes;
		Util::TimeEpoch(Controller) = StartSeconds;

		Util::SeedDelivery(Controller, 10 * SegmentBytes); // above the initial-window floor at the cruise gain

		Util::BytesInFlight(Controller) = Util::BDPCap(Controller).GetValue();
		Util::UpdateBoundedness(Controller, StartSeconds);
		REQUIRE_FALSE(Util::IsAppLimited(Controller));
		REQUIRE_FALSE(Util::IsCwndBound(Controller));

		const uint32 Before = Util::Window(Controller);
		Util::UpdateWindow(Controller, SegmentBytes, StartSeconds + 0.1);
		CHECK(Util::Window(Controller) == Before);

		const double Elapsed = Util::BoundClock(Controller, StartSeconds + 4.0) - Util::BoundClock(Controller, StartSeconds);
		CHECK(FMath::IsNearlyEqual(Elapsed, 4.0, UE_KINDA_SMALL_NUMBER));
	}

	SECTION("An ack cannot find the flow unbound, but a send that leaves the window unfilled can")
	{
		// A frame's batch of acks drains the window and the flush refills it; an ack allowed to unbind would flip the latch twice a frame.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 20 * SegmentBytes;
		Util::IsCwndBound(Controller) = true;
		Util::SetAppLimited(Controller, false);

		Util::BytesInFlight(Controller) = 4 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 1.0, /*bIsSendOpportunity*/ false);
		CHECK(Util::IsCwndBound(Controller));
		CHECK_FALSE(Util::IsAppLimited(Controller));

		Util::BytesInFlight(Controller) = 20 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 1.03, /*bIsSendOpportunity*/ true);
		CHECK(Util::IsCwndBound(Controller));

		Util::BytesInFlight(Controller) = 4 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 2.0, /*bIsSendOpportunity*/ true);
		CHECK_FALSE(Util::IsCwndBound(Controller));
		CHECK(Util::IsAppLimited(Controller));
	}

	SECTION("The application-limited clock starts at the unfilled send, not the ack that freed the window")
	{
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 20 * SegmentBytes;
		Util::SetAppLimited(Controller, false);
		Util::TotalAppLimited(Controller) = 0.0;

		// Acks at the start of the frame, the flush at the end of it.
		Util::BytesInFlight(Controller) = 4 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds, /*bIsSendOpportunity*/ false);
		Util::BytesInFlight(Controller) = 20 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 0.03, /*bIsSendOpportunity*/ true);
		CHECK(FMath::IsNearlyEqual(Util::TotalAppLimited(Controller), 0.0, UE_KINDA_SMALL_NUMBER));

		// A flush that cannot fill the window is the evidence.
		Util::BytesInFlight(Controller) = 4 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 1.0, /*bIsSendOpportunity*/ true);
		Util::BytesInFlight(Controller) = 20 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 3.0, /*bIsSendOpportunity*/ true);
		CHECK(FMath::IsNearlyEqual(Util::TotalAppLimited(Controller), 2.0, UE_KINDA_SMALL_NUMBER));
	}
}

TEST_CASE("Net::TrafficControl::PipeAckRetention", "[Net][TrafficControl]")
{
	// Quiet gameplay delivers a fraction of what the last dense area proved, and a three second window would expire the proof. The hold is this
	// controller's rule; its bound is RFC 7661 § 4.4's five minutes.
	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);
	constexpr uint32 RetainedSegments = 40;

	auto MakeProvenFlow = [&](uint32 IntervalSegments) -> FCongestionController
	{
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 64 * SegmentBytes;
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);

		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.BeginSamplePeriod(StartSeconds - MinRTT.GetTotalSeconds());
		Rate.AddBytes(RetainedSegments * SegmentBytes); // over one round trip
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);

		Rate.AddBytes(IntervalSegments * SegmentBytes); // the interval in progress, open since StartSeconds
		return Controller;
	};

	SECTION("A lean interval on a healthy path holds the ceiling")
	{
		FCongestionController Controller = MakeProvenFlow(4);
		REQUIRE(Util::IsPathQueueingLow(Controller));

		Util::UpdatePipeACKRetention(Controller, StartSeconds + 3.0);
		CHECK(Util::IsRetainingPipeACK(Controller));
	}

	SECTION("An interval above half the retained rate ages it normally")
	{
		FCongestionController Controller = MakeProvenFlow(RetainedSegments / 2 + 1);

		Util::UpdatePipeACKRetention(Controller, StartSeconds + MinRTT.GetTotalSeconds()); // over the same round trip as the proof
		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
	}

	SECTION("Half the bytes over half the round trip are not lean")
	{
		// The round trip shortens once the queue startup built drains; the proof was a rate, not bytes per round trip. Counted in bytes the interval
		// would be lean, at under a third of the retained sample; as a rate it is above half.
		FCongestionController Controller = MakeProvenFlow(RetainedSegments * 3 / 10);

		Util::UpdatePipeACKRetention(Controller, StartSeconds + MinRTT.GetTotalSeconds() / 2.0);
		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
	}

	SECTION("The same lean interval ages it once the path shows queueing")
	{
		FCongestionController Controller = MakeProvenFlow(4);

		// A standing queue beyond what the cap permits, so low delivery may be the path rather than the game.
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Util::RTT(Controller).AddSample(MinRTT * 6, /*bIsCleanSample*/ false, StartSeconds);
		}
		REQUIRE_FALSE(Util::IsPathQueueingLow(Controller));

		Util::UpdatePipeACKRetention(Controller, StartSeconds + 3.0);
		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
	}

	SECTION("The ceiling is released once it has been held for the non-validated phase limit")
	{
		FCongestionController Controller = MakeProvenFlow(4);
		Util::PipeACKRetainedSince(Controller) = StartSeconds;

		Util::UpdatePipeACKRetention(Controller, StartSeconds + Util::NonValidatedLimitSeconds() - 1.0);
		CHECK(Util::IsRetainingPipeACK(Controller));

		Util::UpdatePipeACKRetention(Controller, StartSeconds + Util::NonValidatedLimitSeconds() + 1.0);
		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
	}

	SECTION("Holding the ceiling stops the clock that ages it")
	{
		// The hold works through the bound state: a flow delivering far below what it proved is application limited in effect.
		FCongestionController Controller = MakeProvenFlow(4);
		Util::BytesInFlight(Controller) = 64 * SegmentBytes;
		Util::SetAppLimited(Controller, false);

		Util::UpdatePipeACKRetention(Controller, StartSeconds + 0.2);
		Util::UpdateBoundedness(Controller, StartSeconds + 0.2, /*bIsSendOpportunity*/ false);
		REQUIRE(Util::IsRetainingPipeACK(Controller));
		CHECK(Util::IsAppLimited(Controller));

		const double Elapsed = Util::BoundClock(Controller, StartSeconds + 30.0) - Util::BoundClock(Controller, StartSeconds + 0.2);
		CHECK(FMath::IsNearlyEqual(Elapsed, 0.0, UE_KINDA_SMALL_NUMBER));
	}

	SECTION("Filling the window does not end the hold")
	{
		// Otherwise one full flush during a quiet stretch restarts the clock.
		FCongestionController Controller = MakeProvenFlow(4);
		Util::SetAppLimited(Controller, true);
		Util::AppLimitedSince(Controller) = StartSeconds;

		Util::UpdatePipeACKRetention(Controller, StartSeconds + 0.2);
		REQUIRE(Util::IsRetainingPipeACK(Controller));

		Util::BytesInFlight(Controller) = 64 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds + 1.0, /*bIsSendOpportunity*/ true);
		CHECK(Util::IsAppLimited(Controller));
	}

	SECTION("Loss releases the hold")
	{
		FCongestionController Controller = MakeProvenFlow(4);
		Util::UpdatePipeACKRetention(Controller, StartSeconds + 0.2);
		REQUIRE(Util::IsRetainingPipeACK(Controller));

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.201);

		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
		CHECK_FALSE(Util::PipeACKRetainedSince(Controller).IsSet());
	}
}

TEST_CASE("Net::TrafficControl::WindowedMax", "[Net][TrafficControl]")
{
	// The filter pipeACK is kept in: RFC 7661 § 4.2's highest sample within the sampling period, bucketed as § 4.5.1 suggests.

	using FMaxFilter = UE::Net::TWindowedMax<uint32>;
	const FTimespan Window = FTimespan::FromSeconds(3.0);

	SECTION("A higher sample is reported immediately")
	{
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(100, Window, StartSeconds + 0.1);
		CHECK(Filter.Get().GetValue() == 100u);

		Filter.Update(500, Window, StartSeconds + 0.2);
		CHECK(Filter.Get().GetValue() == 500u);
	}

	SECTION("A peak is held for at least three quarters of the window")
	{
		// The retention four buckets guarantee; beyond it the peak's bucket may already have been recycled.
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);

		for (int32 Index = 1; Index <= 8; ++Index)
		{
			Filter.Update(10, Window, StartSeconds + 0.25 * Index);
			CHECK(Filter.Get().GetValue() == 500u);
		}
	}

	SECTION("A peak expires once the window has passed")
	{
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);
		for (int32 Index = 1; Index <= 20; ++Index)
		{
			Filter.Update(50, Window, StartSeconds + 0.25 * Index);
		}

		CHECK(Filter.Get().GetValue() == 50u);
	}

	SECTION("Samples added without aging do not bank time against a later aging sample")
	{
		// Otherwise a run of them hands the next aging call more than a window of elapsed time, which retires the lot rather than nothing.
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);

		double Now = StartSeconds;
		for (int32 Index = 1; Index <= 20; ++Index)
		{
			Now += 0.25;
			Filter.UpdateWithoutAging(10, Now);
		}

		CHECK(Filter.Get().GetValue() == 500u);

		// The next aging sample retires one bucket's worth.
		Filter.Update(10, Window, Now + 0.25);
		CHECK(Filter.Get().GetValue() == 500u);
	}

	SECTION("Aging intervals still retire, however many non-aging ones are interleaved")
	{
		// A non-aging sample forgives its own interval, not what an aging interval had accrued; forgiving the bucket would stop the filter aging
		// for the life of the connection.
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);

		// Only the aging half counts toward the window, so retiring the peak takes twice as long.
		double Now = StartSeconds;
		for (int32 Index = 1; Index <= 60; ++Index)
		{
			Now += 0.1;
			Filter.UpdateWithoutAging(10, Now);
			Now += 0.1;
			Filter.Update(50, Window, Now);
		}

		CHECK(Filter.Get().GetValue() == 50u);
	}

	SECTION("A single long stall cannot define the maximum")
	{
		// The reason for the raised sampling-period floor: otherwise a hitch becomes the measured capacity.
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);
		Filter.Update(0, Window, StartSeconds + 1.0);
		Filter.Update(0, Window, StartSeconds + 1.4);

		CHECK(Filter.Get().GetValue() == 500u);
	}

	SECTION("A gap longer than the window discards everything")
	{
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);
		Filter.Update(7, Window, StartSeconds + 4.0);

		CHECK(Filter.Get().GetValue() == 7u);
	}
}

TEST_CASE("Net::TrafficControl::BDPCap", "[Net][TrafficControl]")
{
	// The cap: the cruise gain times the measured delivery rate times MinRTT. RateCruise covers the gains, the probe and the retire rule.

	SECTION("An unmeasured path reports no cap rather than the floor")
	{
		// RFC 7661 § 4.2's undefined value; the floor would throttle slow start while it discovers the path.
		FCongestionController Controller = Util::Make();

		CHECK_FALSE(Util::DeliveryRate(Controller).GetBytesDeliveredPerRTT().IsSet());
		CHECK_FALSE(Util::BDPCap(Controller).IsSet());
	}

	SECTION("An idle period does not expire the measurement taken before it")
	{
		// Keep-alives keep clocking intervals through a quiet minute, and none of those near-zero samples measured the path.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(100), /*bIsCleanSample*/ true, StartSeconds); // what the keep-alives below measure
		Util::Window(Controller) = 16 * SegmentBytes; // large enough that the trickle below reads as unbound

		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Util::SeedDelivery(Controller, 16 * SegmentBytes);
		const double Peak = Rate.GetBytesPerSecond().GetValue();
		REQUIRE(Util::BDPCap(Controller).Get(0) > 4 * SegmentBytes); // Get(0): a cap under the floor reports unset

		// A minute of keep-alives, one in flight at a time.
		uint64 NextPacket = 1;
		for (int32 Index = 0; Index < 300; ++Index)
		{
			const double Now = StartSeconds + 0.2 * Index;
			const FPacketId PacketId(NextPacket++);
			Controller.OnSend(PacketId, 64, /*bContainsData*/ false, Now);
			Controller.OnAck(PacketId, Now + 0.1);
		}

		CHECK(Rate.GetBytesPerSecond().GetValue() == Peak);
		CHECK(Util::BDPCap(Controller).Get(0) > 4 * SegmentBytes);
	}

	SECTION("A cap below the initial window is floored at it")
	{
		// A trickle would otherwise drive the cap below one segment and IsNetReady could never return true; RFC 6928 § 2's initial window may be
		// sent with no measurement at all. A path whose product really is that small is still bounded there.
		FCongestionController Controller = Util::Make();

		Util::SeedDelivery(Controller, 1);
		CHECK(Util::BDPCap(Controller).Get(0) == Util::InitialWindow);

		Util::SeedDelivery(Controller, 40 * SegmentBytes, StartSeconds + 0.1);
		REQUIRE(Util::BDPCap(Controller).IsSet());
		CHECK(Util::BDPCap(Controller).GetValue() >= Util::InitialWindow);
	}

	SECTION("At LAN latency the cap sits at the initial window and CUBIC alone binds")
	{
		// A round trip far below the send cadence delivers a packet or two per RTT, so the cap sits on its floor, no tighter than the window it
		// started from.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(1), /*bIsCleanSample*/ true, StartSeconds);

		Util::SeedDelivery(Controller, 2 * SegmentBytes);
		REQUIRE(Util::BDPCap(Controller).Get(0) == Util::InitialWindow);

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(StartSeconds + 0.001);
		CHECK(Allowance.Bytes > 0);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::CUBICWindow);
	}

	SECTION("A round-trip sample taken while pushing on a limit counts only if it lowers MinRTT")
	{
		// Covers the app-limited state read when the pending sample commits; the MinRTT sections call AddSample directly.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 40 * SegmentBytes;

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::SetAppLimited(Controller, true);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		// Slower, under load: not a measurement, so the age keeps counting from the first sample. The first sample commits with this send.
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.3);
		REQUIRE(FMath::IsNearlyEqual(Util::RTT(Controller).GetMinRTT().GetTotalMilliseconds(), 200.0, 1.0));
		Util::SetAppLimited(Controller, false);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.55);
		Controller.OnFlushEnd(StartSeconds + 0.55);
		CHECK(FMath::IsNearlyEqual(Util::RTT(Controller).GetMinRTTAge(StartSeconds + 0.55).GetTotalSeconds(), 0.35, 1e-3));

		// Faster, under load: taken.
		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.6);
		// The send re-latches the flag.
		Util::SetAppLimited(Controller, false);
		Controller.OnAck(FPacketId(3), StartSeconds + 0.65);
		Controller.OnFlushEnd(StartSeconds + 0.65); // the tick's sample is committed once its acknowledgements are in
		CHECK(Util::RTT(Controller).GetMinRTT() < FTimespan::FromMilliseconds(100));
	}

	SECTION("A larger delivery sample is adopted in full")
	{
		// Otherwise slow start is throttled to a fraction of the window it is discovering.
		FCongestionController Controller = Util::Make();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		Rate.AddBytes(4 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		const uint32 Before = Rate.GetBytesDeliveredPerRTT().GetValue();

		Rate.AddBytes(Before * 4);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.1);

		CHECK(Rate.GetBytesDeliveredPerRTT().GetValue() == Before * 4);
	}

	SECTION("A lean interval does not erode the estimate while it is still in the window")
	{
		// RFC 7661 § 4.2's maximum within the sampling period. A decaying average once let a loss collapse the cap that then throttled recovery.
		FCongestionController Controller = Util::Make();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		Rate.AddBytes(16 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		const uint32 Peak = Rate.GetBytesDeliveredPerRTT().GetValue();

		for (int32 Index = 1; Index <= 5; ++Index)
		{
			Rate.AddBytes(SegmentBytes);
			Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.3 * Index);
		}

		CHECK(Rate.GetBytesDeliveredPerRTT().GetValue() == Peak);
	}

}

TEST_CASE("Net::TrafficControl::PipeAck", "[Net][TrafficControl]")
{
	// RFC 7661's pipeACK: how it is measured, and what the RFC 9438 § 4.6 decrease does with it.

	SECTION("A loss during a lean interval reduces from recent delivery, not from flight size")
	{
		// RFC 7661 § 4.4.1's substitution, which RFC 9438 § 4.6 points at; it applies while the window is non-validated, as a window well above the
		// measured delivery is.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 40 * SegmentBytes;
		Util::WindowMax(Controller) = 40 * SegmentBytes;
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		Rate.AddBytes(16 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.1);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);

		// A flight size of one segment would have floored ssthresh.
		CHECK(Util::SlowStartThreshold(Controller) > 2 * SegmentBytes);
		CHECK(Util::Window(Controller) > 2 * SegmentBytes);
	}

	SECTION("A steady flow measures its own delivery rate")
	{
		// RFC 7661 § 4.2's sample over whole rounds. Acknowledgements land before the round's sends, as TickDispatch runs before TickFlush; the
		// reverse order would hide an interval that starts at the wrong instant.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 64 * SegmentBytes; // not the constraint

		constexpr double RoundTrip = 0.2;
		constexpr int32 PacketsPerRound = 8;
		constexpr int32 Rounds = 20;

		uint64 NextSend = 1, NextAck = 1;
		for (int32 Round = 0; Round < Rounds; ++Round)
		{
			const double Now = StartSeconds + Round * RoundTrip;

			if (Round > 0)
			{
				for (int32 Index = 0; Index < PacketsPerRound; ++Index)
				{
					Controller.OnAck(FPacketId(NextAck++), Now + 0.001 * Index);
				}
			}

			for (int32 Index = 0; Index < PacketsPerRound; ++Index)
			{
				Controller.OnSend(FPacketId(NextSend++), SegmentBytes, /*bContainsData*/ true, Now + 0.002 * PacketsPerRound);
			}
		}

		// Intervals tile acknowledgement to acknowledgement, so the sample is the round's whole delivery; an earlier anchoring read one segment here.
		constexpr uint32 DeliveredPerRoundTrip = PacketsPerRound * SegmentBytes;
		const uint32 Measured = Util::DeliveryRate(Controller).GetBytesDeliveredPerRTT().GetValue();
		CHECK(Measured >= DeliveredPerRoundTrip);
		CHECK(Measured <= DeliveredPerRoundTrip + SegmentBytes);
	}

	SECTION("A NAK for the tracked packet discards its interval")
	{
		// Folded into the next interval, two intervals' delivery would read as one and the maximum would hold it for a sampling period.
		FCongestionController Controller = Util::Make();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Rate.AddBytes(20 * SegmentBytes);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.1);

		Rate.AddBytes(2 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2);
		CHECK(Rate.GetBytesDeliveredPerRTT().GetValue() == 2 * SegmentBytes);
	}

	SECTION("A recovery that reduced from pipeACK discards it when the period ends")
	{
		// RFC 7661 § 4.4.1. Until a new sample lands the window reads as validated.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 40 * SegmentBytes;
		Util::WindowMax(Controller) = 40 * SegmentBytes;

		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(16 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.001);
		REQUIRE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		REQUIRE(Rate.GetBytesDeliveredPerRTT().IsSet());

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.002);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.2);

		REQUIRE_FALSE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK_FALSE(Rate.GetBytesDeliveredPerRTT().IsSet());
		CHECK(Util::IsWindowValidated(Controller)); // the undefined value reads as validated, RFC 7661 § 4.2
	}

	SECTION("Ending that recovery drops the tracked packet, so the next sample covers a whole interval")
	{
		// Left running, the interval in progress would report a fraction of a round trip as a whole one into the emptied window.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 40 * SegmentBytes;
		Util::WindowMax(Controller) = 40 * SegmentBytes;

		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(16 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		// Tracked before the period opens, so it is not also the packet that ends it.
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::StartRecovery(Controller, StartSeconds + 0.001);
		REQUIRE(Util::IntervalEndPacket(Controller).GetValue() == FPacketId(1));

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.002); // ends the period when acked

		// Packet 3 takes the tracker mid-period.
		Controller.OnAck(FPacketId(1), StartSeconds + 0.1);
		REQUIRE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.101);
		REQUIRE(Util::IntervalEndPacket(Controller).GetValue() == FPacketId(3));

		Controller.OnAck(FPacketId(2), StartSeconds + 0.2);

		REQUIRE_FALSE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK_FALSE(Util::IntervalEndPacket(Controller).IsSet());
	}

	SECTION("Abandoning a recovery period for slow start still discards pipeACK")
	{
		// RFC 7661 § 4.4.1 requires the discard however the period ends.
		FCongestionController Controller = Util::Make();

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.1);
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();

		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 40 * SegmentBytes;
		Util::WindowMax(Controller) = 40 * SegmentBytes;
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(16 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.1);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(2), StartSeconds + 0.3);
		REQUIRE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		REQUIRE(Rate.GetBytesDeliveredPerRTT().IsSet());

		const double AfterOutage = StartSeconds + 0.1 + Threshold + 1.0;
		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.31); // outstanding across the silence
		Util::LossesSinceLastAck(Controller) = 2;
		Controller.OnAck(FPacketId(3), AfterOutage);

		REQUIRE(Util::State(Controller) == Util::EState::SlowStart);
		CHECK_FALSE(Rate.GetBytesDeliveredPerRTT().IsSet());
	}

	SECTION("A period that reduced from flight size still discards the interval open across it")
	{
		// Bytes counted under the reduced window would read as one round trip's delivery. RFC 7661 § 4.2.
		FCongestionController Controller = Util::Make();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		Rate.AddBytes(4 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		const uint32 Retained = Rate.GetBytesDeliveredPerRTT().GetValue();

		Rate.AddBytes(40 * SegmentBytes); // under the reduced window, left in the interval when the period ends
		Util::EndRecovery(Controller, StartSeconds + 0.1);

		Rate.AddBytes(SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2);

		CHECK(Rate.GetBytesDeliveredPerRTT().GetValue() == Retained);
	}

	SECTION("A recovery that reduced from flight size leaves pipeACK alone")
	{
		// The discard belongs to RFC 7661 § 4.4.1's form of the reduction; a validated window took RFC 9438 § 4.6's.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 20 * SegmentBytes;
		Util::WindowMax(Controller) = 20 * SegmentBytes;
		Util::BytesInFlight(Controller) = 20 * SegmentBytes;

		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(20 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE(Util::IsWindowValidated(Controller));

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.001);
		REQUIRE(Util::State(Controller) == Util::EState::RecoveryPeriod);

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.002);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.2);

		REQUIRE_FALSE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Rate.GetBytesDeliveredPerRTT().IsSet());
	}
}

TEST_CASE("Net::TrafficControl::WindowValidation", "[Net][TrafficControl]")
{
	// RFC 7661's non-validated phase.

	// pipeACK at a quarter of the window, inside RFC 7661 § 4.4's half-window test.
	auto MakeNonValidated = [](FCongestionController& Controller, const uint32 WindowSegments)
	{
		Util::Window(Controller) = WindowSegments * SegmentBytes;
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::DeliveryRate(Controller).AddBytes(WindowSegments * SegmentBytes / 4);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));
	};

	SECTION("A window twice what delivery justifies is non-validated")
	{
		// RFC 7661 § 4.4.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 64 * SegmentBytes;
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		Rate.AddBytes(32 * SegmentBytes);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		CHECK(Util::IsWindowValidated(Controller));

		Util::Window(Controller) = 65 * SegmentBytes;
		CHECK_FALSE(Util::IsWindowValidated(Controller));
	}

	SECTION("An unmeasured path is not non-validated")
	{
		// RFC 7661 § 4.2: the undefined value inhibits entering the phase, or a connection that has sent nothing would have its window halved.
		FCongestionController Controller = Util::Make();

		CHECK(Util::IsWindowValidated(Controller));

		Util::UpdateWindowValidation(Controller, StartSeconds);
		Util::UpdateWindowValidation(Controller, StartSeconds + 2 * Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == Util::InitialWindow);
	}

	SECTION("A window still non-validated after the limit is halved, and slow start resumes")
	{
		// RFC 7661 § 4.4.3: ssthresh = max(ssthresh, 3*cwnd/4), then cwnd = max((1/2)*cwnd, IW), which leaves ssthresh above cwnd.
		FCongestionController Controller = Util::Make();
		MakeNonValidated(Controller, 64);
		Util::SlowStartThreshold(Controller) = 0;

		Util::UpdateWindowValidation(Controller, StartSeconds);
		CHECK(Util::Window(Controller) == 64 * SegmentBytes); // the period has to elapse first

		Util::UpdateWindowValidation(Controller, StartSeconds + Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == 32 * SegmentBytes);
		CHECK(Util::SlowStartThreshold(Controller) == 48 * SegmentBytes);
		CHECK(Util::State(Controller) == Util::EState::SlowStart);
		CHECK(Util::SlowStartThreshold(Controller) > Util::Window(Controller));
	}

	SECTION("A validated window is left alone however long it is held")
	{
		// RFC 7661 § 4.4.3 is owed only by a sender that stayed in the phase.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 64 * SegmentBytes;
		Util::DeliveryRate(Controller).AddBytes(48 * SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE(Util::IsWindowValidated(Controller));

		Util::UpdateWindowValidation(Controller, StartSeconds);
		Util::UpdateWindowValidation(Controller, StartSeconds + 10 * Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == 64 * SegmentBytes);
	}

	SECTION("Becoming validated part way through restarts the clock")
	{
		// RFC 7661 § 4.4 concludes the phase as soon as delivery passes half the window, so the period waited out is one continuous phase.
		FCongestionController Controller = Util::Make();
		MakeNonValidated(Controller, 64);

		Util::UpdateWindowValidation(Controller, StartSeconds);

		// Delivery catches up, so the phase ends.
		Util::DeliveryRate(Controller).AddBytes(48 * SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 1.0);
		Util::UpdateWindowValidation(Controller, StartSeconds + 1.0);

		// Falling behind again starts a fresh period.
		Util::Window(Controller) = 256 * SegmentBytes;
		Util::UpdateWindowValidation(Controller, StartSeconds + 2.0);
		Util::UpdateWindowValidation(Controller, StartSeconds + Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == 256 * SegmentBytes);

		Util::UpdateWindowValidation(Controller, StartSeconds + 2.0 + Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == 128 * SegmentBytes);
	}

	SECTION("Repeated reductions settle at twice the measured delivery, not at the initial window")
	{
		// Each halving makes RFC 7661 § 4.4's validation test easier to satisfy, so it converges rather than collapsing a quiet connection.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 256 * SegmentBytes;
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::DeliveryRate(Controller).AddBytes(16 * SegmentBytes); // far enough below the window that one halving is not enough
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		const uint32 PipeACK = Util::DeliveryRate(Controller).GetBytesDeliveredPerRTT().GetValue();

		double Now = StartSeconds;
		Util::UpdateWindowValidation(Controller, Now);
		Now += Util::NonValidatedLimitSeconds();
		Util::UpdateWindowValidation(Controller, Now);
		REQUIRE(Util::Window(Controller) == 128 * SegmentBytes);

		// The second halving is owed a period of its own.
		Util::UpdateWindowValidation(Controller, Now + 1.0);
		CHECK(Util::Window(Controller) == 128 * SegmentBytes);

		for (int32 Index = 0; Index < 8; ++Index)
		{
			Now += Util::NonValidatedLimitSeconds();
			Util::UpdateWindowValidation(Controller, Now);
		}

		CHECK(Util::Window(Controller) > Util::InitialWindow);
		CHECK(Util::Window(Controller) == 2 * PipeACK);
		CHECK(Util::IsWindowValidated(Controller));
	}

	SECTION("The reduction stops at the initial window")
	{
		// RFC 7661 § 4.4.3's max((1/2)*cwnd, IW); IW is RFC 6928 § 2's ten segments.
		FCongestionController Controller = Util::Make();
		MakeNonValidated(Controller, 12); // halving alone would land below IW

		Util::UpdateWindowValidation(Controller, StartSeconds);
		Util::UpdateWindowValidation(Controller, StartSeconds + Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == Util::InitialWindow);
	}

	SECTION("A window already below the initial window is not raised to it")
	{
		// RFC 7661 § 4.4.3's "no greater than"; read as an assignment it would hand a connection just cut by congestion a tenfold increase.
		FCongestionController Controller = Util::Make();
		MakeNonValidated(Controller, 4);

		Util::UpdateWindowValidation(Controller, StartSeconds);
		Util::UpdateWindowValidation(Controller, StartSeconds + Util::NonValidatedLimitSeconds());
		CHECK(Util::Window(Controller) == 4 * SegmentBytes);
	}
}

TEST_CASE("Net::TrafficControl::NonCongestiveLoss", "[Net][TrafficControl]")
{
	// RFC 8511 § 3 selects the decrease from the signal. The bounds on believing the peer's attribution, the queueing-delay gate and the recency
	// window, are this controller's; the gate's floor is one tick, MaxAckDelaySeconds.

	constexpr uint32 WindowSegments = 20;
	constexpr uint32 WindowBytes = WindowSegments * SegmentBytes;
	constexpr uint32 FlightAtReductionBytes = WindowBytes - SegmentBytes; // a NAK removes its packet from flight before the reduction reads it
	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);

	// A window the delivery rate validates, so the reduction takes RFC 9438 § 4.6's flight size rather than RFC 7661 § 4.4.1's pipeACK.
	auto MakeSteadyFlow = [&]() -> FCongestionController
	{
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(
			WindowSegments, FlightAtReductionBytes / SegmentBytes, MinRTT);
		Util::DeliveryRate(Controller).AddBytes(WindowBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		return Controller;
	};

	// The reduction's own arithmetic; computed in float the expectation would disagree by a byte.
	auto Reduced = [](uint32 FromBytes, float Beta)
	{
		return static_cast<uint32>(static_cast<double>(FromBytes) * Beta);
	};

	auto DriveLoss = [](FCongestionController& Controller, uint64 PacketId, double Now)
	{
		Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, Now);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(PacketId), Now + 0.001);
	};

	SECTION("An unattributed loss reduces by betacubic")
	{
		// RFC 9438 § 4.6's 0.7.
		FCongestionController Controller = MakeSteadyFlow();
		DriveLoss(Controller, 1, StartSeconds);

		CHECK(Util::Window(Controller) == Reduced(FlightAtReductionBytes, Util::Beta));
	}

	SECTION("A loss the peer attributes to its own processing reduces less, on an uncongested path")
	{
		// RFC 8511 § 3.1's 0.85 for CUBIC.
		FCongestionController Controller = MakeSteadyFlow();
		REQUIRE(Util::IsPathQueueingLow(Controller));

		Util::PeerProcessingCongestion(Controller) = StartSeconds;
		DriveLoss(Controller, 1, StartSeconds);

		CHECK(Util::Window(Controller) == Reduced(FlightAtReductionBytes, Util::NonCongestiveBeta));
		CHECK(Util::Window(Controller) > Reduced(FlightAtReductionBytes, Util::Beta));
	}

	SECTION("The attribution is disbelieved while queueing delay says the path is congested")
	{
		FCongestionController Controller = MakeSteadyFlow();

		// A standing queue beyond what the cap permits, so something other than this flow is filling it.
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Util::RTT(Controller).AddSample(MinRTT * 6, /*bIsCleanSample*/ false, StartSeconds);
		}
		REQUIRE_FALSE(Util::IsPathQueueingLow(Controller));

		Util::PeerProcessingCongestion(Controller) = StartSeconds;
		DriveLoss(Controller, 1, StartSeconds);

		CHECK(Util::Window(Controller) == Reduced(FlightAtReductionBytes, Util::Beta));
	}

	SECTION("A stale attribution does not excuse a later loss")
	{
		FCongestionController Controller = MakeSteadyFlow();

		Util::PeerProcessingCongestion(Controller) = StartSeconds;
		const double Later = StartSeconds + 4 * MinRTT.GetTotalSeconds();
		REQUIRE_FALSE(Util::HasRecentPeerProcessingCongestion(Controller, Later));

		DriveLoss(Controller, 1, Later);

		CHECK(Util::Window(Controller) == Reduced(FlightAtReductionBytes, Util::Beta));
	}

	SECTION("The notification alone reduces nothing")
	{
		// It is read ahead of the NAKs in the same header, which open the recovery from a flight that still holds the dropped packets; a report with no
		// NAK behind it may concern keep-alives only.
		FCongestionController Controller = MakeSteadyFlow();
		const uint32 Before = Util::Window(Controller);
		Controller.OnCongestionNotification(StartSeconds);

		CHECK(Util::Window(Controller) == Before);
		CHECK_FALSE(Util::IsInRecovery(Controller));
	}

	SECTION("A receiver that keeps reporting congestion keeps the reduced decrease")
	{
		// RFC 8511 § 4.2. Asserted on ssthresh, which is recomputed every time; cwnd stops moving once reduced and cannot tell the factors apart.
		FCongestionController Controller = MakeSteadyFlow();
		const uint32 Expected = Reduced(FlightAtReductionBytes, Util::NonCongestiveBeta);

		uint64 PacketId = 1;
		for (uint32 Round = 0; Round < 6; ++Round)
		{
			const double Now = StartSeconds + Round * 0.01;
			Util::PeerProcessingCongestion(Controller) = Now;
			DriveLoss(Controller, PacketId++, Now);

			CHECK(Util::SlowStartThreshold(Controller) == Expected);

			Util::State(Controller) = Util::EState::CongestionAvoidance; // so the next NAK opens a fresh period
		}
	}

	// One admitted sample, so the bound on how long the receiver's reports may bar samples has a start.
	auto AdmitSample = [&](FCongestionController& Controller) -> FTimespan
	{
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);
		Controller.OnFlushEnd(StartSeconds + 0.2);
		return Util::RTT(Controller).GetSmoothedRoundTripTime();
	};

	SECTION("A sample the receiver delayed does not raise SRTT")
	{
		// The delay was the receiver's stall, not the path's. RFC 9002 § 5.3.
		FCongestionController Controller = MakeSteadyFlow();
		const FTimespan Before = AdmitSample(Controller);

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Util::PeerProcessingCongestion(Controller) = StartSeconds + 1.1; // arrives with the ack; staged at send time it would be stale
		Controller.OnAck(FPacketId(2), StartSeconds + 1.1);
		Controller.OnFlushEnd(StartSeconds + 1.1);

		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime() == Before);
	}

	SECTION("The same sample raises SRTT when the receiver blamed the path")
	{
		// The positive control for the section above.
		FCongestionController Controller = MakeSteadyFlow();
		const FTimespan Before = AdmitSample(Controller);

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Controller.OnAck(FPacketId(2), StartSeconds + 1.1);
		Controller.OnFlushEnd(StartSeconds + 1.1);

		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime() > Before);
	}

	SECTION("Reports bar delayed samples for at most a second")
	{
		// RFC 9002 § 5.3 excuses a reported delay only up to the peer's declared maximum; past that it is the path's. A receiver that reports with
		// every acknowledgement must not freeze SRTT below the round trip.
		FCongestionController Controller = MakeSteadyFlow();
		const FTimespan Before = AdmitSample(Controller);

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Util::PeerProcessingCongestion(Controller) = StartSeconds + 1.3;
		Controller.OnAck(FPacketId(2), StartSeconds + 1.3); // 1.1 s since the last admitted sample
		Controller.OnFlushEnd(StartSeconds + 1.3);

		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime() > Before);
	}
}

TEST_CASE("Net::TrafficControl::WindowReductionInvariants", "[Net][TrafficControl]")
{
	// Ways a reduction has gone wrong.

	SECTION("Before anything is measured, a loss at a small flight reduces from the initial window")
	{
		// RFC 6928 lets the initial window go out unmeasured, so a lost packet from a flight of one says nothing a collapse to two segments would.
		FCongestionController Controller = Util::Make();
		REQUIRE_FALSE(Util::DeliveryRate(Controller).GetBytesDeliveredPerRTT().IsSet());
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);

		const uint32 Expected = static_cast<uint32>(static_cast<double>(Util::InitialWindow) * Util::Beta);
		CHECK(Util::Window(Controller) == Expected);
		CHECK(Util::SlowStartThreshold(Controller) == Expected);
	}

	SECTION("A window in use before the first sample reduces from its flight, so repeated losses still shrink it")
	{
		// Floored at the initial window on every loss, an unmeasured window in use would settle at Beta x the initial window however often it lost.
		FCongestionController Controller = Util::Make();
		REQUIRE_FALSE(Util::DeliveryRate(Controller).GetBytesDeliveredPerRTT().IsSet());
		REQUIRE(Util::Window(Controller) == Util::InitialWindow);
		for (uint64 Id = 1; Id <= 10; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds); // the whole initial window
		}
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		const uint32 FirstReduction = static_cast<uint32>(static_cast<double>(9 * SegmentBytes) * Util::Beta); // from the nine still in flight
		CHECK(Util::Window(Controller) == FirstReduction);
		for (uint64 Id = 2; Id <= 10; ++Id)
		{
			Controller.OnAck(FPacketId(Id), StartSeconds + 0.2); // the rest of the flight arrives; the tracked packet was the lost one, so no interval closes
		}
		REQUIRE(Util::IsInRecovery(Controller));

		// A loss of a packet sent in that period is a new congestion event (RFC 9002 § B.6), still before any delivery sample.
		for (uint64 Id = 11; Id <= 16; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.25); // the reduced window, in use again
		}
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(11), StartSeconds + 0.45);
		REQUIRE_FALSE(Util::DeliveryRate(Controller).GetBytesDeliveredPerRTT().IsSet());
		REQUIRE(Util::BytesInFlight(Controller) == 5 * SegmentBytes);
		CHECK(Util::Window(Controller) == static_cast<uint32>(static_cast<double>(5 * SegmentBytes) * Util::Beta)); // from the five, below Beta x IW
	}

	SECTION("A window left unused reduces from at least the initial window, whatever little was measured")
	{
		// RFC 7661 § 4.4.1's max(pipeACK, flight), floored at the initial window while the window is not validated.
		FCongestionController Controller = Util::Make();
		Util::DeliveryRate(Controller).AddBytes(2 * SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);

		CHECK(Util::Window(Controller) == static_cast<uint32>(static_cast<double>(Util::InitialWindow) * Util::Beta));
	}

	SECTION("A validated window reduces from its flight")
	{
		FCongestionController Controller = Util::Make();
		Util::DeliveryRate(Controller).AddBytes(8 * SegmentBytes); // at least half the window: validated
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE(Util::IsWindowValidated(Controller));
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);

		CHECK(Util::Window(Controller) == 2 * SegmentBytes); // the flight of one, at the two-segment floor
	}

	SECTION("Fast convergence lowers the watermark when the window never reached it")
	{
		// RFC 9438 § 4.7.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::WindowMax(Controller) = 40 * SegmentBytes;
		Util::Window(Controller) = 30 * SegmentBytes;
		Util::BytesInFlight(Controller) = 30 * SegmentBytes;

		Util::StartRecovery(Controller, StartSeconds);

		// Scaled by beta whatever decrease this reduction took: Wmax describes the curve's shape, not the reduction.
		const uint32 Expected =
			static_cast<uint32>(static_cast<double>(30 * SegmentBytes) * ((1.0 + Util::Beta) / 2.0));
		CHECK(Util::WindowMax(Controller) == Expected);
		CHECK(Util::WindowMax(Controller) < 30 * SegmentBytes);
	}

	SECTION("A window at or above the watermark sets the watermark to itself")
	{
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::WindowMax(Controller) = 30 * SegmentBytes;
		Util::Window(Controller) = 30 * SegmentBytes;
		Util::BytesInFlight(Controller) = 30 * SegmentBytes;

		Util::StartRecovery(Controller, StartSeconds);

		CHECK(Util::WindowMax(Controller) == 30 * SegmentBytes);
	}

	SECTION("The first acknowledgement does not declare persistent congestion")
	{
		// Measured from construction, a handshake that outlasted the threshold reset the window on its first ack.
		FCongestionController Controller = Util::Make();
		const double Late = StartSeconds + 60.0;

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, Late);
		Controller.OnAck(FPacketId(1), Late + 0.1);

		CHECK(Util::Window(Controller) == Util::InitialWindow + SegmentBytes); // grown, not reset; draft-ietf-ccwg-ratelimited-increase § 3
	}

	SECTION("A reduction never raises the window")
	{
		// Reliable bunches and oversized payloads flush past what the controller permitted, so the reduced basis can sit above cwnd.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 4 * SegmentBytes;
		Util::WindowMax(Controller) = 4 * SegmentBytes;
		Util::BytesInFlight(Controller) = 10 * SegmentBytes;

		// Below half the window, so RFC 7661 § 4.4.1's basis applies.
		Util::DeliveryRate(Controller).AddBytes(SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.1);

		CHECK(Util::Window(Controller) == 4 * SegmentBytes);
	}

	SECTION("A reduction never raises the window, including when the period ends")
	{
		// RFC 9937 § 6.4 restores cwnd to ssthresh a round trip later, so ssthresh has to be capped too.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 20 * SegmentBytes;
		Util::WindowMax(Controller) = 20 * SegmentBytes;
		Util::BytesInFlight(Controller) = 40 * SegmentBytes; // beyond cwnd / beta, where the reduced basis overtakes the window

		const uint32 WindowBefore = Util::Window(Controller);
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.001);
		REQUIRE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) <= WindowBefore);
		CHECK(Util::SlowStartThreshold(Controller) <= WindowBefore);

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.002);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.2);

		REQUIRE_FALSE(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) <= WindowBefore);
	}

	SECTION("The non-validated reduction waits for the recovery period to end")
	{
		// RFC 9002 § 7.3.2 keeps the window still for the period, so RFC 7661 § 4.4.3's reduction is deferred rather than dropped.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::RecoveryPeriod;
		Util::Window(Controller) = 40 * SegmentBytes;

		Util::DeliveryRate(Controller).AddBytes(SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		Util::UpdateWindowValidation(Controller, StartSeconds);
		Util::UpdateWindowValidation(Controller, StartSeconds + Util::NonValidatedLimitSeconds());

		CHECK(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) == 40 * SegmentBytes);

		// The clock kept running.
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::UpdateWindowValidation(Controller, StartSeconds + 2 * Util::NonValidatedLimitSeconds());

		CHECK(Util::Window(Controller) < 40 * SegmentBytes);
		CHECK(Util::State(Controller) == Util::EState::SlowStart);
	}
}

TEST_CASE("Net::TrafficControl::ProportionalRateReduction", "[Net][TrafficControl]")
{
	// RFC 9937 in isolation from the controller.

	using UE::Net::FProportionalRateReduction;

	// A target two thirds of the starting flight size, near βcubic and checkable by hand.
	constexpr uint32 FlightBytes = 30 * SegmentBytes;
	constexpr uint32 TargetBytes = 20 * SegmentBytes;

	SECTION("An empty pipe leaves the caller on its own arithmetic")
	{
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(0);

		CHECK_FALSE(ProportionalRateReduction.IsArmed());
		// RecoverFS is the denominator of RFC 9937 § 6.2's proportional step.
		ProportionalRateReduction.OnDelivery(SegmentBytes, 0, TargetBytes, SegmentBytes);
		CHECK(ProportionalRateReduction.GetSendAllowance() == 0);
	}

	SECTION("A period begins permitting nothing")
	{
		// RFC 9937 § 6.1 zeroes the counters and leaves the allowance to § 6.2.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);

		CHECK(ProportionalRateReduction.IsArmed());
		CHECK(ProportionalRateReduction.GetSendAllowance() == 0);
	}

	SECTION("A second period starts from nothing, whatever the first left behind")
	{
		// On a fresh object Begin() cannot be told from the member initializers; a stale total would deny the next period its forced retransmit.
		FProportionalRateReduction Reused;
		Reused.Begin(FlightBytes);
		Reused.OnDelivery(2 * SegmentBytes, FlightBytes, TargetBytes, SegmentBytes);
		Reused.OnSend(SegmentBytes);
		Reused.OnLoss();

		Reused.Begin(FlightBytes);
		CHECK(Reused.IsAwaitingFirstSend());
		CHECK(Reused.GetSendAllowance() == 0);

		FProportionalRateReduction Fresh;
		Fresh.Begin(FlightBytes);
		constexpr uint32 InFlight = TargetBytes - 4 * SegmentBytes;
		Reused.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);
		Fresh.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);
		CHECK(Reused.GetSendAllowance() == Fresh.GetSendAllowance());
	}

	SECTION("The first delivery permits a segment where nothing else would")
	{
		// RFC 9937 § 6.2's forced fast retransmit, reached through the Reduction Bound with no headroom; without it nothing is sent and no packet
		// ends the period.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnDelivery(SegmentBytes, TargetBytes, TargetBytes, SegmentBytes);

		CHECK(ProportionalRateReduction.GetSendAllowance() == SegmentBytes);
	}

	SECTION("Sending in proportion to delivery converges on the target")
	{
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);

		uint32 InFlight = FlightBytes;
		uint32 TotalSent = 0;
		for (uint32 Delivered = 0; Delivered < FlightBytes; Delivered += SegmentBytes)
		{
			InFlight -= SegmentBytes;
			ProportionalRateReduction.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);

			const uint32 Allowance = ProportionalRateReduction.GetSendAllowance();
			ProportionalRateReduction.OnSend(Allowance);
			InFlight += Allowance;
			TotalSent += Allowance;
		}

		// Two thirds of what was delivered: RFC 9937 § 6.2's target over RecoverFS.
		CHECK(TotalSent >= (2 * FlightBytes) / 3);
		CHECK(TotalSent <= (2 * FlightBytes) / 3 + SegmentBytes);
		CHECK(InFlight + SegmentBytes >= TargetBytes);
		CHECK(InFlight <= TargetBytes + SegmentBytes);
	}

	SECTION("A send spends the allowance")
	{
		// RFC 9937 § 6.3.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnDelivery(3 * SegmentBytes, FlightBytes - 3 * SegmentBytes, TargetBytes, SegmentBytes);

		const uint32 Allowance = ProportionalRateReduction.GetSendAllowance();
		REQUIRE(Allowance > SegmentBytes);

		ProportionalRateReduction.OnSend(SegmentBytes);
		CHECK(ProportionalRateReduction.GetSendAllowance() == Allowance - SegmentBytes);
	}

	SECTION("A send larger than the allowance spends it rather than wrapping")
	{
		// Reliable bunches and oversized payloads flush whatever the allowance said. Saturating shrinks the allowances that follow.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnDelivery(SegmentBytes, FlightBytes - SegmentBytes, TargetBytes, SegmentBytes);
		REQUIRE(ProportionalRateReduction.GetSendAllowance() > 0);

		ProportionalRateReduction.OnSend(100 * SegmentBytes);
		CHECK(ProportionalRateReduction.GetSendAllowance() == 0);
	}

	SECTION("Below the target the allowance is bounded by the headroom")
	{
		// RFC 9937 § 6.2's Reduction Bound.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);

		constexpr uint32 InFlight = TargetBytes - SegmentBytes;
		ProportionalRateReduction.OnDelivery(10 * SegmentBytes, InFlight, TargetBytes, SegmentBytes);

		CHECK(ProportionalRateReduction.GetSendAllowance() <= TargetBytes - InFlight);
	}

	SECTION("A peer acking more than it was sent cannot inflate the allowance")
	{
		// RFC 9937 § 6.2 caps the running total at RecoverFS; with no scoreboard that is the defense. Above target, so the proportional step runs.
		FProportionalRateReduction Honest;
		Honest.Begin(FlightBytes);
		Honest.OnDelivery(FlightBytes, FlightBytes, TargetBytes, SegmentBytes);
		REQUIRE(Honest.GetSendAllowance() == TargetBytes);

		FProportionalRateReduction Liar;
		Liar.Begin(FlightBytes);
		Liar.OnDelivery(100 * FlightBytes, FlightBytes, TargetBytes, SegmentBytes);

		CHECK(Liar.GetSendAllowance() == Honest.GetSendAllowance());
	}

	SECTION("A delivery of nothing apportions nothing, but still releases the forced fast retransmit")
	{
		// A period whose whole flight was lost may be acknowledged nothing but ACK-only packets; without this it waits for the probe timeout.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnDelivery(0, FlightBytes, TargetBytes, SegmentBytes);
		CHECK(ProportionalRateReduction.GetSendAllowance() == SegmentBytes);

		ProportionalRateReduction.OnSend(SegmentBytes);
		ProportionalRateReduction.OnDelivery(0, FlightBytes, TargetBytes, SegmentBytes);
		CHECK(ProportionalRateReduction.GetSendAllowance() == 0);
	}

	SECTION("A loss during the period holds the refill to the conservative bound")
	{
		// RFC 9937 § 6.2's SafeACK; § 4 has PRR-SSRB losing retransmissions under heavy loss.
		constexpr uint32 InFlight = TargetBytes - 4 * SegmentBytes; // under target, so the bound applies

		FProportionalRateReduction Progressing;
		Progressing.Begin(FlightBytes);
		Progressing.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);

		FProportionalRateReduction StillLosing;
		StillLosing.Begin(FlightBytes);
		StillLosing.OnLoss();
		StillLosing.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);

		CHECK(StillLosing.GetSendAllowance() + SegmentBytes == Progressing.GetSendAllowance());
	}

	SECTION("The conservative bound applies to the delivery after the loss, not the rest of the period")
	{
		// RFC 9937 § 9: SafeACK is a property of the ack, not of the period.
		constexpr uint32 InFlight = TargetBytes - 4 * SegmentBytes;

		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnLoss();
		ProportionalRateReduction.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);
		const uint32 Conservative = ProportionalRateReduction.GetSendAllowance();
		ProportionalRateReduction.OnSend(Conservative);

		ProportionalRateReduction.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);

		CHECK(ProportionalRateReduction.GetSendAllowance() == Conservative + SegmentBytes); // exactly the segment withheld; a bound that never lifts would pass >=
	}

	SECTION("Having sent more than was delivered does not wrap the allowance")
	{
		// The forced retransmit puts prr_out ahead of prr_delivered, so RFC 9937 § 6.2's subtraction would underflow unsigned. Visible only with the
		// headroom as the larger term.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnDelivery(SegmentBytes, FlightBytes - SegmentBytes, TargetBytes, SegmentBytes);
		ProportionalRateReduction.OnSend(10 * SegmentBytes);

		ProportionalRateReduction.OnDelivery(SegmentBytes, 0, TargetBytes, SegmentBytes); // the whole target as headroom

		CHECK(ProportionalRateReduction.GetSendAllowance() <= 2 * SegmentBytes); // an underflow would offer the entire headroom
	}

	SECTION("A NAK that opens the period still reports its loss")
	{
		// Begin() clears the flag, so reporting only inside a period would lose the first loss of every period. RFC 9937 § 6.2.
		FCongestionController Controller = Util::Make();
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 30 * SegmentBytes;
		Util::BytesInFlight(Controller) = 30 * SegmentBytes;

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.001);
		REQUIRE(Util::State(Controller) == Util::EState::RecoveryPeriod);

		// Headroom to spare, so the forced fast retransmit does not floor both outcomes at a segment.
		FProportionalRateReduction& Reduction = Util::ProportionalRateReduction(Controller);
		const uint32 Target = Util::SlowStartThreshold(Controller);
		Reduction.OnDelivery(SegmentBytes, Target - 4 * SegmentBytes, Target, SegmentBytes);

		CHECK(Reduction.GetSendAllowance() == SegmentBytes); // what was delivered, without the SSRB segment the loss denies
	}

	SECTION("Several acks in one tick share the strictest verdict")
	{
		// The send clears the flag, not the delivery that reads it, since a tick processes a packet's several acks before it sends. RFC 9937 § 6.2, § 9.
		FProportionalRateReduction ProportionalRateReduction;
		ProportionalRateReduction.Begin(FlightBytes);
		ProportionalRateReduction.OnLoss();

		constexpr uint32 InFlight = TargetBytes - 4 * SegmentBytes; // headroom, or every outcome clamps to the same number

		// Two deliveries with no send between: the second is owed its own segment and still not the one the first was denied.
		ProportionalRateReduction.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);
		const uint32 AfterFirst = ProportionalRateReduction.GetSendAllowance();
		ProportionalRateReduction.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);

		CHECK(ProportionalRateReduction.GetSendAllowance() == AfterFirst + SegmentBytes);

		ProportionalRateReduction.OnSend(ProportionalRateReduction.GetSendAllowance());
		ProportionalRateReduction.OnDelivery(SegmentBytes, InFlight, TargetBytes, SegmentBytes);

		CHECK(ProportionalRateReduction.GetSendAllowance() == 2 * SegmentBytes);
	}
}

TEST_CASE("Net::TrafficControl::RateLimitedIncrease", "[Net][TrafficControl]")
{
	// draft-ietf-ccwg-ratelimited-increase § 3: limit(maxFS) stands in for the boundedness gate while the sender is rate limited.

	using UE::Net::FRateLimitedIncrease;

	SECTION("maxFS starts at the initial window and rises with the flight size")
	{
		FRateLimitedIncrease Increase(Util::InitialWindow); // seeded with initcwnd, RFC 6928 § 2
		CHECK(Increase.GetMaxFlightSizeBytes() == Util::InitialWindow);

		Increase.OnFlightSizeUpdated(20 * SegmentBytes);
		Increase.OnFlightSizeUpdated(SegmentBytes);

		CHECK(Increase.GetMaxFlightSizeBytes() == 20 * SegmentBytes);
	}

	SECTION("maxFS follows the flight size the controller itself reaches")
	{
		// Covers the argument OnSend passes.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 40 * SegmentBytes;

		for (uint64 Id = 1; Id <= 20; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}

		CHECK(Util::RateLimitedIncrease(Controller).GetMaxFlightSizeBytes() == 20 * SegmentBytes);
	}

	SECTION("A reduction discards maxFS, and the first flight-size update afterwards reseeds it")
	{
		FRateLimitedIncrease Increase(Util::InitialWindow);
		Increase.OnFlightSizeUpdated(20 * SegmentBytes);
		Increase.OnWindowReduction();

		CHECK(Increase.GetMaxFlightSizeBytes() == 0);

		Increase.OnFlightSizeUpdated(4 * SegmentBytes);
		CHECK(Increase.GetMaxFlightSizeBytes() == 4 * SegmentBytes);
	}

	SECTION("Acknowledgements draining the old flight reseed maxFS after a collapse")
	{
		// Otherwise limit(maxFS) is zero until a send the collapsed window cannot make, and slow start waits on the drain.
		FCongestionController Controller = Util::Make();
		for (uint64 PacketId = 1; PacketId <= 10; ++PacketId)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Util::StartSlowStart(Controller, StartSeconds + 0.1);
		REQUIRE(Util::RateLimitedIncrease(Controller).GetMaxFlightSizeBytes() == 0);

		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);

		CHECK(Util::RateLimitedIncrease(Controller).GetMaxFlightSizeBytes() == 9 * SegmentBytes);
		CHECK(Util::Window(Controller) == 3 * SegmentBytes);
	}

	SECTION("Congestion avoidance growth is limited at the call site, not only in the limit function")
	{
		// UpdateWindow's call site for CUBIC's two regions is derived from the draft with no worked example to follow.
		auto MakeCurveWantingGrowth = [](FCongestionController& Controller, const uint32 FlightSizeBytes)
		{
			Util::State(Controller) = Util::EState::CongestionAvoidance;
			Util::Window(Controller) = 30 * SegmentBytes;
			Util::WindowMax(Controller) = 30 * SegmentBytes;
			Util::WindowAtEpoch(Controller) = 30 * SegmentBytes;
			Util::RenoWindowEstimate(Controller) = 30 * SegmentBytes;
			Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(200), /*bIsCleanSample*/ true, StartSeconds);
			Util::TimeEpoch(Controller) = StartSeconds - 30.0; // well into the convex region
			Util::RateLimitedIncrease(Controller).OnFlightSizeUpdated(FlightSizeBytes);
		};

		// maxFS well below the window, so growth is refused outright.
		FCongestionController Limited = Util::Make();
		MakeCurveWantingGrowth(Limited, 10 * SegmentBytes);
		REQUIRE(Util::RateLimitedIncrease(Limited).GetCongestionAvoidanceLimitBytes(Util::SegmentSize)
			< Util::Window(Limited));
		Util::UpdateWindow(Limited, SegmentBytes, StartSeconds);
		CHECK(Util::Window(Limited) == 30 * SegmentBytes);

		// The same curve, with a flight size that justifies growing.
		FCongestionController Unlimited = Util::Make();
		MakeCurveWantingGrowth(Unlimited, 40 * SegmentBytes);
		REQUIRE(Util::RateLimitedIncrease(Unlimited).GetCongestionAvoidanceLimitBytes(Util::SegmentSize)
			> Util::Window(Unlimited));
		Util::UpdateWindow(Unlimited, SegmentBytes, StartSeconds);
		CHECK(Util::Window(Unlimited) > 30 * SegmentBytes);
	}

	SECTION("Every path that lowers the window discards maxFS")
	{
		// A missed call leaves the next increase working from a maxFS measured against the larger window.
		auto MakeFlowWithHistory = [](FCongestionController& Controller)
		{
			Util::State(Controller) = Util::EState::CongestionAvoidance;
			Util::Window(Controller) = 40 * SegmentBytes;
			Util::WindowMax(Controller) = 40 * SegmentBytes;
			Util::BytesInFlight(Controller) = 40 * SegmentBytes;
			Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
			REQUIRE(Util::RateLimitedIncrease(Controller).GetMaxFlightSizeBytes() > 0);
		};

		// RFC 9438 § 4.6's loss-driven reduction.
		FCongestionController Recovery = Util::Make();
		MakeFlowWithHistory(Recovery);
		Util::StartRecovery(Recovery, StartSeconds + 0.001);
		CHECK(Util::RateLimitedIncrease(Recovery).GetMaxFlightSizeBytes() == 0);

		// RFC 9002 § 7.6's collapse to the minimum window.
		FCongestionController Collapse = Util::Make();
		MakeFlowWithHistory(Collapse);
		Util::StartSlowStart(Collapse, StartSeconds + 0.001);
		CHECK(Util::RateLimitedIncrease(Collapse).GetMaxFlightSizeBytes() == 0);

		// RFC 7661 § 4.4.3's reduction at the end of the non-validated period.
		FCongestionController NonValidated = Util::Make();
		MakeFlowWithHistory(NonValidated);
		Util::DeliveryRate(NonValidated).AddBytes(4 * SegmentBytes);
		Util::DeliveryRate(NonValidated).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		Util::UpdateWindowValidation(NonValidated, StartSeconds);
		REQUIRE_FALSE(Util::IsWindowValidated(NonValidated));
		Util::UpdateWindowValidation(NonValidated, StartSeconds + Util::NonValidatedLimitSeconds() + 1.0);
		CHECK(Util::RateLimitedIncrease(NonValidated).GetMaxFlightSizeBytes() == 0);
	}

	SECTION("The slow-start limit is twice maxFS")
	{
		FRateLimitedIncrease Increase(Util::InitialWindow);
		CHECK(Increase.GetSlowStartLimitBytes() == 2 * Util::InitialWindow);

		// Saturating, or doubling near the top of the range wraps to a limit below the window.
		Increase.OnFlightSizeUpdated(std::numeric_limits<uint32>::max());
		CHECK(Increase.GetSlowStartLimitBytes() == std::numeric_limits<uint32>::max());
	}

	SECTION("The congestion-avoidance limit is the larger of what either region reaches")
	{
		FRateLimitedIncrease Increase(Util::InitialWindow);

		// RFC 9438 § 4.2's ceiling on a round trip dominates at any useful maxFS.
		CHECK(Increase.GetCongestionAvoidanceLimitBytes(SegmentBytes)
			== UE::Net::MaxWindowAfterRoundTripBytes(Util::InitialWindow));

		// Below three segments the Reno-friendly term is the larger, the form the draft states for Reno. RFC 9438 § 4.3.
		Increase.OnWindowReduction();
		Increase.OnFlightSizeUpdated(SegmentBytes);
		CHECK(Increase.GetCongestionAvoidanceLimitBytes(SegmentBytes) == 2 * SegmentBytes);
	}

	SECTION("The cap bounds an increase without ever lowering the window")
	{
		// maxFS reads zero between a reduction and the next send, so the limit is briefly far below cwnd.
		CHECK(FRateLimitedIncrease::ApplyLimit(20 * SegmentBytes, 30 * SegmentBytes, 25 * SegmentBytes)
			== 25 * SegmentBytes);
		CHECK(FRateLimitedIncrease::ApplyLimit(20 * SegmentBytes, 30 * SegmentBytes, 40 * SegmentBytes)
			== 30 * SegmentBytes);
		CHECK(FRateLimitedIncrease::ApplyLimit(20 * SegmentBytes, 30 * SegmentBytes, SegmentBytes)
			== 20 * SegmentBytes);
	}

	SECTION("Slow start grows while rate limited, up to twice maxFS")
	{
		// draft-ietf-ccwg-ratelimited-increase § 3.1.2's worked example.
		FCongestionController Controller = Util::Make();
		REQUIRE(Util::State(Controller) == Util::EState::SlowStart);

		double Now = StartSeconds;
		uint64 PacketId = 1;
		for (int32 Round = 0; Round < 40; ++Round)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, Now);
			Controller.OnAck(FPacketId(PacketId), Now + 0.001);
			++PacketId;
			Now += 0.01;
		}

		CHECK(Util::RateLimitedIncrease(Controller).GetMaxFlightSizeBytes() == Util::InitialWindow);
		CHECK(Util::Window(Controller) == 2 * Util::InitialWindow);
	}

	SECTION("A window bound flow is not held back by the cap")
	{
		FCongestionController Controller = Util::Make();

		double Now = StartSeconds;
		for (uint64 PacketId = 1; PacketId <= 11; ++PacketId)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, Now);
		}
		REQUIRE(Util::RateLimitedIncrease(Controller).GetMaxFlightSizeBytes() == 11 * SegmentBytes);

		const uint32 WindowBefore = Util::Window(Controller);
		for (uint64 PacketId = 1; PacketId <= 11; ++PacketId)
		{
			Now += 0.001;
			Controller.OnAck(FPacketId(PacketId), Now);
		}

		CHECK(Util::Window(Controller) == WindowBefore + 11 * SegmentBytes); // eleven: with ten the answer equals twice maxFS either way
	}
}

TEST_CASE("Net::TrafficControl::LossTolerance", "[Net][TrafficControl]")
{
	// draft-ietf-ccwg-bbr § 5.5.10.2: the loss round's rate against the threshold decides whether loss is congestion, and § 3.2's queue pressure,
	// read here as delay, decides it too. Below both, the window stands and the loss is left to retransmission.

	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);

	// A validated flow whose flight is real packets, so the round counts them.
	auto MakeFlow = [&](const uint32 WindowSegments, const uint32 FlightPackets) -> FCongestionController
	{
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(WindowSegments, 0u, MinRTT);
		Util::DeliveryRate(Controller).AddBytes(WindowSegments * SegmentBytes);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds);
		for (uint64 Id = 1; Id <= FlightPackets; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		REQUIRE(Util::IsPathQueueingLow(Controller));
		return Controller;
	};

	auto Reduced = [](const uint32 FromBytes, const float Beta)
	{
		return static_cast<uint32>(static_cast<double>(FromBytes) * Beta);
	};

	SECTION("A lone loss on a quiet path leaves the window and the state alone")
	{
		FCongestionController Controller = MakeFlow(20, 10);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);

		CHECK(Util::State(Controller) == Util::EState::CongestionAvoidance);
		CHECK(Util::Window(Controller) == 20 * SegmentBytes);
		CHECK(Util::ToleratedLosses(Controller) == 1);
		CHECK(Util::LossRoundLost(Controller) == 1);
		CHECK(Util::LossRoundFlight(Controller) == 10);
		CHECK(Util::DataPacketsInFlight(Controller) == 9);
	}

	SECTION("A second loss in the round is congestion and reduces from the flight")
	{
		FCongestionController Controller = MakeFlow(20, 10);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2); // 2 of 10

		CHECK(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == Reduced(8 * SegmentBytes, Util::Beta)); // RFC 9438 § 4.6, from the eight still in flight
		CHECK(Util::ToleratedLosses(Controller) == 1);
	}

	SECTION("Below the threshold a second loss is tolerated too")
	{
		// 2 of 101 is 1.98%; 3 is 2.97%.
		FCongestionController Controller = MakeFlow(120, 101);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::ToleratedLosses(Controller) == 2);
		Controller.OnNak(FPacketId(3), StartSeconds + 0.2);
		CHECK(Util::IsInRecovery(Controller));
	}

	SECTION("Packets acknowledged before the loss was reported still count in the flight")
	{
		// A flight of 101 with 99 acknowledged first: the two losses are 1.98% of it, not 2 of the 2 still outstanding.
		FCongestionController Controller = MakeFlow(120, 101);
		for (uint64 Id = 1; Id <= 99; ++Id)
		{
			Controller.OnAck(FPacketId(Id), StartSeconds + 0.2);
		}
		Controller.OnNak(FPacketId(100), StartSeconds + 0.2);
		Controller.OnNak(FPacketId(101), StartSeconds + 0.2);
		CHECK(Util::LossRoundFlight(Controller) == 101);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::ToleratedLosses(Controller) == 2);
	}

	SECTION("A standing queue makes a lone loss congestion")
	{
		FCongestionController Controller = MakeFlow(20, 10);
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Util::RTT(Controller).AddSample(MinRTT * 6, /*bIsCleanSample*/ false, StartSeconds);
		}
		REQUIRE_FALSE(Util::IsPathQueueingLow(Controller));

		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		CHECK(Util::IsInRecovery(Controller));
		CHECK(Util::ToleratedLosses(Controller) == 0);
	}

	SECTION("The round closes when a packet sent after it is acknowledged")
	{
		FCongestionController Controller = MakeFlow(20, 10);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		Controller.OnSend(FPacketId(11), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Controller.OnAck(FPacketId(11), StartSeconds + 0.4);
		REQUIRE(Util::LossRoundLost(Controller) == 0);

		Controller.OnNak(FPacketId(2), StartSeconds + 0.4); // a first loss again
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::ToleratedLosses(Controller) == 2);
	}

	SECTION("A lone loss of a packet sent during recovery does not reduce again")
	{
		// RFC 9002 § B.6 makes it a new congestion event; here it is a new round, judged like any other.
		FCongestionController Controller = MakeFlow(20, 10);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2);
		REQUIRE(Util::IsInRecovery(Controller));
		const uint32 Reduced1 = Util::Window(Controller);

		Controller.OnSend(FPacketId(11), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Controller.OnSend(FPacketId(12), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Controller.OnNak(FPacketId(11), StartSeconds + 0.4);
		CHECK(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == Reduced1);
		CHECK(Util::ToleratedLosses(Controller) == 2);
	}

	SECTION("With the threshold at zero every loss is congestion")
	{
		IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("net.CongestionControl.LossThresholdPercent"));
		REQUIRE(Var != nullptr);
		const float Previous = Var->GetFloat();
		Var->Set(0.0f, ECVF_SetByCode);
		ON_SCOPE_EXIT { Var->Set(Previous, ECVF_SetByCode); };

		FCongestionController Controller = MakeFlow(20, 10);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		CHECK(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == Reduced(9 * SegmentBytes, Util::Beta));
	}

	SECTION("A lost keep-alive opens no round")
	{
		FCongestionController Controller = MakeFlow(20, 10);
		Controller.OnSend(FPacketId(11), 41, /*bContainsData*/ false, StartSeconds);
		Controller.OnNak(FPacketId(11), StartSeconds + 0.2);
		CHECK(Util::LossRoundLost(Controller) == 0);
		CHECK(Util::ToleratedLosses(Controller) == 0);
		CHECK(Util::DataPacketsInFlight(Controller) == 10);
	}

	SECTION("Before the first round-trip sample the rate alone decides")
	{
		// No queue to read yet; a connection's first loss, reported before its first acknowledgement, keeps the window and startup.
		FCongestionController Controller = Util::Make();
		for (uint64 Id = 1; Id <= 3; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::InStartup(Controller));
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2); // 2 of 3
		CHECK(Util::IsInRecovery(Controller));
	}
}

TEST_CASE("Net::TrafficControl::RecoveryOutput", "[Net][TrafficControl]")
{
	// What the controller lets out during a recovery period: RFC 9937's allowance over RFC 9002 § 7.3.2's period.

	constexpr uint32 WindowBytes = 30 * SegmentBytes;
	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);

	// Window bound, so the reduction leaves an overshoot to drain.
	auto MakeSaturatedFlow = [&]() -> FCongestionController
	{
		return Util::MakeFlowInCongestionAvoidance(WindowBytes / SegmentBytes, {}, MinRTT);
	};

	SECTION("An ACK-only send during recovery keeps the SafeACK bound")
	{
		// RFC 9937 § 6.2 withholds the extra segment after a loss until the next transmission; a keep-alive is not one.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 40 * SegmentBytes;
		for (uint64 Id = 1; Id <= 10; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		for (uint64 Id = 1; Id <= 4; ++Id)
		{
			Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
			Controller.OnNak(FPacketId(Id), StartSeconds + 0.2); // flight 6S, under the 0.7 x 9S target
		}
		REQUIRE(Util::IsInRecovery(Controller));
		REQUIRE(Util::BytesInFlight(Controller) < Util::SlowStartThreshold(Controller));

		Controller.OnSend(FPacketId(11), 41, /*bContainsData*/ false, StartSeconds + 0.21);
		Controller.OnAck(FPacketId(5), StartSeconds + 0.22);
		CHECK(Util::ProportionalRateReduction(Controller).GetSendAllowance() == SegmentBytes); // what was delivered, without PRR-SSRB's segment
	}

	SECTION("A reduction leaves the flight size above the window")
	{
		// The overshoot PRR exists for; RFC 9937 § 1 puts the drain at about 30% of a round trip for CUBIC.
		FCongestionController Controller = MakeSaturatedFlow();
		Util::StartRecovery(Controller, StartSeconds);

		CHECK(Util::BytesInFlight(Controller) > Util::Window(Controller));
	}

	SECTION("ProportionalRateReduction is armed by entering recovery and disarmed by leaving it")
	{
		// RFC 9937 § 6.1 and § 6.4.
		FCongestionController Controller = MakeSaturatedFlow();
		CHECK_FALSE(Util::IsProportionalRateReductionActive(Controller));

		Util::StartRecovery(Controller, StartSeconds);
		CHECK(Util::IsProportionalRateReductionActive(Controller));

		Util::StartCongestionAvoidance(Controller, StartSeconds + 0.1);
		CHECK_FALSE(Util::IsProportionalRateReductionActive(Controller));
	}

	SECTION("An acknowledgement during recovery permits sending before the pipe has drained")
	{
		// RFC 9937 § 6.2's proportional branch keeps the ACK clock running while the flight size is above the target.
		FCongestionController Controller = MakeSaturatedFlow();
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds); // one packet to acknowledge, on top of the saturating flight
		Util::StartRecovery(Controller, StartSeconds + 0.001);

		REQUIRE(Controller.BytesAvailable(StartSeconds + 0.002) == 0);

		Controller.OnAck(FPacketId(1), StartSeconds + 0.003);

		CHECK(Util::BytesInFlight(Controller) > Util::Window(Controller)); // still above the window, where the window alone would permit nothing
		CHECK(Controller.BytesAvailable(StartSeconds + 0.004) > 0);
	}

	SECTION("Leaving recovery does not leave the window below the target")
	{
		// RFC 9937 § 6.4; an application-limited sender can otherwise exit recovery wherever the drain left it.
		FCongestionController Controller = MakeSaturatedFlow();
		Util::StartRecovery(Controller, StartSeconds);

		const uint32 Target = Util::SlowStartThreshold(Controller);
		Util::Window(Controller) = SegmentBytes; // as if the drain had left it far below target

		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.002);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.2);

		REQUIRE(Util::State(Controller) == Util::EState::CongestionAvoidance);
		CHECK(Util::Window(Controller) == Target);
	}

	SECTION("One segment escapes a cap tighter than the flight size, until the period has sent something")
	{
		// A period that can send nothing has no packet to end itself on. RFC 9937 § 6.2.
		FCongestionController Controller = MakeSaturatedFlow();
		Util::InStartup(Controller) = false;
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);

		Util::SeedDelivery(Controller, 10 * SegmentBytes); // a cap above the initial-window floor, yet tighter than the window and the flight size
		Util::StartRecovery(Controller, StartSeconds + 0.001);

		const TOptional<uint32> Cap = Util::BDPCap(Controller);
		REQUIRE(Cap.IsSet());
		REQUIRE(Cap.GetValue() < Util::BytesInFlight(Controller));

		Controller.OnAck(FPacketId(1), StartSeconds + 0.003);

		const uint32 ForcedBytes = Controller.BytesAvailable(StartSeconds + 0.004);
		CHECK(ForcedBytes > 0);
		CHECK(ForcedBytes <= SegmentBytes);

		// Reported as the exemption rather than as the cap it overrode.
		CHECK(Controller.GetSendAllowance(StartSeconds + 0.004).Limiter
			== FCongestionController::ELimiter::ProportionalRateReduction);
	}

	SECTION("The BDP cap still bounds output during recovery")
	{
		// PRR replaces the window term, not the cap. Staged so the allowance exceeds the cap's headroom after the period has sent something, or the
		// exemption above returns the same number either way.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, /*FlightSegments*/ 20, MinRTT);
		Util::InStartup(Controller) = false; // the cap at its cruise gain, which the staging below assumes
		for (uint64 PacketId = 1; PacketId <= 12; ++PacketId)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}

		Util::SeedDelivery(Controller, 24 * SegmentBytes); // a cap above the flight size the acks below drain to
		Util::StartRecovery(Controller, StartSeconds + 0.001);

		const double Now = StartSeconds + MinRTT.GetTotalSeconds();
		for (uint64 PacketId = 1; PacketId <= 8; ++PacketId)
		{
			Controller.OnAck(FPacketId(PacketId), Now);
		}

		Controller.OnSend(FPacketId(13), SegmentBytes, /*bContainsData*/ true, Now); // takes the forced fast retransmit out of the comparison
		Util::ClearExtraAcked(Controller, Now);                                           // the acks above arrived as one batch; the cap alone is under test

		const TOptional<uint32> Cap = Util::BDPCap(Controller);
		REQUIRE(Cap.IsSet());
		REQUIRE(Cap.GetValue() > Util::BytesInFlight(Controller));

		const uint32 Headroom = Cap.GetValue() - Util::BytesInFlight(Controller);
		REQUIRE(Headroom > SegmentBytes);
		REQUIRE(Util::ProportionalRateReduction(Controller).GetSendAllowance() > Headroom);

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(Now + 0.001);
		CHECK(Allowance.Bytes == Headroom);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::BDPCap);
	}

	SECTION("The limiter names the allowance when it is tighter than the cap's headroom")
	{
		// The flow above with the cap loosened past the allowance.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, /*FlightSegments*/ 20, MinRTT);
		Util::InStartup(Controller) = false;
		for (uint64 PacketId = 1; PacketId <= 12; ++PacketId)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Util::SeedDelivery(Controller, 30 * SegmentBytes);
		Util::StartRecovery(Controller, StartSeconds + 0.001);

		const double Now = StartSeconds + MinRTT.GetTotalSeconds();
		for (uint64 PacketId = 1; PacketId <= 8; ++PacketId)
		{
			Controller.OnAck(FPacketId(PacketId), Now);
		}
		Controller.OnSend(FPacketId(13), SegmentBytes, /*bContainsData*/ true, Now);

		const uint32 Permitted = Util::ProportionalRateReduction(Controller).GetSendAllowance();
		REQUIRE(Permitted > SegmentBytes);
		REQUIRE(Util::BDPCap(Controller).GetValue() > Util::BytesInFlight(Controller));
		REQUIRE(Util::BDPCap(Controller).GetValue() - Util::BytesInFlight(Controller) > Permitted);

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(Now + 0.001);
		CHECK(Allowance.Bytes == Permitted);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::ProportionalRateReduction);
	}

	SECTION("The limiter names the mechanism that bound the period")
	{
		// ELimiter exists to be logged, so a branch that cannot report itself is invisible rather than harmless.
		FCongestionController Controller = MakeSaturatedFlow();
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Util::StartRecovery(Controller, StartSeconds + 0.001);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.003);
		REQUIRE(Util::IsProportionalRateReductionActive(Controller));

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(StartSeconds + 0.004); // no cap measured yet

		CHECK(Allowance.Bytes > 0);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::ProportionalRateReduction);
	}

	SECTION("Outside a recovery period the limiter names whichever of the cap and the window is tighter")
	{
		FCongestionController Controller = MakeSaturatedFlow();
		Util::BytesInFlight(Controller) = 0;

		REQUIRE_FALSE(Util::BDPCap(Controller).IsSet());
		FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(StartSeconds);
		CHECK(Allowance.Bytes == WindowBytes);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::CUBICWindow);

		Util::SeedDelivery(Controller, 40 * SegmentBytes);
		REQUIRE(Util::BDPCap(Controller).IsSet());

		const uint32 CapBytes = Util::BDPCap(Controller).GetValue(); // derived rather than assumed, so the section does not depend on the gain
		Util::Window(Controller) = CapBytes + SegmentBytes;
		Allowance = Controller.GetSendAllowance(StartSeconds + 0.001);
		CHECK(Allowance.Bytes == CapBytes);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::BDPCap);

		Util::Window(Controller) = CapBytes - SegmentBytes;
		Allowance = Controller.GetSendAllowance(StartSeconds + 0.002);
		CHECK(Allowance.Bytes == CapBytes - SegmentBytes);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::CUBICWindow);
	}
}

TEST_CASE("Net::TrafficControl::ExtraAcked", "[Net][TrafficControl]")
{
	// draft-ietf-ccwg-bbr § 5.5.9: acknowledgements arriving in a batch after a silence, beyond what the rate predicts, widen the cap by the batch.
	// A sender at 4 packets a tick against a receiver that acknowledges a round trip later. Each tick runs as the connection does: the tick's
	// acknowledgements, the flush end, then the sends. A silence holds the acknowledgements and releases them together, as a receiver's long frame does.
	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);
	constexpr double Tick = 1.0 / 30.0;
	constexpr int32 PacketsPerTick = 4;
	struct FHarness
	{
		FCongestionController Controller;
		TArray<TPair<uint64, double>> Unacknowledged; // packet, send time
		uint64 NextId = 1;
		FHarness() : Controller(Util::Make()) {}
	};
	auto Make = [&]() -> TUniquePtr<FHarness>
	{
		TUniquePtr<FHarness> H = MakeUnique<FHarness>();
		Util::RTT(H->Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Util::InStartup(H->Controller) = false;
		Util::Window(H->Controller) = 400 * SegmentBytes;
		Util::SeedDelivery(H->Controller, 25000, StartSeconds); // 125 kB/s: a BDP of 25 kB, a cruise cap of 30 kB
		return H;
	};
	// Acknowledgements due this tick arrive in one inbound packet, or one per held tick when the silence was the sender's own frame.
	auto Step = [&](FHarness& H, const int32 TickIndex, const bool bReceiverSilent, const bool bOneInboundPacketPerHeldTick = false)
	{
		const double Now = StartSeconds + TickIndex * Tick;
		if (!bReceiverSilent)
		{
			int32 Index = 0;
			while (H.Unacknowledged.Num() > 0 && H.Unacknowledged[0].Value + MinRTT.GetTotalSeconds() <= Now + 1e-9)
			{
				const double ArrivedAt = bOneInboundPacketPerHeldTick ? Now + 1e-6 * (Index++ / PacketsPerTick) : Now;
				H.Controller.OnAck(FPacketId(H.Unacknowledged[0].Key), ArrivedAt);
				H.Unacknowledged.RemoveAt(0);
			}
		}
		H.Controller.OnFlushEnd(Now);
		for (int32 Index = 0; Index < PacketsPerTick; ++Index)
		{
			H.Controller.OnSend(FPacketId(H.NextId), SegmentBytes, /*bContainsData*/ true, Now);
			H.Unacknowledged.Emplace(H.NextId++, Now);
		}
	};
	auto Run = [&](FHarness& H, const int32 FromTick, const int32 ToTick, const int32 SilentFromTick = -1, const int32 SilentToTick = -1)
	{
		for (int32 TickIndex = FromTick; TickIndex < ToTick; ++TickIndex)
		{
			Step(H, TickIndex, TickIndex >= SilentFromTick && TickIndex < SilentToTick);
		}
	};

	SECTION("Acknowledgements keeping pace with the rate add about one tick's worth")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 60);
		CHECK(Util::ExtraAcked(H->Controller) <= PacketsPerTick * SegmentBytes);
	}

	SECTION("A batch after a silence widens the cap by the batch, and is gone within two windows")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		const uint32 CapBefore = Util::BDPCap(H->Controller).Get(0);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39); // a 300 ms frame: nine ticks of acknowledgements held back
		Run(*H, 39, 40);                                          // released together
		const uint32 Batch = Util::ExtraAcked(H->Controller);
		CHECK(Batch >= 9 * PacketsPerTick * SegmentBytes);
		// The rate term moves a little with the batch's own interval; the cap rose by the batch within that.
		CHECK(FMath::Abs(static_cast<double>(Util::BDPCap(H->Controller).Get(0)) - Batch - CapBefore) <= 0.1 * CapBefore);

		Run(*H, 40, 100); // two seconds on, inside the window of 3 s: still remembered, as acknowledgements keep pace
		CHECK(Util::ExtraAcked(H->Controller) == Batch);

		Run(*H, 100, 260); // the episode ends at the window's age and the sample ages out of the next window: gone within 6 s
		CHECK(Util::ExtraAcked(H->Controller) <= PacketsPerTick * SegmentBytes);
		CHECK(Util::BDPCap(H->Controller).Get(0) <= CapBefore + PacketsPerTick * SegmentBytes);
	}

	SECTION("Batches the sender's own frames keep making still age the allowance")
	{
		// A sender overrunning every tick records no batch, but the one it holds from before must still expire with the window.
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 40, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		REQUIRE(Util::ExtraAcked(H->Controller) >= 9 * PacketsPerTick * SegmentBytes);
		for (int32 TickIndex = 40; TickIndex < 260; ++TickIndex)
		{
			H->Controller.OnLocalFrameOverran(StartSeconds + TickIndex * Tick, /*ExcessSeconds*/ 0.05); // every tick's batch is the sender's own
			Step(*H, TickIndex, /*bReceiverSilent*/ false);
		}
		CHECK(Util::ExtraAcked(H->Controller) <= PacketsPerTick * SegmentBytes);
	}

	SECTION("An idle ages the allowance out, acknowledgements or not")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 40, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		REQUIRE(Util::ExtraAcked(H->Controller) >= 9 * PacketsPerTick * SegmentBytes);

		H->Controller.OnFlushEnd(StartSeconds + 250 * Tick); // a tick's flush end after eight seconds with nothing sent or acknowledged
		CHECK(Util::ExtraAcked(H->Controller) <= PacketsPerTick * SegmentBytes);
	}

	SECTION("On a short round trip the memory is still seconds long")
	{
		// Ten round trips of 30 ms would forget a batch in a third of a second, before the next hitch of a run; the sampling period's 3 s floors it.
		const FTimespan ShortRTT = FTimespan::FromMilliseconds(30);
		TUniquePtr<FHarness> H = Make();
		Util::RTT(H->Controller).AddSample(ShortRTT, /*bIsCleanSample*/ true, StartSeconds); // SRTT and MinRTT at 30 ms from here on
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Util::RTT(H->Controller).AddSample(ShortRTT, /*bIsCleanSample*/ true, StartSeconds + Index * Tick);
		}
		Run(*H, 10, 30);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		Run(*H, 39, 40);
		const uint32 Batch = Util::ExtraAcked(H->Controller);
		REQUIRE(Batch >= 9 * PacketsPerTick * SegmentBytes);

		Run(*H, 40, 100); // two seconds on: still remembered
		CHECK(Util::ExtraAcked(H->Controller) == Batch);
	}

	SECTION("In startup the memory is one round trip")
	{
		TUniquePtr<FHarness> H = Make();
		Util::InStartup(H->Controller) = true;
		Run(*H, 1, 30);
		Run(*H, 30, 40, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		REQUIRE(Util::ExtraAcked(H->Controller) >= 9 * PacketsPerTick * SegmentBytes);
		Run(*H, 40, 60); // two round trips later, gone
		CHECK(Util::ExtraAcked(H->Controller) <= PacketsPerTick * SegmentBytes);
	}

	SECTION("A batch the sender's own long frame piled up is not aggregation, however many inbound packets carry it")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39); // held unread for 300 ms, as the sender's long frame leaves them
		H->Controller.OnLocalFrameOverran(StartSeconds + 39 * Tick, /*ExcessSeconds*/ 0.27); // as UIpNetDriver::TickDispatch reports it, before the tick's packets
		Step(*H, 39, /*bReceiverSilent*/ false, /*bOneInboundPacketPerHeldTick*/ true); // nine inbound packets, each with its own receive time
		CHECK(Util::ExtraAcked(H->Controller) <= PacketsPerTick * SegmentBytes);

		// The skip ends with the tick: a receiver's silence afterwards is recorded as usual.
		Run(*H, 40, 70);
		Run(*H, 70, 79, /*SilentFromTick*/ 70, /*SilentToTick*/ 79);
		Run(*H, 79, 80);
		CHECK(Util::ExtraAcked(H->Controller) >= 9 * PacketsPerTick * SegmentBytes);
	}

	SECTION("The sample is bounded by the window")
	{
		TUniquePtr<FHarness> H = Make();
		Util::State(H->Controller) = Util::EState::CongestionAvoidance; // held near ten segments: CUBIC adds little in a second
		Util::Window(H->Controller) = 10 * SegmentBytes;
		Util::WindowMax(H->Controller) = 10 * SegmentBytes;
		Util::WindowPrior(H->Controller) = 10 * SegmentBytes;
		Util::RenoWindowEstimate(H->Controller) = 10 * SegmentBytes;
		Util::TimeEpoch(H->Controller) = StartSeconds;
		Run(*H, 1, 30);
		Run(*H, 30, 40, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		CHECK(Util::ExtraAcked(H->Controller) < 9 * PacketsPerTick * SegmentBytes);
		CHECK(Util::ExtraAcked(H->Controller) <= Util::Window(H->Controller)); // about twice the ten segments after a second of CUBIC growth
	}
}

TEST_CASE("Net::TrafficControl::ReceiverPause", "[Net][TrafficControl]")
{
	// A receiver's long frame silences the acknowledgements, and the one ending the silence is for a packet older than the probe timeout; a queue
	// this sender builds delays them smoothly. A sender at 10 packets a tick against a receiver that acknowledges a round trip later.
	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);
	constexpr double Tick = 1.0 / 30.0;
	constexpr int32 PacketsPerTick = 10;
	struct FHarness
	{
		FCongestionController Controller;
		TArray<TPair<uint64, double>> Unacknowledged; // packet, send time
		uint64 NextId = 1;
		FHarness() : Controller(Util::Make()) {}
	};
	auto Make = [&]() -> TUniquePtr<FHarness>
	{
		TUniquePtr<FHarness> H = MakeUnique<FHarness>();
		Util::RTT(H->Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Util::InStartup(H->Controller) = false;
		Util::Window(H->Controller) = 400 * SegmentBytes;
		Util::SeedDelivery(H->Controller, 25000, StartSeconds); // 125 kB/s
		return H;
	};
	// A tick: the acknowledgements due, delayed by ExtraDelay on the way back, then the flush end, then the sends. A silent receiver holds them.
	auto Step = [&](FHarness& H, const int32 TickIndex, const bool bReceiverSilent, const double ExtraDelay = 0.0)
	{
		const double Now = StartSeconds + TickIndex * Tick;
		if (!bReceiverSilent)
		{
			while (H.Unacknowledged.Num() > 0 && H.Unacknowledged[0].Value + MinRTT.GetTotalSeconds() + ExtraDelay <= Now + 1e-9)
			{
				H.Controller.OnAck(FPacketId(H.Unacknowledged[0].Key), Now);
				H.Unacknowledged.RemoveAt(0);
			}
		}
		H.Controller.OnFlushEnd(Now);
		for (int32 Index = 0; Index < PacketsPerTick; ++Index)
		{
			H.Controller.OnSend(FPacketId(H.NextId), SegmentBytes, /*bContainsData*/ true, Now);
			H.Unacknowledged.Emplace(H.NextId++, Now);
		}
	};
	auto Run = [&](FHarness& H, const int32 FromTick, const int32 ToTick, const int32 SilentFromTick = -1, const int32 SilentToTick = -1)
	{
		for (int32 TickIndex = FromTick; TickIndex < ToTick; ++TickIndex)
		{
			Step(H, TickIndex, TickIndex >= SilentFromTick && TickIndex < SilentToTick);
		}
	};
	// The batch's first acknowledgement, which is the one that sees the gap.
	auto FirstOfBatch = [&](FHarness& H, const int32 TickIndex)
	{
		H.Controller.OnAck(FPacketId(H.Unacknowledged[0].Key), StartSeconds + TickIndex * Tick);
		H.Unacknowledged.RemoveAt(0);
	};

	SECTION("A silence of three missing acknowledgements ended by a jump is the receiver's pause; one of two is not")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 32, /*SilentFromTick*/ 30, /*SilentToTick*/ 32); // two acknowledgements missing: 100 ms since the last
		FirstOfBatch(*H, 32);
		CHECK_FALSE(Util::ReceiverPaused(H->Controller));
		Run(*H, 32, 40);
		Run(*H, 40, 43, /*SilentFromTick*/ 40, /*SilentToTick*/ 43); // three: 133 ms
		FirstOfBatch(*H, 43);
		CHECK(Util::ReceiverPaused(H->Controller));
	}

	SECTION("Detection can be switched off")
	{
		IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("net.CongestionControl.ReceiverPauseDetection"));
		REQUIRE(Var != nullptr);
		const bool bPrevious = Var->GetBool();
		Var->Set(false, ECVF_SetByCode);
		ON_SCOPE_EXIT { Var->Set(bPrevious, ECVF_SetByCode); };
		REQUIRE_FALSE(Var->GetBool()); // set at a higher priority, it would not take
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		FirstOfBatch(*H, 39);
		CHECK_FALSE(Util::ReceiverPaused(H->Controller));
	}

	SECTION("A silence the sender's own long frame made is not the receiver's")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		H->Controller.OnLocalFrameOverran(StartSeconds + 39 * Tick, /*ExcessSeconds*/ 0.27);
		FirstOfBatch(*H, 39);
		CHECK_FALSE(Util::ReceiverPaused(H->Controller));
	}

	SECTION("A silence with loss across it is a loss episode, not a pause")
	{
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		Util::LossesSinceLastAck(H->Controller) = 2;
		FirstOfBatch(*H, 39);
		CHECK_FALSE(Util::ReceiverPaused(H->Controller));
	}

	SECTION("A queue growing under the sender delays acknowledgements smoothly: never a pause")
	{
		// Ten milliseconds more delay each tick, a queue fed about a third faster than it drains: every tick still brings acknowledgements.
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		const FTimespan Before = Util::RTT(H->Controller).GetSmoothedRoundTripTime();
		for (int32 TickIndex = 30; TickIndex < 90; ++TickIndex)
		{
			Step(*H, TickIndex, /*bReceiverSilent*/ false, /*ExtraDelay*/ 0.01 * (TickIndex - 30));
			CHECK_FALSE(Util::ReceiverPaused(H->Controller));
		}
		CHECK((Util::RTT(H->Controller).GetSmoothedRoundTripTime() - Before).GetTotalMilliseconds() > 100.0); // and the samples were admitted
	}

	SECTION("Jitter the path already shows is not a pause")
	{
		// The path's delay swings slowly between 0 and 150 ms over 20 ticks, so acknowledgements keep arriving every tick while the variance learns the
		// swing; a silence of three acknowledgements whose ending packet is 100 ms older than the propagation delay allows is then within the probe
		// timeout's four variances, where on a steady path it would be the receiver's pause.
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		for (int32 TickIndex = 30; TickIndex < 90; ++TickIndex)
		{
			const double Phase = ((TickIndex - 30) % 20) / 20.0;
			Step(*H, TickIndex, /*bReceiverSilent*/ false, /*ExtraDelay*/ 0.15 * (Phase < 0.5 ? 2.0 * Phase : 2.0 - 2.0 * Phase));
		}
		REQUIRE(Util::RTT(H->Controller).GetVariance().GetTotalMilliseconds() > 25.0);
		Run(*H, 90, 93, /*SilentFromTick*/ 90, /*SilentToTick*/ 93); // three ticks without acknowledgements, at the swing's bottom
		Util::ReceiverPaused(H->Controller) = false;
		FirstOfBatch(*H, 93);
		CHECK_FALSE(Util::ReceiverPaused(H->Controller));
	}

	SECTION("A step in delay with a silence across it reads as a pause, by design")
	{
		// A hold on the path releases everything together, as a receiver's long frame does; the sender cannot tell them apart and takes the receiver's
		// reading as the price of not learning from its hitches.
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		for (int32 TickIndex = 30; TickIndex < 33; ++TickIndex)
		{
			Step(*H, TickIndex, /*bReceiverSilent*/ false, /*ExtraDelay*/ 0.1); // nothing is due for three ticks
		}
		REQUIRE_FALSE(Util::ReceiverPaused(H->Controller));
		FirstOfBatch(*H, 33);
		CHECK(Util::ReceiverPaused(H->Controller)); // the first delayed batch reads as a pause
		Step(*H, 33, /*bReceiverSilent*/ false, /*ExtraDelay*/ 0.1); // its remainder; the interval may close in the same tick
		Util::ReceiverPaused(H->Controller) = false;
		FirstOfBatch(*H, 34);
		CHECK_FALSE(Util::ReceiverPaused(H->Controller)); // the step is over: acknowledgements every tick again
	}

	SECTION("A pause seen during recovery does not mark the first interval after it")
	{
		// Recovery takes no sample, so the mark describes nothing that will be judged; kept, it would read the next ordinary interval as paused.
		TUniquePtr<FHarness> H = Make();
		Run(*H, 1, 30);
		Util::StartRecovery(H->Controller, StartSeconds + 30 * Tick);
		Run(*H, 30, 39, /*SilentFromTick*/ 30, /*SilentToTick*/ 39);
		FirstOfBatch(*H, 39); // a packet from before the period
		REQUIRE(Util::IsInRecovery(H->Controller));
		REQUIRE(Util::ReceiverPaused(H->Controller));
		Step(*H, 39, /*bReceiverSilent*/ false); // the batch's remainder acknowledges sends from the period, ending it
		REQUIRE_FALSE(Util::IsInRecovery(H->Controller));
		CHECK_FALSE(Util::ReceiverPaused(H->Controller));
	}
}

TEST_CASE("Net::TrafficControl::SendSpan", "[Net][TrafficControl]")
{
	UE::Net::FSendSpan Span;
	CHECK(Span.GetSeconds() == 0.0);
	Span.Add(10.0);
	CHECK(Span.GetSeconds() == 0.0); // one send has no span
	Span.Add(9.5);
	Span.Add(10.2); // out of order, as acknowledgements can arrive
	CHECK(FMath::IsNearlyEqual(Span.GetSeconds(), 0.7, 1e-9));
	Span.Reset();
	CHECK(Span.GetSeconds() == 0.0);
}

TEST_CASE("Net::TrafficControl::RateCruise", "[Net][TrafficControl]")
{
	const FTimespan MinRTT = FTimespan::FromMilliseconds(200);

	// Bound and not application limited, with the clocks to match.
	auto MakeBound = [&]() -> FCongestionController
	{
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 10 * SegmentBytes;
		Util::BytesInFlight(Controller) = 10 * SegmentBytes;
		Util::UpdateBoundedness(Controller, StartSeconds);
		REQUIRE_FALSE(Util::IsAppLimited(Controller));
		Util::InStartup(Controller) = false;
		return Controller;
	};

	SECTION("A rate sample is bytes over the wall-clock interval, however the bound clock ran")
	{
		// Bytes delivered while the flow idled were still delivered over that time, so an idle interval reads low rather than high.
		UE::Net::FDeliveryRate Rate(StartSeconds);
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), /*bound*/ StartSeconds + 0.1, /*bMayRetire*/ true, /*wall*/ StartSeconds + 0.5);
		CHECK(Rate.GetBytesPerSecond().GetValue() == 50000.0);
		CHECK(Rate.GetBytesDeliveredPerRTT().GetValue() == 25000);

		// The next interval starts where this one ended, on the wall clock.
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.7);
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
	}

	SECTION("A backlog acknowledged in a short interval reads as the rate it was sent at")
	{
		// Ten packets sent 100 ms apart while the receiver paused, all acknowledged within the 200 ms interval after: 125 kB over the 0.9 s from first
		// send to last, not 625 kB/s over the interval's wall time. The byte count, RFC 7661's pipeACK, is what it was.
		UE::Net::FDeliveryRate Rate(StartSeconds);
		for (int32 Index = 0; Index < 10; ++Index)
		{
			Rate.AddBytes(12500, StartSeconds - 1.0 + 0.1 * Index);
		}
		Rate.AddBytes(0, StartSeconds + 0.2); // a keep-alive's acknowledgement extends nothing
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.2);
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0 / 0.9, 1.0));
		CHECK(Rate.GetBytesDeliveredPerRTT().GetValue() == 125000);

		// A steady interval is unchanged: its packets were sent over no more than its own length, so its wall time is the denominator.
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Rate.AddBytes(6250, StartSeconds + 0.25 + 0.05 * Index);
		}
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.4, /*bMayRetire*/ true, StartSeconds + 0.4);
		// 25 kB over 0.2 s is 125 kB/s; the max filter keeps the larger.
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0 / 0.9, 1.0));
	}

	SECTION("The cap is the cruise gain times rate times MinRTT; the probe gain multiplies it while probing, and startup runs at 2")
	{
		FCongestionController Controller = MakeBound();
		Util::DeliveryRate(Controller).AddBytes(25000);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, true, StartSeconds + 0.2); // 125 kB/s

		CHECK(FMath::Abs(static_cast<int64>(Util::BDPCap(Controller).GetValue()) - 30000) <= 1); // within a byte: 0.2 s is inexact and the cap truncates
		Util::ProbingBandwidth(Controller) = true;
		CHECK(FMath::Abs(static_cast<int64>(Util::BDPCap(Controller).GetValue()) - 37500) <= 1);

		Util::InStartup(Controller) = true; // startup wins whatever else is set
		CHECK(FMath::Abs(static_cast<int64>(Util::BDPCap(Controller).GetValue()) - 50000) <= 1);
	}

	SECTION("Below the initial window the cap sits on its floor, probing or not")
	{
		FCongestionController Controller = MakeBound();
		Util::DeliveryRate(Controller).AddBytes(6000);
		Util::DeliveryRate(Controller).OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, true, StartSeconds + 0.2); // 30 kB/s: 9000 B at the probe gain
		CHECK(Util::BDPCap(Controller).Get(0) == Util::InitialWindow);
		Util::ProbingBandwidth(Controller) = true;
		CHECK(Util::BDPCap(Controller).Get(0) == Util::InitialWindow);
	}

	SECTION("One interval per sampling period probes")
	{
		FCongestionController Controller = MakeBound();
		Util::SeedDelivery(Controller, 25000); // 125 kB/s: a real baseline, which the empty intervals fall short of
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds);
		CHECK(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));

		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.2);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK(Util::ProbeSentLastInterval(Controller));

		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.4);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));

		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 2.0); // inside the period that follows
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 3.6);
		CHECK(Util::ProbingBandwidth(Controller));
	}

	SECTION("A probe that found more is followed at once; one that found little waits a period")
	{
		// The probe's acknowledgements land in the interval after it.
		FCongestionController Controller = MakeBound();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.2); // 125 kB/s
		REQUIRE(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.2);
		REQUIRE(Util::ProbingBandwidth(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.4);
		REQUIRE(Util::ProbeSentLastInterval(Controller));

		Rate.AddBytes(25000); // 125 kB/s: nothing more than the estimate the probe set out from
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.6);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 3.7); // past the period: the next probe
		REQUIRE(Util::ProbingBandwidth(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 3.9);
		REQUIRE(Util::ProbeSentLastInterval(Controller));

		Rate.AddBytes(35000); // 175 kB/s: the probe found two fifths more
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 4.1);
		CHECK(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 4.3);
		REQUIRE(Util::ProbeSentLastInterval(Controller));

		Rate.AddBytes(36000); // 180 kB/s: little more
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 4.5);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 5.5);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 7.6);
		CHECK(Util::ProbingBandwidth(Controller));
	}

	SECTION("The NAK that opens recovery starts the interval the in-recovery sample measures")
	{
		// OnNak() discards the tracked interval, so the sample runs from the NAK to the first in-recovery ack: the pre-loss flight draining.
		FCongestionController Controller = MakeBound();
		Util::BytesInFlight(Controller) = 0;
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.01);
		REQUIRE(Util::IntervalEndPacket(Controller) == FPacketId(1));
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		REQUIRE(Util::IsInRecovery(Controller));
		REQUIRE_FALSE(Util::IntervalEndPacket(Controller).IsSet());
		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21);
		REQUIRE(Util::IntervalEndPacket(Controller) == FPacketId(3));
		Controller.OnAck(FPacketId(2), StartSeconds + 0.22);
		REQUIRE(Util::IsInRecovery(Controller));
		Controller.OnAck(FPacketId(3), StartSeconds + 0.4); // ends the recovery too, after the sample
		Controller.OnFlushEnd(StartSeconds + 0.4);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(FMath::IsNearlyEqual(Util::DeliveryRate(Controller).GetBytesPerSecond().GetValue(), 2.0 * SegmentBytes / 0.2, 1.0)); // packets 2 and 3 since the NAK
	}

	SECTION("The first interval to end in recovery samples the sends before the loss, to raise only")
	{
		// Without it a loss in slow start leaves the estimate two intervals behind, and the cap holds the flow there.
		FCongestionController Controller = MakeBound();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.2); // 125 kB/s
		REQUIRE(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		REQUIRE(Util::IntervalEndPacket(Controller) == FPacketId(1));
		Util::StartRecovery(Controller, StartSeconds + 3.6); // past the sampling period, so a sample that aged would retire the seed

		SECTION("More than the estimate raises it")
		{
			Rate.AddBytes(800000 - SegmentBytes);
			Controller.OnAck(FPacketId(1), StartSeconds + 4.2); // 200 kB/s over the 4 s interval
			Controller.OnFlushEnd(StartSeconds + 4.2);
			CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 200000.0, 1.0));
		}

		SECTION("Less does not retire it")
		{
			Rate.AddBytes(50000 - SegmentBytes);
			Controller.OnAck(FPacketId(1), StartSeconds + 4.2); // 12.5 kB/s
			Controller.OnFlushEnd(StartSeconds + 4.2);
			CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
		}
	}

	SECTION("A probe that found more is not followed while the flow is application limited")
	{
		FCongestionController Controller = MakeBound();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.2); // 125 kB/s
		REQUIRE(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.2);
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.4);
		REQUIRE(Util::ProbeSentLastInterval(Controller));

		Rate.AddBytes(35000);
		Util::SetAppLimited(Controller, true);
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.6);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
	}

	SECTION("No probe while a queue stands, since the cap is then at the path and there is nothing more to find")
	{
		FCongestionController Controller = MakeBound();
		Util::RTT(Controller).AddSample(MinRTT + FTimespan::FromMilliseconds(400), /*bIsCleanSample*/ false, StartSeconds); // SRTT 250 ms: 50 ms over, past the one-tick floor
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
	}

	SECTION("An application-limited interval does not probe")
	{
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Util::InStartup(Controller) = false; // past startup, so the launch gate is what decides
		REQUIRE(Util::IsAppLimited(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));

		// The same flow pushing on a limit probes at once.
		Util::SetAppLimited(Controller, false);
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.2);
		CHECK(Util::ProbingBandwidth(Controller));
	}

	// Intervals longer than the sampling period, so one retiring sample ages the retained maximum out.
	constexpr double Step = 3.5;
	auto Interval = [](FCongestionController& Controller, UE::Net::FDeliveryRate& Rate, double& Now, const uint32 Bytes)
	{
		Now += Step;
		Rate.AddBytes(Bytes);
		Util::EndPipeACKSamplePeriod(Controller, Now);
	};
	// Past startup, cap-limited at a 125 kB/s estimate, with a queue standing unless told otherwise, and two cruise intervals classified.
	auto MakeCruising = [&](FCongestionController& Controller, UE::Net::FDeliveryRate& Rate, double& Now, const bool bQueueStanding = true)
	{
		Util::Window(Controller) = 400 * SegmentBytes;
		if (bQueueStanding)
		{
			Util::RTT(Controller).AddSample(MinRTT + FTimespan::FromMilliseconds(400), /*bIsCleanSample*/ false, StartSeconds); // SRTT 250 ms: 50 ms over, past the one-tick floor
		}
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.2);
		REQUIRE(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
		Now = StartSeconds + 0.2;
		Util::NextBandwidthProbe(Controller) = StartSeconds + 1000.0; // or a probe would arm at every interval end
		Interval(Controller, Rate, Now, 437500); // ends the construction interval; the next is cruise
		Interval(Controller, Rate, Now, 437500); // judged by the construction interval: may not retire
		REQUIRE(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
	};

	SECTION("A cap-limited interval acknowledged with a queue standing retires the estimate, so a fall in the path's rate is followed")
	{
		FCongestionController Controller = MakeBound();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		double Now;
		MakeCruising(Controller, Rate, Now);

		Interval(Controller, Rate, Now, 218750); // the path has halved
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 62500.0, 1.0));
	}

	SECTION("A cap-limited interval acknowledged without a queue standing fell short of the path, and may not retire the estimate")
	{
		// An ack-clocked sender at tick granularity delivers less than the path carries; a sample then would set the estimate to the shortfall.
		FCongestionController Controller = MakeBound();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		double Now;
		MakeCruising(Controller, Rate, Now, /*bQueueStanding*/ false);

		Interval(Controller, Rate, Now, 17500);
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
	}

	SECTION("The sample at an interval's end is judged by the interval before it")
	{
		// After a loss the window binds below the cap and regrows past it; the first interval the cap limits again still acknowledges what the window
		// allowed.
		FCongestionController Controller = MakeBound();
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		double Now;
		MakeCruising(Controller, Rate, Now);

		Util::Window(Controller) = 5 * SegmentBytes;
		Interval(Controller, Rate, Now, 437500);       // the next interval is window-limited
		Util::Window(Controller) = 400 * SegmentBytes;
		Interval(Controller, Rate, Now, 437500);       // the window-limited one ends; the next is cap-limited
		Interval(Controller, Rate, Now, 17500);        // judged by the window-limited interval: may not retire
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
		Interval(Controller, Rate, Now, 17500);        // judged by a cap-limited cruise interval: retires
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 5000.0, 1.0));
	}

	// Intervals of 0.2 s, samples in bytes.
	auto StartupInterval = [&](FCongestionController& Controller, double& Now, const uint32 Bytes)
	{
		Now += 0.2;
		Util::DeliveryRate(Controller).AddBytes(Bytes);
		Util::EndPipeACKSamplePeriod(Controller, Now);
	};
	auto MakeStartup = [&](FCongestionController& Controller, double& Now)
	{
		Util::InStartup(Controller) = true;
		Now = StartSeconds;
		Util::EndPipeACKSamplePeriod(Controller, Now);
		// Cap-bound with the window well clear of the cap, so the samples measure the path and growth is judged.
		Util::Window(Controller) = 400 * SegmentBytes;
		Util::MeasuredPathLastInterval(Controller) = true;
		Util::MeasuredPathThisInterval(Controller) = true;
		Util::AtFloorLastInterval(Controller) = false;
		Util::AtFloorThisInterval(Controller) = false;
		REQUIRE(Util::InStartup(Controller));
		REQUIRE_FALSE(Util::ProbingBandwidth(Controller));
	};

	SECTION("Startup ends when three intervals in a row find less than a quarter more than the best")
	{
		// A flow the cap holds free of loss never leaves slow start, so growth must say when startup is over.
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);

		StartupInterval(Controller, Now, 25000); // 125 kB/s
		CHECK(Util::InStartup(Controller));
		StartupInterval(Controller, Now, 35000); // 175 kB/s: more than a quarter up
		CHECK(Util::InStartup(Controller));
		StartupInterval(Controller, Now, 36000); // 180 kB/s: not; one
		CHECK(Util::InStartup(Controller));
		StartupInterval(Controller, Now, 36000); // two
		CHECK(Util::InStartup(Controller));
		StartupInterval(Controller, Now, 36000); // three
		CHECK_FALSE(Util::InStartup(Controller));
		CHECK(Util::ProbeSentLastInterval(Controller));

		// Judged against the estimate startup closed with, so no probe follows at once.
		StartupInterval(Controller, Now, 36000);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));
	}

	SECTION("Growth starts startup's count again")
	{
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);

		StartupInterval(Controller, Now, 25000); // 125 kB/s
		StartupInterval(Controller, Now, 25000); // one
		StartupInterval(Controller, Now, 25000); // two
		StartupInterval(Controller, Now, 50000); // 250 kB/s: growth
		StartupInterval(Controller, Now, 50000); // one
		StartupInterval(Controller, Now, 50000); // two
		CHECK(Util::InStartup(Controller));
		StartupInterval(Controller, Now, 50000); // three
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("Startup ends on its own test, whether or not a queue stands")
	{
		// Run only inside a probe, which needs no queue standing, the exit test kept startup's gain until a loss on any path with round-trip spread.
		FCongestionController Controller = MakeBound();
		Util::RTT(Controller).AddSample(MinRTT + FTimespan::FromMilliseconds(100), /*bIsCleanSample*/ false, StartSeconds); // SRTT 212.5 ms
		double Now;
		MakeStartup(Controller, Now);

		for (int32 Index = 0; Index < 4; ++Index)
		{
			StartupInterval(Controller, Now, 25000); // 125 kB/s every time: no growth from the second interval on
		}
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("Application-limited intervals do not count toward startup's three")
	{
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);
		StartupInterval(Controller, Now, 25000);

		Util::SetAppLimited(Controller, true);
		for (int32 Index = 0; Index < 5; ++Index)
		{
			StartupInterval(Controller, Now, 25000); // measuring demand, not the path
		}
		CHECK(Util::InStartup(Controller));

		Util::SetAppLimited(Controller, false);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			StartupInterval(Controller, Now, 25000);
		}
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("Startup does not end while the cap is at the initial window floor")
	{
		// Nothing above the initial window has been measured there, so a flat reading says nothing about the path.
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);

		for (int32 Index = 0; Index < 5; ++Index)
		{
			StartupInterval(Controller, Now, 1000); // 5 kB/s: 2 kB at startup's gain, under the floor
		}
		REQUIRE(Util::BDPCap(Controller).Get(0) == Util::InitialWindow);
		CHECK(Util::InStartup(Controller));

		for (int32 Index = 0; Index < 6; ++Index)
		{
			StartupInterval(Controller, Now, 25000); // 125 kB/s: 50 kB at startup's gain. Two intervals still classified at the floor, then three flat
		}
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("A lone loss keeps startup and the window; a second in the round ends it")
	{
		// draft-ietf-ccwg-bbr § 5.3.1.3: one lost burst is noise; losses above the threshold in a round say the bottleneck was full. JudgeLoss()
		// counts the round from the flight at its first loss.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Util::SeedDelivery(Controller, 25000, StartSeconds); // 125 kB/s
		REQUIRE(Util::InStartup(Controller));
		REQUIRE(FMath::IsNearlyEqual(static_cast<double>(Util::BDPCap(Controller).Get(0)), 50000.0, 2.0)); // at startup's gain
		const uint32 WindowBefore = Util::Window(Controller);

		for (uint64 Id = 1; Id <= 4; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2); // one of four: not a rate
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::InStartup(Controller));
		CHECK(Util::Window(Controller) == WindowBefore);
		CHECK(Util::ToleratedLosses(Controller) == 1);

		Controller.OnNak(FPacketId(2), StartSeconds + 0.2); // two of four
		CHECK_FALSE(Util::InStartup(Controller));
		CHECK(Util::IsInRecovery(Controller));
		CHECK(FMath::IsNearlyEqual(static_cast<double>(Util::BDPCap(Controller).Get(0)), 30000.0, 2.0)); // the cruise gain
	}

	SECTION("A loss a round later is a first loss again")
	{
		// The round closes with the loss or acknowledgement of a packet sent after it opened.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2); // opens a round over the flight of two
		REQUIRE(Util::InStartup(Controller));

		Controller.OnSend(FPacketId(3), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2); // sent after the round opened
		Controller.OnSend(FPacketId(4), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Controller.OnNak(FPacketId(3), StartSeconds + 0.4); // closes that round and opens the next: one of three
		CHECK(Util::InStartup(Controller));
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::LossRoundLost(Controller) == 1);
		CHECK(Util::LossRoundFlight(Controller) == 3);
		Controller.OnNak(FPacketId(4), StartSeconds + 0.4); // two of three
		CHECK_FALSE(Util::InStartup(Controller));
		CHECK(Util::IsInRecovery(Controller));
	}

	SECTION("Below the 2% loss rate, a second loss keeps startup")
	{
		// A flight of a hundred and one: two losses are 1.98%, three are 2.97%, against the 2% threshold.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Util::Window(Controller) = 400 * SegmentBytes;
		for (uint64 Id = 1; Id <= 101; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2);
		CHECK(Util::InStartup(Controller));
		CHECK_FALSE(Util::IsInRecovery(Controller));
		Controller.OnNak(FPacketId(3), StartSeconds + 0.2);
		CHECK_FALSE(Util::InStartup(Controller));
		CHECK(Util::IsInRecovery(Controller));
	}

	SECTION("Keep-alives in the flight do not dilute the loss rate")
	{
		// Two data packets and two hundred keep-alives outstanding, both data packets lost: 2 of 2, not 2 of 202.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		for (uint64 Id = 3; Id <= 202; ++Id)
		{
			Controller.OnSend(FPacketId(Id), 41, /*bContainsData*/ false, StartSeconds);
		}
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		CHECK(Util::InStartup(Controller));
		CHECK(Util::LossRoundFlight(Controller) == 2);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2);
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("A lost keep-alive is not a loss")
	{
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), 41, /*bContainsData*/ false, StartSeconds);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2);
		CHECK(Util::LossRoundLost(Controller) == 0);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2); // one of one
		CHECK(Util::InStartup(Controller));
		CHECK_FALSE(Util::IsInRecovery(Controller));
	}

	SECTION("A lone loss with a queue standing ends startup")
	{
		// Startup's own overshoot may stand the queue; a loss into it is congestion whatever the count.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Util::RTT(Controller).AddSample(MinRTT * 6, /*bIsCleanSample*/ false, StartSeconds);
		}
		REQUIRE_FALSE(Util::IsPathQueueingLow(Controller));
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		CHECK_FALSE(Util::InStartup(Controller));
		CHECK(Util::IsInRecovery(Controller));
	}

	SECTION("The loss exit leaves the next probe a full period out")
	{
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(MinRTT, /*bIsCleanSample*/ true, StartSeconds);
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		Controller.OnNak(FPacketId(2), StartSeconds + 0.2);
		REQUIRE_FALSE(Util::InStartup(Controller));
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));
		CHECK(Util::NextBandwidthProbe(Controller) > Util::BoundClock(Controller, StartSeconds + 0.2));

		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.6);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));
		CHECK(Util::NextBandwidthProbe(Controller) > Util::BoundClock(Controller, StartSeconds + 0.6));
	}

	SECTION("A receiver-stalled interval does not count toward startup's three")
	{
		// Its flat reading measures the receiver's frame, not the path.
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);
		StartupInterval(Controller, Now, 25000); // 125 kB/s: the best so far
		StartupInterval(Controller, Now, 25000); // flat: one
		REQUIRE(Util::StartupFlatIntervals(Controller) == 1);

		Util::ReceiverPaused(Controller) = true;
		StartupInterval(Controller, Now, 25000); // flat, but the receiver's: not counted, and the mark is spent
		CHECK(Util::StartupFlatIntervals(Controller) == 1);
		CHECK_FALSE(Util::ReceiverPaused(Controller));

		StartupInterval(Controller, Now, 25000); // two
		CHECK(Util::InStartup(Controller));
		StartupInterval(Controller, Now, 25000); // three
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("Empty intervals keep startup")
	{
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);
		for (int32 Index = 0; Index < 4; ++Index)
		{
			StartupInterval(Controller, Now, 0);
		}
		REQUIRE(Util::BDPCap(Controller).Get(0) <= Util::InitialWindow);
		CHECK(Util::InStartup(Controller));
	}

	SECTION("Window-bound intervals do not count toward startup's three")
	{
		// The rate then measures the window, and the cap the gain sets is not what binds.
		FCongestionController Controller = MakeBound();
		double Now;
		MakeStartup(Controller, Now);
		StartupInterval(Controller, Now, 25000); // 125 kB/s: the best so far

		Util::Window(Controller) = 5 * SegmentBytes; // under the 50 kB cap
		for (int32 Index = 0; Index < 6; ++Index)
		{
			StartupInterval(Controller, Now, 25000); // flat; judged only until the classification catches up, two intervals on
		}
		CHECK(Util::InStartup(Controller));

		Util::Window(Controller) = 400 * SegmentBytes;
		for (int32 Index = 0; Index < 5; ++Index)
		{
			StartupInterval(Controller, Now, 25000);
		}
		CHECK_FALSE(Util::InStartup(Controller));
	}

	SECTION("A held estimate's expiry returns the cap to startup")
	{
		// RFC 7661 § 4.4.3 returns the window to slow start when the non-validated period ends; the cap follows.
		FCongestionController Controller = MakeBound();
		Util::SeedDelivery(Controller, 25000, StartSeconds);
		Util::IsRetainingPipeACK(Controller) = true;
		Util::PipeACKRetainedSince(Controller) = StartSeconds;
		REQUIRE_FALSE(Util::InStartup(Controller));

		Util::UpdatePipeACKRetention(Controller, StartSeconds + 1.0); // still held
		CHECK(Util::IsRetainingPipeACK(Controller));
		CHECK_FALSE(Util::InStartup(Controller));

		Util::UpdatePipeACKRetention(Controller, StartSeconds + Util::NonValidatedLimitSeconds() + 1.0);
		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
		CHECK(Util::InStartup(Controller));
	}

	SECTION("The traced phase follows the flags, startup first")
	{
		FCongestionController Controller = MakeBound();
		CHECK(Util::Phase(Controller) == UE::Net::FCongestionController::EPhase::Cruise);
		Util::ProbeSentLastInterval(Controller) = true;
		CHECK(Util::Phase(Controller) == UE::Net::FCongestionController::EPhase::Cruise);
		Util::ProbingBandwidth(Controller) = true;
		CHECK(Util::Phase(Controller) == UE::Net::FCongestionController::EPhase::Probe);
		Util::InStartup(Controller) = true;
		CHECK(Util::Phase(Controller) == UE::Net::FCongestionController::EPhase::Startup);
	}

	SECTION("A recovery that reduced from pipeACK discards pipeACK, and keeps the rate")
	{
		// RFC 7661 § 4.4.1 discards the measurement the reduction was taken from; the rate took no part in it.
		FCongestionController Controller = MakeBound();
		Util::Window(Controller) = 400 * SegmentBytes; // not validated, so the reduction comes from pipeACK
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);
		Rate.AddBytes(25000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds + 0.2, /*bMayRetire*/ true, StartSeconds + 0.2); // 125 kB/s
		REQUIRE_FALSE(Util::IsWindowValidated(Controller));

		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.2);
		Util::StartRecovery(Controller, StartSeconds + 0.3);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.3); // ends the period when acknowledged
		Controller.OnAck(FPacketId(1), StartSeconds + 0.4);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.5);
		REQUIRE_FALSE(Util::IsInRecovery(Controller));

		CHECK_FALSE(Rate.GetBytesDeliveredPerRTT().IsSet());
		CHECK(FMath::IsNearlyEqual(Rate.GetBytesPerSecond().GetValue(), 125000.0, 1.0));
	}

	SECTION("A loss ends the probe, and the next waits a full period")
	{
		FCongestionController Controller = MakeBound();
		Util::ProbingBandwidth(Controller) = true;
		Util::ProbeSentLastInterval(Controller) = true;
		Util::StartRecovery(Controller, StartSeconds + 0.1);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		CHECK_FALSE(Util::ProbeSentLastInterval(Controller));

		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 0.3);
		CHECK_FALSE(Util::ProbingBandwidth(Controller));
		Util::EndPipeACKSamplePeriod(Controller, StartSeconds + 3.4);
		CHECK(Util::ProbingBandwidth(Controller));
	}
}
