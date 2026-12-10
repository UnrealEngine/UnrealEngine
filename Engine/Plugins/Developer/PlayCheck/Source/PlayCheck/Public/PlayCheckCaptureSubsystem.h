// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/EngineSubsystem.h"
#include "PlayCheckCaptureTypes.h"
#include "Misc/EngineVersionComparison.h"
// UE6 only: a UFUNCTION may return a UAsyncFunctionResult, which the toolset registry and Python await.
// UHT evaluates UE_VERSION_* conditionals against the engine version, so on 5.8 it skips every block
// gated like this one.
#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#endif
#include "PlayCheckCaptureSubsystem.generated.h"

#define UE_API PLAYCHECK_API

enum class EPlayCheckBurstState : uint8;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FPlayCheckCaptureCompletedSignature,
	const FPlayCheckCaptureResult&, Result);

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
// What CaptureAsync and WaitForCaptureAsync return. Awaiting it gives Value, the run's
// result, or fails with Error. The subsystem completes it on the game thread when the run with RunToken
// delivers its result, or at once when the run was refused.
UCLASS(BlueprintType, MinimalAPI)
class UPlayCheckCaptureAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	bool SetValue(const FPlayCheckCaptureResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckCaptureResult(InValue), Value);
	}

	// The run's result, once it succeeded.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckCaptureResult Value;

	// The run this result waits on; 0 when the run was refused before it began.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 RunToken = 0;
};
#endif

// Blueprint / C++ facade over the capture engine, and what the PlayCheckToolset capture tools call. An
// engine subsystem rather than a game-instance one because the underlying capture
// holds process-global state (fixed timestep, editor throttling) and there is exactly one of it.
//
// Typical use: bind OnCaptureCompleted, call StartCapture with Options.Seconds set, and match the
// completed result's RunToken against the token StartCapture returned. Or poll GetCaptureState
// until it is Idle again and read GetLastResult. Capture requires a live game world -- PIE, a
// -game process, or a packaged build.
UCLASS(MinimalAPI)
class UPlayCheckCaptureSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// The subsystem, reachable from any world type. Use this rather than get_engine_subsystem from
	// Python, which goes through the editor and returns None in a -game process.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	static UE_API UPlayCheckCaptureSubsystem* GetPlayCheckCaptureSubsystem();

	// Begin a capture and return its run token, or 0 with the reason in OutError when it could not
	// start: an empty Tag, an out-of-range option, or a run still in flight (a run still writing its
	// files counts -- its result is still to come). int64 because Blueprint has no uint64; the
	// value is an opaque handle, not arithmetic.
	//
	// Options.Seconds > 0 arms an automatic stop, making a fixed-length capture a single call (under
	// Fixed timing it is a frame count: round(Seconds * FixedFps) ticks, one frame every Every ticks, so
	// ceil(ticks / Every) frames); 0 leaves the run open until StopCapture. OnCaptureCompleted fires with
	// this token when the artifacts exist -- also when the run fails, including when its world is torn
	// down mid-run. The exception is a token the module had no result for (FailureReason module_shutdown
	// or result_unavailable with an empty RunDirectory): it arrives failed with no paths at all.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API int64 StartCapture(const FPlayCheckCaptureOptions& Options, FString& OutError);

	// End the in-flight capture. Its files are finished asynchronously; OnCaptureCompleted fires when
	// the artifacts exist. Returns false when nothing was in flight.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool StopCapture();

	// True only while frames are being collected. False again while the mp4 and the manifest are
	// still being written -- poll GetCaptureState to learn when a run's files exist.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	bool IsCapturing() const;

	// Where the capture engine is in its lifecycle. Idle only once the last run's result has been
	// delivered, so it never reports Idle while that run's files are still being written.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	UE_API EPlayCheckCaptureState GetCaptureState() const;

	// The most recent result this subsystem delivered through OnCaptureCompleted, from a capture
	// started through it or the console. RunToken is 0 when no run has finished yet.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	UE_API FPlayCheckCaptureResult GetLastResult() const;

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
	// UE6: a fixed-length capture as one awaitable -- StartCapture, then the result of that run.
	// Options.Seconds must be > 0 (an open-ended run has no end to await). A refusal completes the
	// returned result at once with the reason in Error; otherwise it completes when the run's files
	// exist, with the result in Value on success or the failure described in Error.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API UPlayCheckCaptureAsyncResult* CaptureAsync(const FPlayCheckCaptureOptions& Options);

	// UE6: the result of a run already started through StartCapture or the console,
	// completed when that run delivers -- at once when it is one of the last MaxRecentResults runs
	// delivered. Completed at once with an Error for any other token.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API UPlayCheckCaptureAsyncResult* WaitForCaptureAsync(int64 RunToken);

	// UE6: WaitForCaptureAsync bounded in time, for callers whose own client gives up on a call that sends nothing for a
	// while. Waits on RunToken's run, or when it is unset on the run in flight, else the last run delivered. Completes as
	// WaitForCaptureAsync's result does once that run delivers, or once MaxWaitSeconds (0..MaxBoundedWaitSeconds) have
	// passed with a value whose bStillRunning is set and whose StillRunningState says where the run is, never an error,
	// so the caller can wait again. 0 reports at once. Refused at once for a MaxWaitSeconds out of range, for a token
	// WaitForCaptureAsync refuses, and when no run is in flight and none has been delivered.
	UE_API UPlayCheckCaptureAsyncResult* WaitForCaptureWithin(TOptional<int64> RunToken, double MaxWaitSeconds);

	// The longest WaitForCaptureWithin waits, below the idle timeouts tool clients commonly have.
	static constexpr double MaxBoundedWaitSeconds = 240.0;
