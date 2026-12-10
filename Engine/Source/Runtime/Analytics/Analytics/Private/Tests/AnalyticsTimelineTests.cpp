// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "AnalyticsTimeline.h"
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

namespace AnalyticsTimelineTestClock
{
	// Fake clock, so interval maths is exact rather than racing FPlatformTime.
	static double NowSeconds = 0.0;

	static double Read()
	{
		return NowSeconds;
	}

	static void At(double Seconds)
	{
		NowSeconds = Seconds;
	}

	static void Attach(FAnalyticsTimeline& Timeline)
	{
		NowSeconds = 0.0;
		Timeline.SetClockFunction(&Read);
		Timeline.Start();
	}
}

#define SPAN_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::MediumPriority)

/** One test per public method of the timeline. */
#define SPAN_TEST(Method) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnalyticsTimeline##Method##Test, "System.Analytics.Timeline." #Method, SPAN_TEST_FLAGS) \
	bool FAnalyticsTimeline##Method##Test::RunTest(const FString& Parameters)

/** A timeline on the fake clock, started at zero. */
#define SPAN_TIMELINE(Name) \
	FAnalyticsTimeline Name; \
	AnalyticsTimelineTestClock::Attach(Name)

#define SPAN_AT(Seconds) AnalyticsTimelineTestClock::At(Seconds)

/** Without multithreading Async(EAsyncExecution::Thread) runs inline, so a cross-thread test would hang or prove nothing. */
#define SPAN_REQUIRE_THREADS() \
	if (!FPlatformProcess::SupportsMultithreading()) \
	{ \
		AddInfo(TEXT("Skipped: needs multithreading.")); \
		return true; \
	}

/** TestEqual's float overloads are ambiguous for doubles across engine versions, so compare explicitly. */
#define TEST_NEAR(What, Actual, Expected) \
	TestTrue(*FString::Printf(TEXT("%s: got %.4f, expected %.4f"), TEXT(What), (Actual), (Expected)), FMath::IsNearlyEqual((Actual), (Expected), 1.e-6))

/** Handles are guids, so compare them rather than printing them. */
#define TEST_HANDLE(What, Actual, Expected) \
	TestTrue(TEXT(What), (Actual) == (Expected))

/** A handle minted by some other timeline, which this one must never resolve. */
static const FAnalyticsTimelineSpanHandle ForeignHandle{FGuid(1, 2, 3, 4)};

/** Spelled out in full it is most of the line, and these tests open a lot of waits. */
static constexpr EAnalyticsTimelineSpanKind Blocking = EAnalyticsTimelineSpanKind::ExternalBlocking;

//////////////////////////////////////////////////////////////////////////
// Lifecycle

SPAN_TEST(Start)
{
	FAnalyticsTimeline Timeline;
	TestFalse(TEXT("Not started until asked"), Timeline.IsStarted());
	TestTrue(TEXT("No wall clock stamp yet"), Timeline.GetStartUtc() == FDateTime(0));

	AnalyticsTimelineTestClock::Attach(Timeline);
	TestTrue(TEXT("Started"), Timeline.IsStarted());
	TestTrue(TEXT("Start stamps a wall clock time"), Timeline.GetStartUtc() != FDateTime(0));

	SPAN_AT(5.0);
	const FAnalyticsTimelineSpanHandle Discarded = Timeline.Begin(TEXT("Discarded"));
	Timeline.Start();
	TestEqual(TEXT("Start clears the previous recording"), Timeline.GetSpans().Num(), 0);
	TestFalse(TEXT("And its handles no longer resolve"), Timeline.Find(Discarded).IsSet());

	// The origin moves with Start, so timings are relative to the newest one.
	SPAN_AT(9.0);
	const FAnalyticsTimelineSpanHandle Handle = Timeline.Begin(TEXT("Span"));
	TEST_NEAR("Origin is the most recent Start", Timeline.Find(Handle)->StartSeconds, 4.0);

	return true;
}

SPAN_TEST(Reset)
{
	SPAN_TIMELINE(Timeline);
	Timeline.Begin(TEXT("Discarded"));
	Timeline.Reset();

	TestEqual(TEXT("Reset drops every span"), Timeline.GetSpans().Num(), 0);
	TestFalse(TEXT("Reset clears the started flag"), Timeline.IsStarted());
	TestFalse(TEXT("Reset empties the cursor"), Timeline.GetCurrent().IsValid());

	// Reset clears the clock with the recording, so it is set again; recording without an explicit Start still works.
	Timeline.SetClockFunction(&AnalyticsTimelineTestClock::Read);
	SPAN_AT(3.0);
	const FAnalyticsTimelineSpanHandle Handle = Timeline.Begin(TEXT("Implicit"));
	SPAN_AT(4.0);
	Timeline.End(Handle);
	TestTrue(TEXT("The first span restarts the timeline"), Timeline.IsStarted());
	TEST_NEAR("And sets the new origin", Timeline.GetTotalSeconds(Handle), 1.0);
	TEST_NEAR("So it starts at zero", Timeline.Find(Handle)->StartSeconds, 0.0);

	return true;
}

//////////////////////////////////////////////////////////////////////////
// Recording

SPAN_TEST(Begin)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Outer = Timeline.Begin(TEXT("Outer"));
	const FAnalyticsTimelineSpanHandle Inner = Timeline.Begin(TEXT("Inner"));

	TEST_HANDLE("Begin nests under the cursor", Timeline.GetParent(Inner), Outer);
	TEST_HANDLE("Begin moves the cursor", Timeline.GetCurrent(), Inner);
	TestFalse(TEXT("A top level span has no parent"), Timeline.GetParent(Outer).IsValid());
	TestEqual(TEXT("Depth counts from the root"), Timeline.Find(Inner)->Depth, 1);
	TestTrue(TEXT("Kind defaults to Work"), Timeline.Find(Inner)->Kind == EAnalyticsTimelineSpanKind::Work);
	TestFalse(TEXT("Nesting suspends the parent"), Timeline.IsSelfActive(Outer));

	// Ids are unique per span and never collide with another recording.
	TestTrue(TEXT("Every span gets a distinct id"), Outer != Inner);
	TestTrue(TEXT("And a valid one"), Inner.IsValid());

	return true;
}

