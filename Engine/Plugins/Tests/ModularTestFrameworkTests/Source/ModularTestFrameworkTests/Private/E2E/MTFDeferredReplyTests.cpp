// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFDeferredReplyTests.h"

#include "MTFStatePushTests.h"

#include "CoreGlobals.h"
#include "E2E/MTFDeferredReply.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFOpMacros.h"
#include "E2E/MTFOpMarshal.h"
#include "E2E/MTFOpStatsTestHook.h"
#include "E2E/MTFRoles.h"
#include "E2E/MTFStateChannels.h"
#include "E2E/MTFWireMessages.h"
#include "E2E/MTFWorkerEndpointTestHook.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UObjectThreadContext.h"
#include "ModularTestLog.h"
#include "ModularTestSuite.h"
#include "MTFOpCaptureScope.h"
#include "MTFScopedSuspendErrorCapture.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFDeferredReplyTests)

namespace
{
	using namespace UE::MTF;
	using namespace UE::MTF::Private;

	const TCHAR* DeferredRepliesCVarName = TEXT("MTF.E2E.DeferredReplies");

	FMTFPendingReply MakePending(int32 CorrelationId, TFunction<bool()> Predicate, int64 StartFrame, double StartSeconds, double TimeoutSeconds, int32 TimeoutFrames)
	{
		FMTFPendingReply Entry;
		Entry.CorrelationId = CorrelationId;
		Entry.Reply.CorrelationId = CorrelationId;
		Entry.Reply.bSucceeded = true;
		Entry.Reply.RanAtFrame = StartFrame;
		Entry.Predicate = MoveTemp(Predicate);
		Entry.Label = TEXT("unit wait");
		Entry.StartFrame = StartFrame;
		Entry.StartSeconds = StartSeconds;
		Entry.TimeoutSeconds = TimeoutSeconds;
		Entry.TimeoutFrames = TimeoutFrames;
		return Entry;
	}

	FMTFRemoteFailure MakeFailure(const TCHAR* Message)
	{
		FMTFRemoteFailure Failure;
		Failure.FormattedMessage = Message;
		return Failure;
	}

	// A failure of the predicate evaluation that is running.
	void PushEvalFailure(const TCHAR* Message)
	{
		FMTFOpCaptureScope::PushFailuresToActiveBuffer(TArray<FMTFRemoteFailure>{MakeFailure(Message)});
	}

	// Worker side state the marker channel is filled from.
	int32 GDeferMarker = 0;

	// Runs of the repeat-until-true test lambdas in this process.
	int32 GRepeatEvalCount = 0;

	// Fake op trampoline: pushes one failure per run, returns true from run GFakeTrueFromRun on.
	int32 GFakeRunCount = 0;
	int32 GFakeTrueFromRun = 0;
	const TCHAR* WorkerSideTickUntilCVarName = TEXT("MTF.E2E.WorkerSideTickUntil");

	void FakeRepeatTrampoline(UWorld* World, const TArray<uint8>& ArgBytes, TArray<uint8>& OutReplyBytes, FString& OutError)
	{
		++GFakeRunCount;

		TArray<FMTFRemoteFailure> RunFailures;
		RunFailures.Add(MakeFailure(*FString::Printf(TEXT("run %d"), GFakeRunCount)));
		FMTFOpCaptureScope::PushFailuresToActiveBuffer(MoveTemp(RunFailures));

		const bool bResult = GFakeRunCount >= GFakeTrueFromRun;
		FString MarshalError;
		MarshalValue(OutReplyBytes, bResult, MarshalError);
	}

	void FakeErrorTrampoline(UWorld* World, const TArray<uint8>& ArgBytes, TArray<uint8>& OutReplyBytes, FString& OutError)
	{
		OutError = TEXT("fake op error");
	}

	void FakeDeferringTrampoline(UWorld* World, const TArray<uint8>& ArgBytes, TArray<uint8>& OutReplyBytes, FString& OutError)
	{
		DeferReplyUntil([]() { return true; });

		const bool bResult = false;
		FString MarshalError;
		MarshalValue(OutReplyBytes, bResult, MarshalError);
	}

	// Installs waiters that count the defer calls and runs the predicate once; the previous waiters come back at scope end (a backend may be alive around the test).
	struct FScopedCountingLocalWaiters
	{
		int32 DeferCalls = 0;
		FLocalWaiters Previous;

		explicit FScopedCountingLocalWaiters(FLocalFrameWaiter FrameWaiter)
		{
			FLocalWaiters Waiters;
			Waiters.Owner = this;
			Waiters.Defer = [this](TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options) -> bool
			{
				++DeferCalls;
				return Predicate();
			};
			Waiters.Frame = MoveTemp(FrameWaiter);
			Previous = ExchangeLocalWaiters(MoveTemp(Waiters));
		}

		FScopedCountingLocalWaiters(const FScopedCountingLocalWaiters&) = delete;
		FScopedCountingLocalWaiters& operator=(const FScopedCountingLocalWaiters&) = delete;

		~FScopedCountingLocalWaiters()
		{
			ExchangeLocalWaiters(MoveTemp(Previous));
		}
	};

	// A first run reply that returned false.
	FMTFOpReply MakeFalseReply()
	{
		FMTFOpReply Reply;
		Reply.CorrelationId = 1;
		Reply.bSucceeded = true;
		FString MarshalError;
		const bool bFalse = false;
		MarshalValue(Reply.MarshalledReturn, bFalse, MarshalError);
		Reply.Failures.Add(MakeFailure(TEXT("first run")));
		return Reply;
	}

	bool ReadBoolReturn(const FMTFOpReply& Reply)
	{
		bool bValue = false;
		FString UnmarshalError;
		return UnmarshalValue(Reply.MarshalledReturn, bValue, UnmarshalError) && bValue;
	}
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, int64, DeferFrames, int32, Frames)

int64 UMTFDeferred_ServerOps::DeferFrames_Impl(int32 Frames)
{
	const int64 StartFrame = static_cast<int64>(GFrameCounter);
	const int64 TargetFrame = StartFrame + Frames;
	FMTFDeferOptions Options;
	Options.Label = TEXT("DeferFrames");
	DeferReplyUntil([TargetFrame]() -> bool { return static_cast<int64>(GFrameCounter) >= TargetFrame; }, Options);
	return StartFrame;
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, bool, DeferSeconds, double, Seconds)

bool UMTFDeferred_ServerOps::DeferSeconds_Impl(double Seconds)
{
	const double EndSeconds = FPlatformTime::Seconds() + Seconds;
	FMTFDeferOptions Options;
	Options.Label = TEXT("DeferSeconds");
	Options.TimeoutSeconds = Seconds + 30.0;
	return DeferReplyUntil([EndSeconds]() -> bool { return FPlatformTime::Seconds() >= EndSeconds; }, Options);
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, bool, DeferNever, double, TimeoutSeconds)

bool UMTFDeferred_ServerOps::DeferNever_Impl(double TimeoutSeconds)
{
	FMTFDeferOptions Options;
	Options.Label = TEXT("DeferNever");
	Options.TimeoutSeconds = TimeoutSeconds;
	return DeferReplyUntil([]() -> bool { return false; }, Options);
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, int64, ReportFrame)

int64 UMTFDeferred_ServerOps::ReportFrame_Impl()
{
	return static_cast<int64>(GFrameCounter);
}

void UMTFDeferred_Queue_RepliesWhenPredicateHolds::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	int64 HoldsAtFrame = 3;
	Queue.AddPending(MakePending(5, [&HoldsAtFrame]() -> bool { return HoldsAtFrame <= 0; }, 0, 0.0, 10.0, 0));

	TArray<FMTFPendingReply> Sent;
	auto Complete = [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); };

	for (int64 Frame = 1; Frame <= 2; ++Frame)
	{
		--HoldsAtFrame;
		TEST_ASSERT_EQUAL_INT(TEXT("nothing completes while the predicate is false"), Queue.TickPending(Frame, 0.1 * Frame, Complete), 0);
	}
	TEST_ASSERT_EQUAL_INT(TEXT("one pending after two frames"), Queue.GetPendingCount(), 1);

	--HoldsAtFrame;
	TEST_ASSERT_EQUAL_INT(TEXT("completes on the frame the predicate holds"), Queue.TickPending(3, 0.3, Complete), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("one reply sent"), Sent.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("RepliedAtFrame is the completion frame"), Sent[0].Reply.RepliedAtFrame == 3);
	TEST_ASSERT_TRUE(TEXT("RanAtFrame kept"), Sent[0].Reply.RanAtFrame == 0);
	TEST_ASSERT_FALSE(TEXT("not timed out"), Sent[0].Reply.bDeferTimedOut);
	TEST_ASSERT_TRUE(TEXT("still succeeded"), Sent[0].Reply.bSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("queue empty"), Queue.GetPendingCount(), 0);
	TEST_ASSERT_EQUAL_INT(TEXT("no second send"), Queue.TickPending(4, 0.4, Complete), 0);
}

void UMTFDeferred_Queue_TimeoutFrames::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	Queue.AddPending(MakePending(5, []() -> bool { return false; }, 10, 0.0, 0.0, 5));

	TArray<FMTFPendingReply> Sent;
	auto Complete = [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); };

	for (int64 Frame = 10; Frame < 15; ++Frame)
	{
		Queue.TickPending(Frame, 0.0, Complete);
	}
	TEST_ASSERT_EQUAL_INT(TEXT("no send before the frame cap"), Sent.Num(), 0);

	Queue.TickPending(15, 0.0, Complete);
	TEST_REQUIRE_EQUAL_INT(TEXT("one send at start + 5 frames"), Sent.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("RepliedAtFrame"), Sent[0].Reply.RepliedAtFrame == 15);
	TEST_ASSERT_FALSE(TEXT("timeout is a failure"), Sent[0].Reply.bSucceeded);
	TEST_ASSERT_TRUE(TEXT("timeout flag"), Sent[0].Reply.bDeferTimedOut);
	TEST_ASSERT_TRUE(TEXT("error names the label"), Sent[0].Reply.ErrorText.Contains(TEXT("unit wait")));
}

void UMTFDeferred_Queue_TimeoutSeconds::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	Queue.AddPending(MakePending(5, []() -> bool { return false; }, 1, 100.0, 2.0, 0));

	TArray<FMTFPendingReply> Sent;
	auto Complete = [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); };

	Queue.TickPending(50, 101.9, Complete);
	TEST_ASSERT_EQUAL_INT(TEXT("no send before the time cap"), Sent.Num(), 0);

	Queue.TickPending(51, 102.0, Complete);
	TEST_REQUIRE_EQUAL_INT(TEXT("one send at the time cap"), Sent.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("timeout flag"), Sent[0].Reply.bDeferTimedOut);
	TEST_ASSERT_FALSE(TEXT("timeout is a failure"), Sent[0].Reply.bSucceeded);
}

void UMTFDeferred_Queue_FailuresMerged::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	FMTFPendingReply Entry = MakePending(5, []() -> bool
	{
		FMTFOpCaptureScope::PushFailuresToActiveBuffer(TArray<FMTFRemoteFailure>{MakeFailure(TEXT("from predicate"))});
		return true;
	}, 0, 0.0, 10.0, 0);
	Entry.Reply.Failures.Add(MakeFailure(TEXT("from body")));
	Queue.AddPending(MoveTemp(Entry));

	TArray<FMTFPendingReply> Sent;
	Queue.TickPending(1, 0.0, [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); });

	TEST_REQUIRE_EQUAL_INT(TEXT("one reply"), Sent.Num(), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("both failures in the reply"), Sent[0].Reply.Failures.Num(), 2);
	TEST_ASSERT_EQUAL_STRING(TEXT("body failure first"), Sent[0].Reply.Failures[0].FormattedMessage, TEXT("from body"));
	TEST_ASSERT_EQUAL_STRING(TEXT("predicate failure second"), Sent[0].Reply.Failures[1].FormattedMessage, TEXT("from predicate"));
}

void UMTFDeferred_Queue_ResetDropsPending::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	Queue.AddPending(MakePending(5, []() -> bool { return true; }, 0, 0.0, 10.0, 0));
	int32 ScheduledRuns = 0;
	Queue.Schedule(100, 6, [&ScheduledRuns]() { ++ScheduledRuns; }, 1);
	TEST_ASSERT_TRUE(TEXT("has work"), Queue.HasWork());

	TArray<int32> Dropped;
	Queue.DropAll([&Dropped](int32 CorrelationId) { Dropped.Add(CorrelationId); });
	TEST_ASSERT_EQUAL_INT(TEXT("both dropped ids reported"), Dropped.Num(), 2);
	TEST_ASSERT_TRUE(TEXT("pending id reported"), Dropped.Contains(5));
	TEST_ASSERT_TRUE(TEXT("scheduled id reported"), Dropped.Contains(6));
	TEST_ASSERT_FALSE(TEXT("no work left"), Queue.HasWork());

	int32 Sends = 0;
	Queue.TickPending(2, 0.0, [&Sends](FMTFPendingReply&&) { ++Sends; });
	Queue.RunScheduled(200);
	TEST_ASSERT_EQUAL_INT(TEXT("no reply after the drop"), Sends, 0);
	TEST_ASSERT_EQUAL_INT(TEXT("no scheduled body after the drop"), ScheduledRuns, 0);
}

void UMTFDeferred_Queue_SecondDeferInOpFails::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFOpDeferScope Scope;
	FMTFDeferOptions First;
	First.Label = TEXT("first");
	FMTFDeferOptions Second;
	Second.Label = TEXT("second");

	TEST_ASSERT_TRUE(TEXT("first call defers"), DeferReplyUntil([]() -> bool { return true; }, First));
	TEST_ASSERT_TRUE(TEXT("scope is deferred"), Scope.IsDeferred());
	TEST_ASSERT_FALSE(TEXT("no error yet"), Scope.HasError());

	TEST_ASSERT_FALSE(TEXT("second call fails"), DeferReplyUntil([]() -> bool { return true; }, Second));
	TEST_ASSERT_TRUE(TEXT("scope has an error"), Scope.HasError());
	TEST_ASSERT_TRUE(TEXT("error names the second wait"), Scope.GetErrorText().Contains(TEXT("second")));
	TEST_ASSERT_EQUAL_STRING(TEXT("first options kept"), Scope.GetOptions().Label, TEXT("first"));
}

void UMTFDeferred_Schedule_TargetFrames::RunTest_Implementation(UModularTestSuite* Suite)
{
	TEST_ASSERT_TRUE(TEXT("AtFrame wins"), FMTFDeferredOpQueue::ResolveTargetFrame(50, 3, 10) == 50);
	TEST_ASSERT_TRUE(TEXT("AfterFrames counts from arrival"), FMTFDeferredOpQueue::ResolveTargetFrame(0, 4, 10) == 14);
	TEST_ASSERT_TRUE(TEXT("next frame"), FMTFDeferredOpQueue::ResolveTargetFrame(FMTFOpSchedule::MakeNextFrame().AtFrame, FMTFOpSchedule::MakeNextFrame().AfterFrames, 10) == 11);
	TEST_ASSERT_TRUE(TEXT("MakeAtFrame"), FMTFOpSchedule::MakeAtFrame(7).AtFrame == 7);
	TEST_ASSERT_TRUE(TEXT("MakeAfterFrames"), FMTFOpSchedule::MakeAfterFrames(3).AfterFrames == 3);
	TEST_ASSERT_FALSE(TEXT("empty schedule is not set"), FMTFOpSchedule().IsSet());

	FMTFDeferredOpQueue Queue;
	int64 RanAt = 0;
	const int64 Target = FMTFDeferredOpQueue::ResolveTargetFrame(0, 3, 10);
	TEST_ASSERT_FALSE(TEXT("parked for a future frame"), Queue.Schedule(Target, 1, [&RanAt]() { RanAt = static_cast<int64>(GFrameCounter); }, 10));

	int64 Frame = 10;
	for (; Frame < Target; ++Frame)
	{
		TEST_ASSERT_EQUAL_INT(TEXT("not due yet"), Queue.RunScheduled(Frame), 0);
	}
	TEST_ASSERT_EQUAL_INT(TEXT("runs at the target frame"), Queue.RunScheduled(Target), 1);
	TEST_ASSERT_FALSE(TEXT("nothing left"), Queue.HasWork());
	TEST_ASSERT_EQUAL_INT(TEXT("not late"), Queue.GetLateScheduledCount(), 0);
	(void)RanAt;
}

void UMTFDeferred_Schedule_PastFrameRunsNow::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	int32 Runs = 0;
	TEST_ASSERT_TRUE(TEXT("a past target runs at once"), Queue.Schedule(5, 1, [&Runs]() { ++Runs; }, 10));
	TEST_ASSERT_EQUAL_INT(TEXT("ran once"), Runs, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("counted late"), Queue.GetLateScheduledCount(), 1);

	TEST_ASSERT_TRUE(TEXT("the current frame runs at once"), Queue.Schedule(10, 2, [&Runs]() { ++Runs; }, 10));
	TEST_ASSERT_EQUAL_INT(TEXT("ran twice"), Runs, 2);
	TEST_ASSERT_EQUAL_INT(TEXT("the current frame is not late"), Queue.GetLateScheduledCount(), 1);
	TEST_ASSERT_FALSE(TEXT("nothing parked"), Queue.HasWork());
}

void UMTFDeferred_Schedule_KeepsDispatchOrder::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	FString Order;
	Queue.Schedule(20, 1, [&Order]() { Order += TEXT("A"); }, 10);
	Queue.Schedule(15, 2, [&Order]() { Order += TEXT("B"); }, 10);
	Queue.Schedule(20, 3, [&Order]() { Order += TEXT("C"); }, 10);

	TEST_ASSERT_EQUAL_INT(TEXT("one due at 15"), Queue.RunScheduled(15), 1);
	TEST_ASSERT_EQUAL_INT(TEXT("two due at 20"), Queue.RunScheduled(20), 2);
	TEST_ASSERT_EQUAL_STRING(TEXT("target frame order, then dispatch order"), Order, TEXT("BAC"));
}

void UMTFDeferred_Schedule_ScopeStampsDispatch::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFOpSchedule Active;
	TEST_ASSERT_FALSE(TEXT("no schedule outside a scope"), TryGetActiveOpSchedule(Active));
	{
		FMTFScopedOpSchedule Outer(FMTFOpSchedule::MakeAfterFrames(2));
		TEST_ASSERT_TRUE(TEXT("schedule active in the scope"), TryGetActiveOpSchedule(Active));
		TEST_ASSERT_EQUAL_INT(TEXT("outer frames"), Active.AfterFrames, 2);
		{
			FMTFScopedOpSchedule Inner(FMTFOpSchedule::MakeAtFrame(99));
			TEST_ASSERT_TRUE(TEXT("inner schedule active"), TryGetActiveOpSchedule(Active));
			TEST_ASSERT_TRUE(TEXT("inner wins"), Active.AtFrame == 99);
		}
		TEST_ASSERT_TRUE(TEXT("outer restored"), TryGetActiveOpSchedule(Active));
		TEST_ASSERT_EQUAL_INT(TEXT("outer frames restored"), Active.AfterFrames, 2);
	}
	TEST_ASSERT_FALSE(TEXT("no schedule after the scope"), TryGetActiveOpSchedule(Active));
}

void UMTFDeferred_KillSwitch_Off::RunTest_Implementation(UModularTestSuite* Suite)
{
	IConsoleVariable* KillSwitch = IConsoleManager::Get().FindConsoleVariable(DeferredRepliesCVarName);
	TEST_REQUIRE_TRUE(TEXT("kill switch cvar exists"), KillSwitch != nullptr);
	const int32 PriorValue = KillSwitch->GetInt();
	ON_SCOPE_EXIT
	{
		KillSwitch->Set(PriorValue, ECVF_SetByCode);
	};

	KillSwitch->Set(1, ECVF_SetByCode);
	TEST_ASSERT_TRUE(TEXT("enabled with the switch on"), AreDeferredRepliesEnabled());

	KillSwitch->Set(0, ECVF_SetByCode);
	TEST_ASSERT_FALSE(TEXT("disabled with the switch off"), AreDeferredRepliesEnabled());

	{
		FMTFOpDeferScope Scope;
		TEST_ASSERT_TRUE(TEXT("off: returns the predicate value"), DeferReplyUntil([]() -> bool { return true; }));
		TEST_ASSERT_FALSE(TEXT("off: predicate false returns false"), DeferReplyUntil([]() -> bool { return false; }));
		TEST_ASSERT_FALSE(TEXT("off: nothing deferred"), Scope.IsDeferred());
	}

	FMTFOpSchedule Active;
	{
		FMTFScopedOpSchedule Scheduled(FMTFOpSchedule::MakeNextFrame());
		TEST_ASSERT_FALSE(TEXT("off: schedule ignored"), TryGetActiveOpSchedule(Active));
	}
}

