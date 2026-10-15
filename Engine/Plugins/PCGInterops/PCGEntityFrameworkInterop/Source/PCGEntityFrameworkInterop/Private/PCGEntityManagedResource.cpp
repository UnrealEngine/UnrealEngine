// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGEntityManagedResource.h"

#include "PCGModule.h"
#include "Helpers/PCGEntityChangeOrigin.h"
#include "Component.h"

#include "LevelEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEntityManagedResource)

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