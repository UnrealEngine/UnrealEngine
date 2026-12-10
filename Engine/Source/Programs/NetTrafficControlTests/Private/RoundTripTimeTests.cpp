// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/RoundTripTime.h"
#include <catch2/catch_test_macros.hpp>

namespace
{
	using UE::Net::FRoundTripTime;

	double Ms(const FTimespan T) { return T.GetTotalMilliseconds(); }
}

TEST_CASE("Net::RoundTripTime::OneSamplePerTickFromTheLargestAckedPacketRegardlessOfTimestamp", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	// One tick acknowledges packets 2 (sent 0.950, read at 1.000) and 1 (sent 0.900, read at 1.002): each inbound packet carries its own clock
	// read, so the larger packet id wins (50 ms), not the later read (102 ms).
	Rtt.ConsiderPacketRTT(2, 0.950, 1.000);
	Rtt.ConsiderPacketRTT(1, 0.900, 1.002);
	// Not committed yet.
	CHECK_FALSE(Rtt.HasFirstSample());
	Rtt.CommitPendingRTTSample(1.010);
	REQUIRE(Rtt.HasFirstSample());
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 50.0, 0.01));
	// One sample committed, not two: the smoothed value is that sample, and the variance half of it.
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetSmoothedRoundTripTime()), 50.0, 0.01));
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetVariance()), 25.0, 0.01));
}

TEST_CASE("Net::RoundTripTime::CommitAtFlushEnd", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.900, 1.000);
	// A later read without a commit in between does not commit packet 1; packet 2 is now the largest.
	Rtt.ConsiderPacketRTT(2, 1.000, 1.040);
	CHECK_FALSE(Rtt.HasFirstSample());
	Rtt.CommitPendingRTTSample(1.045);
	REQUIRE(Rtt.HasFirstSample());
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	// Packet 2 alone: had packet 1 been committed too, the smoothed value would sit at 92.5 ms.
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetSmoothedRoundTripTime()), 40.0, 0.01));
}

TEST_CASE("Net::RoundTripTime::DiscardedTickIsNotSampled", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.900, 1.000);
	Rtt.DiscardPendingRTTSample();
	Rtt.CommitPendingRTTSample(1.000);
	CHECK_FALSE(Rtt.HasFirstSample());
}

TEST_CASE("Net::RoundTripTime::DiscardWithNothingPendingEndsThere", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.DiscardPendingRTTSample();
	// Nothing pending: the discard must not fall on the next tick's sample.
	Rtt.CommitPendingRTTSample(0.500);
	Rtt.ConsiderPacketRTT(1, 0.900, 1.000);
	Rtt.CommitPendingRTTSample(1.000);
	CHECK(Rtt.HasFirstSample());
}

TEST_CASE("Net::RoundTripTime::OnlyTheLatestOverrunsAreSubtracted", "[Net][RoundTripTime]")
{
	// 65 overruns between a send and its acknowledgement: the oldest falls off the 64-entry window, so no more is subtracted than with 64,
	// and 63 subtract less. The trackers only differ in the overrun count, so their smoothed RTTs order the same way.
	auto SmoothedAfter = [](const int32 NumOverruns)
	{
		FRoundTripTime Rtt(0.0);
		Rtt.SetAppLimited(false);
		Rtt.ConsiderPacketRTT(1, 0.000, 0.040);
		Rtt.CommitPendingRTTSample(0.040);
		for (int32 Index = 0; Index < NumOverruns; ++Index)
		{
			Rtt.OnLocalFrameOverran(0.901 + 0.001 * Index, 0.010);
		}
		Rtt.ConsiderPacketRTT(2, 0.900, 1.700);
		Rtt.CommitPendingRTTSample(1.700);
		return Ms(Rtt.GetSmoothedRoundTripTime());
	};
	CHECK(SmoothedAfter(65) == SmoothedAfter(64));
	CHECK(SmoothedAfter(63) > SmoothedAfter(64));
}

TEST_CASE("Net::RoundTripTime::LocalFrameOverrunIsSubtractedNotDiscarded", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.000, 0.040);
	// MinRTT and SRTT 40 ms.
	Rtt.CommitPendingRTTSample(0.040);
	// What the frame exceeded the typical one by, as the driver reports it.
	const double ExcessSeconds = 0.367;
	Rtt.OnLocalFrameOverran(0.950, ExcessSeconds);
	CHECK(FMath::IsNearlyEqual(Rtt.GetLocalFrameExcessSeconds(), ExcessSeconds, 1e-6));

	// Sent before the overrun and read 410 ms later: the excess comes off, leaving 43 ms, so SRTT barely moves.
	Rtt.ConsiderPacketRTT(2, 0.900, 1.310);
	Rtt.CommitPendingRTTSample(1.310);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	// The sample counts: 7/8 of 40 ms and 1/8 of 43 ms. Unsubtracted, 410 ms would put SRTT past 85 ms.
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetSmoothedRoundTripTime()), 40.375, 0.01));

	// Sent after the overrun: taken as is.
	const double Before = Ms(Rtt.GetSmoothedRoundTripTime());
	Rtt.ConsiderPacketRTT(3, 1.400, 1.470);
	Rtt.CommitPendingRTTSample(1.470);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	// 70 ms moved SRTT by an eighth of the difference.
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetSmoothedRoundTripTime()), Before + (70.0 - Before) / 8.0, 0.01));
}

