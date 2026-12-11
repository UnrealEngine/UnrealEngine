// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Kismet/KismetSystemLibrary.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "UObject/Class.h"

class UBaseEntity;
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

/** Shared by every Scene Graph scripting tool: handle structs and resolvers, level roots, class checks and the entity tree walk. */
namespace UE::SceneGraphScripting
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

	/** The level editor's world; raises and returns null when none is open. */
	UWorld* GetEditorWorld();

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

	/** The first asset a reflected object or soft reference on InObject points at, or empty. */
	FString DescribeReferencedAsset(const UObject* InObject);

	/** True for an entity or component of a Verse prefab's template: the asset's contents under its class default object. */
	bool IsVersePrefabTemplate(const UObject* Object);

	/**
	 * True for an object a tool may edit. Raises and returns false for a class default or archetype object outside a prefab
	 * template, and for an object in a /Script or transient package.
	 */
	bool IsEditableSceneObject(const UObject* Object, const FString& Path);

	/** True for a root the engine owns: a level entity, a level's root entity or the top root entity of a world. */
	bool IsEngineOwnedRoot(verse::entity* Entity);

	/** True for an entity inherited from the prefab. The instance's own root is archetyped to the class CDO, so it is not one. */
	bool IsInheritedPrefabMember(const verse::entity* Entity);

	/** The top of the entity's own hierarchy: the level's root entity, or the prefab template root carrying RF_ClassDefaultObject. */
	verse::entity* GetHierarchyRoot(verse::entity* Entity);

	/**
	 * The handle as the concrete Verse entity: non-null, a verse::entity and not pending deletion. Null on rejection (raised).
	 * Archetypes are admitted: a prefab's own contents are as valid a subject as a placed instance.
	 */
	verse::entity* ResolveEntity(UBaseEntity* BaseEntity);

	/** ResolveEntity, narrowed to an editable scene object. Null on rejection (raised). */
	verse::entity* ResolveEditableEntity(UBaseEntity* BaseEntity);

	/** The storage row holding the entity's editor visibility. InvalidRowHandle on rejection (raised): no world, or a row not filled in yet. */
	UE::Editor::DataStorage::RowHandle ResolveVisibilityRow(const verse::entity& Entity);

	/** Adds the rows the Outliner eye changes: each entity's row and every row below it. False on rejection (raised). */
	bool GatherVisibilityRows(const TArray<verse::entity*>& Entities, UE::Editor::DataStorage::FRowHandleArray& OutRows);

	/** The nearest ancestor that is a prefab instance root, or null. A looping or invalid parent chain ends the search. */
	const verse::entity* FindEnclosingInstanceRoot(const verse::entity* Entity);

	/** The engine's object-name deny list minus the space, which resolves fine in an entity name. */
	FString GetInvalidEntityNameChars();

	/** True for a class the editor's class pickers offer: not hidden, not superseded and not a Blueprint skeleton. */
	bool IsOfferedClass(const UClass* Class);

	/** True unless a host registered a global Class Viewer filter that rejects Class. */
	bool IsClassAllowed(const UClass* Class);

	/** How strictly a class argument is checked. */
	enum class EClassUse : uint8
	{
		/** For an object that already exists: any concrete class of the right kind. */
		Existing,
		/** For a new object: the class must also be one the editor offers and the host allows. */
		New,
	};

	/**
	 * The class as the Verse type it must be, or null (raised). ExtraOfferedClass is a hidden class accepted anyway.
	 * TSubclassOf<> only guarantees the reflectable base, and the engine create/attach paths check()-crash on a null or abstract class.
	 */
	template <typename VerseType>
	TSubclassOf<VerseType> ResolveClass(UClass* Class, const TCHAR* Kind, EClassUse Use, const UClass* ExtraOfferedClass = nullptr)
	{
		if (!Class)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No %s class was provided."), Kind));
			return nullptr;
		}
		const TSubclassOf<VerseType> VerseClass = Class;
		if (!VerseClass)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("The class '%s' is not a Verse Scene Graph %s class."), *Class->GetPathName(), Kind));
			return nullptr;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The %s class '%s' is abstract."), Kind, *Class->GetPathName()));
			return nullptr;
		}
		if (Use == EClassUse::Existing)
		{
			return VerseClass;
		}

		// Superseded goes first because the generator also stamps the hidden flags on a dead Verse class, which is merely out of date.
		// The last arm is unconditional, so a term added to IsOfferedClass still refuses.
		if (!IsOfferedClass(Class) && Class != ExtraOfferedClass)
		{
			if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' has been superseded by a newer compiled version; re-list the classes to get the current one."),
					*Class->GetPathName()));
			}
			else if (Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' is an engine-internal %s class that the editor does not offer; pick one the matching List tool reports."),
						*Class->GetPathName(), Kind));
			}
			else
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' is a Blueprint skeleton %s class, not the compiled one; pick one the matching List tool reports."),
						*Class->GetPathName(), Kind));
			}
			return nullptr;
		}
		if (!IsClassAllowed(Class))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("The %s class '%s' is not allowed to be used here."), Kind, *Class->GetPathName()));
			return nullptr;
		}
		return VerseClass;
	}

	/**
	 * The concrete subclasses of BaseClass the create and attach tools accept: loaded classes united with the asset registry's,
	 * filtered by NameFilter and capped at MaxResults.
	 */
	FSceneGraphClassList ListSceneGraphClasses(UClass* BaseClass, const FString& NameFilter, int32 MaxResults);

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

	/** FWalkOptions from the tool parameters, in their declared order. */
	FWalkOptions MakeWalkOptions(int32 MaxDepth, int32 MaxEntities, bool bIncludeOverrides, bool bDescendIntoNestedInstances,
		bool bIncludeProperties, bool bIncludeSubobjects, bool bWorld);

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
}
