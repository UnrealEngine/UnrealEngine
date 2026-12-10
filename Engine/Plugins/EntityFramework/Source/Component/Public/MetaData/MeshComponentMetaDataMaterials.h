// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetaData/MeshComponentMetaData.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#if WITH_EDITORONLY_DATA

class UClass;
class UMaterialInterface;
class UObject;
struct FEntityMetaDataComposedRecord;

/*
 * Readers of the materials a mesh component draws with, from its entity's composed record (see MeshComponentMetaDataReaders.h for the
 * other mesh component readers).
 */

namespace UE::EntityMetaData::Read
{

/**
 * Whether a recorded field of a mesh component of InMeshComponentClass is one BuildMeshComponentMaterials reads: a material slot field
 * (MeshMaterialSlots::IsSlotField), the values of the wrapper in it included.
 */
COMPONENT_API bool IsMeshMaterialField(const UClass& InMeshComponentClass, FName InField);

/**
 * Builds what each material slot of the record's mesh component draws with, as values (FEntityMetaDataMeshComponentMaterials). Loads
 * nothing.
 *
 * Results:
 *   - per slot holding a material wrapper: the wrapper's material, its class and every parameter at its final value;
 *   - false, Out empty, when the record has no mesh component, its class is not in memory, or the component's values could not be read.
 *
 * Edge cases:
 *   - a class that draws a mesh of its own (DrawsMeshAsset false): the slots the record holds. The "MeshMaterials" reader
 *     (ReadComponentValues) reads such a class Unavailable with MeshNotFromAsset before it reads the slots (DrawsMeshAsset, SetMeshNotFromAsset);
 *   - every slot field holding a wrapper is listed, even a slot the mesh no longer has (BuildMaterialInstances skips it);
 *   - a wrapper holding a property bundle sets the bundle's members as parameters, which the record does not hold: the slot lists only the
 *     wrapper's other parameters, and the "MeshMaterials" reader reads Unavailable for the record instead
 *     (GetUnrecordedMaterialParameterFields, KEB_MaterialBundleMembersNotRecorded).
 */
COMPONENT_API bool BuildMeshComponentMaterials(const FEntityMetaDataComposedRecord& InRecord, FEntityMetaDataMeshComponentMaterials& Out);

/**
 * Builds the slot-aligned materials InMeshAsset draws with from InMaterials, as the runtime builds them from the live wrappers
 * (verse::material::InitializeMID): what mesh_component's material cache holds at runtime, shaped as FMassOverrideMaterialsFragment.
 *
 * Results, per slot of InMaterials, mapped to a slot index of InMeshAsset (its asset class's slot reader, UE::SceneGraph::MeshMaterialSlots):
 *   - a slot whose wrapper the runtime gives a material instance: a UMaterialInstanceDynamic over the slot's material, every parameter set
 *     under the runtime's name (for a parameter stored behind accessors, its public var's name);
 *   - any other slot: the material itself;
 *   - returns true when at least one slot ends up overridden, which is when the runtime would add FMassOverrideMaterialsFragment.
 *
 * When the runtime gives a wrapper a material instance:
 *   - Verse.Material.AlwaysUseMIDs is set;
 *   - or a Verse class between the wrapper's class and verse::material declares a property;
 *   - with the wrapper class not in memory: a slot with parameters.
 *
 * Edge cases:
 *   - a color follows the runtime's alpha rule: alpha 1, or the material's alpha when the wrapper class's property asks to keep it;
 *   - a slot whose material is unset or does not load gets a MID with no parent and no parameters, as the runtime leaves it
 *     (verse::material::InitializeMID): it draws the default surface material, not the mesh asset's own;
 *   - a slot the mesh does not have is skipped;
 *   - slots left on the default surface material are not overrides, as in the runtime cache;
 *   - referenced materials and textures are loaded if not in memory;
 *   - the instances are transient and outered to InMIDOuter (the transient package when null). Only the caller keeps them alive (neither
 *     InMIDOuter nor the metadata store does): hold them in a UPROPERTY or report them in AddReferencedObjects.
 */
COMPONENT_API bool BuildMaterialInstances(const FEntityMetaDataMeshComponentMaterials& InMaterials, const UObject& InMeshAsset, UObject* InMIDOuter, TArray<TObjectPtr<UMaterialInterface>>& OutMaterials);

} // namespace UE::EntityMetaData::Read

#endif // WITH_EDITORONLY_DATA
