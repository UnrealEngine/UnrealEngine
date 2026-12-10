// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

/**
 * The hierarchy loading rules (see EntityMetaDataHierarchyLoadingRules.h) applied while the package scan and the class metadata read a package.
 *
 * Results:
 *   - the class loading creates an entity with;
 *   - a prefab whose class loads without compile on load;
 *   - a renamed or moved prefab's redirector followed to the class's new path.
 *
 * Applied while a package is read, before anything is composed.
 *
 * Like every loading rule, each function reproduces a behavior of loading that only exists as a step applied to live objects while a
 * package loads. Each says what loading does, where the engine does it, and which tests pin it.
 */
namespace UE::EntityMetaData::HierarchyLoadingRules
{

/**
 * The class loading creates an entity its package exports with, from InClassPath, the class the export table names.
 *
 * Results:
 *   - OutClassPath: InClassPath with the instance-only class redirects applied. They apply to every export not named as a class default
 *     object (LinkerLoad.cpp FixupExportMap; the Entity module's Record::GetExportClassPathOnLoad): so to an instance level's
 *     entity and to a prefab's template child, never to a prefab's class default object;
 *   - false when an instance-only redirect removes the class, or when a class redirect with value changes renames the export to no name
 *     (Record::FindExportRenameOnLoad): loading filters the export out and creates neither the entity nor anything inside it, and the scan
 *     leaves them out;
 *   - bOutRenamedOnLoad: whether a class redirect with value changes renames the export to another name. Loading creates the entity under
 *     the new name, so no entity loading creates has the path the package saved; the scan keeps the entity and flags it
 *     (FPackageEntity::bRenamedOnLoad), and composing reads it NotRepresentable with everything inside it.
 *
 * Example (measured), with a prefab P_Truck, an instance-only class redirect from P_Truck's class to the plain entity class, and Truck_1,
 * an instance of P_Truck placed in a map M:
 *   - loading creates Truck_1 as a plain entity, without P_Truck's components or template children;
 *   - the store then reads Truck_1 as an entity of the plain entity class: Truck_1's record, written relative to P_Truck, finds no base
 *     (BaseUnavailable);
 *   - the template children of P_Truck under Truck_1 read Unavailable (RecordMissing): loading creates none of them.
 *
 * Example, with a prefab P_Truck whose template holds the child Cab of class entity, and the value change Cab -> Cab2 registered on the
 * entity class: loading creates P_Truck's Cab and every instance's copy of it as Cab2; GetEntityClassOnLoad returns true with
 * bOutRenamedOnLoad set for each of them. With the value change Cab -> "" it returns false: loading creates none of them.
 *
 * Pinned by: Parity.ClassRedirectKinds (InstanceOnlyEntityClass, InstanceOnlyEntityClassRemoved, EntityValueRemove, EntityValueRename).
 */
bool GetEntityClassOnLoad(const FSoftObjectPath& InEntityPath, const FTopLevelAssetPath& InClassPath, FTopLevelAssetPath& OutClassPath, bool& bOutRenamedOnLoad);

/**
 * Whether a prefab package with these flags (its summary's EPackageFlags) loads its class without compiling it on load.
 *
 * Results:
 *   - true for a package cooked for editor: UPackage::bIsCookedForEditor comes from PKG_FilterEditorOnly in the summary
 *     (FLinkerLoad::UpdateFromPackageFileSummary, FAsyncPackage2::Event_ProcessPackageSummary);
 *   - such a prefab's metadata is not used (EEntityClassPackageState::CookedForEditor): its instances read as BaseUnavailable.
 *
 * This is because the rules the metadata applies at prefab levels (the reinstancer's pairing by name, KEB_ReinstancingPairsComponentsByNameOnly)
 * are those of a prefab compiled on load.
 *   - Loading skips that compile when FBlueprintEditorUtils::IsCompileOnLoadDisabled says so, called from UBlueprint::RegenerateClass
 *     through FBlueprintCompilationManager::NotifyBlueprintLoaded.
 *   - Of IsCompileOnLoadDisabled's three reasons, a package cooked for editor is the one data can tell.
 *   - The other two never reach a map load: bRecompileOnLoad is not turned off for prefabs, and LOAD_DisableCompileOnLoad is passed by
 *     diff loads, the HLOD builder's temporary packages and the compile-all commandlet only.
 *
 * Pinned by: StructureRecord.CookedForEditorPrefab (the engine's test on a prefab marked cooked for editor, and the state read from a
 * package saved with the flag).
 */
bool IsLoadedWithoutCompileOnLoad(uint32 InPackageFlags);

/**
 * The class a renamed or moved prefab's redirector points to, as loading follows it.
 *
 * Results:
 *   - OutDestination: a prefab package read without any class default object (bInPackageHoldsNoClass) holds the redirector left under the
 *     old name, whose destination is read from the package header;
 *   - false when the package holds no such redirector, or when the redirector points to InClassPath itself.
 *
 * Pinned by: Parity.ChildStructure (prefab renamed and moved instances).
 */
bool FindPrefabRedirectorDestination(const FString& InFilename, const FTopLevelAssetPath& InClassPath, bool bInPackageHoldsNoClass, FTopLevelAssetPath& OutDestination);

} // namespace UE::EntityMetaData::HierarchyLoadingRules
