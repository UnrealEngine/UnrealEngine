// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Net/TrafficControl.h"

#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

#include "TrafficControlTestUtil.h"

// Edge cases raised in review, each named for its finding. Kept apart from TrafficControlTests.cpp so the aliases below cannot collide with its
// own in a unity build.
namespace UE::Net::TrafficControlReviewTests
{

// The controller with the connection's round-trip tracker.
using FCongestionController = UE::Net::FTestCongestionController;
using UE::Net::FPacketId;
using Util = UE::Net::FCongestionControllerTestUtil;

constexpr uint32 SegmentBytes = Util::SegmentSize;
constexpr double StartSeconds = Util::StartTime;

// U1: persistent congestion is measured from the last ACK, so data sent after an idle gap and promptly acknowledged reads as a peer stall.
TEST_CASE("Net::TrafficControl::Review::PersistentCongestionIdle", "[Net][TrafficControl]")
{
	// RFC 9002 section 7.6 requires ack-eliciting packets across the period. A connection that sent nothing during a quiet stretch has heard no ACK
	// because it asked for none.
	FCongestionController Controller = Util::Make();
	Controller.OnSend(FPacketId(1), 41, /*bContainsData*/ false, StartSeconds); // a keep-alive
	Controller.OnAck(FPacketId(1), StartSeconds + 0.03);
	const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();
	const double SendSeconds = StartSeconds + 0.03 + Threshold; // nothing in flight until here

	SECTION("A data packet acknowledged a round trip after it was sent is not a stall")
	{
		const uint32 WindowBefore = Util::Window(Controller);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, SendSeconds);
		Controller.OnAck(FPacketId(2), SendSeconds + 0.03);

		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) >= WindowBefore);
		CHECK(Util::SlowStartThreshold(Controller) == std::numeric_limits<uint32>::max());
	}

	SECTION("Two losses in the first round trip after the quiet stretch are an ordinary recovery, not persistent congestion")
	{
		Util::Window(Controller) = 30 * SegmentBytes;
		for (uint64 Id = 2; Id <= 11; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, SendSeconds);
		}
		Controller.OnNak(FPacketId(2), SendSeconds + 0.03);
		Controller.OnNak(FPacketId(3), SendSeconds + 0.03);
		Controller.OnAck(FPacketId(4), SendSeconds + 0.03);

		CHECK(Util::State(Controller) == Util::EState::RecoveryPeriod);
		CHECK(Util::Window(Controller) > 3 * SegmentBytes);
	}
}

// U1: R2's variant with a realistic warm-up and UE's 0.2 s keep-alive: gameplay resuming after a keep-alive gap is declared a peer stall.
TEST_CASE("Net::TrafficControl::Review::PersistentCongestionKeepAliveGap", "[Net][TrafficControl]")
{
	SECTION("A data packet sent after a quiet spell and promptly acknowledged is not a stall")
	{
		FCongestionController Controller = Util::Make();
		double Now = StartSeconds;
		uint64 Id = 1;
		for (int32 Index = 0; Index < 30; ++Index) // 15 ms round trip: 3 x PTO falls under UE's 0.2 s keep-alive interval
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, Now);
			Controller.OnAck(FPacketId(Id), Now + 0.015);
			++Id;
			Now += 0.015;
		}
		REQUIRE(3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds() < 0.2);

		// Quiet: the keep-alive 0.2 s after the last send, acknowledged a round trip later.
		Controller.OnSend(FPacketId(Id), 41, /*bContainsData*/ false, Now + 0.185);
		Controller.OnAck(FPacketId(Id), Now + 0.2);
		++Id;
		Now += 0.2;
		REQUIRE_FALSE(Util::IsInRecovery(Controller));

		// Gameplay resumes before the next keep-alive; nothing was in flight across the gap.
		Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, Now + 0.17);
		Controller.OnAck(FPacketId(Id), Now + 0.185);

		CHECK_FALSE(Util::IsInRecovery(Controller));
	}
}

// U2: the BDP cap is switched off, not floored, when CruiseGain x rate x MinRTT is under the initial window, leaving small-BDP paths unbounded.
TEST_CASE("Net::TrafficControl::Review::BDPCapSmallPath", "[Net][TrafficControl]")
{
	SECTION("A saturated path whose BDP is under the initial window is still capped")
	{
		// 500 kbit/s at a 100 ms MinRTT: rate x MinRTT = 6250 B, x1.2 = 7500 B, under the 10240 B initial window.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(64, TOptional<uint32>(0u), FTimespan::FromMilliseconds(100));
		Util::InStartup(Controller) = false;
		Util::SeedDelivery(Controller, 6250);
		REQUIRE(FMath::IsNearlyEqual(Util::DeliveryRate(Controller).GetBytesPerSecond().GetValue(), 62500.0, 1.0));

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(StartSeconds + 0.001);
		CHECK(Util::BDPCap(Controller).IsSet());
		CHECK(Allowance.Bytes <= Util::InitialWindow);
		CHECK(Allowance.Limiter == FCongestionController::ELimiter::BDPCap);
	}
}

