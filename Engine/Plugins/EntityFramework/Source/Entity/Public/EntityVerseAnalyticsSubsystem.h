// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EntityVerseAnalyticsSubsystem.generated.h"

class UWorld;

/**
* The Verse World Subsystem keeps track of coroutines etc.
*/
UCLASS(MinimalAPI)
class UEntityVerseAnalyticsSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static ENTITY_API UEntityVerseAnalyticsSubsystem* Get(UWorld* World);
	
	void AddedArchetypeInstance(TMap<UObject*, int32> VerseEntityArchetypeCountMap);
	void RemovedArchetypeInstance(TMap<UObject*, int32> VerseEntityArchetypeCountMap);
	
	UFUNCTION()
	void UpdateCrashContext();
	
protected:
	UPROPERTY(Transient)
	TMap<TSoftClassPtr<UObject>, int32> VerseEntityPrefabCountMap = {};
	
	//Current count of concurrent entities.
	UPROPERTY(Transient)
	int32 CurrentEntityCount = 0;
	//Total count of entities that have been created.
	UPROPERTY(Transient)
	int32 TotalEntityCount = 0;
	//Highest count of concurrent entities.
	UPROPERTY(Transient)
	int32 MaxEntityCount = 0;

	UPROPERTY(Transient)
	FTimerHandle CrashContextUpdateHandle = {};
};