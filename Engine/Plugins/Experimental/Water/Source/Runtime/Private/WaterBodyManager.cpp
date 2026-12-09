// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterBodyManager.h"
#include "WaterBodyComponent.h"
#include "WaterInputsSubsystem.h"
#include "WaterModule.h"
#include "WaterSubsystem.h"
#include "WaterViewExtension.h"
#include "Engine/Level.h"
#include "Engine/World.h"

void FWaterBodyManager::Initialize(UWorld* World)
{
	if (World != nullptr)
	{
		WaterViewExtension = FSceneViewExtensions::NewExtension<FWaterViewExtension>(World);
		WaterViewExtension->Initialize();
	}
}

void FWaterBodyManager::Deinitialize()
{
	WaterViewExtension->Deinitialize();
	WaterViewExtension.Reset();
}

int32 FWaterBodyManager::AddWaterBodyComponent(UWaterBodyComponent* InWaterBodyComponent)
{
	return AddWaterBody(InWaterBodyComponent);
}

void FWaterBodyManager::RemoveWaterBodyComponent(UWaterBodyComponent* InWaterBodyComponent)
{
	RemoveWaterBody(InWaterBodyComponent);
}

int32 FWaterBodyManager::AddWaterBody(IWaterBodyInterface* InWaterBody)
{
	check(InWaterBody != nullptr);
	check(Cast<UObject>(InWaterBody) != nullptr);

	RequestWaveDataRebuild();
	int32 LowestFreeIndex = 0;
	const int32 WaterIndex = WaterBodies.EmplaceAtLowestFreeIndex(LowestFreeIndex, InWaterBody);

	if (UWaterInputsSubsystem* InputsSubsystem = UWorld::GetSubsystem<UWaterInputsSubsystem>(CastChecked<UObject>(InWaterBody)->GetWorld()))
	{
		InputsSubsystem->DirtyRenderState();
	}

	UE_LOGF(LogWater, Verbose, "WaterBodyManager: Added water body (%ls) at index %d.", *InWaterBody->GetWaterBodyDebugName(), WaterIndex);
	OnWaterBodyAdded.Broadcast(InWaterBody);

	return WaterIndex;
}

void FWaterBodyManager::RemoveWaterBody(IWaterBodyInterface* InWaterBody)
{
	check(InWaterBody != nullptr);

	RequestWaveDataRebuild();
	const int32 WaterIndex = InWaterBody->GetWaterBodyIndex();
	if (WaterBodies.IsValidIndex(WaterIndex))
	{
		WaterBodies.RemoveAt(WaterIndex);
	}

	if (UWaterInputsSubsystem* InputsSubsystem = UWorld::GetSubsystem<UWaterInputsSubsystem>(CastChecked<UObject>(InWaterBody)->GetWorld()))
	{
		InputsSubsystem->DirtyRenderState();
	}

	UE_LOGF(LogWater, Verbose, "WaterBodyManager: Removed water body (%ls) from index %d.", *InWaterBody->GetWaterBodyDebugName(), WaterIndex);
	OnWaterBodyRemoved.Broadcast(InWaterBody);
}

int32 FWaterBodyManager::AddWaterZone(IWaterZoneInterface* InWaterZone)
{
	check(InWaterZone != nullptr);
	UObject* ZoneObject = Cast<UObject>(InWaterZone);
	check(ZoneObject != nullptr);

	int32 LowestFreeIndex = 0;
	int32 WaterZoneIndex = WaterZones.EmplaceAtLowestFreeIndex(LowestFreeIndex, InWaterZone);

	UE_LOGF(LogWater, Verbose, "WaterBodyManager: Added water zone (%ls) at index %d.", *GetNameSafe(ZoneObject), WaterZoneIndex);

	if (WaterViewExtension)
	{
		WaterViewExtension->AddWaterZone(InWaterZone);
	}

	RequestGPUDataRebuild();

	return WaterZoneIndex;
}

void FWaterBodyManager::RemoveWaterZone(IWaterZoneInterface* InWaterZone)
{
	check(InWaterZone != nullptr);

	if (WaterViewExtension)
	{
		WaterViewExtension->RemoveWaterZone(InWaterZone);
	}

	const int32 ZoneIndex = InWaterZone->GetWaterZoneIndex();
	if (WaterZones.IsValidIndex(ZoneIndex))
	{
		WaterZones.RemoveAt(ZoneIndex);
	}

	UE_LOGF(LogWater, Verbose, "WaterBodyManager: Removed water zone (%ls) from index %d.", *GetNameSafe(Cast<UObject>(InWaterZone)), ZoneIndex);

	RequestGPUDataRebuild();
}

