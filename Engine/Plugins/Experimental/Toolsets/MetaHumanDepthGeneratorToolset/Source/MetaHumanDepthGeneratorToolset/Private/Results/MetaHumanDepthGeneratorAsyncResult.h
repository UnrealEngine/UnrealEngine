// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "MetaHumanDepthGeneratorToolTypes.h"

#include "MetaHumanDepthGeneratorAsyncResult.generated.h"

//~ Lifecycle and reflection detail, kept as a plain comment so it stays out of the model-visible
//~ schema: generation runs on a thread pool worker (see GenerateFootageDepth's Async dispatch) and this
//~ object is returned immediately so the editor is not blocked while it does, then the ToolsetRegistry
//~ framework resolves it into the return of the same tool call once the work completes. The object
//~ roots itself in Start() to survive the async gap (nothing else keeps it alive) and unroots in
//~ Finish(); first-completion-wins so a stale second callback is a no-op. Completing before returning
//~ from the verb is safe: the framework's handler calls BroadcastOnCompletedIfComplete right after it
//~ subscribes, so an already-resolved result is still delivered. The success payload is exposed through
//~ a single UPROPERTY literally named Value (a USTRUCT) because the base class reflects that exact
//~ property name to serialize the return; SetValue writes it via the base's
//~ MaybeBroadcastSuccessfulCompletion so the value-set is marshalled to the main thread.
/**
 * Async tool-call result for GenerateFootageDepth: the created asset paths, frame directory, and
 * frame count on success.
 */
UCLASS()
class UMetaHumanGenerateDepthAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:

	//~ The ToolsetRegistry base resolves this single property (reflected by the literal name "Value")
	//~ into the tool call's return on success - this reflection detail is a maintainer note, kept as a
	//~ plain comment so it stays out of the model-visible schema.
	/** Success payload; unset on failure. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman|Depth")
	FMetaHumanDepthGenerationResult Value;

	/** Roots this object for the duration of the async call. Call once, immediately before kicking
	 *  off generation. */
	void Start();

	/** Completes successfully with the generation payload. Broadcast/value-set is marshalled to the
	 *  main thread by the base class, so this is safe to call from off the game thread. Idempotent
	 *  completion. */
	bool SetValue(FMetaHumanDepthGenerationResult&& InValue);

	/** Releases the self-root taken in Start(). Idempotent. */
	void Finish();

	/** Requests cancel. */
	void RequestCancel();

	/** Returns whether the cancelation is requested */
	bool IsCancelRequested() const;

private:

	bool bRooted = false;
	std::atomic_bool bCanceled = false;
};
