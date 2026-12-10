// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Mesh component entity metadata functions shared inside the Component module or with the entity metadata tests (EntityMetaData module),
 * not part of the module's public API: the visualization mapping's name. The material parameter record rule and parameter names are in
 * MeshComponentMetaDataMaterialsInternal.h; what the tests compare the metadata with is in Tests/MeshComponentMetaDataLiveMirrors.h.
 */

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Rules
{

/** The name the visualization mapping is registered under, and its record validation (registered by the tests). */
COMPONENT_API FName GetMeshVisualizationMappingName();

/** The name the collision mapping is registered under. */
COMPONENT_API FName GetMeshCollisionMappingName();

} // namespace UE::EntityMetaData::Rules

#endif // WITH_EDITORONLY_DATA