void UMTFDeferred_InProcessWaiter::RunTest_Implementation(UModularTestSuite* Suite)
{
	int32 WaiterCalls = 0;
	int32 NestedCalls = 0;
	bool bNestedHeld = true;
	int32 OtherOwner = 0;

	FLocalWaiters Waiters;
	Waiters.Owner = &WaiterCalls;
	Waiters.Defer = [&WaiterCalls](TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options) -> bool
	{
		++WaiterCalls;
		for (int32 Tick = 0; Tick < 10; ++Tick)
		{
			if (Predicate())
			{
				return true;
			}
		}
		return false;
	};

	// A backend may be alive around this test: its waiters come back at the end instead of being cleared.
	FLocalWaiters Previous = ExchangeLocalWaiters(MoveTemp(Waiters));
	ON_SCOPE_EXIT
	{
		ExchangeLocalWaiters(MoveTemp(Previous));
	};
	TEST_ASSERT_TRUE(TEXT("waiter registered"), HasLocalDeferWaiter());

	int32 Evaluations = 0;
	const bool bHeld = DeferReplyUntil([&Evaluations]() -> bool { return ++Evaluations >= 4; });
	TEST_ASSERT_TRUE(TEXT("returns once the predicate held"), bHeld);
	TEST_ASSERT_EQUAL_INT(TEXT("waiter used"), WaiterCalls, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("predicate evaluated until it held"), Evaluations, 4);

	// A call from inside a predicate fails clearly: it logs an error naming the wait, evaluates once and does not wait again.
	AddExpectedError(TEXT("DeferReplyUntil called inside a DeferReplyUntil predicate (nested wait)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	FLocalWaiters SingleEvalWaiters;
	SingleEvalWaiters.Owner = &WaiterCalls;
	SingleEvalWaiters.Defer = [&WaiterCalls](TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options) -> bool
	{
		++WaiterCalls;
		return Predicate();
	};
	ExchangeLocalWaiters(MoveTemp(SingleEvalWaiters));
	FMTFDeferOptions NestedOptions;
	NestedOptions.Label = TEXT("nested wait");
	const bool bOuter = DeferReplyUntil([&NestedCalls, &bNestedHeld, &NestedOptions]() -> bool
	{
		++NestedCalls;
		bNestedHeld = DeferReplyUntil([]() -> bool { return false; }, NestedOptions);
		return true;
	});
	TEST_ASSERT_TRUE(TEXT("outer returns"), bOuter);
	TEST_ASSERT_EQUAL_INT(TEXT("outer predicate ran once"), NestedCalls, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("nested call did not reach the waiter"), WaiterCalls, 2);
	TEST_ASSERT_FALSE(TEXT("nested call returned its predicate value"), bNestedHeld);

	// An unlabeled nested call still names itself in the error.
	AddExpectedError(TEXT("DeferReplyUntil called inside a DeferReplyUntil predicate (unnamed)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	DeferReplyUntil([]() -> bool { return DeferReplyUntil([]() -> bool { return true; }); });

	// The backend marks every TickUntil predicate it runs: a call from one logs an error and evaluates once, without any nested DeferReplyUntil.
	AddExpectedError(TEXT("DeferReplyUntil called inside a TickUntil predicate (in tick)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	const int32 CallsBeforeTick = WaiterCalls;
	FMTFDeferOptions TickOptions;
	TickOptions.Label = TEXT("in tick");
	bool bInTickHeld = true;
	{
		const FScopedLocalWaitPredicate InsidePredicate;
		bInTickHeld = DeferReplyUntil([]() -> bool { return false; }, TickOptions);
	}
	TEST_ASSERT_FALSE(TEXT("a call inside a TickUntil predicate returns its predicate value"), bInTickHeld);
	TEST_ASSERT_EQUAL_INT(TEXT("a call inside a TickUntil predicate does not reach the waiter"), WaiterCalls, CallsBeforeTick);
	TEST_ASSERT_TRUE(TEXT("after the predicate the waiter is used again"), DeferReplyUntil([]() -> bool { return true; }));
	TEST_ASSERT_EQUAL_INT(TEXT("the waiter ran for the later call"), WaiterCalls, CallsBeforeTick + 1);

	// Installing returns the replaced set, so a caller can put it back
	FLocalWaiters Other;
	Other.Owner = &OtherOwner;
	Other.Defer = [](TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options) -> bool { return Predicate(); };
	FLocalWaiters Replaced = ExchangeLocalWaiters(MoveTemp(Other));
	TEST_ASSERT_TRUE(TEXT("the exchange returns the replaced set with its owner"), (Replaced.Owner == &WaiterCalls) && (Replaced.Defer != nullptr));
	ExchangeLocalWaiters(MoveTemp(Replaced));

	// A backend clears only its own waiters
	ClearLocalWaiters(&OtherOwner);
	TEST_ASSERT_TRUE(TEXT("another owner's clear leaves the waiters"), HasLocalDeferWaiter());
	ClearLocalWaiters(&WaiterCalls);
	TEST_ASSERT_FALSE(TEXT("the owner's clear removes them"), HasLocalDeferWaiter());
}

void UMTFDeferred_Wire_ResendSkippedWhenDeferred::RunTest_Implementation(UModularTestSuite* Suite)
{
	TEST_ASSERT_TRUE(TEXT("stale plain record is resent"), ShouldResendPendingOp(false, 20.0, 10.0, 5.0));
	TEST_ASSERT_FALSE(TEXT("fresh plain record is not resent"), ShouldResendPendingOp(false, 12.0, 10.0, 5.0));
	TEST_ASSERT_FALSE(TEXT("stale deferred record is never resent"), ShouldResendPendingOp(true, 1000.0, 10.0, 5.0));

	TEST_ASSERT_TRUE(TEXT("extra wait covers the timeout plus slack"), GetDeferExtraSeconds(10.0) > 10.0);
	TEST_ASSERT_TRUE(TEXT("a schedule ack still gets slack"), GetDeferExtraSeconds(0.0) > 0.0);

	// Process-wide controller values: put back what other tests of this run left.
	const double PriorExtraSeconds = GetControllerDeferExtraSeconds();
	int64 PriorRan = 0;
	int64 PriorReplied = 0;
	GetLastOpFrames(PriorRan, PriorReplied);
	const int64 PriorAfterMessageSequence = GetLastOpReplyAfterMessageSequence();
	ON_SCOPE_EXIT
	{
		SetControllerDeferExtraSeconds(PriorExtraSeconds);
		SetLastOpFrames(PriorRan, PriorReplied, PriorAfterMessageSequence);
	};

	SetControllerDeferExtraSeconds(12.0);
	TEST_ASSERT_TRUE(TEXT("extra wait published"), GetControllerDeferExtraSeconds() == 12.0);
	SetControllerDeferExtraSeconds(0.0);
	TEST_ASSERT_TRUE(TEXT("extra wait cleared"), GetControllerDeferExtraSeconds() == 0.0);

	SetLastOpFrames(7, 19, 0);
	int64 Ran = 0;
	int64 Replied = 0;
	TEST_ASSERT_TRUE(TEXT("frames of the last reply"), GetLastOpFrames(Ran, Replied));
	TEST_ASSERT_TRUE(TEXT("RanAtFrame"), Ran == 7);
	TEST_ASSERT_TRUE(TEXT("RepliedAtFrame"), Replied == 19);
}

void UMTFDeferred_Wire_DeferFieldsRoundTrip::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFOpReply Reply;
	Reply.CorrelationId = 4;
	Reply.RanAtFrame = 123456789012LL;
	Reply.RepliedAtFrame = 123456789042LL;
	Reply.bDeferTimedOut = true;

	FMTFOpDispatchByHash Dispatch;
	Dispatch.CorrelationId = 9;
	Dispatch.RunAtFrame = 98765432101LL;
	Dispatch.RunAfterFrames = 3;

	FMTFOpDeferred Ack;
	Ack.CorrelationId = 11;
	Ack.TimeoutSeconds = 7.5;

	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FMTFOpReply::StaticStruct()->SerializeItem(Writer, &Reply, nullptr);
		FMTFOpDispatchByHash::StaticStruct()->SerializeItem(Writer, &Dispatch, nullptr);
		FMTFOpDeferred::StaticStruct()->SerializeItem(Writer, &Ack, nullptr);
	}

	FMTFOpReply ReadReply;
	FMTFOpDispatchByHash ReadDispatch;
	FMTFOpDeferred ReadAck;
	{
		FMemoryReader Reader(Bytes);
		FMTFOpReply::StaticStruct()->SerializeItem(Reader, &ReadReply, nullptr);
		FMTFOpDispatchByHash::StaticStruct()->SerializeItem(Reader, &ReadDispatch, nullptr);
		FMTFOpDeferred::StaticStruct()->SerializeItem(Reader, &ReadAck, nullptr);
	}

	TEST_ASSERT_TRUE(TEXT("RanAtFrame survives"), ReadReply.RanAtFrame == Reply.RanAtFrame);
	TEST_ASSERT_TRUE(TEXT("RepliedAtFrame survives"), ReadReply.RepliedAtFrame == Reply.RepliedAtFrame);
	TEST_ASSERT_TRUE(TEXT("bDeferTimedOut survives"), ReadReply.bDeferTimedOut);
	TEST_ASSERT_TRUE(TEXT("RunAtFrame survives"), ReadDispatch.RunAtFrame == Dispatch.RunAtFrame);
	TEST_ASSERT_EQUAL_INT(TEXT("RunAfterFrames survives"), ReadDispatch.RunAfterFrames, 3);
	TEST_ASSERT_EQUAL_INT(TEXT("ack correlation survives"), ReadAck.CorrelationId, 11);
	TEST_ASSERT_TRUE(TEXT("ack timeout survives"), ReadAck.TimeoutSeconds == 7.5);

	FMTFOpReply Defaults;
	TEST_ASSERT_TRUE(TEXT("new reply fields default to zero"), Defaults.RanAtFrame == 0 && Defaults.RepliedAtFrame == 0 && !Defaults.bDeferTimedOut);
}

void UMTFDeferred_E2E_ReplyAfterFrames::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const int64 StartFrame = Ops->DeferFrames(10);
	int64 RanAtFrame = 0;
	int64 RepliedAtFrame = 0;
	TEST_REQUIRE_TRUE(TEXT("the reply carries frames"), GetLastOpFrames(RanAtFrame, RepliedAtFrame));
	TEST_ASSERT_TRUE(TEXT("body ran at the frame it reported"), RanAtFrame == StartFrame);
	TEST_ASSERT_TRUE(TEXT("reply held for at least 10 frames"), (RepliedAtFrame - RanAtFrame) >= 10);
}

void UMTFDeferred_E2E_TimeoutReported::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	// The failed op reports its timeout text as an error; any count of at least one.
	AddExpectedError(TEXT("deferred reply timed out after"), 0);

	const double StartSeconds = FPlatformTime::Seconds();
	const bool bResult = Ops->DeferNever(1.0);
	const double Waited = FPlatformTime::Seconds() - StartSeconds;
	TEST_ASSERT_FALSE(TEXT("a timed out deferral fails the op"), bResult);

	// The worker's 1 s timeout is not scaled. Without it the controller wait only ends at its own cap, 2 s of slack later (GetDeferExtraSeconds), so 2.5 s tells the two apart and leaves 1.5 s for load.
	TEST_ASSERT_TRUE(TEXT("the op was not failed before the deferral timeout"), Waited >= 0.95);
	TEST_ASSERT_TRUE(TEXT("the wait ended by the deferral timeout, not the controller cap"), Waited < 2.5);

	TEST_ASSERT_TRUE(TEXT("the worker is alive after the timeout"), Ops->ReportFrame() > 0);
}

void UMTFDeferred_E2E_LongerThanResendInterval::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const double StartSeconds = FPlatformTime::Seconds();
	TEST_ASSERT_TRUE(TEXT("a 7 s deferral replies ok"), Ops->DeferSeconds(7.0));
	TEST_ASSERT_TRUE(TEXT("the reply came after the deferral"), (FPlatformTime::Seconds() - StartSeconds) >= 6.5);
}

void UMTFDeferred_E2E_ScheduleFrames::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const int64 FrameBefore = Ops->ReportFrame();

	int64 NextFrameRan = 0;
	{
		FMTFScopedOpSchedule Scoped(FMTFOpSchedule::MakeNextFrame());
		NextFrameRan = Ops->ReportFrame();
	}
	int64 RanAtFrame = 0;
	int64 RepliedAtFrame = 0;
	TEST_REQUIRE_TRUE(TEXT("the reply carries frames"), GetLastOpFrames(RanAtFrame, RepliedAtFrame));
	TEST_ASSERT_TRUE(TEXT("next frame op ran after the earlier op"), NextFrameRan > FrameBefore);
	TEST_ASSERT_TRUE(TEXT("RanAtFrame matches the frame the body saw"), RanAtFrame == NextFrameRan);

	// The target is about 2 s of worker frames ahead, so the dispatch is not late at any frame rate (a fixed 120 frames is 0.5 s at 240 fps).
	const double RateStartSeconds = FPlatformTime::Seconds();
	const int64 RateStartFrame = Ops->ReportFrame();
	TEST_REQUIRE_TRUE(TEXT("controller ticks while the frame rate is measured"), Env->TickUntil(TEXT("measure frame rate"), [RateStartSeconds]() { return (FPlatformTime::Seconds() - RateStartSeconds) >= 0.25; }, FMTFWaitOptions{ .MaxSeconds = 30.0 }));
	const int64 RateEndFrame = Ops->ReportFrame();
	const double FramesPerSecond = static_cast<double>(RateEndFrame - RateStartFrame) / (FPlatformTime::Seconds() - RateStartSeconds);
	const int64 FramesAhead = FMath::Max<int64>(120, static_cast<int64>(FramesPerSecond * 2.0));

	const int64 TargetFrame = RateEndFrame + FramesAhead;
	int64 AtFrameRan = 0;
	{
		FMTFScopedOpSchedule Scoped(FMTFOpSchedule::MakeAtFrame(TargetFrame));
		AtFrameRan = Ops->ReportFrame();
	}
	TEST_ASSERT_TRUE(TEXT("the op ran exactly at the target frame"), AtFrameRan == TargetFrame);

	const int64 AfterRan = Ops->ReportFrame();
	TEST_ASSERT_TRUE(TEXT("an op after the scheduled one does not see an earlier frame"), AfterRan >= TargetFrame);
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, bool, BeginMarkerChannel, FName, Channel)

