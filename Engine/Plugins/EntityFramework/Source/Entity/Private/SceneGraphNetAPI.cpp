// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphNetAPI.h"

#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "ReplicationEntityComponent.h"

namespace UE::Net
{

bool FSceneGraphNetAPI::AddReplicatedSubObject(TNotNull<verse::entity*> InParentEntity, TNotNull<UObject*> InSubObject, ELifetimeCondition NetCondition)
{
	using namespace verse;

	entity* Entity = InParentEntity;
	UObject* SubObject = InSubObject;

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();

	if (RepComp == nullptr)
	{
		// Try to find any world associated with this entity pointer
		const UWorld* World = UE::Net::EntityReplicationUtil::GetAnyWorld(Entity);
		
		// We try not to create a replication_component in non-replicated worlds, but if we don't have access to the world, we still need to create one to make the API easier to use.
		if (!World || UE::Net::EntityReplicationUtil::IsInReplicatedWorld(World))
		{
			// Create a replication_comp because the user wants to replicate subobject in the future if he called this.
			RepComp = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<replication_component>(Entity);
		}
	}

	return RepComp && FEntityNetAccess::AddSubObject(RepComp, Entity, SubObject, NetCondition);
}

void FSceneGraphNetAPI::RemoveReplicatedSubObject(TNotNull<verse::entity*> InParentEntity, TNotNull<UObject*> InSubObject)
{
	using namespace verse;

	entity* Entity = InParentEntity;
	UObject* SubObject = InSubObject;

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (!RepComp)
	{
		// There are no side-effects if the replication_comp does not exist anymore.
		return;
	}

	FEntityNetAccess::RemoveSubObject(RepComp, SubObject);
}

bool FSceneGraphNetAPI::AddReplicatedSubObject(TNotNull<verse::component*> InParentComponent, TNotNull<UObject*> InSubObject, ELifetimeCondition NetCondition)
{
	using namespace verse;

	component* Component = InParentComponent;
	entity* Entity = Component->GetEntity();
	UObject* SubObject = InSubObject;

	if (!Component->IsInitialized())
	{
		ensureMsgf(false, TEXT("Cannot add replicated subobjects until the component is initialized. %s (%s) cannot replicate subobject: %s"), *GetNameSafe(Component), *GetNameSafe(Entity), *GetNameSafe(SubObject));
		return false;
	}

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (!RepComp)
	{
		// If a replication component doesn't exist post-Initialized state, it means we are not in a networked world.
		return false;
	}

	if (!Component->IsSupportedForNetworking())
	{
		ensureMsgf(false, TEXT("Component: %s (class: %s) of %s must be able to replicate to add replicated subobject: %s"), *Component->GetName(), *GetNameSafe(Component->GetClass()), *GetNameSafe(Entity), *GetNameSafe(SubObject));

		return false;
	}

	return FEntityNetAccess::AddSubObject(RepComp, Component, SubObject, NetCondition);
}

void FSceneGraphNetAPI::RemoveReplicatedSubObject(TNotNull<verse::component*> InParentComponent, TNotNull<UObject*> InSubObject)
{
	using namespace verse;

	component* Component = InParentComponent;
	entity* Entity = Component->GetEntity();
	UObject* SubObject = InSubObject;

	if (!Component->IsSupportedForNetworking())
	{
		// A component class must be able to replicate to have replicated subobjects
		return;
	}

	//TODO: Renable this safety check once IsInitialized doesn't return false while the entity is tearing down
	/*if (!Component->IsInitialized())
	{
		ensureMsgf(false, TEXT("Replicated subobjects must be removed while the component is Initialized. %s of %s cannot remove replicated subobject: %s"), *GetNameSafe(Component), *GetNameSafe(Entity), *GetNameSafe(SubObject));
		return;
	}*/

	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (!RepComp)
	{
		// There are no side-effects if the replication_component does not exist.
		return;
	}

	FEntityNetAccess::RemoveSubObject(RepComp, SubObject);
}

} // end namespace UE::Net