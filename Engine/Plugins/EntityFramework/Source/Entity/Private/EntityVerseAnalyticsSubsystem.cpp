// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityVerseAnalyticsSubsystem.h"

#include "TimerManager.h"
#include "Engine/Engine.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityVerseAnalyticsSubsystem)

UEntityVerseAnalyticsSubsystem* UEntityVerseAnalyticsSubsystem::Get(UWorld* World)
{
	return World ? World->GetSubsystem<UEntityVerseAnalyticsSubsystem>() : nullptr;
}

void UEntityVerseAnalyticsSubsystem::AddedArchetypeInstance(TMap<UObject*, int32> VerseEntityArchetypeCountMap)
{
	for (const TPair<UObject*, int32>& Entry : VerseEntityArchetypeCountMap)
	{
		CurrentEntityCount += Entry.Value;
		TotalEntityCount += Entry.Value;
		MaxEntityCount = FMath::Max(MaxEntityCount, CurrentEntityCount);
	
		//Only do prefab map tally updates for archetypes that are actually considered prefabs.
		if (Entry.Key && Entry.Key->HasAnyFlags(RF_ClassDefaultObject))
		{
			TSoftClassPtr<UObject> SoftClassPtr = Entry.Key->GetClass();
			
			if (!SoftClassPtr.IsNull())
			{
				VerseEntityPrefabCountMap.FindOrAdd(SoftClassPtr) += Entry.Value;
			}
		}
	}
}

void UEntityVerseAnalyticsSubsystem::RemovedArchetypeInstance(TMap<UObject*, int32> VerseEntityArchetypeCountMap)
{
	for (const TPair<UObject*, int32>& Entry : VerseEntityArchetypeCountMap)
	{
		CurrentEntityCount = FMath::Max(CurrentEntityCount - Entry.Value, 0);
		
		//Only do prefab map tally updates for archetypes that are actually considered prefabs.
		if (Entry.Key && Entry.Key->HasAnyFlags(RF_ClassDefaultObject))
		{
			TSoftClassPtr<UObject> SoftClassPtr = Entry.Key->GetClass();
		
			if (int32* Count = !SoftClassPtr.IsNull() ? VerseEntityPrefabCountMap.Find(SoftClassPtr) : nullptr)
			{
				*Count -= Entry.Value;
			
				if (*Count <= 0)
				{
					VerseEntityPrefabCountMap.Remove(SoftClassPtr);
				}
			}
		}
	}
	
	if (CrashContextUpdateHandle.IsValid())
	{
		return;
	}
	
	GetWorld()->GetTimerManager().SetTimer(CrashContextUpdateHandle, this, &UEntityVerseAnalyticsSubsystem::UpdateCrashContext, 1.f, false);
}

void UEntityVerseAnalyticsSubsystem::UpdateCrashContext()
{
	CrashContextUpdateHandle.Invalidate();
	FGenericCrashContext::SetGameData(TEXT("SceneGraph_CurrentEntityCount"), TTypeToString<int32>::ToString(CurrentEntityCount));
	FGenericCrashContext::SetGameData(TEXT("SceneGraph_TotalEntityCount"), TTypeToString<int32>::ToString(TotalEntityCount));
	FGenericCrashContext::SetGameData(TEXT("SceneGraph_MaxEntityCount"), TTypeToString<int32>::ToString(MaxEntityCount));
}
