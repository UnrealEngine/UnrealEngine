// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The resolution of an entity's prefab inheritance chain (Compose::Private::FPrefabInheritanceChain), internal to the module: its issues,
 * its children, its metadata structs and what its levels removed. A reader of the store builds a chain for one call
 * (Compose::Private::MakeInheritanceChain, MakeTemplateOnlyChildChain) and reads through these and the chain readers
 * (EntityMetaDataReadersPrivate.h).
 */

#pragma once

#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataReaders.h"
#include "Read/EntityMetaDataResolve.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

class UEntityClassMetaData;
class UScriptStruct;
struct FEntityMetaDataComposedRecord;
struct FEntityMetaDataMeshComponentMaterials;
struct FEntityMetaDataMeshComponentValues;
struct FEntityMetaDataTransformComponentValues;

namespace UE::EntityMetaData::Read
{

/**
 * The issues of an entity, from its chain.
 *
 * Results:
 *   - a store entity: the store's issues (FEntityMetaDataStore::GetEntityIssues);
 *   - a template-only entity: the issues composing decides over the tree for a store entity (TemplateChildMissing, ClassMissing,
 *     PlaceholderClass, RecordMissing, InheritsStaleRecord), by the same rule. They come from what the entity's parent passes down (the
 *     parent's issues, Compose::Private::FPrefabInheritanceChain::ParentEntityIssues) and from the entity's template levels;
 *   - a template-only entity also gets BaseUnavailable when the level the entity reads its record from is BaseUnavailable.
 *
 * The issues only a store entity can have (StaleRecord, DuplicateMetadata, MetaDataUnreadable) do not apply to a template-only entity.
 */
EIssue GetResolvedEntityIssues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData);

/**
 * The entity's resolved children: its children the store holds, plus the ones only its counterpart template entities have.
 *
 * Results:
 *   - OutChildren is reset (its allocation is kept, so a walk that reuses it allocates less);
 *   - each template-only child carries InEntityChain's issues (Compose::Private::FPrefabInheritanceChain::ParentEntityIssues).
 *
 * Every level is asked, because a prefab records only what it changed. A child a base prefab authored and no derived level touched is named by the
 * base's template alone.
 *
 * Steps:
 *   - candidates: the entity's children the store holds, plus the children of its counterpart template entity at every prefab level
 *     (FPrefabLevel);
 *   - an entity whose own level saved its owned entities array whole (FEntityMetaDataRecordDecoded::bOwnedEntitiesWhole) has exactly its
 *     children the store holds, but those loading does not create for their own issues (TemplateChildMissing, ClassMissing): loading takes
 *     the array as saved;
 *   - otherwise each candidate is decided nearest level first; the entity itself is nearer than any of its classes (the rules below).
 *
 * Rules, for each candidate:
 *   1. The store holds a child of that name under the entity: present, and real, unless loading has no archetype for the child. A store
 *      entity means an export exists, and the export answers what a removal was asking, except where loading does not create the export:
 *        - an inherited child whose nearest class chain level that decides about its name removed the child (inline or by a removal
 *          placeholder);
 *        - an inherited child that lost its template child (TemplateChildMissing, decided per compose by the same nearest-level walk as
 *          rule 3);
 *        - a child whose class loading cannot find (ClassMissing);
 *        - a child saved in its own package next to a removal placeholder that names it.
 *      A child the entity's own level added is created whatever its classes say.
 *   2. The entity's own level removed the child: its own record's removals (FEntityMetaDataStore::FindOwnRemovedEntities), or, for an entity
 *      that saves its owned entities in their own packages, its own removal placeholders that name the child (FindRemovalPlaceholderPaths,
 *      matched by archetype path as loading matches them): absent.
 *   3. Otherwise the nearest prefab level that decides about the name gives the answer (FindInheritedChildEntity):
 *        - removed there (that level's removed child entities, never its removed components, which name another kind of object): absent;
 *        - a template child there: present and template-only, its values resolved from that level and the levels it inherits from;
 *        - a prefab level that saved its owned entities array whole (FPrefabLevel::bOwnedEntitiesWhole) decides about every name: its template
 *          child of the name, else absent (loading takes that level's array as saved).
 *
 * Why not a union of the chain's removals (what GetComposedRemovedSubObjects answers, a different question): a middle level may remove a
 * child that a nearer level adds again under the same name.
 *   - The writer records no "un-remove": the writer compares the nearer level against that level's own archetype, and the level simply has
 *     a child of that name (Write::BuildEntityRecord).
 *   - A union would filter that child out forever.
 *
 * Example: a prefab P_Truck has a child entity Trailer; a prefab P_TruckLite derived from P_Truck deletes Trailer; a prefab P_TruckLong
 * derived from P_TruckLite adds a new Trailer:
 *   - an instance of P_TruckLong has a Trailer (P_TruckLong, the nearest level that decides about the name, has the child).
 */
