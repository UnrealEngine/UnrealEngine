// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/ARFilter.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "Templates/Function.h"

struct FAssetData;
class UEntityPrefab;
class ULevel;
class UObject;
class UWorld;

namespace verse
{
	class component;
	class entity;
}

/** Helpers shared by the Scene Graph inspection tools: coverage bookkeeping, error reporting and guarded entity traversal. */
namespace UE::SceneGraphInspection
{
	ENTITYEDITOR_API void BeginCoverage(FSceneGraphCoverage& Coverage, FString Scope, TArray<FString> IncludedData);
	ENTITYEDITOR_API void MarkIncomplete(FSceneGraphCoverage& Coverage, const FString& Reason);
	ENTITYEDITOR_API void MarkUnavailable(FSceneGraphCoverage& Coverage, const TCHAR* Reason);
	ENTITYEDITOR_API void MergeCoverage(FSceneGraphCoverage& Coverage, const FSceneGraphCoverage& Other);
	ENTITYEDITOR_API void IncludeOptionalData(FSceneGraphCoverage& Coverage, bool bProperties, bool bOverrides, bool bSubobjects);

	/** Raises a script error and also logs it, since RaiseScriptError is silent without a script frame (C++ and test callers). */
	ENTITYEDITOR_API void RaiseError(const FString& Message);

	/** The entity as the reflectable handle struct every tool hands back, with its friendly Verse name and class. */
	ENTITYEDITOR_API FSceneGraphEntityInfo MakeEntityInfo(verse::entity* Entity);

	/** The component as the reflectable handle struct every tool hands back, with its friendly Verse name and class. */
	ENTITYEDITOR_API FSceneGraphEntityComponentInfo MakeComponentInfo(verse::component* Component);

	/** The prefab as the reflectable handle struct every tool hands back, with its classes and contents root. Needs a generated class. */
	ENTITYEDITOR_API FSceneGraphPrefabInfo MakePrefabInfo(UEntityPrefab* Prefab);

	/**
	 * True on the game thread. Otherwise marks Coverage unavailable, raises an error and returns false, since every tool
	 * reads live UObject and Scene Graph state and must not race the editor.
	 */
	ENTITYEDITOR_API bool RequireGameThread(FSceneGraphCoverage& Coverage, const TCHAR* InToolName);

	/** A scene graph root and the level it belongs to. The gather functions always set Level, it is null only when Root is a prefab default object. */
	struct FLevelRoot
	{
		ULevel* Level = nullptr;
		verse::entity* Root = nullptr;
	};

	/** The package the root is saved in: the level's when there is one, otherwise the root entity's own. */
	ENTITYEDITOR_API FString GetLevelPackageName(const FLevelRoot& LevelRoot);

	/** The scene graph root of every level of World that has one. Read-only: a level with no Scene Graph is skipped, not given a root. */
	ENTITYEDITOR_API TArray<FLevelRoot> GatherLevelRoots(UWorld& World);

	/** GatherLevelRoots over every world open for editing. Asset-editor previews, PIE and inactive worlds are skipped. */
	ENTITYEDITOR_API TArray<FLevelRoot> GatherEditorLevelRoots();

	/** Depth-first visit of InRoot and its descendants. Invalid ownership stops the walk and is recorded on Coverage. */
	ENTITYEDITOR_API void VisitEntitySubtree(verse::entity* InRoot, FSceneGraphCoverage& Coverage, TFunctionRef<void(verse::entity*)> Visitor);

	/** Counts entities, components and prefab instance roots under InRoot. A selected world prefab root counts, an asset CDO does not. */
	ENTITYEDITOR_API void CountSubtree(verse::entity* InRoot, int32& OutEntities, int32& OutComponents, int32& OutInstanceRoots,
		TSet<const UEntityPrefab*>* OutDistinctPrefabs, FSceneGraphCoverage& Coverage);

	/** Asset registry filter for every entity prefab asset, unsaved in-memory ones included. */
	ENTITYEDITOR_API FARFilter MakePrefabFilter();

	/** True for a prefab's generated class path, "<Package>.<Prefab>_C", never for a native class path. Needs no load. */
	ENTITYEDITOR_API bool IsPrefabGeneratedClassPath(const FString& ClassPath);

	/**
	 * Reads the parent class off the asset registry tag UBlueprint writes, so nothing has to load. The path is empty
	 * when the tag is missing, and bOutDerivesFromPrefab tells a prefab's generated class from a native class.
	 */
	ENTITYEDITOR_API void ReadParentClassTag(const FAssetData& InAssetData, FString& OutParentClassPath, bool& bOutDerivesFromPrefab);

	/** The access specifier of the object's package as text: Public, EpicInternal or Private. Empty for a null object. */
	ENTITYEDITOR_API FString GetAccessSpecifierString(const UObject* Object);

	/** The Verse path the prefab's class is reachable at, read from the asset registry. Empty without a registry entry. */
	ENTITYEDITOR_API FString GetVersePathString(const UEntityPrefab* InPrefab);

	/** Base prefabs of InPrefab, nearest first, stopping at the first native class. */
	ENTITYEDITOR_API void BuildParentChain(const UEntityPrefab* InPrefab, TArray<FSceneGraphPrefabChainLink>& OutChain,
		TSet<const UEntityPrefab*>& OutChainSet, TSubclassOf<UBaseEntity>& OutNativeBaseClass);
}
