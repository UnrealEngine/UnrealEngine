// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SceneGraph/SceneGraphAnalyticsManager.h"

#include "Containers/VersePath.h"
#include "Editor.h"
#include "EntityPrefab.h"
#include "LevelEntity.h"
#include "Misc/ConfigCacheIni.h"
#include "SceneGraph/SceneGraphAnalyticsUtils.h"
#include "SceneGraph/SceneGraphSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphAnalyticsManager)

DEFINE_LOG_CATEGORY(LogSceneGraphAnalyticsManagerSubsystem);

void FSceneGraphTelemetryStats::IncreaseTelemetryStat(const ESceneGraphTelemetryStat TelemetryStat, const uint8 NumberToIncrease)
{
	uint32 CurrentTelemetryStatCounter = 0;
	if (TelemetryStats.Contains(TelemetryStat))
	{
		CurrentTelemetryStatCounter = TelemetryStats[TelemetryStat];
	}
	
	// Overflow happened
	if (CurrentTelemetryStatCounter > CurrentTelemetryStatCounter + NumberToIncrease )
	{
		if (const UEnum* EnumPtr = StaticEnum<ESceneGraphTelemetryStat>())
		{
			const FString EnumName = EnumPtr->GetNameStringByValue(static_cast<int64>(TelemetryStat));
			UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Display, "%hs_%ls: Reached Maximum value. Please consider increasing the data size", __func__, *EnumName);	
		}
		CurrentTelemetryStatCounter = UINT32_MAX;
	}
	else
	{
		CurrentTelemetryStatCounter += NumberToIncrease;
	}

	TelemetryStats.Add(TelemetryStat, CurrentTelemetryStatCounter);
}

uint32 FSceneGraphTelemetryStats::GetTelemetryStat(const ESceneGraphTelemetryStat TelemetryStat) const
{
	if (const uint32* FoundTelemetryStat = TelemetryStats.Find(TelemetryStat))
	{
		return *FoundTelemetryStat;
	}
	
	return 0;
}

FSceneGraphAnalyticsVersePath::FSceneGraphAnalyticsVersePath(const FString& InVersePath, const FString& InEpicVersePath)
{
	VersePath = InVersePath;
	EpicVersePath = InEpicVersePath;
}

FSceneGraphObjectAnalyticsData::FSceneGraphObjectAnalyticsData(const FSceneGraphObjectAnalyticsData& InSceneGraphObjectData)
{
	SceneGraphVersePath = InSceneGraphObjectData.SceneGraphVersePath;
	ObjectUniqueId = InSceneGraphObjectData.ObjectUniqueId;
	HighestEpicClass = InSceneGraphObjectData.HighestEpicClass;
}

FSceneGraphAnalyticsEntityData::FSceneGraphAnalyticsEntityData(const FSceneGraphObjectAnalyticsData& InSceneGraphObjectData) : Super(InSceneGraphObjectData)
{
}

void FSceneGraphAnalyticsEntityData::AddComponent(const FSceneGraphObjectAnalyticsData& ComponentSceneGraphObjectData)
{
	if (Components.Contains(ComponentSceneGraphObjectData))
	{
		Components[ComponentSceneGraphObjectData].IncrementInstanceCount();
	}
	else
	{
		Components.Add(ComponentSceneGraphObjectData, FSceneGraphAnalyticsComponentData(ComponentSceneGraphObjectData));	
	}
}

void FSceneGraphAnalyticsEntityData::AddInnerEntity(const FSceneGraphObjectAnalyticsData& InInnerEntitySceneGraphObjectData)
{
	if (!InnerEntities.Contains(InInnerEntitySceneGraphObjectData))
	{
		InnerEntities.Add(InInnerEntitySceneGraphObjectData);
	}
}

void FSceneGraphAnalyticsInstancesData::IncreaseCounterInstance(bool bIsInScene)
{
	if (bIsInScene)
	{
		++InstancesInLevel;
	}
	else
	{
		++InstancesInContent;
	}
}

FSceneGraphAnalyticsComponentData::FSceneGraphAnalyticsComponentData(const FSceneGraphObjectAnalyticsData& InSceneGraphObjectData, uint32 InInstanceCount) : Super(InSceneGraphObjectData)
{
	InstanceCount = InInstanceCount;
}

void FSceneGraphAnalyticsComponentData::IncrementInstanceCount(uint32 NumberToIncrement)
{
	InstanceCount += NumberToIncrement;
}

void USceneGraphAnalyticsManagerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	SceneGraphSettings = GetDefault<USceneGraphSettings>();
}

void USceneGraphAnalyticsManagerSubsystem::Deinitialize()
{
	SceneGraphSettings = nullptr;
}

USceneGraphAnalyticsManagerSubsystem* USceneGraphAnalyticsManagerSubsystem::Get()
{
	if (GEditor)
	{
		return GEditor->GetEditorSubsystem<USceneGraphAnalyticsManagerSubsystem>();
	}
	
	return nullptr;
}

void USceneGraphAnalyticsManagerSubsystem::TryCountSceneGraphEntity(verse::entity* Entity)
{
	if (!Entity || !SceneGraphSettings)
	{
		return;
	}
	
	// not counting the level_entity
	if (Entity->IsA(verse::level_entity::StaticClass()))
	{
		return;
	}

	const UClass* EntityClass = Entity->GetClass();
	if (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EntityClass, SceneGraphSettings))
	{
		UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryCountSceneGraphEntity: %ls skipped", *SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity));
		return;
	}
	
	const bool bIsEpicOwned = SceneGraphAnalyticsUtils::IsSceneGraphClassDomainOnAllowedList(EntityClass, SceneGraphSettings);
	const bool bIsEntityInScene = SceneGraphAnalyticsUtils::IsEntityInScene(Entity);
	
	// Don't want to count SKEL/Default objects
	if (!bIsEntityInScene && !SceneGraphAnalyticsUtils::IsEntityABlueprint(Entity))
	{
		return;
	}

	if (bIsEntityInScene && SceneGraphAnalyticsUtils::IsEntityADefaultEntity(Entity))
	{
		TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalRawPrefabInstancesInLevel);
	}
	else if (bIsEntityInScene)
	{
		if (bIsEpicOwned)
		{
			TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalEpicPrefabInstancesInLevel);
		}
		else
		{
			TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalCustomPrefabInstancesInLevel);
		}
	}
	else
	{
		if (SceneGraphAnalyticsUtils::IsEntityABlueprint(Entity))
		{
			if (bIsEpicOwned)
			{
				TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalEpicPrefabsInContent);
			}
			else
			{
				TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalCustomPrefabsInContent);
			}	
		}
	}
	
	if (bIsEpicOwned)
	{
		const FString EpicEntityVersePath = SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity);
		if (FSceneGraphAnalyticsEntityInstancesData* FoundEntityInstanceData = EpicEntityInstances.Find(EpicEntityVersePath))
		{
			FoundEntityInstanceData->InstancesData.IncreaseCounterInstance(bIsEntityInScene);
		}
		else
		{
			FString EpicEntityParentVersePath;
			if (Entity->GetClass() == verse::entity::StaticClass())
			{
				EpicEntityParentVersePath = "Null";
			}
			else
			{
				// Search the first epic parent not skippable
				UClass* EpicEntityParent = Entity->GetClass();
				do
				{
					EpicEntityParent = SceneGraphAnalyticsUtils::GetNearestEpicEntityParent(EpicEntityParent, SceneGraphSettings);	
				} while (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EpicEntityParent, SceneGraphSettings));
				
				if (!EpicEntityParent)
				{
					UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryCountSceneGraphEntity: %ls skipped", *SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity));
					return;
				}
				
				EpicEntityParentVersePath = EpicEntityParent->GetVersePath().ToString();
			}
			
			if (FSceneGraphAnalyticsEntityInstancesData* FoundEntityParentInstanceData = EpicEntityInstances.Find(EpicEntityParentVersePath))
			{
				FoundEntityParentInstanceData->InstancesData.IncreaseCounterInstance(bIsEntityInScene);
			}
			else
			{
				FSceneGraphAnalyticsEntityInstancesData SceneGraphAnalyticsEntityInstancesData = 
				FSceneGraphAnalyticsEntityInstancesData(EpicEntityVersePath, EpicEntityParentVersePath);
				SceneGraphAnalyticsEntityInstancesData.InstancesData.IncreaseCounterInstance(bIsEntityInScene);
				EpicEntityInstances.Add(EpicEntityVersePath, SceneGraphAnalyticsEntityInstancesData);
			}
		}
	}
	// Track user entities that derive from Epic classes
	else
	{
		// Search the first epic parent not skippable
		UClass* EpicEntityParent = Entity->GetClass();
		do
		{
			EpicEntityParent = SceneGraphAnalyticsUtils::GetNearestEpicEntityParent(EpicEntityParent, SceneGraphSettings);	
		} while (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EpicEntityParent, SceneGraphSettings));
		
		if (!EpicEntityParent)
		{
			UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryCountSceneGraphEntity: %ls skipped", *SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity));
			return;
		}
		
		FString EpicEntityParentVersePath = EpicEntityParent->GetVersePath().ToString();
		
		if (FSceneGraphAnalyticsEntityInstancesData* FoundEntityInstanceData = EpicEntityInstances.Find(EpicEntityParentVersePath))
		{
			FoundEntityInstanceData->InstancesData.IncreaseCounterInstance(bIsEntityInScene);
		}
		else
		{
			FString EpicEntityGrandParentVersePath;
			if (EpicEntityParent == verse::entity::StaticClass())
			{
				EpicEntityGrandParentVersePath = "Null";
			}
			else
			{
				// Search the first epic parent not skippable
				UClass* EpicEntityGrandParent = EpicEntityParent;
				do
				{
					EpicEntityGrandParent = SceneGraphAnalyticsUtils::GetNearestEpicEntityParent(EpicEntityGrandParent, SceneGraphSettings);	
				} while (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EpicEntityGrandParent, SceneGraphSettings));
				
				if (!EpicEntityGrandParent)
				{
					UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryCountSceneGraphEntity: %ls skipped", *SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity));
					return;
				}
		
				EpicEntityGrandParentVersePath = EpicEntityGrandParent->GetVersePath().ToString();
			}
			
			FSceneGraphAnalyticsEntityInstancesData Data(EpicEntityParentVersePath, EpicEntityGrandParentVersePath);
			Data.InstancesData.IncreaseCounterInstance(bIsEntityInScene);
			EpicEntityInstances.Add(EpicEntityParentVersePath, Data);
		}
	}
}

