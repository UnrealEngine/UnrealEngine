// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckCaptureSubsystem.h"
#include "Engine/Engine.h"
#include "PlayCheckModule.h"
#include "PlayCheckBurstManager.h"
#include "UObject/Package.h"
#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
#include "UObject/StrongObjectPtr.h"
#endif

void UPlayCheckCaptureSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// AddUObject, not AddRaw: this is a UObject, so the delegate must hold a weak reference that
	// stops firing once it is collected rather than a raw pointer into freed memory.
	CaptureCompletedHandle = FPlayCheckModule::OnCaptureCompleted().AddUObject(
		this, &UPlayCheckCaptureSubsystem::HandleCaptureCompleted);
}

void UPlayCheckCaptureSubsystem::Deinitialize()
{
	// First, so a script listener reacting to the failures below cannot start a run nothing would end.
	bDeinitializing = true;

	// The weak binding above would go quiet on its own, but the module can outlive this subsystem, so
	// unbind explicitly rather than leaving a dead entry on its delegate for the rest of the process.
	if (FPlayCheckModule::IsAvailable())
	{
		FPlayCheckModule::OnCaptureCompleted().Remove(CaptureCompletedHandle);
	}
	CaptureCompletedHandle.Reset();

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
	// Nothing will deliver these runs now, and an awaiter left pending would never wake. SetError
	// broadcasts OnCompleted synchronously to script listeners, which may add to the map (another
	// CaptureAsync) or collect garbage. So one result at a time leaves the map before its SetError,
	// held strongly while it runs, and the rest stay in the reflected map where the GC sees them.
	while (!PendingAsyncResults.IsEmpty())
	{
		int64 RunToken = 0;
		TStrongObjectPtr<UPlayCheckCaptureAsyncResult> Failing;
		{
			TMap<int64, TObjectPtr<UPlayCheckCaptureAsyncResult>>::TIterator Pending = PendingAsyncResults.CreateIterator();
			RunToken = Pending.Key();
			Failing.Reset(Pending.Value().Get());
			Pending.RemoveCurrent();
		}
		check(Failing);
		UE_LOGF(LogPlayCheck, Warning, "Deinitialize: failing the awaitable of run %lld, which had not delivered",
			RunToken);
		Failing->SetError(FString::Printf(
			TEXT("the capture subsystem shut down before run %lld delivered its result"), RunToken));
	}
	if (BoundedWaitTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(BoundedWaitTickHandle);
		BoundedWaitTickHandle.Reset();
	}
	// Failed one at a time out of the map, as above.
	while (!BoundedWaits.IsEmpty())
	{
		TStrongObjectPtr<UPlayCheckCaptureAsyncResult> Failing;
		{
			TMap<TObjectPtr<UPlayCheckCaptureAsyncResult>, double>::TIterator Bounded = BoundedWaits.CreateIterator();
			Failing.Reset(Bounded.Key().Get());
			Bounded.RemoveCurrent();
		}
		check(Failing);
		UE_LOGF(LogPlayCheck, Warning, "Deinitialize: failing a bounded wait on run %lld, which had not delivered", Failing->RunToken);
		Failing->SetError(FString::Printf(
			TEXT("the capture subsystem shut down before run %lld delivered its result"), Failing->RunToken));
	}
#endif

	Super::Deinitialize();
}

UPlayCheckCaptureSubsystem* UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()
{
	check(GEngine);
	UPlayCheckCaptureSubsystem* const Subsystem = GEngine->GetEngineSubsystem<UPlayCheckCaptureSubsystem>();
	check(Subsystem);
	return Subsystem;
}