void GetResolvedChildren(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<Compose::Private::FPrefabInheritanceChain>& OutChildren);

/**
 * The chain of InParentEntityChain's template-only child InChildName whose class is InChildClassPath, as GetResolvedChildren makes it.
 *
 * Results:
 *   - InParentEntityChain's level paths one name deeper;
 *   - plus the child's own prefab as the farthest level, when the child's class has class metadata (a nested prefab instance root);
 *   - InParentEntityIssues (InParentEntityChain's issues) as the child's ParentEntityIssues;
 *   - InParentEntityChain's store as the child's Store (the store does not hold the child).
 */
Compose::Private::FPrefabInheritanceChain MakeTemplateOnlyChildChain(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, EIssue InParentEntityIssues, FName InChildName, const FTopLevelAssetPath& InChildClassPath, UEntityClassMetaData* InClassMetaData);

/**
 * The entity's metadata struct of this type, for a store entity or a template-only entity alike.
 *
 * Results:
 *   - from the entity itself if the entity wrote one;
 *   - otherwise the composed value of the nearest prefab level that has one (FPrefabLevel: the class chain of each prefab instance around
 *     the entity, the outermost instance's prefab first);
 *   - null when no level provides the struct.
 *
 * Steps: the template entities are found by structure, not by string path.
 *   - Every ancestor whose class has metadata (the entity itself included) is a prefab instance root.
 *   - The names from each root down to the entity find the entity's counterpart template entity under that prefab's class default object
 *     (InEntityChain's LevelPaths).
 *
 * It relies on two facts:
 *   - a template-only entity's whole subtree is template-only. Such an entity wrote nothing anywhere, so every value comes from the
 *     entity's class chain;
 *   - ComposeDirtyEntities has already folded the class template stores, so reading them needs no more folding here.
 *
 * Example: a prefab P_Truck whose template has a child entity Cab, and Truck_1, an instance of P_Truck. For Truck_1.Cab:
 *   - the prefab instance root is Truck_1, the class P_Truck, the names [Cab];
 *   - the template entity is Default__P_Truck_C.Cab (Cab under P_Truck's class default object).
 */
const void* FindComposedMetaData(const Compose::Private::FPrefabInheritanceChain& InEntityChain, const UScriptStruct* InStruct, UEntityClassMetaData* InClassMetaData);

template <typename T>
const T* FindComposedMetaData(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	static_assert(!std::is_same_v<T, FEntityMetaDataSavedRecord>, "The composed value of a record is an FEntityMetaDataComposedRecord (FindComposedRecord)");
	return static_cast<const T*>(FindComposedMetaData(InEntityChain, TBaseStructure<T>::Get(), InClassMetaData));
}

} // namespace UE::EntityMetaData::Read

namespace UE::EntityMetaData::Read::Private
{

/** Template components and child entities that some inheritance level deleted from an entity. */
struct FComposedRemovedSubObjects
{
	/** Child entities of a template that a level deleted. */
	TArray<FName> EntityNames;

	/** Components of a template that a level deleted. */
	TArray<FName> ComponentNames;

	bool IsEmpty() const
	{
		return EntityNames.IsEmpty() && ComponentNames.IsEmpty();
	}
};

/**
 * Everything removed from this entity by any level of its template chain, unioned over the entity's levels
 * (Compose::Private::MakePrefabLevels).
 *
 * Results:
 *   - the child entities: what the entity's own record removed (FEntityMetaDataRecordDecoded::RemovedEntities), the children its own
 *     removal placeholders remove (an entity saving its owned entities in their own packages), and each prefab level's removed children
 *     (FPrefabLevel::RemovedEntities: that level's record's removals or its removal placeholders' children);
 *   - the components: what the entity's own record removed, and what each level's composed record lists in
 *     FEntityMetaDataComposedRecord::RemovedComponents.
 *
 * It is deliberately not reachable through FindComposedMetaData, because:
 *   - a removal states what one level deleted, so the composed record, which applies the removals, does not list the removed names;
 *   - this function answers "what did any level remove", which is not the rule enumeration uses -- see GetResolvedChildren.
 */
void GetComposedRemovedSubObjects(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FComposedRemovedSubObjects& OutRemoved);

} // namespace UE::EntityMetaData::Read::Private
