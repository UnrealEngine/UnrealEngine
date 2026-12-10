// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FValidatorBase;
enum class ETaskArea : uint8;

/// The validator task graph. Registered by name - more than one FTasksService exists.
/// Delegates stay on the concrete class; they are members, not part of this contract.
class ITasksService : public ISubmitToolService
{
public:
	virtual ~ITasksService() = default;

	virtual void InitializeTasks(const TArray<TSharedRef<FValidatorBase>>& InTasks) = 0;

	virtual bool QueueAll() = 0;
	/// Whether the task belongs to the current run: every task, unless a selection limits the run to it and its dependencies.
	virtual bool IsInRun(const FName& InId) const = 0;
	virtual void QueueSingle(const FName& InId, bool InbForceRun) = 0;
	virtual void QueueTypes(const FString& TaskType) = 0;
	virtual void QueueByArea(const ETaskArea& InArea) = 0;
	virtual void InvalidateForChanges(ETaskArea InChangeType) = 0;
	virtual void CheckForLocalFileEdit() = 0;
	virtual void CheckForTagSkips() = 0;
	virtual void ToggleEnabled(const FName& InTaskId) = 0;

	virtual bool GetIsRunSuccessful(bool bWaitForOptionalCompletes = true) const = 0;
	/** Only tasks in the Running state count; see GetIsAnyTaskRunningOrQueued() to include queued ones. */
	virtual bool GetIsAnyTaskRunning() const = 0;
	virtual bool GetIsAnyTaskRunningOrQueued() const = 0;
	virtual bool AreTasksPendingQueue() const = 0;

	virtual const TWeakPtr<const FValidatorBase> GetTask(const FName& InId) const = 0;
	virtual const TArray<TWeakPtr<const FValidatorBase>>& GetTasks() const = 0;
	virtual const TArray<TWeakPtr<const FValidatorBase>> GetTasksOfType(const FString& TaskType) const = 0;

	virtual bool Tick(float InDeltaTime) = 0;
	virtual void ResetStates() = 0;

	virtual const TArray<FString> GetAddendums() const = 0;

	virtual void StopTasks(const FName& InValidatorId = FName(), bool InbAsFailed = false) = 0;
	virtual void StopTasksByArea(const ETaskArea& InArea) = 0;
	virtual void RefreshTasksApplicability() = 0;
};
