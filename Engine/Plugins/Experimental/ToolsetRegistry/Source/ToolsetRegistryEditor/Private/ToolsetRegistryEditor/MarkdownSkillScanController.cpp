// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistryEditor/MarkdownSkillScanController.h"

namespace UE::AgentMarkdownSkills::Private
{
	void FScanTask::DoWork()
	{
		Result = AgentCapability::ScanPluginSkills(MoveTemp(Sources), [Cancel = Canceled]() { return bool(*Cancel); });
	}

	FScanController::~FScanController()
	{
		Shutdown();
	}

	void FScanController::Invalidate()
	{
		check(IsInGameThread());
		Pending.Reset();
		if (Canceled)
		{
			*Canceled = true;
		}
	}

	void FScanController::Request(TArray<AgentCapability::FPluginSkillSource> Sources)
	{
		Invalidate();
		if (!bStopped)
		{
			Pending = MoveTemp(Sources);
			StartPending();
		}
	}

	void FScanController::StartPending()
	{
		if (!Task && Pending.IsSet() && !bStopped)
		{
			Canceled = MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(false);
			Task = MakeUnique<FAsyncTask<FScanTask>>(MoveTemp(Pending.GetValue()), Canceled.ToSharedRef());
			Pending.Reset();
			Task->StartBackgroundTask();
		}
	}

	bool FScanController::Poll(AgentCapability::FPluginSkillScanResult& OutResult)
	{
		check(IsInGameThread());
		bool bPublish = false;
		if (Task && Task->IsDone())
		{
			bPublish = !bStopped && !bool(*Canceled);
			if (bPublish)
			{
				OutResult = MoveTemp(Task->GetTask().Result);
			}
			Task.Reset();
			Canceled.Reset();
		}
		StartPending();
		return bPublish;
	}

	void FScanController::CompleteCurrentTask()
	{
		check(IsInGameThread());
		if (Task)
		{
			// Waiting for a pool worker could deadlock when every worker is itself waiting for the game thread.
			Task->EnsureCompletion(true);
		}
	}

	void FScanController::Shutdown()
	{
		check(IsInGameThread());
		if (bStopped)
		{
			return;
		}
		bStopped = true;
		Invalidate();
		if (Task && !Task->Cancel())
		{
			// Cancellation is cooperative once I/O starts; keep its state and module code alive until it returns.
			Task->EnsureCompletion(false);
		}
		Task.Reset();
		Canceled.Reset();
	}
}
