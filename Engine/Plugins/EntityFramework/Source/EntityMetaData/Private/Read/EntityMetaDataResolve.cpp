// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The resolve readers of an entity's inheritance chain (Compose::Private::MakeInheritanceChain builds it): its children and issues, the
 * composed metadata lookups, and the instances of a set of classes.
 */

#include "Read/EntityMetaDataResolve.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataReadersPrivate.h"
#include "EntityMetaDataTestHooksPrivate.h"
#include "Read/EntityMetaDataReaders.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "LoadingRules/EntityMetaDataHierarchyLoadingRules.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "Containers/Array.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataLog.h"
#include "Misc/StringBuilder.h"

namespace UE::EntityMetaData
{

/**
 * The inherited value of this struct: the composed value of the nearest level that has one.
 *
 * It is split out from FindComposedMetaData because:
 *   - composing a record needs the inherited value on its own, to fold the entity's own record onto;
 *   - it is reachable from the levels alone, because a template-only entity has no record to derive them from.
 *
 * A component an entity removed takes nothing from here. Every metadata struct is the entity's own (the override record, or a whole-value
 * struct such as the scan's FEntityMetaDataExportClasses), and the record handles removals itself
 * (FEntityMetaDataSavedRecord::RemovedComponents).
 */
static const void* FindInheritedMetadataFromLevels(TConstArrayView<Compose::Private::FPrefabLevel> InLevels, const UScriptStruct* InStruct)
{
	for (const Compose::Private::FPrefabLevel& Level : InLevels)
	{
		for (const FMetadataRef& Ref : Level.GetTemplates().GetMetadataRefs(Level.TemplateEntityId))
		{
			// The type of the level's value: FEntityMetaDataComposedRecord for a record
			if (Level.GetTemplates().GetComposedMetaDataStruct(Ref) == InStruct)
			{
				return Level.GetTemplates().GetComposedMetaData(Ref);
			}
		}
	}

	return nullptr;
}

/**
 * Locates a child within its parent's prefab instance roots, by the same rule MakeInheritanceChain applies walking up a record chain -- applied one
 * child at a time going down, because a template-only entity has no chain to walk up.
 *
 * A child whose own class has metadata is a prefab instance root in its own right, so its own class is added as the farthest template path,
 * after the ones the child takes from its parent: the enclosing prefabs' template entities stay nearer (one of them is the child's direct
 * archetype), and the child's own prefab's values come last in the lookup, first in the fold.
 */
static void SetChildPrefabInstanceRoot(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, const FTopLevelAssetPath& InChildClassPath, UEntityClassMetaData* InClassMetaData, Compose::Private::FPrefabInheritanceChain& InOutChild)
{
	// Each prefab the parent inherits from has the child's counterpart template entity too, one name deeper.
	InOutChild.LevelPaths = InParentEntityChain.LevelPaths;
	for (Compose::Private::FPrefabLevelPath& TemplatePath : InOutChild.LevelPaths)
	{
		TemplatePath.TemplateEntityPath.Add(InOutChild.Name);
	}

	// An empty class path (passed for a template-only entity that is no prefab instance root) names no prefab
	if (InClassMetaData != nullptr && !InChildClassPath.IsNull())
	{
		if (const FEntityClassMetaData* OwnClass = InClassMetaData->FindOrLoad(InChildClassPath))
		{
			// The child is a nested prefab instance root: its own prefab comes last (the farthest level), with the prefab's class default object as
			// the child's counterpart (no names).
			Compose::Private::FPrefabLevelPath& OwnTemplatePath = InOutChild.LevelPaths.AddDefaulted_GetRef();
			OwnTemplatePath.PrefabMetaData = OwnClass;
		}
	}
}

/** The chain of InParentEntityChain's child for its child record InChildId, in the store of InParentEntityChain. */
static Compose::Private::FPrefabInheritanceChain MakeStoredChildChain(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FEntityMetaDataId InChildId, UEntityClassMetaData* InClassMetaData)
{
	const FEntityMetaDataStore& Store = InParentEntityChain.GetStore();
	Compose::Private::FPrefabInheritanceChain Child;
	Child.Store = InParentEntityChain.Store;
	Child.Name = Store.GetRecord(InChildId).Name;
	Child.StoreEntityId = InChildId;
	SetChildPrefabInstanceRoot(InParentEntityChain, Store.GetClassPath(InChildId), InClassMetaData, Child);
	return Child;
}

Compose::Private::FPrefabInheritanceChain Read::MakeTemplateOnlyChildChain(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, EIssue InParentEntityIssues, FName InChildName, const FTopLevelAssetPath& InChildClassPath, UEntityClassMetaData* InClassMetaData)
{
	Compose::Private::FPrefabInheritanceChain Child;
	Child.Store = InParentEntityChain.Store;
	Child.Name = InChildName;
	Child.ParentEntityIssues = InParentEntityIssues;
	SetChildPrefabInstanceRoot(InParentEntityChain, InChildClassPath, InClassMetaData, Child);
	return Child;
}

/**
 * The chain of InParentEntityChain's template-only child for the template entity InTemplateChild of InTemplates; InParentEntityIssues are
 * InParentEntityChain's issues. InTemplates, a prefab's template store, only gives the child's name and class: the child's chain keeps the
 * store of InParentEntityChain.
 */
static Compose::Private::FPrefabInheritanceChain MakeTemplateChild(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, EIssue InParentEntityIssues, const FEntityMetaDataStore& InTemplates, FEntityMetaDataId InTemplateChild, UEntityClassMetaData* InClassMetaData)
{
	return Read::MakeTemplateOnlyChildChain(InParentEntityChain, InParentEntityIssues, InTemplates.GetRecord(InTemplateChild).Name, InTemplates.GetClassPath(InTemplateChild), InClassMetaData);
}

/**
 * The hierarchy issues of an entity only a template has (no record of its own), decided as FlagHierarchyIssues decides them for a record
 * (DecideHierarchyIssues), from what its parent passes down and from its template levels.
 *
 * Results, by source:
 *   - passed down (the parent's issues, InEntityChain.ParentEntityIssues, GatherParentEntityFacts):
 *       - what drops the parent (TemplateChildMissing, ClassMissing) drops it;
 *       - a parent created with a placeholder class has no template, so a template child of it is not created (no level of the entity's
 *         own added it);
 *       - a parent whose base is unknown (BaseUnavailable) makes it unknown too;
 *       - a parent with a path no entity loading creates (NotRepresentable: renamed on load, or below an entity renamed on load) gives it
 *         such a path too, as IsRenamedOnLoad decides for a stored entity; a parent NotRepresentable for another reason makes it
 *         NotRepresentable as well, which only makes it unknown;
 *   - as its parent's child: a template child its nearest level does not create either (its own template child gone, or its class missing)
 *     is no archetype for it (HierarchyLoadingRules::DoesLoadingCreateChildEntity with that level's issues);
 *   - its own (DecideHierarchyIssues): its class (the nearest level's) not found on load, no level with a record, a stale level folded from, and
 *     BaseUnavailable as for any entity without a record of its own. BaseUnavailable here when:
 *       - its own class is a prefab in memory whose metadata cannot be read (IsPrefabClassUnreadable);
 *       - a parent class of its levels' chains has metadata that cannot be read;
 *       - or the level it reads its record from is BaseUnavailable itself.
 *
 * The issues only a record of its own can have (StaleRecord, DuplicateMetadata, MetaDataUnreadable) do not apply.
 *
 * Example: a prefab P_Truck with a child entity Trailer, and Truck_1, an instance of P_Truck in a map M that never changed Trailer:
 *   - Truck_1's Trailer is template-only (map M holds no record for it; its values all come from P_Truck's template).
 */
static EIssue DecideTemplateOnlyIssues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	const Compose::Private::FPrefabLevels PrefabLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);
	const TConstArrayView<Compose::Private::FPrefabLevel> Levels = PrefabLevels.Levels;
	// As its parent's child, the template child of its nearest level is its archetype; no level of its own added it (no record of its own)
	Compose::Private::FHierarchyIssueFacts Facts;
	Compose::Private::GatherParentEntityFacts(InEntityChain.ParentEntityIssues, [&Levels]()
	{
		if (Levels.IsEmpty())
		{
			return HierarchyLoadingRules::EEntityCreatedOnLoad::Created;
		}
		EIssue NearestIssues = Levels[0].GetTemplates().GetEntityIssues(Levels[0].TemplateEntityId);
		HierarchyLoadingRules::FChildEntityCreationFacts ChildFacts;
		ChildFacts.bParentEntityHasPrefabLevels = true;
		ChildFacts.NearestTemplateChildIssues = &NearestIssues;
		return HierarchyLoadingRules::DoesLoadingCreateChildEntity(ChildFacts, []() { return false; });
	}, []() { return false; }, /*bInOwnRecordUnreadable*/ false, Facts);
	if (Facts.Dropped == EIssue::None && !Levels.IsEmpty())
	{
		Compose::Private::FClassLoadResultCache ClassLoadResults;
		ClassLoadResults.ClassMetaData = InClassMetaData;
		Facts.ClassLoadResult = ClassLoadResults.Get(Levels[0].GetTemplates().GetClassPath(Levels[0].TemplateEntityId));
	}
	// No record of its own; when it is a nested prefab's instance whose metadata cannot be read, its own class is the innermost prefab instance root,
	// which its levels do not cover
	Facts.bHasOwnRecord = false;
	Facts.bInheritedLevelsIncomplete = PrefabLevels.HasUnreadableParentClass() || (!Levels.IsEmpty() && InClassMetaData != nullptr && Compose::Private::IsPrefabClassUnreadable(Levels[0].GetTemplates().GetClassPath(Levels[0].TemplateEntityId), *InClassMetaData));
	EIssue Issues = DecideHierarchyIssues(Facts, PrefabLevels);
	if (EnumHasAnyFlags(InEntityChain.ParentEntityIssues, EIssue::NotRepresentable))
	{
		Issues |= EIssue::NotRepresentable;
	}
	return Issues;
}