bool UMTFDeferred_ServerOps::BeginMarkerChannel_Impl(FName Channel)
{
	GDeferMarker = -1;

	// Only op replies carry this channel's state: it is never marked dirty after the subscribe reply, so no frame push follows.
	FMTFStateChannelSettings Settings;
	Settings.bPushOnlyWhenDirty = true;

	TFunction<void(FMTFStatePush_TestState&)> Fill = [](FMTFStatePush_TestState& OutState)
	{
		OutState.Marker = GDeferMarker;
		OutState.Frame = static_cast<int64>(GFrameCounter);
	};
	return SetStateChannel<FMTFStatePush_TestState>(Channel, MoveTemp(Fill), Settings);
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, bool, EndMarkerChannel, FName, Channel)

bool UMTFDeferred_ServerOps::EndMarkerChannel_Impl(FName Channel)
{
	ClearStateChannel(Channel);
	return true;
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, int64, DeferMarkFrames, int32, Frames)

int64 UMTFDeferred_ServerOps::DeferMarkFrames_Impl(int32 Frames)
{
	const int64 StartFrame = static_cast<int64>(GFrameCounter);
	const int64 TargetFrame = StartFrame + Frames;
	GDeferMarker = -1;

	FMTFDeferOptions Options;
	Options.Label = TEXT("DeferMarkFrames");
	DeferReplyUntil([TargetFrame]() -> bool
	{
		const int64 Frame = static_cast<int64>(GFrameCounter);
		if (Frame < TargetFrame)
		{
			return false;
		}
		GDeferMarker = static_cast<int32>(Frame);
		return true;
	}, Options);
	return StartFrame;
}

void UMTFDeferred_E2E_ReplyCarriesStateAtCompletion::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	const FName Channel(TEXT("Deferred.ReplyCarriesStateAtCompletion"));
	TArray<FMTFStatePushPayload> States;
	Server->DrainStatePushes(Channel, States);
	TEST_REQUIRE_TRUE(TEXT("channel registered on the worker"), Ops->BeginMarkerChannel(Channel));
	Server->DrainStatePushes(Channel, States);
	States.Reset();

	const int64 StartFrame = Ops->DeferMarkFrames(10);
	int64 RanAtFrame = 0;
	int64 RepliedAtFrame = 0;
	TEST_REQUIRE_TRUE(TEXT("the reply carries frames"), GetLastOpFrames(RanAtFrame, RepliedAtFrame));
	TEST_REQUIRE_TRUE(TEXT("a state rides the deferred reply"), Server->DrainStatePushes(Channel, States) >= 1);

	FMTFStatePush_TestState Completed;
	TEST_REQUIRE_TRUE(TEXT("reply state unmarshals"), UE::MTF::UnmarshalStatePayload<FMTFStatePush_TestState>(States.Last(), Completed));
	TEST_ASSERT_TRUE(TEXT("the reply was held for at least 10 frames"), (RepliedAtFrame - StartFrame) >= 10);
	TEST_ASSERT_TRUE(TEXT("the state is from the frame the wait ended, not the body frame"), Completed.Frame == RepliedAtFrame);
	TEST_ASSERT_TRUE(TEXT("the state has the marker the predicate set"), Completed.Marker == static_cast<int32>(RepliedAtFrame));

	Ops->EndMarkerChannel(Channel);
}

void UMTFDeferred_E2E_InProcessParity::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	const int64 StartFrame = Ops->DeferFrames(10);
	TEST_ASSERT_TRUE(TEXT("the call returned after at least 10 frames"), (static_cast<int64>(GFrameCounter) - StartFrame) >= 10);

	const int64 FrameBefore = Ops->ReportFrame();
	int64 ScheduledRan = 0;
	{
		FMTFScopedOpSchedule Scoped(FMTFOpSchedule::MakeAfterFrames(3));
		ScheduledRan = Ops->ReportFrame();
	}
	TEST_ASSERT_TRUE(TEXT("a scheduled op ran after the frames passed"), (ScheduledRan - FrameBefore) >= 3);
}

void UMTFDeferred_RepeatUntilTrue_Register::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TFunction<UWorld*()> NoWorld = []() -> UWorld* { return nullptr; };
	const TArray<uint8> NoArgs;

	{
		GFakeRunCount = 0;
		GFakeTrueFromRun = 3;
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		TEST_ASSERT_TRUE(TEXT("a false first run registers the repeat"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 7.0));
		TEST_ASSERT_TRUE(TEXT("the op is deferred"), Scope.IsDeferred());
		TEST_ASSERT_TRUE(TEXT("the worker timeout comes from the dispatch"), Scope.GetOptions().TimeoutSeconds == 7.0);
		TEST_ASSERT_FALSE(TEXT("the wait has a label for timeout errors"), Scope.GetOptions().Label.IsEmpty());
		TEST_ASSERT_TRUE(TEXT("the held reply carries true"), ReadBoolReturn(Reply));
		TEST_ASSERT_EQUAL_INT(TEXT("failures of the false first run are dropped"), Reply.Failures.Num(), 0);
		TEST_ASSERT_EQUAL_INT(TEXT("registering does not run the op"), GFakeRunCount, 0);
	}

	{
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		TEST_ASSERT_TRUE(TEXT("no timeout in the dispatch registers"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 0.0));
		TEST_ASSERT_TRUE(TEXT("no timeout in the dispatch means no cap"), Scope.GetOptions().TimeoutSeconds == 0.0);
	}

	{
		FMTFOpReply Reply = MakeFalseReply();
		FString MarshalError;
		const bool bTrue = true;
		MarshalValue(Reply.MarshalledReturn, bTrue, MarshalError);
		FMTFOpDeferScope Scope;
		TEST_ASSERT_FALSE(TEXT("a true first run is not deferred"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 7.0));
		TEST_ASSERT_FALSE(TEXT("nothing deferred"), Scope.IsDeferred());
		TEST_ASSERT_EQUAL_INT(TEXT("the first run's failures stay"), Reply.Failures.Num(), 1);
	}

	{
		FMTFOpReply Reply = MakeFalseReply();
		Reply.bSucceeded = false;
		FMTFOpDeferScope Scope;
		TEST_ASSERT_FALSE(TEXT("a failed first run is not deferred"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 7.0));
		FMTFOpReply SucceededReply = MakeFalseReply();
		TEST_ASSERT_FALSE(TEXT("a missing trampoline is not deferred"), TryRegisterRepeatUntilTrue(Scope, nullptr, NoWorld, NoArgs, SucceededReply, 7.0));
	}

	{
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		Scope.Register([]() -> bool { return true; }, FMTFDeferOptions());
		TEST_ASSERT_FALSE(TEXT("an op that already deferred is left alone"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 7.0));
	}

	IConsoleVariable* KillSwitch = IConsoleManager::Get().FindConsoleVariable(DeferredRepliesCVarName);
	TEST_REQUIRE_TRUE(TEXT("kill switch cvar exists"), KillSwitch != nullptr);
	const int32 PriorValue = KillSwitch->GetInt();
	ON_SCOPE_EXIT
	{
		KillSwitch->Set(PriorValue, ECVF_SetByCode);
	};

	KillSwitch->Set(0, ECVF_SetByCode);
	FMTFOpReply Reply = MakeFalseReply();
	FMTFOpDeferScope Scope;
	TEST_ASSERT_FALSE(TEXT("deferred replies off: the reply goes out as it is"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 7.0));
}

void UMTFDeferred_RepeatUntilTrue_Repeats::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TFunction<UWorld*()> NoWorld = []() -> UWorld* { return nullptr; };
	const TArray<uint8> NoArgs;

	{
		// Frames 11 and 12 run the op and it is still false, frame 13 holds: one reply, true, failures of the last run only.
		GFakeRunCount = 0;
		GFakeTrueFromRun = 3;
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		TEST_REQUIRE_TRUE(TEXT("registered"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 10.0));

		FMTFPendingReply Entry = MakePending(1, Scope.TakePredicate(), 10, 0.0, 10.0, 0);
		Entry.bLastEvalFailuresOnly = Scope.GetOptions().bLastEvalFailuresOnly;
		Entry.Reply = MoveTemp(Reply);
		FMTFDeferredOpQueue Queue;
		Queue.AddPending(MoveTemp(Entry));

		int32 SentCount = 0;
		FMTFOpReply Final;
		const auto Complete = [&SentCount, &Final](FMTFPendingReply&& Done)
		{
			++SentCount;
			Final = Done.Reply;
		};

		Queue.TickPending(11, 0.1, Complete);
		Queue.TickPending(12, 0.2, Complete);
		TEST_ASSERT_EQUAL_INT(TEXT("no reply while the op returns false"), SentCount, 0);
		TEST_ASSERT_EQUAL_INT(TEXT("the op ran once per frame"), GFakeRunCount, 2);

		Queue.TickPending(13, 0.3, Complete);
		TEST_ASSERT_EQUAL_INT(TEXT("one reply when the op returns true"), SentCount, 1);
		TEST_ASSERT_EQUAL_INT(TEXT("the op ran three times"), GFakeRunCount, 3);
		TEST_ASSERT_TRUE(TEXT("the reply succeeded"), Final.bSucceeded);
		TEST_ASSERT_FALSE(TEXT("not a timeout"), Final.bDeferTimedOut);
		TEST_ASSERT_TRUE(TEXT("the reply value is true"), ReadBoolReturn(Final));
		TEST_ASSERT_TRUE(TEXT("replied at the frame it held"), Final.RepliedAtFrame == 13);
		TEST_REQUIRE_EQUAL_INT(TEXT("only the last run's failure is kept"), Final.Failures.Num(), 1);
		TEST_ASSERT_TRUE(TEXT("it is the run that returned true"), Final.Failures[0].FormattedMessage == TEXT("run 3"));
		TEST_ASSERT_FALSE(TEXT("nothing left pending"), Queue.HasWork());
	}

	{
		// Never true: the seconds cap ends it as a failed, timed out reply that carries the failures of the last run only.
		GFakeRunCount = 0;
		GFakeTrueFromRun = 100000;
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		TEST_REQUIRE_TRUE(TEXT("registered"), TryRegisterRepeatUntilTrue(Scope, &FakeRepeatTrampoline, NoWorld, NoArgs, Reply, 5.0));

		FMTFPendingReply Entry = MakePending(2, Scope.TakePredicate(), 10, 0.0, 5.0, 0);
		Entry.bLastEvalFailuresOnly = Scope.GetOptions().bLastEvalFailuresOnly;
		Entry.Reply = MoveTemp(Reply);
		FMTFDeferredOpQueue Queue;
		Queue.AddPending(MoveTemp(Entry));

		int32 SentCount = 0;
		FMTFOpReply Final;
		const auto Complete = [&SentCount, &Final](FMTFPendingReply&& Done)
		{
			++SentCount;
			Final = Done.Reply;
		};

		Queue.TickPending(11, 1.0, Complete);
		TEST_ASSERT_EQUAL_INT(TEXT("no reply before the timeout"), SentCount, 0);
		Queue.TickPending(12, 6.0, Complete);
		TEST_ASSERT_EQUAL_INT(TEXT("one reply at the timeout"), SentCount, 1);
		TEST_ASSERT_FALSE(TEXT("a timeout fails the op"), Final.bSucceeded);
		TEST_ASSERT_TRUE(TEXT("a timeout is flagged"), Final.bDeferTimedOut);
		TEST_REQUIRE_EQUAL_INT(TEXT("only the last run's failure is kept"), Final.Failures.Num(), 1);
		TEST_ASSERT_TRUE(TEXT("it is the last run that returned false"), Final.Failures[0].FormattedMessage == FString::Printf(TEXT("run %d"), GFakeRunCount));
	}

	{
		// A repeat run that cannot execute ends the wait with a failure the test sees.
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		TEST_REQUIRE_TRUE(TEXT("registered"), TryRegisterRepeatUntilTrue(Scope, &FakeErrorTrampoline, NoWorld, NoArgs, Reply, 5.0));

		TFunction<bool()> Predicate = Scope.TakePredicate();
		FMTFOpCaptureScope Capture;
		const bool bHeld = Predicate();
		TArray<FMTFRemoteFailure> Failures = Capture.ConsumeFailures();
		TEST_ASSERT_TRUE(TEXT("the wait ends"), bHeld);
		TEST_REQUIRE_EQUAL_INT(TEXT("one failure"), Failures.Num(), 1);
		TEST_ASSERT_TRUE(TEXT("the failure is a Require"), Failures[0].Severity == EMTFRemoteFailureSeverity::Require);
		TEST_ASSERT_TRUE(TEXT("the failure names the cause"), Failures[0].FormattedMessage.Contains(TEXT("fake op error")));
	}

	{
		// A repeat run that defers cannot wait a second time: it ends the wait with a failure instead of being evaluated once and ignored.
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		TEST_REQUIRE_TRUE(TEXT("registered"), TryRegisterRepeatUntilTrue(Scope, &FakeDeferringTrampoline, NoWorld, NoArgs, Reply, 5.0));

		TFunction<bool()> Predicate = Scope.TakePredicate();
		FMTFOpCaptureScope Capture;
		const bool bHeld = Predicate();
		TArray<FMTFRemoteFailure> Failures = Capture.ConsumeFailures();
		TEST_ASSERT_TRUE(TEXT("the wait ends"), bHeld);
		TEST_REQUIRE_EQUAL_INT(TEXT("one failure"), Failures.Num(), 1);
		TEST_ASSERT_TRUE(TEXT("the failure names DeferReplyUntil"), Failures[0].FormattedMessage.Contains(TEXT("DeferReplyUntil")));
	}
}

