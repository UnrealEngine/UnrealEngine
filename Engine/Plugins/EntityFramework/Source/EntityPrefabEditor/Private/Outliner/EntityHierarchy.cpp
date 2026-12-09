// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityHierarchy.h"

#include "Entity.h"
#include "EntityProxyActor.h"
#include "EntityTreeItem.h"
#include "ISceneOutlinerMode.h"
#include "LevelEntity.h"

TUniquePtr<FEntityHierarchy> FEntityHierarchy::Create(ISceneOutlinerMode* Mode, const TWeakObjectPtr<UWorld>& World)
{
	FEntityHierarchy* Hierarchy = new FEntityHierarchy(Mode, World);

	Create_Internal(Hierarchy, World);

	FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(Hierarchy, &FEntityHierarchy::OnObjectsReplaced);
	FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(Hierarchy, &FEntityHierarchy::OnObjectsReinstanced);
	
	return TUniquePtr<FEntityHierarchy>(Hierarchy);
}

FEntityHierarchy::~FEntityHierarchy()
{
	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectsReinstanced.RemoveAll(this);
}

FSceneOutlinerTreeItemPtr FEntityHierarchy::CreateItemForActor(AActor* InActor, bool bForce) const
{
	return Mode->CreateItemFor<FEntityTreeItem>(InActor, bForce);
}

void FEntityHierarchy::OnObjectsReplaced(const FCoreUObjectDelegates::FReplacementObjectMap& ReplacedObjects)
{
	for (const TPair<UObject*, UObject*>& Pair : ReplacedObjects)
	{
		if (Pair.Key)
		{
			if (AEntityProxyActor* Proxy = ALevelEntity::GetEntityProxyFromUObject(Pair.Key))
			{
				OnLevelActorDeleted(Proxy);
			}
		}		
	}
}

void FEntityHierarchy::OnObjectsReinstanced(const FCoreUObjectDelegates::FReplacementObjectMap& ReplacedObjects)
{
	for (const TPair<UObject*, UObject*>& Pair : ReplacedObjects)
	{
		if (Pair.Value)
		{
			if (AEntityProxyActor* Proxy = ALevelEntity::GetEntityProxyFromUObject(Pair.Value))
			{
				OnLevelActorAdded(Proxy);
			}
		}
	}
}