EIssue Read::GetResolvedEntityIssues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	if (InEntityChain.HasStoreEntity())
	{
		const FEntityMetaDataStore& Store = InEntityChain.GetStore();
		// A record id that is not valid: the entity was resolved before the store changed (resolve and read in the same frame); nothing it says
		// can be read
		return Store.IsValid(InEntityChain.StoreEntityId) ? Store.GetEntityIssues(InEntityChain.StoreEntityId) : EIssue::BaseUnavailable;
	}
	return DecideTemplateOnlyIssues(InEntityChain, InClassMetaData);
}

void Read::FindInstancesOfClasses(const FEntityMetaDataStore& InStore, TConstArrayView<FTopLevelAssetPath> InClassPaths, TArray<FEntityMetaDataId>& OutIds)
{
	OutIds.Reset();
	if (InClassPaths.IsEmpty())
	{
		return;
	}
	const TSet<FTopLevelAssetPath> Classes(InClassPaths);
	InStore.ForEachEntity([&InStore, &Classes, &OutIds](FEntityMetaDataId Id)
	{
		if (Classes.Contains(InStore.GetClassPath(Id)))
		{
			OutIds.Add(Id);
		}
	});
}

void Read::GetResolvedChildren(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<Compose::Private::FPrefabInheritanceChain>& OutChildren)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	OutChildren.Reset();

	const FEntityMetaDataStore& Store = InEntityChain.GetStore();
	const Compose::Private::FPrefabLevels PrefabLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);

	// The entity's own records come first and are final. An own record means an export exists, so no removal applies to it: the export *is*
	// the instance's answer to the question the removal was asking. Except an export loading does not create:
	//   - a leftover of a child its template has since lost (see EIssue::TemplateChildMissing, decided once per compose);
	//   - a child whose class loading cannot find (ClassMissing, also decided per compose);
	//   - a child saved in its own package next to a removal placeholder that names it, which wins on load
	//     (KEB_UndoneExternalChildRemovalKeptOnDisk and KEB_RemovalPlaceholderCountsOnlyWhenExternal in EntityMetaDataKnownEngineBehaviors.h).
	// The own record's removals never name a child the record saved, so of the own removals only a removal placeholder drops a stored child
	// (the last case).
	// An entity whose own level saved its owned entities array whole: loading takes the array as saved, so the children are the ones its
	// package saved, whatever its levels add or remove
	const FEntityMetaDataSavedRecord* OwnRecord = InEntityChain.HasStoreEntity() ? Store.FindMetadata<FEntityMetaDataSavedRecord>(InEntityChain.StoreEntityId) : nullptr;
	if (OwnRecord != nullptr && OwnRecord->Decoded.bOwnedEntitiesWhole)
	{
		Store.ForEachChild(InEntityChain.StoreEntityId, [&Store, &InEntityChain, InClassMetaData, &OutChildren](FEntityMetaDataId ChildId)
		{
			if (!EnumHasAnyFlags(Store.GetEntityIssues(ChildId), EIssue::TemplateChildMissing | EIssue::ClassMissing))
			{
				OutChildren.Add(MakeStoredChildChain(InEntityChain, ChildId, InClassMetaData));
			}
		});
		return;
	}

	if (InEntityChain.HasStoreEntity())
	{
		Store.ForEachChild(InEntityChain.StoreEntityId, [&Store, &InEntityChain, &PrefabLevels, InClassMetaData, &OutChildren](FEntityMetaDataId ChildId)
		{
			const FName ChildName = Store.GetRecord(ChildId).Name;
			if ((PrefabLevels.OwnRemovedEntities != nullptr && PrefabLevels.OwnRemovedEntities->Contains(ChildName)) || HierarchyLoadingRules::IsRemovedByRemovalPlaceholder(InEntityChain, ChildName, InClassMetaData))
			{
				return;
			}
			if (!EnumHasAnyFlags(Store.GetEntityIssues(ChildId), EIssue::TemplateChildMissing | EIssue::ClassMissing))
			{
				OutChildren.Add(MakeStoredChildChain(InEntityChain, ChildId, InClassMetaData));
			}
		});
	}

	if (PrefabLevels.Levels.IsEmpty())
	{
		return;
	}

	// The entity's issues, which its template-only children carry (FPrefabInheritanceChain::ParentEntityIssues). A parent loading creates with a
	// placeholder class has no template: none of its template-only children is created, as GatherParentEntityFacts decides for each of them
	const EIssue EntityIssues = GetResolvedEntityIssues(InEntityChain, InClassMetaData);
	if (EnumHasAnyFlags(EntityIssues, EIssue::PlaceholderClass))
	{
		HierarchyLoadingRules::FChildEntityCreationFacts PlaceholderClassParentEntityFacts;
		PlaceholderClassParentEntityFacts.bParentEntityHasPlaceholderClass = true;
		if (HierarchyLoadingRules::DoesLoadingCreateChildEntity(PlaceholderClassParentEntityFacts, []() { return false; }) != HierarchyLoadingRules::EEntityCreatedOnLoad::Created)
		{
			return;
		}
	}

	// The candidate names, seeded with the ones the records already decided so they are neither revisited nor
	// duplicated, then extended by every level's template children -- every level, because a child a base prefab
	// authored and no derived level touched is named by the base's template alone.
	TArray<FName, TInlineAllocator<16>> Candidates;
	Candidates.Reserve(OutChildren.Num());
	for (const Compose::Private::FPrefabInheritanceChain& Child : OutChildren)
	{
		Candidates.Add(Child.Name);
	}

	const int32 NumDecidedByRecords = Candidates.Num();

	for (const Compose::Private::FPrefabLevel& Level : PrefabLevels.Levels)
	{
		const FEntityMetaDataStore& Templates = Level.GetTemplates();
		Templates.ForEachChild(Level.TemplateEntityId, [&Templates, &Candidates](FEntityMetaDataId Child)
		{
			Candidates.AddUnique(Templates.GetRecord(Child).Name);
		});
	}

	for (int32 CandidateIdx = NumDecidedByRecords; CandidateIdx < Candidates.Num(); ++CandidateIdx)
	{
		const FName Name = Candidates[CandidateIdx];

		// The entity itself is the nearest level of all, so what it deleted is gone whatever its classes still hold.
		if ((PrefabLevels.OwnRemovedEntities != nullptr && PrefabLevels.OwnRemovedEntities->Contains(Name)) || HierarchyLoadingRules::IsRemovedByRemovalPlaceholder(InEntityChain, Name, InClassMetaData))
		{
			continue;
		}

		// The nearest level that decides about the name wins, and a removal there therefore stops the walk rather than filtering the answer of a
		// farther level. A union over the chain would be wrong: a middle level may remove a child that a nearer level re-added under
		// the same name, and the writer records no "un-remove" for it, so the union would filter that child out forever.
		const Compose::Private::FInheritedChildEntity InheritedChildEntity = Compose::Private::FindInheritedChildEntity(PrefabLevels.Levels, Name);
		if (InheritedChildEntity.GetState() == Compose::Private::EInheritedChildEntity::Found)
		{
			const Compose::Private::FPrefabLevel& DecidingLevel = PrefabLevels.Levels[InheritedChildEntity.DecidingLevelIndex];
			// A template child that is not created in the prefab is not in its instances either: one whose class loading cannot find, or
			// one this prefab level edited whose own template child is gone since (KEB_InheritedChildNeedsTemplateChild at prefab level: renamed,
			// moved or deleted on a parent level, the level's edits are lost with it)
			EIssue NotCreated = EIssue::ClassMissing | EIssue::TemplateChildMissing;
			if (!EnumHasAnyFlags(DecidingLevel.GetTemplates().GetEntityIssues(InheritedChildEntity.TemplateChildId), NotCreated))
			{
				OutChildren.Add(MakeTemplateChild(InEntityChain, EntityIssues, DecidingLevel.GetTemplates(), InheritedChildEntity.TemplateChildId, InClassMetaData));
			}
		}
	}
}