// U3: a congestion notification reduces from an empty flight and floors cwnd and ssthresh at two segments.
TEST_CASE("Net::TrafficControl::Review::CongestionNotificationEmptyFlight", "[Net][TrafficControl]")
{
	SECTION("A congestion notification with no data in flight does not floor the window")
	{
		// As OnNak() declines to reduce for a lost keep-alive (RFC 9002 section B.8), a report that can only concern keep-alives and ACK-only
		// packets must not reduce from a flight of nothing.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, /*FlightSegments*/ 0u);
		REQUIRE(Util::BytesInFlight(Controller) == 0);

		Controller.OnCongestionNotification(StartSeconds + 0.1);

		CHECK(Util::Window(Controller) >= static_cast<uint32>(30.0 * SegmentBytes * Util::NonCongestiveBeta));
		CHECK(Util::SlowStartThreshold(Controller) > 2 * SegmentBytes);
	}

	SECTION("A congestion notification reduces nothing by itself; the NAK that follows it reduces at the receiver's beta")
	{
		// A high-rate client sends several packet-info packets per 30 Hz server tick: the first acknowledges the burst, a later one carries the bit
		// and the NAKs it explains.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, /*FlightSegments*/ 0u, FTimespan::FromMilliseconds(20));
		constexpr uint64 BurstPackets = 20;
		for (uint64 Id = 1; Id <= BurstPackets + 10; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		const double NextTick = StartSeconds + 1.0 / 30.0;
		for (uint64 Id = 1; Id <= BurstPackets; ++Id)
		{
			Controller.OnAck(FPacketId(Id), NextTick);
		}
		REQUIRE(Util::BytesInFlight(Controller) == 10 * SegmentBytes);
		REQUIRE_FALSE(Util::IsInRecovery(Controller));
		const uint32 WindowBefore = Util::Window(Controller); // grown a little by the acks

		Controller.OnCongestionNotification(NextTick);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == WindowBefore);

		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(BurstPackets + 1), NextTick);
		REQUIRE(Util::IsInRecovery(Controller));
		// Nothing measured yet, so the reduction is from the initial window rather than the nine in flight.
		CHECK(Util::Window(Controller) == static_cast<uint32>(static_cast<double>(Util::InitialWindow) * Util::NonCongestiveBeta));
	}
}

// U4: the queueing-delay thresholds sit below the RTT spread that per-tick ACK processing alone produces, so a path with no queue reads as queueing.
TEST_CASE("Net::TrafficControl::Review::TickQuantizedRoundTrips", "[Net][TrafficControl]")
{
	// A 30 Hz sender reads acknowledgements once per tick and a 60 Hz receiver acknowledges at its frame's end, so a path with no bottleneck queue
	// still spreads samples over about a tick plus a frame. These end at SRTT = base + 26.5 ms with MinRTT = base.
	auto AddQuantizedSamples = [](FCongestionController& Controller, const double BaseMs, double& Now)
	{
		static constexpr double SpreadMs[] = {0.0, 8.0, 16.0, 25.0, 33.0, 41.0, 4.0, 12.0, 21.0, 29.0, 37.0, 45.0};
		for (int32 Round = 0; Round < 8; ++Round)
		{
			for (const double Spread : SpreadMs)
			{
				Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(BaseMs + Spread), /*bIsCleanSample*/ true, Now);
				Now += 0.1; // inside one 10 s MinRTT window
			}
		}
	};

	SECTION("Frame quantization alone does not read as a standing queue, so a pushing flow still probes")
	{
		FCongestionController Controller = Util::Make();
		double Now = StartSeconds;
		AddQuantizedSamples(Controller, 200.0, Now);
		REQUIRE(Util::RTT(Controller).GetMinRTT() == FTimespan::FromMilliseconds(200));
		REQUIRE(Util::IsPathQueueingLow(Controller)); // 26.5 ms is within the 40 ms the cap permits at 200 ms

		Util::State(Controller) = Util::EState::CongestionAvoidance;
		Util::Window(Controller) = 10 * SegmentBytes;
		Util::BytesInFlight(Controller) = 10 * SegmentBytes;
		Util::UpdateBoundedness(Controller, Now);
		REQUIRE_FALSE(Util::IsAppLimited(Controller));
		Util::InStartup(Controller) = false;
		Util::NextBandwidthProbe(Controller) = 0.0;

		Util::EndPipeACKSamplePeriod(Controller, Now);
		CHECK(Util::ProbingBandwidth(Controller));
	}

	SECTION("On a 50 ms path the receiver's attribution is believed when the only spread is frame quantization")
	{
		constexpr uint32 FlightSegments = 19;
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(20, FlightSegments, FTimespan::FromMilliseconds(50));
		double Now = StartSeconds;
		AddQuantizedSamples(Controller, 50.0, Now);
		REQUIRE(Util::RTT(Controller).GetMinRTT() == FTimespan::FromMilliseconds(50));

		CHECK(Util::IsPathQueueingLow(Controller));

		Util::PeerProcessingCongestion(Controller) = Now;
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, Now);
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), Now + 0.001);
		CHECK(Util::Window(Controller)
			== static_cast<uint32>(static_cast<double>(FlightSegments * SegmentBytes) * Util::NonCongestiveBeta));
	}
}

