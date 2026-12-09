// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChangeTracking/PCGChangeTrackingRegistry.h"

#include "Algo/AnyOf.h"
#include "UObject/Class.h"

#if WITH_EDITOR

void FPCGChangeTrackingRegistry::RegisterTrackerFactory(FName InName, FPCGCreateTrackerInstance InTrackerFactory)
{
	check(!TrackerFactories.Contains(InName));
	TrackerFactories.Add(InName, MoveTemp(InTrackerFactory));
}

void FPCGChangeTrackingRegistry::UnregisterTrackerFactory(FName InName)
{
	TrackerFactories.Remove(InName);
}

TArray<TUniquePtr<IPCGChangeTracker>> FPCGChangeTrackingRegistry::CreateChangeTrackers(FPCGTrackingManager* InManager) const
{
	TArray<TUniquePtr<IPCGChangeTracker>> ChangeTrackers;

	for (const auto& KeyValuePair : TrackerFactories)
	{
		ChangeTrackers.Add(KeyValuePair.Value.Execute(InManager));
	}

	return ChangeTrackers;
}

void FPCGChangeTrackingRegistry::RegisterHandlerFactory(FName InName, FPCGCreateHandlerInstance InHandlerFactory)
{
	check(!HandlerFactories.Contains(InName));
	HandlerFactories.Add(InName, MoveTemp(InHandlerFactory));
}

void FPCGChangeTrackingRegistry::UnregisterHandlerFactory(FName InName)
{
	HandlerFactories.Remove(InName);
}

TArray<TUniquePtr<IPCGChangeHandler>> FPCGChangeTrackingRegistry::CreateChangeHandlers(FPCGTrackingManager* InManager) const
{
	TArray<TUniquePtr<IPCGChangeHandler>> ChangeHandlers;

	for (const auto& KeyValuePair : HandlerFactories)
	{
		ChangeHandlers.Add(KeyValuePair.Value.Execute(InManager));
	}

	return ChangeHandlers;
}

void FPCGChangeTrackingRegistry::RegisterTerrainClass(UClass* InTerrainClass, int32 InShowFlagIndex)
{
	check(InTerrainClass && !TerrainClasses.Contains(InTerrainClass));
	TerrainClasses.Add(InTerrainClass, InShowFlagIndex);
}

void FPCGChangeTrackingRegistry::UnregisterTerrainClass(UClass* InTerrainClass)
{
	TerrainClasses.Remove(InTerrainClass);
}

bool FPCGChangeTrackingRegistry::IsTerrainClass(const UClass* InClass) const
{
	return InClass && Algo::AnyOf(TerrainClasses, [InClass](const TPair<const UClass*, int32>& TerrainClass) { return InClass->IsChildOf(TerrainClass.Key); });
}

int32 FPCGChangeTrackingRegistry::GetTerrainShowFlagIndex(const UClass* InClass) const
{
	if (InClass)
	{
		for (const TPair<const UClass*, int32>& TerrainClass : TerrainClasses)
		{
			if (InClass->IsChildOf(TerrainClass.Key))
			{
				return TerrainClass.Value;
			}
		}
	}

	return INDEX_NONE;
}

#endif // WITH_EDITOR

TArray<IPCGGraphExecutionSource*> FPCGChangeTrackingRegistry::GetExecutionSourcesFromSelectionKey(const FPCGGetExecutionSourcesFromSelectionKeyParams& InParams) const
{
	const UObject* SelectedObject = InParams.SelectionKey.GetObjectFromPath();
	if (SelectedObject)
	{
		UClass* ObjectClass = SelectedObject->GetClass();
		while (ObjectClass)
		{
			if (const FPCGGetExecutionSourcesFromSelectionKey* Found = GetExecutionSourcesFromSelectionKeyEntries.Find(ObjectClass))
			{
				if (ensure(Found->IsBound()))
				{
					return Found->Execute(InParams);
				}
			}

			ObjectClass = ObjectClass->GetSuperClass();
		}
	}

	return {};
}

void FPCGChangeTrackingRegistry::RegisterGetExecutionSourcesFromSelectionKey(UClass* InSelectedObjectClass, FPCGGetExecutionSourcesFromSelectionKey InGetExecutionSourcesFromKey)
{
	check(!GetExecutionSourcesFromSelectionKeyEntries.Contains(InSelectedObjectClass));
	GetExecutionSourcesFromSelectionKeyEntries.Add(InSelectedObjectClass, MoveTemp(InGetExecutionSourcesFromKey));
}

void FPCGChangeTrackingRegistry::UnregisterGetExecutionSourcesFromSelectionKey(UClass* InSelectedObjectClass)
{
	GetExecutionSourcesFromSelectionKeyEntries.Remove(InSelectedObjectClass);
}