void UMTFDeferred_RepeatUntilTrue_ControllerSide::RunTest_Implementation(UModularTestSuite* Suite)
{
	double Timeout = -1.0;
	TEST_ASSERT_FALSE(TEXT("no scope, no repeat"), TryGetActiveRepeatUntilTrue(Timeout));

	{
		FMTFScopedRepeatUntilTrue Off(false, 5.0);
		TEST_ASSERT_FALSE(TEXT("a disabled scope is inert"), TryGetActiveRepeatUntilTrue(Timeout));
	}

	{
		FMTFScopedRepeatUntilTrue On(true, 5.0);
		TEST_ASSERT_TRUE(TEXT("an enabled scope stamps"), TryGetActiveRepeatUntilTrue(Timeout));
		TEST_ASSERT_TRUE(TEXT("with its timeout"), Timeout == 5.0);
		{
			FMTFScopedRepeatUntilTrue Inner(true, 9.0);
			TEST_ASSERT_TRUE(TEXT("the inner scope wins"), TryGetActiveRepeatUntilTrue(Timeout) && Timeout == 9.0);
		}
		{
			FMTFScopedRepeatUntilTrue InnerOff(false, 1.0);
			TEST_ASSERT_TRUE(TEXT("a disabled inner scope leaves the outer one"), TryGetActiveRepeatUntilTrue(Timeout) && Timeout == 5.0);
		}
		TEST_ASSERT_TRUE(TEXT("the outer scope is back"), TryGetActiveRepeatUntilTrue(Timeout) && Timeout == 5.0);
	}
	TEST_ASSERT_FALSE(TEXT("no repeat after the scopes end"), TryGetActiveRepeatUntilTrue(Timeout));

	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(WorkerSideTickUntilCVarName);
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const int32 PriorValue = Cvar->GetInt();
	const bool bLeftAtDefault = (Cvar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor;
	ON_SCOPE_EXIT
	{
		Cvar->Set(PriorValue, ECVF_SetByCode);
	};
	if (bLeftAtDefault)
	{
		TEST_ASSERT_FALSE(TEXT("the default is off"), IsWorkerSideTickUntilEnabled());
	}
	Cvar->Set(0, ECVF_SetByCode);
	TEST_ASSERT_FALSE(TEXT("off: the controller polls"), IsWorkerSideTickUntilEnabled());
	Cvar->Set(1, ECVF_SetByCode);
	TEST_ASSERT_TRUE(TEXT("on: the controller sends one dispatch"), IsWorkerSideTickUntilEnabled());

	const int64 DispatchesBefore = GetControllerOpDispatchCount();
	AddControllerOpDispatch();
	AddControllerOpDispatch();
	TEST_ASSERT_TRUE(TEXT("the dispatch counter counts"), (GetControllerOpDispatchCount() - DispatchesBefore) == 2);

	FMTFOpDispatchByHash Dispatch;
	Dispatch.bRepeatUntilTrue = true;
	Dispatch.RepeatTimeoutSeconds = 12.5;

	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FMTFOpDispatchByHash::StaticStruct()->SerializeItem(Writer, &Dispatch, nullptr);
	}

	FMTFOpDispatchByHash ReadDispatch;
	{
		FMemoryReader Reader(Bytes);
		FMTFOpDispatchByHash::StaticStruct()->SerializeItem(Reader, &ReadDispatch, nullptr);
	}
	TEST_ASSERT_TRUE(TEXT("bRepeatUntilTrue survives"), ReadDispatch.bRepeatUntilTrue);
	TEST_ASSERT_TRUE(TEXT("RepeatTimeoutSeconds survives"), ReadDispatch.RepeatTimeoutSeconds == 12.5);

	FMTFOpDispatchByHash Defaults;
	TEST_ASSERT_TRUE(TEXT("the new dispatch fields default to off"), !Defaults.bRepeatUntilTrue && Defaults.RepeatTimeoutSeconds == 0.0);
}

void UMTFDeferred_E2E_WorkerSideTickUntil::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(WorkerSideTickUntilCVarName);
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const int32 PriorValue = Cvar->GetInt();
	ON_SCOPE_EXIT
	{
		Cvar->Set(PriorValue, ECVF_SetByCode);
	};
	Cvar->Set(1, ECVF_SetByCode);

	Server->RunInline(MTF_OP(TEXT("ResetRepeatEvalCountOn")), [](UWorld*) { GRepeatEvalCount = 0; });

	const int64 TargetFrame = Ops->ReportFrame() + 20;
	const int64 DispatchesBefore = GetControllerOpDispatchCount();
	const bool bReached = Env->TickUntilInline(
		Server, MTF_OP(TEXT("repeat until worker frame on")),
		[](UWorld*, int64 Target) -> bool
		{
			++GRepeatEvalCount;
			return static_cast<int64>(GFrameCounter) >= Target;
		},
		TargetFrame);
	const int64 Dispatches = GetControllerOpDispatchCount() - DispatchesBefore;

	TEST_ASSERT_TRUE(TEXT("the worker frame was reached"), bReached);
	TEST_ASSERT_TRUE(TEXT("one dispatch for the whole wait"), Dispatches == 1);

	const int32 Evals = Server->RunInline(MTF_OP(TEXT("ReadRepeatEvalCountOn")), [](UWorld*) -> int32 { return GRepeatEvalCount; });
	TEST_ASSERT_TRUE(TEXT("the op ran on the worker"), Evals >= 1);
	UE_LOGF(LogModularTest, Log, "WorkerSideTickUntil: dispatches=%lld worker runs=%d", Dispatches, Evals);
}

void UMTFDeferred_E2E_TickUntilPollsWhenOff::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(WorkerSideTickUntilCVarName);
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const int32 PriorValue = Cvar->GetInt();
	ON_SCOPE_EXIT
	{
		Cvar->Set(PriorValue, ECVF_SetByCode);
	};
	Cvar->Set(0, ECVF_SetByCode);

	Server->RunInline(MTF_OP(TEXT("ResetRepeatEvalCountOff")), [](UWorld*) { GRepeatEvalCount = 0; });

	const int64 TargetFrame = Ops->ReportFrame() + 20;
	const int64 DispatchesBefore = GetControllerOpDispatchCount();
	const bool bReached = Env->TickUntilInline(
		Server, MTF_OP(TEXT("repeat until worker frame off")),
		[](UWorld*, int64 Target) -> bool
		{
			++GRepeatEvalCount;
			return static_cast<int64>(GFrameCounter) >= Target;
		},
		TargetFrame);
	const int64 Dispatches = GetControllerOpDispatchCount() - DispatchesBefore;

	TEST_ASSERT_TRUE(TEXT("the worker frame was reached"), bReached);

	// Polling: every dispatch is one run of the op, so the counts match.
	const int32 Evals = Server->RunInline(MTF_OP(TEXT("ReadRepeatEvalCountOff")), [](UWorld*) -> int32 { return GRepeatEvalCount; });
	TEST_ASSERT_TRUE(TEXT("at least one dispatch"), Dispatches >= 1);
	TEST_ASSERT_TRUE(TEXT("one worker run per dispatch while polling"), Dispatches == static_cast<int64>(Evals));
	UE_LOGF(LogModularTest, Log, "TickUntilPollsWhenOff: dispatches=%lld worker runs=%d", Dispatches, Evals);
}

void UMTFDeferred_E2E_InProcessTickUntil::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(WorkerSideTickUntilCVarName);
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const int32 PriorValue = Cvar->GetInt();
	ON_SCOPE_EXIT
	{
		Cvar->Set(PriorValue, ECVF_SetByCode);
	};
	Cvar->Set(1, ECVF_SetByCode);

	// No wire here: the lambda runs inline and the controller still polls, so the cvar changes nothing.
	GRepeatEvalCount = 0;
	const int64 TargetFrame = static_cast<int64>(GFrameCounter) + 20;
	const int64 DispatchesBefore = GetControllerOpDispatchCount();
	const bool bReached = Env->TickUntilInline(
		Server, MTF_OP(TEXT("repeat until frame in process")),
		[](UWorld*, int64 Target) -> bool
		{
			++GRepeatEvalCount;
			return static_cast<int64>(GFrameCounter) >= Target;
		},
		TargetFrame);

	TEST_ASSERT_TRUE(TEXT("the frame was reached"), bReached);
	TEST_ASSERT_TRUE(TEXT("the lambda ran until the frame"), GRepeatEvalCount >= 2);
	TEST_ASSERT_TRUE(TEXT("nothing went over the wire"), GetControllerOpDispatchCount() == DispatchesBefore);
}

void UMTFDeferred_E2E_WorkerSideTickUntilRepeats::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(WorkerSideTickUntilCVarName);
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const int32 PriorValue = Cvar->GetInt();
	ON_SCOPE_EXIT
	{
		Cvar->Set(PriorValue, ECVF_SetByCode);
	};
	Cvar->Set(1, ECVF_SetByCode);

	Server->RunInline(MTF_OP(TEXT("ResetRepeatEvalCountRepeats")), [](UWorld*) { GRepeatEvalCount = 0; });

	// The predicate is false on the first worker frames, so the worker has to run it more than once. The target is at least 60 frames, about 0.5 s of worker frames at a high rate, ahead of the dispatch.
	const double RateStartSeconds = FPlatformTime::Seconds();
	const int64 RateStartFrame = Ops->ReportFrame();
	TEST_REQUIRE_TRUE(TEXT("controller ticks while the frame rate is measured"), Env->TickUntil(TEXT("measure frame rate"), [RateStartSeconds]() { return (FPlatformTime::Seconds() - RateStartSeconds) >= 0.25; }, FMTFWaitOptions{ .MaxSeconds = 30.0 }));
	const int64 RateEndFrame = Ops->ReportFrame();
	const double FramesPerSecond = static_cast<double>(RateEndFrame - RateStartFrame) / (FPlatformTime::Seconds() - RateStartSeconds);
	const int64 TargetFrame = RateEndFrame + FMath::Max<int64>(60, static_cast<int64>(FramesPerSecond * 0.5));
	const int64 DispatchesBefore = GetControllerOpDispatchCount();
	const bool bReached = Env->TickUntilInline(
		Server, MTF_OP(TEXT("repeat until worker frame repeats")),
		[](UWorld*, int64 Target) -> bool
		{
			++GRepeatEvalCount;
			return static_cast<int64>(GFrameCounter) >= Target;
		},
		TargetFrame);
	const int64 Dispatches = GetControllerOpDispatchCount() - DispatchesBefore;

	const int32 Evals = Server->RunInline(MTF_OP(TEXT("ReadRepeatEvalCountRepeats")), [](UWorld*) -> int32 { return GRepeatEvalCount; });
	TEST_ASSERT_TRUE(TEXT("the worker frame was reached"), bReached);
	TEST_ASSERT_TRUE(TEXT("the worker ran the predicate more than once"), Evals > 1);
	TEST_ASSERT_TRUE(TEXT("one dispatch for the whole wait"), Dispatches == 1);
	UE_LOGF(LogModularTest, Log, "WorkerSideTickUntilRepeats: dispatches=%lld worker runs=%d", Dispatches, Evals);
}

