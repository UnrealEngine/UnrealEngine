// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "CaptureManagerInspectionTypes.h"

#include "CaptureManagerInspectionAsyncResult.generated.h"

/**
 * Pending result of InspectCapturedTake.
 *
 * The inspection runs on a worker thread because resolving an archive and parsing its manifest touches
 * the file system, which must not block the game thread. The call is still self-contained: this single
 * result resolves the complete inspection payload, so there is no status, poll, or cancel verb to call.
 *
 * A successful inspection delivers Value with field-level Findings. A call-level failure sets InspectionError and completes through the inherited Error string; Value is not delivered on that path. A non-None value sets the inherited Error string and does not deliver Value to the tool caller. The inherited
 * Error string carries the call-level failure; field-level details remain in Value.Findings.
 */
UCLASS()
class UCaptureManagerInspectionAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/**
	 * The completed inspection payload for a successful call. Missing optional metadata is represented by
	 * its native default and explained by findings when actionable.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Inspection")
	FCaptureManagerCapturedTakeInspection Value;

	/**
	 * Call-level fault. None means the inspection completed and Value is delivered; a non-None value
	 * completes the call through the inherited Error string. Field-level problems on successful calls are
	 * reported as findings inside Value. This is deliberately not named Error because the base class
	 * already declares a string Error property.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Inspection")
	ECaptureManagerInspectionError InspectionError = ECaptureManagerInspectionError::None;

	/**
	 * Publishes the final inspection state and notifies OnCompleted listeners.
	 *
	 * Must be called on the game thread: it writes reflected properties on this object directly rather
	 * than deferring them into the completion callback.
	 */
	void Complete(FCaptureManagerCapturedTakeInspection&& InValue, ECaptureManagerInspectionError InError, const FString& InErrorMessage);
};