const void* Read::FindComposedMetaData(const Compose::Private::FPrefabInheritanceChain& InEntityChain, const UScriptStruct* InStruct, UEntityClassMetaData* InClassMetaData)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	if (InStruct == nullptr)
	{
		return nullptr;
	}

	// What the entity itself stored wins. FEntityMetaDataStore::FindComposedMetaData returns what ComposeDirtyEntities folded for a record, so this
	// is the composed value and not merely the fields the payload happened to name. Not composed yet: none, never what the entity inherits. A
	// template-only entity stored nothing.
	if (InEntityChain.HasStoreEntity())
	{
		const FEntityMetaDataStore& Store = InEntityChain.GetStore();
		bool bOwned = false;
		const void* Own = Store.FindComposedMetaData(InEntityChain.StoreEntityId, InStruct, &bOwned);
		if (bOwned)
		{
			ensureMsgf(Own != nullptr, TEXT("Entity metadata: %s asked of '%s' before its store was composed"), *InStruct->GetName(), *Store.GetEntityPath(InEntityChain.StoreEntityId).ToString());
			return Own;
		}
	}

	if (InEntityChain.LevelPaths.IsEmpty())
	{
		return nullptr;
	}

	const Compose::Private::FPrefabLevels PrefabLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);
	return FindInheritedMetadataFromLevels(PrefabLevels.Levels, InStruct);
}