// U5: a hitch on the sender's own game thread longer than 3 x PTO is declared a peer stall, because the last data send always postdates the last ACK.
TEST_CASE("Net::TrafficControl::Review::SenderHitch", "[Net][TrafficControl]")
{
	// The sender's game thread stalls between its last flush and its next TickDispatch; every acknowledgement it then reads is late.
	auto MakeFlowBeforeHitch = []() -> FCongestionController
	{
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, /*FlightSegments*/ 20u, FTimespan::FromMilliseconds(30));
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.03); // TickDispatch of the frame before the hitch
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.033); // that frame's TickFlush
		return Controller;
	};
	constexpr double HitchSeconds = 0.5;

	SECTION("A hitch on the sender with nothing sent across it is not a peer stall")
	{
		FCongestionController Controller = MakeFlowBeforeHitch();
		REQUIRE(3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds() < HitchSeconds);
		Controller.OnLocalFrameOverran(StartSeconds + 0.033 + HitchSeconds, /*ExcessSeconds*/ HitchSeconds); // UIpNetDriver::TickDispatch reports the overrun before the acks
		Controller.OnAck(FPacketId(2), StartSeconds + 0.033 + HitchSeconds); // the first TickDispatch after the hitch
		Controller.OnFlushEnd(StartSeconds + 0.033 + HitchSeconds);
		CHECK_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime() < FTimespan::FromMilliseconds(50)); // the late acknowledgement is sampled net of the overrun
		CHECK(Util::Window(Controller) >= 30 * SegmentBytes);
	}

	SECTION("The same silence with no overrun of the sender's own is a peer stall")
	{
		// Positive control.
		FCongestionController Controller = MakeFlowBeforeHitch();
		REQUIRE(3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds() < HitchSeconds);
		Controller.OnAck(FPacketId(2), StartSeconds + 0.033 + HitchSeconds);
		CHECK(Util::IsInRecovery(Controller));
	}

	SECTION("An overrun larger than the sample's margin over MinRTT clamps the sample to MinRTT")
	{
		// The excess comes off as far as MinRTT and no further; taking off nothing would feed the whole hitch into SRTT.
		FCongestionController Controller = MakeFlowBeforeHitch();
		const FTimespan MinRTT = Util::RTT(Controller).GetMinRTT();
		Controller.OnLocalFrameOverran(StartSeconds + 0.1, /*ExcessSeconds*/ 0.52); // against a 533 ms sample on a 30 ms path
		Controller.OnAck(FPacketId(2), StartSeconds + 0.033 + HitchSeconds);
		Controller.OnFlushEnd(StartSeconds + 0.033 + HitchSeconds);
		CHECK(Util::RTT(Controller).GetMinRTT() == MinRTT);
		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime() < FTimespan::FromMilliseconds(50)); // the sample landed at MinRTT, not at 533 ms
	}

	SECTION("An overrun shorter than the silence excuses only its own excess")
	{
		// The overrun's excess over a tick comes off the silence, not the whole silence.
		FCongestionController Controller = MakeFlowBeforeHitch();
		Controller.OnLocalFrameOverran(StartSeconds + 0.1, /*ExcessSeconds*/ 0.1); // inside a 500 ms silence
		Controller.OnAck(FPacketId(2), StartSeconds + 0.033 + HitchSeconds);
		CHECK(Util::IsInRecovery(Controller));
	}
}

