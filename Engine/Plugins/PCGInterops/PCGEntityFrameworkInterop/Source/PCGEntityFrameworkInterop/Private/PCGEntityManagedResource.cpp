// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGEntityManagedResource.h"

#include "PCGModule.h"
#include "Helpers/PCGEntityChangeOrigin.h"
#include "Component.h"

#include "LevelEntity.h"
#include "Algo/AnyOf.h"
#include "UObject/ObjectKey.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEntityManagedResource)

namespace PCGEntityManagedResource
{
	static TSet<FObjectKey> GetGeneratedEntityKeys(TConstArrayView<TSoftObjectPtr<UObject>> GeneratedEntities)
	{
		TSet<FObjectKey> Keys;
		Keys.Reserve(GeneratedEntities.Num());
		for (const TSoftObjectPtr<UObject>& GeneratedEntity : GeneratedEntities)
		{
			if (const UObject* GeneratedObject = GeneratedEntity.Get())
			{
				Keys.Add(FObjectKey(GeneratedObject));
			}
		}
		return Keys;
	}

	static bool IsUnderGeneratedEntity(const UObject* InObject, const TSet<FObjectKey>& GeneratedEntityKeys)
	{
		const verse::entity* Entity = Cast<verse::entity>(InObject);
		if (!Entity)
		{
			if (const verse::component* Component = Cast<verse::component>(InObject))
			{
				Entity = Component->GetEntity();
			}
		}

		for (const verse::entity* Ancestor = Entity; Ancestor; Ancestor = Ancestor->GetParentNative())
		{
			if (GeneratedEntityKeys.Contains(FObjectKey(Ancestor)))
			{
				return true;
			}
		}

		return false;
	}
}

bool UPCGManagedEntities::Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGManagedEntities::Release);

#if WITH_EDITOR
	FPCGEntityChangeOriginScope ChangeOrigin(GetOuter());
#endif

	verse::entity* OwningEntity = CastChecked<verse::entity>(RootEntity.Get(), ECastCheckedType::NullAllowed);

	if (!OwningEntity)
	{
		return true;
	}

	UE::SceneGraphAPI::FBatchOperationScope BatchOperationScope(OwningEntity);

	for (TSoftObjectPtr<UObject> EntitySoftPtr : GeneratedEntities)
	{
		verse::entity* Entity = CastChecked<verse::entity>(EntitySoftPtr.Get(), ECastCheckedType::NullAllowed);

		if (Entity)
		{
			UE::SceneGraphAPI::RemoveOwnedEntity(OwningEntity, Entity);
		}
	}

	GeneratedEntities.Reset();

	return true;
}

bool UPCGManagedEntities::IsManaging(const UObject* InObject) const
{
	const verse::entity* Entity = Cast<verse::entity>(InObject);
	if (!Entity)
	{
		if (const verse::component* Component = Cast<verse::component>(InObject))
		{
			Entity = Component->GetEntity();
		}
	}

	for (const verse::entity* Ancestor = Entity; Ancestor; Ancestor = Ancestor->GetParentNative())
	{
		for (const TSoftObjectPtr<UObject>& GeneratedEntity : GeneratedEntities)
		{
			if (Ancestor == GeneratedEntity.Get())
			{
				return true;
			}
		}
	}

	return false;
}

bool UPCGManagedEntities::IsManagingAny(TConstArrayView<const UObject*> InObjects) const
{
	if (InObjects.Num() == 1)
	{
		return IsManaging(InObjects[0]);
	}

	const TSet<FObjectKey> GeneratedEntityKeys = PCGEntityManagedResource::GetGeneratedEntityKeys(GeneratedEntities);
	return Algo::AnyOf(InObjects, [&GeneratedEntityKeys](const UObject* Object) { return PCGEntityManagedResource::IsUnderGeneratedEntity(Object, GeneratedEntityKeys); });
}

void UPCGManagedEntities::GetManagedMask(TConstArrayView<const UObject*> InObjects, TBitArray<>& InOutManaged) const
{
	check(InOutManaged.Num() == InObjects.Num());
	const TSet<FObjectKey> GeneratedEntityKeys = PCGEntityManagedResource::GetGeneratedEntityKeys(GeneratedEntities);
	for (int32 Index = 0; Index < InObjects.Num(); ++Index)
	{
		if (!InOutManaged[Index] && PCGEntityManagedResource::IsUnderGeneratedEntity(InObjects[Index], GeneratedEntityKeys))
		{
			InOutManaged[Index] = true;
		}
	}
}

#if WITH_EDITOR
int32 UPCGManagedEntities::FindGeneratedEntityIndex(const verse::entity& Entity) const
{
	// Generated entities are constructed in RootEntity, so this skips the scan for entities of every other resource.
	if (Entity.GetOuter() != RootEntity.Get())
	{
		return INDEX_NONE;
	}

	return GeneratedEntities.IndexOfByPredicate([&Entity](const TSoftObjectPtr<UObject>& GeneratedEntity) { return GeneratedEntity.Get() == &Entity; });
}
#endif

bool UPCGManagedEntities::ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete)
{
	return GeneratedEntities.IsEmpty() && Super::ReleaseIfUnused(OutActorsToDelete);
}

bool UPCGManagedEntities::MoveResource(const FPCGMoveResourceParams& Params)
{
	Super::MoveResource(Params);

	//@todo_pcg: move entities if needed
	return true;
}

void UPCGManagedEntities::MarkAsUsed()
{
	Super::MarkAsUsed();
	ensure(0);
}

#if WITH_EDITOR
void UPCGManagedEntities::MarkTransientOnLoad()
{
	UE_LOGF(LogPCG, Warning, "Entity resources cannot currently be marked as transient on load.");
	Super::MarkTransientOnLoad();
}

void UPCGManagedEntities::ChangeTransientState(EPCGEditorDirtyMode NewEditingMode)
{
	if (NewEditingMode != EPCGEditorDirtyMode::Normal)
	{
		UE_LOGF(LogPCG, Warning, "Entity resources cannot currently be marked as transient or load as preview.");
		TSet<TSoftObjectPtr<AActor>> Dummy;
		Release(/*bHardRelease=*/true, Dummy);
	}

	Super::ChangeTransientState(NewEditingMode);
}
#endif

bool UPCGManagedSpawnedEntities::Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete)
{
	const bool bReleased = Super::Release(bHardRelease, OutActorsToDelete);

#if WITH_EDITORONLY_DATA
	// The record shares slot numbers with GeneratedEntities, which the base release keeps when the root entity is gone.
	if (GeneratedEntities.IsEmpty())
	{
		SpawnTransforms.Reset();
		SpawnPointIndices.Reset();
	}
#endif

	return bReleased;
}