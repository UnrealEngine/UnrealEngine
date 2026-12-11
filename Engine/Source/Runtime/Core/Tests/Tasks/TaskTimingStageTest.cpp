// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests for the task timing graph: recording, decode, stage measurement and path splitting.
// Tagged "[.]" because StartFrame replaces the current frame and the game thread's node stack, so run them by name:
//     RunUBT.bat Development Win64 FoundationTests
//     Engine/Binaries/Win64/FoundationTests/FoundationTests.exe "System::Core::Tasks::TimingStages::*"

#include "CoreTypes.h"
#include "Tasks/Pipe.h"
#include "Tasks/TaskPrivate.h"
#include "Async/TaskGraphInterfaces.h"
#include "Tests/TestHarnessAdapter.h"
#include "Containers/Array.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "Math/RandomStream.h"
#include "Misc/CString.h"
#include "Misc/StringBuilder.h"

#include <atomic>

#if WITH_TESTS && UE_TASK_TIMING_ENABLE

namespace UE::TaskTimingStageTests
{
	using namespace UE::Tasks;
	using namespace UE::Tasks::Timing;
	namespace Testing = UE::Tasks::Timing::Testing; // UE::Testing would otherwise make Testing:: ambiguous

	// Well clear of whatever the engine is using, so these frames cannot collide with real ones.
	static uint64 GTestFrame = 2'000'000;

	static bool CanRunTimingTests()
	{
		if (!FPlatformProcess::SupportsMultithreading() || !IsInGameThread())
		{
			return false;
		}

		// PreInit declares this in an engine process; the test runner has nothing that does.
		DeclareThreadStage(EStageKind::CpuThread, TEXT("GameThread"));
		return true;
	}

	// No frame-complete publish needed: every node is driven here and writing is done before measuring.
	static bool Measure(uint64 FrameCounter, FDecodedFrame& Decoded, FStagePeriods& Periods)
	{
		return DecodeFrame(FrameCounter + 1, Decoded) && ComputeStagePeriods(Decoded, Periods);
	}

	static FStage const* FindStage(FStagePeriods const& Periods, FStageId Id)
	{
		return Periods.Stages.FindByPredicate([Id](FStage const& S) { return S.Id == Id; });
	}

	// The stage owns only A and D, but D waits on B -> C on other threads, so recurrence must sweep B and C in.
	TEST_CASE_NAMED(FTaskTimingStageRecurrence, "System::Core::Tasks::TimingStages::RecurrenceCrossesThreads", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId RHIStage = RegisterStage(EStageKind::CpuThread, TEXT("TestRHI"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		// StartFrame opened the frame root at Cycles64(), so a literal timestamp would sit far in its past.
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle A, B, C, D;
		LaunchTask(A, T0 + 10);
		LaunchTask(D, T0 + 20);

		Testing::FVirtualThread RHIThread;
		Testing::FVirtualThread Worker1;
		Testing::FVirtualThread Worker2;

		{
			Testing::FVirtualThreadScope Scope(RHIThread);
			DeclareThreadStage(RHIStage);

			StartTask(A, T0 + 100);
			LaunchTask(B, T0 + 110);
			EndTask(A, T0 + 200);
		}
		{
			Testing::FVirtualThreadScope Scope(Worker1);
			StartTask(B, T0 + 300);
			LaunchTask(C, T0 + 310);
			EndTask(B, T0 + 500);
		}
		{
			Testing::FVirtualThreadScope Scope(Worker2);
			StartTask(C, T0 + 600);
			EndTask(C, T0 + 900);
		}
		{
			Testing::FVirtualThreadScope Scope(RHIThread);
			AddPrerequisite(D, C);
			StartTask(D, T0 + 1000);
			EndTask(D, T0 + 1100);
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));

		FStage const* Stage = FindStage(Periods, RHIStage);
		REQUIRE(Stage != nullptr);

		CHECK(Stage->Recurrence >= 300);

		// A(10) -> B(10) -> C(300) -> D(100): a launch splits the launcher, so C depends only on B's 10 cycles before it.
		CHECK(Stage->Recurrence == 420);
		CHECK(Stage->Recurrence > Stage->Occupancy);
		CHECK(!Stage->bChainBroken);
	}

	// Must work before the thread mints anything, and must return the incumbent on repeat calls, or a thread-loop call would walk the registry to its cap.
	TEST_CASE_NAMED(FTaskTimingStageDeclareByName, "System::Core::Tasks::TimingStages::DeclareThreadStageByName", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Task;
		LaunchTask(Task, T0 + 10);

		FStageId Declared = NoStage;
		FStageId Second   = NoStage;
		int32 NumStagesAfterFirst = 0;
		int32 NumStagesAfterSecond = 0;

		Testing::FVirtualThread Submission;
		{
			Testing::FVirtualThreadScope Scope(Submission);

			Declared = DeclareThreadStage(EStageKind::CpuThread, TEXT("TestSubmission"));
			NumStagesAfterFirst = GetNumStages();

			// A different name on purpose: the incumbent wins, so this must not register a stage.
			Second = DeclareThreadStage(EStageKind::GpuQueue, TEXT("TestSubmissionAgain"));
			NumStagesAfterSecond = GetNumStages();

			StartTask(Task, T0 + 100);
			EndTask(Task, T0 + 300);
		}

		REQUIRE(Declared != NoStage);
		CHECK(Second == Declared);
		CHECK(NumStagesAfterSecond == NumStagesAfterFirst);
		CHECK(GetStageKind(Declared) == EStageKind::CpuThread);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));

