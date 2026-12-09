// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AgentCapability.h"
#include "Async/AsyncWork.h"
#include "HAL/ThreadSafeBool.h"
#include "Templates/SharedPointer.h"

namespace UE::AgentMarkdownSkills::Private
{
	class FScanTask : public FNonAbandonableTask
	{
	public:
		FScanTask(TArray<AgentCapability::FPluginSkillSource> InSources, TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> InCanceled)
			: Sources(MoveTemp(InSources)), Canceled(MoveTemp(InCanceled)) {}
		void DoWork();
		FORCEINLINE TStatId GetStatId() const { RETURN_QUICK_DECLARE_CYCLE_STAT(FMarkdownSkillScanTask, STATGROUP_ThreadPoolAsyncTasks); }
		AgentCapability::FPluginSkillScanResult Result;

	private:
		TArray<AgentCapability::FPluginSkillSource> Sources;
		TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> Canceled;
	};

	/** Owns one worker, with only the newest pending sources retained. No completion runs on a worker thread. */
	class FScanController
	{
	public:
		~FScanController();
		void Request(TArray<AgentCapability::FPluginSkillSource> Sources);
		void Invalidate();
		bool Poll(AgentCapability::FPluginSkillScanResult& OutResult);
		void Shutdown();
		/** A scan is running or queued, so a later Poll may still publish. */
		bool IsBusy() const { return Task.IsValid() || Pending.IsSet(); }
		/** Blocks until the current scan returns, running it on the calling thread if no worker has started it. Poll afterwards to collect its result and start a queued one. */
		void CompleteCurrentTask();

	private:
		void StartPending();
		TUniquePtr<FAsyncTask<FScanTask>> Task;
		TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> Canceled;
		TOptional<TArray<AgentCapability::FPluginSkillSource>> Pending;
		bool bStopped = false;
	};
}
