// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class IFabWorkflow;

/**
 * The set of Fab workflows currently in flight, keyed by asset id.
 *
 * Single instance owned by the Fab module rather than per-caller: the browser API and the native
 * install path both start workflows, and a split table would let the same asset be downloaded
 * twice concurrently with neither side aware of the other.
 *
 * Shared-from-this because a workflow's completion delegate is dispatched via AsyncTask on a later
 * game-thread tick, which can run during editor shutdown after the module has torn this down.
 */
class FFabWorkflowTracker : public TSharedFromThis<FFabWorkflowTracker>
{
public:
	/** Whether a workflow is already running for this asset id, as passed to Track. */
	bool IsProcessing(const FString& AssetId) const;

	/**
	 * Records the workflow under AssetId and binds its completion and cancellation to untracking.
	 *
	 * Does NOT execute it - the caller does that afterwards, because some callers defer execution
	 * to a later game-thread tick. Recording before execution is deliberate: a workflow that
	 * completes synchronously would otherwise be untracked before it was ever tracked, and would
	 * then sit in the table forever.
	 *
	 * AssetId is the key IsProcessing answers for, not the workflow's own AssetId field. Factories
	 * outside this plugin build workflows too, and nothing makes the two agree.
	 */
	void Track(const TSharedPtr<IFabWorkflow>& Workflow, const FString& AssetId);

private:
	struct FTrackedWorkflow
	{
		FString AssetId;
		TSharedPtr<IFabWorkflow> Workflow;
	};

	/**
	 * Untracks the workflow whose delegate fired, matched by identity. Matching by asset id instead
	 * would let one workflow finishing remove another that shares its id and is still running.
	 */
	void Complete(const TWeakPtr<IFabWorkflow>& Workflow);

	TArray<FTrackedWorkflow> ActiveWorkflows;
};
