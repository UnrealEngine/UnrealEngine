// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureManagerIngestBlueprintLibrary.h" // ECaptureManagerIngestType + ingest delegate types
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/SoftObjectPath.h"

#include "CaptureManagerIngestAsyncResult.generated.h"

class FMetaHumanToolsetNotifier;
class UFootageCaptureData;

/** Result payload of a successful Capture Manager async ingest. */
USTRUCT(BlueprintType)
struct FCaptureManagerTakeIngestResult
{
	GENERATED_BODY()

	/** Soft object path of the created FootageCaptureData asset. Default: empty. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	FSoftObjectPath CaptureDataAssetPath = FSoftObjectPath();
};

/**
 * Async tool-call result for a Capture Manager ingest.
 *
 * Wraps a single asynchronous ingest started through UCaptureManagerIngestBlueprintLibrary.
 * Completes with FCaptureManagerTakeIngestResult containing the created FootageCaptureData asset's
 * soft object path on success, or the inherited Error string on failure.
 *
 * This object is itself the callback target for the blueprint library's dynamic Success/Failure
 * delegates (DECLARE_DYNAMIC_DELEGATE requires a UObject + named UFUNCTION, not a lambda), so it
 * keeps itself rooted from Start() until the first delegate fires to survive the async gap.
 *
 * While pending, an editor toast with a Cancel button is shown. Cancel only requests cancellation
 * from the ingest dispatcher; the toast and this result settle when the dispatcher reports the
 * actual outcome, which can still be success if the request arrived too late to stop the ingest.
 */
UCLASS()
class UCaptureManagerIngestAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completes the result with the successful ingest payload. */
	bool SetValue(FCaptureManagerTakeIngestResult&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	/** Completed ingest payload on success. Not delivered on failure. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	FCaptureManagerTakeIngestResult Value;

	/**
	 * Binds the ingest delegates to this object, roots it for the duration of the async call, and
	 * opens the pending editor toast. Game thread only. Call this once, immediately before invoking
	 * the blueprint library's async ingest function, and pass the returned delegates into that function.
	 *
	 * @param IngestType         Which ingest path is running. Reported back to the bound delegates
	 *                           by the library; stored here for context and validation.
	 * @param SourceName         User-facing label for the source being ingested, shown in the toast
	 *                           title for the whole pending phase. Empty shows the type title only.
	 * @param OutSuccessDelegate Bound to OnIngestSuccess; pass to the library's OnSuccess parameter.
	 * @param OutFailureDelegate Bound to OnIngestFailure; pass to the library's OnFailure parameter.
	 */
	void Start(
		ECaptureManagerIngestType IngestType,
		const FText& SourceName,
		FCaptureManagerIngestSuccess& OutSuccessDelegate,
		FCaptureManagerIngestFailed& OutFailureDelegate);

	/**
	 * Game thread, after Start(). Returns a callback for the library's *WithProgress ingest functions
	 * that shows media-conversion progress on the toast. Safe from any thread; holds the toast weakly
	 * and never touches this object.
	 */
	FCaptureManagerIngestConversionProgress MakeConversionProgressCallback() const;

	/** The ingest ID returned by the library's async function, recorded by the owning tool after
	 *  Start(). Used by the toast's Cancel button to request cancellation; INDEX_NONE until assigned.
	 *  The library delivers the result only on completion, so the assistant has no in-flight cancel path. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Ingest")
	int32 IngestId = INDEX_NONE;

private:
	/** Game-thread success callback bound to the library's OnSuccess delegate. */
	UFUNCTION()
	void OnIngestSuccess(int32 InIngestId, ECaptureManagerIngestType InIngestType, UFootageCaptureData* FootageCaptureData);

	/** Game-thread failure callback bound to the library's OnFailure delegate. */
	UFUNCTION()
	void OnIngestFailure(int32 InIngestId, ECaptureManagerIngestType InIngestType, FText ErrorMessage);

	/** Releases the self-root taken in Start(). Idempotent with respect to rooting (no-op after the
	 *  first call), so a redundant second callback cannot double-unroot. */
	void Finish();

	/** Game thread. Requests dispatcher cancellation of the pending ingest; never settles the result. */
	void RequestCancel();

	/** Settles the toast once, then drops it. No-op if already settled. */
	void SettleNotifier(bool bInSucceeded, const FText& InMessage);

	/** Which ingest started this result. Callbacks whose IngestType does not match this are ignored,
	 *  giving first-completion-wins semantics together with bRooted. */
	ECaptureManagerIngestType ExpectedIngestType = ECaptureManagerIngestType::MonoVideo;

	/** True between Start() and the first completion callback, while this object is self-rooted. */
	bool bRooted = false;

	/** Pending-ingest toast. Set in Start(), released on the first completion callback. */
	TSharedPtr<FMetaHumanToolsetNotifier> Notifier;
};
