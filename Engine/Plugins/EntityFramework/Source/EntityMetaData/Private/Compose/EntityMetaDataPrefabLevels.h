// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The inheritance levels of an entity and the decisions taken from them, shared by compose and the readers of the store (Compose::Private).
 */

#pragma once

#include "Containers/Array.h"
#include "EntityClassMetaData.h"
#include "MetaData/EntityMetaDataIssue.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "EntityMetaDataStore.h"
#include "LoadingRules/EntityMetaDataHierarchyLoadingRules.h"
#include "UObject/TopLevelAssetPath.h"

class UEntityClassMetaData;

namespace UE::EntityMetaData::Compose::Private
{

/**
 * One prefab level of an entity: a prefab class, from the class chain of one of the prefabs the entity inherits from
 * (Compose::Private::FPrefabInheritanceChain::LevelPaths), whose template store holds the entity's counterpart template entity (TemplateEntityId).
 *
 * Gathered by MakePrefabLevels (FPrefabLevels::Levels); valid until the class metadata changes.
 *
 * All of them are gathered because an entity inherits from every prefab level.
 *   - The levels are gathered nearest first (the entity's direct archetype first); values fold the other way, farthest first.
 *   - Compose folds the entity's record over the composed record of the nearest level that has one, which already holds every farther level.
 *   - The child and tree checks ask each level what it says about the entity.
 *
 * Two classes are not levels:
 *   - a class whose template has no template entity for the entity is not a level of it;
 *   - the chain ends at the first class without metadata (a native or Verse class).
 *
 * Example: a prefab P_Truck, a prefab P_Garage whose template holds GarageTruck (an instance of P_Truck), and a map M:
 *   - the entity Truck_1, an instance of P_Truck placed in map M: one level, P_Truck, whose template entity for Truck_1 is P_Truck's class
 *     default object Default__P_Truck_C (Truck_1 is the prefab instance root itself);
 *   - the entity Garage_1.GarageTruck, where Garage_1 is an instance of P_Garage placed in map M: two levels, nearest first: P_Garage
 *     (template entity Default__P_Garage_C.GarageTruck, the GarageTruck of P_Garage's template), then P_Truck (template entity
 *     Default__P_Truck_C, because GarageTruck is itself an instance of P_Truck).
 */
struct FPrefabLevel
{
	/**
	 * The prefab the entity inherits from at this level: the prefab's class metadata (template store, parent class, package state).
	 */
	const FEntityClassMetaData* PrefabMetaData = nullptr;

	/**
	 * The entity's counterpart template entity in the prefab's template store, found by the names from the prefab instance root of this level's
	 * template path down to the entity (Compose::Private::FPrefabLevelPath::TemplateEntityPath).
	 */
	FEntityMetaDataId TemplateEntityId;

	/**
	 * The child entities this level removed.
	 *
	 * Results:
	 *   - from its record when the entity saves its children in its own package (FEntityMetaDataStore::FindOwnRemovedEntities);
	 *   - from its removal placeholders when it saves them in their own packages, matched as loading matches them
	 *     (HierarchyLoadingRules::DoesRemovalPlaceholderRemoveChild);
	 *   - one or the other, never both: the store gives each only by whether the entity saves its children in their own packages
	 *     (FindOwnRemovedEntities, FindRemovalPlaceholderPaths).
	 *
	 * Example: a prefab P_Truck with a child entity Trailer, and a prefab P_TruckLite derived from P_Truck that deletes Trailer:
	 *   - the P_TruckLite level holds [Trailer], from P_TruckLite's record;
	 *   - or, when P_TruckLite saves its children in their own packages, from the removal placeholder naming Trailer's archetype.
	 */
	TArray<FName, TInlineAllocator<2>> RemovedEntities;

	/**
	 * Whether this level's template entity saved its owned entities array whole (FEntityMetaDataRecordDecoded::bOwnedEntitiesWhole).
	 *
	 * It matters because loading takes the array as this level saved it, so this level's template children are the entity's children from
	 * this level on, whatever the farther levels add or remove.
	 *
	 * Example: a prefab P_Garage whose template holds GarageTruck, an instance of a prefab P_Truck with a child Kept, overridden whole in
	 * P_Garage; P_Truck then loses Kept and gains Added, and only P_Truck is saved. Garage_1 is an instance of P_Garage:
	 *   - GarageTruck's P_Garage level is whole;
	 *   - Garage_1.GarageTruck has Kept and no Added, as loading gives it.
	 */
	bool bOwnedEntitiesWhole = false;

