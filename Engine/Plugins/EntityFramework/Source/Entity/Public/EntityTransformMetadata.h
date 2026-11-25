// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "UObject/ObjectPtr.h"

#include "EntityTransformMetadata.generated.h"

/**
 * An entity's transform in its package structured metadata, as transform_component used to write it: enough to recompose its world
 * transform without loading it, as LocalTransform * the world transform it is relative to. No longer written: the entity's override record
 * holds the transform (MakeTransformComponentRecordRules); kept only for its remaining readers.
 * - Origin set (entity_origin): relative to the world transform of Origin's relevant transform component, resolved like the parent's:
 *   Origin's own entry, or its nearest ancestor's when Origin has no transform component.
 * - Origin null: relative to the world transform of the parent's relevant transform component (the nearest ancestor with a
 *   transform component, see UE::SceneGraphAPI::GetRelevantTransformComponent), identity for a root.
 * Origins that are not entities (actor, socket and registered origins) cannot be resolved from metadata: their entity stores its
 * world transform at save time relative to the parent, with a null Origin, which is exact as of the save. Such an entity saved before
 * it is initialized (prefab CDOs, archetypes) has no entry: its world transform was never computed.
 */
USTRUCT(MinimalAPI)
struct FEntityTransformMetadata
{
	GENERATED_BODY()

	/** Relative to Origin's world transform when set, to the parent's otherwise */
	UPROPERTY()
	FTransform LocalTransform;

	/**
	 * The entity the local transform is relative to instead of the parent. A hard reference: it is already an import or export of the
	 * package, as only a saved (non-transient) entity_origin is recorded and it references the entity, so readers get its path from
	 * the package tables without loading it.
	 */
	UPROPERTY()
	TObjectPtr<UObject> Origin;
};
