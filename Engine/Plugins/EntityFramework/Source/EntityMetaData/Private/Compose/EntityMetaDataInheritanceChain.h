// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The prefab inheritance chain of an entity: what compose folds for the entity, and the readers read through.
 */

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "EntityMetaDataStore.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"

class UEntityClassMetaData;

namespace UE::EntityMetaData
{

struct FEntityClassMetaData;

/**
 * The path of a template entity in a prefab's template store: the names leading from the prefab's class default object (the root, not
 * included) down to the template entity, outermost first; empty for the root itself (FPrefabLevelPath::TemplateEntityPath).
 */
using FTemplateEntityPath = TArray<FName, TInlineAllocator<8>>;

/** A view of a template entity path (FTemplateEntityPath), to pass one. */
using FTemplateEntityPathView = TConstArrayView<FName>;

} // namespace UE::EntityMetaData

namespace UE::EntityMetaData::Compose::Private
{

/**
 * One prefab level of an entity's inheritance chain, unresolved: a prefab the entity inherits from, and where the entity's counterpart sits in
 * that prefab's template (its class default object and every template entity under it). The counterpart is the template entity loading gives
 * the entity as its archetype at that level; once found, it is FPrefabLevel::TemplateEntityId.
 *
 * Example: a prefab P_Truck whose template has a child entity Cab, and Truck_1, an instance of P_Truck placed in a map M. For Truck_1.Cab:
 * PrefabMetaData P_Truck, TemplateEntityPath [Cab] (the counterpart is the template entity Default__P_Truck_C.Cab).
 */
struct FPrefabLevelPath
{
	/**
	 * The prefab the entity inherits from: the prefab's class metadata (template store, parent class, package state). It is the class of a
	 * prefab instance root around the entity (the entity itself or one of its ancestors). The prefab's parent prefabs are not listed: each is
	 * walked from this prefab when the levels are gathered (FPrefabLevel).
	 *
	 * Points into UEntityClassMetaData's cache (see FPrefabInheritanceChain's lifetime note).
	 */
	const FEntityClassMetaData* PrefabMetaData = nullptr;

	/**
	 * The names leading from the prefab's class default object (the root of its template store, not included) down to the entity's
	 * counterpart template entity, outermost first; empty when the counterpart is the root itself.
	 *
	 * Example: for Truck_1.Cab.Seat, where Truck_1 is an instance of a prefab P_Truck: [Cab, Seat] (the template entity
	 * Default__P_Truck_C.Cab.Seat). For Truck_1: [].
	 */
	FTemplateEntityPath TemplateEntityPath;
};

/**
 * The prefab inheritance chain of one entity: the prefab levels compose folds for the entity, nearest first, each with the entity's
 * counterpart (FPrefabLevelPath), for a store entity or an entity only a class template has.
 *
 * It is used in two places:
 *   - compose needs it in class template stores too: the levels of a template entity are found the same way (MakeInheritanceChain), and
 *     composing a world's record folds them;
 *   - internal to the compose and read stages: a consumer outside the module never holds a chain, a reader builds the entity's chain for
 *     each call.
 *
 * A chain is not just store entities, because a store's tree is built from the exports its packages hold.
 *   - A child added to a prefab after a placing map was saved is not in that map's store, and has no id to return.
 *   - Yet loading the map creates the child from the class default object.
 *   - The store is not stale about the child but silent: rereading the map does not invent a store entity for the child.
 *
 * A chain is a value for the call that built it, never kept across calls.
 *   - The classes of LevelPaths point into UEntityClassMetaData's cache, which drops classes when a prefab package (or a package in the
 *     prefab's folder) is saved or deleted, and when the generated structs are dropped (a Verse rebuild, a record rules change).
 *   - A call that builds a chain holds the metadata in use (FMetaDataUseScope) while it reads the chain, so no drop runs before the call
 *     returns.
 *   - Like the class pointers, Store is valid only for the call that built the chain.
 *   - Keep a handle of the entity instead of a chain.
 *
 * Example: a prefab P_Truck gains a child entity Trailer after a map M that places Truck_1, an instance of P_Truck, was saved.
 *   - Map M's store has no store entity for Truck_1.Trailer.
 *   - Truck_1.Trailer's chain has no StoreEntityId and one level path: PrefabMetaData P_Truck, TemplateEntityPath [Trailer] (Trailer's values
 *     come from its counterpart template entity Default__P_Truck_C.Trailer).
 */
struct FPrefabInheritanceChain
{
	/**
	 * The entity's object name, the last segment of its path (Cab for ...Garage_1.GarageTruck.Cab). With its parent it identifies the entity; each
	 * level path is the chain of these names from the prefab's root down to the entity.
	 *
	 * The name is stable across levels because an instance cannot rename an inherited child, and a prefab renaming a child drops that child
	 * from the prefab's instances (KEB_InheritedChildNeedsTemplateChild).
	 */
	FName Name;

	/**
	 * The store the chain was built from, the one StoreEntityId indexes. Set by every function that makes a chain; null only in a default
	 * chain.
	 */
	const FEntityMetaDataStore* Store = nullptr;

	/**
	 * The entity's id in Store, the store the chain was made from. Unset for an entity that store does not hold (template-only), whose
	 * counterparts are found per prefab level (FPrefabLevel::TemplateEntityId) in each prefab's own template store.
	 */
	FEntityMetaDataId StoreEntityId;