int64 UPlayCheckCaptureSubsystem::StartCapture(const FPlayCheckCaptureOptions& Options, FString& OutError)
{
	OutError.Reset();
	if (bDeinitializing)
	{
		OutError = TEXT("the capture subsystem is shutting down");
		UE_LOGF(LogPlayCheck, Error, "StartCapture: rejected tag=%ls -- %ls", *Options.Tag, *OutError);
		return 0;
	}
	if (Options.Tag.IsEmpty())
	{
		OutError = TEXT("tag must not be empty");
		UE_LOGF(LogPlayCheck, Error, "StartCapture: rejected -- %ls", *OutError);
		return 0;
	}

	FPlayCheckBurstOptions BurstOptions;
	if (!Options.ToBurstOptions(BurstOptions, OutError))
	{
		UE_LOGF(LogPlayCheck, Error, "StartCapture: rejected tag=%ls -- %ls", *Options.Tag, *OutError);
		return 0;
	}

	// Begin refuses while any other run is still in flight -- the one gate every entry point shares.
	const uint64 RunToken = FPlayCheckModule::Get().Begin(Options.Tag, BurstOptions, OutError);
	if (RunToken == 0)
	{
		UE_LOGF(LogPlayCheck, Error, "StartCapture: rejected tag=%ls -- %ls", *Options.Tag, *OutError);
		return 0;
	}

	// No coroutine to park here, so the module drains the result and re-broadcasts it.
	FPlayCheckModule::WatchToken(RunToken);
	// A Fixed run with a window stops itself on its frame target inside the capture engine; only the
	// wall-clock timings need the module's countdown.
	if (Options.Seconds > 0.0f && BurstOptions.StopAfterFrames == 0)
	{
		FPlayCheckModule::ArmAutoStop(RunToken, Options.Seconds);
	}

	UE_LOGF(LogPlayCheck, Log,
		"StartCapture: tag=%ls token=%llu seconds=%.2f timing=%ls -- %ls (frame target %d)",
		*Options.Tag, RunToken, Options.Seconds, *UEnum::GetValueAsString(Options.Timing),
		Options.Seconds > 0.0f ? TEXT("stops itself") : TEXT("open until StopCapture"),
		BurstOptions.StopAfterFrames);
	return static_cast<int64>(RunToken);
}

bool UPlayCheckCaptureSubsystem::StopCapture()
{
	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	const uint64 RunToken = Manager.GetActiveRunToken();
	if (RunToken == 0)
	{
		// Expected when a stop races the capture's own end; the false return says so.
		UE_LOGF(LogPlayCheck, Log, "StopCapture: no capture is in flight");
		return false;
	}
	const bool bAccepted = Manager.RequestEnd(RunToken);
	UE_LOGF(LogPlayCheck, Log, "StopCapture: token=%llu accepted=%d", RunToken, bAccepted ? 1 : 0);
	return bAccepted;
}

bool UPlayCheckCaptureSubsystem::IsCapturing() const
{
	return FPlayCheckModule::Get().IsCapturing();
}

EPlayCheckCaptureState UPlayCheckCaptureSubsystem::GetCaptureState() const
{
	return GetCaptureStateFor(FPlayCheckModule::Get().GetState());
}

EPlayCheckCaptureState UPlayCheckCaptureSubsystem::GetCaptureStateFor(const EPlayCheckBurstState State)
{
	switch (State)
	{
	case EPlayCheckBurstState::Idle:             return EPlayCheckCaptureState::Idle;
	case EPlayCheckBurstState::Capturing:        return EPlayCheckCaptureState::Capturing;
	case EPlayCheckBurstState::FlushingFrames:   return EPlayCheckCaptureState::FlushingFrames;
	case EPlayCheckBurstState::ComposingSheets:  return EPlayCheckCaptureState::ComposingSheets;
	case EPlayCheckBurstState::EncodingMp4:      return EPlayCheckCaptureState::EncodingMp4;
	case EPlayCheckBurstState::Completed:        return EPlayCheckCaptureState::Completed;
	case EPlayCheckBurstState::Failed:           return EPlayCheckCaptureState::Failed;
	}
	checkNoEntry();
	return EPlayCheckCaptureState::Idle;
}

