// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Loading rules of the Entity module that the EntityMetaData module uses (its tree loading rules and its compose): not part of the module's
 * public API.
 */

#include "MetaData/Record/EntityMetaDataComponentLevelCodec.h"
#include "UObject/TopLevelAssetPath.h"

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::RecordLoadingRules
{

/**
 * Whether loading, failing to find the class InClassPath (its package is gone), creates the object with a placeholder class instead of
 * failing it: true when instance data object placeholders are on (IDO.Enable and IDO.Placeholder.Enable) with their missing type import
 * replacement (IDO.Placeholder.Feature.ReplaceMissingTypeImportsOnLoad, on by default; FLinkerLoad::TryCreatePlaceholderClassImport), never
 * for a native class (a /Script package). Used for both an entity's class (HierarchyLoadingRules::DecideClassLoadResult) and a component's class
 * (IsComponentDroppedOnLoad's edge case).
 * Pinned by: Parity.MissingPrefab (modes deleted-ido, deleted-ido-nofeature), Parity.VerseClassDeleted (mode deleted-ido).
 */
ENTITY_API bool IsMissingClassReplacedByPlaceholder(const FTopLevelAssetPath& InClassPath);

/**
 * Which class the inherited subobjects of a component read with at one level (see Record::EInheritedSubObjectClasses).
 *
 * Inputs:
 *   - InExportClasses: the classes the level's package saved;
 *   - InSavedComponentName: the name the component was saved under in the level's package, even when compose moves it to another name;
 *   - InComponentClass: the class the component resolves to.
 *
 * FromParentLevel for a prefab level, and for a null InComponentClass.
 */
ENTITY_API Record::EInheritedSubObjectClasses GetInheritedSubObjectClasses(const FEntityMetaDataExportClasses& InExportClasses, FName InSavedComponentName, const UClass* InComponentClass, bool bInPrefabLevel);

} // namespace UE::EntityMetaData::RecordLoadingRules

#endif // WITH_EDITORONLY_DATA