	/** The class's template store: every template entity of the prefab, read and composed. */
	const FEntityMetaDataStore& GetTemplates() const
	{
		return PrefabMetaData->Templates;
	}

	/** Whether this level deleted the child InName, inline or by a removal placeholder. */
	bool RemovesEntity(FName InName) const
	{
		return RemovedEntities.Contains(InName);
	}
};

/** What the levels of an entity decide about one of its child names; see FInheritedChildEntity::GetState. */
enum class EInheritedChildEntity : uint8
{
	/** No level has a template child of the name, removes it, or saved its owned entities array whole. */
	NotInAnyLevel,

	/**
	 * The deciding level excludes the name: it removed the child (inline or by a removal placeholder), or it saved its owned entities array
	 * whole without a child of the name.
	 */
	Excluded,

	/** The deciding level has a template child of the name (FInheritedChildEntity::TemplateChildId). */
	Found,
};

/** The inherited child entity of a child name, as the nearest level that decides about the name gives it; see FindInheritedChildEntity. */
struct FInheritedChildEntity
{
	/**
	 * The index, in the levels given to FindInheritedChildEntity, of the nearest level that has a template child of the name, removed the
	 * child, or saved its owned entities array whole; INDEX_NONE when no level does.
	 *
	 * It is only valid for those same levels: a reader indexes the array it passed in, and only when the state is Found, so the index is in
	 * range by construction and the array's own range check covers a mistake.
	 */
	int32 DecidingLevelIndex = INDEX_NONE;

	/** The deciding level's template child of the name: set only when the state is Found. */
	FEntityMetaDataId TemplateChildId;

	/** NotInAnyLevel without a deciding level, Found with a template child, Excluded otherwise. */
	EInheritedChildEntity GetState() const
	{
		if (DecidingLevelIndex == INDEX_NONE)
		{
			return EInheritedChildEntity::NotInAnyLevel;
		}
		return TemplateChildId.IsSet() ? EInheritedChildEntity::Found : EInheritedChildEntity::Excluded;
	}
};

/**
 * The inherited child entity of the name InChildName: what the nearest level that decides about the name gives.
 *
 * Results:
 *   - Found: the deciding level has a template child of the name;
 *   - Excluded: the deciding level removed the child, or saved its owned entities array whole without a child of the name;
 *   - NotInAnyLevel: no level decides about the name;
 *   - "nearest" follows the FPrefabLevels::Levels order: the outermost instance's prefab chain first, each chain most derived first.
 *
 * This decision is shared by:
 *   - the decision for a child with its own record (ExistsWhenLoaded: loading has no archetype for an inherited child the nearest deciding
 *     level removed);
 *   - the one for a template-only child (GetResolvedChildren).
 *
 * The nearest deciding level wins, because a removal stops the walk rather than filtering the answer of a farther level. A middle level may
 * remove a child that a nearer level re-added under the same name, and the writer records no "un-remove" for it.
 *
 * A level that saved its owned entities array whole (FPrefabLevel::bOwnedEntitiesWhole) decides about every name: Found when it has a
 * template child of the name, otherwise Excluded. Loading takes that level's array as saved.
 *
 * Example: a prefab P_Truck with a child entity Trailer; a prefab P_TruckLite derived from P_Truck removes Trailer; a prefab P_TruckLong
 * derived from P_TruckLite adds a new child named Trailer. For an instance of P_TruckLong:
 *   - the nearest level, P_TruckLong, has the template child Trailer, so P_TruckLong decides: Found;
 *   - the removal in P_TruckLite, a farther level, is never reached.
 */
FInheritedChildEntity FindInheritedChildEntity(TConstArrayView<FPrefabLevel> InLevels, FName InChildName);

/**
 * The prefab levels of one entity, gathered once from its chain (MakePrefabLevels), with what compose and the readers decide from them.
 *
 * The entity is the one whose inheritance chain was passed to MakePrefabLevels; the caller keeps the levels next to that chain. An entity
 * that inherits from a prefab, directly or through an ancestor, has levels when a prefab of its chain has its counterpart template entity:
 * a prefab instance, an entity of an instance's template, a nested instance, and a template entity of a prefab being composed (its levels
 * are then the parent prefabs that have its counterpart, and the prefabs of the instances it is inside). Levels is empty otherwise: an
 * entity inside no instance, an entity an instance's own level added (no prefab has its counterpart), or an instance whose prefab's
 * metadata cannot be read (HasUnreadableParentClass, FPrefabInheritanceChain::bInnerPrefabInstanceRootUnreadable).
 *
 * Results:
 *   - the level the entity's inherited record comes from;
 *   - whether a parent class of the levels' chains cannot be read;
 *   - the children the entity's own level removed.
 *
 * They are gathered in two places:
 *   - compose gathers the levels once per entity, after the entity's parent is composed, for the entity's record fold and its hierarchy issues;
 *   - a reader gathers them once for its call.
 *
 * They are gathered because composing needs more than the record to decide whether folding is allowed (DecideComposeMode):
 *   - which level the record came from, so that no nearer level is unknown;
 *   - whether that level is BaseUnavailable;
 *   - whether a prefab instance root or a parent class could not be read.
 *
 * The levels live as long as the chain they are gathered from (see FPrefabInheritanceChain's lifetime note): each level points
 * into UEntityClassMetaData's cache.
 *
 * Example: Truck_1, an instance of a prefab P_Truck in a map M, where P_Truck's template has a record for its root:
 *   - Levels [P_Truck];
 *   - InheritedRecordLevelIndex 0 (P_Truck is Truck_1's only level);
 *   - FirstUnreadableParentClassLevelIndex INDEX_NONE.
 */
struct FPrefabLevels
{
	/**
	 * Every prefab level of the entity (FPrefabLevel), nearest first.
	 *
	 * Results:
	 *   - the class chain of each of the chain's level paths, in order: the outermost prefab instance first, the entity's innermost prefab
	 *     instance last (see FPrefabInheritanceChain::LevelPaths);
	 *   - each chain most derived first;
	 *   - so Levels[i + 1] is the next farther level after Levels[i]: the counterpart in the parent prefab of Levels[i]'s prefab, or, after the
	 *     last class of one instance's chain, the next instance's prefab;
	 *   - compose folds the other way, farthest first: the entity's record goes over the composed record of the nearest level that has one
	 *     (InheritedRecordLevelIndex), which already holds every farther level.
	 *
	 * Four inline levels cover a prefab derived from a prefab derived from a prefab without touching the heap.
	 *
	 * Read by SelectInheritedRecord, DecideComposeMode, DecideHierarchyIssues, ExistsWhenLoaded and Read::GetResolvedChildren (through
	 * FindInheritedChildEntity), DecideTemplateOnlyIssues, Read::FindComposedMetaData, Read::Private::GetComposedRemovedSubObjects, and by
	 * tools that show an entity's levels, class, removed children or metadata structs.
	 */
	TArray<FPrefabLevel, TInlineAllocator<4>> Levels;

