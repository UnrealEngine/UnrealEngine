// Copyright Epic Games, Inc. All Rights Reserved.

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

class FTasksService : public ITasksService
{
public:
	FTasksService(const TMap<FString, FString>& Tasks, const FString& InTelemetryCustomEvent, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	virtual ~FTasksService();

	virtual void InitializeTasks(const TArray<TSharedRef<FValidatorBase>>& InTasks) override;

	virtual bool QueueAll() override;
	virtual void QueueSingle(const FName& InId, bool InbForceRun) override;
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
	bool bLastTasksRunState;
	bool bLastRunningTasks;

	const FString TelemetryBaseId;
	uint64_t Execution = 1;
	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;

	FTSTicker::FDelegateHandle TickerHandle;
};

