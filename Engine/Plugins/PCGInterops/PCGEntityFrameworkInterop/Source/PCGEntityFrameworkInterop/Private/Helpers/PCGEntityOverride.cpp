// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PCGEntityOverride.h"

#include "Entity.h"
#include "UObject/Class.h"
#include "UObject/OverrideEventHelper.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
namespace PCGEntityHelpers
{
	void SendOwnedEntitiesAddedEvent(TNotNull<verse::entity*> Entity, TConstArrayView<TNonNullPtr<verse::entity>> AddedEntities)
	{
		if (AddedEntities.IsEmpty())
		{
			return;
		}

		FProperty* OwnedEntitiesProperty = UBaseEntity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
		checkf(OwnedEntitiesProperty, TEXT("Expecting to have an array property"));

		const FArrayProperty* OwnedEntitiesArrayProperty = CastFieldChecked<const FArrayProperty>(OwnedEntitiesProperty);
		const FObjectPropertyBase* InnerObjectProperty = CastFieldChecked<const FObjectPropertyBase>(OwnedEntitiesArrayProperty->Inner);

		TSet<const UObject*> PendingEntities;
		PendingEntities.Reserve(AddedEntities.Num());
		for (const TNonNullPtr<verse::entity>& AddedEntity : AddedEntities)
		{
			PendingEntities.Add(AddedEntity.Get());
		}

		// AddEntities is free to place the new elements anywhere in the array, so resolve the indices from the array
		// itself rather than assuming the batch was appended contiguously.
		const void* OwnedEntitiesValuePtr = OwnedEntitiesArrayProperty->ContainerPtrToValuePtr<void>(Entity);
		FScriptArrayHelper OwnedEntitiesHelper(OwnedEntitiesArrayProperty, OwnedEntitiesValuePtr);

		for (int32 Index = 0; Index < OwnedEntitiesHelper.Num() && !PendingEntities.IsEmpty(); ++Index)
		{
			const UObject* OwnedEntity = InnerObjectProperty->GetObjectPropertyValue(OwnedEntitiesHelper.GetElementPtr(Index));
			if (PendingEntities.Remove(OwnedEntity) == 0)
			{
				continue;
			}

			// The pre-edit snapshot the override manager takes here is only consulted when it has to diff the array;
			// an array add reads the live element at the announced index, so the pair can be raised after the batch.
			// The snapshot still has to exist, otherwise the post-edit treats the change as already handled.
			FPropertyVisitorPath PropertyPath((FPropertyVisitorInfo(OwnedEntitiesArrayProperty)));
			UE::SendPreOverridePropertyEvent(Entity, PropertyPath);

			PropertyPath.Top().Index = Index;
			PropertyPath.Top().PropertyInfo = EPropertyVisitorInfoType::ContainerIndex;
			UE::SendPostOverridePropertyEvent(Entity, PropertyPath, EPropertyChangeType::ArrayAdd);
		}

		ensureMsgf(PendingEntities.IsEmpty(), TEXT("%i added entities were not found in %s, their overrides will not be recorded"), PendingEntities.Num(), *Entity->GetName());
	}
}
#endif // WITH_EDITOR