FPlayCheckCaptureResult UPlayCheckCaptureSubsystem::GetLastResult() const
{
	return LastResult;
}

void UPlayCheckCaptureSubsystem::HandleCaptureCompleted(const FPlayCheckBurstResult& Result)
{
	// A local, not LastResult: the broadcast runs script listeners that can deliver another run on this
	// call stack, which overwrites LastResult before this run's awaitable is looked up.
	const FPlayCheckCaptureResult Delivered = FPlayCheckCaptureResult::FromBurstResult(Result);
	LastResult = Delivered;
	RecentResults.Add(Delivered);
	if (RecentResults.Num() > MaxRecentResults)
	{
		RecentResults.RemoveAt(0);
	}
	UE_LOGF(LogPlayCheck, Log,
		"OnCaptureCompleted: token=%lld success=%d tag=%ls frames=%d mp4_status=%ls codec=%ls",
		Delivered.RunToken, Delivered.bSuccess ? 1 : 0, *Delivered.Tag, Delivered.FrameCount, *Delivered.Mp4Status,
		*Delivered.Mp4CodecUsed);
	OnCaptureCompleted.Broadcast(Delivered);

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
	TObjectPtr<UPlayCheckCaptureAsyncResult> AsyncResult;
	if (PendingAsyncResults.RemoveAndCopyValue(Delivered.RunToken, AsyncResult))
	{
		// Held strongly, as Deinitialize does: out of the reflected map nothing roots it, and the
		// completion broadcast runs script listeners that may collect garbage.
		const TStrongObjectPtr<UPlayCheckCaptureAsyncResult> Completing(AsyncResult.Get());
		check(Completing);
		CompleteAsyncResult(*Completing, Delivered);
	}
	// Out of the map first and held strongly, for the same reason.
	TArray<TStrongObjectPtr<UPlayCheckCaptureAsyncResult>> BoundedCompleting;
	for (TMap<TObjectPtr<UPlayCheckCaptureAsyncResult>, double>::TIterator Bounded = BoundedWaits.CreateIterator(); Bounded; ++Bounded)
	{
		if (Bounded.Key()->RunToken == Delivered.RunToken)
		{
			BoundedCompleting.Emplace(Bounded.Key().Get());
			Bounded.RemoveCurrent();
		}
	}
	for (const TStrongObjectPtr<UPlayCheckCaptureAsyncResult>& Completing : BoundedCompleting)
	{
		CompleteAsyncResult(*Completing, Delivered);
	}
#endif
}

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
UPlayCheckCaptureAsyncResult* UPlayCheckCaptureSubsystem::CaptureAsync(const FPlayCheckCaptureOptions& Options)
{
	const FString Description = FString::Printf(TEXT("capture '%s'"), *Options.Tag);
	if (Options.Seconds <= 0.0f)
	{
		return MakeRefusedAsyncResult(FString::Printf(
			TEXT("%s: seconds must be > 0 for an awaited capture, got %s -- an open-ended run needs StartCapture, StopCapture and WaitForCapture"),
			*Description, *FString::SanitizeFloat(Options.Seconds)));
	}
	FString Error;
	const int64 RunToken = StartCapture(Options, Error);
	if (RunToken == 0)
	{
		return MakeRefusedAsyncResult(FString::Printf(TEXT("%s was not started: %s"), *Description, *Error));
	}
	return MakePendingAsyncResult(RunToken);
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureSubsystem::WaitForCaptureAsync(const int64 RunToken)
{
	const FPlayCheckCaptureResult* const Delivered = RunToken != 0
		? RecentResults.FindByPredicate([RunToken](const FPlayCheckCaptureResult& Recent) { return Recent.RunToken == RunToken; })
		: nullptr;
	if (Delivered != nullptr)
	{
		const TStrongObjectPtr<UPlayCheckCaptureAsyncResult> AsyncResult(NewObject<UPlayCheckCaptureAsyncResult>(GetTransientPackage()));
		AsyncResult->RunToken = RunToken;
		// A copy: completing it runs script listeners, which may deliver another run into RecentResults.
		CompleteAsyncResult(*AsyncResult, FPlayCheckCaptureResult(*Delivered));
		return AsyncResult.Get();
	}
	// Unbound from the module's broadcast, so nothing would ever complete a new pending result.
	if (bDeinitializing)
	{
		return MakeRefusedAsyncResult(FString::Printf(
			TEXT("run %lld has not delivered and the capture subsystem is shutting down"), RunToken));
	}
	if (const TObjectPtr<UPlayCheckCaptureAsyncResult>* const Pending = PendingAsyncResults.Find(RunToken))
	{
		return *Pending;
	}
	if (RunToken != 0 && static_cast<uint64>(RunToken) == FPlayCheckModule::Get().GetActiveRunToken())
	{
		// Only the module's broadcast completes an awaitable, and it broadcasts only the runs it watches.
		// A run started straight through the capture engine is collected by its own caller instead.
		if (!FPlayCheckModule::IsWatching(static_cast<uint64>(RunToken)))
		{
			return MakeRefusedAsyncResult(FString::Printf(
				TEXT("run %lld was started outside the capture subsystem, which never delivers it -- collect it where it was started"), RunToken));
		}
		return MakePendingAsyncResult(RunToken);
	}
	return MakeRefusedAsyncResult(FString::Printf(
		TEXT("run %lld is neither in flight nor one of the last %d runs delivered (last delivered: %lld)"),
		RunToken, MaxRecentResults, LastResult.RunToken));
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureSubsystem::WaitForCaptureWithin(const TOptional<int64> RunToken, const double MaxWaitSeconds)
{
	// Written so a NaN fails it too.
	if (!(MaxWaitSeconds >= 0.0 && MaxWaitSeconds <= MaxBoundedWaitSeconds))
	{
		return MakeRefusedAsyncResult(FString::Printf(TEXT("MaxWaitSeconds must be 0..%.0f, got %s"), MaxBoundedWaitSeconds,
			*FString::SanitizeFloat(MaxWaitSeconds)));
	}
	const int64 ActiveRunToken = static_cast<int64>(FPlayCheckModule::Get().GetActiveRunToken());
	const int64 WaitedToken = RunToken.IsSet() ? RunToken.GetValue() : (ActiveRunToken != 0 ? ActiveRunToken : LastResult.RunToken);
	if (WaitedToken == 0)
	{
		return MakeRefusedAsyncResult(TEXT("no capture is in flight and none has delivered yet -- StartCapture starts one"));
	}
	// Delivered, refused, or the run's shared awaitable, which only its delivery completes.
	UPlayCheckCaptureAsyncResult* const Unbounded = WaitForCaptureAsync(WaitedToken);
	if (Unbounded->bIsComplete)
	{
		return Unbounded;
	}
	UPlayCheckCaptureAsyncResult* const Bounded = NewObject<UPlayCheckCaptureAsyncResult>(GetTransientPackage());
	Bounded->RunToken = WaitedToken;
	if (MaxWaitSeconds == 0.0)
	{
		CompleteStillRunning(*Bounded);
		return Bounded;
	}
	BoundedWaits.Add(Bounded, FPlatformTime::Seconds() + MaxWaitSeconds);
	if (!BoundedWaitTickHandle.IsValid())
	{
		BoundedWaitTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UPlayCheckCaptureSubsystem::TickBoundedWaits));
	}
	UE_LOGF(LogPlayCheck, Log, "WaitForCapture: waiting at most %.1f s for run %lld", MaxWaitSeconds, WaitedToken);
	return Bounded;
}

