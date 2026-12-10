// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * What the live Mass mesh path builds and the live material values, for the entity metadata tests to compare the metadata with. Compiled
 * only with the automation tests; not part of the module's public API.
 */

#include "Containers/Array.h"
#include "Misc/NotNull.h"
#include "UObject/ObjectPtr.h"

class UMaterialInterface;
struct FEntityMetaDataMeshComponentMaterials;
namespace verse { class mesh_component; }

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

namespace UE::EntityMetaData::Read
{

/**
 * The override materials the live component stages on its Mass entity (FMassOverrideMaterialsFragment::OverrideMaterials), built by the
 * Mass mesh path itself: what BuildMaterialInstances over the metadata's BuildMeshComponentMaterials is compared with.
 *
 * @return True when any slot is an explicit override, which is when the Mass path stages the fragment.
 */
COMPONENT_API bool BuildLiveMeshOverrideMaterials(TNotNull<const verse::mesh_component*> InComponent, TArray<TObjectPtr<UMaterialInterface>>& OutMaterials);

/**
 * The live component's material values, read from its material wrappers as BuildMeshComponentMaterials reads a record's: what the
 * metadata's values are compared with.
 */
COMPONENT_API void BuildLiveMeshComponentMaterials(TNotNull<const verse::mesh_component*> InComponent, FEntityMetaDataMeshComponentMaterials& Out);

} // namespace UE::EntityMetaData::Read

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS
