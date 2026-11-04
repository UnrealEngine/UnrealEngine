// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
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
// What CaptureAsync, PostprocessAsync and WaitForCaptureAsync return. Awaiting it gives Value, the run's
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
	// start: an empty Tag, an out-of-range option, or a run still in flight (a run that is composing
	// or encoding counts -- its result is still to come). int64 because Blueprint has no uint64; the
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

	// End the in-flight capture. Composition continues asynchronously; OnCaptureCompleted fires when
	// the artifacts exist. Returns false when nothing was in flight.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool StopCapture();

	// True only while frames are being collected. False again while the sheets and the mp4 are
	// still being written -- poll GetCaptureState to learn when a run's files exist.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	bool IsCapturing() const;

	// Where the capture engine is in its lifecycle. Idle only once the last run's result has been
	// delivered, so it never reports Idle while that run's files are still being written.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	UE_API EPlayCheckCaptureState GetCaptureState() const;

	// The most recent result this subsystem delivered through OnCaptureCompleted, from a capture or
	// a backfill started through it or the console. RunToken is 0 when no run has finished yet.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	UE_API FPlayCheckCaptureResult GetLastResult() const;

	// Re-compose an existing run's contact sheets, overview and mp4 from the frames already on disk
	// (a "backfill"), and rewrite its manifest.json. Returns a run token, or 0 with the reason in
	// OutError; completion is reported through OnCaptureCompleted exactly as for a live capture.
	//
	// RunDirectory is a capture run directory holding manifest.json. Only the sheet, tile,
	// overview and PlaybackFps fields of Options change the result, though every field is still
	// range-checked as for a capture -- the timing and cadence come
	// from the manifest, because they describe how the frames on disk were filmed. Frames are never
	// re-stamped.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	int64 Postprocess(const FString& RunDirectory, const FPlayCheckCaptureOptions& Options, FString& OutError);

	// Re-encode finished runs from their PNG frames into one H.264 mp4, in-process. Inputs are Fixed
	// or Dilation run directories holding manifest.json, in playback order; an .mp4 or a Realtime run
	// is refused. bSideBySide=false plays them one after another as a reel at the first input's size;
	// true places exactly two side by side, the second scaled to the first's height. The output runs
	// at the first input's playback rate. OutputPath empty writes under Saved/Capture/_compose/.
	// Synchronous: blocks the calling thread while a worker encodes.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck",
		meta = (AdvancedDisplay = "2", AutoCreateRefTerm = "OutputPath"))
	UE_API FPlayCheckComposeCapturesResult ComposeCaptures(const TArray<FString>& Inputs, bool bSideBySide,
		const FString& OutputPath = TEXT(""));

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
	// UE6: a fixed-length capture as one awaitable -- StartCapture, then the result of that run.
	// Options.Seconds must be > 0 (an open-ended run has no end to await). A refusal completes the
	// returned result at once with the reason in Error; otherwise it completes when the run's files
	// exist, with the result in Value on success or the failure described in Error.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API UPlayCheckCaptureAsyncResult* CaptureAsync(const FPlayCheckCaptureOptions& Options);

	// UE6: Postprocess as one awaitable, completed exactly as CaptureAsync's result is.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API UPlayCheckCaptureAsyncResult* PostprocessAsync(const FString& RunDirectory, const FPlayCheckCaptureOptions& Options);

	// UE6: the result of a run already started through StartCapture, Postprocess or the console,
	// completed when that run delivers -- at once when it is one of the last MaxRecentResults runs
	// delivered. Completed at once with an Error for any other token.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API UPlayCheckCaptureAsyncResult* WaitForCaptureAsync(int64 RunToken);
#endif

	// Fires on the game thread when a capture or backfill started through this subsystem (or the
	// capture.start console command) has finished -- successfully or not -- and its artifacts are on
	// disk. Match Result.RunToken against the token StartCapture / Postprocess returned. The exception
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
	// so StartCapture and Postprocess refuse from then on.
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
#endif
};

#undef UE_API