// U6: the round-trip sample that ends a declared peer stall is fed into SRTT and RTTVAR, inflating the probe timeout for many round trips.
TEST_CASE("Net::TrafficControl::Review::StallSample", "[Net][TrafficControl]")
{
	SECTION("The round-trip sample that ends a declared peer stall does not inflate SRTT")
	{
		FCongestionController Controller = Util::Make();
		double Now = StartSeconds;
		uint64 Id = 1;
		for (int32 Index = 0; Index < 20; ++Index)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, Now);
			Controller.OnAck(FPacketId(Id), Now + 0.2);
			++Id;
			Now += 0.2;
		}
		REQUIRE(FMath::IsNearlyEqual(Util::RTT(Controller).GetSmoothedRoundTripTime().GetTotalMilliseconds(), 200.0, 1.0));

		// The peer stops reading for 5 s and drops nothing.
		Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, Now);
		Controller.OnAck(FPacketId(Id), Now + 5.0);
		Controller.OnFlushEnd(Now + 5.0);
		REQUIRE(Util::IsInRecovery(Controller)); // the controller itself classified the silence as a peer stall

		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime().GetTotalMilliseconds() < 250.0);
		CHECK(Util::BaseProbeTimeout(Controller).GetTotalSeconds() < 1.0);
	}
}

// U7: recurring peer congestion reports discard every RTT sample above SRTT, freezing SRTT and hiding the queue from the gate meant to check them.
TEST_CASE("Net::TrafficControl::Review::RecurringPeerReports", "[Net][TrafficControl]")
{
	SECTION("A receiver that reports congestion with every acknowledgement does not freeze SRTT below the path's round trip")
	{
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(20, /*FlightSegments*/ 0u, FTimespan::FromMilliseconds(100));
		double Now = StartSeconds;
		for (uint64 Id = 1; Id <= 60; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, Now);
			Now += 0.3; // the path's round trip has tripled
			Util::PeerProcessingCongestion(Controller) = Now; // read from the same packet, ahead of its acknowledgements
			Controller.OnAck(FPacketId(Id), Now);
		}
		Controller.OnFlushEnd(Now);
		CHECK(Util::RTT(Controller).GetSmoothedRoundTripTime() > FTimespan::FromMilliseconds(200));
		CHECK_FALSE(Util::IsPathQueueingLow(Controller));
	}

	SECTION("Recurring peer reports do not turn a congestive loss on a queueing path into the reduced decrease")
	{
		const FTimespan MinRTT = FTimespan::FromMilliseconds(200);
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(20, /*FlightSegments*/ 0u, MinRTT);
		double Now = StartSeconds;
		uint64 PacketId = 1;
		for (; PacketId <= 20; ++PacketId)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, Now);
			Now += 2 * MinRTT.GetTotalSeconds();
			Util::PeerProcessingCongestion(Controller) = Now;
			Controller.OnAck(FPacketId(PacketId), Now);
		}
		Controller.OnFlushEnd(Now);
		CHECK_FALSE(Util::IsPathQueueingLow(Controller));

		for (const uint64 Last = PacketId + 10; PacketId < Last; ++PacketId)
		{
			Controller.OnSend(FPacketId(PacketId), SegmentBytes, /*bContainsData*/ true, Now);
		}
		// The window was left unused until this burst, so the reduction is from the larger of the flight and the initial window; the point here is beta.
		const uint32 ReduceFromBytes = FMath::Max(Util::BytesInFlight(Controller) - SegmentBytes, Util::InitialWindow);
		Controller.OnNak(FPacketId(PacketId - 10), Now + 0.01);
		CHECK(Util::SlowStartThreshold(Controller) == static_cast<uint32>(static_cast<double>(ReduceFromBytes) * Util::Beta));
	}
}

// U8: a lost packet that was sent during the recovery period never causes a new reduction.
TEST_CASE("Net::TrafficControl::Review::RecoveryReentry", "[Net][TrafficControl]")
{
	SECTION("Losing a packet sent during the recovery period is a new congestion event")
	{
		// RFC 9002 Appendix B: only losses of packets sent before the period began are ignored (InCongestionRecovery(sent_time)). The loss round is
		// primed and never closes, so each NAK here is congestion; a lone loss of a packet sent in the period is otherwise judged like any other.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(20, TOptional<uint32>(0u));
		for (uint64 Id = 1; Id <= 20; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		REQUIRE(Util::IsInRecovery(Controller));
		const uint32 FirstReduction = Util::Window(Controller); // 13619
		for (uint64 Id = 2; Id <= 20; ++Id)
		{
			Controller.OnAck(FPacketId(Id), StartSeconds + 0.2);
		}
		REQUIRE(Util::IsInRecovery(Controller));
		REQUIRE(Util::BytesInFlight(Controller) == 0);

		for (uint64 Id = 21; Id <= 30; ++Id) // sent inside the period
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21);
		}
		Controller.OnNak(FPacketId(21), StartSeconds + 0.41);
		Controller.OnAck(FPacketId(22), StartSeconds + 0.41);

		CHECK(Util::Window(Controller) < FirstReduction);
		CHECK(Util::IsInRecovery(Controller));
	}
}

