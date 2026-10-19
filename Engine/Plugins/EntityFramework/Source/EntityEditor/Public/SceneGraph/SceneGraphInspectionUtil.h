// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/ARFilter.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "Templates/Function.h"
#include "UObject/OverriddenPropertySet.h"

struct FAssetData;
class UClass;
class UEntityPrefab;
class ULevel;
class UObject;
class UPackage;
class UWorld;

namespace verse
{
	class component;
	class entity;
}

/** Helpers shared by the Scene Graph inspection tools: coverage bookkeeping, handle structs, guarded entity traversal and override description. */
namespace UE::SceneGraphInspection
{
	ENTITYEDITOR_API void BeginCoverage(FSceneGraphCoverage& Coverage, FString Scope, TArray<FString> IncludedData);
	ENTITYEDITOR_API void MarkIncomplete(FSceneGraphCoverage& Coverage, const FString& Reason);
	ENTITYEDITOR_API void MarkUnavailable(FSceneGraphCoverage& Coverage, const TCHAR* Reason);
	ENTITYEDITOR_API void MergeCoverage(FSceneGraphCoverage& Coverage, const FSceneGraphCoverage& Other);
	ENTITYEDITOR_API void IncludeOptionalData(FSceneGraphCoverage& Coverage, bool bProperties, bool bOverrides, bool bSubobjects);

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

	/** GatherLevelRoots over the level editor's world. Empty when no level is open. */
	ENTITYEDITOR_API TArray<FLevelRoot> GatherEditorLevelRoots();

	/** True with OutRoots filled when a level open for editing has a scene graph. Otherwise marks Coverage unavailable, raises and returns false. */
	ENTITYEDITOR_API bool RequireEditorLevelRoots(FSceneGraphCoverage& Coverage, TArray<FLevelRoot>& OutRoots);

	/** True when Selected is a loaded, non-default entity whose ancestry reaches one of Roots; OutRoot then pairs that root's level with Selected. */
	ENTITYEDITOR_API bool ResolveEditorSubtree(const TArray<FLevelRoot>& Roots, verse::entity* Selected, FLevelRoot& OutRoot);

	/** The prefab whose compilation generated Class, or null for a native class. */
	ENTITYEDITOR_API UEntityPrefab* GetGeneratingPrefab(const UClass* Class);

	/** InObject itself when it is a class default object, else the nearest outer that is one, else null. */
	ENTITYEDITOR_API const UObject* FindOwningClassDefaultObject(const UObject* InObject);
	ENTITYEDITOR_API UObject* FindOwningClassDefaultObject(UObject* InObject);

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

	/** Base prefabs of InPrefab, nearest first, stopping at the first native class. OutChainSet holds the same prefabs for membership tests. */
	ENTITYEDITOR_API void BuildParentChain(const UEntityPrefab* InPrefab, FSceneGraphPrefabParentChain& OutChain, TSet<const UEntityPrefab*>& OutChainSet);

	/** The operation's name as the override system spells it, "Unknown" for a value added since. */
	ENTITYEDITOR_API const TCHAR* OverriddenOperationToString(EOverriddenPropertyOperation Operation);

	/** The reported operation for a recorded one. Unset for None, which no entry lists, and for a value added since. */
	ENTITYEDITOR_API TOptional<ESceneGraphOverrideOperation> ToSceneGraphOverrideOperation(EOverriddenPropertyOperation Operation);

	/** The operation recorded on the object as a whole, or NotTracked when the object has no usable override tracking. */
	ENTITYEDITOR_API FString GetRootOverrideOperation(const UObject* Object);

	/** True for SubObjectsShadowing and Externalized, which record how an override was serialized rather than a change a creator made. */
	ENTITYEDITOR_API bool IsSerializationBookkeeping(ESceneGraphOverrideOperation Operation);

	/** Entries that name a property a creator changed: not the ancestors recorded on the way down to one, and not serialization bookkeeping. */
	ENTITYEDITOR_API int32 CountLeafOverrides(const TArray<FSceneGraphOverrideEntry>& InEntries);

	/** Fills DisplayName and the TopLevel* fields from the first segment of Entry.PropertyPath, looked up on Entry.Object's class. */
	ENTITYEDITOR_API void ResolveTopLevelProperty(FSceneGraphOverrideEntry& Entry);

	/** Fills DisplayName and the TopLevel* fields from Property, for a producer that already holds the reflected property. */
	ENTITYEDITOR_API void SetTopLevelProperty(FSceneGraphOverrideEntry& Entry, const FProperty& Property);