void UMTFDeferred_E2E_WorkerSideTickUntilTimeout::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(WorkerSideTickUntilCVarName);
	TEST_REQUIRE_TRUE(TEXT("the cvar exists"), Cvar != nullptr);
	const int32 PriorValue = Cvar->GetInt();
	ON_SCOPE_EXIT
	{
		Cvar->Set(PriorValue, ECVF_SetByCode);
	};
	Cvar->Set(1, ECVF_SetByCode);

	// The worker gives up a little before the controller wait ends; the wait then runs out as a normal (expected) timeout.
	const bool bReached = Env->TickUntilInline(
		FMTFWaitOptions{ .MaxSeconds = 1.5, .bExpectTimeout = true }, Server, MTF_OP(TEXT("repeat never true")),
		[](UWorld*) -> bool { return false; });
	TEST_ASSERT_FALSE(TEXT("a predicate that never holds fails the wait"), bReached);

	// The worker's own cap ends the held reply; the async path returns the failure without logging it.
	TFuture<FMTFOpReplyResult> Pending;
	{
		FMTFScopedRepeatUntilTrue RepeatScope(true, 2.0);
		Pending = Server->RunInlineAsync(MTF_OP(TEXT("repeat never true reply")), [](UWorld*) -> bool { return false; });
	}

	TEST_REQUIRE_TRUE(TEXT("the worker replied after its cap"), Env->TickUntil(TEXT("repeat never true reply"), [&Pending]() -> bool { return Pending.IsReady(); }, FMTFWaitOptions{ .MaxSeconds = 15.0 }));

	const FMTFOpReplyResult Reply = Pending.Get();
	TEST_ASSERT_FALSE(TEXT("the timed out wait fails the reply"), Reply.bSucceeded);
	TEST_ASSERT_TRUE(TEXT("the controller sees the timeout flag"), Reply.bDeferTimedOut);
	TEST_ASSERT_TRUE(TEXT("the reply reports the deferral timeout"), Reply.ErrorText.Contains(TEXT("deferred reply timed out after")));
	TEST_ASSERT_TRUE(TEXT("the worker is alive after the timeout"), Ops->ReportFrame() > 0);
}

void UMTFDeferred_Queue_PredicateAddsPending::RunTest_Implementation(UModularTestSuite* Suite)
{
	// A predicate that queues more replies grows the pending array while TickPending iterates it.
	constexpr int32 AddedCount = 64;
	FMTFDeferredOpQueue Queue;
	bool bAdded = false;
	Queue.AddPending(MakePending(1, [&Queue, &bAdded]() -> bool
	{
		if (!bAdded)
		{
			bAdded = true;
			for (int32 Index = 0; Index < AddedCount; ++Index)
			{
				Queue.AddPending(MakePending(100 + Index, []() -> bool { return false; }, 0, 0.0, 10.0, 0));
			}
		}
		return true;
	}, 0, 0.0, 10.0, 0));

	TArray<int32> CompletedIds;
	const int32 CompletedCount = Queue.TickPending(1, 0.0, [&CompletedIds](FMTFPendingReply&& Done) { CompletedIds.Add(Done.CorrelationId); });
	TEST_ASSERT_EQUAL_INT(TEXT("only the first entry completed"), CompletedCount, 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("one reply sent"), CompletedIds.Num(), 1);
	TEST_ASSERT_EQUAL_INT(TEXT("the reply is the first entry's"), CompletedIds[0], 1);
	TEST_ASSERT_EQUAL_INT(TEXT("the added entries stay pending"), Queue.GetPendingCount(), AddedCount);
}

void UMTFDeferred_Schedule_BodyKeepsPostLoadGuard::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FMTFDeferredOpQueue Queue;
	int32 Runs = 0;
	{
		// A sync load routing PostLoad: a body due now waits for the next tick instead of running inside it.
		TGuardValue<bool> RoutingGuard(FUObjectThreadContext::Get().IsRoutingPostLoad, true);
		TEST_ASSERT_TRUE(TEXT("a body due now is handed to the queue"), Queue.Schedule(10, 1, MakeScheduledOpBodyForTest([&Runs]() { ++Runs; }, false), 10));
		TEST_ASSERT_EQUAL_INT(TEXT("not run while PostLoad routes"), Runs, 0);
	}

	DrainDeferredOpsForTest();
	TEST_ASSERT_EQUAL_INT(TEXT("runs when the deferred ops drain"), Runs, 1);
#endif
}

void UMTFDeferred_Schedule_AckedBodyFlag::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FMTFDeferredOpQueue Queue;
	bool bSawAcked = false;
	bool bSawPlain = true;
	Queue.Schedule(10, 1, MakeScheduledOpBodyForTest([&bSawAcked]() { bSawAcked = IsRunningAckedOpForTest(); }, true), 10);
	TEST_ASSERT_TRUE(TEXT("an acked body sees the flag"), bSawAcked);
	TEST_ASSERT_FALSE(TEXT("the flag is cleared afterwards"), IsRunningAckedOpForTest());

	Queue.Schedule(10, 2, MakeScheduledOpBodyForTest([&bSawPlain]() { bSawPlain = IsRunningAckedOpForTest(); }, false), 10);
	TEST_ASSERT_FALSE(TEXT("a body that ran on arrival does not see it"), bSawPlain);
#endif
}

void UMTFDeferred_Wire_AckSecondsForFrameWaits::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	TEST_ASSERT_TRUE(TEXT("a seconds timeout is sent as it is"), GetDeferAckSecondsForTest(7.0, 5) == 7.0);
	TEST_ASSERT_TRUE(TEXT("no cap stays no cap"), GetDeferAckSecondsForTest(0.0, 0) == 0.0);

	// Frame-only wait: frames x max(frame time, 1/60 s), so at least one second for 60 frames.
	const double SixtyFrames = GetDeferAckSecondsForTest(0.0, 60);
	TEST_ASSERT_TRUE(TEXT("60 frames cover at least a second"), SixtyFrames >= 0.99);
	TEST_ASSERT_TRUE(TEXT("more frames wait longer"), GetDeferAckSecondsForTest(0.0, 120) > SixtyFrames);
#endif
}

void UMTFDeferred_Env_WorkerRepeatTimeout::RunTest_Implementation(UModularTestSuite* Suite)
{
	TEST_ASSERT_TRUE(TEXT("the worker gives up a second before the wait"), UMTFEnv::GetWorkerRepeatTimeoutSeconds(10.0, false) == 9.0);
	TEST_ASSERT_TRUE(TEXT("a short wait keeps half of it"), UMTFEnv::GetWorkerRepeatTimeoutSeconds(1.5, false) == 0.75);
	TEST_ASSERT_TRUE(TEXT("suppressed timeouts send no cap"), UMTFEnv::GetWorkerRepeatTimeoutSeconds(10.0, true) == 0.0);
	TEST_ASSERT_TRUE(TEXT("suppressed timeouts send no cap with a zero wait"), UMTFEnv::GetWorkerRepeatTimeoutSeconds(0.0, true) == 0.0);

	// A spent test deadline (cap 0, timeouts not suppressed) must not turn into "no cap".
	const double SpentDeadline = UMTFEnv::GetWorkerRepeatTimeoutSeconds(0.0, false);
	TEST_ASSERT_TRUE(TEXT("a spent deadline gets a short cap"), (SpentDeadline > 0.0) && (SpentDeadline <= 2.0));
}

MTF_DEFINE_SERVER_OPERATION(UMTFDeferred_ServerOps, bool, BeginEveryFrameMarkerChannel, FName, Channel)

bool UMTFDeferred_ServerOps::BeginEveryFrameMarkerChannel_Impl(FName Channel)
{
	GDeferMarker = -1;

	TFunction<void(FMTFStatePush_TestState&)> Fill = [](FMTFStatePush_TestState& OutState)
	{
		OutState.Marker = GDeferMarker;
		OutState.Frame = static_cast<int64>(GFrameCounter);
	};
	return SetStateChannel<FMTFStatePush_TestState>(Channel, MoveTemp(Fill));
}

void UMTFDeferred_E2E_ReplyAndPushShareFrame::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	const FName Channel(TEXT("Deferred.ReplyAndPushShareFrame"));
	TArray<FMTFStatePushPayload> Stale;
	Server->DrainStatePushes(Channel, Stale);
	TEST_REQUIRE_TRUE(TEXT("channel registered on the worker"), Ops->BeginEveryFrameMarkerChannel(Channel));
	int64 BeginRanAtFrame = 0;
	int64 BeginRepliedAtFrame = 0;
	TEST_REQUIRE_TRUE(TEXT("the begin reply carries frames"), GetLastOpFrames(BeginRanAtFrame, BeginRepliedAtFrame));
	const int64 BeginAfterMessageSequence = GetLastOpReplyAfterMessageSequence();

	Ops->DeferMarkFrames(10);
	int64 RanAtFrame = 0;
	int64 RepliedAtFrame = 0;
	TEST_REQUIRE_TRUE(TEXT("the reply carries frames"), GetLastOpFrames(RanAtFrame, RepliedAtFrame));
	TEST_ASSERT_TRUE(TEXT("the op ran before it was answered"), RanAtFrame < RepliedAtFrame);

	// An every-frame channel sends one push message per frame, from the begin frame on; the push of the completion frame is sent before the deferred reply.
	const int64 ExpectedAfterMessageSequence = BeginAfterMessageSequence + (RepliedAtFrame - BeginRanAtFrame + 1);
	TEST_ASSERT_EQUAL_INT(TEXT("the deferred reply names the push message of its completion frame"), static_cast<int32>(GetLastOpReplyAfterMessageSequence()), static_cast<int32>(ExpectedAfterMessageSequence));

	// The states of the completion frame are the reply snapshot and the frame push; a state of a later frame means both are in.
	TArray<FMTFStatePushPayload> States;
	const bool bLaterFrameSeen = Env->WaitForStatePush(Server, Channel, [RepliedAtFrame](const FMTFStatePushPayload& State)
	{
		return State.WorkerFrame > RepliedAtFrame;
	}, FMTFWaitOptions{ .MaxSeconds = 10.0 }, &States);
	TEST_REQUIRE_TRUE(TEXT("a state of a later frame arrives"), bLaterFrameSeen);

	int32 CompletionFrameStates = 0;
	bool bSequencesContiguous = true;
	bool bFramesMatchPayload = true;
	bool bCompletionFrameSawCompletion = true;
	for (int32 Index = 0; Index < States.Num(); ++Index)
	{
		FMTFStatePush_TestState Decoded;
		TEST_REQUIRE_TRUE(TEXT("state unmarshals"), UE::MTF::UnmarshalStatePayload<FMTFStatePush_TestState>(States[Index], Decoded));

		bSequencesContiguous &= (Index == 0) || (States[Index].Sequence == (States[Index - 1].Sequence + 1));
		bFramesMatchPayload &= (Decoded.Frame == States[Index].WorkerFrame);
		if (States[Index].WorkerFrame == RepliedAtFrame)
		{
			++CompletionFrameStates;
			bCompletionFrameSawCompletion &= (Decoded.Marker == static_cast<int32>(RepliedAtFrame));
		}
	}

	TEST_ASSERT_TRUE(TEXT("the reply snapshot and the frame push both carry the completion frame"), CompletionFrameStates >= 2);
	TEST_ASSERT_TRUE(TEXT("the push of that frame ran after the wait completed (it holds the marker the predicate set)"), bCompletionFrameSawCompletion);
	TEST_ASSERT_TRUE(TEXT("every state's payload frame equals its WorkerFrame"), bFramesMatchPayload);
	TEST_ASSERT_TRUE(TEXT("no state is missing or out of order"), bSequencesContiguous);

	Ops->EndMarkerChannel(Channel);
}