// U9: PRR permits nothing when the whole flight is NAKed and the only ACK in the batch is for a zero-byte packet, so resends wait for the PTO.
TEST_CASE("Net::TrafficControl::Review::RecoveryOutputWholeFlightLost", "[Net][TrafficControl]")
{
	SECTION("A recovery period whose whole flight was lost may still send")
	{
		// RFC 9937 section 6.2's forced fast retransmit waits on a delivery. When every packet in flight is NAKed and only an ACK-only packet is
		// acknowledged, nothing is left to deliver and the reliable resends wait for the probe timeout.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, /*FlightSegments*/ 0u);
		for (uint64 Id = 1; Id <= 10; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Controller.OnSend(FPacketId(11), 41, /*bContainsData*/ false, StartSeconds + 0.01);

		const double Now = StartSeconds + 0.2;
		for (uint64 Id = 1; Id <= 10; ++Id)
		{
			Controller.OnNak(FPacketId(Id), Now);
		}
		Controller.OnAck(FPacketId(11), Now);
		REQUIRE(Util::IsInRecovery(Controller));
		REQUIRE(Util::BytesInFlight(Controller) == 0);
		REQUIRE(Util::PTODeadline(Controller) > Now + 0.1); // so the probe is not what releases it

		CHECK(Controller.BytesAvailable(Now + 0.001) >= SegmentBytes);
	}
}

// U10: pipeACK retention compares bytes per interval instead of rate, so a shorter round trip reads as a lean interval and holds the flow app-limited.
TEST_CASE("Net::TrafficControl::Review::PipeAckRetentionRoundTrip", "[Net][TrafficControl]")
{
	SECTION("A shorter round trip at the same delivery rate is not a lean interval")
	{
		// The queue startup built drains once the cap engages, so the round trip halves and each interval acknowledges half the bytes at the same
		// rate. Holding the ceiling then reads the flow as application limited, which stops probing and aging for up to five minutes.
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(33), /*bIsCleanSample*/ true, StartSeconds);
		UE::Net::FDeliveryRate& Rate = Util::DeliveryRate(Controller);

		// 500 kB/s over a 66 ms interval, acknowledged while a queue stood.
		Rate.BeginSamplePeriod(StartSeconds - 0.066);
		Rate.AddBytes(33000);
		Rate.OnSamplePeriodEnd(FTimespan::FromSeconds(3.0), StartSeconds, /*bMayRetire*/ true, /*WallNowSeconds*/ StartSeconds);

		// About the same rate over a 33 ms interval, the queue gone.
		Rate.AddBytes(16000);
		REQUIRE(Util::IsPathQueueingLow(Controller));
		Util::UpdatePipeACKRetention(Controller, StartSeconds + 0.033);

		CHECK_FALSE(Util::IsRetainingPipeACK(Controller));
	}
}

// U12: delivery-rate samples count the rest of the ending tick's ACK batch again, inflating the rate up to about 2x at short round trips.
TEST_CASE("Net::TrafficControl::Review::DeliveryRateBatching", "[Net][TrafficControl]")
{
	SECTION("Acknowledgements processed with the one that ends an interval are not counted again in the next")
	{
		// UNetConnection processes a tick's acknowledgements together. Those after the tracked packet in that batch were delivered before the next
		// tracked packet was even sent, so counting them in the next interval spans two ticks of delivery over one tick of wall time.
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 200 * SegmentBytes; // not the limit
		const double Tick = 1.0 / 30.0;
		const double T0 = StartSeconds, T1 = T0 + Tick, T2 = T1 + Tick;

		for (uint64 Id = 1; Id <= 32; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, T0); // packet 1 is tracked
		}
		for (uint64 Id = 1; Id <= 16; ++Id)
		{
			Controller.OnAck(FPacketId(Id), T1); // the bottleneck delivered 16 in the first tick
		}
		for (uint64 Id = 33; Id <= 48; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, T1); // packet 33 is tracked
		}
		for (uint64 Id = 17; Id <= 33; ++Id)
		{
			Controller.OnAck(FPacketId(Id), T2); // and 17 in the second, ending with the tracked packet
		}

		Controller.OnFlushEnd(T2); // the interval closes once the tick's acknowledgements are in

		const double DeliveredInSecondTick = 17.0 * SegmentBytes / Tick;
		CHECK(Util::DeliveryRate(Controller).GetBytesPerSecond().GetValue() <= 1.1 * DeliveredInSecondTick);
	}
}