	/**
	 * Where in Levels the first parent class of one of the chains the levels come from whose metadata cannot be read (see
	 * GatherClassChainLevels) would stand; INDEX_NONE when every parent class can be read.
	 *
	 * Such a class makes what it gives missing, so an entity reading these levels reads BaseUnavailable (HasUnreadableParentClass). The
	 * levels from this index on are farther than that unknown class, so what they say about a child of the entity may be overruled by it.
	 *
	 * Example: Truck_1, an instance of a prefab P_TruckLite derived from a prefab P_Truck saved cooked for editor (P_Truck's metadata cannot be
	 * read): Levels [P_TruckLite], index 1 (P_TruckLite is nearer than P_Truck; nothing is farther than P_Truck here).
	 *
	 * Read by ExistsWhenLoaded (HierarchyLoadingRules::FChildEntityCreationFacts::bNearerLevelUnreadable).
	 */
	int32 FirstUnreadableParentClassLevelIndex = INDEX_NONE;

	/**
	 * Index into Levels of the nearest level that has a record for the entity (a saved record element, whatever its composed value), the level
	 * the entity's inherited record comes from (FindInheritedRecord); INDEX_NONE when no level has one.
	 *
	 * Read by FindInheritedRecord (SelectInheritedRecord, KeepsExportClassesTheRecordLacks), DecideComposeMode and DecideHierarchyIssues.
	 */
	int32 InheritedRecordLevelIndex = INDEX_NONE;

	/**
	 * The child entities the entity's own level removed, when it removed any (FEntityMetaDataStore::FindOwnRemovedEntities). Null for a
	 * template-only entity, which wrote nothing.
	 *
	 * Kept apart from the levels' removals because enumeration needs it as the nearest *level* rather than as part of a composed set: see
	 * GetResolvedChildren.
	 *
	 * Read by Read::GetResolvedChildren and Read::Private::GetComposedRemovedSubObjects.
	 */
	const TArray<FName>* OwnRemovedEntities = nullptr;

