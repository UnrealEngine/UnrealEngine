// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Object.h"

#include "SolarisCoroutineLibrary.generated.h"

/*
 * Internal BPVM library for handling tasks from script code
 */
UCLASS()
class USolarisCoroutineLibrary : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION() static UObject* TaskMake(UClass* Type, UObject* Caller, int64 CallerResumeState, int64 CallerCancelState);
	UFUNCTION() static void TaskComplete(UObject* Task);

	// Abort a suspended coroutine task and any subtasks. No-op when Task is null.
	UFUNCTION() static void TaskCancel(UObject* Task);

	// Get state from a coroutine task
	UFUNCTION() static int64 TaskGetState(UObject* Task);

	// Get the return value for a task
	UFUNCTION(CustomThunk) static void TaskGetReturnProperty(UObject* Task);
	DECLARE_FUNCTION(execTaskGetReturnProperty);
};