// U13: the PTO deadline is not re-armed from the first data send after idle, so a burst is probed early, beyond cwnd.
TEST_CASE("Net::TrafficControl::Review::ProbeTimeoutAfterIdle", "[Net][TrafficControl]")
{
	SECTION("The first data send after a quiet stretch arms the deadline from its own send time")
	{
		// RFC 9002 section A.8 disarms the timer while nothing is in flight and arms it from the next ack-eliciting send. Left at the ACK's deadline,
		// a burst sent just before it is probed a fraction of a round trip later.
		FCongestionController Controller = Util::Make();
		Controller.OnSend(FPacketId(1), 41, /*bContainsData*/ false, StartSeconds);
		const double AckSeconds = StartSeconds + 0.05;
		Controller.OnAck(FPacketId(1), AckSeconds);
		const double PTOSeconds = Util::ProbeTimeout(Controller).GetTotalSeconds();
		REQUIRE(Util::BytesInFlight(Controller) == 0);

		const double BurstSeconds = AckSeconds + PTOSeconds - 0.01;
		uint64 NextId = 2;
		while (Controller.BytesAvailable(BurstSeconds) >= SegmentBytes)
		{
			Controller.OnSend(FPacketId(NextId++), SegmentBytes, /*bContainsData*/ true, BurstSeconds);
		}

		const FCongestionController::FSendAllowance Allowance = Controller.GetSendAllowance(BurstSeconds + 0.02);
		CHECK(Allowance.Limiter != FCongestionController::ELimiter::PTOProbe);
		CHECK(Allowance.Bytes < SegmentBytes);
	}
}

// U14: W_est is truncated to whole bytes on every ACK, stalling Reno-friendly growth for small packets on a large window.
TEST_CASE("Net::TrafficControl::Review::RenoEstimatePrecision", "[Net][TrafficControl]")
{
	SECTION("W_est accrues increments smaller than a byte")
	{
		// RFC 9438 section 4.3: W_est grows by alpha_cubic segments per window of acknowledged bytes. Truncated to whole bytes per ACK, a
		// small-packet flow on a large window never grows it.
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(64);
		Util::RateLimitedIncrease(Controller).OnFlightSizeUpdated(64 * SegmentBytes); // limit(maxFS) above the window, so it does not bind
		Util::WindowPrior(Controller) = 128 * SegmentBytes; // W_est below cwnd_prior, so alpha is alpha_cubic

		constexpr uint32 AckBytes = 100;
		const uint32 Before = Util::RenoWindowEstimate(Controller);
		const uint32 Acks = Util::Window(Controller) / AckBytes; // one window's worth
		for (uint32 Index = 0; Index < Acks; ++Index)
		{
			Util::UpdateWindow(Controller, AckBytes, StartSeconds);
		}

		const double AlphaCubic = 3.0 * (1.0 - Util::Beta) / (1.0 + Util::Beta);
		CHECK(Util::RenoWindowEstimate(Controller) >= Before + static_cast<uint32>(0.9 * AlphaCubic * SegmentBytes));
	}
}

// U15: the bound/app-limited latch flaps open on every refill burst longer than about four packets.
TEST_CASE("Net::TrafficControl::Review::RefillBurst", "[Net][TrafficControl]")
{
	SECTION("A flush that refills the window does not open an unbound period at its first packet")
	{
		FCongestionController Controller = Util::Make();
		Util::Window(Controller) = 20 * SegmentBytes;
		Util::BytesInFlight(Controller) = 10 * SegmentBytes; // the tick's acks drained half the window
		Util::IsCwndBound(Controller) = true;
		Util::SetAppLimited(Controller, false);
		Util::TotalUnbound(Controller) = 0.0;
		Util::TotalAppLimited(Controller) = 0.0;

		for (uint64 Id = 1; Id <= 10; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.0005 * Id);
		}
		REQUIRE(Util::BytesInFlight(Controller) == 20 * SegmentBytes);
		REQUIRE(Util::IsCwndBound(Controller));

		CHECK(Util::TotalUnbound(Controller) == 0.0);
		CHECK(Util::TotalAppLimited(Controller) == 0.0);
	}
}