	/**
	 * Whether a parent class of one of the chains the levels come from cannot be read (FirstUnreadableParentClassLevelIndex): what it gives
	 * is missing, so an entity reading these levels reads BaseUnavailable.
	 *
	 * Read by DecideComposeMode, ExistsWhenLoaded, and by FlagHierarchyIssues and DecideTemplateOnlyIssues for an entity without a record of
	 * its own (FHierarchyIssueFacts::bInheritedLevelsIncomplete).
	 */
	bool HasUnreadableParentClass() const
	{
		return FirstUnreadableParentClassLevelIndex != INDEX_NONE;
	}

	/**
	 * The composed record of the level InheritedRecordLevelIndex names for the entity; null when no level has a record for it. Nothing is
	 * composed here: the level's template store is composed already (see UEntityClassMetaData::FindOrLoad).
	 */
	const FEntityMetaDataComposedRecord* FindInheritedRecord() const
	{
		if (InheritedRecordLevelIndex == INDEX_NONE)
		{
			return nullptr;
		}
		const FPrefabLevel& Level = Levels[InheritedRecordLevelIndex];
		ensureMsgf(!Level.GetTemplates().IsComposeDirty(Level.TemplateEntityId), TEXT("Entity metadata: an inherited record was read from a template entity still to compose"));
		return Level.GetTemplates().FindComposedRecord(Level.TemplateEntityId);
	}
};

/**
 * The levels of InEntityChain (FPrefabLevels).
 *
 * Results:
 *   - the class chain of each of InEntityChain's level paths, in order (GatherClassChainLevels);
 *   - the nearest level with a record for the entity;
 *   - the children the entity's own level removed.
 *
 * This is the one way the levels of an entity are gathered. Compose makes the chain of the entity it composes first (MakeInheritanceChain);
 * the readers pass the chain they read.
 */
FPrefabLevels MakePrefabLevels(const FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData);

using HierarchyLoadingRules::EClassLoadResult;

/** HierarchyLoadingRules::DecideClassLoadResult, cached for one compose. */
struct FClassLoadResultCache
{
	UEntityClassMetaData* ClassMetaData = nullptr;
	TMap<FTopLevelAssetPath, EClassLoadResult> Cached;

	EClassLoadResult Get(const FTopLevelAssetPath& InClassPath)
	{
		if (InClassPath.IsNull() || ClassMetaData == nullptr)
		{
			return EClassLoadResult::Found;
		}
		if (const EClassLoadResult* Found = Cached.Find(InClassPath))
		{
			return *Found;
		}
		const EClassLoadResult Result = HierarchyLoadingRules::DecideClassLoadResult(InClassPath, *ClassMetaData);
		Cached.Add(InClassPath, Result);
		return Result;
	}
};

/** How a record relative to a prefab is composed; see DecideComposeMode. */
enum class EComposeMode : uint8
{
	/** Onto the inherited value, or onto nothing when the levels hold none for the entity (its counterpart template entities had nothing to record). */
	OntoInherited,

	/** Not composed: no level can be composed onto, and a fold would only guess. The composed record is left empty. */
	CannotCompose,