	/**
	 * Every prefab the entity inherits from, with the path of the entity's counterpart in each prefab's template store, nearest first.
	 *
	 * Results:
	 *   - the outermost prefab instance's prefab first (its template entity is the entity's direct archetype);
	 *   - the prefab of the entity's innermost prefab instance last;
	 *   - the levels are gathered in this order (FPrefabLevel, nearest level first); compose folds their values the other way, farthest first;
	 *   - empty when neither the entity nor an ancestor is a prefab instance (only a prefab whose package could be read counts:
	 *     UEntityClassMetaData::FindOrLoad).
	 *
	 * This order follows loading, which makes an entity's archetype the entity of the same name under the archetype of the entity's outer
	 * (UObjectArchetype.cpp). For an entity in a prefab instance that sits in another prefab's template, the containing prefab's template
	 * holds the entity's direct archetype, which already has the inner prefab's values with the containing prefab's changes on top.
	 *
	 * Example: a prefab P_Truck whose template has a child entity Cab; a prefab P_Garage whose template holds GarageTruck, an instance of
	 * P_Truck; Garage_1, an instance of P_Garage placed in a map M. For Garage_1.GarageTruck.Cab, 2 entries:
	 *   [0] PrefabMetaData P_Garage, TemplateEntityPath [GarageTruck, Cab]: the counterpart is P_Garage's template entity GarageTruck.Cab,
	 *       Cab's direct archetype, with P_Truck's values and P_Garage's changes;
	 *   [1] PrefabMetaData P_Truck, TemplateEntityPath [Cab]: GarageTruck is an instance of P_Truck, whose template entity Cab is the archetype of
	 *       entry [0]'s counterpart.
	 * Compose folds P_Truck's values first, then P_Garage's changes, then what map M saved for the entity.
	 * For Garage_1 itself: 1 entry, PrefabMetaData P_Garage, TemplateEntityPath [] (the counterpart is P_Garage's class default object).
	 */
	TArray<FPrefabLevelPath, TInlineAllocator<2>> LevelPaths;

	/**
	 * Whether a prefab instance root closer to the entity in the tree than every prefab instance root of LevelPaths has a class loading finds
	 * but whose metadata cannot be read (IsPrefabClassUnreadable). That prefab instance root is the entity itself, or an ancestor inside the
	 * innermost readable one.
	 *
	 * This matters because the farthest levels, which its class chain would give, are missing, so what the entity inherits is unknown.
	 *
	 * Set by MakeInheritanceChain's walk up the store; false in a chain made one child at a time going down, which compose never reads.
	 */
	bool bInnerPrefabInstanceRootUnreadable = false;

	/**
	 * For a template-only entity: the issues of the entity it was reached from (its parent), what that parent hands down.
	 * Read::GetResolvedEntityIssues decides a template-only entity's issues from them.
	 *
	 * It is set as follows:
	 *   - set by Read::MakeTemplateOnlyChildChain from the parent's chain and issues, which GetResolvedChildren uses for the template-only
	 *     children it lists;
	 *   - None for a store entity, whose issues are the store's.
	 *
	 * It is kept here because a template-only entity is not in the store, so its parent cannot be found from the store the way
	 * FEntityRecord::Parent finds a store entity's.
	 */
	EIssue ParentEntityIssues = EIssue::None;

	/**
	 * Whether the store holds this entity (a store entity), and so whether StoreEntityId may be used.
	 *
	 * False for a template-only entity: one a class template names but the placing package never exported (a prefab gained a child after
	 * that package was last saved). Such an entity wrote nothing anywhere: every value comes from the entity's class chain, and the entity
	 * has no index to key on.
	 */
	bool HasStoreEntity() const
	{
		return StoreEntityId.IsSet();
	}

	/** The store the chain was built from (Store). */
	const FEntityMetaDataStore& GetStore() const
	{
		check(Store != nullptr);
		return *Store;
	}
};

/** The chain of one of the store's entities: the entry point of every query on chains. */
FPrefabInheritanceChain MakeInheritanceChain(const FEntityMetaDataStore& InStore, FEntityMetaDataId InStoreEntityId, UEntityClassMetaData* InClassMetaData);

/**
 * Whether InClassPath is a prefab class loading finds (HierarchyLoadingRules::DecideClassLoadResult) whose package's metadata cannot be used.
 *
 * Results: true when loading finds the class and its package's metadata is:
 *   - unreadable, or holding no class default object (the class then being in memory);
 *   - missing with its file, for a prefab class still in memory (EEntityClassPackageState::NoPackageFile: a sync deleted the file while a map
 *     using it was open);
 *   - cooked for editor (HierarchyLoadingRules::IsLoadedWithoutCompileOnLoad);
 *   - or a parent chain that leads back to the class (EEntityClassPackageState::ParentChainCycle).
 *
 * This matters because a prefab instance root of such a class, or a prefab deriving from it, gets its values from a class the metadata cannot
 * see. It takes a class path, so it also answers for a parent class of a prefab (GatherClassChainLevels), where no prefab instance root is
 * involved.
 *
 * It returns false in two cases:
 *   - a package without metadata is a readable level of its own (EEntityClassPackageState::WithoutMetaData, see DecideComposeMode): false;
 *   - a null InClassPath: false.
 */
bool IsPrefabClassUnreadable(const FTopLevelAssetPath& InClassPath, UEntityClassMetaData& InClassMetaData);

} // namespace UE::EntityMetaData::Compose::Private