SPAN_TEST(End)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Outer = Timeline.Begin(TEXT("Outer"));
	const FAnalyticsTimelineSpanHandle Inner = Timeline.Begin(TEXT("Inner"));

	SPAN_AT(2.0);
	Timeline.End(Inner);
	TestFalse(TEXT("End closes the span"), Timeline.Find(Inner)->IsOpen());
	TEST_HANDLE("End rewinds the cursor to the parent", Timeline.GetCurrent(), Outer);
	TestTrue(TEXT("And resumes it"), Timeline.IsSelfActive(Outer));

	// A second End must not extend the span.
	SPAN_AT(8.0);
	Timeline.End(Inner);
	TEST_NEAR("End is idempotent", Timeline.GetTotalSeconds(Inner), 2.0);

	// Unknown handles are inert rather than fatal.
	Timeline.End(FAnalyticsTimelineSpanHandle{});
	Timeline.End(ForeignHandle);
	TEST_HANDLE("Ending nothing moves nothing", Timeline.GetCurrent(), Outer);

	// Closing a span takes everything still open below it with it, however deep and whatever kind.
	{
		SPAN_TIMELINE(Forced);
		const FAnalyticsTimelineSpanHandle Root = Forced.Begin(TEXT("Root"));
		const FAnalyticsTimelineSpanHandle Mid = Forced.Begin(TEXT("Mid"));
		const FAnalyticsTimelineSpanHandle Leaf = Forced.Begin(TEXT("Leaf"));
		const FAnalyticsTimelineSpanHandle Wait = Forced.Begin(TEXT("Wait"), Blocking);

		SPAN_AT(4.0);
		Forced.End(Mid);

		TestFalse(TEXT("The span closed"), Forced.Find(Mid)->IsOpen());
		TestFalse(TEXT("So did the descendant below it"), Forced.Find(Leaf)->IsOpen());
		TestFalse(TEXT("And the keyed wait below that"), Forced.Find(Wait)->IsOpen());
		TestTrue(TEXT("The ancestor is untouched"), Forced.Find(Root)->IsOpen());
		TEST_HANDLE("The cursor rewinds out of the closed subtree", Forced.GetCurrent(), Root);

		// Nothing is left reading as "now".
		SPAN_AT(50.0);
		TEST_NEAR("The descendant is pinned at the end time", Forced.GetTotalSeconds(Leaf), 4.0);
		TEST_NEAR("As is the wait", Forced.GetTotalSeconds(Wait), 4.0);
	}

	return true;
}

SPAN_TEST(EndByName)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Outer = Timeline.Begin(TEXT("Outer"));
	const FAnalyticsTimelineSpanHandle Inner = Timeline.Begin(TEXT("Inner"));

	SPAN_AT(2.0);
	Timeline.End("Inner");
	TestFalse(TEXT("End closes the span"), Timeline.Find(Inner)->IsOpen());
	TEST_HANDLE("End rewinds the cursor to the parent", Timeline.GetCurrent(), Outer);
	TestTrue(TEXT("And resumes it"), Timeline.IsSelfActive(Outer));

	// A second End must not extend the span.
	SPAN_AT(8.0);
	Timeline.End("Inner");
	TEST_NEAR("End is idempotent", Timeline.GetTotalSeconds(Inner), 2.0);

	// Unknown handles are inert rather than fatal.
	Timeline.End("DoesNotExist");
	TEST_HANDLE("Ending nothing moves nothing", Timeline.GetCurrent(), Outer);

	// Closing a span takes everything still open below it with it, however deep and whatever kind.
	{
		SPAN_TIMELINE(Forced);
		const FAnalyticsTimelineSpanHandle Root = Forced.Begin(TEXT("Root"));
		const FAnalyticsTimelineSpanHandle Mid = Forced.Begin(TEXT("Mid"));
		const FAnalyticsTimelineSpanHandle Leaf = Forced.Begin(TEXT("Leaf"));
		const FAnalyticsTimelineSpanHandle Wait = Forced.Begin(TEXT("Wait"), Blocking);

		SPAN_AT(4.0);
		Forced.End("Mid");

		TestFalse(TEXT("The span closed"), Forced.Find(Mid)->IsOpen());
		TestFalse(TEXT("So did the descendant below it"), Forced.Find(Leaf)->IsOpen());
		TestFalse(TEXT("And the keyed wait below that"), Forced.Find(Wait)->IsOpen());
		TestTrue(TEXT("The ancestor is untouched"), Forced.Find(Root)->IsOpen());
		TEST_HANDLE("The cursor rewinds out of the closed subtree", Forced.GetCurrent(), Root);

		// Nothing is left reading as "now".
		SPAN_AT(50.0);
		TEST_NEAR("The descendant is pinned at the end time", Forced.GetTotalSeconds(Leaf), 4.0);
		TEST_NEAR("As is the wait", Forced.GetTotalSeconds(Wait), 4.0);
	}

	return true;
}

SPAN_TEST(EndAll)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle Child = Timeline.Begin(TEXT("Child"));
	const FAnalyticsTimelineSpanHandle Wait = Timeline.Begin(TEXT("Wait"), Blocking);

	SPAN_AT(6.0);
	Timeline.EndAll();

	TestFalse(TEXT("The root closed"), Timeline.Find(Root)->IsOpen());
	TestFalse(TEXT("The child closed"), Timeline.Find(Child)->IsOpen());
	TestFalse(TEXT("The wait closed"), Timeline.Find(Wait)->IsOpen());
	TestFalse(TEXT("The cursor emptied"), Timeline.GetCurrent().IsValid());
	TEST_NEAR("Everything is pinned at the abort time", Timeline.GetTotalSeconds(Root), 6.0);

	// Nothing is left that a later End could extend.
	SPAN_AT(20.0);
	Timeline.End(Wait);
	TEST_NEAR("Ending an already closed span is inert", Timeline.GetTotalSeconds(Wait), 6.0);

	return true;
}

