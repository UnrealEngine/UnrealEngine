// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Parameters/SubmitToolParameters.h"
#include "Logic/Services/Interfaces/ITasksService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"

class FChangelistService;
class FTagService;
class FPreflightService;
class FSubmitToolPerforce;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnTaskFinished, bool /*bSuccess*/)
DECLARE_MULTICAST_DELEGATE_OneParam(FOnSingleTaskFinished, const FValidatorBase& /*Validator*/)
DECLARE_MULTICAST_DELEGATE_OneParam(FOnTaskRunStateChanged, bool /*bValid*/)

enum class EPreflightReadiness : uint8
{
	/// A validator that gates a preflight is still running or queued.
	Pending,
	/// A required validator that gates a preflight finished without passing.
	Blocked,
	Ready
};

/// Whether the validators that gate a preflight (bBlocksPreflightStart), other than InExcludeId and those that depend on or wait for it,
/// allow one. OutBlocking, when given, receives the names of the required ones that finished without passing.
EPreflightReadiness GetPreflightReadiness(const ITasksService& InTasks, TArray<FString>* OutBlocking = nullptr, const FName& InExcludeId = NAME_None);

class FTasksService : public ITasksService
{
public:
	FTasksService(const TMap<FString, FString>& Tasks, const FString& InTelemetryCustomEvent, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	virtual ~FTasksService();

	virtual void InitializeTasks(const TArray<TSharedRef<FValidatorBase>>& InTasks) override;

	virtual bool QueueAll() override;
	virtual bool IsInRun(const FName& InId) const override { return QueueLimit.IsEmpty() || QueueLimit.Contains(InId); }
	virtual void QueueSingle(const FName& InId, bool InbForceRun) override;

	/// Queues the given tasks and the tasks they depend on, as QueueAll does for every task, and limits later queueing to them until QueueAll.
	/// Cancels the running or queued tasks outside them. Returns whether any was queued.
	bool QueueSelected(const TArray<FName>& InIds);

	/// The ids in InIds that name a task, and the ids of every task they depend on or wait for, directly or through other tasks; a WaitsFor
	/// group adds its tasks. A task that does not apply to the changelist adds none of the tasks it depends on or waits for.
	TSet<FName> GetSelectionWithDependencies(const TArray<FName>& InIds) const;

	/// The ids in InIds that name no task.
	TArray<FName> GetUnknownTaskIds(const TArray<FName>& InIds) const { return InIds.FilterByPredicate([this](const FName& InId) { return !Tasks.Contains(InId); }); }

	/// The ids of the tasks the configuration defines but disables; they are never loaded.
	const TArray<FName>& GetDisabledTaskIds() const { return DisabledTaskIds; }
	void SetDisabledTaskIds(TArray<FName> InIds) { DisabledTaskIds = MoveTemp(InIds); }

	/// Whether the shelf could not be made current; headless then fails the tasks that need one instead of waiting.
	void SetShelfUnavailable(bool bInUnavailable) { bShelfUnavailable = bInUnavailable; }

	/// Whether the task applies to the changelist, by the rule queueing uses.
	bool IsTaskRelevantToCL(const FName& InId) const { const TSharedPtr<FValidatorBase>* Task = Tasks.Find(InId); return Task != nullptr && IsTaskRelevantToCL(*Task); }
	virtual void QueueTypes(const FString& TaskType) override;
	virtual void QueueByArea(const ETaskArea& InArea) override;
	virtual void InvalidateForChanges(ETaskArea InChangeType) override;
	virtual void CheckForLocalFileEdit() override;
	virtual void CheckForTagSkips() override;
	virtual void ToggleEnabled(const FName& InTaskId) override;

	virtual bool GetIsRunSuccessful(bool bWaitForOptionalCompletes = true) const override;
	virtual bool GetIsAnyTaskRunning() const override;
	virtual bool GetIsAnyTaskRunningOrQueued() const override;
	virtual bool AreTasksPendingQueue() const override;

	virtual const TWeakPtr<const FValidatorBase> GetTask(const FName& InId) const override;
	virtual const TArray<TWeakPtr<const FValidatorBase>>& GetTasks() const override;
	virtual const TArray<TWeakPtr<const FValidatorBase>> GetTasksOfType(const FString& TaskType) const override;

	virtual bool Tick(float InDeltaTime) override;
	virtual void ResetStates() override;

	virtual const TArray<FString> GetAddendums() const override;

	virtual void StopTasks(const FName& InValidatorId = FName(), bool InbAsFailed = false) override;
	virtual void StopTasksByArea(const ETaskArea& InArea) override;
	virtual void RefreshTasksApplicability() override;

	FOnTaskFinished OnTasksQueueFinished;
	FOnSingleTaskFinished OnSingleTaskFinished;
	/// Every task's OnLinkAdded.
	FOnValidatorLinkAdded OnTaskLinkAdded;
	FOnTaskRunStateChanged OnTasksRunResultUpdated;
protected:
	virtual bool QueueForExecution(const TSharedPtr<FValidatorBase>& InTask, bool InbForceRun) { TSet<FName> VisitedValidators; return QueueForExecution(InTask, InbForceRun, VisitedValidators); }
	virtual bool QueueForExecution(const TSharedPtr<FValidatorBase>& InTask, bool InbForceRun, TSet<FName>&);

	virtual void OnTaskFinishedCallback(const FValidatorBase& InValidator);
	virtual void PrintErrorSummary();
	virtual bool IsHeadless() const;

	virtual void InvalidateDependants(const TSharedPtr<FValidatorBase>& InTask);
	virtual bool IsTaskRelevantToCL(const TSharedPtr<FValidatorBase>& InTask) const { TSet<FName> Visited; return IsTaskRelevantToCL(InTask, Visited); }
	virtual bool IsTaskRelevantToCL(const TSharedPtr<FValidatorBase>& InTask, TSet<FName>& InOutVisited) const;

	TMap<FName, TSharedPtr<FValidatorBase>> Tasks;
	TArray<TWeakPtr<const FValidatorBase>> CachedTasksArray;
	TArray<FName> DisabledTaskIds;
	/// What QueueSelected last allowed to queue; empty until it is called.
	TSet<FName> QueueLimit;
	bool bShelfUnavailable = false;
	bool bLastTasksRunState;
	bool bLastRunningTasks;

	const FString TelemetryBaseId;
	uint64_t Execution = 1;
	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;

	FTSTicker::FDelegateHandle TickerHandle;
};