bool UPlayCheckCaptureSubsystem::TickBoundedWaits(const float /*DeltaSeconds*/)
{
	const double NowSeconds = FPlatformTime::Seconds();
	// Out of the map first and held strongly: completing one runs script listeners, which may start another wait.
	TArray<TStrongObjectPtr<UPlayCheckCaptureAsyncResult>> Expired;
	for (TMap<TObjectPtr<UPlayCheckCaptureAsyncResult>, double>::TIterator Bounded = BoundedWaits.CreateIterator(); Bounded; ++Bounded)
	{
		if (NowSeconds >= Bounded.Value())
		{
			Expired.Emplace(Bounded.Key().Get());
			Bounded.RemoveCurrent();
		}
	}
	for (const TStrongObjectPtr<UPlayCheckCaptureAsyncResult>& Completing : Expired)
	{
		CompleteStillRunning(*Completing);
	}
	if (BoundedWaits.IsEmpty())
	{
		// Returning false removes this ticker, so it must not be removed again.
		BoundedWaitTickHandle.Reset();
		return false;
	}
	return true;
}

void UPlayCheckCaptureSubsystem::CompleteStillRunning(UPlayCheckCaptureAsyncResult& AsyncResult) const
{
	FPlayCheckCaptureResult StillRunning;
	StillRunning.RunToken = AsyncResult.RunToken;
	StillRunning.bStillRunning = true;
	StillRunning.StillRunningState = GetCaptureState();
	UE_LOGF(LogPlayCheck, Log, "WaitForCapture: run %lld is still in flight (%ls); returned so the caller can wait again",
		StillRunning.RunToken, *UEnum::GetValueAsString(StillRunning.StillRunningState));
	if (!AsyncResult.SetValue(StillRunning))
	{
		UE_LOGF(LogPlayCheck, Warning, "WaitForCapture: the bounded wait on run %lld was already completed by its caller -- error='%ls'",
			StillRunning.RunToken, *AsyncResult.Error);
	}
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureSubsystem::MakeRefusedAsyncResult(const FString& Error) const
{
	UPlayCheckCaptureAsyncResult* const AsyncResult = NewObject<UPlayCheckCaptureAsyncResult>(GetTransientPackage());
	// Logged at Log, not Error: the caller receives the reason as the await's RuntimeError, and a refusal
	// the capture engine itself logs as an Error has already been logged once.
	UE_LOGF(LogPlayCheck, Log, "AsyncResult: refused -- %ls", *Error);
	verify(AsyncResult->SetError(Error));
	return AsyncResult;
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureSubsystem::MakePendingAsyncResult(const int64 RunToken)
{
	// Called right after StartCapture issued the token. A run delivers only from the
	// module's tick or a world teardown, never inside the call that started it, so it cannot have
	// delivered yet.
	check(RunToken != 0);
	check(!RecentResults.ContainsByPredicate([RunToken](const FPlayCheckCaptureResult& Recent) { return Recent.RunToken == RunToken; }));
	check(!PendingAsyncResults.Contains(RunToken));
	UPlayCheckCaptureAsyncResult* const AsyncResult = NewObject<UPlayCheckCaptureAsyncResult>(GetTransientPackage());
	AsyncResult->RunToken = RunToken;
	PendingAsyncResults.Add(RunToken, AsyncResult);
	UE_LOGF(LogPlayCheck, Log, "AsyncResult: awaiting run %lld", RunToken);
	return AsyncResult;
}

void UPlayCheckCaptureSubsystem::CompleteAsyncResult(UPlayCheckCaptureAsyncResult& AsyncResult,
	const FPlayCheckCaptureResult& Result)
{
	// SetValue and SetError are callable from script, so a caller may have completed the result already
	// (a cancel through set_error); the run's own outcome then has nowhere to go, which is theirs to own.
	const bool bCompleted = Result.bSuccess
		? AsyncResult.SetValue(Result)
		: AsyncResult.SetError(Result.DescribeFailure());
	if (!bCompleted)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"AsyncResult: run %lld delivered (success=%d) but its awaitable was already completed by its caller -- error='%ls'",
			Result.RunToken, Result.bSuccess ? 1 : 0, *AsyncResult.Error);
	}
}
#endif
