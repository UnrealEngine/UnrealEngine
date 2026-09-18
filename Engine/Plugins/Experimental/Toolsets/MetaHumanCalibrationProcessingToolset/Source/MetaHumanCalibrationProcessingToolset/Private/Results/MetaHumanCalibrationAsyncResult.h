// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "MetaHumanCalibrationTypes.h"

#include "MetaHumanCalibrationAsyncResult.generated.h"

//~ Lifecycle and reflection detail, kept as a plain comment so it stays out of the model-visible
//~ schema: the calibration solve runs in a background thread pool task and this object is returned
//~ immediately so the editor stays responsive, then the ToolsetRegistry framework resolves it into the
//~ return of the same tool call once the work completes. The object roots itself in Start() to survive
//~ the async gap alongside the call site's strong references) and unroots in Finish(); first-completion-wins so a stale
//~ second callback is a no-op. The success payload is exposed through a single UPROPERTY literally named
//~ Value (a USTRUCT) because the base class reflects that exact property name to serialize the return;
//~ SetValue writes it via the base's MaybeBroadcastSuccessfulCompletion so the value-set is marshalled
//~ to the main thread.
/**
 * Async tool-call result for GenerateCalibration: the reprojection error and the created
 * UCameraCalibration asset's object path on success.
 */
UCLASS()
class UMetaHumanCalibrateAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:

	//~ The ToolsetRegistry base resolves this single property (reflected by the literal name "Value")
	//~ into the tool call's return on success - this reflection detail is a maintainer note, kept as a
	//~ plain comment so it stays out of the model-visible schema.
	/** Success payload; unset on failure. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	FMetaHumanCalibrateResult Value;

	/** Roots this object for the duration of the async call. Call once, immediately before kicking
	 *  off the worker. */
	void Start();

	/** Completes successfully with the solve payload. Broadcast/value-set is marshalled to the main
	 *  thread by the base class, so this is safe to call from the worker. Idempotent completion. */
	bool SetValue(FMetaHumanCalibrateResult&& InValue);

	/** Releases the self-root taken in Start(). Idempotent. */
	void Finish();

private:

	bool bRooted = false;
};

//~ Runs automatic frame selection (full chessboard detection) in a background thread pool task. Same
//~ self-root / Finish / first-completion-wins lifecycle as UMetaHumanCalibrateAsyncResult, and the same
//~ single reflected Value success-payload property. Maintainer note - kept out of the model-visible schema.
/**
 * Async tool-call result for ProposeCalibrationFrames: the candidate frame indices on success.
 * Read-only; creates no asset.
 */
UCLASS()
class UMetaHumanProposeFramesAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:

	//~ The ToolsetRegistry base resolves this single property (reflected by the literal name "Value")
	//~ into the tool call's return on success - this reflection detail is a maintainer note, kept as a
	//~ plain comment so it stays out of the model-visible schema.
	/** Success payload; unset on failure. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Calibration")
	FMetaHumanProposeFramesResult Value;

	/** Roots this object for the duration of the async call. */
	void Start();

	/** Completes successfully with the candidate frame list. Safe to call from the worker. */
	bool SetValue(FMetaHumanProposeFramesResult&& InValue);

	/** Releases the self-root taken in Start(). Idempotent. */
	void Finish();

private:

	bool bRooted = false;
};
