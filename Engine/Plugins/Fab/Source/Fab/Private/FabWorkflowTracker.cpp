// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FabWorkflowTracker.h"

#include "FabLog.h"

#include "Workflows/FabWorkflow.h"

bool FFabWorkflowTracker::IsProcessing(const FString& AssetId) const
{
	for (const FTrackedWorkflow& Tracked : ActiveWorkflows)
	{
		if (Tracked.AssetId == AssetId)
		{
			return true;
		}
	}

	return false;
}

void FFabWorkflowTracker::Track(const TSharedPtr<IFabWorkflow>& Workflow, const FString& AssetId)
{
	if (!Workflow)
	{
		return;
	}

	if (IsProcessing(AssetId))
	{
		// Tracked anyway, because the caller has already built the workflow and will execute it.
		// Each entry is removed by identity, so the two cannot untrack each other.
		UE_LOGF(LogFab, Warning, "A workflow for asset %ls is already in flight; callers must check IsProcessing first.", *AssetId);
	}

	ActiveWorkflows.Add({ AssetId, Workflow });

	const TWeakPtr<FFabWorkflowTracker> WeakThis = AsWeak();

	// Weak, because the workflow owns these delegates and a strong capture would keep it alive.
	const TWeakPtr<IFabWorkflow> WeakWorkflow = Workflow;

	Workflow->OnFabWorkflowComplete().BindLambda(
		[WeakThis, WeakWorkflow, AssetId]()
		{
			if (const TSharedPtr<FFabWorkflowTracker> Tracker = WeakThis.Pin())
			{
				FAB_LOG("Workflow for %ls completed.", *AssetId);
				Tracker->Complete(WeakWorkflow);
			}
		}
	);

	Workflow->OnFabWorkflowCancel().BindLambda(
		[WeakThis, WeakWorkflow, AssetId]()
		{
			if (const TSharedPtr<FFabWorkflowTracker> Tracker = WeakThis.Pin())
			{
				FAB_LOG("Workflow for %ls cancelled.", *AssetId);
				Tracker->Complete(WeakWorkflow);
			}
		}
	);
}

void FFabWorkflowTracker::Complete(const TWeakPtr<IFabWorkflow>& Workflow)
{
	// Pinned only to match and remove the entry; this does not keep the workflow alive past this
	// call. The workflow outlives its own delegate because IFabWorkflow::CompleteWorkflow and
	// CancelWorkflow run it from an AsyncTask that holds a strong reference. A workflow that
	// executed these delegates any other way could be destroyed when this returns.
	const TSharedPtr<IFabWorkflow> CompletedWorkflow = Workflow.Pin();
	if (!CompletedWorkflow)
	{
		// The table holds a strong reference to every entry, so a workflow that is already gone was
		// never tracked or has been untracked.
		return;
	}

	ActiveWorkflows.RemoveAll([&CompletedWorkflow](const FTrackedWorkflow& Tracked)
	{
		return Tracked.Workflow == CompletedWorkflow;
	});
}
