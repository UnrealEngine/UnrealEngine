// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Net/Core/NetHandle/NetHandle.h"

#include "UObject/ObjectPtr.h"

namespace verse
{
	class component;
	class entity;
	class replication_component;
}

class UWorld;

enum ELifetimeCondition : int;

namespace EEndPlayReason
{
	enum Type : int;
}

namespace UE::Net
{
	enum class EStopReplicatingReason : uint32;
}

namespace UE::Net::EntityReplicationUtil
{
	/** Returns true if the entity is on a world with a server netmode */
	ENTITY_API bool IsServerWorld(verse::entity* Entity);
	ENTITY_API bool IsServerWorld(UWorld* World);

	/** Returns true if the entity is on a world with a client netmode */
	ENTITY_API bool IsClientWorld(verse::entity* Entity);
	ENTITY_API bool IsClientWorld(UWorld* World);

	/** Returns false if the world is offline or a replay playback. Otherwise a world is always considered replicated. */
	ENTITY_API bool IsInReplicatedWorld(const UWorld* World);

	ENTITY_API UWorld* GetAnyWorld(verse::entity* Entity);

	/**
	 * Returns true if the entity can be part of the replication system.
	 * Note that this value can change when the entity is AddedToScene due to inheriting it's parent do-not-replicate state
	 */
	ENTITY_API bool CanBeReplicated(verse::entity* Entity);

	/** 
	 * Adds the entity to the replication system and apply the settings from the replication_component
	 * @return Return true if the entity was added or is already part of at least one Iris replication system
	 */
	ENTITY_API bool StartReplicatingEntity(verse::entity* Entity, verse::replication_component* ReplicationComponent);

	/** Adds the subobject and all child subobjects parented to it into the replication system. */
	ENTITY_API void StartReplicatingSubObject(const verse::entity* Entity, verse::replication_component* RepComp, const UObject* Owner, UObject* SubObjectToReplicate, ELifetimeCondition NetCondition);

	/** Stop replicating a specific subobject and ALL the child subobjects parented to it. */
	ENTITY_API void StopReplicatingSubObject(const verse::entity* Entity, verse::replication_component* RepComp, UObject* SubObject);

	/** Stop replicating a list of subobjects. This assumes that children subobjects are all part of the list */
	ENTITY_API void StopReplicatingSubObjects(const verse::entity* Entity, verse::replication_component* RepComp, TArray<UObject*> SubObjects);

	/** Stop replicating an entity */
	ENTITY_API void StopReplicatingEntity(verse::entity* Entity, verse::replication_component* ReplicationComponent, UE::Net::EStopReplicatingReason StopReplicationReason);

	ENTITY_API void SetSubObjectNetCondition(const verse::entity* Entity, const UObject* SubObject, ELifetimeCondition NetCondition);

	/** Enable or disable world location updates for the entity on all server bridges. */
	ENTITY_API void SetObjectNeedsWorldLocationUpdate(const verse::entity* Entity, bool bNeedsUpdating);

	/** The name of the scene graph grid filter that promotes net-culled parents to be relevant. */
	ENTITY_API FName GetSceneGraphParentRelevancyFilterName();

} // end namespace UE::Net::EntityReplicationUtil