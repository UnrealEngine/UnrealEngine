// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityProxyActorElementSelectionCustomization.h"

#include "Entity.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "Logging/LogMacros.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "SceneGraphEditorUtil.h"

namespace PrefabEditorSelectionCustomization::Private
{
	verse::entity* GetEntityFromHandle(const FTypedElementHandle& InElementSelectionHandle)
	{
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (AEntityProxyActor* EntityProxy = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(InElementSelectionHandle, /*bSilent*/ true)))
			{
				return EntityProxy->GetEntity();
			}
			return nullptr;
		}
		else if (UE::EntityTypedElementSupport::IsEntityHandle(InElementSelectionHandle))
		{
			return UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle);
		}
		return nullptr;
	}

	FTypedElementHandle GetEntityHandle(const verse::entity* Entity, bool bAllowCreate)
	{
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(Entity))
			{
				if (AEntityProxyActor* ProxyActor = LevelEntity->GetEntityProxyFromEntity(Entity))
				{
					return UEngineElementsLibrary::AcquireEditorActorElementHandle(ProxyActor, bAllowCreate);
				}
			}
			
			return FTypedElementHandle();
		}
		else
		{
			return UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, bAllowCreate);
		}
	}
}

void FEntityProxyActorElementSelectionCustomization::GetNormalizedElements(
	const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet,
	const FTypedElementSelectionNormalizationOptions& InNormalizationOptions, FTypedElementListRef OutNormalizedElements)
{
	// Don't include this entity in the normalized selection if it has a parent element that is also selected
	if (verse::entity* Entity = PrefabEditorSelectionCustomization::Private::GetEntityFromHandle(InElementSelectionHandle))
	{
		while (verse::entity* ParentEntity = Entity->GetParentNative())
		{
			constexpr bool bAllowCreate = false;
			FTypedElementHandle ParentHandle = PrefabEditorSelectionCustomization::Private::GetEntityHandle(ParentEntity, bAllowCreate);

			if (ParentHandle && InSelectionSet->Contains(ParentHandle))
			{
				return;
			}

			Entity = ParentEntity;
		}

		OutNormalizedElements->Add(InElementSelectionHandle);
	}

	return FTypedElementSelectionCustomization::GetNormalizedElements(InElementSelectionHandle, InSelectionSet, InNormalizationOptions, OutNormalizedElements);
}

bool FEntityProxyActorElementSelectionCustomization::SelectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListRef InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	bool bDidSelection = false;
	AActor* Actor = ActorElementDataUtil::GetActorFromHandle(InElementSelectionHandle);
	if (!Actor)
	{
		UE_LOGF(LogEntity, Warning, "CanSelectActorElement: Failed to resolve actor from element handle");
		return bDidSelection;
	}

	// If Selection options allows selection of sub root actors and sub actor is selected directly, avoid getting root selection parent
	if (!(InSelectionOptions.AllowSubRootSelection() && Actor->SupportsSubRootSelection() && InElementSelectionHandle.IsElementSelected(InSelectionSet, FTypedElementIsSelectedOptions().SetAllowIndirect(false))))
	{
		// If trying to deselect an actor, use this actors root selection actor instead (if it has one)
		if (AActor* RootSelection = Actor->GetRootSelectionParent())
		{
			Actor = RootSelection;
		}
	}

	FTypedElementHandle SelectionRootHandle = UEngineElementsLibrary::AcquireEditorActorElementHandle(Actor);
	if (TTypedElement<ITypedElementSelectionInterface> SelectionHandle = InSelectionSet->GetElement<ITypedElementSelectionInterface>(SelectionRootHandle))
	{
		bDidSelection = FTypedElementSelectionCustomization::SelectElement(SelectionHandle, InSelectionSet, InSelectionOptions);
	}

	// A fast path to mark selection rather than reconnecting ALL components for ALL actors that have changed state
	Actor->PushSelectionToProxies();
	return bDidSelection;
}

bool FEntityProxyActorElementSelectionCustomization::DeselectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListRef InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	bool bDidSelection = false;
	AActor* Actor = ActorElementDataUtil::GetActorFromHandle(InElementSelectionHandle);
	if (!Actor)
	{
		UE_LOGF(LogEntity, Warning, "CanSelectActorElement: Failed to resolve actor from element handle");
		return bDidSelection;
	}


	// If Selection options allows selection of sub root actors and sub actor is selected directly, avoid getting root selection parent
	if (!(InSelectionOptions.AllowSubRootSelection() && Actor->SupportsSubRootSelection() && InElementSelectionHandle.IsElementSelected(InSelectionSet, FTypedElementIsSelectedOptions().SetAllowIndirect(false))))
	{
		// If trying to deselect an actor, use this actors root selection actor instead (if it has one)
		if (AActor* RootSelection = Actor->GetRootSelectionParent())
		{
			Actor = RootSelection;
		}
	}

	FTypedElementHandle SelectionRootHandle = UEngineElementsLibrary::AcquireEditorActorElementHandle(Actor);
	if (TTypedElement<ITypedElementSelectionInterface> SelectionHandle = InSelectionSet->GetElement<ITypedElementSelectionInterface>(SelectionRootHandle))
	{
		bDidSelection = FTypedElementSelectionCustomization::DeselectElement(SelectionHandle, InSelectionSet, InSelectionOptions);
	}

	// A fast path to mark selection rather than reconnecting ALL components for ALL actors that have changed state
	Actor->PushSelectionToProxies();
	return bDidSelection;
}

