// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * The material parameter record rule and parameter names of the mesh component's entity metadata, shared by the record rules, the readers
 * and the live material values inside the Component module or with the entity metadata tests (EntityMetaData module): not part of the
 * module's public API.
 */

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "UObject/NameTypes.h"

class FProperty;
class UClass;
struct FEntityMetaDataComposedRecord;

#if WITH_EDITORONLY_DATA

/** Copies of what the runtime's material reflection decides (VerseMaterialReflection), for the record rules and the material readers. */
namespace UE::EntityMetaData::MaterialReflectionMirror
{

/** A property of a material wrapper that reaches the MID: the types SetMaterialParametersFromProperty applies, and nothing else. */
COMPONENT_API bool IsMaterialParameterProperty(const FProperty& InProperty);

/**
 * The material parameter a material wrapper's field sets, named as the runtime does (VerseMaterialReflection's
 * GetMaterialParameterNameForProperty).
 *
 * Results:
 *   - a field stored behind accessors: named after its public var, without an interface parameter's qualifier;
 *   - any other field: named after its Verse name.
 *
 * InField is the wrapper class's property or its generated struct's field (same name).
 *
 * Example: a color parameter Tint stored behind accessors (property "__verse_0x<crc>_Tint__Internal") sets the parameter Tint; so does an
 * interface parameter Tint stored under its qualified name.
 */
COMPONENT_API FName GetMaterialParameterName(const FProperty& InField);

/**
 * The fields of the material wrapper class InWrapperClass holding a property bundle (verse::replicated_property_bundle).
 *
 * Why:
 *   - the runtime sets each replicated member of such a bundle as a parameter of the wrapper's MID (VerseMaterialReflection's
 *     SetMaterialParametersFromProperty);
 *   - a record holds no bundle member (KEB_MaterialBundleMembersNotRecorded).
 *
 * Edge cases:
 *   - every such field is listed whatever its declared class's members: the runtime walks the bundle object's own class, which may be a
 *     subclass.
 *
 * Example: with Valkyrie.Materials.EnablePropertyBundles, a material whose parameters are bundle members,
 * "(Tint:/MyPackage/_Verse.tint_bundle).Color", generates a wrapper class with a field Tint of class tint_bundle: OutFields is [Tint].
 */
COMPONENT_API void GetPropertyBundleFields(const UClass& InWrapperClass, TArray<FName>& OutFields);

} // namespace UE::EntityMetaData::MaterialReflectionMirror

namespace UE::EntityMetaData::Read
{

/**
 * The record's mesh component material parameters the record cannot hold.
 *
 * Results:
 *   - the record path "<SlotField>.<BundleField>" (two segments, relative to the mesh component) for each slot whose wrapper class has a
 *     property bundle field (MaterialReflectionMirror::GetPropertyBundleFields);
 *   - empty when the record has no mesh component, its class is not in memory, or no slot's wrapper holds a property bundle.
 *
 * Why: the runtime sets the bundle's members on the slot's MID, but the slot's values (BuildMeshComponentMaterials) lack them, so the
 * "MeshMaterials" reader reads Unavailable for such a record (KEB_MaterialBundleMembersNotRecorded).
 */
COMPONENT_API void GetUnrecordedMaterialParameterFields(const FEntityMetaDataComposedRecord& InRecord, TArray<FEntityMetaDataRecordPath>& OutFields);

} // namespace UE::EntityMetaData::Read

#endif // WITH_EDITORONLY_DATA