void FWaterBodyManager::RequestGPUDataRebuild()
{
	if (WaterViewExtension)
	{
		WaterViewExtension->MarkGPUDataDirty();
	}
}

void FWaterBodyManager::RequestWaveDataRebuild()
{
	RequestGPUDataRebuild();

	// Recompute the maximum of all MaxWaveHeight : 
	GlobalMaxWaveHeight = 0.0f;
	ForEachWaterBody([this](IWaterBodyInterface* WaterBody)
	{
		GlobalMaxWaveHeight = FMath::Max(GlobalMaxWaveHeight, WaterBody->GetMaxWaveHeight());
		return true;
	});
}

static bool IsWaterBodyInActiveLevelCollection(const IWaterBodyInterface* WaterBody)
{
	if (const ULevel* Level = CastChecked<UObject>(WaterBody)->GetTypedOuter<ULevel>())
	{
		// Match the level visibility rules used by TActorIterator.
		const bool bIsWorldUninitialized = Level->OwningWorld && !Level->OwningWorld->IsInitialized();
		const bool bIsLevelVisibleOrAssociating = bIsWorldUninitialized
			|| (Level->bIsVisible && !Level->bIsBeingRemoved)
			|| Level->bIsAssociatingLevel
			|| Level->bIsDisassociatingLevel;

		if (!bIsLevelVisibleOrAssociating)
		{
			return false;
		}

		const FLevelCollection* ActiveCollection = Level->OwningWorld ? Level->OwningWorld->GetActiveLevelCollection() : nullptr;
		const FLevelCollection* BodyCollection = Level->GetCachedLevelCollection();
		if (ActiveCollection && BodyCollection && BodyCollection != ActiveCollection && BodyCollection->GetType() != ELevelCollectionType::StaticLevels)
		{
			return false;
		}
	}

	return true;
}

void FWaterBodyManager::ForEachWaterBody(TFunctionRef<bool(IWaterBodyInterface*)> Pred, bool bOnlyActiveLevelCollection) const
{
	for (const TWeakInterfacePtr<IWaterBodyInterface>& WaterBodyPtr : WaterBodies)
	{
		if (IWaterBodyInterface* WaterBody = WaterBodyPtr.Get())
		{
			if (bOnlyActiveLevelCollection && !IsWaterBodyInActiveLevelCollection(WaterBody))
			{
				continue;
			}

			if (!Pred(WaterBody))
			{
				return;
			}
		}
	}
}

void FWaterBodyManager::ForEachWaterBody(const UWorld* World, TFunctionRef<bool(IWaterBodyInterface*)> Pred, bool bOnlyActiveLevelCollection)
{
	if (FWaterBodyManager* Manager = UWaterSubsystem::GetWaterBodyManager(World))
	{
		Manager->ForEachWaterBody(Pred, bOnlyActiveLevelCollection);
	}
}

void FWaterBodyManager::ForEachWaterBodyComponent(TFunctionRef<bool(UWaterBodyComponent*)> Pred) const
{
	ForEachWaterBody([&Pred](IWaterBodyInterface* WaterBody)
	{
		if (UWaterBodyComponent* WaterBodyComponent = Cast<UWaterBodyComponent>(WaterBody))
		{
			return Pred(WaterBodyComponent);
		}
		return true;
	});
}

void FWaterBodyManager::ForEachWaterBodyComponent(const UWorld* World, TFunctionRef<bool(UWaterBodyComponent*)> Pred)
{
	if (FWaterBodyManager* Manager = UWaterSubsystem::GetWaterBodyManager(World))
	{
		Manager->ForEachWaterBodyComponent(Pred);
	}
}

void FWaterBodyManager::ForEachWaterZone(TFunctionRef<bool(IWaterZoneInterface*)> Pred) const
{
	for (const TWeakInterfacePtr<IWaterZoneInterface>& WaterZonePtr : WaterZones)
	{
		if (IWaterZoneInterface* WaterZone = WaterZonePtr.Get())
		{
			if (!Pred(WaterZone))
			{
				return;
			}
		}
	}
}

void FWaterBodyManager::ForEachWaterZone(const UWorld* World, TFunctionRef<bool(IWaterZoneInterface*)> Pred)
{
	if (FWaterBodyManager* Manager = UWaterSubsystem::GetWaterBodyManager(World))
	{
		Manager->ForEachWaterZone(Pred);
	}
}

void FWaterBodyManager::Shrink()
{
	WaterBodies.Shrink();
	WaterZones.Shrink();
}