SPAN_TEST(ExternalBlockingKind)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));

	// A wait is an ordinary span carrying a different Kind. It nests and closes like any other.
	SPAN_AT(1.0);
	const FAnalyticsTimelineSpanHandle Wait = Timeline.Begin(TEXT("Http"), Blocking);

	TEST_HANDLE("Nests under the cursor", Timeline.GetParent(Wait), Root);
	TEST_HANDLE("And takes it, exactly like Begin", Timeline.GetCurrent(), Wait);
	TestTrue(TEXT("Kind is external blocking"), Timeline.Find(Wait)->Kind == Blocking);
	TestTrue(TEXT("Work is the default"), Timeline.Find(Root)->Kind == EAnalyticsTimelineSpanKind::Work);
	TestFalse(TEXT("The parent is stuck behind it, so it suspends"), Timeline.IsSelfActive(Root));

	// Waits nest in each other too, which is how a retry sits inside the request that provoked it.
	SPAN_AT(2.0);
	const FAnalyticsTimelineSpanHandle Retry = Timeline.Begin(TEXT("HttpRetry"), Blocking);
	TEST_HANDLE("A wait can open under a wait", Timeline.GetParent(Retry), Wait);

	SPAN_AT(4.0);
	Timeline.End(Wait);

	TestFalse(TEXT("Closing the outer wait closes the inner one"), Timeline.Find(Retry)->IsOpen());
	TEST_NEAR("The outer wait spans both", Timeline.GetTotalSeconds(Wait), 3.0);
	TestTrue(TEXT("The parent resumes"), Timeline.IsSelfActive(Root));

	return true;
}

SPAN_TEST(Annotate)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Handle = Timeline.Begin(TEXT("Span"));
	SPAN_AT(1.0);
	Timeline.End(Handle);

	// Handles survive closure, which is what makes after-the-fact annotation possible.
	Timeline.Annotate(Handle, TEXT("Reason"), TEXT("Cached"));
	TestEqual(TEXT("Annotation lands on a closed span"), Timeline.Find(Handle)->Annotations.FindRef(TEXT("Reason")), FString(TEXT("Cached")));

	Timeline.Annotate(Handle, TEXT("Reason"), TEXT("Downloaded"));
	TestEqual(TEXT("Re-annotating overwrites"), Timeline.Find(Handle)->Annotations.FindRef(TEXT("Reason")), FString(TEXT("Downloaded")));
	TestEqual(TEXT("One key, one entry"), Timeline.Find(Handle)->Annotations.Num(), 1);

	// Inert rather than fatal.
	Timeline.Annotate(FAnalyticsTimelineSpanHandle{}, TEXT("Key"), TEXT("Value"));
	Timeline.Annotate(ForeignHandle, TEXT("Key"), TEXT("Value"));

	return true;
}

//////////////////////////////////////////////////////////////////////////
// Lookup and traversal

SPAN_TEST(Find)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Handle = Timeline.Begin(TEXT("Named"));

	TestTrue(TEXT("A live handle resolves"), Timeline.Find(Handle).IsSet());
	TestEqual(TEXT("To the span it opened"), Timeline.Find(Handle)->Name.ToString(), FString(TEXT("Named")));
	TestEqual(TEXT("Spans are stored in creation order"), Timeline.GetSpans().Num(), 1);
	TestTrue(TEXT("The handle carries the stored id"), Timeline.GetSpans()[0].Id == Handle.Id);

	return true;
}

SPAN_TEST(FindMissing)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Recorded = Timeline.Begin(TEXT("Recorded"));

	// Unset, not a default-constructed span. A default span reads as open at the origin, which is a plausible
	// answer to a question that has no answer.
	const TOptional<FAnalyticsTimelineSpan> Empty = Timeline.Find(FAnalyticsTimelineSpanHandle{});
	TestFalse(TEXT("A default handle resolves to nothing"), Empty.IsSet());

	const TOptional<FAnalyticsTimelineSpan> Foreign = Timeline.Find(ForeignHandle);
	TestFalse(TEXT("Nor does one minted by another recording"), Foreign.IsSet());
	TestEqual(TEXT("Get(Fallback) hands back the fallback"), Foreign.Get(FAnalyticsTimelineSpan{}).Depth, 0);

	// Start re-mints the session id, so yesterday's handles stop resolving rather than aliasing a new span.
	Timeline.Start();
	Timeline.Begin(TEXT("Replacement"));
	TestFalse(TEXT("A handle from before Start is stale"), Timeline.Find(Recorded).IsSet());
	TestEqual(TEXT("Even though a span now sits at its old index"), Timeline.GetSpans().Num(), 1);

	return true;
}

SPAN_TEST(GetCurrent)
{
	SPAN_TIMELINE(Timeline);
	TestFalse(TEXT("Nothing is current before recording"), Timeline.GetCurrent().IsValid());

	const FAnalyticsTimelineSpanHandle Outer = Timeline.Begin(TEXT("Outer"));
	const FAnalyticsTimelineSpanHandle Inner = Timeline.Begin(TEXT("Inner"));
	TEST_HANDLE("Current is the innermost open span", Timeline.GetCurrent(), Inner);

	const FAnalyticsTimelineSpanHandle Wait = Timeline.Begin(TEXT("Wait"), Blocking);
	TEST_HANDLE("A wait takes the cursor like anything else", Timeline.GetCurrent(), Wait);

	Timeline.End(Wait);
	TEST_HANDLE("And gives it back", Timeline.GetCurrent(), Inner);

	Timeline.End(Inner);
	TEST_HANDLE("Ending rewinds one level", Timeline.GetCurrent(), Outer);
	Timeline.End(Outer);
	TestFalse(TEXT("Empty once fully unwound"), Timeline.GetCurrent().IsValid());

	return true;
}

SPAN_TEST(GetParent)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle Child = Timeline.Begin(TEXT("Child"));

	TEST_HANDLE("A child knows its parent", Timeline.GetParent(Child), Root);
	TestFalse(TEXT("A root has no parent"), Timeline.GetParent(Root).IsValid());
	TestFalse(TEXT("An invalid handle has no parent"), Timeline.GetParent(FAnalyticsTimelineSpanHandle{}).IsValid());

	// Parenting is fixed at creation, so closing never rewires it.
	Timeline.End(Child);
	TEST_HANDLE("Parenting survives closure", Timeline.GetParent(Child), Root);

	return true;
}

