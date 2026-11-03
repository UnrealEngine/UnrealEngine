// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "HolePunch/UnrealCanvasPunchSyncGroup.h"

namespace UE::UnrealCanvasBridge::Tests::SyncGroup
{
	using FGroup = FUnrealCanvasPunchSyncGroup;
	using EPhase = FUnrealCanvasPunchSyncGroup::EPhase;

	FGroup::FReport Ready(double Duration, double Offset = 0.0)
	{
		FGroup::FReport R;
		R.Client = 1;
		R.bReady = true;
		R.Duration = Duration;
		R.Offset = Offset;
		return R;
	}

	/** Every member reports parked on the clock it was given. */
	void ParkAll(FGroup& Group, const TArray<FGroup::FReport>& Base, const FGroup::FClock& Clock, double Now)
	{
		for (int32 Member = 0; Member < Base.Num(); ++Member)
		{
			FGroup::FReport R = Base[Member];
			R.Seq = Clock.Seq;
			R.bSettled = true;
			R.At = Now;
			Group.Report(Member, R);
		}
	}

	/** Every member reports it was asked to play and has moved `Ahead` past its frame. */
	void MoveAll(FGroup& Group, const TArray<FGroup::FReport>& Base, const FGroup::FClock& Clock, double Now, double Ahead)
	{
		for (int32 Member = 0; Member < Base.Num(); ++Member)
		{
			FGroup::FReport R = Base[Member];
			R.Seq = Clock.Seq;
			R.bAsked = true;
			R.bMoved = true;
			R.Ahead = Ahead;
			R.At = Now;
			Group.Report(Member, R);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchSyncGroupClock,
	"UnrealCanvas.HolePunch.SyncGroup.Clock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchSyncGroupClock::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasBridge::Tests::SyncGroup;
	const TArray<int32> Members = {0, 1, 2};
	const TArray<FGroup::FReport> Base = {Ready(20.0), Ready(12.0), Ready(31.0, 1.0)};

	FGroup Group(TEXT("test"));
	double Now = 100.0;

	// The barrier: play asked for, but one member is still opening.
	Group.Play();
	Group.Report(0, Base[0]);
	Group.Report(2, Base[2]);
	FGroup::FClock Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("playing is the request"), Group.IsPlaying());
	TestFalse(TEXT("not ready while a member opens"), Group.AreMembersReady());
	TestTrue(TEXT("held while a member opens"), Clock.Phase == EPhase::Held);
	TestEqual(TEXT("length over the ready members"), Group.GetLength(), 30.0);

	// All open, none parked yet: still held.
	Group.Report(1, Base[1]);
	Clock = Group.Advance(Now += 0.1, Members);
	TestTrue(TEXT("ready once all are open"), Group.AreMembersReady());
	TestTrue(TEXT("held until parked"), Clock.Phase == EPhase::Held);

	// All parked: starting, frozen until they move.
	ParkAll(Group, Base, Clock, Now);
	Clock = Group.Advance(Now += 0.05, Members);
	TestTrue(TEXT("starting once parked"), Clock.Phase == EPhase::Starting);
	Clock = Group.Advance(Now += 0.05, Members);
	TestEqual(TEXT("frozen while starting"), Clock.Time, 0.0);

	// They moved 40 ms past their frames: the clock takes up from there.
	MoveAll(Group, Base, Clock, Now, 0.04);
	Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("running once they move"), Clock.Phase == EPhase::Running);
	TestTrue(TEXT("takes up where they are"), FMath::IsNearlyEqual(Clock.Time, 0.04, 1e-9));
	Clock = Group.Advance(Now += 2.0, Members);
	TestTrue(TEXT("runs with wall time"), FMath::IsNearlyEqual(Clock.Time, 2.04, 1e-9));

