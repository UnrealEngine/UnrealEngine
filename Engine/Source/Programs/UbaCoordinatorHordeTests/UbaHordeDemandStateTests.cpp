// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"
#include "UbaHordeDemand.h"
#include <limits>
#include <string>
#include <vector>

namespace uba
{
	static const DemandReport Zero{ 0, 0, 0, 0 };
	static DemandReport Needed(u32 cores) { return DemandReport{ cores, 0, 0, cores }; }

	TEST_CASE("UbaCoordinatorHorde::Demand::ShouldSendDemand", "[UbaCoordinatorHorde]")
	{
		const DemandReport n100 = Needed(100);
		CHECK_FALSE(ShouldSendDemand(&Zero, 0, Zero));
		CHECK(ShouldSendDemand(&Zero, 0, n100));
		CHECK_FALSE(ShouldSendDemand(&n100, 0, Needed(109)));
		CHECK(ShouldSendDemand(&n100, 0, Needed(110)));
		CHECK(ShouldSendDemand(&n100, 0, Needed(90)));
		const DemandReport n30{ 30, 0, 0, 0 };
		CHECK(ShouldSendDemand(&n30, 0, DemandReport{ 33, 0, 0, 0 }));
		CHECK(ShouldSendDemand(&n100, 0, Zero));
		const DemandReport held16{ 0, 16, 0, 0 };
		CHECK(ShouldSendDemand(&held16, 0, Zero));
		CHECK_FALSE(ShouldSendDemand(&n100, 29.9, n100));
		CHECK(ShouldSendDemand(&n100, 30, n100));
		CHECK_FALSE(ShouldSendDemand(&Zero, 300, Zero));
		CHECK_FALSE(ShouldSendDemand(&Zero, 0, DemandReport{ 0, 0, 0, -1 }));
		CHECK(ShouldSendDemand(nullptr, 0, Zero));
		CHECK(ShouldSendDemand(nullptr, 0, n100));
	}

	struct DemandHarness
	{
		static constexpr double Period = 10;
		DemandState state;
		std::vector<DemandReport> sent;
		double now = 0;

		bool Report(const DemandReport& report, bool accepted = true)
		{
			if (!state.BeginReport(report, now, Period))
				return false;
			state.Complete(accepted);
			if (accepted)
				sent.push_back(report);
			now += Period;
			return true;
		}
		bool Finish(bool accepted = true)
		{
			state.Close();
			if (!state.BeginFinal(now))
				return false;
			state.Complete(accepted);
			if (accepted)
				sent.push_back(Zero);
			return true;
		}
	};