SPAN_TEST(GetChildren)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle First = Timeline.Begin(TEXT("First"));
	const FAnalyticsTimelineSpanHandle Deep = Timeline.Begin(TEXT("Deep"));
	Timeline.End(Deep);
	Timeline.End(First);
	const FAnalyticsTimelineSpanHandle Second = Timeline.Begin(TEXT("Second"));

	TArray<FAnalyticsTimelineSpanHandle> Children;
	Timeline.GetChildren(Root, Children);
	TestEqual(TEXT("Direct children only"), Children.Num(), 2);
	TEST_HANDLE("Creation order, first", Children[0], First);
	TEST_HANDLE("Creation order, second", Children[1], Second);
	
	Timeline.GetChildren(First, Children);
	TEST_HANDLE("Creation order, first", Children[0], Deep);
	TestEqual(TEXT("First has 1 Child"), Children.Num(), 1);

	Timeline.GetChildren(Second, Children);
	TestEqual(TEXT("A leaf has none"), Children.Num(), 0);

	Timeline.GetChildren(FAnalyticsTimelineSpanHandle{}, Children);
	TestEqual(TEXT("An invalid handle yields none"), Children.Num(), 0);

	return true;
}

SPAN_TEST(GetDescendants)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle First = Timeline.Begin(TEXT("First"));
	const FAnalyticsTimelineSpanHandle Deep = Timeline.Begin(TEXT("Deep"));
	Timeline.End(Deep);
	Timeline.End(First);
	const FAnalyticsTimelineSpanHandle Second = Timeline.Begin(TEXT("Second"));
	Timeline.End(Second);
	const FAnalyticsTimelineSpanHandle Third = Timeline.Begin(TEXT("Third"));

	TArray<FAnalyticsTimelineSpanHandle> Descendants;
	Timeline.GetDescendants(Root, Descendants);

	// Depth first: a subtree is finished before the next sibling starts, which is also how they are stored.
	TestEqual(TEXT("Every descendant, each once"), Descendants.Num(), 4);
	TEST_HANDLE("The first child", Descendants[0], First);
	TEST_HANDLE("Then its own child, before the next sibling", Descendants[1], Deep);
	TEST_HANDLE("Then the second child", Descendants[2], Second);
	TEST_HANDLE("Then the third", Descendants[3], Third);

	Timeline.GetDescendants(Deep, Descendants);
	TestEqual(TEXT("A leaf has none"), Descendants.Num(), 0);

	Timeline.GetDescendants(FAnalyticsTimelineSpanHandle{}, Descendants);
	TestEqual(TEXT("An invalid handle yields none"), Descendants.Num(), 0);

	return true;
}

SPAN_TEST(GetRoot)
{
	SPAN_TIMELINE(Timeline);
	TestFalse(TEXT("Nothing recorded, no root"), Timeline.GetRoot().IsValid());

	const FAnalyticsTimelineSpanHandle FirstTree = Timeline.Begin(TEXT("FirstTree"));
	Timeline.Begin(TEXT("Child"));
	TEST_HANDLE("The root is the span the recording opened with", Timeline.GetRoot(), FirstTree);

	// EndAll empties the cursor, so the next Begin starts a second tree in the same array.
	SPAN_AT(5.0);
	Timeline.EndAll();
	Timeline.Begin(TEXT("SecondTree"));

	TEST_HANDLE("Which does not displace the first", Timeline.GetRoot(), FirstTree);
	TestEqual(TEXT("A second tree is stored at depth zero"), Timeline.GetSpans()[2].Depth, 0);

	return true;
}

//////////////////////////////////////////////////////////////////////////
// Relationships

SPAN_TEST(IsDescendantOf)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle Mid = Timeline.Begin(TEXT("Mid"));
	const FAnalyticsTimelineSpanHandle Leaf = Timeline.Begin(TEXT("Leaf"));

	TestTrue(TEXT("A direct child descends"), Timeline.IsDescendantOf(Mid, Root));
	TestTrue(TEXT("So does a grandchild"), Timeline.IsDescendantOf(Leaf, Root));
	TestFalse(TEXT("The relation is not symmetric"), Timeline.IsDescendantOf(Root, Leaf));
	TestFalse(TEXT("A span is not its own descendant"), Timeline.IsDescendantOf(Leaf, Leaf));
	TestFalse(TEXT("An invalid ancestor never matches"), Timeline.IsDescendantOf(Leaf, FAnalyticsTimelineSpanHandle{}));

	return true;
}

//////////////////////////////////////////////////////////////////////////
// Timing

SPAN_TEST(GetTotalSeconds)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Handle = Timeline.Begin(TEXT("Span"));

	SPAN_AT(3.0);
	TEST_NEAR("An open span reports time so far", Timeline.GetTotalSeconds(Handle), 3.0);

	Timeline.End(Handle);
	SPAN_AT(9.0);
	TEST_NEAR("A closed span is fixed at its end", Timeline.GetTotalSeconds(Handle), 3.0);
	TEST_NEAR("An invalid handle has no duration", Timeline.GetTotalSeconds(FAnalyticsTimelineSpanHandle{}), 0.0);

	return true;
}

SPAN_TEST(IsSelfActive)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	TestTrue(TEXT("A fresh span is doing its own work"), Timeline.IsSelfActive(Root));

	const FAnalyticsTimelineSpanHandle Child = Timeline.Begin(TEXT("Child"));
	TestFalse(TEXT("Suspended while blocked in a child"), Timeline.IsSelfActive(Root));
	TestTrue(TEXT("The child is active instead"), Timeline.IsSelfActive(Child));

	SPAN_AT(2.0);
	Timeline.End(Child);
	TestTrue(TEXT("Resumes when the child closes"), Timeline.IsSelfActive(Root));

	SPAN_AT(3.0);
	Timeline.End(Root);
	TestFalse(TEXT("A closed span is never active"), Timeline.IsSelfActive(Root));

	return true;
}