#endif

	// Fires on the game thread when a capture started through this subsystem (or the
	// capture.start console command) has finished -- successfully or not -- and its artifacts are on
	// disk. Match Result.RunToken against the token StartCapture returned. The exception
	// is a token the module had no result for at shutdown, or could not collect: it fails with an empty
	// RunDirectory, no manifest and no frames. A run aborted while still live keeps its directory and
	// manifest, whatever its Mp4Status says.
	UPROPERTY(BlueprintAssignable, Category = "PlayCheck")
	FPlayCheckCaptureCompletedSignature OnCaptureCompleted;

private:
	void HandleCaptureCompleted(const struct FPlayCheckBurstResult& Result);

	static EPlayCheckCaptureState GetCaptureStateFor(const EPlayCheckBurstState State);

	FPlayCheckCaptureResult LastResult;

	// The last few runs delivered, newest last, so a wait on a run that delivered before the latest one
	// still finds it.
	static constexpr int32 MaxRecentResults = 16;
	TArray<FPlayCheckCaptureResult> RecentResults;

	// Set when Deinitialize begins. A run started after it would never be delivered to this subsystem,
	// so StartCapture refuses from then on.
	bool bDeinitializing = false;

	FDelegateHandle CaptureCompletedHandle;

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
	// A result completed at once with Error, for a run that was refused before it began.
	UPlayCheckCaptureAsyncResult* MakeRefusedAsyncResult(const FString& Error) const;

	// A result that the run with RunToken completes when it delivers.
	UPlayCheckCaptureAsyncResult* MakePendingAsyncResult(const int64 RunToken);

	static void CompleteAsyncResult(UPlayCheckCaptureAsyncResult& AsyncResult, const FPlayCheckCaptureResult& Result);

	// Every awaitable whose run has not delivered yet, by run token. Held here so a result stays alive
	// until it completes even when nothing else references it.
	UPROPERTY(Transient)
	TMap<int64, TObjectPtr<UPlayCheckCaptureAsyncResult>> PendingAsyncResults;

	// Every WaitForCaptureWithin result not completed yet, with the FPlatformTime::Seconds at which it gives up. Each has
	// its own deadline, so none is shared; the run with its RunToken completes it if it delivers first.
	UPROPERTY(Transient)
	TMap<TObjectPtr<UPlayCheckCaptureAsyncResult>, double> BoundedWaits;
	FTSTicker::FDelegateHandle BoundedWaitTickHandle;

	// Completes every bounded wait whose deadline has passed with its run's state.
	bool TickBoundedWaits(float DeltaSeconds);

	// Completes a bounded wait whose run has not delivered: bStillRunning, and the capture engine's state.
	void CompleteStillRunning(UPlayCheckCaptureAsyncResult& AsyncResult) const;
#endif
};

#undef UE_API