	/**
	 * Summary override state of the object and every override recorded on it, appended to OutEntries. Objects without
	 * overridable serialization report NotOverridable and no entries.
	 */
	ENTITYEDITOR_API void DescribeOverrides(UObject* InObject, FString& OutState, TArray<FSceneGraphOverrideEntry>& OutEntries);

	/** Read access of the Verse field that owns InObject, whether InObject declares that field, and the access resolved at the declaration. */
	ENTITYEDITOR_API void DescribeFieldAccess(const UObject* InObject, FSceneGraphVerseAccess& OutAccess, bool& bOutDeclaredHere,
		FSceneGraphFieldAccessInfo& OutInfo);

	/** Every non-transient property the object's class declares below InBase, as export text with its override state. */
	ENTITYEDITOR_API void DescribeProperties(const UObject* InObject, const UClass* InBase, TArray<FSceneGraphPropertyValue>& OutProperties);

	/** The first asset a reflected object or soft reference on InObject points at, or empty. */
	ENTITYEDITOR_API FString DescribeReferencedAsset(const UObject* InObject);

	/** Fills the Verse metadata block of OutDescription from the prefab's asset registry entry, marking coverage when it cannot. */
	ENTITYEDITOR_API void ReadPrefabVerseData(const UEntityPrefab* InPrefab, const FAssetData& AssetData, FSceneGraphPrefabDescription& OutDescription);

	/** Appends access and exposure findings to OutDescription from its Verse metadata, package and returned entities. */
	ENTITYEDITOR_API void LintPrefabDescription(const UEntityPrefab* InPrefab, FSceneGraphPrefabDescription& OutDescription);

	/** What a tree walk returns per entity, and how far it goes. */
	struct FWalkOptions
	{
		/** Negative is unlimited for both, matching the tool parameters; zero really does mean zero */
		int32 MaxDepth = -1;
		int32 MaxEntities = 500;
		bool bIncludeOverrides = true;
		bool bDescendIntoNestedInstances = false;
		bool bIncludeProperties = false;

		/** List the objects outered to each entity and component. They are counted either way. */
		bool bIncludeSubobjects = false;

		/**
		 * A world walk classifies against the level rather than a prefab: nothing is inherited, any entity archetyped to a
		 * prefab is part of a placed instance, the root itself may be an instance root, and global positions are meaningful.
		 */
		bool bWorld = false;
	};

	/** Totals a tree walk accumulates across every root it visits. */
	struct FWalkCounters
	{
		ENTITYEDITOR_API FWalkCounters();

		FSceneGraphCoverage Coverage;
		int32 NumAuthoredHere = 0;
		int32 NumInheritedFromBase = 0;
		int32 NumPrefabInstanceRoots = 0;
		int32 NumOverriddenProperties = 0;
		int32 NumEntitiesInExternalPackages = 0;
		bool bTruncated = false;

		struct FClassTally
		{
			int32 Count = 0;

			/** Only populated for classes that wrap an asset reference, so that a redundant population is visible */
			TSet<FString> DistinctAssets;
		};

		TMap<FString, FClassTally> ClassTallies;

		ENTITYEDITOR_API void TallyObject(const UObject* InObject, const FString& InReferencedAsset);
	};

	/**
	 * The one tree walk the prefab and the world tools share, so an entity description means the same thing whichever produced it.
	 * Appends to OutEntities; a caller walking several roots gets one flat array with a ParentId of -1 per root.
	 *
	 * @param Prefab The prefab whose default object is being walked, or null for a world walk.
	 * @param ChainSet The prefab's base prefabs, for telling inherited entities apart from nested instances. Empty for a world walk.
	 * @param HomePackage The package entities are expected to live in; anything elsewhere is reported as external.
	 */
	ENTITYEDITOR_API void WalkEntityTree(verse::entity* RootEntity, const UEntityPrefab* Prefab, const TSet<const UEntityPrefab*>& ChainSet,
		const UPackage* HomePackage, const FWalkOptions& Options, TArray<FSceneGraphEntityDescription>& OutEntities, FWalkCounters& Counters);

	/** Flattens the tallies into the reported array, most numerous first so the head of the list is the cost. */
	ENTITYEDITOR_API void EmitClassCounts(const FWalkCounters& Counters, TArray<FSceneGraphClassCount>& OutCounts, int32& OutTotal);
}