SPAN_TEST(GetExclusiveSeconds)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Parent = Timeline.Begin(TEXT("Parent"));
	SPAN_AT(2.0);
	const FAnalyticsTimelineSpanHandle Child = Timeline.Begin(TEXT("Child"));
	SPAN_AT(6.0);
	TEST_NEAR("A suspended span is frozen at what it banked", Timeline.GetExclusiveSeconds(Parent), 2.0);
	TEST_NEAR("The child accrues live instead", Timeline.GetExclusiveSeconds(Child), 4.0);

	Timeline.End(Child);
	SPAN_AT(10.0);
	Timeline.End(Parent);
	TEST_NEAR("Own work is what the child did not consume", Timeline.GetExclusiveSeconds(Parent), 6.0);
	TEST_NEAR("A leaf's exclusive time is its total", Timeline.GetExclusiveSeconds(Child), 4.0);

	SPAN_AT(100.0);
	TEST_NEAR("A closed span stops accruing", Timeline.GetExclusiveSeconds(Parent), 6.0);

	return true;
}

SPAN_TEST(GetExclusiveSecondsExcludesChildWork)
{
	SPAN_TIMELINE(Timeline);

	// Root [0,6] does its own work for the first second, then hands off to Child [1,6].
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	SPAN_AT(1.0);
	const FAnalyticsTimelineSpanHandle Child = Timeline.Begin(TEXT("Child"));
	SPAN_AT(6.0);
	Timeline.End(Child);
	Timeline.End(Root);

	TEST_NEAR("The root is charged only its own second", Timeline.GetExclusiveSeconds(Root), 1.0);
	TEST_NEAR("The child is charged all five of its own", Timeline.GetExclusiveSeconds(Child), 5.0);
	TEST_NEAR("The root still spans the whole six", Timeline.GetTotalSeconds(Root), 6.0);

	return true;
}

SPAN_TEST(GetExternalBlockingSeconds)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle Login = Timeline.Begin(TEXT("Login"));

	// WaitA [2,8] with WaitB [4,5] nested inside it, then WaitC [8,9] alongside.
	SPAN_AT(2.0);
	const FAnalyticsTimelineSpanHandle WaitA = Timeline.Begin(TEXT("WaitA"), Blocking);
	SPAN_AT(4.0);
	const FAnalyticsTimelineSpanHandle WaitB = Timeline.Begin(TEXT("WaitB"), Blocking);
	SPAN_AT(5.0);
	Timeline.End(WaitB);
	SPAN_AT(8.0);
	Timeline.End(WaitA);
	const FAnalyticsTimelineSpanHandle WaitC = Timeline.Begin(TEXT("WaitC"), Blocking);
	SPAN_AT(9.0);
	Timeline.End(WaitC);
	Timeline.End(Login);
	SPAN_AT(10.0);
	Timeline.End(Root);

	// 6 for WaitA and 1 for WaitC. WaitB's second is already inside WaitA's six.
	TEST_NEAR("Sequential waits add up, nested ones do not", Timeline.GetExternalBlockingSeconds(Root), 7.0);
	TEST_NEAR("And roll up to every ancestor they ran under", Timeline.GetExternalBlockingSeconds(Login), 7.0);
	TEST_NEAR("A wait reports itself, inner waits included", Timeline.GetExternalBlockingSeconds(WaitA), 6.0);
	TEST_NEAR("Down to the innermost", Timeline.GetExternalBlockingSeconds(WaitB), 1.0);

	return true;
}

SPAN_TEST(GetAttributableSeconds)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle Work = Timeline.Begin(TEXT("Work"));

	SPAN_AT(2.0);
	const FAnalyticsTimelineSpanHandle Wait = Timeline.Begin(TEXT("Wait"), Blocking);
	SPAN_AT(5.0);
	Timeline.End(Wait);
	SPAN_AT(6.0);
	Timeline.End(Work);
	SPAN_AT(10.0);
	Timeline.End(Root);

	TEST_NEAR("Total minus the external wait", Timeline.GetAttributableSeconds(Root), 7.0);
	TEST_NEAR("The wait is subtracted from its ancestors too", Timeline.GetAttributableSeconds(Work), 3.0);

	return true;
}

SPAN_TEST(ToString)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	const FAnalyticsTimelineSpanHandle Step1 = Timeline.Begin(TEXT("Step1"));
	Timeline.Begin(TEXT("Step1Child"));
	SPAN_AT(1.0);
	Timeline.End(Step1);
	Timeline.Begin(TEXT("Step2"));
	Timeline.Begin(TEXT("Wait"), Blocking);
	Timeline.Annotate(Root, TEXT("Reason"), TEXT("Cached"));
	SPAN_AT(4.0);
	Timeline.EndAll();

	const FString Dump = Timeline.ToString();
	const int32 Step1ChildPos = Dump.Find(TEXT("Step1Child"));
	const int32 Step2Pos = Dump.Find(TEXT("Step2"));

	TestTrue(TEXT("Every span is named"), Step1ChildPos != INDEX_NONE && Step2Pos != INDEX_NONE);
	TestTrue(TEXT("Tree order, so a child prints inside its parent"), Step1ChildPos < Step2Pos);
	TestTrue(TEXT("Waits are marked"), Dump.Contains(TEXT("[ext]")));
	TestTrue(TEXT("Annotations are dumped"), Dump.Contains(TEXT("Reason: Cached")));

	return true;
}

SPAN_TEST(GetEndUtc)
{
	FAnalyticsTimeline Unstarted;
	TestFalse(TEXT("No end before Start"), Unstarted.GetEndUtc().IsSet());

	SPAN_TIMELINE(Timeline);
	TestFalse(TEXT("No end with nothing recorded"), Timeline.GetEndUtc().IsSet());

	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	SPAN_AT(5.0);
	TEST_NEAR("While the root is open, the end is the time so far", (Timeline.GetEndUtc().GetValue() - Timeline.GetStartUtc()).GetTotalSeconds(), 5.0);

	SPAN_AT(7.5);
	Timeline.End(Root);
	SPAN_AT(30.0);
	TEST_NEAR("Once the root ends, the end is the start plus its duration, not now", (Timeline.GetEndUtc().GetValue() - Timeline.GetStartUtc()).GetTotalSeconds(), 7.5);

	SPAN_TIMELINE(Instant);
	Instant.End(Instant.Begin(TEXT("Root")));
	TestTrue(TEXT("A recorded root with zero duration still has an end"), Instant.GetEndUtc().IsSet());
	TEST_NEAR("A zero-duration root ends at the start", (Instant.GetEndUtc().GetValue() - Instant.GetStartUtc()).GetTotalSeconds(), 0.0);

	SPAN_TIMELINE(Late);
	SPAN_AT(5.0);
	const FAnalyticsTimelineSpanHandle LateRoot = Late.Begin(TEXT("Root"));
	SPAN_AT(7.0);
	Late.End(LateRoot);
	TEST_NEAR("A root that begins after Start ends at its offset from Start, not Start plus its duration", (Late.GetEndUtc().GetValue() - Late.GetStartUtc()).GetTotalSeconds(), 7.0);

	return true;
}