void UMTFDeferred_IP_ReplyAndPushShareFrame::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	const FName Channel(TEXT("Deferred.IP.ReplyAndPushShareFrame"));
	TArray<FMTFStatePushPayload> Stale;
	Server->DrainStatePushes(Channel, Stale);
	TEST_REQUIRE_TRUE(TEXT("channel registered on the role"), Ops->BeginEveryFrameMarkerChannel(Channel));

	const int64 RanAtFrame = Ops->DeferMarkFrames(10);

	// The op returned when its wait completed, so the counter is the completion frame and the reply snapshot was taken at it.
	const int64 CompletionFrame = static_cast<int64>(GFrameCounter);
	TEST_ASSERT_TRUE(TEXT("the wait ticked the worlds for the frames it waited"), CompletionFrame >= (RanAtFrame + 10));

	// The states of the completion frame are the reply snapshot and the first frame push after the wait; a state of a later frame means both are in.
	TArray<FMTFStatePushPayload> States;
	const bool bLaterFrameSeen = Env->WaitForStatePush(Server, Channel, [CompletionFrame](const FMTFStatePushPayload& State)
	{
		return State.WorkerFrame > CompletionFrame;
	}, FMTFWaitOptions{ .MaxSeconds = 10.0 }, &States);
	TEST_REQUIRE_TRUE(TEXT("a state of a later frame arrives"), bLaterFrameSeen);

	int32 CompletionFrameStates = 0;
	bool bSequencesContiguous = true;
	bool bFramesMatchPayload = true;
	bool bCompletionFrameSawCompletion = true;
	for (int32 Index = 0; Index < States.Num(); ++Index)
	{
		FMTFStatePush_TestState Decoded;
		TEST_REQUIRE_TRUE(TEXT("state unmarshals"), UE::MTF::UnmarshalStatePayload<FMTFStatePush_TestState>(States[Index], Decoded));

		bSequencesContiguous &= (Index == 0) || (States[Index].Sequence == (States[Index - 1].Sequence + 1));
		bFramesMatchPayload &= (Decoded.Frame == States[Index].WorkerFrame);
		if (States[Index].WorkerFrame == CompletionFrame)
		{
			++CompletionFrameStates;
			bCompletionFrameSawCompletion &= (Decoded.Marker == static_cast<int32>(CompletionFrame));
		}
	}

	TEST_ASSERT_TRUE(TEXT("the reply snapshot and the frame push both carry the completion frame"), CompletionFrameStates >= 2);
	TEST_ASSERT_TRUE(TEXT("both hold the marker the predicate set when the wait completed"), bCompletionFrameSawCompletion);
	TEST_ASSERT_TRUE(TEXT("every state's payload frame equals its WorkerFrame"), bFramesMatchPayload);
	TEST_ASSERT_TRUE(TEXT("no state is missing or out of order"), bSequencesContiguous);

	Ops->EndMarkerChannel(Channel);
}

void UMTFDeferred_Queue_LastEvalKeepsBodyFailures::RunTest_Implementation(UModularTestSuite* Suite)
{
	FMTFDeferredOpQueue Queue;
	int32 EvalCount = 0;
	FMTFPendingReply Entry = MakePending(5, [&EvalCount]() -> bool
	{
		++EvalCount;
		PushEvalFailure(*FString::Printf(TEXT("eval %d"), EvalCount));
		return EvalCount >= 3;
	}, 0, 0.0, 10.0, 0);
	Entry.bLastEvalFailuresOnly = true;
	Entry.Reply.Failures.Add(MakeFailure(TEXT("from body")));
	Queue.AddPending(MoveTemp(Entry));

	TArray<FMTFPendingReply> Sent;
	auto Complete = [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); };
	Queue.TickPending(1, 0.1, Complete);
	Queue.TickPending(2, 0.2, Complete);
	TEST_ASSERT_EQUAL_INT(TEXT("no reply while the predicate is false"), Sent.Num(), 0);
	Queue.TickPending(3, 0.3, Complete);

	TEST_REQUIRE_EQUAL_INT(TEXT("one reply"), Sent.Num(), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("the body's failure and the last evaluation's"), Sent[0].Reply.Failures.Num(), 2);
	TEST_ASSERT_EQUAL_STRING(TEXT("body failure first"), Sent[0].Reply.Failures[0].FormattedMessage, TEXT("from body"));
	TEST_ASSERT_EQUAL_STRING(TEXT("then only the last evaluation's"), Sent[0].Reply.Failures[1].FormattedMessage, TEXT("eval 3"));
}

void UMTFDeferred_Queue_EvalFailuresCapped::RunTest_Implementation(UModularTestSuite* Suite)
{
	constexpr int32 FailingEvals = 50;
	FMTFDeferredOpQueue Queue;
	int32 EvalCount = 0;
	FMTFPendingReply Entry = MakePending(5, [&EvalCount]() -> bool
	{
		++EvalCount;
		PushEvalFailure(*FString::Printf(TEXT("eval %d"), EvalCount));
		return EvalCount > FailingEvals;
	}, 0, 0.0, 100.0, 0);
	Entry.Reply.Failures.Add(MakeFailure(TEXT("from body")));
	Queue.AddPending(MoveTemp(Entry));

	TArray<FMTFPendingReply> Sent;
	auto Complete = [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); };
	for (int32 Frame = 1; Frame <= (FailingEvals + 1); ++Frame)
	{
		Queue.TickPending(Frame, 0.01 * Frame, Complete);
	}

	TEST_REQUIRE_EQUAL_INT(TEXT("one reply"), Sent.Num(), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("body failure, one count line, latest evaluation: not one copy per frame"), Sent[0].Reply.Failures.Num(), 3);
	TEST_ASSERT_EQUAL_STRING(TEXT("body failure first"), Sent[0].Reply.Failures[0].FormattedMessage, TEXT("from body"));
	TEST_ASSERT_TRUE(TEXT("the count line names the earlier failing evaluations"), Sent[0].Reply.Failures[1].FormattedMessage.StartsWith(FString::Printf(TEXT("%d earlier evaluations"), FailingEvals)));
	TEST_ASSERT_EQUAL_STRING(TEXT("the latest evaluation last"), Sent[0].Reply.Failures[2].FormattedMessage, *FString::Printf(TEXT("eval %d"), FailingEvals + 1));

	// A single failing evaluation adds no count line, and a clean evaluation after it keeps its failures.
	int32 SecondEvalCount = 0;
	Queue.AddPending(MakePending(6, [&SecondEvalCount]() -> bool
	{
		++SecondEvalCount;
		if (SecondEvalCount == 1)
		{
			PushEvalFailure(TEXT("only failure"));
			return false;
		}
		return true;
	}, 0, 0.0, 100.0, 0));
	Sent.Reset();
	Queue.TickPending(100, 1.0, Complete);
	Queue.TickPending(101, 1.1, Complete);
	TEST_REQUIRE_EQUAL_INT(TEXT("second wait replied"), Sent.Num(), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("one failing evaluation, no count line"), Sent[0].Reply.Failures.Num(), 1);
	TEST_ASSERT_EQUAL_STRING(TEXT("its failure is kept after a clean evaluation"), Sent[0].Reply.Failures[0].FormattedMessage, TEXT("only failure"));
}

void UMTFDeferred_Queue_RepeatRunErrorFailsReply::RunTest_Implementation(UModularTestSuite* Suite)
{
	const TFunction<UWorld*()> NoWorld = []() -> UWorld* { return nullptr; };
	const TArray<uint8> NoArgs;

	FMTFDeferredOpQueue Queue;
	const auto AddRepeat = [&Queue, &NoWorld, &NoArgs](int32 CorrelationId, decltype(&FakeRepeatTrampoline) Trampoline) -> bool
	{
		FMTFOpReply Reply = MakeFalseReply();
		FMTFOpDeferScope Scope;
		if (!TryRegisterRepeatUntilTrue(Scope, Trampoline, NoWorld, NoArgs, Reply, 5.0))
		{
			return false;
		}
		FMTFPendingReply Entry = MakePending(CorrelationId, Scope.TakePredicate(), 10, 0.0, 5.0, 0);
		Entry.bLastEvalFailuresOnly = Scope.GetOptions().bLastEvalFailuresOnly;
		Entry.Reply = MoveTemp(Reply);
		Queue.AddPending(MoveTemp(Entry));
		return true;
	};
	TEST_REQUIRE_TRUE(TEXT("error repeat registered"), AddRepeat(1, &FakeErrorTrampoline));

	// Behind it in the same pass: a repeat that runs fine is not marked failed by the earlier error.
	GFakeRunCount = 0;
	GFakeTrueFromRun = 1;
	TEST_REQUIRE_TRUE(TEXT("good repeat registered"), AddRepeat(2, &FakeRepeatTrampoline));

	TArray<FMTFPendingReply> Sent;
	Queue.TickPending(11, 0.1, [&Sent](FMTFPendingReply&& Done) { Sent.Add(MoveTemp(Done)); });

	TEST_REQUIRE_EQUAL_INT(TEXT("both replied"), Sent.Num(), 2);
	const FMTFOpReply& ErrorReply = Sent[0].Reply;
	TEST_ASSERT_FALSE(TEXT("a repeat run that cannot execute fails the reply"), ErrorReply.bSucceeded);
	TEST_ASSERT_FALSE(TEXT("it is not a timeout"), ErrorReply.bDeferTimedOut);
	TEST_ASSERT_TRUE(TEXT("the error names the cause"), ErrorReply.ErrorText.Contains(TEXT("fake op error")));
	TEST_REQUIRE_EQUAL_INT(TEXT("the Require failure is still in the reply"), ErrorReply.Failures.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("the failure is a Require"), ErrorReply.Failures[0].Severity == EMTFRemoteFailureSeverity::Require);

	TEST_ASSERT_TRUE(TEXT("the next repeat succeeds"), Sent[1].Reply.bSucceeded);
	TEST_ASSERT_TRUE(TEXT("with true"), ReadBoolReturn(Sent[1].Reply));
	TEST_ASSERT_TRUE(TEXT("and an empty error"), Sent[1].Reply.ErrorText.IsEmpty());
}