	TEST_CASE("UbaCoordinatorHorde::Demand::NeededIsCappedAtMaxCores", "[UbaCoordinatorHorde]")
	{
		CHECK(GetCoresNeeded(400, 100, 500, 5, 576) == 576);
		CHECK(GetCoresNeeded(0, 0, 30, 5, 576) == 30);
		CHECK(GetCoresNeeded(0xffffffffu, 0xffffffffu, 1e12, 5, 576) == 576); // No overflow on the way to the cap
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::NeededSurvivesWeightsBeyondAnyCount", "[UbaCoordinatorHorde]")
	{
		CHECK(GetCoresNeeded(0, 0, 1e30, 5, 576) == 576); // Past what a u64 holds
		CHECK(GetCoresNeeded(0, 0, std::numeric_limits<double>::infinity(), 5, 576) == 576);
		CHECK(GetCoresNeeded(8, 0, std::numeric_limits<double>::quiet_NaN(), 5, 576) == 8);
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::NeededIgnoresWorkBelowThreshold", "[UbaCoordinatorHorde]")
	{
		CHECK(GetCoresNeeded(16, 8, 4, 5, 576) == 24);
		CHECK(GetCoresNeeded(16, 8, 4, 0, 576) == 28);
		CHECK(GetCoresNeeded(16, 8, -10, 0, 576) == 24); // Starting helpers absorb more than is ready
		CHECK(GetCoresNeeded(16, 8, -3, -5, 576) == 24); // A negative threshold adds nothing for a negative weight
		CHECK(GetCoresNeeded(0, 0, 6.0000001, 5, 576) == 7); // Rounds up like Math.Ceiling, however small the excess
		CHECK(GetCoresNeeded(0, 0, 6.0, 5, 576) == 6);
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::NeededStopsAtHeldCoresAtWorkerLimit", "[UbaCoordinatorHorde]")
	{
		CHECK(GetCoresNeeded(16, 8, 100, 5, 576, true) == 24);
		CHECK(GetCoresNeeded(16, 8, 100, 5, 576, false) == 124);
		DemandInputs in;
		in.connectedCores = 16; in.startedCores = 16; in.hasWeights = true; in.readyWeight = 100; in.remainingWeight = 300; in.maxCores = 576; in.atWorkerLimit = true;
		CHECK(MakeDemandReport(in).needed == 16);
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::ReportsThenZeroOnFinish", "[UbaCoordinatorHorde]")
	{
		DemandHarness h;
		CHECK(h.Report({ 48, 32, 8, 300 }));
		CHECK_FALSE(h.Report({ 50, 32, 8, 290 }));
		CHECK(h.Finish());
		CHECK_FALSE(h.Finish());
		CHECK((h.sent.size() == 2 && h.sent[1].IsZero()));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::NothingSentOnFinishWithoutDemand", "[UbaCoordinatorHorde]")
	{
		DemandHarness h;
		CHECK_FALSE(h.Report(Zero));
		CHECK_FALSE(h.Finish());
		CHECK(h.sent.empty());
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::OnePerPeriod", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		CHECK(state.BeginReport(Needed(48), 0, 10));
		CHECK_FALSE(state.BeginReport(Needed(96), 1, 10));
		state.Complete(true);
		CHECK_FALSE(state.BeginReport(Needed(96), 9.9, 10));
		CHECK(state.BeginReport(Needed(96), 10, 10));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::UnknownOutcomeIsResentAndZeroedOnFinish", "[UbaCoordinatorHorde]")
	{
		DemandHarness h;
		CHECK(h.Report(Needed(48), false));
		CHECK(h.Report(Needed(48)));
		CHECK(h.Report(Zero, false));
		CHECK(h.Finish());
		CHECK(h.sent.size() == 2);
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::ReportNeverSentChangesNothing", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		CHECK(state.BeginReport(Needed(48), 0, 10));
		state.NotSent();
		CHECK(state.BeginReport(Needed(48), 1, 10)); // The period did not start
		state.NotSent();
		state.Close();
		CHECK_FALSE(state.BeginFinal(1));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::ReportThatNeverReturnsIsGivenUp", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		CHECK(state.BeginReport(Needed(48), 0, 10));
		CHECK_FALSE(state.GiveUpIfOverdue(10, 10));
		CHECK(state.GiveUpIfOverdue(10.1, 10));
		CHECK_FALSE(state.IsInFlight());
		CHECK(state.BeginReport(Needed(48), 10.1, 10));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::NothingSentAfterFinish", "[UbaCoordinatorHorde]")
	{
		DemandHarness h;
		CHECK(h.Report(Needed(48)));
		CHECK(h.Finish());
		h.now += 100;
		CHECK_FALSE(h.Report(Needed(64)));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::FinishWaitsForTheReportInFlightThenZeroes", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		std::vector<std::string> calls;
		const auto withLock = [](const auto& f) { f(); };
		REQUIRE(state.BeginReport(Needed(48), 0, 10));
		CHECK(FinishDemand(state, 1, withLock,
			[&]() { calls.push_back("wait"); return true; },
			[&]() { calls.push_back("zero"); return true; }));
		CHECK((calls == std::vector<std::string>{ "wait", "zero" }));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::FinishZeroesAReportStillRunning", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		bool zeroed = false;
		const auto withLock = [](const auto& f) { f(); };
		REQUIRE(state.BeginReport(Needed(48), 0, 10));
		CHECK(FinishDemand(state, 1, withLock, []() { return false; }, [&]() { zeroed = true; return true; }));
		CHECK(zeroed);
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::FinishSendsNothingWithoutDemand", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		const auto withLock = [](const auto& f) { f(); };
		CHECK(FinishDemand(state, 0, withLock, []() { return true; }, []() { FAIL("No zero owed"); return true; }));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::FailedFinalZeroIsReported", "[UbaCoordinatorHorde]")
	{
		DemandState state;
		const auto withLock = [](const auto& f) { f(); };
		REQUIRE(state.BeginReport(Needed(48), 0, 10));
		state.Complete(true);
		CHECK_FALSE(FinishDemand(state, 1, withLock, []() { return true; }, []() { return false; }));
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::RequestIdsStableAcrossRetries", "[UbaCoordinatorHorde]")
	{
		RequestIndexPool pool;
		u32 first = pool.Acquire();
		u32 second = pool.Acquire();
		CHECK((first == 0 && second == 1));
		pool.Release(first);
		CHECK(pool.Acquire() == first);
		CHECK(pool.Acquire() == 2);
		pool.Release(second);
		pool.Release(0);
		CHECK(pool.Acquire() == 0);
		CHECK(pool.Acquire() == 1);
	}

	// A coordinator newer than its host, which never calls UbaSetCoordinatorDemandWeights
	TEST_CASE("UbaCoordinatorHorde::Demand::OlderHostWithoutWeights", "[UbaCoordinatorHorde]")
	{
		DemandInputs in;
		in.connectedCores = 16;
		in.startedCores = 32;
		in.assignedCores = 8;
		in.targetCoreCount = 40;
		in.maxCores = 576;
		DemandReport report = MakeDemandReport(in);
		CHECK(report.needed == 40);
		CHECK((report.active == 16 && report.queued == 24));
		CHECK(report.remaining == -1);
		in.targetCoreCount = 1000;
		CHECK(MakeDemandReport(in).needed == 576);
	}

	TEST_CASE("UbaCoordinatorHorde::Demand::HostWithWeights", "[UbaCoordinatorHorde]")
	{
		DemandInputs in;
		in.connectedCores = 16;
		in.startedCores = 16;
		in.assignedCores = 8;
		in.hasWeights = true;
		in.readyWeight = 40.5f;
		in.remainingWeight = 300.2f;
		in.maxCores = 576;
		DemandReport report = MakeDemandReport(in);
		CHECK(report.needed == 16 + 8 + 33);
		CHECK(report.remaining == 301);
		in.readyWeight = 12;
		CHECK(MakeDemandReport(in).needed == 24);
		in.queueThreshold = 0;
		CHECK(MakeDemandReport(in).needed == 28);
		in.remainingWeight = 1e9f;
		CHECK(MakeDemandReport(in).remaining == 576);
	}
}