SPAN_TEST(OwningThread)
{
	SPAN_REQUIRE_THREADS();

	FAnalyticsTimeline Timeline;
	FAnalyticsTimelineSpanHandle WorkerSpan;

	// Started on a worker, so the worker owns it and this thread does not.
	Async(EAsyncExecution::Thread, [&Timeline, &WorkerSpan]()
		{
			Timeline.SetClockFunction(&AnalyticsTimelineTestClock::Read);
			Timeline.Start();
			WorkerSpan = Timeline.Begin(TEXT("Worker"));
		}).Wait();

	TestTrue(TEXT("The owner's calls work"), WorkerSpan.IsValid());

	TestFalse(TEXT("Begin from another thread is ignored"), Timeline.Begin(TEXT("Stray")).IsValid());
	Timeline.Annotate(WorkerSpan, TEXT("Key"), TEXT("Value"));
	Timeline.End(WorkerSpan);
	Timeline.End(TEXT("Worker"));
	Timeline.EndAll();
	Timeline.SetClockFunction(nullptr);
	Timeline.Start();
	Timeline.Reset();

	TestEqual(TEXT("Nothing from another thread was recorded"), Timeline.GetSpans().Num(), 1);
	TestTrue(TEXT("Annotate from another thread is ignored"), Timeline.Find(WorkerSpan)->Annotations.IsEmpty());
	TestTrue(TEXT("End, EndAll, Start and Reset from another thread are ignored"), Timeline.Find(WorkerSpan)->IsOpen());

	// Reset on the owner releases it, so another thread may take it over.
	FAnalyticsTimeline Released;
	Released.Start();
	Released.Reset();

	bool bWorkerTookOver = false;
	Async(EAsyncExecution::Thread, [&Released, &bWorkerTookOver]()
		{
			Released.Start();
			bWorkerTookOver = Released.Begin(TEXT("Theirs")).IsValid();
		}).Wait();

	TestTrue(TEXT("Once the owner resets it, another thread may Start and use it"), bWorkerTookOver);
	TestFalse(TEXT("And the previous owner is now the stray one"), Released.Begin(TEXT("Mine")).IsValid());

	return true;
}

SPAN_TEST(OwningThreadRace)
{
	SPAN_REQUIRE_THREADS();

	FAnalyticsTimeline Timeline;
	std::atomic<bool> bGo{false};
	std::atomic<int32> Owners{0};

	// Both threads are released together and race to claim the unowned timeline.
	auto Contender = [&Timeline, &bGo, &Owners]()
	{
		while (!bGo.load())
		{
			FPlatformProcess::Yield();
		}

		Timeline.Start();
		if (Timeline.Begin(TEXT("Contender")).IsValid())
		{
			++Owners;
		}
	};

	TFuture<void> First = Async(EAsyncExecution::Thread, Contender);
	TFuture<void> Second = Async(EAsyncExecution::Thread, Contender);
	bGo = true;
	First.Wait();
	Second.Wait();

	TestEqual(TEXT("Exactly one of two racing threads owns the timeline"), Owners.load(), 1);
	TestEqual(TEXT("And only its span was recorded"), Timeline.GetSpans().Num(), 1);

	return true;
}

SPAN_TEST(OwningThreadExitedWithoutReset)
{
	SPAN_REQUIRE_THREADS();

	FAnalyticsTimeline Timeline;

	// The owner exits with its root open and never calls Reset, so it keeps ownership.
	Async(EAsyncExecution::Thread, [&Timeline]()
		{
			Timeline.Start();
			Timeline.Begin(TEXT("Abandoned"));
		}).Wait();

	// Each of these is a new thread. The OS may hand any of them the exited owner's thread id, which must not matter.
	constexpr int32 NumLaterThreads = 16;
	int32 Accepted = 0;
	for (int32 Attempt = 0; Attempt < NumLaterThreads; ++Attempt)
	{
		Async(EAsyncExecution::Thread, [&Timeline, &Accepted]()
			{
				if (Timeline.Begin(TEXT("Later")).IsValid())
				{
					++Accepted;
				}
				Timeline.Start();
			}).Wait();
	}

	TestEqual(TEXT("No later thread passes as the exited owner"), Accepted, 0);
	TestEqual(TEXT("Nothing was mixed into, or cleared from, the abandoned recording"), Timeline.GetSpans().Num(), 1);

	return true;
}

