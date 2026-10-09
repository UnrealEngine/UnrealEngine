// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "Templates/Function.h"

class UEntityPrefab;
class ULevel;
class UWorld;

namespace verse
{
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
	ENTITYEDITOR_API FEntityInfo MakeEntityInfo(verse::entity* Entity);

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
}