void Read::Private::GetComposedRemovedSubObjects(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FComposedRemovedSubObjects& OutRemoved)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	OutRemoved = FComposedRemovedSubObjects();
	const Compose::Private::FPrefabLevels PrefabLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);
	// Folds one level's removals into a union over the levels. Null is a level that removed nothing
	auto Accumulate = [](const TArray<FName>* InLevelRemovals, TArray<FName>& OutUnion)
	{
		if (InLevelRemovals != nullptr)
		{
			for (const FName Name : *InLevelRemovals)
			{
				OutUnion.AddUnique(Name);
			}
		}
	};
	if (InEntityChain.HasStoreEntity())
	{
		Accumulate(PrefabLevels.OwnRemovedEntities, OutRemoved.EntityNames);
		Accumulate(InEntityChain.GetStore().FindOwnRemovedComponents(InEntityChain.StoreEntityId), OutRemoved.ComponentNames);
		TArray<FName> PlaceholderRemovals;
		Compose::Private::GetOwnRemovalPlaceholderEntities(InEntityChain, InClassMetaData, PlaceholderRemovals);
		for (const FName Name : PlaceholderRemovals)
		{
			OutRemoved.EntityNames.AddUnique(Name);
		}
	}
	for (const Compose::Private::FPrefabLevel& Level : PrefabLevels.Levels)
	{
		// The template components this level deleted from the entity, read from the level's composed record: null until the level's template
		// store is composed (FEntityMetaDataStore::FindOwnRemovedComponents).
		// Example: a prefab P_Truck with a component Headlight, and a prefab P_TruckLite derived from P_Truck that deletes Headlight: the
		// P_TruckLite level gives [Headlight] (P_TruckLite's own record removed it).
		Accumulate(Level.GetTemplates().FindOwnRemovedComponents(Level.TemplateEntityId), OutRemoved.ComponentNames);
		for (const FName Name : Level.RemovedEntities)
		{
			OutRemoved.EntityNames.AddUnique(Name);
		}
	}
}

} // namespace UE::EntityMetaData