TEST_CASE("Net::RoundTripTime::ReceiverDelayedSampleAboveSrttIsBarred", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.000, 0.030);
	// SRTT 30 ms.
	Rtt.CommitPendingRTTSample(0.030);
	const double Before = Ms(Rtt.GetSmoothedRoundTripTime());
	Rtt.OnPeerProcessingCongestion(1.000);
	// 300 ms while the peer was shedding load, within one SRTT of the report.
	Rtt.ConsiderPacketRTT(2, 0.700, 1.000);
	Rtt.CommitPendingRTTSample(1.000);
	// The barred sample leaves the smoothed value as it was.
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetSmoothedRoundTripTime()), Before, 0.01));
	CHECK(Rtt.HasRecentPeerProcessingCongestion(1.010));
	CHECK_FALSE(Rtt.HasRecentPeerProcessingCongestion(2.000));
}

TEST_CASE("Net::RoundTripTime::AppLimitedFlagMarksSamplesClean", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.000, 0.050);
	// MinRTT 50 ms, clean by default.
	Rtt.CommitPendingRTTSample(0.050);
	// Pushing on a send limit: samples are not clean.
	Rtt.SetAppLimited(false);
	Rtt.ConsiderPacketRTT(2, 1.000, 1.060);
	// 60 ms, not clean: does not refresh the MinRTT window, so its age keeps counting from the first sample.
	Rtt.CommitPendingRTTSample(1.060);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 50.0, 0.01));
	CHECK(FMath::IsNearlyEqual(Rtt.GetMinRTTAge(1.060).GetTotalSeconds(), 1.010, 1e-6));
	Rtt.ConsiderPacketRTT(3, 2.000, 2.040);
	// A lower sample is admitted whatever the flow was doing.
	Rtt.CommitPendingRTTSample(2.040);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	CHECK(FMath::IsNearlyEqual(Rtt.GetMinRTTAge(2.040).GetTotalSeconds(), 0.0, 1e-6));
	// Off the send limit again: a higher clean sample refreshes the age without moving the minimum.
	Rtt.SetAppLimited(true);
	Rtt.ConsiderPacketRTT(4, 3.000, 3.060);
	Rtt.CommitPendingRTTSample(3.060);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	CHECK(FMath::IsNearlyEqual(Rtt.GetMinRTTAge(3.060).GetTotalSeconds(), 0.0, 1e-6));
}

TEST_CASE("Net::RoundTripTime::LocalFrameOverrunLargerThanTheMarginClampsToMinRTT", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.000, 0.040);
	// MinRTT and SRTT 40 ms.
	Rtt.CommitPendingRTTSample(0.040);
	// The excess comes off as far as MinRTT and no further; taking off nothing would feed the whole hitch into SRTT.
	Rtt.OnLocalFrameOverran(1.000, 0.520);
	// A 533 ms read.
	Rtt.ConsiderPacketRTT(2, 0.900, 1.433);
	Rtt.CommitPendingRTTSample(1.433);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	// The sample landed at MinRTT, not at 533 ms.
	CHECK(Ms(Rtt.GetSmoothedRoundTripTime()) < 50.0);
}

TEST_CASE("Net::RoundTripTime::FirstSampleUnderAnOverrunIsNotFlooredAtThePlaceholder", "[Net][RoundTripTime]")
{
	FRoundTripTime Rtt(0.0);
	// A hitch before the first acknowledgement: 400 ms read, 300 ms of it this end's own frame.
	Rtt.OnLocalFrameOverran(0.200, 0.300);
	Rtt.ConsiderPacketRTT(1, 0.000, 0.400);
	Rtt.CommitPendingRTTSample(0.400);
	REQUIRE(Rtt.HasFirstSample());
	// Not the 333 ms placeholder.
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 100.0, 0.01));
}

