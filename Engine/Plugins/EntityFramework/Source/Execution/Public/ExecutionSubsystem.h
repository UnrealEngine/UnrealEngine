// Copyright Epic Games, Inc. All Rights Reserved.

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
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection);
	UE_API virtual void Deinitialize();
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//	

	FExecutionManager& GetManager()
	{
		check(Manager);
		return *Manager;
	}

	FExecutionManager* TryGetManager()
	{
		return Manager;
	}
	
	static UExecutionSubsystem* Get()
	{
		// @todo-ec : strong smell of "no I don't want to pay for this everytime I get the manager"
		if (!GEngine)
			return nullptr;

		return GEngine->GetEngineSubsystem<UExecutionSubsystem>();
	}

	UE_API void Override(FExecutionManager& InOverrideManager);
	UE_API void Reset();

private:
		
	FExecutionManager* Manager = nullptr;
	FExecutionManager* SystemManager = nullptr;

	FDelegateHandle ExecuteHandle;
};

#undef UE_API