void USceneGraphAnalyticsManagerSubsystem::TryCountSceneGraphComponent(verse::component* Component)
{
	if (!Component || !SceneGraphSettings)
	{
		return;
	}

	const UClass* ComponentClass = Component->GetClass();
	if (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphComponent(ComponentClass, SceneGraphSettings))
	{
		UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryCountSceneGraphComponent: %ls skipped", *SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Component));
		return;
	}
	
	const bool bIsEpicOwned = SceneGraphAnalyticsUtils::IsSceneGraphClassDomainOnAllowedList(ComponentClass, SceneGraphSettings);
	const bool bIsComponentInScene = SceneGraphAnalyticsUtils::IsComponentInScene(Component);
	if (bIsComponentInScene)
	{
		if (bIsEpicOwned)
		{
			TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalEpicComponentsInstancesInLevel);
		}
		else
		{
			TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalCustomComponentsInstancesInLevel);
		}
	}
	else
	{
		if (bIsEpicOwned)
		{
			TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalEpicComponentsInContent);
		}
		else
		{
			TelemetryStats.IncreaseTelemetryStat(ESceneGraphTelemetryStat::TotalCustomComponentsInContent);
		}
	}
	
	FString ComponentVersePath;
	if (bIsEpicOwned)
	{
		ComponentVersePath = SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Component);
	}
	else if (UClass* HighestEpicParent = SceneGraphAnalyticsUtils::GetNearestEpicComponentParent(Component, SceneGraphSettings))
	{
		if (!SceneGraphAnalyticsUtils::ShouldSkipSceneGraphComponent(HighestEpicParent, SceneGraphSettings))
		{
			UE::Core::FVersePath VersePath = HighestEpicParent->GetVersePath();
			ComponentVersePath = VersePath.ToString();	
		}
	}

	if (!ComponentVersePath.IsEmpty())
	{
		if (FSceneGraphAnalyticsInstancesData* FoundComponentsInstancesData = EpicComponentInstances.Find(ComponentVersePath))
		{
			FoundComponentsInstancesData->IncreaseCounterInstance(bIsComponentInScene);
		}
		else
		{
			FSceneGraphAnalyticsInstancesData SceneGraphAnalyticsComponentsInstancesData = FSceneGraphAnalyticsInstancesData(ComponentVersePath);
			SceneGraphAnalyticsComponentsInstancesData.IncreaseCounterInstance(bIsComponentInScene);
			EpicComponentInstances.Add(ComponentVersePath, SceneGraphAnalyticsComponentsInstancesData);
		}
	}
}