TEST_CASE("Net::RoundTripTime::MinRTTObservedTimeFollowsTheMinimumNotTheLastCleanSample", "[Net][RoundTripTime]")
{
	// The address table dates a connection's minimum by this: a higher clean sample must not re-date an old minimum past a network change.
	FRoundTripTime Rtt(0.0);
	Rtt.AddSample(FTimespan::FromMilliseconds(40.0), true, 1.0);
	CHECK(Rtt.GetMinRTTObservedSeconds() == 1.0);
	Rtt.AddSample(FTimespan::FromMilliseconds(60.0), true, 5.0);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 40.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 1.0);
	Rtt.AddSample(FTimespan::FromMilliseconds(30.0), false, 9.0);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 30.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 9.0);
	// An equal sample does not: one floored at MinRTT after the local-overrun subtraction is equal without having measured it.
	Rtt.AddSample(FTimespan::FromMilliseconds(30.0), true, 12.0);
	CHECK(Rtt.GetMinRTTObservedSeconds() == 9.0);
}

TEST_CASE("Net::RoundTripTime::WindowRebaseDatesTheMinimumByItsOwnSample", "[Net][RoundTripTime]")
{
	// Across a window the minimum may rise by the growth factor: a clamped value derives from the old minimum and keeps its date; once the
	// window's own minimum wins, the date is that sample's.
	FRoundTripTime Rtt(0.0);
	Rtt.AddSample(FTimespan::FromMilliseconds(30.0), true, 1.0);
	// Well past any window, 80 ms clean samples. The first close still has the first window's own minimum, 30 ms, dated by its sample.
	Rtt.AddSample(FTimespan::FromMilliseconds(80.0), true, 1000.0);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 30.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 1.0);
	// The next close: Min(80, 30 * 1.25) = 37.5, clamped, derived from the old minimum and still dated 1.0.
	Rtt.AddSample(FTimespan::FromMilliseconds(80.0), true, 2000.0);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 37.5, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 1.0);
	// Keep closing windows until the 80 ms window minimum wins; it then carries the date of the sample that set it.
	double Now = 2000.0;
	for (int32 Window = 0; Window < 8 && Ms(Rtt.GetMinRTT()) < 79.0; ++Window)
	{
		Now += 1000.0;
		Rtt.AddSample(FTimespan::FromMilliseconds(80.0), true, Now);
	}
	REQUIRE(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 80.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() > 1.0);
	CHECK(Rtt.GetMinRTTObservedSeconds() <= Now);
}

TEST_CASE("Net::RoundTripTime::FlooredSampleDoesNotDateTheMinimum", "[Net][RoundTripTime]")
{
	// A sample the overrun subtraction floored at MinRTT equals the minimum without having measured it. It becomes the next window's minimum,
	// so a date of its own would re-date the old minimum at the window's close, and the address table would take a minimum from before a
	// network change as fresh.
	FRoundTripTime Rtt(0.0);
	Rtt.ConsiderPacketRTT(1, 0.000, 0.100);
	// MinRTT 100 ms, dated 0.1.
	Rtt.CommitPendingRTTSample(0.100);
	// The first window closes on a 120 ms sample: the minimum stays, and the new window opens at 120 ms.
	Rtt.ConsiderPacketRTT(2, 10.080, 10.200);
	Rtt.CommitPendingRTTSample(10.200);
	REQUIRE(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 100.0, 0.01));
	REQUIRE(Rtt.GetMinRTTObservedSeconds() == 0.1);
	// A 1 s read spanning a 950 ms overrun of this end's own: floored at MinRTT, below the window's 120 ms.
	Rtt.OnLocalFrameOverran(11.500, 0.950);
	Rtt.ConsiderPacketRTT(3, 11.000, 12.000);
	Rtt.CommitPendingRTTSample(12.000);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 100.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 0.1);
	// It does not refresh the minimum's age either: the clean sample at 10.2 was the last to do so.
	CHECK(FMath::IsNearlyEqual(Rtt.GetMinRTTAge(12.000).GetTotalSeconds(), 1.8, 1e-6));
	// The second window closes with the floored value as its minimum: the old minimum, still dated by the sample that measured it.
	Rtt.ConsiderPacketRTT(4, 20.100, 20.300);
	Rtt.CommitPendingRTTSample(20.300);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 100.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 0.1);
	// A floored sample that itself closes a window opens the next one with the old minimum's date too.
	Rtt.OnLocalFrameOverran(30.900, 0.950);
	Rtt.ConsiderPacketRTT(5, 30.400, 31.400);
	Rtt.CommitPendingRTTSample(31.400);
	Rtt.ConsiderPacketRTT(6, 41.500, 41.700);
	Rtt.CommitPendingRTTSample(41.700);
	CHECK(FMath::IsNearlyEqual(Ms(Rtt.GetMinRTT()), 100.0, 0.01));
	CHECK(Rtt.GetMinRTTObservedSeconds() == 0.1);
}