void UMTFDeferred_Wire_ResolveDeferTimeout::RunTest_Implementation(UModularTestSuite* Suite)
{
	TEST_ASSERT_TRUE(TEXT("no cap of its own ends at the deadline"), ResolveDeferTimeoutSeconds(0.0, 0, 30.0) == 30.0);
	TEST_ASSERT_TRUE(TEXT("its own seconds cap wins"), ResolveDeferTimeoutSeconds(5.0, 0, 30.0) == 5.0);
	TEST_ASSERT_TRUE(TEXT("its own frame cap wins, with no seconds cap"), ResolveDeferTimeoutSeconds(0.0, 10, 30.0) == 0.0);
	TEST_ASSERT_TRUE(TEXT("no cap and no deadline stays no cap"), ResolveDeferTimeoutSeconds(0.0, 0, 0.0) == 0.0);
	TEST_ASSERT_TRUE(TEXT("an op that waited to be scheduled has that much less of the deadline"), FMath::IsNearlyEqual(ResolveDeferTimeoutSeconds(0.0, 0, 30.0, 12.0), 18.0));
	TEST_ASSERT_TRUE(TEXT("a spent deadline stays a short cap, 0 would mean no cap"), ResolveDeferTimeoutSeconds(0.0, 0, 30.0, 45.0) == 0.001);
	TEST_ASSERT_TRUE(TEXT("no deadline stays no cap whatever the wait"), ResolveDeferTimeoutSeconds(0.0, 0, 0.0, 45.0) == 0.0);
	TEST_ASSERT_TRUE(TEXT("its own seconds cap ignores the time since receive"), ResolveDeferTimeoutSeconds(5.0, 0, 30.0, 12.0) == 5.0);
}

void UMTFDeferred_E2E_RepeatRunErrorFailsFast::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	Server->RunInline(MTF_OP(TEXT("ForceRepeatRunErrors")), [](UWorld*) { ForceRepeatRunErrorsForTest(1); });
	ON_SCOPE_EXIT
	{
		Server->RunInline(MTF_OP(TEXT("ClearRepeatRunErrors")), [](UWorld*) { ForceRepeatRunErrorsForTest(0); });
	};

	// The first run returns false, so the worker repeats it; the forced error hits the first repeat.
	const double StartSeconds = FPlatformTime::Seconds();
	TFuture<FMTFOpReplyResult> Pending;
	{
		FMTFScopedRepeatUntilTrue RepeatScope(true, 10.0);
		Pending = Server->RunInlineAsync(MTF_OP(TEXT("repeat run error")), [](UWorld*) -> bool { return false; });
	}

	TEST_REQUIRE_TRUE(TEXT("the worker replied"), Env->TickUntil(TEXT("repeat run error reply"), [&Pending]() -> bool { return Pending.IsReady(); }, FMTFWaitOptions{ .MaxSeconds = 15.0 }));
	const double ElapsedSeconds = FPlatformTime::Seconds() - StartSeconds;

	const FMTFOpReplyResult Reply = Pending.Get();
	TEST_ASSERT_FALSE(TEXT("a failed repeat run fails the reply"), Reply.bSucceeded);
	TEST_ASSERT_TRUE(TEXT("the controller sees the repeat failure flag"), Reply.bRepeatRunFailed);
	TEST_ASSERT_FALSE(TEXT("it is not a timeout"), Reply.bDeferTimedOut);
	TEST_ASSERT_TRUE(TEXT("the error names the cause"), Reply.ErrorText.Contains(TEXT("run error forced by test")));
	TEST_ASSERT_TRUE(TEXT("the reply came well before the 10 s repeat cap"), ElapsedSeconds < 5.0);
	TEST_ASSERT_TRUE(TEXT("the worker is alive after the failure"), Ops->ReportFrame() > 0);
#endif
}

void UMTFDeferred_E2E_UncappedWaitEndsAtDeadline::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFDeferred_ServerOps* Ops = RequireServerOps<UMTFDeferred_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	// Under -MTF.NoTimeouts every wait runs until it holds, so there is nothing to check.
	if (UE::MTF::AreTimeoutsSuppressed())
	{
		return;
	}

	bool bHeld = true;
	double ElapsedSeconds = 0.0;
	{
		// The timed out op logs an error.
		[[maybe_unused]] FMTFScopedSuspendErrorCapture Suppress;
		FMTFDeadlineScope TightDeadline(Env, 2.0);
		const double StartSeconds = FPlatformTime::Seconds();
		bHeld = Ops->DeferNever(0.0);
		ElapsedSeconds = FPlatformTime::Seconds() - StartSeconds;
	}

	// Without the stamped deadline the worker never ends the wait and the controller gives up at its own op cap, about 12 s.
	TEST_ASSERT_FALSE(TEXT("the wait timed out"), bHeld);
	TEST_ASSERT_TRUE(TEXT("a wait with no cap of its own ends at the test deadline"), ElapsedSeconds < 6.0);
	TEST_ASSERT_TRUE(TEXT("the worker is alive after the timeout"), Ops->ReportFrame() > 0);
}

void UMTFDeferred_E2E_TestEndDropsDeferredRecord::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	// The worker holds the reply for 5 s, longer than the test waits; its late reply finds no record and is dropped.
	TFuture<FMTFOpReplyResult> Pending = Server->RunInlineAsync(MTF_OP(TEXT("defer past test end")), [](UWorld*) -> bool
	{
		FMTFDeferOptions Options;
		Options.Label = TEXT("TestEndDropsDeferredRecord");
		Options.TimeoutSeconds = 5.0;
		return DeferReplyUntil([]() -> bool { return false; }, Options);
	});

	const bool bAcked = Env->TickUntil(TEXT("deferral ack"), []() -> bool { return GetControllerDeferExtraSeconds() > 0.0; }, FMTFWaitOptions{ .MaxSeconds = 4.0 });
	TEST_REQUIRE_TRUE(TEXT("the worker acked the deferral"), bAcked);

	Env->ResetWorkerMetricValuesForTest();

	TEST_ASSERT_TRUE(TEXT("the test-end reset drops the extra wait"), GetControllerDeferExtraSeconds() == 0.0);
	TEST_REQUIRE_TRUE(TEXT("the deferred op failed at once"), Pending.IsReady());
	const FMTFOpReplyResult Reply = Pending.Get();
	TEST_ASSERT_FALSE(TEXT("the abandoned op is not a success"), Reply.bSucceeded);
	TEST_ASSERT_TRUE(TEXT("the error names the test end"), Reply.ErrorText.Contains(TEXT("test ended")));
#endif
}

void UMTFDeferred_LocalWait_RefusedInStateFill::RunTest_Implementation(UModularTestSuite* Suite)
{
	// The guards only matter while deferred replies are on (the default).
	if (!AreDeferredRepliesEnabled())
	{
		return;
	}

	int32 FrameCalls = 0;
	FScopedCountingLocalWaiters Waiters([&FrameCalls](int64 TargetFrame)
	{
		++FrameCalls;
	});

	AddExpectedError(TEXT("DeferReplyUntil called inside a state channel fill (fill wait)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	AddExpectedError(TEXT("inside a state channel fill; ops run now instead of waiting"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	FMTFDeferOptions Options;
	Options.Label = TEXT("fill wait");
	bool bHeld = true;
	bool bScheduled = true;
	{
		const FScopedStateChannelFill Fill;
		bHeld = DeferReplyUntil([]() -> bool { return false; }, Options);

		FMTFScopedOpSchedule Scheduled(FMTFOpSchedule::MakeAfterFrames(3));
		FMTFOpSchedule Active;
		bScheduled = TryGetActiveOpSchedule(Active);
	}
	TEST_ASSERT_FALSE(TEXT("a wait inside a fill returns its predicate value"), bHeld);
	TEST_ASSERT_EQUAL_INT(TEXT("a wait inside a fill does not reach the waiter"), Waiters.DeferCalls, 0);
	TEST_ASSERT_EQUAL_INT(TEXT("a schedule inside a fill does not tick the worlds"), FrameCalls, 0);
	TEST_ASSERT_FALSE(TEXT("a schedule inside a fill leaves its ops to run now"), bScheduled);

	TEST_ASSERT_TRUE(TEXT("after the fill the waiter is used again"), DeferReplyUntil([]() -> bool { return true; }));
	TEST_ASSERT_EQUAL_INT(TEXT("the waiter ran for the later call"), Waiters.DeferCalls, 1);
	{
		FMTFScopedOpSchedule Scheduled(FMTFOpSchedule::MakeAfterFrames(3));
	}
	TEST_ASSERT_EQUAL_INT(TEXT("after the fill a schedule waits again"), FrameCalls, 1);
}

void UMTFDeferred_LocalWait_FrameWaitIsGuarded::RunTest_Implementation(UModularTestSuite* Suite)
{
	// The guards only matter while deferred replies are on (the default).
	if (!AreDeferredRepliesEnabled())
	{
		return;
	}

	int32 FrameCalls = 0;
	bool bNestedHeld = true;

	// Stands in for the InProcess world tick, where test code may start another local wait.
	FScopedCountingLocalWaiters Waiters([&FrameCalls, &bNestedHeld](int64 TargetFrame)
	{
		++FrameCalls;
		FMTFDeferOptions Options;
		Options.Label = TEXT("in frame wait");
		bNestedHeld = DeferReplyUntil([]() -> bool { return false; }, Options);
		FMTFScopedOpSchedule Nested(FMTFOpSchedule::MakeAfterFrames(1));
	});

	AddExpectedError(TEXT("DeferReplyUntil called inside an op frame schedule wait (in frame wait)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	AddExpectedError(TEXT("inside an op frame schedule wait; ops run now instead of waiting"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	{
		FMTFScopedOpSchedule Scheduled(FMTFOpSchedule::MakeAfterFrames(2));
	}
	TEST_ASSERT_EQUAL_INT(TEXT("the outer schedule waited once; the nested one did not wait"), FrameCalls, 1);
	TEST_ASSERT_EQUAL_INT(TEXT("a wait inside the frame wait does not reach the waiter"), Waiters.DeferCalls, 0);
	TEST_ASSERT_FALSE(TEXT("a wait inside the frame wait returns its predicate value"), bNestedHeld);

	TEST_ASSERT_TRUE(TEXT("after the frame wait the waiter is used again"), DeferReplyUntil([]() -> bool { return true; }));
	TEST_ASSERT_EQUAL_INT(TEXT("the waiter ran for the later call"), Waiters.DeferCalls, 1);
}

void UMTFDeferred_E2E_SpentDeadlineResetRunsAtNextStart::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	UMTFStatePush_ServerOps* Ops = RequireServerOps<UMTFStatePush_ServerOps>(Server);
	if (HasFatalFailure())
	{
		return;
	}

	// A spent deadline needs timeouts; under -MTF.NoTimeouts the reset always has time.
	if (UE::MTF::AreTimeoutsSuppressed())
	{
		return;
	}

	const FName Channel(TEXT("Deferred.SpentDeadlineResetRunsAtNextStart"));
	TEST_REQUIRE_TRUE(TEXT("server supports state push"), Server->SupportsStatePush());

	// Settles what earlier tests left, so only this test's replies ask for the next reset.
	Env->ResetWorkerMetricValuesForTest();

	ON_SCOPE_EXIT
	{
		Ops->DropNextPushMessages(0);
	};
	TEST_REQUIRE_TRUE(TEXT("channel registered with its pushes lost"), Ops->BeginChannelLosePushes(Channel));
	TEST_REQUIRE_TRUE(TEXT("handle kept"), Ops->KeepHandle());

	{
		FMTFDeadlineScope SpentDeadline(Env, 0.0);
		Env->ResetWorkerMetricValuesForTest();
	}
	TEST_ASSERT_TRUE(TEXT("with no time left the test-end reset sent no op"), Ops->IsKeptHandleValid());

	Env->NotifyTestStartingForTest();
	TEST_ASSERT_FALSE(TEXT("the next test start sent the carried-over reset"), Ops->IsKeptHandleValid());

	// The reset removed the channel whose only push was lost, so no keep-alive names that message any more: a reply must still settle it, or the next reply's states wait for it.
	const FName ReplyChannel(TEXT("Deferred.SpentDeadlineResetRunsAtNextStart.Reply"));
	TEST_REQUIRE_TRUE(TEXT("reply channel registered"), Ops->BeginQuietChannel(ReplyChannel, true));
	TEST_ASSERT_TRUE(TEXT("the reply's state is readable at once, not held behind the lost push"), Server->GetStatePushSequence(ReplyChannel) > 0);
	Ops->EndChannel(ReplyChannel);
#endif
}
