// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "FastGeoWeakElement.h"
#include "FastGeoWorldSubsystem.generated.h"

class FFastGeoPrimitiveComponent;
class ULevelStreaming;
class ULevel;
class IWorldPartitionHLODObject;
enum class ELevelStreamingState : uint8;

UCLASS()
class FASTGEOSTREAMING_API UFastGeoWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

	UFastGeoWorldSubsystem();
	~UFastGeoWorldSubsystem();

public:
	//~Begin USubsystem interface
	virtual void Deinitialize() override;
	//~End USubsystem interface

	//~ Begin UWorldSubsystem interface.
	virtual void PostInitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End UWorldSubsystem interface.

	//~ Begin UTickableWorldSubsystem interface
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End UTickableWorldSubsystem interface

	void AddToComponentsPendingRecreate(FFastGeoPrimitiveComponent* InComponentPendingRecreate);
	void RemoveFromComponentsPendingRecreate(FFastGeoPrimitiveComponent* InComponentPendingRecreate);
	void ProcessPendingRecreate();

	static bool IsEnableDebugView();

	bool IsWaitingForCompletion() const;

private:
	void OnUpdateLevelStreaming();
	void OnLevelStreamingStateChanged(UWorld* World, const ULevelStreaming* StreamingLevel, ULevel* LevelIfLoaded, ELevelStreamingState PrevState, ELevelStreamingState NewState);
	void OnLevelStartedAddToWorld(UWorld* World, const ULevelStreaming* StreamingLevel, ULevel* Level);
	void OnLevelStartedRemoveFromWorld(UWorld* World, const ULevelStreaming* StreamingLevel, ULevel* Level);
	void OnLevelComponentsUpdated(UWorld* World, ULevel* Level);
	void OnLevelComponentsCleared(UWorld* World, ULevel* Level);
	void OnAddLevelToWorldExtension(ULevel* Level, const bool bWaitForCompletion, bool& bOutHasCompleted);
	void OnRemoveLevelFromWorldExtension(ULevel* Level, const bool bWaitForCompletion, bool& bOutHasCompleted);
#if DO_CHECK
	void OnLevelAddedToWorld(ULevel* Level, UWorld* World);
	void OnLevelRemovedFromWorld(ULevel* Level, UWorld* World);
	void CheckNoPendingTasks(ULevel* Level, UWorld* World);
#endif

	void ForEachHLODObjectInCell(const UWorldPartitionRuntimeCell*, TFunction<void(IWorldPartitionHLODObject*)>);

	void RequestAsyncRenderStateTasksBudget_Concurrent(float& OutAvailableTimeBudgetMS, int32& OutAvaiableComponentsBudget, int32& OutTimeEpoch);
	void CommitAsyncRenderStateTasksBudget_Concurrent(float InUsedTimeBudgetMS, int32& InUsedComponentsBudget, int32 TimeEpoch);

	FDelegateHandle Handle_OnLevelStreamingStateChanged;
	FDelegateHandle Handle_OnLevelBeginAddToWorld;
	FDelegateHandle Handle_OnLevelBeginRemoveFromWorld;
	FDelegateHandle Handle_OnForEachHLODObjectInCell;

	TArray<FWeakFastGeoComponent> ComponentsPendingRecreate;
	static bool bEnableDebugView;

	FRWLock Lock;
	int32 TimeEpoch = 0;
	float UsedAsyncRenderStateTasksTimeBudgetMS = 0;
	int32 UsedNumComponentsToProcessBudget = 0;
	bool bWaitingForCompletion = false;

	friend class UFastGeoContainer;
};