void USceneGraphAnalyticsManagerSubsystem::TryAddSceneGraphEntity(verse::entity* Entity)
{
	// Don't process the level entity
	if (Entity->IsA(verse::level_entity::StaticClass()))
	{
		return;
	}

	if (SceneGraphAnalyticsUtils::IsEntityInScene(Entity))
	{
		TryAddLevelSceneGraphEntity(Entity);
	}
	else
	{
		TryAddContentSceneGraphEntity(Entity);
	}
}

void USceneGraphAnalyticsManagerSubsystem::TryAddLevelSceneGraphEntity(verse::entity* Entity)
{
	// Process entities which are blueprints or top level entities which were created directly on the level.
	if (SceneGraphAnalyticsUtils::IsEntityABlueprint(Entity) || 
	   (SceneGraphAnalyticsUtils::IsTopLevelEntity(Entity) && SceneGraphAnalyticsUtils::IsEntityADefaultEntity(Entity)))
	{
		UClass* EntityClass = Entity->GetClass();
		if (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EntityClass, SceneGraphSettings))
		{
			UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryAddLevelSceneGraphEntity: %ls skipped", *EntityClass->GetName());
			return;
		}
		
		FSceneGraphObjectAnalyticsData SceneGraphObjectData;
		GenerateSceneGraphObjectData(Entity, SceneGraphObjectData);
		if (!LevelEntities.Contains(SceneGraphObjectData))
		{
			FSceneGraphAnalyticsEntityData EntityDataRef(SceneGraphObjectData);
			UpdateAnalyticsEntityData(EntityDataRef, Entity);
			LevelEntities.Add(SceneGraphObjectData, EntityDataRef);
		}
	}
}

void USceneGraphAnalyticsManagerSubsystem::TryAddContentSceneGraphEntity(verse::entity* Entity)
{
	// Don't process if the entity is not a blueprint
	if (!SceneGraphAnalyticsUtils::IsEntityABlueprint(Entity))
	{
		return;
	}

	if (SceneGraphAnalyticsUtils::IsTopLevelEntity(Entity))
	{
		UClass* EntityClass = Entity->GetClass();
		if (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EntityClass, SceneGraphSettings))
		{
			UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryAddContentSceneGraphEntity: %ls skipped", *EntityClass->GetName());
			return;
		}

		FSceneGraphObjectAnalyticsData SceneGraphObjectData;
		GenerateSceneGraphObjectData(Entity, SceneGraphObjectData);
		if (!ContentEntities.Contains(SceneGraphObjectData))
		{
			FSceneGraphAnalyticsEntityData EntityDataRef(SceneGraphObjectData);
			UpdateAnalyticsEntityData(EntityDataRef, Entity);
			ContentEntities.Add(SceneGraphObjectData, EntityDataRef);
		}
	}
}

void USceneGraphAnalyticsManagerSubsystem::GenerateSceneGraphObjectData(verse::entity* Entity, FSceneGraphObjectAnalyticsData& SceneGraphObjectData) const
{
	SceneGraphObjectData.ObjectUniqueId = FString::FromInt(Entity->GetUniqueID());

	UClass* EntityClass = Entity->GetClass();
	if (SceneGraphAnalyticsUtils::IsSceneGraphClassDomainOnAllowedList(EntityClass, SceneGraphSettings) && !SceneGraphAnalyticsUtils::IsEntityADefaultEntity(Entity))
	{
		SceneGraphObjectData.SceneGraphVersePath.EpicVersePath = SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity);
	}
	else
	{
		SceneGraphObjectData.SceneGraphVersePath.VersePath = SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Entity);
		if (UClass* HighestClass = SceneGraphAnalyticsUtils::GetNearestEpicEntityParent(Entity, SceneGraphSettings))
		{
			SceneGraphObjectData.HighestEpicClass = HighestClass->GetName();
		}
	}
}

void USceneGraphAnalyticsManagerSubsystem::GenerateSceneGraphObjectData(verse::component* Component, FSceneGraphObjectAnalyticsData& SceneGraphObjectData) const
{
	UClass* ComponentClass = Component->GetClass();
	if (SceneGraphAnalyticsUtils::IsSceneGraphClassDomainOnAllowedList(ComponentClass, SceneGraphSettings))
	{
		SceneGraphObjectData.SceneGraphVersePath.EpicVersePath = SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Component);
	}
	else
	{
		SceneGraphObjectData.SceneGraphVersePath.VersePath = SceneGraphAnalyticsUtils::GetVersePathForTelemetry(Component);
		if (UClass* HighestClass = SceneGraphAnalyticsUtils::GetNearestEpicComponentParent(Component, SceneGraphSettings))
		{
			SceneGraphObjectData.HighestEpicClass = HighestClass->GetName();
		}
	}
}

