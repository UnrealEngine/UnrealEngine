// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsNetBreaker.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::VersePredicts::Private::NetBreakerTests
{
	constexpr double SampleSeconds = 0.25;
	constexpr double FloorBytesPerSecond = 8192.0;

	FNetBreakerParams MakeParams()
	{
		FNetBreakerParams Params;
		Params.GraceSeconds = 1.0;
		Params.MaxInitialDrainSeconds = 30.0;
		Params.Capacity = 15.0;
		Params.LeakRate = 0.25;
		Params.MinBacklogBytes = 64 * 1024;
		Params.MaxBacklogDrainSeconds = 2.0;
		Params.MaxFieldLagSeconds = 0.5;
		Params.RateFloorFactor = 1.25;
		Params.MaxRoundTripRiseSeconds = 0.2;
		Params.HardBacklogFraction = 0.75;
		return Params;
	}

	/** Nothing queued, the rate well above its floor, a 50 ms round trip. */
	FNetBreakerSample MakeHealthySample(double NowSeconds)
	{
		FNetBreakerSample Sample;
		Sample.NowSeconds = NowSeconds;
		Sample.bAllHadInitialSync = true;
		Sample.DefinitionsMaxEnqueuedBytes = 16 * 1024 * 1024;
		Sample.SendBytesPerSecond = 64.0 * 1024.0;
		Sample.MinSendBytesPerSecond = FloorBytesPerSecond;
		Sample.RoundTripSeconds = 0.05;
		return Sample;
	}

	/** A capped link: a backlog that takes 32 s to drain at the floor rate, and a standing queue: a round trip 300 ms above the lowest, and loss. */
	FNetBreakerSample MakeOverloadedSample(double NowSeconds)
	{
		FNetBreakerSample Sample = MakeHealthySample(NowSeconds);
		Sample.DefinitionsBacklogBytes = 256 * 1024;
		Sample.SendBytesPerSecond = FloorBytesPerSecond;
		Sample.RoundTripSeconds = 0.35;
		Sample.PacketLossRatio = 0.3;
		return Sample;
	}

	/** Takes Breaker through the initial sync and the grace period; returns the time of the first armed sample. */
	double Arm(FPredictsNetBreaker& Breaker, const FNetBreakerParams& Params, double NowSeconds = 0.0, double StepSeconds = SampleSeconds)
	{
		const double GraceEndSeconds = NowSeconds + Params.GraceSeconds;
		Breaker.AddSample(MakeHealthySample(NowSeconds), Params);
		while (NowSeconds < GraceEndSeconds)
		{
			NowSeconds += StepSeconds;
			Breaker.AddSample(MakeHealthySample(NowSeconds), Params);
		}
		return NowSeconds;
	}

	bool IsTrip(ENetBreakerResult Result)
	{
		return Result == ENetBreakerResult::Tripped || Result == ENetBreakerResult::TrippedHardLimit;
	}

	/** Seconds of continuous overload, sampled every StepSeconds, until the breaker trips; negative if it doesn't within MaxSeconds. */
	double SecondsToTrip(double StepSeconds, double MaxSeconds = 120.0)
	{
		const FNetBreakerParams Params = MakeParams();
		FPredictsNetBreaker Breaker;
		const double ArmedSeconds = Arm(Breaker, Params, 0.0, StepSeconds);
		for (double NowSeconds = ArmedSeconds + StepSeconds; NowSeconds <= ArmedSeconds + MaxSeconds; NowSeconds += StepSeconds)
		{
			if (IsTrip(Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params)))
			{
				return NowSeconds - ArmedSeconds;
			}
		}
		return -1.0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerWaitsTest, "Verse.Predicts.NetBreaker.WaitsForInitialSyncAndGrace",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerWaitsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;
	const FNetBreakerParams Params = MakeParams();

	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = 0.0;
		for (int32 Index = 0; Index < 40; ++Index, NowSeconds += SampleSeconds)
		{
			FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
			Sample.DefinitionsBacklogBytes = 14 * 1024 * 1024;
			Sample.bAllHadInitialSync = Index >= 20;
			if (Breaker.AddSample(Sample, Params) != ENetBreakerResult::Idle)
			{
				AddError(FString::Printf(TEXT("sample %d counted while the initial sync's backlog was still draining"), Index));
				return false;
			}
		}

		TestTrue(TEXT("the drained backlog starts the grace period"), Breaker.AddSample(MakeHealthySample(NowSeconds), Params) == ENetBreakerResult::Idle);
		const double GraceEndSeconds = NowSeconds + Params.GraceSeconds;
		for (NowSeconds += SampleSeconds; NowSeconds < GraceEndSeconds; NowSeconds += SampleSeconds)
		{
			TestTrue(TEXT("an overloaded sample during the grace period doesn't count"), Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params) == ENetBreakerResult::Idle);
		}
		TestTrue(TEXT("the first sample after the grace period arms the breaker"), Breaker.AddSample(MakeHealthySample(NowSeconds), Params) == ENetBreakerResult::Healthy);
		TestEqual(TEXT("nothing is in the bucket once armed"), Breaker.GetLevel(), 0.0);
	}

	// A backlog that never drains, the very client this is for, still gets watched after MaxInitialDrainSeconds.
	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = 0.0;
		for (; NowSeconds < Params.MaxInitialDrainSeconds + Params.GraceSeconds; NowSeconds += SampleSeconds)
		{
			FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
			// The connection's round trip before the queue built up.
			Sample.RoundTripSeconds = NowSeconds == 0.0 ? 0.05 : Sample.RoundTripSeconds;
			Breaker.AddSample(Sample, Params);
		}
		bool bCounted = false;
		for (int32 Index = 0; Index < 8 && !bCounted; ++Index, NowSeconds += SampleSeconds)
		{
			bCounted = Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params) == ENetBreakerResult::Overloaded;
		}
		TestTrue(TEXT("a backlog that never drains is watched after the longest initial wait"), bCounted);
	}

	// MinBacklogBytes 0 leaves the initial wait once nothing is queued.
	{
		FNetBreakerParams NoMinimum = Params;
		NoMinimum.MinBacklogBytes = 0;
		FPredictsNetBreaker Breaker;
		const double ArmedSeconds = Arm(Breaker, NoMinimum);
		TestTrue(TEXT("a zero minimum backlog still arms"), Breaker.AddSample(MakeOverloadedSample(ArmedSeconds + SampleSeconds), NoMinimum) == ENetBreakerResult::Overloaded);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerSustainedTest, "Verse.Predicts.NetBreaker.SustainedOverloadTrips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerSustainedTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;

	// 15 s of overload at a net fill of 0.75 s per second.
	const double TripSeconds = SecondsToTrip(SampleSeconds);
	TestTrue(FString::Printf(TEXT("continuous overload trips after about 20 s (%.2f s)"), TripSeconds), FMath::IsNearlyEqual(TripSeconds, 20.0, SampleSeconds));
	const double FastTripSeconds = SecondsToTrip(0.05);
	TestTrue(FString::Printf(TEXT("sampling five times as often trips at the same time (%.2f s)"), FastTripSeconds), FMath::IsNearlyEqual(FastTripSeconds, TripSeconds, SampleSeconds));

	const FNetBreakerParams Params = MakeParams();
	FPredictsNetBreaker Breaker;
	double NowSeconds = Arm(Breaker, Params);
	for (int32 Index = 0; Index < 1000 && !Breaker.IsTripped(); ++Index)
	{
		NowSeconds += SampleSeconds;
		Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params);
	}
	if (!TestTrue(TEXT("continuous overload trips"), Breaker.IsTripped()))
	{
		return false;
	}
	TestTrue(TEXT("a tripped breaker takes no more samples"), Breaker.AddSample(MakeOverloadedSample(NowSeconds + SampleSeconds), Params) == ENetBreakerResult::Idle);

	Breaker.KeepWatching();
	TestEqual(TEXT("watching on after a logged trip empties the bucket"), Breaker.GetLevel(), 0.0);
	bool bTrippedAgain = false;
	for (int32 Index = 0; Index < 200 && !bTrippedAgain; ++Index)
	{
		NowSeconds += SampleSeconds;
		bTrippedAgain = IsTrip(Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params));
	}
	TestTrue(TEXT("a breaker that only logged trips again on lasting overload"), bTrippedAgain);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerOutagesTest, "Verse.Predicts.NetBreaker.RecoveredOutagesDrain",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerOutagesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;
	const FNetBreakerParams Params = MakeParams();

	auto TripsUnder = [&Params](double OutageSeconds, double PeriodSeconds, double TotalSeconds)
	{
		FPredictsNetBreaker Breaker;
		const double ArmedSeconds = Arm(Breaker, Params);
		for (double Elapsed = SampleSeconds; Elapsed <= TotalSeconds; Elapsed += SampleSeconds)
		{
			const bool bInOutage = FMath::Fmod(Elapsed, PeriodSeconds) < OutageSeconds;
			const double NowSeconds = ArmedSeconds + Elapsed;
			if (IsTrip(Breaker.AddSample(bInOutage ? MakeOverloadedSample(NowSeconds) : MakeHealthySample(NowSeconds), Params)))
			{
				return true;
			}
		}
		return false;
	};

	TestFalse(TEXT("one 15 s outage the connection recovers from doesn't trip"), TripsUnder(15.0, 600.0, 120.0));
	TestFalse(TEXT("6 s outages every 30 s for ten minutes don't trip"), TripsUnder(6.0, 30.0, 600.0));
	TestTrue(TEXT("overload half the time trips"), TripsUnder(5.0, 10.0, 120.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerNeedsAllSignalsTest, "Verse.Predicts.NetBreaker.NeedsEverySignal",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerNeedsAllSignalsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;
	const FNetBreakerParams Params = MakeParams();

	auto CountOverloaded = [this, &Params](const TCHAR* What, TFunctionRef<void(FNetBreakerSample&)> Shape)
	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = Arm(Breaker, Params);
		int32 NumCounted = 0;
		for (int32 Index = 0; Index < 200; ++Index)
		{
			NowSeconds += SampleSeconds;
			FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
			Shape(Sample);
			const ENetBreakerResult Result = Breaker.AddSample(Sample, Params);
			NumCounted += (Result == ENetBreakerResult::Overloaded || IsTrip(Result)) ? 1 : 0;
		}
		TestEqual(What, NumCounted, 0);
	};

	CountOverloaded(TEXT("random loss pins the rate at its floor, but without a queue it doesn't count"), [](FNetBreakerSample& Sample)
	{
		Sample.RoundTripSeconds = 0.06;
		Sample.FieldLagSeconds = 1.0;
	});
	CountOverloaded(TEXT("a queuing link doesn't count while the rate controller is still above its floor"), [](FNetBreakerSample& Sample)
	{
		Sample.SendBytesPerSecond = 2.0 * FloorBytesPerSecond;
	});
	CountOverloaded(TEXT("a congested link doesn't count while <predicts> keeps up"), [](FNetBreakerSample& Sample)
	{
		Sample.DefinitionsBacklogBytes = 32 * 1024;
		Sample.FieldLagSeconds = 0.1;
	});
	// With a 64 KB/s floor, a 100 KB backlog drains in 1.6 s.
	CountOverloaded(TEXT("a backlog that drains within MaxBacklogDrainSeconds doesn't count"), [](FNetBreakerSample& Sample)
	{
		Sample.DefinitionsBacklogBytes = 100 * 1024;
		Sample.MinSendBytesPerSecond = 64.0 * 1024.0;
		Sample.SendBytesPerSecond = 64.0 * 1024.0;
	});

	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = Arm(Breaker, Params);
		for (int32 Index = 0; Index < 4; ++Index)
		{
			NowSeconds += SampleSeconds;
			FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
			Sample.DefinitionsBacklogBytes = 0;
			Sample.FieldLagSeconds = 1.0;
			TestTrue(TEXT("old field frames on a queuing link at the floor rate count"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::Overloaded);
		}
	}

	CountOverloaded(TEXT("a round trip well above the lowest doesn't count when the rate controller finds the route uncongested"), [](FNetBreakerSample& Sample)
	{
		Sample.bHasCongestionVerdict = true;
		Sample.bCongested = false;
	});
	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = Arm(Breaker, Params);
		NowSeconds += SampleSeconds;
		FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
		Sample.RoundTripSeconds = 0.06;
		Sample.bHasCongestionVerdict = true;
		Sample.bCongested = true;
		TestTrue(TEXT("a route the rate controller finds congested counts, whatever the round trip"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::Overloaded);
	}

	// Without the rate controller's verdict: a route 300 ms longer, without loss, becomes the baseline; random loss on it later pins the rate at its floor without a queue.
	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = Arm(Breaker, Params);
		for (int32 Index = 0; Index < 60; ++Index)
		{
			NowSeconds += SampleSeconds;
			FNetBreakerSample Sample = MakeHealthySample(NowSeconds);
			Sample.RoundTripSeconds = 0.35;
			Breaker.AddSample(Sample, Params);
		}
		TestTrue(FString::Printf(TEXT("the baseline followed the longer route (%.2f s)"), Breaker.GetLowestRoundTripSeconds()), FMath::IsNearlyEqual(Breaker.GetLowestRoundTripSeconds(), 0.35));
		int32 NumCounted = 0;
		for (int32 Index = 0; Index < 240; ++Index)
		{
			NowSeconds += SampleSeconds;
			FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
			Sample.RoundTripSeconds = 0.36;
			Sample.PacketLossRatio = 0.2;
			const ENetBreakerResult Result = Breaker.AddSample(Sample, Params);
			NumCounted += (Result == ENetBreakerResult::Overloaded || IsTrip(Result)) ? 1 : 0;
		}
		TestEqual(TEXT("random loss after a route change doesn't count"), NumCounted, 0);
	}

	// A standing queue loses packets, so the baseline holds while it does.
	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = Arm(Breaker, Params);
		for (int32 Index = 0; Index < 120; ++Index)
		{
			NowSeconds += SampleSeconds;
			Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params);
		}
		TestTrue(FString::Printf(TEXT("the baseline didn't rise during a lossy queue (%.2f s)"), Breaker.GetLowestRoundTripSeconds()), FMath::IsNearlyEqual(Breaker.GetLowestRoundTripSeconds(), 0.05));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerJoinTest, "Verse.Predicts.NetBreaker.JoiningPlayerRewaits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerJoinTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;
	const FNetBreakerParams Params = MakeParams();
	FPredictsNetBreaker Breaker;
	double NowSeconds = Arm(Breaker, Params);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		NowSeconds += SampleSeconds;
		Breaker.AddSample(MakeOverloadedSample(NowSeconds), Params);
	}
	TestTrue(TEXT("the bucket filled before the join"), Breaker.GetLevel() > 0.0);

	// The joining player's own initial sync is the burst, so nothing counts until it drained and a new grace period passed.
	for (int32 Index = 0; Index < 40; ++Index)
	{
		NowSeconds += SampleSeconds;
		FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
		Sample.DefinitionsBacklogBytes = 14 * 1024 * 1024;
		Sample.bAllHadInitialSync = Index >= 20;
		TestTrue(TEXT("nothing counts during the joining player's sync"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::Idle);
	}
	TestEqual(TEXT("the join emptied the bucket"), Breaker.GetLevel(), 0.0);
	TestFalse(TEXT("the join didn't trip the connection"), Breaker.IsTripped());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerHardLimitTest, "Verse.Predicts.NetBreaker.BacklogLimitTripsAtOnce",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerHardLimitTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;
	const FNetBreakerParams Params = MakeParams();

	{
		FPredictsNetBreaker Breaker;
		FNetBreakerSample Sample = MakeHealthySample(0.0);
		Sample.DefinitionsBacklogBytes = Sample.DefinitionsMaxEnqueuedBytes;
		TestTrue(TEXT("the initial sync's own backlog never trips"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::Idle);
	}
	{
		FPredictsNetBreaker Breaker;
		Breaker.AddSample(MakeHealthySample(0.0), Params);
		FNetBreakerSample Sample = MakeHealthySample(SampleSeconds);
		Sample.DefinitionsBacklogBytes = Sample.DefinitionsMaxEnqueuedBytes * 3 / 4;
		TestTrue(TEXT("a backlog at the limit trips during the grace period"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::TrippedHardLimit);
	}
	{
		FPredictsNetBreaker Breaker;
		const double NowSeconds = Arm(Breaker, Params);
		FNetBreakerSample Sample = MakeHealthySample(NowSeconds + SampleSeconds);
		Sample.DefinitionsBacklogBytes = Sample.DefinitionsMaxEnqueuedBytes * 3 / 4;
		TestTrue(TEXT("a backlog at the limit trips without filling the bucket"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::TrippedHardLimit);
		TestTrue(TEXT("the breaker stays tripped"), Breaker.IsTripped());

		// A trip that only logged: the same backlog doesn't log again on every sample, only once it came back after dropping below the limit.
		Breaker.KeepWatching();
		Sample.NowSeconds += SampleSeconds;
		TestFalse(TEXT("a backlog still at the limit doesn't trip again after a logged trip"), IsTrip(Breaker.AddSample(Sample, Params)));
		FNetBreakerSample Drained = MakeHealthySample(Sample.NowSeconds + SampleSeconds);
		Breaker.AddSample(Drained, Params);
		Sample.NowSeconds = Drained.NowSeconds + SampleSeconds;
		TestTrue(TEXT("a backlog back at the limit after draining trips again"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::TrippedHardLimit);
	}
	{
		FPredictsNetBreaker Breaker;
		double NowSeconds = Arm(Breaker, Params) + SampleSeconds;
		FNetBreakerSample Sample = MakeOverloadedSample(NowSeconds);
		Sample.DefinitionsBacklogBytes = Sample.DefinitionsMaxEnqueuedBytes * 3 / 4;
		TestTrue(TEXT("an overloaded backlog at the limit trips at once"), Breaker.AddSample(Sample, Params) == ENetBreakerResult::TrippedHardLimit);
		Breaker.KeepWatching();

		ENetBreakerResult Result = ENetBreakerResult::Overloaded;
		for (int32 Step = 0; Step < 200 && Result == ENetBreakerResult::Overloaded; ++Step)
		{
			Sample.NowSeconds += SampleSeconds;
			Result = Breaker.AddSample(Sample, Params);
		}
		TestTrue(TEXT("the latched backlog's sustained overload trips the bucket"), Result == ENetBreakerResult::Tripped);
		Breaker.KeepWatching();
		Sample.NowSeconds += SampleSeconds;
		TestFalse(TEXT("a bucket trip doesn't release the latch of a backlog still at the limit"), IsTrip(Breaker.AddSample(Sample, Params)));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsNetBreakerRearmHealthTest, "Verse.Predicts.NetBreaker.RearmHealthFollowsTheLink",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsNetBreakerRearmHealthTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePredicts::Private;
	using namespace UE::VersePredicts::Private::NetBreakerTests;
	const FNetBreakerParams Params = MakeParams();
	FPredictsNetBreaker Breaker;
	const double ArmedSeconds = Arm(Breaker, Params);

	FNetRearmHealth Health;
	double NowSeconds = ArmedSeconds;
	auto Feed = [&Health, &NowSeconds, &Params](double Seconds, double RoundTripSeconds, double PacketLossRatio)
	{
		for (const double EndSeconds = NowSeconds + Seconds; NowSeconds < EndSeconds; NowSeconds += SampleSeconds)
		{
			Health.AddSample(NowSeconds, RoundTripSeconds, PacketLossRatio, /*bNetReady*/ true, Params);
		}
	};

	Health.Reset(Breaker.GetRoundTripBaseline());
	Feed(Params.RearmHealthySeconds * 0.5, 0.05, 0.0);
	TestFalse(TEXT("not healthy before it looked healthy for RearmHealthySeconds"), Health.IsHealthy(Params));
	Feed(Params.RearmHealthySeconds * 0.6, 0.05, 0.0);
	TestTrue(TEXT("healthy once it looked healthy for RearmHealthySeconds"), Health.IsHealthy(Params));

	// Routed 400 ms longer while cut off, without loss: the baseline follows within its window.
	Health.Reset(Breaker.GetRoundTripBaseline());
	Feed(Params.RoundTripWindowSeconds * 0.25, 0.45, 0.0);
	TestFalse(TEXT("a round trip well above the baseline isn't healthy at first"), Health.IsHealthy(Params));
	Feed(Params.RoundTripWindowSeconds + Params.RearmHealthySeconds + 1.0, 0.45, 0.0);
	TestTrue(FString::Printf(TEXT("a longer route looks healthy once the baseline followed it (%.2f s)"), Health.GetLowestRoundTripSeconds()), Health.IsHealthy(Params));

	// The same round trip with loss is a standing queue: the baseline holds and loss alone is unhealthy.
	Health.Reset(Breaker.GetRoundTripBaseline());
	Feed(Params.RoundTripWindowSeconds * 4.0, 0.45, 0.10);
	TestFalse(TEXT("a lossy standing queue never looks healthy"), Health.IsHealthy(Params));
	TestTrue(FString::Printf(TEXT("the baseline held during it (%.2f s)"), Health.GetLowestRoundTripSeconds()), FMath::IsNearlyEqual(Health.GetLowestRoundTripSeconds(), 0.05));

	// A brief bad moment only sets the score back.
	Health.Reset(Breaker.GetRoundTripBaseline());
	Feed(Params.RearmHealthySeconds - 2.0, 0.05, 0.0);
	Feed(1.0, 0.05, 0.2);
	Feed(3.0, 0.05, 0.0);
	TestFalse(TEXT("a second of loss takes two healthy seconds back"), Health.IsHealthy(Params));
	Feed(2.0, 0.05, 0.0);
	TestTrue(TEXT("healthy again after making up for it"), Health.IsHealthy(Params));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
