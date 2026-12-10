// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class UObject;
class UScriptStruct;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Record
{

/**
 * The path a live Verse asset stands for in memory.
 *
 * Results, for a Verse asset, the first found of:
 *   - the path it resolved;
 *   - its AssetForEditor;
 *   - for a material, its MaterialPath (RecordLoadingRules::GetMaterialPathFallback, which mirrors
 *     verse::material::ResolveAssetPathFromMaterialPath).
 *
 * Results, for anything else:
 *   - any other object: its path name;
 *   - null: None.
 *
 * When: to read the path of an asset no package saves, such as a class default object's wrapper or mesh (capture and the mesh readers), and
 * in tests to mirror the live component. A level's own wrappers are captured with the AssetForEditor their package saves.
 */
ENTITY_API FSoftObjectPath GetEffectiveAssetPath(const UObject* InObject);

/**
 * The asset path held by the asset path field (GetAssetPathFieldName) of InValue, a value of InType (a Verse asset class's generated struct).
 *
 * Edge cases:
 *   - empty when InType has no such field.
 */
ENTITY_API FSoftObjectPath GetAssetPathValue(const UScriptStruct& InType, const void* InValue);

/** Sets the asset path field of InOutValue, a value of InType, to InPath; false when InType has no such field. */
ENTITY_API bool SetAssetPathValue(const UScriptStruct& InType, const FSoftObjectPath& InPath, void* InOutValue);

} // namespace UE::EntityMetaData::Record

#endif // WITH_EDITORONLY_DATA