void USceneGraphAnalyticsManagerSubsystem::UpdateAnalyticsEntityData(FSceneGraphAnalyticsEntityData& EntityData, verse::entity* Entity)
{
	// Don't process inner blueprints
	if (TryAddInnerEntity(EntityData, Entity))
	{
		return;
	}

	FForEachEntityComponentHelper::ForEachComponent(Entity, [this, &EntityData](verse::component* OwnedComponent)
	{
		return TryAddSceneGraphComponent(EntityData, OwnedComponent) == EIteration::Continue;
	});
	
	FForEachEntityHelper::ForEachEntity(Entity, [this, &EntityData](verse::entity* OwnedEntity)
	{
		UpdateAnalyticsEntityData(EntityData, OwnedEntity);
		return true;
	});
}

EIteration USceneGraphAnalyticsManagerSubsystem::TryAddSceneGraphComponent(FSceneGraphAnalyticsEntityData& EntityData, verse::component* Component)
{
	UClass* ComponentClass = Component->GetClass();
	if (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphComponent(ComponentClass, SceneGraphSettings))
    {
    	UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryAddSceneGraphComponent: %ls skipped", *ComponentClass->GetName());
    	return EIteration::Continue;
    }
	
	FSceneGraphObjectAnalyticsData SceneGraphObjectData;
	GenerateSceneGraphObjectData(Component, SceneGraphObjectData);
	EntityData.AddComponent(SceneGraphObjectData);
	return EIteration::Continue;
}

bool USceneGraphAnalyticsManagerSubsystem::TryAddInnerEntity(FSceneGraphAnalyticsEntityData& EntityData, verse::entity* Entity)
{
	FSceneGraphObjectAnalyticsData SceneGraphObjectData;
	GenerateSceneGraphObjectData(Entity, SceneGraphObjectData);
	
	// We don't include the same entity as inner entity
	if (EntityData == SceneGraphObjectData)
	{
		return false;
	}

	// we only include entities which are blueprintables
	if (!SceneGraphAnalyticsUtils::IsEntityABlueprint(Entity))
	{
		return false;
	}

	// Don't process if it's the top level entity. Only works on scene entities because the content worker ones does not have filled
	// the parenting fields.
	if (SceneGraphAnalyticsUtils::IsEntityInScene(Entity) && SceneGraphAnalyticsUtils::IsTopLevelEntity(Entity))
	{
		return false;
	}
	
	UClass* EntityClass = Entity->GetClass();
	if (SceneGraphAnalyticsUtils::ShouldSkipSceneGraphEntity(EntityClass, SceneGraphSettings))
	{
		UE_LOGF(LogSceneGraphAnalyticsManagerSubsystem, Verbose, "TryAddLevelSceneGraphEntity: %ls skipped", *EntityClass->GetName());
		return false;
	}
	
	EntityData.AddInnerEntity(SceneGraphObjectData);
	return true;
}

const TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsEntityData>& USceneGraphAnalyticsManagerSubsystem::GetLevelEntities() const
{
	return LevelEntities;
}

const TMap<FSceneGraphObjectAnalyticsData, FSceneGraphAnalyticsEntityData>& USceneGraphAnalyticsManagerSubsystem::GetContentEntities() const
{
	return ContentEntities;
}

const TMap<FString, FSceneGraphAnalyticsEntityInstancesData>& USceneGraphAnalyticsManagerSubsystem::GetEpicEntityInstances() const
{
	return EpicEntityInstances;
}

const TMap<FString, FSceneGraphAnalyticsInstancesData>& USceneGraphAnalyticsManagerSubsystem::GetEpicComponentInstances() const
{
	return EpicComponentInstances;
}

void USceneGraphAnalyticsManagerSubsystem::ClearSceneGraphAnalytics()
{
	LevelEntities.Empty();
	ContentEntities.Empty();
}

const FSceneGraphTelemetryStats& USceneGraphAnalyticsManagerSubsystem::GetTelemetryStats() const
{
	return TelemetryStats;
}

