// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Engine.h"
#include "Subsystems/EngineSubsystem.h"

#include "ExecutionSubsystem.generated.h"

#define UE_API EXECUTION_API

class FExecutionManager;

/** The manager subsystem for the new execution manager */
UCLASS(MinimalAPI)
class UExecutionSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:

	UE_API UExecutionSubsystem();
	UE_API ~UExecutionSubsystem();
	
	// USubsystem Interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//	

	FExecutionManager& GetManager()
	{
		check(ActiveManager);
		return *ActiveManager;
	}

	FExecutionManager* TryGetManager()
	{
		return ActiveManager;
	}
	
	UE_API static UExecutionSubsystem* Get();

	UE_API void Override(FExecutionManager& InOverrideManager);
	UE_API void Reset();

private:
	friend class FExecutionManager;

	// Currently active execution manager used for static FExecutionManager::Get()
	UE_API static FExecutionManager* ActiveManager;

	// Execution manager created at startup and owned by the subsystem
	FExecutionManager* SystemManager = nullptr;

	FDelegateHandle ExecuteHandle;
	bool bBoundOnPostSamplingInput = false;
};

#undef UE_API
