// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IAssetCompilingManager.h"

#include "NiagaraCompilationPrivate.h"
#include "NiagaraCompilationTypes.h"
#include "NiagaraSystem.h"

struct FNiagaraSystemCompilationTask;
class ITargetPlatform;

class FNiagaraSystemCompilingManager : public IAssetCompilingManager
{
public:
	struct FCompileOptions
	{
		TArray<TWeakObjectPtr<UNiagaraParameterCollection>> ParameterCollections;
		const ITargetPlatform* TargetPlatform = nullptr;
		EShaderPlatform PreviewShaderPlatform = EShaderPlatform::SP_NumPlatforms;
		ERHIFeatureLevel::Type PreviewFeatureLevel = ERHIFeatureLevel::Num;
		bool bForced = false;
		ENiagaraCompileRIParamMode RIParamMode = ENiagaraCompileRIParamMode::GameThread;
	};

	static FNiagaraSystemCompilingManager& Get();

	FNiagaraCompilationTaskHandle AddSystem(UNiagaraSystem* System, FCompileOptions CompileOptions);

	// Queues a compile of a standalone script (module, function or dynamic input). It goes ahead of queued system
	// compiles and is not held back by fx.Niagara.Compilation.MaxActiveTaskCount, since callers wait on it.
	// The script is always compiled; bForced only skips the DDC lookup. Returns INDEX_NONE when the script can't be compiled.
	FNiagaraCompilationTaskHandle AddScript(UNiagaraScript* Script, const FGuid& ScriptVersion, FCompileOptions CompileOptions);
	bool PollSystemCompile(FNiagaraCompilationTaskHandle TaskHandle, bool bPeek, bool bWait, FNiagaraSystemAsyncCompileResults& Results);
	void AbortSystemCompile(FNiagaraCompilationTaskHandle TaskHandle);

	// Aborts every task and blocks until their in-flight worker tasks have finished
	void AbortAllSystemCompiles();

	// Blocks until the worker tasks of every aborted task have finished, so none still reads the data it digested. An aborted
	// task's system no longer counts it as active, and may already be destroyed. Gives up with a warning after
	// fx.Niagara.Compilation.TypeChangeWaitLimit.
	void WaitForAbortedCompileWorkers();

	// Advances the tasks until none is left that was aborted or whose results were retrieved, so none still holds the objects
	// it digested. Each of those finishes without anyone waiting on it: an aborted task that was already translating completes
	// its compile, and a retrieved one its DDC write. Gives up with a warning after fx.Niagara.Compilation.TypeChangeWaitLimit.
	void RemoveFinishedCompiles();

	// Whether the manager still holds a task that was aborted or whose results were retrieved
	bool HasFinishedCompiles() const;

	// Whether the manager holds any task, queued, running or finished. Without one no worker can be reading Niagara types.
	bool HasAnyCompiles() const;

	void AdvanceAsyncTasks();

	using FGameThreadFunction = TFunction<void()>;
	void QueueGameThreadFunction(FGameThreadFunction GameThreadTask);

protected:
	// Begin - IAssetCompilingManager
	virtual FName GetAssetTypeName() const override;
	virtual FTextFormat GetAssetNameFormat() const override;
	virtual TArrayView<FName> GetDependentTypeNames() const override;
	virtual int32 GetNumRemainingAssets() const override;
	virtual void FinishCompilationForObjects(TArrayView<UObject* const> InObjects) override;
	virtual void FinishAllCompilation() override;
	virtual void Shutdown() override;
	virtual void ProcessAsyncTasks(bool bLimitExecutionTime = false) override;
	// End - IAssetCompilingManager

	bool ConditionalLaunchTask();
	void CheckStalledTask(double CurrentTime, FNiagaraSystemCompilationTask* Task) const;
	void ProcessGameThreadFunctions();

	FNiagaraShaderType* NiagaraShaderType = nullptr;

	using FPlatformFeatureLevelPair = TPair<EShaderPlatform, ERHIFeatureLevel::Type>;
	TMap<const ITargetPlatform*, TArray<FPlatformFeatureLevelPair>> PlatformFeatureLevels;
	void FindOrAddFeatureLevels(const FCompileOptions& CompileOptions, TArray<FPlatformFeatureLevelPair>& FeatureLevels);

	using FTaskPtr = TSharedPtr<FNiagaraSystemCompilationTask, ESPMode::ThreadSafe>;

	mutable FRWLock QueueLock;
	TMap<FNiagaraCompilationTaskHandle, FTaskPtr> SystemRequestMap;
	TArray<FNiagaraCompilationTaskHandle> ActiveTasks;
	TArray<FNiagaraCompilationTaskHandle> QueuedRequests;
	// Standalone script requests, launched before QueuedRequests and regardless of the active task cap.
	TArray<FNiagaraCompilationTaskHandle> QueuedPriorityRequests;
	TArray<FNiagaraCompilationTaskHandle> RequestsAwaitingRetrieval;

	std::atomic<FNiagaraCompilationTaskHandle> NextTaskHandle = { 0 };

	mutable FRWLock GameThreadFunctionLock;
	TArray<FGameThreadFunction> GameThreadFunctions;

	int32 PeakReportedPendingTaskCount = 0;
	int32 PeakPendingTaskCount = 0;
	double LastTaskCountReportTime = 0;
};
