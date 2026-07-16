// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UEntityPrefab;
class UInterchangeBaseNodeContainer;

namespace verse
{
	class entity;
}

namespace UE::Interchange::Exporter
{
	/**
	 * Populate an Interchange node container from a prefab's design-time entity tree (its GeneratedClass
	 * CDO). Walks the tree and emits one mesh + scene node per mesh_component found (see AddMeshInstanceNode).
	 * Transforms are in the prefab's local space and the entity hierarchy is preserved via scene-node parenting.
	 *
	 * @return the number of mesh instances emitted.
	 */
	int32 GatherFromPrefab(const UEntityPrefab* Prefab, UInterchangeBaseNodeContainer& OutContainer);

	/**
	 * Recursive walk used by GatherFromPrefab. Exposed for callers that already have a verse::entity in
	 * hand. ParentSceneUid is the scene-node UID of the nearest mesh-bearing ancestor (empty at the root);
	 * emitted scene nodes are parented to it, and levels without a mesh forward it unchanged to their
	 * children. NextIndex supplies unique, creation-ordered node UIDs and is advanced for every node minted.
	 *
	 * @return the number of mesh instances emitted by this subtree.
	 */
	int32 GatherFromEntity(const verse::entity* Entity, const FTransform& ParentTransform,
	                       UInterchangeBaseNodeContainer& OutContainer, const FString& ParentSceneUid, int32& NextIndex);

	/**
	 * Populate the container from an explicit set of scene-graph entities (non-recursive): each entity that
	 * carries a mesh contributes exactly one mesh + scene node at its world transform. Hierarchy is then
	 * reproduced by parenting each emitted scene node to the nearest ancestor entity that is also in the set
	 * (an entity with no emitted ancestor stays a root).
	 *
	 * Used by the level-editor export paths: for Export Selected the set is the TEDS selection (so only the
	 * picked entities export, collapsing over any unselected intermediate parents); for Export All the set is
	 * every entity in the level (so the full hierarchy is reproduced).
	 *
	 * @return the number of mesh instances emitted.
	 */
	int32 GatherFromEntities(TArrayView<verse::entity*> Entities, UInterchangeBaseNodeContainer& OutContainer);

} // namespace UE::Interchange::Exporter
