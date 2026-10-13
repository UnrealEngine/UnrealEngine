// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaCoordinator.h"
#include "UbaTest.h"
#include <limits>

UBA_DEFINE_TEST_GROUP(Coordinator, 141)

namespace uba
{
	UBA_TEST(Coordinator, ShouldSendDemand)
	{
		// (coresNeeded, sentCoresNeeded, sentAnyDemand, sentDemandIsZero, demandMayBeHeld, lastDemandUncertain, secondsSinceSent, demandIsZero)
		CHECK_TRUE(ShouldSendDemand(100, 0, false, false, false, false, 0, false)); // First non-zero demand
		CHECK_TRUE(!ShouldSendDemand(0, 0, false, false, false, false, 0, true)); // Nothing to report yet
		CHECK_TRUE(!ShouldSendDemand(109, 100, true, false, true, false, 0, false)); // Under 10%
		CHECK_TRUE(ShouldSendDemand(110, 100, true, false, true, false, 0, false)); // 10% up
		CHECK_TRUE(ShouldSendDemand(90, 100, true, false, true, false, 0, false)); // 10% down
		CHECK_TRUE(ShouldSendDemand(0, 100, true, false, true, false, 0, true)); // Drop to zero
		CHECK_TRUE(ShouldSendDemand(2, 1, true, false, true, false, 0, false)); // Small counts still change by 10%
		CHECK_TRUE(!ShouldSendDemand(100, 100, true, false, true, false, 29.9, false)); // Before heartbeat
		CHECK_TRUE(ShouldSendDemand(100, 100, true, false, true, false, 30, false)); // Heartbeat
		CHECK_TRUE(ShouldSendDemand(0, 0, true, false, true, false, 30, false)); // Heartbeat while helpers or remaining work are outstanding
		CHECK_TRUE(!ShouldSendDemand(0, 0, true, true, false, false, 300, true)); // No heartbeat once an all-zero report was accepted
		CHECK_TRUE(ShouldSendDemand(0, 0, true, false, true, false, 0, true)); // Zero after a report with no cores needed but helpers held or work remaining
		CHECK_TRUE(ShouldSendDemand(0, 0, true, true, false, false, 0, false)); // Non-zero again after an all-zero report
		CHECK_TRUE(ShouldSendDemand(0, 0, false, false, true, false, 0, true)); // Zero after a first report whose outcome is unknown
		CHECK_TRUE(ShouldSendDemand(0, 0, true, true, true, true, 0, true)); // Zero again when a non-zero report after an accepted zero is unconfirmed
		CHECK_TRUE(ShouldSendDemand(48, 0, false, false, true, false, 0, false)); // Non-zero again until one is accepted
		CHECK_TRUE(ShouldSendDemand(100, 100, true, false, true, false, 10, false, 10)); // Configurable heartbeat
		CHECK_TRUE(ShouldSendDemand(48, 48, true, false, true, true, 0, false)); // The same demand again after a report whose outcome is unknown
		CHECK_TRUE(!ShouldSendDemand(0, 0, true, true, true, false, 29, true)); // No zero again once one was accepted, before the heartbeat
		CHECK_TRUE(ShouldSendDemand(0, 0, true, true, true, false, 30, true)); // Zero again on the heartbeat while a late non-zero write may be held
		return true;
	}

	// The cases below mirror UnrealBuildTool.Tests/UBAHordeSessionDemandTests.cs so both clients report alike.
	// A sent report is one BeginReport/BeginFinal approved and Complete(true) confirmed.
	struct DemandHarness
	{
		DemandState state;
		Vector<DemandReport> sent;
		double now = 0;

		bool Report(const DemandReport& report, bool accepted = true)
		{
			if (!state.BeginReport(report, now))
				return false;
			state.Complete(accepted);
			if (accepted)
				sent.push_back(report);
			return true;
		}
		bool Finish(bool accepted = true)
		{
			state.Close();
			if (!state.BeginFinal(now))
				return false;
			state.Complete(accepted);
			if (accepted)
				sent.push_back(DemandReport{ 0, 0, 0, 0 });
			return true;
		}
	};