SPAN_TEST(OwningThreadEndNeverClaims)
{
	SPAN_REQUIRE_THREADS();

	// The owner resets while its own scope is open, so the scope ends a span that no longer exists.
	FAnalyticsTimeline Stale;
	Stale.Start();
	{
		FAnalyticsTimelineScope Scope(Stale, TEXT("Scope"));
		Stale.Reset();
	}

	bool bOtherThreadStarted = false;
	Async(EAsyncExecution::Thread, [&Stale, &bOtherThreadStarted]()
		{
			Stale.Start();
			bOtherThreadStarted = Stale.IsStarted();
		}).Wait();
	TestTrue(TEXT("A stale scope ending after Reset leaves the timeline free for another thread"), bOtherThreadStarted);

	// A scope rejected on a stray thread, which outlives the owner's Reset.
	FAnalyticsTimeline Owned;
	Owned.Start();
	std::atomic<bool> bScopeOpen{false};
	std::atomic<bool> bOwnerReset{false};
	TFuture<void> Stray = Async(EAsyncExecution::Thread, [&Owned, &bScopeOpen, &bOwnerReset]()
		{
			FAnalyticsTimelineScope Scope(Owned, TEXT("Stray"));
			bScopeOpen = true;
			while (!bOwnerReset.load())
			{
				FPlatformProcess::Yield();
			}
		});
	while (!bScopeOpen.load())
	{
		FPlatformProcess::Yield();
	}
	Owned.Reset();
	bOwnerReset = true;
	Stray.Wait();

	Owned.Start();
	TestTrue(TEXT("A rejected scope ending after Reset doesn't take the timeline"), Owned.Begin(TEXT("Mine")).IsValid());

	// None of these has anything to act on in an unowned timeline, so none of them may claim it.
	FAnalyticsTimeline Unowned;
	Async(EAsyncExecution::Thread, [&Unowned]()
		{
			Unowned.End(FAnalyticsTimelineSpanHandle());
			Unowned.End(TEXT("Missing"));
			Unowned.EndAll();
			Unowned.Annotate(FAnalyticsTimelineSpanHandle(), TEXT("Key"), TEXT("Value"));
			Unowned.Reset();
		}).Wait();
	Unowned.Start();
	TestTrue(TEXT("End, EndAll, Annotate and Reset on an unowned timeline don't claim it"), Unowned.IsStarted());

	return true;
}

SPAN_TEST(Snapshot)
{
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	Timeline.Annotate(Root, TEXT("Key"), TEXT("Value"));
	SPAN_AT(1.0);
	const FAnalyticsTimelineSpanHandle Wait = Timeline.Begin(TEXT("Wait"), EAnalyticsTimelineSpanKind::ExternalBlocking);
	SPAN_AT(3.0);
	Timeline.End(Wait);
	SPAN_AT(4.0);

	const TOptional<FAnalyticsTimelineSnapshot> Snapshot = Timeline.Snapshot();
	if (!TestTrue(TEXT("The owner gets a snapshot"), Snapshot.IsSet()) || !TestEqual(TEXT("Of every span"), Snapshot->Spans.Num(), 2))
	{
		return false;
	}

	const FAnalyticsTimelineSnapshotSpan& FrozenRoot = Snapshot->Spans[0];
	const FAnalyticsTimelineSnapshotSpan& FrozenWait = Snapshot->Spans[1];
	TEST_NEAR("Captured when it was taken", Snapshot->CapturedSeconds, 4.0);
	TestTrue(TEXT("An open span is marked open"), FrozenRoot.bOpen);
	TEST_NEAR("And runs to the capture", FrozenRoot.EndSeconds, 4.0);
	TEST_NEAR("Total, from the capture", FrozenRoot.TotalSeconds, 4.0);
	TEST_NEAR("Exclusive, excluding the child", FrozenRoot.ExclusiveSeconds, 2.0);
	TEST_NEAR("External blocking, from the child", FrozenRoot.ExternalBlockingSeconds, 2.0);
	TEST_NEAR("Attributable, total minus blocking", FrozenRoot.AttributableSeconds, 2.0);
	TEST_NEAR("The end time runs to the capture", (Snapshot->EndUtc.GetValue() - Snapshot->StartUtc).GetTotalSeconds(), 4.0);
	TestFalse(TEXT("A closed span is marked closed"), FrozenWait.bOpen);
	TEST_NEAR("With its own times", FrozenWait.TotalSeconds, 2.0);
	TestEqual(TEXT("Parents are indices into the snapshot"), FrozenWait.ParentIndex, 0);
	TestEqual(TEXT("Annotations are carried"), FrozenRoot.Annotations.FindRef(TEXT("Key")), FString(TEXT("Value")));

	// The snapshot is frozen: later time and later changes to the timeline don't reach it.
	SPAN_AT(10.0);
	Timeline.End(Root);
	Timeline.Begin(TEXT("After"));
	TestTrue(TEXT("Still open in the snapshot after the root ends"), FrozenRoot.bOpen);
	TEST_NEAR("And its times don't move with the clock", FrozenRoot.TotalSeconds, 4.0);
	TestEqual(TEXT("And later spans don't appear"), Snapshot->Spans.Num(), 2);

	// The rest reads from other threads.
	SPAN_REQUIRE_THREADS();

	int32 ReaderSpans = INDEX_NONE;
	double ReaderRootTotal = -1.0;
	bool bStraySnapshotSet = true;
	Async(EAsyncExecution::Thread, [&Snapshot, &Timeline, &ReaderSpans, &ReaderRootTotal, &bStraySnapshotSet]()
		{
			ReaderSpans = Snapshot->Spans.Num();
			ReaderRootTotal = Snapshot->Spans[0].TotalSeconds;
			bStraySnapshotSet = Timeline.Snapshot().IsSet();
		}).Wait();

	TestEqual(TEXT("Another thread can read the snapshot"), ReaderSpans, 2);
	TEST_NEAR("And sees the same frozen times", ReaderRootTotal, 4.0);
	TestFalse(TEXT("No snapshot is made off the owning thread"), bStraySnapshotSet);

	// A snapshot is a read, so it never claims: an unowned timeline gives none and stays free for the next thread to Start.
	FAnalyticsTimeline Unowned;
	bool bWorkerSnapshotSet = true;
	Async(EAsyncExecution::Thread, [&Unowned, &bWorkerSnapshotSet]()
		{
			bWorkerSnapshotSet = Unowned.Snapshot().IsSet();
		}).Wait();
	TestFalse(TEXT("An unowned timeline gives no snapshot"), bWorkerSnapshotSet);
	Unowned.Start();
	TestTrue(TEXT("And taking one didn't claim it"), Unowned.IsStarted());

	return true;
}

