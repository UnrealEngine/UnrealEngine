// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFDeferredReply.h"

#include "CoreGlobals.h"
#include "E2E/MTFE2ELog.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFOpMarshal.h"
#include "Engine/World.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "MTFOpCaptureScope.h"
#include "MTFTimeoutTypes.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace
{
	TAutoConsoleVariable<bool> CVarDeferredReplies(
		TEXT("MTF.E2E.DeferredReplies"),
		true,
		TEXT("Allow op bodies to hold their reply with DeferReplyUntil and ops to run at a worker frame. Off: DeferReplyUntil evaluates its predicate once, and frame schedules are ignored."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWorkerSideTickUntil(
		TEXT("MTF.E2E.WorkerSideTickUntil"),
		false,
		TEXT("Controller: TickUntilInline sends one dispatch and the worker re-runs the op every frame until it returns true, instead of one round trip per controller tick. 0: the controller polls."),
		ECVF_Default);

	thread_local UE::MTF::Private::FMTFOpDeferScope* ActiveDeferScope = nullptr;
	thread_local UE::MTF::FMTFOpSchedule ActiveSchedule;
	thread_local bool bActiveRepeatUntilTrue = false;
	thread_local double ActiveRepeatTimeoutSeconds = 0.0;
	std::atomic<int64> ControllerOpDispatchCount{0};

	// Game thread only.
	UE::MTF::Private::FLocalWaiters LocalWaiters;
	int32 LocalDeferWaiterDepth = 0;
	int32 LocalWaitPredicateDepth = 0;
	int32 LocalFrameWaiterDepth = 0;
	int32 StateFillDepth = 0;

	// The local wait running now that a nested local wait must not tick the worlds inside; null when none.
	const TCHAR* GetLocalWaitBlocker()
	{
		if (LocalDeferWaiterDepth > 0)
		{
			return TEXT("a DeferReplyUntil predicate");
		}
		if (LocalWaitPredicateDepth > 0)
		{
			return TEXT("a TickUntil predicate");
		}
		if (LocalFrameWaiterDepth > 0)
		{
			return TEXT("an op frame schedule wait");
		}
		if (StateFillDepth > 0)
		{
			return TEXT("a state channel fill");
		}
		return nullptr;
	}

	// Set by a repeat run that failed to execute, read by TickPending right after that predicate: the reply fails instead of succeeding with true.
	FString RepeatRunError;

	// Game thread only. Controller: the env whose deadline dispatches stamp.
	TWeakObjectPtr<UMTFEnv> DeferDeadlineEnv;

#if !UE_BUILD_SHIPPING
	// Game thread only.
	int32 ForcedRepeatRunErrorCount = 0;
#endif

	// Process-wide on purpose: it only lengthens waits whose worker is live but silent.
	std::atomic<double> ControllerDeferExtraSeconds{0.0};
	// The pair is written on the bus thread and read on the game thread, so it moves under one lock.
	FCriticalSection LastOpFramesLock;
	int64 LastRanAtFrame = 0;
	int64 LastRepliedAtFrame = 0;
	int64 LastReplyAfterMessageSequence = 0;
}

namespace UE::MTF
{
	bool DeferReplyUntil(TFunction<bool()> Predicate, const FMTFDeferOptions& Opts)
	{
		if (!Predicate)
		{
			return false;
		}

		if (!Private::AreDeferredRepliesEnabled())
		{
			return Predicate();
		}

		// Before the op scope: a state channel fill runs while a worker builds a reply, and must not park a wait either.
		if (const TCHAR* const Blocker = GetLocalWaitBlocker())
		{
			UE_LOGF(LogMTFE2EProc, Error, "DeferReplyUntil called inside %ls (%ls); evaluating once instead of waiting", Blocker, Opts.Label.IsEmpty() ? TEXT("unnamed") : *Opts.Label);
			return Predicate();
		}

		if (Private::FMTFOpDeferScope* Scope = Private::FMTFOpDeferScope::GetActive())
		{
			return Scope->Register(MoveTemp(Predicate), Opts);
		}

		if (LocalWaiters.Defer)
		{
			TGuardValue<int32> DepthGuard(LocalDeferWaiterDepth, LocalDeferWaiterDepth + 1);
			return LocalWaiters.Defer(Predicate, Opts);
		}

		return Predicate();
	}

	FMTFScopedOpSchedule::FMTFScopedOpSchedule(const FMTFOpSchedule& Schedule)
		: PreviousSchedule(ActiveSchedule)
	{
		if (!Private::AreDeferredRepliesEnabled() || !Schedule.IsSet())
		{
			return;
		}

		if (LocalWaiters.Frame)
		{
			const int64 TargetFrame = Private::FMTFDeferredOpQueue::ResolveTargetFrame(Schedule.AtFrame, Schedule.AfterFrames, static_cast<int64>(GFrameCounter));
			if (const TCHAR* const Blocker = GetLocalWaitBlocker())
			{
				UE_LOGF(LogMTFE2EProc, Error, "Op frame schedule (frame %lld) inside %ls; ops run now instead of waiting", TargetFrame, Blocker);
				return;
			}

			TGuardValue<int32> DepthGuard(LocalFrameWaiterDepth, LocalFrameWaiterDepth + 1);
			LocalWaiters.Frame(TargetFrame);
			return;
		}

		ActiveSchedule = Schedule;
	}

	FMTFScopedOpSchedule::~FMTFScopedOpSchedule()
	{
		ActiveSchedule = PreviousSchedule;
	}

	bool GetLastOpFrames(int64& OutRanAtFrame, int64& OutRepliedAtFrame)
	{
		FScopeLock ScopeLock(&LastOpFramesLock);
		OutRanAtFrame = LastRanAtFrame;
		OutRepliedAtFrame = LastRepliedAtFrame;
		return OutRepliedAtFrame != 0;
	}
}

namespace UE::MTF::Private
{
	bool AreDeferredRepliesEnabled()
	{
		return CVarDeferredReplies.GetValueOnAnyThread();
	}

	FMTFOpDeferScope::FMTFOpDeferScope()
		: Previous(ActiveDeferScope)
	{
		ActiveDeferScope = this;
	}

	FMTFOpDeferScope::~FMTFOpDeferScope()
	{
		ActiveDeferScope = Previous;
	}

	FMTFOpDeferScope* FMTFOpDeferScope::GetActive()
	{
		return ActiveDeferScope;
	}

	bool FMTFOpDeferScope::Register(TFunction<bool()>&& InPredicate, const FMTFDeferOptions& InOptions)
	{
		if (Predicate != nullptr)
		{
			ErrorText = FString::Printf(TEXT("DeferReplyUntil called twice in one op (second wait: %ls); an op can defer its reply once"), *InOptions.Label);
			return false;
		}

		Predicate = MoveTemp(InPredicate);
		Options = InOptions;
		return true;
	}

	TFunction<bool()> FMTFOpDeferScope::TakePredicate()
	{
		return MoveTemp(Predicate);
	}

	void FMTFDeferredOpQueue::AddPending(FMTFPendingReply&& Entry)
	{
		Entry.BodyFailureCount = Entry.Reply.Failures.Num();
		Pending.Add(MoveTemp(Entry));
	}

	bool FMTFDeferredOpQueue::Schedule(int64 TargetFrame, int32 CorrelationId, TFunction<void()> Body, int64 CurrentFrame)
	{
		if (TargetFrame <= CurrentFrame)
		{
			if (TargetFrame < CurrentFrame)
			{
				++LateScheduledCount;
			}
			Body();
			return true;
		}

		FScheduledBody& Entry = ScheduledBodies.AddDefaulted_GetRef();
		Entry.TargetFrame = TargetFrame;
		Entry.CorrelationId = CorrelationId;
		Entry.Order = NextOrder++;
		Entry.Body = MoveTemp(Body);
		return false;
	}

	int32 FMTFDeferredOpQueue::RunScheduled(int64 CurrentFrame)
	{
		TArray<FScheduledBody> Due;
		for (int32 Index = 0; Index < ScheduledBodies.Num();)
		{
			if (ScheduledBodies[Index].TargetFrame <= CurrentFrame)
			{
				Due.Add(MoveTemp(ScheduledBodies[Index]));
				ScheduledBodies.RemoveAt(Index);
			}
			else
			{
				++Index;
			}
		}

		Due.Sort([](const FScheduledBody& A, const FScheduledBody& B)
		{
			return (A.TargetFrame != B.TargetFrame) ? (A.TargetFrame < B.TargetFrame) : (A.Order < B.Order);
		});

		for (FScheduledBody& Entry : Due)
		{
			Entry.Body();
		}
		return Due.Num();
	}

	int32 FMTFDeferredOpQueue::TickPending(int64 CurrentFrame, double NowSeconds, TFunctionRef<void(FMTFPendingReply&&)> Complete)
	{
		int32 CompletedCount = 0;
		for (int32 Index = 0; Index < Pending.Num();)
		{
			const bool bHasPredicate = Pending[Index].Predicate != nullptr;
			TArray<FMTFRemoteFailure> EvalFailures;

			bool bHeld = true;
			FString ExecuteError;
			if (bHasPredicate)
			{
				RepeatRunError.Reset();
				FMTFOpCaptureScope CaptureScope;
				bHeld = Pending[Index].Predicate();
				EvalFailures = CaptureScope.ConsumeFailures();
				ExecuteError = MoveTemp(RepeatRunError);
			}

			// Looked up after the predicate: it may queue more replies, which can move the array.
			FMTFPendingReply& Entry = Pending[Index];
			const bool bHasEvalFailures = !EvalFailures.IsEmpty();
			if (Entry.bLastEvalFailuresOnly || bHasEvalFailures)
			{
				// The reply keeps the body's failures and the latest evaluation's; earlier failing evaluations are only counted.
				const int32 BodyCount = FMath::Min(Entry.BodyFailureCount, Entry.Reply.Failures.Num());
				Entry.Reply.Failures.SetNum(BodyCount, EAllowShrinking::No);
				if (bHasEvalFailures && !Entry.bLastEvalFailuresOnly)
				{
					if (Entry.FailingEvalCount > 0)
					{
						FMTFRemoteFailure& Summary = Entry.Reply.Failures.AddDefaulted_GetRef();
						Summary.File = TEXT("deferred reply");
						Summary.FormattedMessage = FString::Printf(TEXT("%d earlier evaluations of the wait '%ls' also failed; the failures of the latest one follow"), Entry.FailingEvalCount, *Entry.Label);
					}
					++Entry.FailingEvalCount;
				}
				Entry.Reply.Failures.Append(MoveTemp(EvalFailures));
			}

			const int64 WaitedFrames = CurrentFrame - Entry.StartFrame;
			const double WaitedSeconds = NowSeconds - Entry.StartSeconds;
			const bool bSecondsUp = (Entry.TimeoutSeconds > 0.0) && (WaitedSeconds >= Entry.TimeoutSeconds);
			const bool bFramesUp = (Entry.TimeoutFrames > 0) && (WaitedFrames >= Entry.TimeoutFrames);
			const bool bTimedOut = !bHeld && (bSecondsUp || bFramesUp);
			if (!bHeld && !bTimedOut)
			{
				++Index;
				continue;
			}

			FMTFPendingReply Done = MoveTemp(Entry);
			Pending.RemoveAt(Index);

			Done.Reply.RepliedAtFrame = CurrentFrame;
			if (bTimedOut)
			{
				Done.Reply.bSucceeded = false;
				Done.Reply.bDeferTimedOut = true;
				Done.Reply.ErrorText = FString::Printf(TEXT("deferred reply timed out after %lld frames / %.1f s: %ls"), WaitedFrames, WaitedSeconds, *Done.Label);
			}
			else if (!ExecuteError.IsEmpty())
			{
				Done.Reply.bSucceeded = false;
				Done.Reply.bRepeatRunFailed = true;
				Done.Reply.ErrorText = ExecuteError;
			}

			Complete(MoveTemp(Done));
			++CompletedCount;
		}
		return CompletedCount;
	}

	void FMTFDeferredOpQueue::DropAll(TFunctionRef<void(int32)> OnDropped)
	{
		for (const FMTFPendingReply& Entry : Pending)
		{
			OnDropped(Entry.CorrelationId);
		}
		for (const FScheduledBody& Entry : ScheduledBodies)
		{
			OnDropped(Entry.CorrelationId);
		}
		Pending.Reset();
		ScheduledBodies.Reset();
	}

	int64 FMTFDeferredOpQueue::ResolveTargetFrame(int64 AtFrame, int32 AfterFrames, int64 ArrivalFrame)
	{
		if (AtFrame > 0)
		{
			return AtFrame;
		}
		return ArrivalFrame + FMath::Max(AfterFrames, 0);
	}

	bool ShouldResendPendingOp(bool bDeferred, double NowSeconds, double LastSendSeconds, double ResendIntervalSeconds)
	{
		return !bDeferred && ((NowSeconds - LastSendSeconds) >= ResendIntervalSeconds);
	}

	double GetDeferExtraSeconds(double TimeoutSeconds)
	{
		return FMath::Max(TimeoutSeconds, 0.0) + 2.0;
	}

	void SetControllerDeferExtraSeconds(double Seconds)
	{
		ControllerDeferExtraSeconds.store(Seconds, std::memory_order_relaxed);
	}

	double GetControllerDeferExtraSeconds()
	{
		return ControllerDeferExtraSeconds.load(std::memory_order_relaxed);
	}

	bool TryGetActiveOpSchedule(FMTFOpSchedule& OutSchedule)
	{
		OutSchedule = ActiveSchedule;
		return ActiveSchedule.IsSet();
	}

	void SetLastOpFrames(int64 RanAtFrame, int64 RepliedAtFrame, int64 AfterMessageSequence)
	{
		FScopeLock ScopeLock(&LastOpFramesLock);
		LastRanAtFrame = RanAtFrame;
		LastRepliedAtFrame = RepliedAtFrame;
		LastReplyAfterMessageSequence = AfterMessageSequence;
	}

	FLocalWaiters ExchangeLocalWaiters(FLocalWaiters Waiters)
	{
		Swap(LocalWaiters, Waiters);
		return Waiters;
	}

	void ClearLocalWaiters(const void* Owner)
	{
		if (LocalWaiters.Owner == Owner)
		{
			LocalWaiters = FLocalWaiters();
		}
	}

	bool HasLocalDeferWaiter()
	{
		return LocalWaiters.Defer != nullptr;
	}

	void AddLocalWaitPredicateDepth(int32 Delta)
	{
		LocalWaitPredicateDepth += Delta;
	}

	void AddStateFillDepth(int32 Delta)
	{
		StateFillDepth += Delta;
	}

	bool IsWorkerSideTickUntilEnabled()
	{
		return CVarWorkerSideTickUntil.GetValueOnAnyThread();
	}

	FMTFScopedRepeatUntilTrue::FMTFScopedRepeatUntilTrue(bool bEnable, double TimeoutSeconds)
		: bPreviousActive(bActiveRepeatUntilTrue)
		, PreviousTimeoutSeconds(ActiveRepeatTimeoutSeconds)
	{
		if (bEnable)
		{
			bActiveRepeatUntilTrue = true;
			ActiveRepeatTimeoutSeconds = TimeoutSeconds;
		}
	}

	FMTFScopedRepeatUntilTrue::~FMTFScopedRepeatUntilTrue()
	{
		bActiveRepeatUntilTrue = bPreviousActive;
		ActiveRepeatTimeoutSeconds = PreviousTimeoutSeconds;
	}

	bool TryGetActiveRepeatUntilTrue(double& OutTimeoutSeconds)
	{
		OutTimeoutSeconds = ActiveRepeatTimeoutSeconds;
		return bActiveRepeatUntilTrue;
	}

	void AddControllerOpDispatch()
	{
		ControllerOpDispatchCount.fetch_add(1, std::memory_order_relaxed);
	}

	int64 GetControllerOpDispatchCount()
	{
		return ControllerOpDispatchCount.load(std::memory_order_relaxed);
	}

	bool TryRegisterRepeatUntilTrue(FMTFOpDeferScope& Scope, FOpTrampolineFn Trampoline, TFunction<UWorld*()> GetWorld, const TArray<uint8>& ArgBytes, FMTFOpReply& Reply, double TimeoutSeconds)
	{
		if ((Trampoline == nullptr) || !GetWorld || !Reply.bSucceeded || Scope.IsDeferred() || Scope.HasError() || !AreDeferredRepliesEnabled())
		{
			return false;
		}

		bool bValue = false;
		FString MarshalError;
		if (!UnmarshalValue(Reply.MarshalledReturn, bValue, MarshalError) || bValue)
		{
			return false;
		}

		const bool bTrue = true;
		TArray<uint8> TrueBytes;
		if (!MarshalValue(TrueBytes, bTrue, MarshalError))
		{
			return false;
		}

		FMTFDeferOptions Options;
		// 0 = no seconds cap (timeouts suppressed); the 10 s default must not apply.
		Options.TimeoutSeconds = FMath::Max(TimeoutSeconds, 0.0);
		Options.bLastEvalFailuresOnly = true;
		Options.Label = TEXT("repeat until true");

		TFunction<bool()> Predicate = [Trampoline, GetWorld = MoveTemp(GetWorld), ArgBytes]() -> bool
		{
			TArray<uint8> ReplyBytes;
			FString ErrorText;
			TArray<FMTFRemoteFailure> RunFailures;
			bool bRunDeferred = false;
			{
				FMTFOpCaptureScope RunScope;
				FMTFOpDeferScope RunDeferScope;
				Trampoline(GetWorld(), ArgBytes, ReplyBytes, ErrorText);
				RunFailures = RunScope.ConsumeFailures();
				bRunDeferred = RunDeferScope.IsDeferred() || RunDeferScope.HasError();
			}

#if !UE_BUILD_SHIPPING
			if (ForcedRepeatRunErrorCount > 0)
			{
				--ForcedRepeatRunErrorCount;
				ErrorText = TEXT("run error forced by test");
			}
#endif

			if (ErrorText.IsEmpty() && bRunDeferred)
			{
				// A repeat run cannot park a second wait; without this the call would be evaluated once and silently not wait.
				ErrorText = TEXT("DeferReplyUntil is not supported inside a repeat run");
			}

			bool bHeld = false;
			if (ErrorText.IsEmpty())
			{
				FString UnmarshalError;
				if (!UnmarshalValue(ReplyBytes, bHeld, UnmarshalError))
				{
					ErrorText = UnmarshalError;
				}
			}

			if (!ErrorText.IsEmpty())
			{
				// A run that fails to execute ends the wait with a failure the test sees, instead of repeating it until the timeout.
				FMTFRemoteFailure Failure;
				Failure.Severity = EMTFRemoteFailureSeverity::Require;
				Failure.File = TEXT("repeat until true");
				Failure.FormattedMessage = FString::Printf(TEXT("repeat until true: the op failed on a repeat run: %ls"), *ErrorText);
				RunFailures.Add(MoveTemp(Failure));
				RepeatRunError = ErrorText;
				bHeld = true;
			}

			if (bHeld || !RunFailures.IsEmpty())
			{
				FMTFOpCaptureScope::PushFailuresToActiveBuffer(MoveTemp(RunFailures));
			}
			return bHeld;
		};

		if (!Scope.Register(MoveTemp(Predicate), Options))
		{
			return false;
		}

		Reply.MarshalledReturn = MoveTemp(TrueBytes);
		Reply.Failures.Reset();
		return true;
	}
}

int64 UE::MTF::GetLastOpReplyAfterMessageSequence()
{
	FScopeLock ScopeLock(&LastOpFramesLock);
	return LastReplyAfterMessageSequence;
}

void UE::MTF::Private::SetDeferDeadlineEnv(UMTFEnv* Env)
{
	DeferDeadlineEnv = Env;
}

double UE::MTF::Private::GetDispatchDeferDeadlineSeconds()
{
	if (UE::MTF::AreTimeoutsSuppressed() || !IsInGameThread())
	{
		return 0.0;
	}

	const UMTFEnv* Env = DeferDeadlineEnv.Get();
	if ((Env == nullptr) || !Env->Deadline().IsActive())
	{
		return 0.0;
	}

	// A spent deadline still stamps a short cap, so the worker's wait ends rather than running uncapped.
	return FMath::Max(Env->Deadline().Remaining(), 0.1);
}

double UE::MTF::Private::ResolveDeferTimeoutSeconds(double TimeoutSeconds, int32 TimeoutFrames, double DeadlineSeconds, double SecondsSinceReceive)
{
	if ((TimeoutSeconds > 0.0) || (TimeoutFrames > 0))
	{
		return TimeoutSeconds;
	}
	if (DeadlineSeconds <= 0.0)
	{
		return 0.0;
	}
	return FMath::Max(DeadlineSeconds - FMath::Max(SecondsSinceReceive, 0.0), 0.001);
}

#if !UE_BUILD_SHIPPING
void UE::MTF::Private::ForceRepeatRunErrorsForTest(int32 Count)
{
	ForcedRepeatRunErrorCount = FMath::Max(Count, 0);
}
#endif