	/** Only what the entity's own level added, as loading does with a placeholder class (EIssue::PlaceholderClass). */
	OwnAdditionsOnly,
};

/**
 * How a record is composed (EComposeMode).
 *
 * Results:
 *   - the mode (EComposeMode);
 *   - bOutBaseUnavailable, for the caller to flag: true when the record was written against a base the metadata cannot read while loading
 *     builds the entity normally.
 *
 * InEntityChain is the entity's chain (MakeInheritanceChain) and InLevels its levels (MakePrefabLevels). InInherited is the record
 * SelectInheritedRecord selected, null when no level has one. The entity is inside a readable prefab instance when its chain has level paths.
 *
 * A missing base is flagged instead of folded over, because folding the record over a base that is missing would give the class defaults
 * wearing this level's overrides, a guess no consumer could tell from the real value.
 *
 * BaseUnavailable (CannotCompose) when:
 *   - a prefab instance root closer to the entity in the tree than the ones the levels come from (the entity itself, or an ancestor: a
 *     nested prefab's instance) has a class loading finds, in memory or on disk only (a prefab cooked for editor), but its metadata cannot
 *     be read: the farthest levels are missing (FPrefabInheritanceChain::bInnerPrefabInstanceRootUnreadable, IsPrefabClassUnreadable);
 *   - a parent class of a chain the levels come from is found by loading but its metadata cannot be read: what it gives is missing
 *     (FPrefabLevels::HasUnreadableParentClass);
 *   - the inherited value comes from a level that is BaseUnavailable itself: as unknown as that level;
 *   - a level nearer than the one the inherited value comes from (all the levels when none has a record for the entity) is a prefab saved
 *     without metadata, or a level whose record the scan could not use (HasLevelWithUnknownMetaData);
 *   - the record is relative to a prefab, yet no class of the entity or of an ancestor gives metadata (UEntityClassMetaData::FindOrLoad
 *     finds none, and none is a prefab loading finds whose metadata cannot be read, the first bullet), while loading finds every one of those
 *     classes.
 *       - Example: an instance-only class redirect from the class of a prefab P_Truck to the plain entity class, and Truck_1, an instance
 *         of P_Truck: Truck_1's record, written relative to P_Truck, has no prefab to compose onto.
 *
 * Decided over the tree instead (TryDecideComposeModeFromClasses: first for an entity inside a readable prefab instance, else after the
 * unreadable prefab instance root check):
 *   - loading cannot find the entity's class: ClassMissing, or PlaceholderClass with only this level's additions (OwnAdditionsOnly);
 *   - loading cannot find an ancestor's class: the entity is inside one loading does not create, or a template child of a placeholder;
 *   - this holds with a prefab instance root whose metadata is read too: a prefab whose parent class loading cannot find fails with it.
 *
 * A record that is a whole value (not relative to a prefab) is decided here only when loading merges it with an inherited entity of its
 * name (see SelectInheritedRecord): that entity is then its base.
 *
 * Pinned by: Parity.ClassRedirectKinds (InstanceOnlyEntityClass).
 */
EComposeMode DecideComposeMode(const FPrefabInheritanceChain& InEntityChain, const FPrefabLevels& InLevels, const FEntityMetaDataComposedRecord* InInherited, FClassLoadResultCache& InOutClassLoadResults, bool& bOutBaseUnavailable);

/**
 * The children InEntityChain's own record removes with removal placeholders. An entity that saves its owned entities in packages of their own
 * leaves one placeholder per removed child.
 *
 * Results:
 *   - OutNames: the child's name for each placeholder that matches the child's archetype, as loading matches it
 *     (HierarchyLoadingRules::DoesRemovalPlaceholderRemoveChild);
 *   - empty for a template-only entity, which has no record.
 *
 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child Trailer, saves its owned entities in their own packages and
 * deletes Trailer:
 *   - OutNames is [Trailer] (Truck_1's package folder holds a removal placeholder naming Trailer's archetype).
 */
void GetOwnRemovalPlaceholderEntities(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<FName>& OutNames);

/**
 * The record an entity's own record InLevelRecord composes onto (ComposeRecord).
 *
 * Results:
 *   - the inherited record of the entity's levels InLevels (FPrefabLevels::FindInheritedRecord);
 *   - null when InLevelRecord has no base there;
 *   - bOutHasBase: whether InLevelRecord has a base at all, which the compose then decides on (DecideComposeMode).
 */
const FEntityMetaDataComposedRecord* SelectInheritedRecord(const FPrefabLevels& InLevels, const FEntityMetaDataSavedRecord& InLevelRecord, UEntityClassMetaData* InClassMetaData, bool& bOutHasBase);

/** What decides an entity's hierarchy issues besides what its parent passes down and its levels; see DecideHierarchyIssues. */
struct FHierarchyIssueFacts
{
	/**
	 * The issue that removes the entity and its descendants, passed down from an ancestor loading does not create or decided for
	 * the entity as its parent's child (GatherParentEntityFacts): TemplateChildMissing or ClassMissing; None for an entity loading creates.
	 */
	EIssue Dropped = EIssue::None;

	/**
	 * Whether the entity's parent is BaseUnavailable (GatherParentEntityFacts). Under an entity whose base is unknown everything is unknown, its own
	 * records included: what it inherits, where it is, which children it has. DecideHierarchyIssues then adds BaseUnavailable.
	 */
	bool bParentEntityBaseUnavailable = false;

