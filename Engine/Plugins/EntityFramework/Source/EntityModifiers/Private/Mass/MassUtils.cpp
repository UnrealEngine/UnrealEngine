// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/MassUtils.h"

#include "EntityModifiersUtils.h"
#include "Mass/CommandBuffer.h"
#include "MassEntitySubsystem.h"
#include "Engine/World.h"

namespace verse::Easing::MassUtils
{

FMassEntityHandle CreateEntity(TNonNullPtr<const UObject> InWorldObject, TConstArrayView<FConstStructView> InFragments)
{
	if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(InWorldObject->GetWorld()))
	{
		FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

		FMassArchetypeCompositionDescriptor Composition;
		for (FConstStructView Fragment : InFragments)
		{
			Composition.Add(Fragment.GetScriptStruct());
		}

		const FMassArchetypeHandle ArchetypeHandle = EntityManager.CreateArchetype(Composition);
		TArray<FMassEntityHandle> SpawnedEntities;
		EntityManager.BatchCreateEntities(ArchetypeHandle, {}, 1, SpawnedEntities);
		if (!ensure(SpawnedEntities.Num() == 1))
		{
			return FMassEntityHandle();
		}

		EntityManager.SetEntityFragmentValues(SpawnedEntities[0], InFragments);
		return SpawnedEntities[0];
	}
	return FMassEntityHandle();
}

void DestroyEntity(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle)
{
	if (InEntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(InWorldObject->GetWorld()))
		{
			EntitySubsystem->GetEntityManager().Defer().DestroyEntity(InEntityHandle);
		}
	}
}

void AddFragmentListToEntity(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle, TConstArrayView<FConstStructView> InFragments)
{
	if (InEntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(InWorldObject->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			
			TArray<const UScriptStruct*, TInlineAllocator<4>> FragmentStructs;
			for (FConstStructView Fragment : InFragments)
			{
				FragmentStructs.Add(Fragment.GetScriptStruct());
			}

			EntityManager.AddFragmentListToEntity(InEntityHandle, FragmentStructs);
			EntityManager.SetEntityFragmentValues(InEntityHandle, InFragments);
		}
	}
}

void RemoveFragmentListFromEntity(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle, TConstArrayView<const UScriptStruct*> InFragmentStructs)
{
	if (InEntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(InWorldObject->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			EntityManager.RemoveFragmentListFromEntity(InEntityHandle, InFragmentStructs);
		}
	}
}

FMassEntityView GetEntityView(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle)
{
	if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(InWorldObject->GetWorld()))
	{
		return FMassEntityView::TryMakeView(EntitySubsystem->GetEntityManager(), InEntityHandle);
	}
	return FMassEntityView();
}

}