SPAN_TEST(SnapshotExternalBlocking)
{
	// Root > Work > { Outer wait > Inner wait, Later wait }. The inner wait is inside the outer one, so it isn't counted twice.
	SPAN_TIMELINE(Timeline);
	const FAnalyticsTimelineSpanHandle Root = Timeline.Begin(TEXT("Root"));
	SPAN_AT(1.0);
	const FAnalyticsTimelineSpanHandle Work = Timeline.Begin(TEXT("Work"));
	SPAN_AT(2.0);
	const FAnalyticsTimelineSpanHandle Outer = Timeline.Begin(TEXT("Outer"), EAnalyticsTimelineSpanKind::ExternalBlocking);
	SPAN_AT(2.5);
	const FAnalyticsTimelineSpanHandle Inner = Timeline.Begin(TEXT("Inner"), EAnalyticsTimelineSpanKind::ExternalBlocking);
	SPAN_AT(3.0);
	Timeline.End(Inner);
	SPAN_AT(4.0);
	Timeline.End(Outer);
	SPAN_AT(5.0);
	const FAnalyticsTimelineSpanHandle Later = Timeline.Begin(TEXT("Later"), EAnalyticsTimelineSpanKind::ExternalBlocking);
	SPAN_AT(6.0);
	Timeline.End(Later);
	SPAN_AT(9.0);
	Timeline.End(Work);
	SPAN_AT(10.0);
	Timeline.End(Root);

	const TOptional<FAnalyticsTimelineSnapshot> Snapshot = Timeline.Snapshot();
	if (!TestTrue(TEXT("The owner gets a snapshot"), Snapshot.IsSet()) || !TestEqual(TEXT("Of every span"), Snapshot->Spans.Num(), 5))
	{
		return false;
	}

	const FAnalyticsTimelineSpanHandle Handles[] = { Root, Work, Outer, Inner, Later };
	const double Expected[] = { 3.0, 3.0, 2.0, 0.5, 1.0 };
	for (int32 Index = 0; Index < 5; ++Index)
	{
		const FAnalyticsTimelineSnapshotSpan& Frozen = Snapshot->Spans[Index];
		TestTrue(*FString::Printf(TEXT("%s: external blocking %.4f, expected %.4f"), *Frozen.Name.ToString(), Frozen.ExternalBlockingSeconds, Expected[Index]),
			FMath::IsNearlyEqual(Frozen.ExternalBlockingSeconds, Expected[Index], 1.e-6));
		TestTrue(*FString::Printf(TEXT("%s: matches the live getter"), *Frozen.Name.ToString()),
			FMath::IsNearlyEqual(Frozen.ExternalBlockingSeconds, Timeline.GetExternalBlockingSeconds(Handles[Index]), 1.e-6));
		TestTrue(*FString::Printf(TEXT("%s: attributable matches the live getter"), *Frozen.Name.ToString()),
			FMath::IsNearlyEqual(Frozen.AttributableSeconds, Timeline.GetAttributableSeconds(Handles[Index]), 1.e-6));
	}

	return true;
}

SPAN_TEST(OwningThreadMove)
{
	SPAN_REQUIRE_THREADS();

	FAnalyticsTimeline Source;
	Source.Start();
	Source.Begin(TEXT("Root"));

	FAnalyticsTimeline Moved;
	Moved = MoveTemp(Source);
	TestEqual(TEXT("Move assignment carries the spans"), Moved.GetSpans().Num(), 1);
	TestFalse(TEXT("And clears the source"), Source.IsStarted() || Source.GetSpans().Num() > 0);
	TestTrue(TEXT("And the destination is owned by the assigning thread"), Moved.Begin(TEXT("Child")).IsValid());

	FAnalyticsTimeline Constructed(MoveTemp(Moved));
	TestEqual(TEXT("Move construction carries the spans"), Constructed.GetSpans().Num(), 2);
	TestFalse(TEXT("And clears the source"), Moved.IsStarted() || Moved.GetSpans().Num() > 0);
	TestTrue(TEXT("And the new timeline is owned by the constructing thread"), Constructed.Begin(TEXT("Grandchild")).IsValid());

	// Ending a span carried over needs ownership, so a move-constructed timeline must not start unowned.
	FAnalyticsTimeline Carrier;
	const FAnalyticsTimelineSpanHandle Carried = Carrier.Begin(TEXT("Carried"));
	FAnalyticsTimeline Received(MoveTemp(Carrier));
	Received.End(Carried);
	TestFalse(TEXT("The constructing thread can end a span the move carried over"), Received.Find(Carried)->IsOpen());

	// Constructed is owned by this thread, so another thread may neither overwrite it nor move from it.
	int32 WorkerMovedSpans = INDEX_NONE;
	FAnalyticsTimeline Target;
	Async(EAsyncExecution::Thread, [&Constructed, &Target, &WorkerMovedSpans]()
		{
			Constructed = FAnalyticsTimeline();
			Target = MoveTemp(Constructed);
			const FAnalyticsTimeline WorkerMoved(MoveTemp(Constructed));
			WorkerMovedSpans = WorkerMoved.GetSpans().Num();
		}).Wait();

	TestEqual(TEXT("Moving into a timeline owned by another thread is ignored"), Constructed.GetSpans().Num(), 3);
	TestEqual(TEXT("Moving out of a timeline owned by another thread is ignored"), Target.GetSpans().Num(), 0);
	TestEqual(TEXT("Move-constructing from a timeline owned by another thread gives an empty timeline"), WorkerMovedSpans, 0);

	Target.Start();
	TestTrue(TEXT("A rejected move doesn't claim the destination"), Target.IsStarted());

	// An unowned source is empty, so moving from it reads nothing and never claims it.
	FAnalyticsTimeline Unowned;
	Async(EAsyncExecution::Thread, [&Unowned]()
		{
			const FAnalyticsTimeline WorkerMoved(MoveTemp(Unowned));
		}).Wait();
	Unowned.Start();
	TestTrue(TEXT("Moving from an unowned timeline doesn't claim it"), Unowned.IsStarted());

	FAnalyticsTimeline Free;
	FAnalyticsTimeline OwnedHere;
	OwnedHere.Start();
	Async(EAsyncExecution::Thread, [&Free, &OwnedHere]()
		{
			OwnedHere = MoveTemp(Free);
		}).Wait();
	Free.Start();
	TestTrue(TEXT("A rejected move leaves an unowned source unowned"), Free.IsStarted());

	return true;
}

#undef TEST_HANDLE
#undef TEST_NEAR
#undef SPAN_REQUIRE_THREADS
#undef SPAN_AT
#undef SPAN_TIMELINE
#undef SPAN_TEST
#undef SPAN_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