// U16: the gain CVars are not validated; net.CongestionControl.ProbeGain <= 0 closes the cap for every probe interval.
TEST_CASE("Net::TrafficControl::Review::ProbeGainValidation", "[Net][TrafficControl]")
{
	SECTION("A probe gain below one does not shrink the cap below cruise or close it")
	{
		IConsoleVariable* ProbeGain = IConsoleManager::Get().FindConsoleVariable(TEXT("net.CongestionControl.ProbeGain"));
		REQUIRE(ProbeGain != nullptr);
		const float Previous = ProbeGain->GetFloat();
		ProbeGain->Set(0.0f, ECVF_SetByCode);
		ON_SCOPE_EXIT { ProbeGain->Set(Previous, ECVF_SetByCode); }; // restored even if a REQUIRE aborts
		REQUIRE(ProbeGain->GetFloat() == 0.0f); // or the section would pass on the default

		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(200), /*bIsCleanSample*/ true, StartSeconds);
		Util::InStartup(Controller) = false;
		Util::SeedDelivery(Controller, 25000);
		const uint32 Cruise = Util::BDPCap(Controller).GetValue(); // 30000
		Util::ProbingBandwidth(Controller) = true;

		CHECK(Util::BDPCap(Controller).Get(0) >= Cruise);
		CHECK(Controller.BytesAvailable(StartSeconds + 0.001) > 0);
	}
}

// U19: through a recovery period cwnd equals ssthresh, so the cwnd restore at recovery exit is dead code (pin for its removal).
TEST_CASE("Net::TrafficControl::Review::RecoveryInvariant", "[Net][TrafficControl]")
{
	SECTION("Through a recovery period cwnd equals ssthresh, so the exit restore has nothing to do")
	{
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, TOptional<uint32>(0u));
		for (uint64 Id = 1; Id <= 30; ++Id)
		{
			Controller.OnSend(FPacketId(Id), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		}
		Util::PrimeLossRound(Controller); // a loss already this round, so this one is congestion
		Controller.OnNak(FPacketId(1), StartSeconds + 0.2);
		REQUIRE(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == Util::SlowStartThreshold(Controller));
		for (uint64 Id = 2; Id <= 30; ++Id)
		{
			Controller.OnAck(FPacketId(Id), StartSeconds + 0.2);
			CHECK(Util::Window(Controller) == Util::SlowStartThreshold(Controller));
		}
		Controller.OnSend(FPacketId(31), SegmentBytes, /*bContainsData*/ true, StartSeconds + 0.21);
		const uint32 Target = Util::SlowStartThreshold(Controller);
		Controller.OnAck(FPacketId(31), StartSeconds + 0.41);
		REQUIRE_FALSE(Util::IsInRecovery(Controller));
		CHECK(Util::Window(Controller) == Target);
	}
}

// U23: the allowance is min(cwnd, cap) less the flight (pin for caching GetBDPCap() off the hot path).
TEST_CASE("Net::TrafficControl::Review::AllowancePin", "[Net][TrafficControl]")
{
	SECTION("Outside recovery the allowance is min(cwnd, cap) less the flight")
	{
		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(30, TOptional<uint32>(10u));
		Util::InStartup(Controller) = false;
		Util::SeedDelivery(Controller, 20 * SegmentBytes);
		const uint32 Cap = Util::BDPCap(Controller).GetValue(); // 24576
		REQUIRE(Cap < 30 * SegmentBytes);
		CHECK(Controller.BytesAvailable(StartSeconds + 0.01) == Cap - 10 * SegmentBytes);

		Util::Window(Controller) = Cap / 2;
		CHECK(Controller.BytesAvailable(StartSeconds + 0.02) == Cap / 2 - 10 * SegmentBytes);
	}
}

// U23: the cap follows net.CongestionControl.CruiseGain on the next query (pin, so a cached cap must still observe CVar changes).
TEST_CASE("Net::TrafficControl::Review::CruiseGainConfiguration", "[Net][TrafficControl]")
{
	SECTION("The cap follows net.CongestionControl.CruiseGain on the next query")
	{
		IConsoleVariable* Gain = IConsoleManager::Get().FindConsoleVariable(TEXT("net.CongestionControl.CruiseGain"));
		REQUIRE(Gain != nullptr);
		const float Previous = Gain->GetFloat();
		ON_SCOPE_EXIT { Gain->Set(Previous, ECVF_SetByCode); }; // restored even if a REQUIRE aborts

		FCongestionController Controller = Util::MakeFlowInCongestionAvoidance(64, /*FlightSegments*/ 0u);
		Util::InStartup(Controller) = false;
		Util::SeedDelivery(Controller, 20 * SegmentBytes);
		const uint32 AtDefault = Util::BDPCap(Controller).GetValue();

		Gain->Set(Previous * 2.0f, ECVF_SetByCode);
		REQUIRE(FMath::IsNearlyEqual(Gain->GetFloat(), Previous * 2.0f)); // or the section would compare the default with itself
		const uint32 AtDouble = Util::BDPCap(Controller).GetValue();

		CHECK(FMath::Abs(static_cast<int64>(AtDouble) - 2 * static_cast<int64>(AtDefault)) <= 2);
	}
}