	// Pause stops it where it is; a seek moves it and keeps the play state.
	Group.Pause(Now);
	Clock = Group.Advance(Now += 1.0, Members);
	TestTrue(TEXT("paused is held"), Clock.Phase == EPhase::Held);
	TestTrue(TEXT("paused where it was"), FMath::IsNearlyEqual(Clock.Time, 2.04, 1e-9));
	Group.Seek(7.5, Now);
	Clock = Group.Advance(Now, Members);
	TestEqual(TEXT("seek moves the clock"), Clock.Time, 7.5);
	TestFalse(TEXT("a seek keeps pause"), Group.IsPlaying());
	Group.Seek(99.0, Now);
	Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("a seek stays inside the length"), Clock.Time < Group.GetLength() && Clock.Time > 29.9);

	// Playing from 29.5 s: wraps at the length, held at 0 until all park again.
	Group.Seek(29.5, Now);
	Group.Play();
	Clock = Group.Advance(Now, Members);
	ParkAll(Group, Base, Clock, Now);
	Clock = Group.Advance(Now, Members);
	MoveAll(Group, Base, Clock, Now, 0.0);
	Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("running before the wrap"), Clock.Phase == EPhase::Running);
	const uint32 SeqBefore = Clock.Seq;
	Clock = Group.Advance(Now += 0.6, Members);
	TestEqual(TEXT("wraps to 0"), Clock.Time, 0.0);
	TestTrue(TEXT("held at the wrap"), Clock.Phase == EPhase::Held);
	TestTrue(TEXT("a wrap is a new park"), Clock.Seq != SeqBefore);
	TestTrue(TEXT("still playing after the wrap"), Group.IsPlaying());

	// A member that will never be ready is not waited for; one reopening holds the clock.
	ParkAll(Group, Base, Clock, Now);
	Clock = Group.Advance(Now, Members);
	MoveAll(Group, Base, Clock, Now, 0.0);
	Clock = Group.Advance(Now, Members);
	FGroup::FReport Reopening = Base[1];
	Reopening.bReady = false;
	Group.Report(1, Reopening);
	Clock = Group.Advance(Now += 0.5, Members);
	TestTrue(TEXT("a reopening member holds the clock"), Clock.Phase == EPhase::Held);
	FGroup::FReport Failed = Base[1];
	Failed.bReady = false;
	Failed.bFailed = true;
	Group.Report(1, Failed);
	Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("a failed member is not waited for"), Group.AreMembersReady());

	// A start where nobody moves gives up after the timeout and runs anyway.
	ParkAll(Group, {Base[0]}, Clock, Now);
	FGroup::FReport Parked2 = Base[2];
	Parked2.Seq = Clock.Seq;
	Parked2.bSettled = true;
	Group.Report(2, Parked2);
	Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("starting with the failed member left out"), Clock.Phase == EPhase::Starting);
	Clock = Group.Advance(Now += FGroup::StartTimeoutSeconds + 0.1, Members);
	TestTrue(TEXT("runs after the start timeout"), Clock.Phase == EPhase::Running);

	// A member that leaves the rect no longer counts.
	Clock = Group.Advance(Now, TArray<int32>{0});
	TestEqual(TEXT("length over the members named now"), Group.GetLength(), 20.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchSyncGroupRemountGap,
	"UnrealCanvas.HolePunch.SyncGroup.RemountGap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchSyncGroupRemountGap::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasBridge::Tests::SyncGroup;
	const TArray<int32> Members = {0, 1, 2};
	const TArray<FGroup::FReport> Base = {Ready(20.0), Ready(12.0), Ready(31.0)};

	// A running clock.
	FGroup Group(TEXT("gap"));
	double Now = 100.0;
	Group.Play();
	ParkAll(Group, Base, Group.Advance(Now, Members), Now);
	FGroup::FClock Clock = Group.Advance(Now, Members);
	MoveAll(Group, Base, Clock, Now, 0.0);
	Clock = Group.Advance(Now, Members);
	TestTrue(TEXT("running"), Clock.Phase == EPhase::Running);
	const uint32 Seq = Clock.Seq;

	// Every surface dropped for a few frames, polled meanwhile: nothing changes.
	for (int32 Tick = 0; Tick < 5; ++Tick)
	{
		Now += 0.04;
		const FGroup::FClock Peeked = Group.Peek(Now);
		const FGroup::FClock Gap = Group.Advance(Now, TArray<int32>());
		TestTrue(TEXT("a poll in the gap leaves it running"), Peeked.Phase == EPhase::Running && Gap.Phase == EPhase::Running);
		TestEqual(TEXT("a poll in the gap keeps its Seq"), Gap.Seq, Seq);
		TestTrue(TEXT("the clock goes on in the gap"), FMath::IsNearlyEqual(Gap.Time, Now - 100.0, 1e-9));
	}
	TestTrue(TEXT("the gap keeps readiness"), Group.AreMembersReady());
	TestEqual(TEXT("the gap keeps the length"), Group.GetLength(), 31.0);

	// Back: no hold, no re-park.
	Clock = Group.Advance(Now += 0.04, Members);
	TestTrue(TEXT("still running when the surfaces are back"), Clock.Phase == EPhase::Running);
	TestEqual(TEXT("same Seq when the surfaces are back"), Clock.Seq, Seq);

	// One surface dropped while the others tick: its last report stands for the gap.
	for (int32 Tick = 0; Tick < 5; ++Tick)
	{
		Now += 0.04;
		for (int32 Member = 0; Member < 2; ++Member)
		{
			FGroup::FReport R = Base[Member];
			R.Seq = Seq;
			R.At = Now;
			Group.Report(Member, R);
		}
		Clock = Group.Advance(Now, TArray<int32>{0, 1});
	}
	Clock = Group.Advance(Now += 0.04, Members);
	TestTrue(TEXT("a member back from a short drop does not hold the clock"), Clock.Phase == EPhase::Running && Clock.Seq == Seq);

	// Dropped for longer than ReportKeepSeconds, its report goes: back, it holds the
	// clock until its tier reports again.
	for (double T = 0.0; T < FGroup::ReportKeepSeconds + 0.5; T += 0.25)
	{
		Now += 0.25;
		for (int32 Member = 0; Member < 2; ++Member)
		{
			FGroup::FReport R = Base[Member];
			R.Seq = Seq;
			R.At = Now;
			Group.Report(Member, R);
		}
		Group.Advance(Now, TArray<int32>{0, 1});
	}
	Clock = Group.Advance(Now += 0.04, Members);
	TestTrue(TEXT("a member gone for long waits to report again"), Clock.Phase == EPhase::Held);

	// A pause with the wrap still to come stops at 0, where Advance would have wrapped.
	FGroup Wrapping(TEXT("wrap"));
	Now = 200.0;
	Wrapping.Play();
	ParkAll(Wrapping, Base, Wrapping.Advance(Now, Members), Now);
	Clock = Wrapping.Advance(Now, Members);
	MoveAll(Wrapping, Base, Clock, Now, 0.0);
	Wrapping.Advance(Now, Members);
	Wrapping.Seek(30.9, Now);
	ParkAll(Wrapping, Base, Wrapping.Advance(Now, Members), Now);
	Clock = Wrapping.Advance(Now, Members);
	MoveAll(Wrapping, Base, Clock, Now, 0.0);
	Wrapping.Advance(Now, Members);
	TestTrue(TEXT("past the length before anyone ran it, a peek reads 0"), Wrapping.Peek(Now + 0.5).Time == 0.0);
	Wrapping.Pause(Now + 0.5);
	TestEqual(TEXT("a pause there stops at 0"), Wrapping.Peek(Now + 0.5).Time, 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchSyncGroupTrimRate,
	"UnrealCanvas.HolePunch.SyncGroup.TrimRate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchSyncGroupTrimRate::RunTest(const FString& Parameters)
{
	using FGroup = FUnrealCanvasPunchSyncGroup;
	const double Frame = 1.0 / 30.0;
	const float Fast = 1.0f + FGroup::TrimRateStep;
	const float Slow = 1.0f - FGroup::TrimRateStep;
	TestEqual(TEXT("under a frame: left at 1x"), FGroup::NextTrimRate(1.0f, 0.9 * Frame, Frame), 1.0f);
	TestEqual(TEXT("behind by more than a frame: faster"), FGroup::NextTrimRate(1.0f, 1.2 * Frame, Frame), Fast);
	TestEqual(TEXT("ahead by more than a frame: slower"), FGroup::NextTrimRate(1.0f, -1.2 * Frame, Frame), Slow);
	TestEqual(TEXT("still behind: stays faster"), FGroup::NextTrimRate(Fast, 0.7 * Frame, Frame), Fast);
	TestEqual(TEXT("within half a frame: back to 1x"), FGroup::NextTrimRate(Fast, 0.4 * Frame, Frame), 1.0f);
	TestEqual(TEXT("crossed over: back to 1x"), FGroup::NextTrimRate(Fast, -0.7 * Frame, Frame), 1.0f);
	TestEqual(TEXT("crossed over the other way: back to 1x"), FGroup::NextTrimRate(Slow, 0.7 * Frame, Frame), 1.0f);
	TestEqual(TEXT("no frame rate: left at 1x"), FGroup::NextTrimRate(1.0f, 1.0, 0.0), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchSyncGroupLeadIn,
	"UnrealCanvas.HolePunch.SyncGroup.LeadIn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchSyncGroupLeadIn::RunTest(const FString& Parameters)
{
	using FLeadIn = FUnrealCanvasPunchLeadIn;
	auto RunReadings = [](FLeadIn& LeadIn, uint32 Seq, double Behind)
	{
		bool bLearned = false;
		for (double Since = 0.0; Since <= FLeadIn::SampleUntilSeconds + 0.1; Since += 1.0 / 30.0)
		{
			bLearned |= LeadIn.Sample(Seq, Since, Behind);
		}
		return bLearned;
	};

	// A lead-in that ran into its time, 20 ms late: learns half of it.
	FLeadIn LeadIn;
	TestEqual(TEXT("starts at the initial lead"), LeadIn.GetSeconds(), FLeadIn::InitialSeconds);
	LeadIn.Begin(5);
	TestTrue(TEXT("a measured lead-in learns"), RunReadings(LeadIn, 5, 0.02));
	TestTrue(TEXT("by half the error"), FMath::IsNearlyEqual(LeadIn.GetSeconds(), FLeadIn::InitialSeconds + FLeadIn::LearnRate * 0.02, 1e-9));
	TestFalse(TEXT("once per lead-in"), LeadIn.IsMeasuring());
	const double Learned = LeadIn.GetSeconds();

	// Paused, sought or wrapped mid lead-in: the readings of the next start, under
	// another Seq, are not this lead-in's.
	LeadIn.Begin(7);
	TestFalse(TEXT("readings after a hold do not learn"), RunReadings(LeadIn, 9, 0.2));
	TestEqual(TEXT("the lead is unchanged by them"), LeadIn.GetSeconds(), Learned);
	TestFalse(TEXT("and the measurement is gone"), LeadIn.IsMeasuring());
	TestFalse(TEXT("nor do later readings under the old Seq"), RunReadings(LeadIn, 7, 0.2));
	TestEqual(TEXT("still unchanged"), LeadIn.GetSeconds(), Learned);

	// Cancelled by the member (a seek, a pause, a reopen): nothing learned.
	LeadIn.Begin(11);
	LeadIn.Sample(11, 0.2, 0.1);
	LeadIn.Cancel();
	TestFalse(TEXT("a cancelled lead-in does not learn"), RunReadings(LeadIn, 11, 0.1));
	TestEqual(TEXT("unchanged after a cancel"), LeadIn.GetSeconds(), Learned);

	// An ordinary start, never begun as a lead-in: nothing learned.
	TestFalse(TEXT("an ordinary start does not learn"), RunReadings(LeadIn, 12, 0.1));
	TestEqual(TEXT("unchanged by an ordinary start"), LeadIn.GetSeconds(), Learned);

	// Readings only from the first frames on, and the lead stays within bounds.
	FLeadIn Early;
	Early.Begin(1);
	Early.Sample(1, 0.05, 1.0);
	TestTrue(TEXT("readings before SampleFromSeconds are left out"), Early.Sample(1, FLeadIn::SampleUntilSeconds, 0.0));
	TestEqual(TEXT("so they do not count"), Early.GetSeconds(), FLeadIn::InitialSeconds);
	FLeadIn Late;
	for (int32 Start = 0; Start < 20; ++Start)
	{
		Late.Begin(Start);
		RunReadings(Late, Start, 1.0);
	}
	TestEqual(TEXT("at most MaxSeconds"), Late.GetSeconds(), FLeadIn::MaxSeconds);
	FLeadIn TooEarly;
	TooEarly.Begin(1);
	RunReadings(TooEarly, 1, -1.0);
	TestEqual(TEXT("never below 0"), TooEarly.GetSeconds(), 0.0);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
