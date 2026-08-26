// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SubclassOf.h"
#include "UObject/SoftObjectPtr.h"

#include "PackedEntityTypes.generated.h"

class UBaseEntity;

/**
 * A single packed instance within a FPackedEntityGroup: the name and relative (local) transform of one
 * of the original entities that were folded into the group.
 */
USTRUCT()
struct FPackedEntityInstance
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FTransform RelativeTransform = FTransform::Identity;

	/**
	 * Only set (non-NAME_None) when this instance's original mesh_component name differed from the group's
	 * common FPackedEntityGroup::MeshComponentName - the common case is that every instance in a group shares
	 * the same component name (components are rarely renamed), so storing a per-instance override only for
	 * the rare exception avoids paying for it on every instance. NAME_None means "use the group's name";
	 * a real component is never actually named that.
	 */
	UPROPERTY()
	FName MeshComponentNameOverride;

	/** Same as MeshComponentNameOverride, but for the transform_component. */
	UPROPERTY()
	FName TransformComponentNameOverride;
};

/**
 * A disk-only, ISM-like packed representation of a group of sibling entities that shared a single mesh
 * component, a single transform component, no owned entities of their own, and no external package.
 * Populated at save time from UBaseEntity::PackedEntities and reconstructed back into normal owned
 * entities at load time. See PackedEntityPacking (EntityLevel module) for the code that builds/consumes these.
 */
USTRUCT()
struct FPackedEntityGroup
{
	GENERATED_BODY()

	/** The mesh asset shared by every instance in this group. Generic UObject to mirror mesh_component::GetUEAsset(). */
	UPROPERTY()
	TSoftObjectPtr<UObject> Mesh;

	/** The entity class every instance in this group is reconstructed as. */
	UPROPERTY()
	TSubclassOf<UBaseEntity> EntityClass;

	/**
	 * The mesh_component/transform_component name shared by (the large majority of) instances in this group,
	 * captured from the original components so external references to them (soft object paths, FindObject by
	 * exact path) survive the pack/unpack round trip - reconstructing with an anonymous NAME_None name would
	 * silently break any such reference. See FPackedEntityInstance::MeshComponentNameOverride/
	 * TransformComponentNameOverride for the rare per-instance exception.
	 */
	UPROPERTY()
	FName MeshComponentName;

	UPROPERTY()
	FName TransformComponentName;

	UPROPERTY()
	TArray<FPackedEntityInstance> Instances;
};