// U26: data sent before the last acknowledgement does not count toward the silence (pin for IsPersistentCongestion()'s scan).
TEST_CASE("Net::TrafficControl::Review::PersistentCongestionSilence", "[Net][TrafficControl]")
{
	SECTION("A late acknowledgement for a packet sent before the last one acknowledged is not persistent congestion")
	{
		FCongestionController Controller = Util::Make();
		// Three probe timeouts from the initial estimates; the one in force later is shorter, so the second acknowledgement is well past it.
		const double Threshold = 3.0 * Util::BaseProbeTimeout(Controller).GetTotalSeconds();
		Controller.OnSend(FPacketId(1), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnSend(FPacketId(2), SegmentBytes, /*bContainsData*/ true, StartSeconds);
		Controller.OnAck(FPacketId(1), StartSeconds + 0.2);
		const uint32 WindowBefore = Util::Window(Controller);

		Util::LossesSinceLastAck(Controller) = 2; // would collapse the window if the silence counted
		Controller.OnAck(FPacketId(2), StartSeconds + 0.2 + Threshold + 1.0);

		CHECK(Util::State(Controller) == Util::EState::SlowStart);
		CHECK(Util::Window(Controller) >= WindowBefore);
	}
}

// U27: the bound-clock idle test is triple-guarded; this isolates the frozen bound clock (pin; fails if GetBoundClockSeconds() returned wall time).
TEST_CASE("Net::TrafficControl::Review::BoundClockIsolation", "[Net][TrafficControl]")
{
	SECTION("With a queue standing and the cap below cwnd, only the frozen bound clock keeps quiet intervals from retiring the estimate")
	{
		FCongestionController Controller = Util::Make();
		Util::RTT(Controller).AddSample(FTimespan::FromMilliseconds(100), /*bIsCleanSample*/ true, StartSeconds);
		Util::InStartup(Controller) = false;
		Util::Window(Controller) = 64 * SegmentBytes; // cruise cap below cwnd: every interval classifies as measuring the path
		Util::SeedDelivery(Controller, 16 * SegmentBytes);
		const double Peak = Util::DeliveryRate(Controller).GetBytesPerSecond().GetValue();
		REQUIRE(Util::BDPCap(Controller).GetValue() < Util::Window(Controller));

		uint64 NextPacket = 1;
		for (int32 Index = 0; Index < 40; ++Index) // 8 s: past the 3 s sampling period, inside MinRTT's 10 s reset period
		{
			const double Now = StartSeconds + 0.2 * Index;
			const FPacketId PacketId(NextPacket++);
			Controller.OnSend(PacketId, 64, /*bContainsData*/ false, Now);
			Controller.OnAck(PacketId, Now + 0.15); // 50 ms over MinRTT, past the one-tick floor: a queue reads as standing
		}

		REQUIRE(Util::IsAppLimited(Controller));
		CHECK(Util::DeliveryRate(Controller).GetBytesPerSecond().GetValue() == Peak);
	}
}

// U28: the WindowedMax tests use four buckets but FDeliveryRate uses five; pin the five-bucket hold and expiry production relies on.
TEST_CASE("Net::TrafficControl::Review::WindowedMaxFiveBuckets", "[Net][TrafficControl]")
{
	SECTION("With FDeliveryRate's five buckets a peak is held for four fifths of the window, and gone after it")
	{
		using FMaxFilter = UE::Net::TWindowedMax<uint32, 5>;
		const FTimespan Window = FTimespan::FromSeconds(3.0);
		FMaxFilter Filter(0, StartSeconds);
		Filter.Update(500, Window, StartSeconds);
		for (int32 Index = 1; Index <= 8; ++Index)
		{
			Filter.Update(10, Window, StartSeconds + 0.3 * Index); // through 2.4 s
			CHECK(Filter.Get().GetValue() == 500u);
		}
		Filter.Update(10, Window, StartSeconds + 3.3);
		CHECK(Filter.Get().GetValue() == 10u);
	}
}

} // namespace UE::Net::TrafficControlReviewTests
