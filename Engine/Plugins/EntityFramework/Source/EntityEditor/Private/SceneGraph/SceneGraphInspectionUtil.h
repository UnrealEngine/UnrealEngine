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

/** Helpers shared by the Scene Graph inspection tools: coverage gaps, handle structs, entity walks, override and archetype description. */
namespace UE::SceneGraphInspection
{
	/** Adds every gap of Other that Gaps does not list yet. */
	void AppendCoverageGaps(TArray<ESceneGraphCoverageGap>& Gaps, const TArray<ESceneGraphCoverageGap>& Other);

	/** The entity as the reflectable handle struct every tool hands back, with its friendly Verse name and class. */
	FSceneGraphEntityInfo MakeEntityInfo(verse::entity* Entity);

	/** The component as the reflectable handle struct every tool hands back, with its friendly Verse name and class. */
	FSceneGraphEntityComponentInfo MakeComponentInfo(verse::component* Component);

	/** The prefab as the reflectable handle struct every tool hands back, with its classes and contents root. Needs a generated class. */
	FSceneGraphPrefabInfo MakePrefabInfo(UEntityPrefab* Prefab);

	/** A scene graph root and the level it belongs to. The gather functions always set Level, it is null only when Root is a prefab default object. */
	struct FLevelRoot
	{
		ULevel* Level = nullptr;
		verse::entity* Root = nullptr;
	};

	/** The package the root is saved in: the level's when there is one, otherwise the root entity's own. */
	FString GetLevelPackageName(const FLevelRoot& LevelRoot);

	/** The scene graph root of every level of World that has one. Read-only: a level with no Scene Graph is skipped, not given a root. */
	TArray<FLevelRoot> GatherLevelRoots(UWorld& World);

	/** The level editor's world, or null when none is open. */
	UWorld* FindEditorWorld();

	/** GatherLevelRoots over the level editor's world. Empty when no level is open. */
	TArray<FLevelRoot> GatherEditorLevelRoots();

	/** True with OutRoots filled when a level open for editing has a scene graph. Otherwise raises and returns false. */
	bool RequireEditorLevelRoots(TArray<FLevelRoot>& OutRoots);

	/** True when Selected is a loaded, non-default entity whose ancestry reaches one of Roots; OutRoot then pairs that root's level with Selected. */
	bool ResolveEditorSubtree(const TArray<FLevelRoot>& Roots, verse::entity* Selected, FLevelRoot& OutRoot);

	/** The prefab whose compilation generated Class, or null for a native class. */
	UEntityPrefab* GetGeneratingPrefab(const UClass* Class);

	/** InObject itself when it is a class default object, else the nearest outer that is one, else null. */
	const UObject* FindOwningClassDefaultObject(const UObject* InObject);
	UObject* FindOwningClassDefaultObject(UObject* InObject);

	/** Depth-first visit of InRoot and its descendants. Invalid ownership stops the walk and is recorded in Gaps. */
	void VisitEntitySubtree(verse::entity* InRoot, TArray<ESceneGraphCoverageGap>& Gaps, TFunctionRef<void(verse::entity*)> Visitor);

	/** Counts entities, components and prefab instance roots under InRoot. A selected world prefab root counts, an asset CDO does not. */
	void CountSubtree(verse::entity* InRoot, int32& OutEntities, int32& OutComponents, int32& OutInstanceRoots,
		TSet<const UEntityPrefab*>* OutDistinctPrefabs, TArray<ESceneGraphCoverageGap>& Gaps);

	/** Asset registry filter for every entity prefab asset, unsaved in-memory ones included. */
	FARFilter MakePrefabFilter();

	/** True for a prefab's generated class path, "<Package>.<Prefab>_C", never for a native class path. Needs no load. */
	bool IsPrefabGeneratedClassPath(const FString& ClassPath);

	/**
	 * Reads the parent class off the asset registry tag UBlueprint writes, so nothing has to load. The path is empty
	 * when the tag is missing, and bOutDerivesFromPrefab tells a prefab's generated class from a native class.
	 */
	void ReadParentClassTag(const FAssetData& InAssetData, FString& OutParentClassPath, bool& bOutDerivesFromPrefab);

	/** Generated class path from the registry entry, no load. Inferred from the asset path (bOutInferred set) when the tag is missing. */
	void ReadGeneratedClassTag(const FAssetData& InAssetData, FString& OutClassPath, bool& bOutInferred);

	/** The access specifier of the object's package as text: Public, EpicInternal or Private. Empty for a null object. */
	FString GetAccessSpecifierString(const UObject* Object);

	/** The Verse path the prefab's class is reachable at, read from the asset registry. Empty without a registry entry. */
	FString GetVersePathString(const UEntityPrefab* InPrefab);

	/** Base prefabs of InPrefab, nearest first, stopping at the first native class. OutChainSet holds the same prefabs for membership tests. */
	void BuildParentChain(const UEntityPrefab* InPrefab, FSceneGraphPrefabParentChain& OutChain, TSet<const UEntityPrefab*>& OutChainSet);

	/** The operation's name as the override system spells it, "Unknown" for a value added since. */
	const TCHAR* OverriddenOperationToString(EOverriddenPropertyOperation Operation);