	UBA_TEST(Coordinator, NeededIsCappedAtMaxCores)
	{
		CHECK_TRUE(GetCoresNeeded(400, 100, 500, 5, 576) == 576);
		CHECK_TRUE(GetCoresNeeded(0, 0, 30, 5, 576) == 30);
		CHECK_TRUE(GetCoresNeeded(0xffffffffu, 0xffffffffu, 1e12, 5, 576) == 576); // No overflow on the way to the cap
		return true;
	}

	UBA_TEST(Coordinator, NeededSurvivesWeightsBeyondAnyCount)
	{
		CHECK_TRUE(GetCoresNeeded(0, 0, 1e30, 5, 576) == 576); // Past what a u64 holds
		CHECK_TRUE(GetCoresNeeded(0, 0, std::numeric_limits<double>::infinity(), 5, 576) == 576);
		CHECK_TRUE(GetCoresNeeded(8, 0, std::numeric_limits<double>::quiet_NaN(), 5, 576) == 8);
		return true;
	}

	UBA_TEST(Coordinator, NeededIgnoresWorkBelowThreshold)
	{
		CHECK_TRUE(GetCoresNeeded(16, 8, 4, 5, 576) == 24);
		CHECK_TRUE(GetCoresNeeded(16, 8, 4, 0, 576) == 28);
		CHECK_TRUE(GetCoresNeeded(16, 8, -10, 0, 576) == 24); // Starting helpers absorb more than is ready
		CHECK_TRUE(GetCoresNeeded(16, 8, -3, -5, 576) == 24); // A negative threshold adds nothing for a negative weight
		CHECK_TRUE(GetCoresNeeded(0, 0, 6.0000001, 5, 576) == 7); // Rounds up like Math.Ceiling, however small the excess
		CHECK_TRUE(GetCoresNeeded(0, 0, 6.0, 5, 576) == 6);
		return true;
	}

	UBA_TEST(Coordinator, NeededStopsAtHeldCoresAtWorkerLimit)
	{
		CHECK_TRUE(GetCoresNeeded(16, 8, 100, 5, 576, true) == 24); // No more helpers will be asked for the backlog
		CHECK_TRUE(GetCoresNeeded(16, 8, 100, 5, 576, false) == 124);
		DemandInputs in;
		in.connectedCores = 16; in.startedCores = 16; in.hasWeights = true; in.readyWeight = 100; in.remainingWeight = 300; in.maxCores = 576; in.atWorkerLimit = true;
		CHECK_TRUE(MakeDemandReport(in).needed == 16);
		return true;
	}

	UBA_TEST(Coordinator, ReportWithNoCoresNeededStillReachesZero)
	{
		const DemandReport before[] = { { 0, 16, 0, 0 }, { 0, 0, 8, 0 }, { 0, 0, 0, 400 } }; // Helpers held, helpers starting, work remaining
		for (const DemandReport& report : before)
		{
			DemandHarness h;
			CHECK_TRUE(h.Report(report));
			CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // Everything released, long before the session ends
			CHECK_TRUE(!h.Finish()); // Nothing more on finish
			CHECK_TRUE(h.sent.size() == 2 && h.sent[1].IsZero());
		}
		return true;
	}

