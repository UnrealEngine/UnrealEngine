// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentElementPrefabEditorSelectionCustomization.h"
#include "Entity.h"
#include "Origin.h"
#include "TransformEntityComponent.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "Elements/Component/ComponentElementData.h"
#include "Elements/Actor/ActorElementData.h"

void FComponentElementPrefabEditorSelectionCustomization::GetNormalizedElements(
	const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle,
	FTypedElementListConstRef InSelectionSet,
	const FTypedElementSelectionNormalizationOptions& InNormalizationOptions,
	FTypedElementListRef OutNormalizedElements)
{
	//  We interpret FollowAttachment() == true as following transform attachment, and FollowAttachment() == false as following
	//   owner attachment (see comment in FEntityElementLevelEditorSelectionCustomization::GetNormalizedElementsImpl).
	auto GetParent = InNormalizationOptions.FollowAttachment() ?
		// If following transform attachment, use the "transform origin" if it exists if able
		[](const verse::entity* Entity) -> verse::entity*
		{
			const TOptional<TInterfaceInstance<verse::origin>> Origin = UE::SceneGraphAPI::GetTransformOrigin(Entity);
			if (Origin.IsSet())
			{
				const UObject* const OptionalObject = Origin.GetValue().GetObject();
				if (const verse::entity_origin* const EntityOrigin = Cast<verse::entity_origin>(OptionalObject))
				{
					return EntityOrigin->GetEntityNative();
				}
				else
				{
					// TODO: actor_origin, socket_origin?
				}
			}

			return Entity->GetParentNative();
		}
		// For regular attachment, just use entity parent.
		: [](const verse::entity* Entity) -> verse::entity*
		{
			return Entity->GetParentNative();
		};


	auto GetTransformComponentOrNullFromHandle = [](const FTypedElementHandle& InElementSelectionHandle) -> const verse::transform_component*
	{
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (const UEntityProxyActorComponent* const ComponentProxy = Cast<UEntityProxyActorComponent>(ComponentElementDataUtil::GetComponentFromHandle(InElementSelectionHandle, /*bSilent = */ true)))
			{
				if (const verse::transform_component* const CastTransformComponent = Cast<verse::transform_component>(ComponentProxy->GetEntityComponent()))
				{
					return CastTransformComponent;
				}
			}
		}
		else
		{
			if (InElementSelectionHandle.IsDataOfType<UE::EntityTypedElementSupport::FEntityComponentElementData>())
			{
				if (const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementSelectionHandle))
				{
					if (const verse::transform_component* const CastTransformComponent = Cast<verse::transform_component>(Component))
					{
						return CastTransformComponent;
					}
				}
			}
		}

		return nullptr;
	};

	auto GetEntityOrNullFromHandle = [](const FTypedElementHandle & InElementSelectionHandle) -> const verse::entity*
	{
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (const AEntityProxyActor* const EntityProxy = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(InElementSelectionHandle, /*bSilent = */ true)))
			{
				return EntityProxy->GetEntity();
			}
			return nullptr;
		}
		else
		{
			if (InElementSelectionHandle.IsDataOfType<UE::EntityTypedElementSupport::FEntityElementData>())
			{
				return UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle);
			}
			return nullptr;
		}
	};

	// Return true if either the given entity or the entity's transform_component is in the selection set
	auto EntityOrTransformSelected = [GetTransformComponentOrNullFromHandle, GetEntityOrNullFromHandle](const verse::entity* Entity, const FTypedElementListConstRef SelectionSet) -> bool
	{
		bool bSomethingSelected = false;

		const verse::transform_component* const QueryTransformComponent = Entity->GetComponentByType<verse::transform_component>();

		SelectionSet->ForEachElementHandle([QueryEntity = Entity, QueryTransformComponent, &bSomethingSelected, GetTransformComponentOrNullFromHandle, GetEntityOrNullFromHandle](const FTypedElementHandle& SelectedElementHandle)->bool
		{
			if (const verse::entity* const SelectedEntity = GetEntityOrNullFromHandle(SelectedElementHandle))
			{
				if (QueryEntity == SelectedEntity)
				{
					bSomethingSelected = true;
					return false;
				}
			}
			else if (const verse::transform_component* const SelectedTransformComponent = GetTransformComponentOrNullFromHandle(SelectedElementHandle))
			{
				if (QueryTransformComponent == SelectedTransformComponent)
				{
					bSomethingSelected = true;
					return false;
				}
			}

			return true;
		});

		return bSomethingSelected;
	};

	if (const verse::transform_component* const TransformComponent = GetTransformComponentOrNullFromHandle(InElementSelectionHandle))
	{
		// Don't include this transform component in the output normalized selection if it has an "ancestor" entity that also has a selected transform component

		const verse::entity* ParentEntity = GetParent(TransformComponent->GetEntity());
		const int32 SanityCheckLimit = 500;
		for (int32 SanityCheck = 0; ParentEntity && ensure(SanityCheck <= SanityCheckLimit); ParentEntity = GetParent(ParentEntity), ++SanityCheck)
		{
			if (EntityOrTransformSelected(ParentEntity, InSelectionSet))
			{
				return;		// exclude this transform component from the outputs
			}
		}
	}

	return FTypedElementSelectionCustomization::GetNormalizedElements(InElementSelectionHandle, InSelectionSet, InNormalizationOptions, OutNormalizedElements);
}