	/**
	 * Whether loading creates the entity as its parent's child cannot be told from the metadata
	 * (HierarchyLoadingRules::EEntityCreatedOnLoad::Unknown, GatherParentEntityFacts): the entity is kept, not dropped, and DecideHierarchyIssues
	 * adds BaseUnavailable, which every entity under it inherits.
	 */
	bool bCreationUnknown = false;

	/** Whether loading finds the entity's class: asked only when nothing drops the entity, and read only then. */
	EClassLoadResult ClassLoadResult = EClassLoadResult::Found;

	/**
	 * Whether the entity has an override record of its own. Composing such a record decides BaseUnavailable for it (DecideComposeMode);
	 * an entity without one reads its record from the nearest level that has one, so it is decided here, the same way.
	 */
	bool bHasOwnRecord = false;

	/**
	 * For an entity without a record of its own: whether some level the entity inherits from is missing. Set when a prefab instance root
	 * closer to the entity in the tree than the ones its levels come from cannot be read (FPrefabInheritanceChain::bInnerPrefabInstanceRootUnreadable),
	 * when a parent class of a chain its levels come from cannot be read (FPrefabLevels::HasUnreadableParentClass), or, for a template-only
	 * entity, when its own class is a prefab whose metadata cannot be read (IsPrefabClassUnreadable).
	 */
	bool bInheritedLevelsIncomplete = false;
};

/**
 * What an entity's parent hands down to it, from the parent's issues InParentEntityIssues.
 *
 * Results, into OutFacts (Dropped, bParentEntityBaseUnavailable, bCreationUnknown):
 *   - what drops the parent drops the entity and its descendants (TemplateChildMissing, ClassMissing);
 *   - else TemplateChildMissing when loading does not create the entity as the parent's child (HierarchyLoadingRules::DoesLoadingCreateChildEntity):
 *       - a parent created with a placeholder class has no template: only a child its own level added is created (InIsAddedAtItsOwnLevel,
 *         from the entity's own record; unknown when bInOwnRecordUnreadable);
 *       - any other parent creates it when InIsCreatedAsChild says so (from the parent's levels or the entity's own, asked only then);
 *   - bCreationUnknown instead of TemplateChildMissing when that answer is Unknown (a fact it rests on cannot be read);
 *   - a parent whose base is unknown (BaseUnavailable) makes the entity unknown too.
 *
 * It is shared so that FlagHierarchyIssues (the store's records) and GetResolvedEntityIssues (an entity only a template has) decide the same way.
 */
void GatherParentEntityFacts(EIssue InParentEntityIssues, TFunctionRef<HierarchyLoadingRules::EEntityCreatedOnLoad()> InIsCreatedAsChild, TFunctionRef<bool()> InIsAddedAtItsOwnLevel, bool bInOwnRecordUnreadable, FHierarchyIssueFacts& OutFacts);

/**
 * The compose-time issues decided over the tree for one entity, from InFacts and the entity's levels InLevels.
 *
 * Results:
 *   - the dropping issue passed down (TemplateChildMissing, ClassMissing);
 *   - BaseUnavailable when the parent is BaseUnavailable (FHierarchyIssueFacts::bParentEntityBaseUnavailable), or when whether loading creates the entity
 *     cannot be told (FHierarchyIssueFacts::bCreationUnknown);
 *   - ClassMissing or PlaceholderClass, from whether loading finds its class. A placeholder class has no template, so only the children the
 *     entity's own level added are created;
 *   - RecordMissing when no level has a record for it: neither its own (FHierarchyIssueFacts::bHasOwnRecord) nor one of its levels
 *     (FPrefabLevels::InheritedRecordLevelIndex);
 *   - InheritsStaleRecord when a level it folds from is stale;
 *   - for an entity without a record of its own:
 *     - BaseUnavailable when the record the entity reads is as unknown as DecideComposeMode finds a composed one (some level the entity
 *       inherits from missing, FHierarchyIssueFacts::bInheritedLevelsIncomplete; the level it reads from BaseUnavailable itself; or a nearer
 *       level with unknown metadata, HasLevelWithUnknownMetaData);
 *     - NotRepresentable when the level it reads its record from, or a nearer level, is NotRepresentable (a nearer level without a record
 *       may be renamed on load: the record then lands under another name).
 *
 * It is shared by the callers of GatherParentEntityFacts, for the same reason (they then decide the same way).
 */
EIssue DecideHierarchyIssues(const FHierarchyIssueFacts& InFacts, const FPrefabLevels& InLevels);

} // namespace UE::EntityMetaData::Compose::Private