		// A lower bound rather than the exact duration: a launch splits the minting node,
		// so the thread's run holds the split fragments too and the stage's span is a little wider than the one task.
		FStage const* Stage = FindStage(Periods, Declared);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes >= 1);
		CHECK(Stage->Recurrence >= 200);
	}

	// A one-node stage, like the display, has no path to walk but must still report the node's duration.
	TEST_CASE_NAMED(FTaskTimingStageSingleNode, "System::Core::Tasks::TimingStages::SingleNodeStage", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId PresentStage = RegisterStage(EStageKind::Present, TEXT("TestSwapchain"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Task;
		LaunchTask(Task, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Task, T0 + 100);
			EndTask(Task, T0 + 200);
		}

		FNodeHandle Swapchain = CreateNode(Task, PresentStage);
		REQUIRE(Swapchain);
		AddPrerequisite(Swapchain, Task);
		SetStartTime(Swapchain, T0 + 200);
		SetEndTime  (Swapchain, T0 + 1866);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));

		FStage const* Stage = FindStage(Periods, PresentStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes == 1);
		CHECK(Stage->FirstNode == Stage->LastNode);
		CHECK(Stage->Recurrence == 1666);
		CHECK(!Stage->bChainBroken);
	}

	// Unjoined nodes in one stage (an unrecorded ordering) make the measure under-read, which must be flagged rather than believed.
	TEST_CASE_NAMED(FTaskTimingStageBrokenChain, "System::Core::Tasks::TimingStages::BrokenChainDetected", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId LooseStage = RegisterStage(EStageKind::Generic, TEXT("TestLoose"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Anchor;
		LaunchTask(Anchor, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Anchor, T0 + 100);
			EndTask(Anchor, T0 + 200);
		}

		FNodeHandle First = CreateNode(Anchor, LooseStage);
		FNodeHandle Second = CreateNode(Anchor, LooseStage);
		REQUIRE(First);
		REQUIRE(Second);

		SetStartTime(First,  T0 + 300);
		SetEndTime  (First,  T0 + 800);
		SetStartTime(Second, T0 + 900);
		SetEndTime  (Second, T0 + 1400);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));

		FStage const* Stage = FindStage(Periods, LooseStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes == 2);
		CHECK(Stage->Occupancy == 1000);
		CHECK(Stage->bChainBroken);
		CHECK(Periods.NumChainBroken >= 1);
	}

	// Work on a thread with no stage must be left out, not given an invented stage or asserted on.
	TEST_CASE_NAMED(FTaskTimingStageNoneDeclared, "System::Core::Tasks::TimingStages::NoStagesDegradesCleanly", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Task;
		LaunchTask(Task, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Task, T0 + 100);
			EndTask(Task, T0 + 200);
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));

		// Periods.Stages still holds the driving thread's own stage; what must hold is that no worker node reached a stage.
		ComputeStagePeriods(Decoded, Periods);
		for (FStage const& Stage : Periods.Stages)
		{
			CHECK(Stage.Id != NoStage);
		}
	}

	// The stage's latest node is on a branch the sink does not depend on, so the anchor must be the earlier on-path node, not FStage::LastNode.
	TEST_CASE_NAMED(FTaskTimingSplitSideBranch, "System::Core::Tasks::TimingStages::SplitPathSkipsSideBranch", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId BoundStage   = RegisterStage(EStageKind::CpuThread, TEXT("TestSplitBound"));
		static const FStageId DisplayStage = RegisterStage(EStageKind::Present,   TEXT("TestSplitSink"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Root;
		LaunchTask(Root, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Root, T0 + 100);
			EndTask  (Root, T0 + 200);
		}

		FNodeHandle OnPath = CreateNode(Root, BoundStage);
		REQUIRE(OnPath);
		AddPrerequisite(OnPath, Root);
		SetStartTime(OnPath, T0 + 300);
		SetEndTime  (OnPath, T0 + 400);

		FNodeHandle Side = CreateNode(Root, BoundStage);
		REQUIRE(Side);
		AddPrerequisite(Side, Root);
		SetStartTime(Side, T0 + 900);
		SetEndTime  (Side, T0 + 1500);

		FNodeHandle Sink = CreateNode(Root, DisplayStage);
		REQUIRE(Sink);
		AddPrerequisite(Sink, OnPath);
		SetStartTime(Sink, T0 + 500);
		SetEndTime  (Sink, T0 + 600);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));

		const int32 RootNode   = Decoded.Resolve(Root);
		const int32 OnPathNode = Decoded.Resolve(OnPath);
		const int32 SinkNode   = Decoded.Resolve(Sink);
		REQUIRE(RootNode   != INDEX_NONE);
		REQUIRE(OnPathNode != INDEX_NONE);
		REQUIRE(SinkNode   != INDEX_NONE);

		FStage const* Stage = FindStage(Periods, BoundStage);
		REQUIRE(Stage != nullptr);
		REQUIRE(Stage->LastNode == Decoded.Resolve(Side));

		FCriticalPath Path;
		REQUIRE(ComputeCriticalPath(Decoded, SinkNode, Path, RootNode));

		FPathSplit Split;
		REQUIRE(SplitPathAtStage(Decoded, Path, BoundStage, Split));

		CHECK(Split.Anchor != Stage->LastNode);
		CHECK(Split.Anchor == OnPathNode);

		// Root's 100 cycles and the gap before the anchor; the anchor's own duration is not lead work.
		CHECK(Split.LeadWork  == 100);
		CHECK(Split.LeadSlack == 100);
		CHECK(Path.Slack - Split.LeadSlack == 100);
	}

	// The split reproduces the path walk's own accumulation, so lead and trailing slack add back to FCriticalPath::Slack exactly.
	// Includes an overlap (a negative gap, clamped) and an unfinished node (the gap after it runs from the epoch), as a real decode can.
	TEST_CASE_NAMED(FTaskTimingSplitAddsBack, "System::Core::Tasks::TimingStages::SplitPathAddsBackToPathSlack", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId LeadStage    = RegisterStage(EStageKind::Generic,   TEXT("TestSplitLead"));
		static const FStageId MidStage     = RegisterStage(EStageKind::CpuThread, TEXT("TestSplitMid"));
		static const FStageId DisplayStage = RegisterStage(EStageKind::Present,   TEXT("TestSplitFlip"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Root;
		LaunchTask(Root, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Root, T0 + 100);
			EndTask  (Root, T0 + 200);
		}

		FNodeHandle Overlap = CreateNode(Root, LeadStage);
		AddPrerequisite(Overlap, Root);
		SetStartTime(Overlap, T0 + 150);
		SetEndTime  (Overlap, T0 + 500);

		// On the lead side on purpose, where a miscount would be mistaken for residual.
		FNodeHandle Unfinished = CreateNode(Root, LeadStage);
		AddPrerequisite(Unfinished, Overlap);
		SetStartTime(Unfinished, T0 + 600);

		FNodeHandle Mid = CreateNode(Root, MidStage);
		AddPrerequisite(Mid, Unfinished);
		SetStartTime(Mid, T0 + 800);
		SetEndTime  (Mid, T0 + 900);

		FNodeHandle Tail = CreateNode(Root, LeadStage);
		AddPrerequisite(Tail, Mid);
		SetStartTime(Tail, T0 + 1000);
		SetEndTime  (Tail, T0 + 1100);

		FNodeHandle Sink = CreateNode(Root, DisplayStage);
		AddPrerequisite(Sink, Tail);
		SetStartTime(Sink, T0 + 1300);
		SetEndTime  (Sink, T0 + 1400);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));

		const int32 RootNode = Decoded.Resolve(Root);
		const int32 MidNode  = Decoded.Resolve(Mid);
		const int32 SinkNode = Decoded.Resolve(Sink);
		REQUIRE(RootNode != INDEX_NONE);
		REQUIRE(MidNode  != INDEX_NONE);
		REQUIRE(SinkNode != INDEX_NONE);

		FCriticalPath Path;
		REQUIRE(ComputeCriticalPath(Decoded, SinkNode, Path, RootNode));
		REQUIRE(Path.Path.Num() == 6);

		FPathSplit AtMid;
		REQUIRE(SplitPathAtStage(Decoded, Path, MidStage, AtMid));
		CHECK(AtMid.Anchor == MidNode);

		// Root's 100 plus Overlap's 350; the anchor's own duration belongs to neither side of the cut.
		CHECK(AtMid.LeadWork == 450);

		// The pacer subtracts unsigned, so an over-counted lead would read as a residual of nearly 2^64.
		CHECK(AtMid.LeadSlack <= Path.Slack);
		CHECK(Path.Slack - AtMid.LeadSlack == 300);

		// Cut at the sink's own stage, the lead is the whole path, including the epoch-sized gap after Unfinished.
		FPathSplit AtSink;
		REQUIRE(SplitPathAtStage(Decoded, Path, DisplayStage, AtSink));
		CHECK(AtSink.Anchor    == SinkNode);
		CHECK(AtSink.LeadSlack == Path.Slack);
		CHECK(AtSink.LeadWork  == Path.Work - 100);
	}

	// Display-bound (vsync on): the anchor is the flip itself, so the whole slack request lands ahead of it.
	TEST_CASE_NAMED(FTaskTimingSplitDisplayBound, "System::Core::Tasks::TimingStages::SplitPathIsSinkWhenDisplayBound", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId DisplayStage = RegisterStage(EStageKind::Present, TEXT("TestSplitDisplayBound"));
		static const FStageId AbsentStage  = RegisterStage(EStageKind::GpuQueue, TEXT("TestSplitAbsent"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Root;
		LaunchTask(Root, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Root, T0 + 100);
			EndTask  (Root, T0 + 200);
		}

		FNodeHandle Sink = CreateNode(Root, DisplayStage);
		REQUIRE(Sink);
		AddPrerequisite(Sink, Root);
		SetStartTime(Sink, T0 + 300);
		SetEndTime  (Sink, T0 + 1966);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));

		const int32 RootNode = Decoded.Resolve(Root);
		const int32 SinkNode = Decoded.Resolve(Sink);
		REQUIRE(RootNode != INDEX_NONE);
		REQUIRE(SinkNode != INDEX_NONE);

		FCriticalPath Path;
		REQUIRE(ComputeCriticalPath(Decoded, SinkNode, Path, RootNode));

		FPathSplit Split;
		REQUIRE(SplitPathAtStage(Decoded, Path, DisplayStage, Split));

		CHECK(Split.Anchor == SinkNode);
		CHECK(Split.LeadWork == 100);
		CHECK(Split.LeadSlack == Path.Slack);
		CHECK(Path.Slack - Split.LeadSlack == 0);

		// A stage absent from the path must be refused; the pacer then keeps its previous target, so a false success would be silent.
		FPathSplit None;
		CHECK(!SplitPathAtStage(Decoded, Path, AbsentStage, None));
		CHECK(!SplitPathAtStage(Decoded, Path, NoStage, None));
		CHECK(None.Anchor == INDEX_NONE);
	}

	// ComputeStagePeriods shares one topological pass across all stages; the per-stage ComputeCriticalPath is the same walk without the sharing.
	static void CheckStageMatchesOneShot(FDecodedFrame const& Decoded, FStage const& Stage)
	{
		FCriticalPath Reference;
		ComputeCriticalPath(Decoded, Stage.LastNode, Reference, Stage.FirstNode);

		// Outside Catch2, CAPTURE deduces one type for the whole list, and FStageId is not int32.
		CAPTURE(int32(Stage.Id), Stage.FirstNode, Stage.LastNode);
		CHECK(Reference.Result == Stage.Result);
		CHECK(Reference.Work   == Stage.Recurrence);
		CHECK(Reference.Slack  == Stage.Slack);
	}

	TEST_CASE_NAMED(FTaskTimingSharedTopologyMatches, "System::Core::Tasks::TimingStages::SharedTopologyMatchesOneShot", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GameStage    = RegisterStage(EStageKind::CpuThread, TEXT("TestSharedGame"));
		static const FStageId RenderStage  = RegisterStage(EStageKind::CpuThread, TEXT("TestSharedRender"));
		static const FStageId QueueStage   = RegisterStage(EStageKind::GpuQueue,  TEXT("TestSharedQueue"));
		static const FStageId DisplayStage = RegisterStage(EStageKind::Present,   TEXT("TestSharedFlip"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle GameA, GameB, RenderA, RenderB;
		LaunchTask(GameA, T0 + 10);
		LaunchTask(GameB, T0 + 20);
		LaunchTask(RenderA, T0 + 30);
		LaunchTask(RenderB, T0 + 40);

		Testing::FVirtualThread GameLike;
		Testing::FVirtualThread RenderLike;
		Testing::FVirtualThread Worker;

		FNodeHandle Fanout;
		{
			Testing::FVirtualThreadScope Scope(GameLike);
			DeclareThreadStage(GameStage);
			StartTask(GameA, T0 + 100);
			LaunchTask(Fanout, T0 + 120);
			EndTask(GameA, T0 + 300);
		}
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Fanout, T0 + 350);
			EndTask(Fanout, T0 + 700);
		}
		{
			Testing::FVirtualThreadScope Scope(GameLike);
			AddPrerequisite(GameB, Fanout);
			StartTask(GameB, T0 + 750);
			EndTask(GameB, T0 + 800);
		}
		{
			Testing::FVirtualThreadScope Scope(RenderLike);
			DeclareThreadStage(RenderStage);
			AddPrerequisite(RenderA, GameB);
			StartTask(RenderA, T0 + 900);
			EndTask(RenderA, T0 + 1000);

			AddPrerequisite(RenderB, RenderA);
			StartTask(RenderB, T0 + 1100);
			EndTask(RenderB, T0 + 1200);
		}

		FNodeHandle Queued = CreateNode(RenderB, QueueStage);
		REQUIRE(Queued);
		AddPrerequisite(Queued, RenderB);
		SetStartTime(Queued, T0 + 1400);
		SetEndTime  (Queued, T0 + 1900);

		FNodeHandle Flip = CreateNode(Queued, DisplayStage);
		REQUIRE(Flip);
		AddPrerequisite(Flip, Queued);
		SetStartTime(Flip, T0 + 2000);
		SetEndTime  (Flip, T0 + 2100);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));

		REQUIRE(Periods.Stages.Num() >= 4);

		for (FStage const& Stage : Periods.Stages)
		{
			CheckStageMatchesOneShot(Decoded, Stage);
		}

		const int32 FlipNode = Decoded.Resolve(Flip);
		REQUIRE(FlipNode != INDEX_NONE);
		CHECK(Periods.FrameSink == FlipNode);

		FCriticalPath Reference;
		REQUIRE(ComputeCriticalPath(Decoded, FlipNode, Reference));
		CHECK(Periods.FramePath.Result == ECriticalPathResult::Walked);
		CHECK(Periods.FramePath.Work  == Reference.Work);
		CHECK(Periods.FramePath.Slack == Reference.Slack);
		CHECK(Periods.FramePath.Path  == Reference.Path);
		CHECK(Periods.FramePath.Path.Num() > 3);
		CHECK(Periods.FramePath.Path.Last() == FlipNode);
	}

	// With two flips the later one is the frame sink; with none, the stages still measure and only the frame path is absent.
	TEST_CASE_NAMED(FTaskTimingFrameSinkSelection, "System::Core::Tasks::TimingStages::FrameSinkIsLatestFlip", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId WorkStage  = RegisterStage(EStageKind::CpuThread, TEXT("TestSinkWork"));
		static const FStageId EarlyFlip  = RegisterStage(EStageKind::Present,   TEXT("TestSinkEarlyFlip"));
		static const FStageId LateFlip   = RegisterStage(EStageKind::Present,   TEXT("TestSinkLateFlip"));

		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			FNodeHandle Task;
			LaunchTask(Task, T0 + 10);

			Testing::FVirtualThread Thread;
			{
				Testing::FVirtualThreadScope Scope(Thread);
				DeclareThreadStage(WorkStage);
				StartTask(Task, T0 + 100);
				EndTask  (Task, T0 + 200);
			}

			FNodeHandle Early = CreateNode(Task, EarlyFlip);
			REQUIRE(Early);
			AddPrerequisite(Early, Task);
			SetStartTime(Early, T0 + 300);
			SetEndTime  (Early, T0 + 400);

			FNodeHandle Late = CreateNode(Task, LateFlip);
			REQUIRE(Late);
			AddPrerequisite(Late, Task);
			SetStartTime(Late, T0 + 500);
			SetEndTime  (Late, T0 + 900);

			FDecodedFrame Decoded;
			FStagePeriods Periods;
			REQUIRE(Measure(Frame, Decoded, Periods));

			CHECK(Periods.FrameSink == Decoded.Resolve(Late));
			CHECK(Periods.FramePath.Result == ECriticalPathResult::Walked);
			CHECK(Periods.FramePath.Path.Last() == Decoded.Resolve(Late));
		}

		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			FNodeHandle First, Second;
			LaunchTask(First, T0 + 10);
			LaunchTask(Second, T0 + 20);

			Testing::FVirtualThread Thread;
			{
				Testing::FVirtualThreadScope Scope(Thread);
				DeclareThreadStage(WorkStage);
				StartTask(First, T0 + 100);
				EndTask  (First, T0 + 200);

				AddPrerequisite(Second, First);
				StartTask(Second, T0 + 300);
				EndTask  (Second, T0 + 400);
			}

			FDecodedFrame Decoded;
			FStagePeriods Periods;
			REQUIRE(Measure(Frame, Decoded, Periods));

			CHECK(Periods.FrameSink == INDEX_NONE);
			CHECK(Periods.FramePath.Path.Num() == 0);
			CHECK(Periods.FramePath.Work == 0);
			CHECK(FindStage(Periods, WorkStage) != nullptr);
		}
	}

	// Scratch outlives a call and each query must restore Distance to unreachable, so an unrestored entry poisons later queries.
	TEST_CASE_NAMED(FTaskTimingScratchReuse, "System::Core::Tasks::TimingStages::ScratchSurvivesReuse", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId ReuseStage = RegisterStage(EStageKind::CpuThread, TEXT("TestReuse"));

		auto DriveChain = [](int32 Length, FDecodedFrame& Decoded, FStagePeriods& Periods)
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			TArray<FNodeHandle> Tasks;
			for (int32 At = 0; At < Length; ++At)
			{
				FNodeHandle Task;
				LaunchTask(Task, T0 + 10 + uint64(At));
				Tasks.Add(Task);
			}

			Testing::FVirtualThread Thread;
			{
				Testing::FVirtualThreadScope Scope(Thread);
				DeclareThreadStage(ReuseStage);

				for (int32 At = 0; At < Length; ++At)
				{
					if (At > 0)
					{
						AddPrerequisite(Tasks[At], Tasks[At - 1]);
					}
					StartTask(Tasks[At], T0 + 1000 + uint64(At) * 200);
					EndTask  (Tasks[At], T0 + 1100 + uint64(At) * 200);
				}
			}

			return Measure(Frame, Decoded, Periods);
		};

		// Grow, shrink well below the high-water mark, then grow past it again.
		for (int32 Length : { 4, 40, 6, 90 })
		{
			FDecodedFrame Decoded;
			FStagePeriods Periods;
			REQUIRE(DriveChain(Length, Decoded, Periods));

			FStage const* Stage = FindStage(Periods, ReuseStage);
			REQUIRE(Stage != nullptr);
			CAPTURE(Length);

			FStagePeriods Again;
			REQUIRE(ComputeStagePeriods(Decoded, Again));

			FStage const* Repeat = FindStage(Again, ReuseStage);
			REQUIRE(Repeat != nullptr);
			CHECK(Repeat->Recurrence == Stage->Recurrence);
			CHECK(Repeat->Slack      == Stage->Slack);
			CHECK(Repeat->Result     == Stage->Result);

			for (FStage const& Each : Periods.Stages)
			{
				CheckStageMatchesOneShot(Decoded, Each);
			}
		}
	}

	// The stage's last node precedes its first in topological order, which the shared pass must answer as Unreachable from rank alone.
	TEST_CASE_NAMED(FTaskTimingRankWindowEarlyOut, "System::Core::Tasks::TimingStages::BackwardsStageIsUnreachable", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId BackwardsStage = RegisterStage(EStageKind::Generic, TEXT("TestBackwards"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Anchor;
		LaunchTask(Anchor, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Anchor, T0 + 100);
			EndTask  (Anchor, T0 + 200);
		}

		FNodeHandle Upstream = CreateNode(Anchor, BackwardsStage);
		REQUIRE(Upstream);
		AddPrerequisite(Upstream, Anchor);
		SetStartTime(Upstream, T0 + 900);
		SetEndTime  (Upstream, T0 + 2000);

		FNodeHandle Downstream = CreateNode(Upstream, BackwardsStage);
		REQUIRE(Downstream);
		AddPrerequisite(Downstream, Upstream);
		SetStartTime(Downstream, T0 + 300);
		SetEndTime  (Downstream, T0 + 400);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		Measure(Frame, Decoded, Periods);

		FStage const* Stage = FindStage(Periods, BackwardsStage);
		REQUIRE(Stage != nullptr);
		REQUIRE(Stage->FirstNode == Decoded.Resolve(Downstream));
		REQUIRE(Stage->LastNode  == Decoded.Resolve(Upstream));

		CHECK(Stage->Result == ECriticalPathResult::Unreachable);
		CHECK(Stage->Recurrence == 0);

		// Occupancy is still counted, so the stage reports as an under-read rather than as idle.
		CHECK(Stage->Occupancy == 1200);
		CHECK(Stage->bChainBroken);
		CHECK(Periods.NumChainBroken >= 1);

		CheckStageMatchesOneShot(Decoded, *Stage);
	}

	// A cycle (only a wrong decode produces one) must not abort the measure: walked stages report Cycle, single-node stages still report.
	TEST_CASE_NAMED(FTaskTimingCyclicFrame, "System::Core::Tasks::TimingStages::CyclicFrameStillReports", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId CyclicStage = RegisterStage(EStageKind::CpuThread, TEXT("TestCyclic"));
		static const FStageId LoneStage   = RegisterStage(EStageKind::Present,   TEXT("TestCyclicLone"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle First, Second;
		LaunchTask(First, T0 + 10);
		LaunchTask(Second, T0 + 20);

		Testing::FVirtualThread Thread;
		{
			Testing::FVirtualThreadScope Scope(Thread);
			DeclareThreadStage(CyclicStage);

			AddPrerequisite(Second, First);
			AddPrerequisite(First, Second);

			StartTask(First,  T0 + 100);
			EndTask  (First,  T0 + 200);
			StartTask(Second, T0 + 300);
			EndTask  (Second, T0 + 400);
		}

		FNodeHandle Lone = CreateNode(Second, LoneStage);
		REQUIRE(Lone);
		SetStartTime(Lone, T0 + 500);
		SetEndTime  (Lone, T0 + 700);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		CHECK(ComputeStagePeriods(Decoded, Periods));

		FStage const* Cyclic = FindStage(Periods, CyclicStage);
		REQUIRE(Cyclic != nullptr);
		CHECK(Cyclic->Result == ECriticalPathResult::Cycle);
		CHECK(Cyclic->Recurrence == 0);

		FStage const* SingleNode = FindStage(Periods, LoneStage);
		REQUIRE(SingleNode != nullptr);
		CHECK(SingleNode->Result == ECriticalPathResult::Walked);
		CHECK(SingleNode->Recurrence == 200);

		CHECK(Periods.FrameSink == Decoded.Resolve(Lone));
		CHECK(Periods.FramePath.Result == ECriticalPathResult::Cycle);

		FCriticalPath Reference;
		CHECK(!ComputeCriticalPath(Decoded, Decoded.Resolve(Lone), Reference));
		CHECK(Reference.Result == ECriticalPathResult::Cycle);
	}

	// Brute-force edge relaxation sharing nothing with the walk; returns the minimum slack, or -1 for an unreached sink.
	static int64 OracleSlack(FDecodedFrame const& Frame, int32 StartNode, int32 SinkNode)
	{
		const int32 NumNodes = Frame.NumNodes();

		TArray<int64> Distance;
		Distance.Init(MAX_int64, NumNodes);
		Distance[StartNode] = 0;

		for (int32 Pass = 0; Pass < NumNodes; ++Pass)
		{
			bool bChanged = false;
			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				for (uint32 Slot = Frame.EdgeOffsets[Node]; Slot < Frame.EdgeOffsets[Node + 1]; ++Slot)
				{
					const int32 Source = int32(Frame.EdgeSources[Slot]);
					if (Distance[Source] == MAX_int64)
					{
						continue;
					}

					// Same clamp as the walk: a node with no start record reads as 0, and an unclamped gap would win every comparison.
					const int64 Gap     = int64(Frame.StartCycles[Node]) - int64(Frame.EndCycles[Source]);
					const int64 Reached = Distance[Source] + FMath::Max<int64>(Gap, 0);
					if (Reached < Distance[Node])
					{
						Distance[Node] = Reached;
						bChanged = true;
					}
				}
			}

			if (!bChanged)
			{
				break;
			}
		}

		return (Distance[SinkNode] == MAX_int64) ? -1 : Distance[SinkNode];
	}

	// Work is checked against the returned path rather than an oracle, because paths tied on slack can differ in work.
	static void CheckPathAddsUp(FDecodedFrame const& Frame, FCriticalPath const& Path, int32 StartNode, int32 SinkNode)
	{
		REQUIRE(Path.Path.Num() > 0);
		CHECK(Path.Path[0]     == StartNode);
		CHECK(Path.Path.Last() == SinkNode);

		uint64 Work  = 0;
		uint64 Slack = 0;
		for (int32 At = 0; At < Path.Path.Num(); ++At)
		{
			const int32  Node      = Path.Path[At];
			const uint64 NodeStart = Frame.StartCycles[Node];
			const uint64 NodeEnd   = Frame.EndCycles[Node];

			Work += (NodeStart && NodeEnd && NodeEnd >= NodeStart) ? NodeEnd - NodeStart : 0;

			if (At == 0)
			{
				continue;
			}

			const int32 Previous = Path.Path[At - 1];

			bool bIsEdge = false;
			for (uint32 Slot = Frame.EdgeOffsets[Node]; Slot < Frame.EdgeOffsets[Node + 1]; ++Slot)
			{
				bIsEdge |= int32(Frame.EdgeSources[Slot]) == Previous;
			}
			CHECK(bIsEdge);

			Slack += uint64(FMath::Max<int64>(int64(NodeStart) - int64(Frame.EndCycles[Previous]), 0));
		}

		CHECK(Path.Work  == Work);
		CHECK(Path.Slack == Slack);
	}

	// The shared pass carries hand-restored state between queries; random graphs cover the shapes nobody thought to build.
	TEST_CASE_NAMED(FTaskTimingRandomGraphs, "System::Core::Tasks::TimingStages::RandomGraphsMatchOracle", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId FuzzStages[] =
		{
			RegisterStage(EStageKind::CpuThread, TEXT("TestFuzzCpu")),
			RegisterStage(EStageKind::GpuQueue,  TEXT("TestFuzzQueue")),
			RegisterStage(EStageKind::Present,   TEXT("TestFuzzFlip")),
		};

		// FVirtualThread is non-movable, so index through pointers.
		Testing::FVirtualThread ThreadA, ThreadB, ThreadC, ThreadD, ThreadE;
		Testing::FVirtualThread* const AllThreads[] = { &ThreadA, &ThreadB, &ThreadC, &ThreadD, &ThreadE };
		bool bDeclared[UE_ARRAY_COUNT(AllThreads)] = {};

		int32 NumMeasured = 0;
		for (int32 Seed = 1; Seed <= 24; ++Seed)
		{
			CAPTURE(Seed);
			FRandomStream Rng(Seed);

			const int32 NumTasks   = Rng.RandRange(6, 90);
			const int32 NumThreads = Rng.RandRange(2, int32(UE_ARRAY_COUNT(AllThreads)));

			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			// Reverse launch puts prerequisites at higher node indices, covering the case where the topological sort cannot be skipped.
			const bool bReverseLaunch = (Seed % 2) == 0;
			CAPTURE(bReverseLaunch);

			TArray<FNodeHandle> Tasks;
			Tasks.SetNum(NumTasks);
			for (int32 At = 0; At < NumTasks; ++At)
			{
				LaunchTask(Tasks[bReverseLaunch ? NumTasks - 1 - At : At], T0 + 10 + uint64(At));
			}

			for (int32 At = 0; At < NumTasks; ++At)
			{
				const int32 Which = Rng.RandRange(0, NumThreads - 1);
				Testing::FVirtualThreadScope Scope(*AllThreads[Which]);

				if (!bDeclared[Which])
				{
					DeclareThreadStage(FuzzStages[Which % int32(UE_ARRAY_COUNT(FuzzStages))]);
					bDeclared[Which] = true;
				}

				// Prerequisites only from lower indices keep the graph acyclic.
				const int32 NumPrerequisites = Rng.RandRange(0, 2);
				for (int32 Each = 0; Each < NumPrerequisites && At > 0; ++Each)
				{
					AddPrerequisite(Tasks[At], Tasks[Rng.RandRange(0, At - 1)]);
				}

				// Timestamps ignore the edges, so negative gaps exercise the clamp.
				const uint64 Start = T0 + 1000 + uint64(At) * 200 + uint64(Rng.RandRange(0, 500));
				StartTask(Tasks[At], Start);
				EndTask  (Tasks[At], Start + uint64(Rng.RandRange(1, 300)));
			}

			FDecodedFrame Decoded;
			REQUIRE(DecodeFrame(Frame + 1, Decoded));

			const int32 NumNodes = Decoded.NumNodes();
			REQUIRE(NumNodes > 0);
			REQUIRE(Decoded.RootNode != INDEX_NONE);

			for (int32 Query = 0; Query < 8; ++Query)
			{
				const int32 StartNode = (Query == 0) ? Decoded.RootNode : Rng.RandRange(0, NumNodes - 1);
				const int32 SinkNode  = Rng.RandRange(0, NumNodes - 1);
				CAPTURE(Query, StartNode, SinkNode);

				FCriticalPath Path;
				const bool bWalked = ComputeCriticalPath(Decoded, SinkNode, Path, StartNode);

				const int64 Expected = OracleSlack(Decoded, StartNode, SinkNode);
				if (Expected < 0)
				{
					CHECK(!bWalked);
					CHECK(Path.Result == ECriticalPathResult::Unreachable);
					CHECK(Path.Path.Num() == 0);
				}
				else
				{
					CHECK(bWalked);
					CHECK(Path.Result == ECriticalPathResult::Walked);
					CHECK(Path.Slack  == uint64(Expected));
					CheckPathAddsUp(Decoded, Path, StartNode, SinkNode);
				}
			}

			// Fails legitimately when random timestamps chain-break every stage, so the count is checked after the loop.
			FStagePeriods Periods;
			if (!ComputeStagePeriods(Decoded, Periods))
			{
				continue;
			}
			++NumMeasured;

			for (FStage const& Stage : Periods.Stages)
			{
				CheckStageMatchesOneShot(Decoded, Stage);

				CAPTURE(int32(Stage.Id), Stage.FirstNode, Stage.LastNode);
				const int64 Expected = OracleSlack(Decoded, Stage.FirstNode, Stage.LastNode);
				if (Expected < 0)
				{
					CHECK(Stage.Result == ECriticalPathResult::Unreachable);
				}
				else
				{
					CHECK(Stage.Result == ECriticalPathResult::Walked);
					CHECK(Stage.Slack  == uint64(Expected));
				}
			}

			if (Periods.FrameSink != INDEX_NONE && Periods.FramePath.Result == ECriticalPathResult::Walked)
			{
				CHECK(Periods.FramePath.Slack == uint64(OracleSlack(Decoded, Decoded.RootNode, Periods.FrameSink)));
				CheckPathAddsUp(Decoded, Periods.FramePath, Decoded.RootNode, Periods.FrameSink);
			}

			// Same frame again, over scratch the first call left behind.
			FStagePeriods Again;
			REQUIRE(ComputeStagePeriods(Decoded, Again));
			REQUIRE(Again.Stages.Num() == Periods.Stages.Num());
			for (int32 At = 0; At < Again.Stages.Num(); ++At)
			{
				CHECK(Again.Stages[At].Recurrence == Periods.Stages[At].Recurrence);
				CHECK(Again.Stages[At].Slack      == Periods.Stages[At].Slack);
				CHECK(Again.Stages[At].Result     == Periods.Stages[At].Result);
			}
		}

		// Guards the generator: if this trips, the seeds stopped producing measurable frames and the loop checks nothing.
		CHECK(NumMeasured >= 20);
	}

	// The shape FRHICommandListExecutor::FTaskPipe records: an appended item launches no task, so without a per-item node the path routes around the producer.
	// Each item must depend on the producer's work up to its own enqueue and no further.
	TEST_CASE_NAMED(FTaskTimingPipeAppend, "System::Core::Tasks::TimingStages::PipeAppendKeepsProducerEdge", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		// Stands in for a command list's DispatchEvent, complete before the pipe would read its handle.
		FNodeHandle Prereq;
		LaunchTask(Prereq, T0 + 5);

		Testing::FVirtualThread Other;
		{
			Testing::FVirtualThreadScope Scope(Other);
			StartTask(Prereq, T0 + 10);
			EndTask  (Prereq, T0 + 20);
		}

		FNodeHandle Producer;
		LaunchTask(Producer, T0 + 30);

		FNodeHandle Item1, Item2, Executor;
		FNodeHandle ProducerFirst, ProducerMiddle, ProducerLast;

		Testing::FVirtualThread RenderLike;
		Testing::FVirtualThread Worker;

		{
			Testing::FVirtualThreadScope Scope(RenderLike);
			StartTask(Producer, T0 + 100);

			// First enqueue: mints the item, then launches the executor task.
			ProducerFirst = Producer;
			LaunchTask(Item1, T0 + 110);
			LaunchTask(Executor, T0 + 120);

			// Second enqueue appends: the item is minted but no task is launched.
			ProducerMiddle = Producer;
			LaunchTask(Item2, T0 + 200);

			ProducerLast = Producer;
			EndTask(Producer, T0 + 300);
		}
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Executor, T0 + 400);

			StartTask(Item1, T0 + 410);
			EndTask  (Item1, T0 + 500);

			// An appended item's prerequisites never reach the task graph, so the executing thread records the edge.
			AddPrerequisite(Item2, Prereq);
			StartTask(Item2, T0 + 510);
			EndTask  (Item2, T0 + 600);

			EndTask(Executor, T0 + 610);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		auto HasPrereq = [&Decoded](FNodeHandle Target, FNodeHandle Source)
		{
			const int32 TargetNode = Decoded.Resolve(Target);
			const int32 SourceNode = Decoded.Resolve(Source);
			return TargetNode != INDEX_NONE
				&& SourceNode != INDEX_NONE
				&& Decoded.GetPrerequisites(TargetNode).Contains(uint32(SourceNode));
		};

		CHECK(HasPrereq(Item1, ProducerFirst));
		CHECK(HasPrereq(Item2, ProducerMiddle));
		CHECK(!HasPrereq(Item1, ProducerMiddle));
		CHECK(!HasPrereq(Item1, ProducerLast));
		CHECK(!HasPrereq(Item2, ProducerFirst));
		CHECK(HasPrereq(Item2, Prereq));

		// Item2 starts inside the executor's continuation, which hangs off the end of Item1, so the items stay ordered with no pipe edge.
		const int32 Item2Node = Decoded.Resolve(Item2);
		REQUIRE(Item2Node != INDEX_NONE);

		bool bOrderedAfterItem1 = false;
		for (uint32 Source : Decoded.GetPrerequisites(Item2Node))
		{
			bOrderedAfterItem1 |= Decoded.GetPrerequisites(int32(Source)).Contains(uint32(Decoded.Resolve(Item1)));
		}
		CHECK(bOrderedAfterItem1);
	}

	// A batch-only node measures slack from the first enqueue; a node per command lets the walk find the tightest gap from the producer.
	// Pins the decoder and walk semantics only, not the pipe code that emits the per-command nodes.
	TEST_CASE_NAMED(FTaskTimingBatchItemSlack, "System::Core::Tasks::TimingStages::BatchItemsTightenProducerSlack", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		Testing::FVirtualThread RenderLike;

		uint64 SlackBatchOnly = 0;
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			FNodeHandle Batch;
			LaunchTask(Batch, T0 + 100);
			{
				Testing::FVirtualThreadScope Scope(RenderLike);
				StartTask(Batch, T0 + 1000);
				EndTask  (Batch, T0 + 1070);
			}

			FDecodedFrame Decoded;
			REQUIRE(DecodeFrame(Frame + 1, Decoded));
			REQUIRE(Decoded.bComplete);
			CHECK(Decoded.DesyncSlot == INDEX_NONE);

			FCriticalPath Path;
			REQUIRE(ComputeCriticalPath(Decoded, Decoded.Resolve(Batch), Path));
			CHECK(Path.Slack == 900);
			SlackBatchOnly = Path.Slack;
		}

		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			FNodeHandle Item1, Item2, Item3, Batch;
			LaunchTask(Item1, T0 + 100);
			LaunchTask(Batch, T0 + 110);
			LaunchTask(Item2, T0 + 500);
			LaunchTask(Item3, T0 + 900);
			{
				Testing::FVirtualThreadScope Scope(RenderLike);
				StartTask(Batch, T0 + 1000);
				StartTask(Item1, T0 + 1010);
				EndTask  (Item1, T0 + 1020);
				StartTask(Item2, T0 + 1030);
				EndTask  (Item2, T0 + 1040);
				StartTask(Item3, T0 + 1050);
				EndTask  (Item3, T0 + 1060);
				EndTask  (Batch, T0 + 1070);
			}

			FDecodedFrame Decoded;
			REQUIRE(DecodeFrame(Frame + 1, Decoded));
			REQUIRE(Decoded.bComplete);
			CHECK(Decoded.DesyncSlot == INDEX_NONE);

			// Batch now names the continuation resumed after Item3, the batch's last node.
			FCriticalPath Path;
			REQUIRE(ComputeCriticalPath(Decoded, Decoded.Resolve(Batch), Path));
			CHECK(Path.Slack == 150);
			CHECK(Path.Slack < SlackBatchOnly);
			CHECK(Path.Path.Contains(Decoded.Resolve(Item3)));
			CHECK(!Path.Path.Contains(Decoded.Resolve(Item1)));
		}
	}

	// A stamped stage must follow its work across the continuations a launch, a nested task and a pause mint, or it covers only the prologue.
	TEST_CASE_NAMED(FTaskTimingStampedStage, "System::Core::Tasks::TimingStages::TaskStampedStageCoversContinuations", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId DispatchStage = RegisterStage(EStageKind::CpuThread, TEXT("TestDispatch"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Item, Nested, Child;
		LaunchTask(Item,   T0 + 10);
		LaunchTask(Nested, T0 + 20);

		Testing::FVirtualThread Worker;
		Testing::FVirtualThread Other;

		{
			// The stamp must come from this thread before the launch: the decoder propagates it in replay order.
			Testing::FVirtualThreadScope Scope(Worker);
			SetNodeStage(Item, DispatchStage);

			StartTask(Item, T0 + 100);
			LaunchTask(Child, T0 + 110);

			StartTask(Nested, T0 + 150);
			EndTask  (Nested, T0 + 200);

			PauseTask(Item, T0 + 250);
		}
		{
			Testing::FVirtualThreadScope Scope(Other);
			StartTask(Child, T0 + 260);
			EndTask  (Child, T0 + 300);
		}
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Item, T0 + 400);
			EndTask  (Item, T0 + 500);
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		FStage const* Stage = FindStage(Periods, DispatchStage);
		REQUIRE(Stage != nullptr);

		// The stamped node plus the continuations from the launch, the nested task ending, and the pause.
		CHECK(Stage->NumNodes == 4);

		// 10 + 40 + 50 + 100, excluding the nested task's own 50.
		CHECK(Stage->Occupancy == 200);

		// The nested task lies between the stage's first and last nodes, so it counts toward recurrence though not occupancy.
		CHECK(Stage->Recurrence == 250);
		CHECK(Stage->Result == ECriticalPathResult::Walked);
		CHECK(!Stage->bChainBroken);
	}

	// The r.RHIThread.Enable 2 shape: a serial stage stamped item by item onto whichever pool thread runs it, ordered only by edges.
	// Unrelated work later run on the first item's worker must stay out of the stage.
	TEST_CASE_NAMED(FTaskTimingStampedStageAcrossThreads, "System::Core::Tasks::TimingStages::StampedStageCrossesThreads", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId TaskModeStage = RegisterStage(EStageKind::CpuThread, TEXT("TestRHITasks"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Item1, Item2, Parallel, Unrelated;
		LaunchTask(Item1, T0 + 10);
		LaunchTask(Item2, T0 + 20);

		Testing::FVirtualThread WorkerA;
		Testing::FVirtualThread WorkerB;
		Testing::FVirtualThread WorkerC;

		{
			Testing::FVirtualThreadScope Scope(WorkerA);
			SetNodeStage(Item1, TaskModeStage);

			StartTask (Item1,     T0 + 100);
			LaunchTask(Parallel,  T0 + 110);
			LaunchTask(Unrelated, T0 + 120);
			EndTask   (Item1,     T0 + 200);
		}
		{
			Testing::FVirtualThreadScope Scope(WorkerC);
			StartTask(Parallel, T0 + 300);
			EndTask  (Parallel, T0 + 450);
		}
		{
			Testing::FVirtualThreadScope Scope(WorkerA);
			StartTask(Unrelated, T0 + 220);
			EndTask  (Unrelated, T0 + 400);
		}
		{
			Testing::FVirtualThreadScope Scope(WorkerB);
			AddPrerequisite(Item2, Parallel);
			SetNodeStage(Item2, TaskModeStage);

			StartTask(Item2, T0 + 500);
			EndTask  (Item2, T0 + 700);
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		FStage const* Stage = FindStage(Periods, TaskModeStage);
		REQUIRE(Stage != nullptr);

		// The first item's two launches split it into three nodes; the second is whole.
		CHECK(Stage->NumNodes == 4);
		CHECK(Stage->Occupancy == 300);

		// 10 to the first launch, 150 in the parallel job, 200 in the second item.
		CHECK(Stage->Recurrence == 360);
		CHECK(Stage->Result == ECriticalPathResult::Walked);
		CHECK(!Stage->bChainBroken);

		const int32 UnrelatedNode = Decoded.Resolve(Unrelated);
		REQUIRE(UnrelatedNode != INDEX_NONE);
		CHECK(Decoded.NodeStage[UnrelatedNode] == NoStage);
	}

	// A swapchain wait inside a GPU batch is not GPU work: PauseNode splits the batch so each span keeps its measured start and the gap reads as slack.
	// PauseTask cannot serve, because the interrupt thread times the batch with no task on its stack, no stage, and every queue to service.
	struct FPausedGpuBatch
	{
		FNodeHandle Submit;
		FNodeHandle First;         // the batch up to the wait
		FNodeHandle Continuation;  // the batch after it
		FNodeHandle Swapchain;
	};

	static FPausedGpuBatch DriveGpuBatchWithWait(uint64 T0
		, FStageId GpuStage, FStageId SubmitStage, FStageId PresentStage
		, Testing::FVirtualThread& Submission, Testing::FVirtualThread& Interrupt)
	{
		FPausedGpuBatch Batch;
		LaunchTask(Batch.Submit, T0 + 10);

		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);

			StartTask(Batch.Submit, T0 + 50);

			// Launched then stamped: the batch must be a task in the graph, and one submission thread mints for every queue.
			LaunchTask(Batch.First, T0 + 60);
			SetNodeStage(Batch.First, GpuStage);

			EndTask(Batch.Submit, T0 + 80);
		}
		{
			Testing::FVirtualThreadScope Scope(Interrupt);

			FNodeHandle Node = Batch.First;
			SetStartTime(Node, T0 + 100);
			PauseNode   (Node, GpuStage, T0 + 200); // IdleBegin
			ResumeNode  (Node, T0 + 700);           // IdleEnd
			SetEndTime  (Node, T0 + 800);
			Batch.Continuation = Node;

			Batch.Swapchain = CreateNode(Node, PresentStage);
			AddPrerequisite(Batch.Swapchain, Node);
			SetStartTime(Batch.Swapchain, T0 + 800);
			SetEndTime  (Batch.Swapchain, T0 + 2466);
		}

		return Batch;
	}

	// The wait must leave the stage's work and show up as slack, with neither half of the batch having its start moved.
	TEST_CASE_NAMED(FTaskTimingGpuPauseSlack, "System::Core::Tasks::TimingStages::GpuPauseGapIsSlackNotWork", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GpuStage     = RegisterStage(EStageKind::GpuQueue,  TEXT("TestPauseQueue"));
		static const FStageId SubmitStage  = RegisterStage(EStageKind::CpuThread, TEXT("TestPauseSubmit"));
		static const FStageId PresentStage = RegisterStage(EStageKind::Present,   TEXT("TestPauseFlip"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;

		const FPausedGpuBatch Batch = DriveGpuBatchWithWait(T0, GpuStage, SubmitStage, PresentStage, Submission, Interrupt);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		const int32 FirstNode = Decoded.Resolve(Batch.First);
		const int32 ContNode  = Decoded.Resolve(Batch.Continuation);
		REQUIRE(FirstNode != INDEX_NONE);
		REQUIRE(ContNode  != INDEX_NONE);
		REQUIRE(FirstNode != ContNode);

		CHECK(Decoded.StartCycles[FirstNode] == T0 + 100);
		CHECK(Decoded.EndCycles  [FirstNode] == T0 + 200);
		CHECK(Decoded.StartCycles[ContNode]  == T0 + 700);
		CHECK(Decoded.EndCycles  [ContNode]  == T0 + 800);

		// The decoder draws this edge from the pause record itself, so no call site has to join the halves.
		CHECK(Decoded.GetPrerequisites(ContNode).Contains(uint32(FirstNode)));

		FStage const* Stage = FindStage(Periods, GpuStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes  == 2);
		CHECK(Stage->FirstNode == FirstNode);
		CHECK(Stage->LastNode  == ContNode);

		CHECK(Stage->Occupancy  == 200);
		CHECK(Stage->Recurrence == 200);
		CHECK(Stage->Slack      == 500);
		CHECK(Stage->Result == ECriticalPathResult::Walked);
		CHECK(!Stage->bChainBroken);

		CHECK(Periods.FrameSink == Decoded.Resolve(Batch.Swapchain));
		CHECK(Periods.FramePath.Result == ECriticalPathResult::Walked);
		CHECK(Periods.FramePath.Path.Contains(FirstNode));
		CHECK(Periods.FramePath.Path.Contains(ContNode));
		CHECK(Periods.FramePath.Slack >= 500);
	}

	static void CheckPausedBatchStage(uint64 Frame, FPausedGpuBatch const& Batch, FStageId GpuStage)
	{
		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		const int32 ContNode = Decoded.Resolve(Batch.Continuation);
		REQUIRE(ContNode != INDEX_NONE);
		CHECK(Decoded.NodeStage[ContNode] == GpuStage);

		FStage const* Stage = FindStage(Periods, GpuStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes == 2);
		CHECK(Stage->LastNode == ContNode);
		CHECK(!Stage->bChainBroken);
	}

	// The continuation's stage rides in the pause record: the stamp lives in another thread's stream, and streams replay in slot order.
	// A continuation left at NoStage silently drops out of the stage, so the queue reads as only its fragment before the first wait.
	TEST_CASE_NAMED(FTaskTimingGpuPauseStamp, "System::Core::Tasks::TimingStages::GpuPauseStampsContinuation", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GpuStage     = RegisterStage(EStageKind::GpuQueue,  TEXT("TestPauseQueue"));
		static const FStageId SubmitStage  = RegisterStage(EStageKind::CpuThread, TEXT("TestPauseSubmit"));
		static const FStageId PresentStage = RegisterStage(EStageKind::Present,   TEXT("TestPauseFlip"));

		// Slots are handed out in construction order, so these two pairs put the stamping thread on either side of the pausing one.
		Testing::FVirtualThread InterruptLow;
		Testing::FVirtualThread SubmissionHigh;
		Testing::FVirtualThread SubmissionLow;
		Testing::FVirtualThread InterruptHigh;

		{
			// The adverse order: the pause is replayed before the stamp it would have inherited.
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const FPausedGpuBatch Batch = DriveGpuBatchWithWait(FPlatformTime::Cycles64()
				, GpuStage, SubmitStage, PresentStage, SubmissionHigh, InterruptLow);

			CheckPausedBatchStage(Frame, Batch, GpuStage);
		}
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const FPausedGpuBatch Batch = DriveGpuBatchWithWait(FPlatformTime::Cycles64()
				, GpuStage, SubmitStage, PresentStage, SubmissionLow, InterruptHigh);

			CheckPausedBatchStage(Frame, Batch, GpuStage);
		}
	}

	// Each gap must land where it happened rather than being accumulated off the front of the batch.
	TEST_CASE_NAMED(FTaskTimingGpuPauseTwice, "System::Core::Tasks::TimingStages::GpuPauseTwiceInOneBatch", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GpuStage    = RegisterStage(EStageKind::GpuQueue,  TEXT("TestPauseQueue"));
		static const FStageId SubmitStage = RegisterStage(EStageKind::CpuThread, TEXT("TestPauseSubmit"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Submit, Gpu;
		LaunchTask(Submit, T0 + 10);

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;

		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);

			StartTask(Submit, T0 + 20);
			LaunchTask(Gpu, T0 + 30);
			SetNodeStage(Gpu, GpuStage);
			EndTask(Submit, T0 + 50);
		}

		FNodeHandle Second, Third;
		{
			Testing::FVirtualThreadScope Scope(Interrupt);

			FNodeHandle Node = Gpu;
			SetStartTime(Node, T0 + 100);
			PauseNode   (Node, GpuStage, T0 + 200);
			Second = Node;
			ResumeNode  (Node, T0 + 400);
			PauseNode   (Node, GpuStage, T0 + 600);
			Third = Node;
			ResumeNode  (Node, T0 + 900);
			SetEndTime  (Node, T0 + 1000);
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		const int32 FirstNode  = Decoded.Resolve(Gpu);
		const int32 SecondNode = Decoded.Resolve(Second);
		const int32 ThirdNode  = Decoded.Resolve(Third);
		REQUIRE(FirstNode  != INDEX_NONE);
		REQUIRE(SecondNode != INDEX_NONE);
		REQUIRE(ThirdNode  != INDEX_NONE);

		CHECK(Decoded.GetPrerequisites(SecondNode).Contains(uint32(FirstNode)));
		CHECK(Decoded.GetPrerequisites(ThirdNode).Contains(uint32(SecondNode)));
		CHECK(Decoded.StartCycles[SecondNode] == T0 + 400);
		CHECK(Decoded.StartCycles[ThirdNode]  == T0 + 900);

		FStage const* Stage = FindStage(Periods, GpuStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes == 3);

		// 100 + 200 + 100 of work, and 200 + 300 of waiting between them.
		CHECK(Stage->Occupancy  == 400);
		CHECK(Stage->Recurrence == 400);
		CHECK(Stage->Slack      == 500);
		CHECK(!Stage->bChainBroken);
	}

	// One thread pauses and resumes two queues out of nesting order, which a TLS task stack cannot represent.
	TEST_CASE_NAMED(FTaskTimingGpuPauseInterleaved, "System::Core::Tasks::TimingStages::GpuPauseInterleavesAcrossQueues", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GraphicsStage = RegisterStage(EStageKind::GpuQueue,  TEXT("TestPauseQueue"));
		static const FStageId ComputeStage  = RegisterStage(EStageKind::GpuQueue,  TEXT("TestPauseQueue2"));
		static const FStageId SubmitStage   = RegisterStage(EStageKind::CpuThread, TEXT("TestPauseSubmit"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Submit, Graphics, Compute;
		LaunchTask(Submit, T0 + 10);

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;

		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);

			StartTask(Submit, T0 + 20);
			LaunchTask(Graphics, T0 + 30);
			SetNodeStage(Graphics, GraphicsStage);
			LaunchTask(Compute, T0 + 40);
			SetNodeStage(Compute, ComputeStage);
			EndTask(Submit, T0 + 50);
		}

		FNodeHandle GraphicsCont, ComputeCont;
		{
			Testing::FVirtualThreadScope Scope(Interrupt);

			FNodeHandle G = Graphics;
			FNodeHandle C = Compute;

			SetStartTime(G, T0 + 100);
			SetStartTime(C, T0 + 150);
			PauseNode (G, GraphicsStage, T0 + 300);
			PauseNode (C, ComputeStage,  T0 + 400);
			ResumeNode(C, T0 + 700);
			ResumeNode(G, T0 + 800);
			SetEndTime(G, T0 + 900);
			SetEndTime(C, T0 + 950);

			GraphicsCont = G;
			ComputeCont  = C;
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		// One thread minted both, so each continuation's stage must come from its own record.
		CHECK(Decoded.NodeStage[Decoded.Resolve(GraphicsCont)] == GraphicsStage);
		CHECK(Decoded.NodeStage[Decoded.Resolve(ComputeCont)]  == ComputeStage);

		FStage const* Gfx = FindStage(Periods, GraphicsStage);
		FStage const* Cmp = FindStage(Periods, ComputeStage);
		REQUIRE(Gfx != nullptr);
		REQUIRE(Cmp != nullptr);

		// 200 + 100 of work around a 500 wait.
		CHECK(Gfx->NumNodes   == 2);
		CHECK(Gfx->Occupancy  == 300);
		CHECK(Gfx->Recurrence == 300);
		CHECK(Gfx->Slack      == 500);
		CHECK(!Gfx->bChainBroken);

		// 250 + 250 of work around a 300 wait.
		CHECK(Cmp->NumNodes   == 2);
		CHECK(Cmp->Occupancy  == 500);
		CHECK(Cmp->Recurrence == 500);
		CHECK(Cmp->Slack      == 300);
		CHECK(!Cmp->bChainBroken);
	}

	// An unresumed pause degrades cleanly in the numbers but leaves the continuation with no start, which is why the RHI resumes at batch end.
	TEST_CASE_NAMED(FTaskTimingGpuPauseUnresumed, "System::Core::Tasks::TimingStages::GpuPauseUnresumedHasNoStart", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GpuStage    = RegisterStage(EStageKind::GpuQueue,  TEXT("TestPauseQueue"));
		static const FStageId SubmitStage = RegisterStage(EStageKind::CpuThread, TEXT("TestPauseSubmit"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Submit, Gpu;
		LaunchTask(Submit, T0 + 10);

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;

		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);

			StartTask(Submit, T0 + 20);
			LaunchTask(Gpu, T0 + 30);
			SetNodeStage(Gpu, GpuStage);
			EndTask(Submit, T0 + 50);
		}

		FNodeHandle Continuation;
		{
			Testing::FVirtualThreadScope Scope(Interrupt);

			FNodeHandle Node = Gpu;
			SetStartTime(Node, T0 + 100);
			PauseNode   (Node, GpuStage, T0 + 200);
			SetEndTime  (Node, T0 + 800);
			Continuation = Node;
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);

		const int32 ContNode = Decoded.Resolve(Continuation);
		REQUIRE(ContNode != INDEX_NONE);
		CHECK(Decoded.StartCycles[ContNode] == 0);
		CHECK(Decoded.EndCycles  [ContNode] == T0 + 800);
		CHECK(Decoded.NodeStage  [ContNode] == GpuStage);

		FStage const* Stage = FindStage(Periods, GpuStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes == 2);
		CHECK(Stage->Occupancy  == 100);
		CHECK(Stage->Recurrence == 100);
		CHECK(!Stage->bChainBroken);
	}

	// PauseNode shares SetStart/SetEnd's exemption from the monotonic self-check: one interrupt thread writes every queue's records on separate clocks.
	// Also pins that the self-check's clock skips Mint, whose delta field carries a stage id.
	TEST_CASE_NAMED(FTaskTimingGpuPauseBackwards, "System::Core::Tasks::TimingStages::GpuPauseMayGoBackwards", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GraphicsStage = RegisterStage(EStageKind::GpuQueue, TEXT("TestPauseQueue"));
		static const FStageId ComputeStage  = RegisterStage(EStageKind::GpuQueue, TEXT("TestPauseQueue2"));
		static const FStageId PresentStage  = RegisterStage(EStageKind::Present,  TEXT("TestPauseFlip"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Root;
		LaunchTask(Root, T0 + 10);

		FStreamStats Stats;
		bool bGotStats = false;

		Testing::FVirtualThread Interrupt;
		{
			Testing::FVirtualThreadScope Scope(Interrupt);

			FNodeHandle Graphics = CreateNode(Root, GraphicsStage);
			FNodeHandle Compute  = CreateNode(Root, ComputeStage);
			REQUIRE(Graphics);
			REQUIRE(Compute);

			SetStartTime(Graphics, T0 + 100);
			SetStartTime(Compute,  T0 + 1000);

			// 700 cycles behind the record before it, because the two queues are different clocks.
			PauseNode(Graphics, GraphicsStage, T0 + 300);

			// An untimed Mint between two timed records, carrying a stage id where a delta would go.
			FNodeHandle Swapchain = CreateNode(Root, PresentStage);
			REQUIRE(Swapchain);

			SetEndTime(Compute, T0 + 1200);

			bGotStats = GetStreamStats(Frame + 1, Stats);
		}

		REQUIRE(bGotStats);
		CHECK(Stats.OpCounts[uint32(EOp::PauseNode)] == 1);
		CHECK(Stats.bTimestampsMonotonic);
		CHECK(Stats.LastTimestamp == T0 + 1200);
	}

	// A decode holds another thread's blocks by raw pointer, so a writer lapping the ring onto that slot must not recycle them mid-walk.
	// Which side wins the race varies and both are correct, so this soaks the collision and looks for a desync.
	// A second writer evicts its own list of the same frame while the walk is still under way, which must not run the walk from one list into the other.
	static void SoakRingRecycle(int32 NumWriters)
	{
		// The ring's depth is private to the encoder, so this is the distance that guarantees the collision rather than the depth itself.
		constexpr uint64 RecycleDistance = 16;
		constexpr int32  NumIterations   = 48;

		// Spans many 16 KiB blocks, so there is something to lose and the walk takes a while.
		constexpr int32 NumFatNodes  = 20000;
		constexpr int32 NumThinNodes = 4;

		FEventRef WalkNow    { EEventMode::AutoReset };
		FEventRef WalkStarted{ EEventMode::AutoReset };
		FEventRef WalkDone   { EEventMode::AutoReset };

		std::atomic<bool> bStop{ false };
		uint64 SerialToWalk = 0;

		// Written by the walker and read here only across a signal, so the events order them.
		bool  bWalked    = false;
		bool  bComplete  = false;
		int32 NumDecoded = 0;
		int32 DesyncSlot = 0;

		FThread Walker(TEXT("TimingRecycleSoak"), [&]()
		{
			FDecodedFrame Decoded;
			while (true)
			{
				WalkNow->Wait();
				if (bStop.load(std::memory_order_relaxed))
				{
					return;
				}

				WalkStarted->Trigger();

				bWalked    = DecodeFrame(SerialToWalk, Decoded);
				bComplete  = Decoded.bComplete;
				NumDecoded = Decoded.NumNodes();
				DesyncSlot = Decoded.DesyncSlot;

				WalkDone->Trigger();
			}
		});

		// One for the whole soak: a virtual thread's slot is never recycled.
		TOptional<Testing::FVirtualThread> SecondWriter;
		if (NumWriters > 1)
		{
			SecondWriter.Emplace();
		}

		auto FillFrame = [&SecondWriter](uint64 FrameCounter, int32 NumNodes)
		{
			StartFrame(FrameCounter);

			const uint64 T0 = FPlatformTime::Cycles64();
			FNodeHandle Root;
			LaunchTask(Root, T0 + 10);
			StartTask(Root, T0 + 20);

			auto Fill = [&Root, T0, NumNodes]()
			{
				for (int32 At = 0; At < NumNodes; ++At)
				{
					FNodeHandle Node = CreateNode(Root);
					SetStartTime(Node, T0 + 30);
					SetEndTime(Node, T0 + 40);
					AddPrerequisite(Node, Root);
				}
			};

			Fill();
			EndTask(Root, T0 + 50);

			if (SecondWriter)
			{
				Testing::FVirtualThreadScope Scope(*SecondWriter);
				Fill();
			}
		};

		int32 NumCaptured   = 0;
		int32 NumDesyncs    = 0;
		int32 NumIncomplete = 0;

		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			const uint64 Frame = GTestFrame;
			GTestFrame += RecycleDistance + 1;

			FillFrame(Frame, NumFatNodes);

			SerialToWalk = Frame + 1;
			WalkNow->Trigger();
			WalkStarted->Wait();

			for (uint64 Ahead = 1; Ahead < RecycleDistance; ++Ahead)
			{
				FillFrame(Frame + Ahead, NumThinNodes);
			}

			// Lands on the walked frame's slot; fat, so a block handed back early is overwritten at once rather than sitting in the pool.
			FillFrame(Frame + RecycleDistance, NumFatNodes);

			WalkDone->Wait();

			NumDesyncs += (DesyncSlot != INDEX_NONE) ? 1 : 0;

			// Only meaningful when the walk won the race for every writer; where an eviction won, that thread was dropped from the frame.
			if (bWalked && NumDecoded >= NumWriters * NumFatNodes)
			{
				++NumCaptured;
				NumIncomplete += bComplete ? 0 : 1;
			}
		}

		bStop.store(true, std::memory_order_relaxed);
		WalkNow->Trigger();
		Walker.Join();

		CHECK(NumDesyncs == 0);
		CHECK(NumIncomplete == 0);

		// Otherwise the eviction won every time and the test proved nothing.
		CHECK(NumCaptured > 0);
	}

	TEST_CASE_NAMED(FTaskTimingStageRecycle, "System::Core::Tasks::TimingStages::DecodeSurvivesRingRecycle", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		SoakRingRecycle(1);
	}

	TEST_CASE_NAMED(FTaskTimingStageRecycleTwoWriters, "System::Core::Tasks::TimingStages::DecodeSurvivesRingRecycleByTwoWriters", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		SoakRingRecycle(2);
	}

	// Once the frame a ring's depth newer opens, each thread takes the old frame's slot over as it first writes to the new one, the game thread first.
	// A decode must then refuse the frame: the threads that have not moved yet still name nodes on the ones that have.
	TEST_CASE_NAMED(FTaskTimingStageLapped, "System::Core::Tasks::TimingStages::DecodeRejectsLappedFrame", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame;
		GTestFrame += FrameRingDepth + 1;

		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		// Minted on the game thread, so the lap takes its node over while the worker's start still names it.
		FNodeHandle Task;
		LaunchTask(Task, T0 + 10);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Task, T0 + 100);
			EndTask(Task, T0 + 200);
		}

		// One frame short of the ring, every thread still holds the frame.
		for (uint64 Ahead = 1; Ahead < FrameRingDepth; ++Ahead)
		{
			StartFrame(Frame + Ahead);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		CHECK(Decoded.bComplete);
		CHECK(Decoded.Resolve(Task) != INDEX_NONE);
		CHECK(Decoded.RootNode != INDEX_NONE);

		// Lands on the frame's slot, taking the game thread's stream over; the worker's has not moved.
		StartFrame(Frame + FrameRingDepth);

		CHECK(!DecodeFrame(Frame + 1, Decoded));
		CHECK(!Decoded.bComplete);
	}

	// A thread can start work inside a task the frame cannot resolve: one minted past an overflowed index space, or by a thread missing from the capture.
	// The replay keeps that task as a placeholder on the thread's stack, so the nested start must not index it.
	TEST_CASE_NAMED(FTaskTimingStageNestedUnderUnresolved, "System::Core::Tasks::TimingStages::NestedStartUnderUnresolvedTask", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Inner;
		LaunchTask(Inner, T0 + 10);

		// The reserved slot belongs to no thread, so this names a node of the frame that resolves to nothing, as an overflowed thread's mint does.
		FNodeHandle Outer(Frame + 1, FNodeHandle::ReservedSlot, 0);

		Testing::FVirtualThread Worker;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			StartTask(Outer, T0 + 100);
			StartTask(Inner, T0 + 200);
			EndTask(Inner, T0 + 300);

			// Ending Inner resumed Outer into a continuation minted on this thread, which does resolve.
			EndTask(Outer, T0 + 400);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		CHECK(Decoded.DesyncSlot == INDEX_NONE);

		const int32 InnerNode = Decoded.Resolve(Inner);
		REQUIRE(InnerNode != INDEX_NONE);
		CHECK(Decoded.StartCycles[InnerNode] == T0 + 200);
		CHECK(Decoded.EndCycles[InnerNode] == T0 + 300);

		const int32 ResumeNode = Decoded.Resolve(Outer);
		REQUIRE(ResumeNode != INDEX_NONE);
		CHECK(Decoded.StartCycles[ResumeNode] == T0 + 300);
		CHECK(Decoded.EndCycles[ResumeNode] == T0 + 400);
		CHECK(Decoded.GetPrerequisites(ResumeNode).Contains(uint32(InnerNode)));
	}

	static void WaitCompleted(FTask const& Task)
	{
		while (!Task.IsCompleted())
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}
	}

	// Filters by op: thread adjacency supplies the same pair whenever two tasks ran back to back on one worker.
	static bool HasEdgeBetween(FDecodedFrame const& Decoded, int32 TargetNode, int32 SourceNode, EOp Op)
	{
		if (TargetNode == INDEX_NONE || SourceNode == INDEX_NONE)
		{
			return false;
		}

		for (uint32 At = Decoded.EdgeOffsets[TargetNode]; At < Decoded.EdgeOffsets[TargetNode + 1]; ++At)
		{
			if (Decoded.EdgeOp[At] == uint8(Op) && Decoded.EdgeSources[At] == uint32(SourceNode))
			{
				return true;
			}
		}
		return false;
	}

	static bool HasEdge(FDecodedFrame const& Decoded, FNodeHandle Target, FNodeHandle Source, EOp Op)
	{
		return HasEdgeBetween(Decoded, Decoded.Resolve(Target), Decoded.Resolve(Source), Op);
	}

	static bool HasPrereqEdge(FDecodedFrame const& Decoded, FNodeHandle Target, FNodeHandle Source)
	{
		return HasEdge(Decoded, Target, Source, EOp::Prereq);
	}

	static FNodeHandle FinalHandle(FTask const& Task)
	{
		return AsGraphEvent(Task)->GetTimingHandle();
	}

	static FNodeHandle CurrentHandle()
	{
		return UE::Tasks::Private::GetCurrentTask()->GetTimingHandle();
	}

	// The settle lets the waiter actually block, so the wait under test is not a completed-already early return.
	static void WaitUntilBlocked(std::atomic<bool> const& bWaiting)
	{
		while (!bWaiting.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}
		FPlatformProcess::SleepNoStats(0.1f);
	}

	// A graphics payload waiting on compute routes the graphics stage's walk through the compute work, shrinking its slack to the true gap.
	struct FCrossQueueFrame
	{
		FNodeHandle G1, C1, G2;
	};

	static FCrossQueueFrame DriveCrossQueueFrame(uint64 T0, bool bJoinEdge
		, FStageId GraphicsStage, FStageId ComputeStage, FStageId SubmitStage
		, Testing::FVirtualThread& Submission, Testing::FVirtualThread& Interrupt)
	{
		FCrossQueueFrame F;
		FNodeHandle Submit;
		LaunchTask(Submit, T0 + 10);

		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);
			StartTask(Submit, T0 + 20);

			F.G1 = CreateNode(Submit, GraphicsStage);
			F.C1 = CreateNode(Submit, ComputeStage);
			AddPrerequisite(F.C1, F.G1);
			F.G2 = CreateNode(Submit, GraphicsStage);
			AddPrerequisite(F.G2, F.G1);
			if (bJoinEdge)
			{
				AddPrerequisite(F.G2, F.C1);
			}

			const FNodeHandle Gate = Submit;
			SplitTask(Submit, T0 + 30);
			AddPrerequisite(F.G1, Gate);
			AddPrerequisite(F.C1, Gate);
			AddPrerequisite(F.G2, Gate);

			EndTask(Submit, T0 + 40);
		}
		{
			Testing::FVirtualThreadScope Scope(Interrupt);
			SetStartTime(F.G1, T0 + 100); SetEndTime(F.G1, T0 + 300);
			SetStartTime(F.C1, T0 + 300); SetEndTime(F.C1, T0 + 700);
			SetStartTime(F.G2, T0 + 800); SetEndTime(F.G2, T0 + 900);
		}
		return F;
	}

	TEST_CASE_NAMED(FTaskTimingGpuCrossQueueWait, "System::Core::Tasks::TimingStages::GpuCrossQueueWaitRoutesThroughCompute", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GraphicsStage = RegisterStage(EStageKind::GpuQueue,  TEXT("TestFenceGraphics"));
		static const FStageId ComputeStage  = RegisterStage(EStageKind::GpuQueue,  TEXT("TestFenceCompute"));
		static const FStageId SubmitStage   = RegisterStage(EStageKind::CpuThread, TEXT("TestFenceSubmit"));

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;

		// With the join edge: G1(200) -> C1(400) -> G2(100), gaps 0 and 100.
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			const FCrossQueueFrame F = DriveCrossQueueFrame(T0, true, GraphicsStage, ComputeStage, SubmitStage, Submission, Interrupt);

			FDecodedFrame Decoded;
			FStagePeriods Periods;
			REQUIRE(Measure(Frame, Decoded, Periods));
			REQUIRE(Decoded.bComplete);
			CHECK(Decoded.DesyncSlot == INDEX_NONE);
			CHECK(HasPrereqEdge(Decoded, F.G2, F.C1));
			CHECK(HasPrereqEdge(Decoded, F.G2, F.G1));

			FStage const* Gfx = FindStage(Periods, GraphicsStage);
			REQUIRE(Gfx != nullptr);
			CHECK(Gfx->NumNodes   == 2);
			CHECK(Gfx->Recurrence == 700);
			CHECK(Gfx->Slack      == 100);
			CHECK(Gfx->Result == ECriticalPathResult::Walked);
			CHECK(!Gfx->bChainBroken);
		}

		// Without the join edge, the compute work reads as graphics slack.
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			const FCrossQueueFrame F = DriveCrossQueueFrame(T0, false, GraphicsStage, ComputeStage, SubmitStage, Submission, Interrupt);

			FDecodedFrame Decoded;
			FStagePeriods Periods;
			REQUIRE(Measure(Frame, Decoded, Periods));
			REQUIRE(Decoded.bComplete);
			CHECK(!HasPrereqEdge(Decoded, F.G2, F.C1));

			FStage const* Gfx = FindStage(Periods, GraphicsStage);
			REQUIRE(Gfx != nullptr);
			CHECK(Gfx->Recurrence == 300);
			CHECK(Gfx->Slack      == 500);
		}
	}

	// Idle segments are pre-minted and chained by the submission thread; the interrupt thread ends one at IdleBegin and starts the next at IdleEnd.
	TEST_CASE_NAMED(FTaskTimingGpuIdleSplitPreminted, "System::Core::Tasks::TimingStages::GpuIdleSplitPremintedReadsAsSlack", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GpuStage     = RegisterStage(EStageKind::GpuQueue,  TEXT("TestSplitQueue"));
		static const FStageId SubmitStage  = RegisterStage(EStageKind::CpuThread, TEXT("TestSplitSubmit"));
		static const FStageId PresentStage = RegisterStage(EStageKind::Present,   TEXT("TestSplitFlip"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Submit, Gate, P1, S0, S1, Swapchain;
		LaunchTask(Submit, T0 + 10);

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;
		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);
			StartTask(Submit, T0 + 20);

			P1 = CreateNode(Submit, GpuStage);
			S0 = CreateNode(Submit, GpuStage);
			S1 = CreateNode(Submit, GpuStage);
			AddPrerequisite(S1, S0);   // the idle pair inside the second payload
			AddPrerequisite(S0, P1);   // the queue chain

			Gate = Submit;
			SplitTask(Submit, T0 + 30);
			AddPrerequisite(P1, Gate);
			AddPrerequisite(S0, Gate);

			EndTask(Submit, T0 + 40);
		}
		{
			Testing::FVirtualThreadScope Scope(Interrupt);
			SetStartTime(P1, T0 + 100); SetEndTime(P1, T0 + 200);
			SetStartTime(S0, T0 + 250); SetEndTime(S0, T0 + 300);   // IdleBegin ends the open segment
			SetStartTime(S1, T0 + 800); SetEndTime(S1, T0 + 900);   // IdleEnd starts the next

			Swapchain = CreateNode(S1, PresentStage);
			AddPrerequisite(Swapchain, S1);
			SetStartTime(Swapchain, T0 + 900);
			SetEndTime  (Swapchain, T0 + 2566);
		}

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame, Decoded, Periods));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot  == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);

		CHECK(HasPrereqEdge(Decoded, S1, S0));
		CHECK(HasPrereqEdge(Decoded, S0, P1));
		CHECK(Decoded.NodeStage[Decoded.Resolve(S0)] == GpuStage);
		CHECK(Decoded.NodeStage[Decoded.Resolve(S1)] == GpuStage);

		// 100 + 50 + 100 of work; the 50 and the 500 between the segments are the queue waiting.
		FStage const* Stage = FindStage(Periods, GpuStage);
		REQUIRE(Stage != nullptr);
		CHECK(Stage->NumNodes   == 3);
		CHECK(Stage->FirstNode  == Decoded.Resolve(P1));
		CHECK(Stage->LastNode   == Decoded.Resolve(S1));
		CHECK(Stage->Occupancy  == 250);
		CHECK(Stage->Recurrence == 250);
		CHECK(Stage->Slack      == 550);
		CHECK(!Stage->bChainBroken);

		// Without the split's end on Gate, the gaps from it would run from the epoch.
		// 630 = 10 to the submission node, 70 to P1, 50 and 500 between the segments, 0 to the flip.
		CHECK(Decoded.EndCycles[Decoded.Resolve(Gate)] == T0 + 30);
		CHECK(Periods.FrameSink == Decoded.Resolve(Swapchain));
		CHECK(Periods.FramePath.Result == ECriticalPathResult::Walked);
		CHECK(Periods.FramePath.Path.Contains(Decoded.Resolve(S1)));
		CHECK(Periods.FramePath.Slack == 630);
	}

	// A graph event dispatched inside a tracked node gets its own node in that frame, on the dispatching thread's stage, and waiters link to it.
	// Uses the clock-read overloads because the dispatch reads the clock itself.
	TEST_CASE_NAMED(FTaskTimingTrackedDispatch, "System::Core::Tasks::TimingStages::TrackedDispatchGivesEventANode", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId GpuStage       = RegisterStage(EStageKind::GpuQueue,  TEXT("TestDispatchQueue"));
		static const FStageId SubmitStage    = RegisterStage(EStageKind::CpuThread, TEXT("TestDispatchSubmit"));
		static const FStageId InterruptStage = RegisterStage(EStageKind::CpuThread, TEXT("TestDispatchInterrupt"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FNodeHandle Submit, Gpu;
		LaunchTask(Submit);

		Testing::FVirtualThread Submission;
		Testing::FVirtualThread Interrupt;
		{
			Testing::FVirtualThreadScope Scope(Submission);
			DeclareThreadStage(SubmitStage);
			StartTask(Submit);
			Gpu = CreateNode(Submit, GpuStage);
			EndTask(Submit);
		}

		FGraphEventRef Event = FGraphEvent::CreateGraphEvent();
		FNodeHandle Before, After;
		{
			Testing::FVirtualThreadScope Scope(Interrupt);
			DeclareThreadStage(InterruptStage);

			SetStartTime(Gpu, FPlatformTime::Cycles64());
			SetEndTime  (Gpu, FPlatformTime::Cycles64());

			// Anchored to the GPU node; the dispatch rewrites Node.
			FNodeHandle Node = CreateNode(Gpu);
			StartTask(Node);
			AddPrerequisite(Node, Gpu);
			Before = Node;
			Event->DispatchSubsequents();
			After = Node;
			EndTask(Node);
		}

		// A CPU-side waiter on the sync point, as FAgcSyncPoint::Wait and the end-of-pipe task are.
		FGraphEventRef Waiter = FFunctionGraphTask::CreateAndDispatchWhenReady([] {}, TStatId(), Event);
		while (!Waiter->IsComplete())
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));

		const FNodeHandle EventNode = Event->GetTimingHandle();
		REQUIRE(EventNode.GetValue() != 0);
		CHECK(EventNode.GetFrameSerial() == Gpu.GetFrameSerial());
		REQUIRE(Decoded.Resolve(EventNode) != INDEX_NONE);
		CHECK(Decoded.NodeStage[Decoded.Resolve(EventNode)] == InterruptStage);
		CHECK(HasEdge(Decoded, EventNode, Before, EOp::InstantNew));
		CHECK(After != Before);
		CHECK(HasEdge(Decoded, After, EventNode, EOp::InstantNew));
		CHECK(Decoded.StartCycles[Decoded.Resolve(EventNode)] == Decoded.EndCycles[Decoded.Resolve(EventNode)]);
		CHECK(HasPrereqEdge(Decoded, Waiter->GetTimingHandle(), EventNode));
	}

	// T2 launches a child, so its handle moves on before it ends; the pipe edge from T1 must be on T2's start node.
	TEST_CASE_NAMED(FTaskTimingPipeChainEdge, "System::Core::Tasks::TimingStages::PipeChainEdgeOnStartNode", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FPipe Pipe{ UE_SOURCE_LOCATION };
		FEventRef Unblock{ EEventMode::ManualReset };

		FTask T1 = Pipe.Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });

		FNodeHandle T2Start, T2After;
		FTask Child;
		FTask T2 = Pipe.Launch(UE_SOURCE_LOCATION, [&T2Start, &T2After, &Child]
		{
			T2Start = UE::Tasks::Private::GetCurrentTask()->GetTimingHandle();
			Child = UE::Tasks::Launch(UE_SOURCE_LOCATION, [] {});
			T2After = UE::Tasks::Private::GetCurrentTask()->GetTimingHandle();
		});

		Unblock->Trigger();

		// Polled rather than waited on, so the game thread does not retract them onto itself.
		WaitCompleted(T1);
		WaitCompleted(T2);
		WaitCompleted(Child);
		CHECK(Pipe.WaitUntilEmpty());

		const FNodeHandle T1Final = AsGraphEvent(T1)->GetTimingHandle();

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		CHECK(T2Start != T2After);
		CHECK(HasPrereqEdge(Decoded, T2Start, T1Final));
		CHECK(!HasPrereqEdge(Decoded, T2After, T1Final));
	}

	// Races piped tasks into the push branch, as System::Core::Tasks::Pipe::PushRaceStress does.
	// A launch continuation has no prerequisites of its own, so a Prereq edge into one is a pipe edge written late.
	TEST_CASE_NAMED(FTaskTimingPipePushRace, "System::Core::Tasks::TimingStages::PipePushRaceKeepsStartNode", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		constexpr int32 NumRounds = 200;
		constexpr int32 TasksPerRound = 5;
		constexpr int32 NumTasks = NumRounds * TasksPerRound;

		TArray<FNodeHandle> Afters;
		TArray<FTask> Children;
		Afters.SetNum(NumTasks);
		Children.SetNum(NumTasks);

		TArray<FTask> Tasks;
		Tasks.Reserve(NumTasks);

		FPipe Pipe{ UE_SOURCE_LOCATION };
		for (int32 Round = 0; Round < NumRounds; ++Round)
		{
			FTaskEvent Trigger{ UE_SOURCE_LOCATION };
			for (int32 At = 0; At < TasksPerRound; ++At)
			{
				const int32 Index = Round * TasksPerRound + At;
				Tasks.Add(Pipe.Launch(UE_SOURCE_LOCATION, [&Afters, &Children, Index]
				{
					Children[Index] = UE::Tasks::Launch(UE_SOURCE_LOCATION, [] {});
					Afters[Index] = UE::Tasks::Private::GetCurrentTask()->GetTimingHandle();
				}, Prerequisites(Trigger), ETaskPriority::BackgroundLow));
			}
			Trigger.Trigger();
		}

		for (int32 Index = 0; Index < NumTasks; ++Index)
		{
			WaitCompleted(Tasks[Index]);
			WaitCompleted(Children[Index]);
		}
		CHECK(Pipe.WaitUntilEmpty());

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		int32 NumUnresolved = 0;
		int32 NumLateEdges = 0;
		for (FNodeHandle After : Afters)
		{
			const int32 Node = Decoded.Resolve(After);
			if (Node == INDEX_NONE)
			{
				++NumUnresolved;
				continue;
			}

			for (uint32 At = Decoded.EdgeOffsets[Node]; At < Decoded.EdgeOffsets[Node + 1]; ++At)
			{
				NumLateEdges += Decoded.EdgeOp[At] == uint8(EOp::Prereq) ? 1 : 0;
			}
		}
		CHECK(NumUnresolved == 0);
		CHECK(NumLateEdges == 0);
	}

	TEST_CASE_NAMED(FTaskTimingEventNodeAtTrigger, "System::Core::Tasks::TimingStages::EventNodeAtTrigger", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FEventRef Unblock{ EEventMode::ManualReset };
		FTask T = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });

		FTaskEvent E{ UE_SOURCE_LOCATION };
		E.AddPrerequisites(T);

		FNodeHandle WBefore, WAfter;
		std::atomic<bool> bWaiting{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&E, &WBefore, &WAfter, &bWaiting]
		{
			WBefore = CurrentHandle();
			E.Trigger();
			bWaiting.store(true, std::memory_order_release);
			E.Wait();
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		Unblock->Trigger();
		WaitCompleted(T);
		WaitCompleted(E);
		WaitCompleted(W);

		const FNodeHandle TFinal = FinalHandle(T);
		const FNodeHandle EFinal = FinalHandle(E);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(Decoded.Resolve(EFinal) != INDEX_NONE);

		// A Launch rather than a fused close: the prerequisite is still pending when the trigger runs.
		CHECK(HasEdge(Decoded, EFinal, WBefore, EOp::Launch));
		CHECK(HasPrereqEdge(Decoded, EFinal, TFinal));
		CHECK(HasPrereqEdge(Decoded, WAfter, EFinal));
	}

	// Triggered from an untracked thread, the event cannot be minted at the trigger, so it is anchored to its prerequisite's frame when it closes.
	TEST_CASE_NAMED(FTaskTimingEventAnchored, "System::Core::Tasks::TimingStages::EventAnchoredOnUntrackedTrigger", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FEventRef Unblock{ EEventMode::ManualReset };
		FTask T = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });

		FTaskEvent E{ UE_SOURCE_LOCATION };
		E.AddPrerequisites(T);

		FNodeHandle WAfter;
		std::atomic<bool> bWaiting{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&E, &WAfter, &bWaiting]
		{
			bWaiting.store(true, std::memory_order_release);
			E.Wait();
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		{
			FThread Trigger(TEXT("UntrackedTrigger"), [&E] { E.Trigger(); });
			Trigger.Join();
		}
		Unblock->Trigger();
		WaitCompleted(T);
		WaitCompleted(E);
		WaitCompleted(W);

		const FNodeHandle TFinal = FinalHandle(T);
		const FNodeHandle EFinal = FinalHandle(E);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(Decoded.Resolve(EFinal) != INDEX_NONE);
		CHECK(HasPrereqEdge(Decoded, EFinal, TFinal));
		CHECK(HasPrereqEdge(Decoded, WAfter, EFinal));
	}

	// Waiting on a collection goes through an internal inline task on whichever worker completes the last prerequisite; it must get a node there.
	TEST_CASE_NAMED(FTaskTimingWaitCollection, "System::Core::Tasks::TimingStages::WaitCollectionLinksThroughInlineTask", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FEventRef Unblock{ EEventMode::ManualReset };
		FTask A = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });
		FTask B = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });

		FNodeHandle WAfter;
		std::atomic<bool> bWaiting{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&A, &B, &WAfter, &bWaiting]
		{
			bWaiting.store(true, std::memory_order_release);
			UE::Tasks::Wait(TArray<FTask>{ A, B });
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		Unblock->Trigger();
		WaitCompleted(A);
		WaitCompleted(B);
		WaitCompleted(W);

		const FNodeHandle AFinal = FinalHandle(A);
		const FNodeHandle BFinal = FinalHandle(B);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		const int32 WNode = Decoded.Resolve(WAfter);
		REQUIRE(WNode != INDEX_NONE);

		// Find the internal waiting task from the waiter: a Prereq source with Prereq edges from both awaited tasks.
		bool bLinked = false;
		for (uint32 At = Decoded.EdgeOffsets[WNode]; At < Decoded.EdgeOffsets[WNode + 1]; ++At)
		{
			if (Decoded.EdgeOp[At] != uint8(EOp::Prereq))
			{
				continue;
			}
			const int32 Waiting = int32(Decoded.EdgeSources[At]);
			bLinked |= HasEdgeBetween(Decoded, Waiting, Decoded.Resolve(AFinal), EOp::Prereq)
			        && HasEdgeBetween(Decoded, Waiting, Decoded.Resolve(BFinal), EOp::Prereq);
		}
		CHECK(bLinked);
	}

	// A deferred inline task runs between tasks on the thread completing its prerequisite, and must still get a node in that frame.
	TEST_CASE_NAMED(FTaskTimingDeferredInline, "System::Core::Tasks::TimingStages::DeferredInlineTaskGetsNode", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FEventRef Unblock{ EEventMode::ManualReset };
		FTask P = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });
		FTask I = UE::Tasks::Launch(UE_SOURCE_LOCATION, [] {}, Prerequisites(P), ETaskPriority::Default, EExtendedTaskPriority::Inline);

		Unblock->Trigger();
		WaitCompleted(P);
		WaitCompleted(I);

		const FNodeHandle PFinal = FinalHandle(P);
		const FNodeHandle IFinal = FinalHandle(I);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(Decoded.Resolve(IFinal) != INDEX_NONE);
		CHECK(HasPrereqEdge(Decoded, IFinal, PFinal));
	}

	// WaitAny blocks on a raw event; the continuation must link to the task that won and nothing else.
	TEST_CASE_NAMED(FTaskTimingWaitAny, "System::Core::Tasks::TimingStages::WaitAnyLinksWinner", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FEventRef UnblockA{ EEventMode::ManualReset };
		FEventRef UnblockB{ EEventMode::ManualReset };
		FTask A = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&UnblockA] { UnblockA->Wait(); });
		FTask B = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&UnblockB] { UnblockB->Wait(); });

		FNodeHandle WAfter;
		std::atomic<int32> Winner{ INDEX_NONE };
		std::atomic<bool> bWaiting{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&A, &B, &WAfter, &Winner, &bWaiting]
		{
			const TArray<FTask> Tasks{ A, B };
			bWaiting.store(true, std::memory_order_release);
			Winner.store(UE::Tasks::WaitAny(Tasks), std::memory_order_relaxed);
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		UnblockA->Trigger();
		WaitCompleted(A);
		WaitCompleted(W);
		UnblockB->Trigger();
		WaitCompleted(B);

		const FNodeHandle AFinal = FinalHandle(A);
		const FNodeHandle BFinal = FinalHandle(B);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(Winner.load() == 0);
		CHECK(HasPrereqEdge(Decoded, WAfter, AFinal));
		CHECK(!HasPrereqEdge(Decoded, WAfter, BFinal));
	}

	TEST_CASE_NAMED(FTaskTimingPipeDrain, "System::Core::Tasks::TimingStages::PipeWaitUntilEmptyLinksLastTask", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FPipe Pipe{ UE_SOURCE_LOCATION };
		FEventRef Unblock1{ EEventMode::ManualReset };
		FEventRef Unblock2{ EEventMode::ManualReset };
		FTask P1 = Pipe.Launch(UE_SOURCE_LOCATION, [&Unblock1] { Unblock1->Wait(); });
		FTask P2 = Pipe.Launch(UE_SOURCE_LOCATION, [&Unblock2] { Unblock2->Wait(); });

		FNodeHandle WAfter;
		std::atomic<bool> bWaiting{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Pipe, &WAfter, &bWaiting]
		{
			bWaiting.store(true, std::memory_order_release);
			Pipe.WaitUntilEmpty();
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		Unblock1->Trigger();
		WaitCompleted(P1);
		Unblock2->Trigger();
		WaitCompleted(P2);
		WaitCompleted(W);
		CHECK(Pipe.WaitUntilEmpty());

		const FNodeHandle P2Final = FinalHandle(P2);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		CHECK(HasPrereqEdge(Decoded, WAfter, P2Final));
	}

	// A timed-out wait records no edge: the awaited task is still running and its handle is still being rewritten.
	TEST_CASE_NAMED(FTaskTimingWaitTimeout, "System::Core::Tasks::TimingStages::WaitTimeoutRecordsNoEdge", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FEventRef Unblock{ EEventMode::ManualReset };
		std::atomic<bool> bTRunning{ false };
		FTask T = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Unblock, &bTRunning]
		{
			bTRunning.store(true, std::memory_order_release);
			Unblock->Wait();
		});

		// Once T is executing the waiter cannot retract it, so the wait below really blocks.
		while (!bTRunning.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}

		FNodeHandle WAfter;
		std::atomic<bool> bWaiting{ false };
		std::atomic<bool> bTimedOut{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&T, &WAfter, &bWaiting, &bTimedOut]
		{
			bWaiting.store(true, std::memory_order_release);
			bTimedOut.store(!T.Wait(FTimespan::FromMilliseconds(50)), std::memory_order_release);
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		WaitCompleted(W);
		Unblock->Trigger();
		WaitCompleted(T);

		const FNodeHandle TFinal = FinalHandle(T);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(bTimedOut.load(std::memory_order_acquire));
		REQUIRE(Decoded.Resolve(WAfter) != INDEX_NONE);
		CHECK(!HasPrereqEdge(Decoded, WAfter, TFinal));
	}

	// A timed-out pipe drain records no edge: the stash names whichever task last cleared, not what the continuation waited for.
	TEST_CASE_NAMED(FTaskTimingPipeDrainTimeout, "System::Core::Tasks::TimingStages::PipeDrainTimeoutRecordsNoEdge", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FPipe Pipe{ UE_SOURCE_LOCATION };
		FTask P0 = Pipe.Launch(UE_SOURCE_LOCATION, [] {});
		WaitCompleted(P0);
		CHECK(Pipe.WaitUntilEmpty());

		FEventRef Unblock{ EEventMode::ManualReset };
		FTask P1 = Pipe.Launch(UE_SOURCE_LOCATION, [&Unblock] { Unblock->Wait(); });

		FNodeHandle WAfter;
		std::atomic<bool> bWaiting{ false };
		std::atomic<bool> bTimedOut{ false };
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Pipe, &WAfter, &bWaiting, &bTimedOut]
		{
			bWaiting.store(true, std::memory_order_release);
			bTimedOut.store(!Pipe.WaitUntilEmpty(FTimespan::FromMilliseconds(50)), std::memory_order_release);
			WAfter = CurrentHandle();
		});

		WaitUntilBlocked(bWaiting);
		WaitCompleted(W);
		Unblock->Trigger();
		WaitCompleted(P1);
		CHECK(Pipe.WaitUntilEmpty());

		const FNodeHandle P0Final = FinalHandle(P0);
		const FNodeHandle P1Final = FinalHandle(P1);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(bTimedOut.load(std::memory_order_acquire));
		REQUIRE(Decoded.Resolve(WAfter) != INDEX_NONE);
		CHECK(!HasPrereqEdge(Decoded, WAfter, P0Final));
		CHECK(!HasPrereqEdge(Decoded, WAfter, P1Final));
	}

	// The overflowing mint rewrites a handle that is on the writer's stack, and the matching EndTask must still pop it.
	TEST_CASE_NAMED(FTaskTimingPoisonedStream, "System::Core::Tasks::TimingStages::PoisonedStreamKeepsStackBalanced", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		const uint64 Before = GetNumIndexOverflows();
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle A;
		LaunchTask(A, T0 + 1);

		Testing::FVirtualThread V;
		{
			Testing::FVirtualThreadScope Scope(V);
			StartTask(A, T0 + 10);

			// Two mints per launch; iteration 2^20 is the one that runs past the 21-bit index.
			FNodeHandle B;
			for (uint32 At = 0; At <= (1u << 20); ++At)
			{
				B = FNodeHandle();
				LaunchTask(B, T0 + 20 + At);
			}

			CHECK(A.GetValue() != 0);
			CHECK(A.GetThreadSlot() == FNodeHandle::ReservedSlot);
			EndTask(A, T0 + (1u << 21));
			CHECK(UE::Tasks::Timing::Private::FTls::Get().StackDepth == 0);
		}

		CHECK(GetNumIndexOverflows() == Before + 1);

		FDecodedFrame Decoded;
		const bool bDecoded = DecodeFrame(Frame + 1, Decoded);
		CHECK((!bDecoded || !Decoded.bComplete));

		// A healthy frame never has anything on the reserved slot to resolve.
		const uint64 Fresh = GTestFrame++;
		StartFrame(Fresh);
		FDecodedFrame FreshDecoded;
		REQUIRE(DecodeFrame(Fresh + 1, FreshDecoded));
		CHECK(FreshDecoded.Resolve(FNodeHandle(Fresh + 1, FNodeHandle::ReservedSlot, 0)) == INDEX_NONE);
	}

	// A game-thread task launched untracked between frames has nothing to anchor to, so it joins the frame of the wait that runs it.
	TEST_CASE_NAMED(FTaskTimingFloorAnchor, "System::Core::Tasks::TimingStages::FloorAnchorsTaskLaunchedBetweenFrames", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 F1 = GTestFrame++;
		StartFrame(F1);
		EndFrame();

		FEventRef Go{ EEventMode::ManualReset };
		FEventRef Unblock{ EEventMode::ManualReset };
		std::atomic<bool> bQueued{ false };
		std::atomic<bool> bRunning{ false };
		FNodeHandle UHandle;

		FThread Untracked(TEXT("UntrackedLauncher"), [&Go, &Unblock, &bQueued, &UHandle]
		{
			Go->Wait();
			FFunctionGraphTask::CreateAndDispatchWhenReady([&UHandle, &Unblock]
			{
				UHandle = CurrentHandle();
				Unblock->Trigger();
			}, TStatId(), nullptr, ENamedThreads::GameThread);
			bQueued.store(true, std::memory_order_release);
		});

		Go->Trigger();
		while (!bQueued.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}

		const uint64 F2 = GTestFrame++;
		StartFrame(F2);

		// A worker owns this task once it is running, so the game thread has to wait rather than retract it.
		FGraphEventRef Blocked = FFunctionGraphTask::CreateAndDispatchWhenReady([&bRunning, &Unblock]
		{
			bRunning.store(true, std::memory_order_release);
			Unblock->Wait();
		}, TStatId(), nullptr, ENamedThreads::AnyThread);
		while (!bRunning.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}

		FTaskGraphInterface::Get().WaitUntilTaskCompletes(Blocked, ENamedThreads::GameThread);
		Untracked.Join();

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(F2 + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		const int32 UNode = Decoded.Resolve(UHandle);
		REQUIRE(UNode != INDEX_NONE);
		CHECK(UHandle.GetFrameSerial() == F2 + 1);
		CHECK(!Decoded.GetPrerequisites(UNode).IsEmpty());
	}

	// With a frame open, a named-thread task from an untracked launcher is minted into it at launch, on the launcher's own slot.
	TEST_CASE_NAMED(FTaskTimingOpenFrameMint, "System::Core::Tasks::TimingStages::UntrackedLauncherMintsInOpenFrame", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FNodeHandle Probe;
		LaunchTask(Probe, FPlatformTime::Cycles64());

		FEventRef Go{ EEventMode::ManualReset };
		FEventRef Unblock{ EEventMode::ManualReset };
		std::atomic<bool> bQueued{ false };
		std::atomic<bool> bRunning{ false };
		FNodeHandle UHandle;

		FThread Untracked(TEXT("UntrackedLauncher"), [&Go, &Unblock, &bQueued, &UHandle]
		{
			Go->Wait();
			FFunctionGraphTask::CreateAndDispatchWhenReady([&UHandle, &Unblock]
			{
				UHandle = CurrentHandle();
				Unblock->Trigger();
			}, TStatId(), nullptr, ENamedThreads::GameThread);
			bQueued.store(true, std::memory_order_release);
		});

		Go->Trigger();
		while (!bQueued.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}

		FGraphEventRef Blocked = FFunctionGraphTask::CreateAndDispatchWhenReady([&bRunning, &Unblock]
		{
			bRunning.store(true, std::memory_order_release);
			Unblock->Wait();
		}, TStatId(), nullptr, ENamedThreads::AnyThread);
		while (!bRunning.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.001f);
		}

		FTaskGraphInterface::Get().WaitUntilTaskCompletes(Blocked, ENamedThreads::GameThread);
		Untracked.Join();

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		REQUIRE(Decoded.Resolve(UHandle) != INDEX_NONE);
		CHECK(UHandle.GetFrameSerial() == Frame + 1);
		CHECK(UHandle.GetThreadSlot() != Probe.GetThreadSlot());
	}

	// Soaks first binds and block pushes against two walkers; a torn capture must read as incomplete, never as more nodes than were written.
	TEST_CASE_NAMED(FTaskTimingConcurrentDecode, "System::Core::Tasks::TimingStages::DecodeSurvivesConcurrentBindAndWalk", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		constexpr int32 NumIterations    = 32;
		constexpr int32 NumGameNodes     = 3000;   // more than one block of records
		constexpr int32 NumVirtualNodes  = 3000;
		constexpr int32 NumVirtualThreads = 2;

		std::atomic<uint64> SerialToWalk{ 0 };
		std::atomic<bool>   bStop{ false };
		std::atomic<int32>  NumOverCounts{ 0 };
		std::atomic<int32>  NumWalks{ 0 };
		std::atomic<int32>  WrittenNodes{ 0 };

		auto Walk = [&SerialToWalk, &bStop, &NumOverCounts, &NumWalks, &WrittenNodes](uint64 Offset)
		{
			FDecodedFrame Decoded;
			while (!bStop.load(std::memory_order_acquire))
			{
				const uint64 Serial = SerialToWalk.load(std::memory_order_acquire);
				if (Serial == 0)
				{
					continue;
				}
				if (DecodeFrame(Serial - Offset, Decoded) && Offset == 0 && Decoded.bComplete)
				{
					// The count is published after the writes it covers, so a complete decode can never exceed it.
					NumOverCounts += (Decoded.NumNodes() > WrittenNodes.load(std::memory_order_acquire)) ? 1 : 0;
				}
				++NumWalks;
			}
		};
		FThread WalkerA(TEXT("TimingConcurrentWalkA"), [&Walk] { Walk(0); });
		FThread WalkerB(TEXT("TimingConcurrentWalkB"), [&Walk] { Walk(1); });

		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			// Upper bound published first: root, the launch pair, the created nodes, and the resume continuation.
			WrittenNodes.store(NumGameNodes + 4 + NumVirtualThreads * NumVirtualNodes, std::memory_order_release);
			SerialToWalk.store(Frame + 1, std::memory_order_release);

			FNodeHandle Root;
			LaunchTask(Root, T0 + 10);
			StartTask(Root, T0 + 20);
			for (int32 At = 0; At < NumGameNodes; ++At)
			{
				FNodeHandle Node = CreateNode(Root);
				AddPrerequisite(Node, Root);
			}

			// Late first binds into the frame under decode, each crossing a block boundary.
			for (int32 ThreadAt = 0; ThreadAt < NumVirtualThreads; ++ThreadAt)
			{
				Testing::FVirtualThread V;
				Testing::FVirtualThreadScope Scope(V);
				for (int32 At = 0; At < NumVirtualNodes; ++At)
				{
					FNodeHandle Node = CreateNode(Root);
					AddPrerequisite(Node, Root);
				}
			}

			EndTask(Root, T0 + 50);
		}

		bStop.store(true, std::memory_order_release);
		WalkerA.Join();
		WalkerB.Join();

		CHECK(NumOverCounts.load() == 0);
		CHECK(NumWalks.load() > 0);
	}

	// An unregistered id keeps its name and kind while in-flight frames can name it, and is reused only after the ring passes or by the same name and kind.
	// Registration takes the lowest free slot, so C reuses P's; growth is compared step to step, since earlier cases may have grown the table.
	TEST_CASE_NAMED(FTaskTimingStageUnregister, "System::Core::Tasks::TimingStages::UnregisterRetiresAndReusesAfterRing", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame0 = GTestFrame++;
		StartFrame(Frame0);
		const uint64 T0 = FPlatformTime::Cycles64();
		REQUIRE(GetFrameSerial().IsSet());
		const uint64 RetiredAt = *GetFrameSerial();
		CHECK(RetiredAt == Frame0 + 1);

		const FStageId P = RegisterStage(EStageKind::Present, TEXT("TestRetireFlip"));
		REQUIRE(P != NoStage);
		const uint32 Gen0     = GetStageGeneration(P);
		const int32  NumAfter = GetNumStages();

		CHECK(RegisterStage(EStageKind::Present, TEXT("TestRetireFlip")) == P);
		UnregisterStage(P);
		CHECK(GetStageKind(P) == EStageKind::Present);
		CHECK(GetNumStages() == NumAfter);

		FNodeHandle Task;
		LaunchTask(Task, T0 + 10);
		StartTask(Task, T0 + 100);
		EndTask  (Task, T0 + 200);

		FNodeHandle Flip = CreateNode(Task, P);
		REQUIRE(Flip);
		AddPrerequisite(Flip, Task);
		SetStartTime(Flip, T0 + 300);
		SetEndTime  (Flip, T0 + 400);

		// Unregistered before the frame is measured, as a destroyed viewport's last frame is.
		UnregisterStage(P);
		CHECK(GetStageKind(P) == EStageKind::Present);
		REQUIRE(GetStageName(P) != nullptr);
		CHECK(FCString::Strcmp(GetStageName(P), TEXT("TestRetireFlip")) == 0);

		// The same resource straight back is revived on its id, whatever its age.
		CHECK(RegisterStage(EStageKind::Present, TEXT("TestRetireFlip")) == P);
		CHECK(GetStageGeneration(P) == Gen0);
		CHECK(GetNumStages() == NumAfter);
		UnregisterStage(P);

		FDecodedFrame Decoded;
		FStagePeriods Periods;
		REQUIRE(Measure(Frame0, Decoded, Periods));
		CHECK(Periods.FrameSink == Decoded.Resolve(Flip));
		CHECK(FindStage(Periods, P) != nullptr);

		// One frame short of the ring: another name must not take the slot.
		GTestFrame = RetiredAt + FrameRingDepth - 2;
		StartFrame(GTestFrame++);
		CHECK(*GetFrameSerial() == RetiredAt + FrameRingDepth - 1);
		const FStageId Q = RegisterStage(EStageKind::CpuThread, TEXT("TestRetireWork"));
		REQUIRE(Q != NoStage);
		CHECK(Q != P);
		const int32 NumAfterQ = GetNumStages();

		// At the ring's depth the slot is free, and takes a new kind and name under a new generation.
		StartFrame(GTestFrame++);
		CHECK(*GetFrameSerial() == RetiredAt + FrameRingDepth);
		const uint64 T1 = FPlatformTime::Cycles64();
		const FStageId C = RegisterStage(EStageKind::CpuThread, TEXT("TestRetireReuse"));
		CHECK(C == P);
		CHECK(GetNumStages() == NumAfterQ);
		CHECK(GetStageKind(P) == EStageKind::CpuThread);
		REQUIRE(GetStageName(P) != nullptr);
		CHECK(FCString::Strcmp(GetStageName(P), TEXT("TestRetireReuse")) == 0);
		CHECK(GetStageGeneration(P) == Gen0 + 1);

		FNodeHandle Work;
		LaunchTask(Work, T1 + 10);
		StartTask(Work, T1 + 100);
		EndTask  (Work, T1 + 200);

		FNodeHandle Node = CreateNode(Work, C);
		REQUIRE(Node);
		AddPrerequisite(Node, Work);
		SetStartTime(Node, T1 + 300);
		SetEndTime  (Node, T1 + 400);

		REQUIRE(Measure(GTestFrame - 1, Decoded, Periods));
		CHECK(FindStage(Periods, C) != nullptr);
		CHECK(Periods.FrameSink == INDEX_NONE);

		// Q and C stay registered: nothing retired is left for a later case to trip over.
	}

	// After filling the registry and releasing every filler, the next registration must reuse one rather than be refused.
	// Names are built on the stack, which also checks that RegisterStage copies them.
	TEST_CASE_NAMED(FTaskTimingStageRegistryFull, "System::Core::Tasks::TimingStages::FullRegistryReusesRetiredIds", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		StartFrame(GTestFrame++);
		REQUIRE(GetFrameSerial().IsSet());
		const uint64 Serial = *GetFrameSerial();

		TArray<FStageId> Filled;
		for (int32 N = 0; GetNumStages() < MaxStages; ++N)
		{
			TStringBuilder<32> Name;
			Name.Appendf(TEXT("TestFill%02d"), N);

			const FStageId Id = RegisterStage(EStageKind::Generic, *Name);
			REQUIRE(Id != NoStage);
			REQUIRE(GetStageName(Id) != nullptr);
			CHECK(FCString::Strcmp(GetStageName(Id), *Name) == 0);
			Filled.Add(Id);
		}
		REQUIRE(Filled.Num() > 0);
		CHECK(GetNumStages() == MaxStages);

		for (FStageId Id : Filled)
		{
			UnregisterStage(Id);
		}
		CHECK(GetNumStages() == MaxStages);

		// Past the ring, a new name reuses a filler's slot, since the table cannot grow.
		GTestFrame = Serial + FrameRingDepth - 1;
		StartFrame(GTestFrame++);
		CHECK(*GetFrameSerial() == Serial + FrameRingDepth);
		const FStageId After = RegisterStage(EStageKind::Generic, TEXT("TestFillAfter"));
		CHECK(After != NoStage);
		CHECK(Filled.Contains(After));
		CHECK(GetNumStages() == MaxStages);
	}

	// A game-thread render fence: an inline task fires an OS event the thread waits on in slices, pumping tasks, bracketed by WaitForTaskBegin/End.
	// The pumped task must not rewrite the waiter, the continuation must link to the fence event, and the wait must read as slack via the render thread.
	TEST_CASE_NAMED(FTaskTimingFenceWait, "System::Core::Tasks::TimingStages::FenceWaitLinksEventAndReadsSlack", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		auto NumPrereqEdges = [](FDecodedFrame const& Decoded, FNodeHandle Target)
		{
			const int32 Node = Decoded.Resolve(Target);
			int32 Num = 0;
			for (uint32 At = Decoded.EdgeOffsets[Node]; At < Decoded.EdgeOffsets[Node + 1]; ++At)
			{
				Num += Decoded.EdgeOp[At] == uint8(EOp::Prereq) ? 1 : 0;
			}
			return Num;
		};

		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			FNodeHandle G;
			LaunchTask(G, T0 + 10);
			const FNodeHandle GStart = G;

			Testing::FVirtualThread GameLike;
			Testing::FVirtualThread RenderLike;

			FNodeHandle R, P, E, W, GWaiting, GAfter, RBefore;
			{
				Testing::FVirtualThreadScope Scope(GameLike);
				StartTask(G, T0 + 100);
				LaunchTask(R, T0 + 110);   // the fence command
				LaunchTask(P, T0 + 120);   // a game-thread task the wait will pump
				GWaiting = G;
				REQUIRE(WaitForTaskBegin(T0 + 200));

				StartTask(P, T0 + 250);
				EndTask  (P, T0 + 260);
				CHECK(G == GWaiting);
			}
			{
				Testing::FVirtualThreadScope Scope(RenderLike);
				StartTask(R, T0 + 120);
				RBefore = R;
				LaunchTask(E, T0 + 590);   // the trigger mints the fence event
				StartTask(E, T0 + 590);
				EndTask  (E, T0 + 600);

				// The inline notifier starts with no node, as the task system does for it, and depends on the event.
				StartTask(W, T0 + 600);
				AddPrerequisite(W, E);
				EndTask  (W, T0 + 610);
				EndTask  (R, T0 + 700);
			}
			{
				Testing::FVirtualThreadScope Scope(GameLike);
				WaitForTaskEnd(MakeArrayView(&E, 1), T0 + 620);
				GAfter = G;
				EndTask(G, T0 + 700);
			}

			FDecodedFrame Decoded;
			REQUIRE(DecodeFrame(Frame + 1, Decoded));
			REQUIRE(Decoded.bComplete);

			CHECK(HasEdge(Decoded, GAfter, GWaiting, EOp::WaitEnd));
			CHECK(HasEdge(Decoded, GAfter, P, EOp::WaitEnd));
			CHECK(HasEdge(Decoded, P, GWaiting, EOp::StartExisting));
			CHECK(HasEdge(Decoded, E, RBefore, EOp::Launch));
			CHECK(HasPrereqEdge(Decoded, W, E));
			CHECK(HasPrereqEdge(Decoded, GAfter, E));

			// The wait lies in no game-thread node.
			CHECK(Decoded.EndCycles  [Decoded.Resolve(GWaiting)] == T0 + 200);
			CHECK(Decoded.StartCycles[Decoded.Resolve(GAfter)]   == T0 + 620);

			// Along the game thread the wait is 420 of slack; through the render thread it is 30, so that is the path.
			// 30 = 10 before the fence command starts plus 20 between the event and the wake.
			FCriticalPath Path;
			REQUIRE(ComputeCriticalPath(Decoded, Decoded.Resolve(GAfter), Path, Decoded.Resolve(GStart)));
			CHECK(Path.Result == ECriticalPathResult::Walked);
			CHECK(Path.Path.Contains(Decoded.Resolve(E)));
			CHECK(Path.Path.Contains(Decoded.Resolve(RBefore)));
			CHECK(Path.Slack == 30);
			CHECK(Path.Work  == 570);
		}

		// A null handle (the fence completed on an untracked thread) still closes the wait, just with nothing to depend on.
		{
			const uint64 Frame = GTestFrame++;
			StartFrame(Frame);
			const uint64 T0 = FPlatformTime::Cycles64();

			FNodeHandle G;
			LaunchTask(G, T0 + 10);

			Testing::FVirtualThread GameLike;
			FNodeHandle GWaiting, GAfter;
			{
				Testing::FVirtualThreadScope Scope(GameLike);
				StartTask(G, T0 + 100);
				GWaiting = G;
				REQUIRE(WaitForTaskBegin(T0 + 200));
				const FNodeHandle Null;
				WaitForTaskEnd(MakeArrayView(&Null, 1), T0 + 600);
				GAfter = G;
				EndTask(G, T0 + 700);
			}

			FDecodedFrame Decoded;
			REQUIRE(DecodeFrame(Frame + 1, Decoded));
			CHECK(GAfter != GWaiting);
			CHECK(HasEdge(Decoded, GAfter, GWaiting, EOp::WaitEnd));
			CHECK(NumPrereqEdges(Decoded, GAfter) == 0);
			CHECK(Decoded.EndCycles  [Decoded.Resolve(GWaiting)] == T0 + 200);
			CHECK(Decoded.StartCycles[Decoded.Resolve(GAfter)]   == T0 + 600);
		}
	}

	// An event closing on its triggering thread is one InstantNew record: the running task splits around a zero-length event node.
	// The event takes the runner's stage; the continuation inherits the task's explicit one, as EndTop's would.
	TEST_CASE_NAMED(FTaskTimingCompleteNested, "System::Core::Tasks::TimingStages::CompleteTaskNestedMintsEventAndContinuation", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		static const FStageId WorkerStage = RegisterStage(EStageKind::CpuThread, TEXT("TestCompleteWorker"));
		static const FStageId WorkStage   = RegisterStage(EStageKind::CpuThread, TEXT("TestCompleteWork"));

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle Root;
		LaunchTask(Root, T0 + 10);

		Testing::FVirtualThread Worker;
		FNodeHandle Before, E, After;
		{
			Testing::FVirtualThreadScope Scope(Worker);
			DeclareThreadStage(WorkerStage);
			StartTask(Root, T0 + 100);
			SetNodeStage(Root, WorkStage);
			Before = Root;
			CompleteTask(E, T0 + 150);
			After = Root;
			EndTask(Root, T0 + 200);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);
		CHECK(Decoded.OpCounts[uint32(EOp::InstantNew)] == 1);

		// The worker minted exactly the event and Root's continuation.
		REQUIRE(E);
		CHECK(E.GetFrameSerial() == Root.GetFrameSerial());
		CHECK(Decoded.ThreadNumNodes[E.GetNodeIndex() >> FNodeHandle::LocalIndexBits] == 2);
		CHECK(After != Before);
		CHECK(HasEdge(Decoded, E, Before, EOp::InstantNew));
		CHECK(HasEdge(Decoded, After, E, EOp::InstantNew));

		const int32 BeforeNode = Decoded.Resolve(Before);
		const int32 ENode      = Decoded.Resolve(E);
		const int32 AfterNode  = Decoded.Resolve(After);
		REQUIRE(BeforeNode != INDEX_NONE);
		REQUIRE(ENode != INDEX_NONE);
		REQUIRE(AfterNode != INDEX_NONE);
		CHECK(Decoded.EndCycles  [BeforeNode] == T0 + 150);
		CHECK(Decoded.StartCycles[ENode]      == T0 + 150);
		CHECK(Decoded.EndCycles  [ENode]      == T0 + 150);
		CHECK(Decoded.StartCycles[AfterNode]  == T0 + 150);
		CHECK(Decoded.EndCycles  [AfterNode]  == T0 + 200);
		CHECK(Decoded.NodeStage[ENode]     == WorkerStage);
		CHECK(Decoded.NodeStage[AfterNode] == WorkStage);

		// The event adds neither work nor a gap to the path through it.
		FCriticalPath Path;
		REQUIRE(ComputeCriticalPath(Decoded, AfterNode, Path, BeforeNode));
		CHECK(Path.Work  == 100);
		CHECK(Path.Slack == 0);
	}

	// Closing an event minted on another thread mints nothing at depth zero, just taking the thread's adjacency edge.
	// Nested, it splits the running task exactly as StartExisting followed by EndTop would.
	TEST_CASE_NAMED(FTaskTimingCompleteLaunched, "System::Core::Tasks::TimingStages::CompleteTaskOnLaunchedNodeAtDepthZeroAndNested", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle E1, E2, Outer;
		LaunchTask(E1,    T0 + 10);
		LaunchTask(E2,    T0 + 20);
		LaunchTask(Outer, T0 + 30);

		Testing::FVirtualThread Worker;
		FNodeHandle OuterBefore, OuterAfter;
		{
			Testing::FVirtualThreadScope Scope(Worker);

			// Nothing has ended on this thread yet, so the first close has only its launch edge.
			CompleteTask(E1, T0 + 100);
			StartTask(Outer, T0 + 200);
			OuterBefore = Outer;
			CompleteTask(E2, T0 + 250);
			OuterAfter = Outer;
			EndTask(Outer, T0 + 300);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot == INDEX_NONE);
		CHECK(Decoded.RestartNode == INDEX_NONE);
		CHECK(Decoded.OpCounts[uint32(EOp::Instant)] == 2);

		// Only Outer's continuation was minted on the worker.
		CHECK(OuterAfter != OuterBefore);
		CHECK(Decoded.ThreadNumNodes[OuterAfter.GetNodeIndex() >> FNodeHandle::LocalIndexBits] == 1);

		const int32 E1Node = Decoded.Resolve(E1);
		REQUIRE(E1Node != INDEX_NONE);
		CHECK(Decoded.StartCycles[E1Node] == T0 + 100);
		CHECK(Decoded.EndCycles  [E1Node] == T0 + 100);
		CHECK(Decoded.GetPrerequisites(E1Node).Num() == 1);

		// The close moved the thread's adjacency on to the event, which the next start links from.
		CHECK(HasEdge(Decoded, OuterBefore, E1, EOp::StartExisting));
		CHECK(HasEdge(Decoded, E2, OuterBefore, EOp::Instant));
		CHECK(HasEdge(Decoded, OuterAfter, E2, EOp::Instant));

		const int32 E2Node = Decoded.Resolve(E2);
		REQUIRE(E2Node != INDEX_NONE);
		CHECK(Decoded.EndCycles  [Decoded.Resolve(OuterBefore)] == T0 + 250);
		CHECK(Decoded.StartCycles[E2Node] == T0 + 250);
		CHECK(Decoded.EndCycles  [E2Node] == T0 + 250);
		CHECK(Decoded.StartCycles[Decoded.Resolve(OuterAfter)] == T0 + 250);
		CHECK(Decoded.EndCycles  [Decoded.Resolve(OuterAfter)] == T0 + 300);
	}

	// Under a wait floor, a null close writes nothing and a launched-node close takes the waiter's adjacency edge without minting a continuation.
	TEST_CASE_NAMED(FTaskTimingCompleteUnderFloor, "System::Core::Tasks::TimingStages::CompleteTaskUnderWaitFloor", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);
		const uint64 T0 = FPlatformTime::Cycles64();

		FNodeHandle G, E;
		LaunchTask(G, T0 + 10);
		LaunchTask(E, T0 + 20);

		Testing::FVirtualThread GameLike;
		FNodeHandle GWaiting, GAfter;
		{
			Testing::FVirtualThreadScope Scope(GameLike);
			StartTask(G, T0 + 100);
			GWaiting = G;
			REQUIRE(WaitForTaskBegin(T0 + 200));

			FNodeHandle Null;
			CompleteTask(Null, T0 + 240);
			CHECK(!Null);

			CompleteTask(E, T0 + 250);
			CHECK(G == GWaiting);

			WaitForTaskEnd(MakeArrayView(&E, 1), T0 + 300);
			GAfter = G;
			EndTask(G, T0 + 400);
		}

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);
		CHECK(Decoded.DesyncSlot == INDEX_NONE);
		CHECK(Decoded.OpCounts[uint32(EOp::Instant)] == 1);
		CHECK(Decoded.OpCounts[uint32(EOp::InstantNew)] == 0);

		// The thread minted only the wait's continuation.
		CHECK(GAfter != GWaiting);
		CHECK(Decoded.ThreadNumNodes[GAfter.GetNodeIndex() >> FNodeHandle::LocalIndexBits] == 1);

		CHECK(HasEdge(Decoded, E, GWaiting, EOp::Instant));
		CHECK(HasEdge(Decoded, GAfter, GWaiting, EOp::WaitEnd));
		CHECK(HasPrereqEdge(Decoded, GAfter, E));

		CHECK(Decoded.EndCycles  [Decoded.Resolve(GWaiting)] == T0 + 200);
		CHECK(Decoded.StartCycles[Decoded.Resolve(E)]        == T0 + 250);
		CHECK(Decoded.EndCycles  [Decoded.Resolve(E)]        == T0 + 250);
		CHECK(Decoded.StartCycles[Decoded.Resolve(GAfter)]   == T0 + 300);
	}

	// An event whose prerequisites are all complete closes inside Trigger as one fused record, with no launch continuation left behind.
	// The completed prerequisite still gets its edge, because the timing build keeps every prerequisite.
	TEST_CASE_NAMED(FTaskTimingEventClosesFused, "System::Core::Tasks::TimingStages::EventWithCompletedPrerequisitesClosesFused", "[.][ApplicationContextMask][EngineFilter]")
	{
		if (!CanRunTimingTests()) { return; }

		const uint64 Frame = GTestFrame++;
		StartFrame(Frame);

		FTask T = UE::Tasks::Launch(UE_SOURCE_LOCATION, [] {});
		WaitCompleted(T);

		FTaskEvent E{ UE_SOURCE_LOCATION };
		E.AddPrerequisites(T);

		FNodeHandle WBefore, WAfter;
		FTask W = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&E, &WBefore, &WAfter]
		{
			WBefore = CurrentHandle();
			E.Trigger();
			WAfter = CurrentHandle();
		});

		WaitCompleted(W);
		WaitCompleted(E);

		const FNodeHandle TFinal = FinalHandle(T);
		const FNodeHandle EFinal = FinalHandle(E);

		FDecodedFrame Decoded;
		REQUIRE(DecodeFrame(Frame + 1, Decoded));
		REQUIRE(Decoded.bComplete);

		const int32 ENode = Decoded.Resolve(EFinal);
		REQUIRE(ENode != INDEX_NONE);
		CHECK(WAfter != WBefore);
		CHECK(HasEdge(Decoded, EFinal, WBefore, EOp::InstantNew));
		CHECK(HasEdge(Decoded, WAfter, EFinal, EOp::InstantNew));
		CHECK(!HasEdge(Decoded, EFinal, WBefore, EOp::Launch));
		CHECK(HasPrereqEdge(Decoded, EFinal, TFinal));
		CHECK(Decoded.StartCycles[ENode] == Decoded.EndCycles[ENode]);
	}
}

#endif // WITH_TESTS && UE_TASK_TIMING_ENABLE