	/** The reported operation for a recorded one. Unset for None, which no entry lists, and for a value added since. */
	TOptional<ESceneGraphOverrideOperation> ToSceneGraphOverrideOperation(EOverriddenPropertyOperation Operation);

	/** The operation recorded on the object as a whole, or NotTracked when the object has no usable override tracking. */
	FString GetRootOverrideOperation(const UObject* Object);

	/** True for SubObjectsShadowing and Externalized, which record how an override was serialized rather than a change a creator made. */
	bool IsSerializationBookkeeping(ESceneGraphOverrideOperation Operation);

	/** Entries that name a property a creator changed: not the ancestors recorded on the way down to one, and not serialization bookkeeping. */
	int32 CountLeafOverrides(const TArray<FSceneGraphOverrideEntry>& InEntries);

	/** Fills DisplayName and the TopLevel* fields from Property, for a producer that already holds the reflected property. */
	void SetTopLevelProperty(FSceneGraphOverrideEntry& Entry, const FProperty& Property);

	/** The object's recorded overrides, minus removed container elements and anything below an always-overridden property. */
	void DescribeOverrides(UObject* InObject, FString& OutState, TArray<FSceneGraphOverrideEntry>& OutEntries);

	/** Read access of the Verse field that owns InObject, whether InObject declares that field, and the access resolved at the declaration. */
	void DescribeFieldAccess(const UObject* InObject, FSceneGraphVerseAccess& OutAccess, bool& bOutDeclaredHere,
		FSceneGraphFieldAccessInfo& OutInfo);

	/** Every non-transient property the object's class declares below InBase, as export text with its override state. */
	void DescribeProperties(const UObject* InObject, const UClass* InBase, TArray<FSceneGraphPropertyValue>& OutProperties);

	/** The first asset a reflected object or soft reference on InObject points at, or empty. */
	FString DescribeReferencedAsset(const UObject* InObject);

	/** Fills the Verse metadata block of OutDescription from the prefab's asset registry entry, marking coverage when it cannot. */
	void ReadPrefabVerseData(const UEntityPrefab* InPrefab, const FAssetData& AssetData, FSceneGraphPrefabDescription& OutDescription);

	/** Appends access and exposure findings to OutDescription from its Verse metadata, package and returned entities. */
	void LintPrefabDescription(const UEntityPrefab* InPrefab, FSceneGraphPrefabDescription& OutDescription);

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
		TArray<ESceneGraphCoverageGap> CoverageGaps;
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

		void TallyObject(const UObject* InObject, const FString& InReferencedAsset);
	};

	/**
	 * The one tree walk the prefab and the world tools share, so an entity description means the same thing whichever produced it.
	 * Appends to OutEntities; a caller walking several roots gets one flat array with a ParentId of -1 per root.
	 *
	 * @param Prefab The prefab whose default object is being walked, or null for a world walk.
	 * @param ChainSet The prefab's base prefabs, for telling inherited entities apart from nested instances. Empty for a world walk.
	 * @param HomePackage The package entities are expected to live in; anything elsewhere is reported as external.
	 */
	void WalkEntityTree(verse::entity* RootEntity, const UEntityPrefab* Prefab, const TSet<const UEntityPrefab*>& ChainSet,
		const UPackage* HomePackage, const FWalkOptions& Options, TArray<FSceneGraphEntityDescription>& OutEntities, FWalkCounters& Counters);

	/** Flattens the tallies into the reported array, most numerous first so the head of the list is the cost. */
	void EmitClassCounts(const FWalkCounters& Counters, TArray<FSceneGraphClassCount>& OutCounts, int32& OutTotal);

	/** Leaf overrides on the local and global transform values of a transform component; zero for any other object. */
	int32 CountPlacementOverrides(const UObject* Object, const TArray<FSceneGraphOverrideEntry>& Overrides);

	/**
	 * Builds an archetype report one source at a time: AddSource follows the object's archetype chain, recording every
	 * object once, and Finish links each record to its archetype's record. Caps and flags are the tool parameters.
	 */
	struct FArchetypeGraphBuilder
	{
		FSceneGraphArchetypeReport& Report;
		int32 MaxObjects;
		int32 MaxChainDepth;
		bool bIncludeOverrides;
		bool bIncludeProperties;
		TMap<UObject*, int32> ObjectIds;

		/** Each record's archetype by record id, read once so a chain is followed through this snapshot rather than the live objects. */
		TArray<UObject*> Archetypes;
		TSet<UObject*> SourceObjects;
		bool bObjectLimitReached = false;

		/** The record id of Object, adding its record when new; INDEX_NONE once MaxObjects is reached. */
		int32 Intern(UObject* Object);

		/** Adds Object as a source with its chain. Entity is the entity it was found under, null outside any entity. */
		void AddSource(UObject* Object, UBaseEntity* Entity, ESceneGraphArchetypeSourceRole Role);

		void Finish();
	};

	/**
	 * Appends to Report the archetype graph of the entities under Roots, depth-first, with their components and owned
	 * subobjects when asked. A zero MaxEntities or MaxObjects adds nothing and sets bTruncated when there was something.
	 */
	void BuildArchetypeGraph(const TArray<verse::entity*>& Roots, FSceneGraphArchetypeReport& Report, int32 MaxEntities, int32 MaxObjects,
		int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties);
}