	UBA_TEST(Coordinator, ReportsAllKeysThenZeroOnFinish)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 32, 8, 300 }));
		CHECK_TRUE(!h.Report({ 50, 32, 8, 290 })); // Under 10%, not sent
		CHECK_TRUE(h.Finish());
		CHECK_TRUE(h.sent.size() == 2 && h.sent[1].IsZero());

		Vector<TString> keys;
		ForEachDemandResource(h.sent[0], [&](const tchar* name, u32) { keys.push_back(name); });
		CHECK_TRUE(keys.size() == 4 && keys[0] == TC("LogicalCores") && keys[1] == TC("LogicalCoresActive") && keys[2] == TC("LogicalCoresQueued") && keys[3] == TC("LogicalCoresRemaining"));
		return true;
	}

	UBA_TEST(Coordinator, RemainingOmittedWhenUnknown)
	{
		u32 count = 0;
		bool hasRemaining = false;
		ForEachDemandResource(DemandReport{ 48, 32, 8, -1 }, [&](const tchar* name, u32) { ++count; hasRemaining |= TStrcmp(name, TC("LogicalCoresRemaining")) == 0; });
		CHECK_TRUE(count == 3 && !hasRemaining); // A host too old to report remaining work
		return true;
	}

	UBA_TEST(Coordinator, RemainingWorkAloneKeepsReporting)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 32, 32, 0, 400 }));
		CHECK_TRUE(h.Report({ 0, 0, 0, 400 })); // Released its helpers between stages, but work is still coming
		CHECK_TRUE(h.Finish()); // Still zeroed on finish, since the last report expected more work
		CHECK_TRUE(h.sent.size() == 3);
		return true;
	}

	UBA_TEST(Coordinator, ZeroNotRepeatedOnFinish)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 }));
		CHECK_TRUE(!h.Finish());
		CHECK_TRUE(h.sent.size() == 2);
		return true;
	}

	UBA_TEST(Coordinator, HeldHelpersStillZeroedOnFinish)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Report({ 0, 16, 0, 0 })); // Needed drops to zero while a helper is still held
		CHECK_TRUE(h.Finish());
		CHECK_TRUE(h.sent.size() == 3 && h.sent[2].IsZero());
		return true;
	}

	UBA_TEST(Coordinator, NothingSentOnFinishWithoutDemand)
	{
		DemandHarness h;
		CHECK_TRUE(!h.Finish());
		CHECK_TRUE(h.sent.empty());
		return true;
	}

	UBA_TEST(Coordinator, NothingSentAfterFinish)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Finish());
		CHECK_TRUE(!h.Report({ 64, 0, 0, 64 })); // An update that raced the stop
		CHECK_TRUE(h.sent.size() == 2);
		return true;
	}

	UBA_TEST(Coordinator, OverlappingReportIsSkipped)
	{
		DemandState state;
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 0));
		CHECK_TRUE(!state.BeginReport({ 96, 0, 0, 96 }, 1)); // Still in flight; skipped, not queued
		state.Complete(true);
		CHECK_TRUE(state.BeginReport({ 96, 0, 0, 96 }, 2));
		state.Complete(true);
		return true;
	}

	UBA_TEST(Coordinator, ReportThatNeverReturnsIsGivenUp)
	{
		DemandState state;
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 0));
		CHECK_TRUE(!state.GiveUpIfOverdue(10, 10)); // Not yet
		CHECK_TRUE(!state.BeginReport({ 96, 0, 0, 96 }, 10));
		CHECK_TRUE(state.GiveUpIfOverdue(10.5, 10));
		CHECK_TRUE(!state.GiveUpIfOverdue(11, 10)); // Nothing left in flight
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 11)); // Sent again although unchanged, since whether the first landed is unknown
		state.Complete(true);
		state.Close();
		CHECK_TRUE(state.BeginFinal(12));
		return true;
	}

	UBA_TEST(Coordinator, ReportThatWasNeverSentLeavesNothingToZero)
	{
		DemandState state;
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 0));
		state.NotSent(); // No request could be made
		state.Close();
		CHECK_TRUE(!state.BeginFinal(1)); // The server never saw demand from this session
		return true;
	}

	UBA_TEST(Coordinator, UnsentReportKeepsEarlierDemandHeld)
	{
		DemandState state;
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 0));
		state.Complete(true);
		CHECK_TRUE(state.BeginReport({ 96, 0, 0, 96 }, 1));
		state.NotSent();
		CHECK_TRUE(state.BeginReport({ 96, 0, 0, 96 }, 2)); // Still owed
		state.NotSent();
		state.Close();
		CHECK_TRUE(state.BeginFinal(3)); // The accepted 48 is still zeroed
		return true;
	}

	UBA_TEST(Coordinator, FinalZeroWaitsForReportInFlight)
	{
		DemandState state;
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 0));
		state.Close();
		CHECK_TRUE(!state.BeginFinal(1)); // The report in flight has to land first
		state.Complete(true);
		CHECK_TRUE(state.BeginFinal(2));
		state.Complete(true);
		CHECK_TRUE(!state.BeginFinal(3));
		return true;
	}

	UBA_TEST(Coordinator, UnconfirmedReportStillZeroedOnFinish)
	{
		DemandState state;
		CHECK_TRUE(state.BeginReport({ 48, 0, 0, 48 }, 0));
		state.Close();
		state.Complete(false); // The wait timed out: not accepted, but it may still land
		CHECK_TRUE(state.BeginFinal(1));
		return true;
	}

	UBA_TEST(Coordinator, FirstReportWithLostResponseStillZeroedOnFinish)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false)); // Stored by the server, but the response was lost
		CHECK_TRUE(h.Finish()); // Zeroed, since it may have landed
		return true;
	}

	UBA_TEST(Coordinator, ZeroAfterUnconfirmedReportIsSentAtOnce)
	{
		DemandHarness h;
		h.state.SetServerOrdersReports(true); // So nothing can overtake the accepted zero
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false)); // Stored by the server, but the response was lost
		h.now = 5; // After the retry wait, not the heartbeat
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // The work is gone, long before shutdown
		CHECK_TRUE(!h.Finish()); // An accepted zero: nothing owed
		return true;
	}

	UBA_TEST(Coordinator, DemandAfterAnUnconfirmedZeroIsSent)
	{
		DemandHarness h;
		h.state.SetServerOrdersReports(true);
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 }, false)); // Stored, but the response was lost
		h.now = 5;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 })); // Same as the last accepted report, but the server now holds zero
		return true;
	}

	UBA_TEST(Coordinator, OlderServerIsZeroedAgainOnTheHeartbeat)
	{
		DemandHarness h; // The server does not order reports
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false)); // Given up on, but the server may still write it
		h.now = 5;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 }));
		h.now = 34;
		CHECK_TRUE(!h.Report({ 0, 0, 0, 0 }));
		h.now = 35;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // Again, after any late write of the 48
		h.now = 65;
		CHECK_TRUE(!h.Report({ 0, 0, 0, 0 })); // Nothing could overtake that one
		CHECK_TRUE(!h.Finish());
		return true;
	}

	UBA_TEST(Coordinator, OrderingServerNeedsNoHeartbeatZero)
	{
		DemandHarness h;
		h.state.SetServerOrdersReports(true);
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false));
		h.now = 5;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 }));
		h.now = 35;
		CHECK_TRUE(!h.Report({ 0, 0, 0, 0 })); // The server ignores the late write, so nothing to repeat
		CHECK_TRUE(!h.Finish());
		return true;
	}

	UBA_TEST(Coordinator, UnconfirmedZeroIsRetried)
	{
		DemandHarness h;
		h.state.SetServerOrdersReports(true); // So nothing can overtake the accepted retry
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 }, false));
		h.now = 5;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // Still owed, so it goes again after the retry wait
		CHECK_TRUE(!h.Finish());
		return true;
	}

	UBA_TEST(Coordinator, UnconfirmedZeroIsSentAgainOnFinish)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 }, false)); // May or may not have landed
		CHECK_TRUE(h.Finish()); // Only an accepted zero lets the final zero be skipped
		return true;
	}

	// Shutdown as the coordinator runs it, with the waits and the HTTP calls stood in for
	struct FinishHarness
	{
		DemandState state;
		u32 zerosSent = 0;
		Vector<bool> zeroResults; // What the server answers to each zero, in turn
		DemandWait inFlightResult = DemandWait::Accepted;
		bool waitedForInFlight = false;

		bool Finish()
		{
			return FinishDemand(state, 10, [](const auto& f) { f(); },
				[&]() { waitedForInFlight = true; return inFlightResult; },
				[&]() { bool accepted = zerosSent < zeroResults.size() ? zeroResults[zerosSent] : true; ++zerosSent; return accepted; });
		}
	};

	UBA_TEST(Coordinator, FinishWaitsThenZeroes)
	{
		FinishHarness h;
		CHECK_TRUE(h.state.BeginReport({ 48, 0, 0, 48 }, 0)); // Still in flight at shutdown
		CHECK_TRUE(h.Finish());
		CHECK_TRUE(h.waitedForInFlight && h.zerosSent == 1);
		return true;
	}

	UBA_TEST(Coordinator, FinishZeroesWhenTheWaitRunsOut)
	{
		FinishHarness h;
		h.inFlightResult = DemandWait::NotAccepted;
		CHECK_TRUE(h.state.BeginReport({ 48, 0, 0, 48 }, 1));
		h.state.Complete(true);
		CHECK_TRUE(h.state.BeginReport({ 0, 0, 0, 0 }, 2)); // Never confirmed
		CHECK_TRUE(h.Finish());
		CHECK_TRUE(h.zerosSent == 1); // Not skipped as if the unconfirmed zero had landed
		return true;
	}

	UBA_TEST(Coordinator, FinishRetriesOnceThenReports)
	{
		FinishHarness h;
		h.zeroResults = { false, false };
		CHECK_TRUE(h.state.BeginReport({ 48, 0, 0, 48 }, 0));
		h.state.Complete(true);
		CHECK_TRUE(!h.Finish()); // Reported as not zeroed
		CHECK_TRUE(h.zerosSent == 2);

		FinishHarness retried;
		retried.zeroResults = { false, true };
		CHECK_TRUE(retried.state.BeginReport({ 48, 0, 0, 48 }, 0));
		retried.state.Complete(true);
		CHECK_TRUE(retried.Finish());
		CHECK_TRUE(retried.zerosSent == 2);
		return true;
	}

	UBA_TEST(Coordinator, FinishSendsNothingWithoutDemand)
	{
		FinishHarness h;
		CHECK_TRUE(h.Finish());
		CHECK_TRUE(!h.waitedForInFlight && h.zerosSent == 0);

		FinishHarness zeroed;
		CHECK_TRUE(zeroed.state.BeginReport({ 48, 0, 0, 48 }, 0));
		zeroed.state.Complete(true);
		CHECK_TRUE(zeroed.state.BeginReport({ 0, 0, 0, 0 }, 1));
		zeroed.state.Complete(true);
		CHECK_TRUE(zeroed.Finish());
		CHECK_TRUE(zeroed.zerosSent == 0); // An accepted zero already
		return true;
	}

	UBA_TEST(Coordinator, FinishSendsNoZeroWhileAReportIsStillRunning)
	{
		FinishHarness h;
		h.inFlightResult = DemandWait::StillRunning; // Not finished even after being cancelled
		CHECK_TRUE(h.state.BeginReport({ 48, 0, 0, 48 }, 0));
		CHECK_TRUE(!h.Finish()); // Reported as not zeroed
		CHECK_TRUE(h.zerosSent == 0); // A server without sequence numbers would keep whichever lands last
		return true;
	}

	UBA_TEST(Coordinator, FinishReportsAZeroThatALateWriteMayOvertake)
	{
		FinishHarness h;
		CHECK_TRUE(h.state.BeginReport({ 48, 0, 0, 48 }, 0));
		CHECK_TRUE(h.state.GiveUpIfOverdue(11, 10)); // Its request may still be running
		CHECK_TRUE(!h.Finish()); // The zero was accepted, but a server without sequence numbers may still take the earlier report after it
		CHECK_TRUE(h.zerosSent == 1); // Not sent again: the late write can land after any zero
		return true;
	}

	UBA_TEST(Coordinator, FinishZeroesAnOrderingServerWhileAReportIsStillRunning)
	{
		FinishHarness h;
		h.state.SetServerOrdersReports(true);
		h.inFlightResult = DemandWait::StillRunning;
		CHECK_TRUE(h.state.BeginReport({ 48, 0, 0, 48 }, 0));
		CHECK_TRUE(h.Finish()); // The server ignores the stalled report if it lands after the zero
		CHECK_TRUE(h.zerosSent == 1);
		return true;
	}

	UBA_TEST(Coordinator, FailedReportIsResent)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false)); // Horde did not accept it
		h.now = 5;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 })); // Not recorded as sent, so the same demand goes again
		CHECK_TRUE(h.sent.size() == 1);
		return true;
	}

	UBA_TEST(Coordinator, FailingServerIsRetriedWithBackoff)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false));
		h.now = 4.9;
		CHECK_TRUE(!h.Report({ 48, 0, 0, 48 }));
		h.now = 5;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false));
		h.now = 14.9;
		CHECK_TRUE(!h.Report({ 48, 0, 0, 48 })); // Twice as long after a second failure in a row
		h.now = 15;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false));
		h.now = 35;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false));
		h.now = 65;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false)); // Capped at 30 s
		h.now = 95;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		h.now = 96;
		CHECK_TRUE(h.Report({ 96, 0, 0, 96 })); // No wait once one is accepted
		return true;
	}

	UBA_TEST(Coordinator, LateWriteOutlivesAZeroItMayOvertake)
	{
		DemandHarness h; // The server does not order reports
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }, false)); // Given up on, but the server may still write it
		h.now = 5;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // May be overtaken
		h.now = 6;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		h.now = 7;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // Still within reach of the late write, so the server may still hold demand
		CHECK_TRUE(h.state.MayBeHeld());
		h.now = 37;
		CHECK_TRUE(h.Report({ 0, 0, 0, 0 })); // The heartbeat zero, beyond reach of the late write
		CHECK_TRUE(!h.state.MayBeHeld());
		CHECK_TRUE(!h.Finish());
		return true;
	}

	UBA_TEST(Coordinator, FailedFinalZeroIsDetected)
	{
		DemandHarness h;
		CHECK_TRUE(h.Report({ 48, 0, 0, 48 }));
		CHECK_TRUE(h.Finish(false)); // Not accepted
		CHECK_TRUE(h.Finish()); // Still owed, so it can be retried
		CHECK_TRUE(!h.Finish()); // Accepted: nothing more
		CHECK_TRUE(h.sent.size() == 2);
		return true;
	}

	UBA_TEST(Coordinator, RequestIdsStableAcrossRetries)
	{
		RequestIndexPool pool;
		u32 first = pool.Acquire();
		u32 second = pool.Acquire();
		CHECK_TRUE(first == 0 && second == 1);
		pool.Release(first); // Not served
		CHECK_TRUE(pool.Acquire() == first); // The retry asks under the same id
		CHECK_TRUE(pool.Acquire() == 2); // Served ids are never handed out again
		pool.Release(second);
		pool.Release(0);
		CHECK_TRUE(pool.Acquire() == 0); // Lowest first
		CHECK_TRUE(pool.Acquire() == 1);
		return true;
	}

	// A coordinator newer than its host: the host never calls UbaSetCoordinatorDemandWeights
	UBA_TEST(Coordinator, OlderHostWithoutWeights)
	{
		DemandInputs in;
		in.connectedCores = 16;
		in.startedCores = 32;
		in.assignedCores = 8;
		in.targetCoreCount = 40;
		in.maxCores = 576;
		DemandReport report = MakeDemandReport(in);
		CHECK_TRUE(report.needed == 40); // The host's own request count
		CHECK_TRUE(report.active == 16 && report.queued == 24); // Started but not connected still counts as queued
		CHECK_TRUE(report.remaining == -1); // Unknown, so the key is left out
		in.targetCoreCount = 1000;
		CHECK_TRUE(MakeDemandReport(in).needed == 576);
		return true;
	}

	UBA_TEST(Coordinator, HostWithWeights)
	{
		DemandInputs in;
		in.connectedCores = 16;
		in.startedCores = 16;
		in.assignedCores = 8;
		in.hasWeights = true;
		in.readyWeight = 40.5f; // 32.5 beyond the 8 cores still on their way
		in.remainingWeight = 300.2f;
		in.maxCores = 576;
		DemandReport report = MakeDemandReport(in);
		CHECK_TRUE(report.needed == 16 + 8 + 33);
		CHECK_TRUE(report.remaining == 301);
		in.readyWeight = 12; // 4 beyond, under the threshold of 5
		CHECK_TRUE(MakeDemandReport(in).needed == 24);
		in.queueThreshold = 0; // Force remote
		CHECK_TRUE(MakeDemandReport(in).needed == 28);
		in.remainingWeight = 1e9f;
		CHECK_TRUE(MakeDemandReport(in).remaining == 576);
		return true;
	}
}
