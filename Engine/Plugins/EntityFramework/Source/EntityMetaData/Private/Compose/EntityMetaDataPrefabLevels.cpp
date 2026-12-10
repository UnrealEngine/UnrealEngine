// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The inheritance levels of an entity, shared by compose and the readers of the store: the prefab levels, the base decision and the tree
 * issues. The entity's chain (MakeInheritanceChain) is made in EntityMetaDataInheritanceChain.cpp.
 */

#include "Compose/EntityMetaDataPrefabLevels.h"
#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "EntityMetaDataTestHooksPrivate.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "LoadingRules/EntityMetaDataHierarchyLoadingRules.h"
#include "Containers/Array.h"
#include "EntityClassMetaData.h"
#include "Misc/Optional.h"

namespace UE::EntityMetaData
{

/**
 * Adds to InOutNames the name of each child entity that the removal placeholders InPlaceholders of InEntityChain's entity remove.
 *
 * A placeholder counts as a removal only when it names the child's archetype, as loading resolves it
 * (HierarchyLoadingRules::DoesRemovalPlaceholderRemoveChild). A name already in InOutNames is not added again.
 */
template <typename AllocatorType>
static void AppendEntitiesRemovedByPlaceholders(const Compose::Private::FPrefabInheritanceChain& InEntityChain, const TArray<FSoftObjectPath>& InPlaceholders, UEntityClassMetaData* InClassMetaData, TArray<FName, AllocatorType>& InOutNames)
{
	for (const FSoftObjectPath& Path : InPlaceholders)
	{
		const FName Name = HierarchyLoadingRules::GetArchetypePathChildName(Path);
		if (HierarchyLoadingRules::DoesRemovalPlaceholderRemoveChild(InEntityChain, Name, Path, InClassMetaData))
		{
			InOutNames.AddUnique(Name);
		}
	}
}

/**
 * The levels of one class chain whose template store holds a template entity for this entity, most derived first.
 *
 * A class without that template entity is left out, because having none is not the same as having an empty one. That class never said
 * anything about this entity, so it cannot decide anything about it either.
 *
 * It handles these cases:
 *   - Composing a class's own template store skips that class: its entries are the overrides being composed, so what it inherits comes
 *     from its parent, never from itself. A world store is never a class's template store, so this is inert for every ordinary query.
 *   - The chain ends at a class without metadata. When that class is a prefab class loading finds but whose metadata cannot be read
 *     (IsPrefabClassUnreadable: cooked for editor, unreadable while in memory, a parent cycle), what it and its own parent classes give is
 *     unknown: InOutLevels.FirstUnreadableParentClassLevelIndex is set, and the entities reading these levels read BaseUnavailable.
 */
static void GatherClassChainLevels(const FEntityMetaDataStore& InStore, const Compose::Private::FPrefabLevelPath& InTemplatePath, UEntityClassMetaData* InClassMetaData, Compose::Private::FPrefabLevels& InOutLevels)
{
	if (InClassMetaData == nullptr || InTemplatePath.PrefabMetaData == nullptr)
	{
		return;
	}

	// A prefab derived from another prefab inherits from that parent prefab by the same rule, which is why the chain is
	// walked rather than checked once.
	InClassMetaData->WalkClassChain(InTemplatePath.PrefabMetaData->ClassPath, [&InStore, &InTemplatePath, InClassMetaData, &InOutLevels](const FTopLevelAssetPath& ClassPath, const FEntityClassMetaData* Class)
	{
		if (Class == nullptr)
		{
			bool bUnreadable = Compose::Private::IsPrefabClassUnreadable(ClassPath, *InClassMetaData);
			if (bUnreadable)
			{
				// The first one: the levels gathered so far are nearer than it, every later one is farther
				if (!InOutLevels.HasUnreadableParentClass())
				{
					InOutLevels.FirstUnreadableParentClassLevelIndex = InOutLevels.Levels.Num();
				}
			}
			return false;
		}
		if (&Class->Templates == &InStore)
		{
			return true;
		}

		const FEntityMetaDataId TemplateEntityId = HierarchyLoadingRules::FindTemplateEntity(Class->Templates, InTemplatePath.TemplateEntityPath);
		if (!TemplateEntityId.IsSet())
		{
			// A level without the template entity may never have had the entity, or may have deleted one a parent class placed. The second is not
			// represented: the walk goes on, and a same-name entity on a farther level becomes a level of this one, while loading depends on when the
			// garbage collector runs (the deleted copy stays outered to the class default object until then, and an archetype lookup in that
			// window merges with it; after it, the entity gets class defaults). Only an entity named with the deleted one's full internal name
			// (the editor keeps the unique suffix on rename) reaches it.
			// @todo_sg_metadata flag it NotRepresentable, then stop the walk at the removal once loading no longer depends on the collection
			return true;
		}

		Compose::Private::FPrefabLevel& Level = InOutLevels.Levels.AddDefaulted_GetRef();
		Level.PrefabMetaData = Class;
		Level.TemplateEntityId = TemplateEntityId;
		if (const TArray<FName>* OwnRemovals = Class->Templates.FindOwnRemovedEntities(TemplateEntityId))
		{
			Level.RemovedEntities.Append(*OwnRemovals);
		}
		const FEntityMetaDataSavedRecord* LevelRecord = Class->Templates.FindMetadata<FEntityMetaDataSavedRecord>(TemplateEntityId);
		Level.bOwnedEntitiesWhole = LevelRecord != nullptr && LevelRecord->Decoded.bOwnedEntitiesWhole;

		// The level's placeholders remove the template child whose archetype they name, as loading resolves them (FSoftObjectPtr::Get, no redirector
		// followed): the same-named child under the default object of the prefab the level's entity is an instance of, within its own store (the
		// parent prefab for the level's root, a nested prefab instance's class for an entity under it)
		if (const TArray<FSoftObjectPath>* Placeholders = Class->Templates.FindRemovalPlaceholderPaths(TemplateEntityId))
		{
			const Compose::Private::FPrefabInheritanceChain TemplateEntityChain = Compose::Private::MakeInheritanceChain(Class->Templates, TemplateEntityId, InClassMetaData);
			AppendEntitiesRemovedByPlaceholders(TemplateEntityChain, *Placeholders, InClassMetaData, Level.RemovedEntities);
		}
		return true;
	});
}

/**
 * Whether one of the first InNumLevels levels (nearest first) says something unknown about the entity.
 *
 * Results, true in 2 cases:
 *   - a prefab saved without entity metadata: its package holds the entity but no record;
 *   - a level whose metadata for the entity the scan could not use (MetaDataUnreadable on the level's template entity: its record dropped).
 *
 * Such a level makes the entity unknown because loading applies that level's values. A value read from a farther level, or from none,
 * would be a guess.
 */
static bool HasLevelWithUnknownMetaData(TConstArrayView<Compose::Private::FPrefabLevel> InLevels, int32 InNumLevels)
{
	// Nearest level first, up to but not including the level the inherited record comes from (every level when none has a record)
	for (int32 LevelIndex = 0; LevelIndex < FMath::Min(InNumLevels, InLevels.Num()); ++LevelIndex)
	{
		const Compose::Private::FPrefabLevel& Level = InLevels[LevelIndex];
		if (Level.PrefabMetaData->PackageState == EEntityClassPackageState::WithoutMetaData)
		{
			return true;
		}
		if (EnumHasAnyFlags(Level.GetTemplates().GetEntityIssues(Level.TemplateEntityId), EIssue::MetaDataUnreadable))
		{
			return true;
		}
	}
	return false;
}

Compose::Private::FInheritedChildEntity Compose::Private::FindInheritedChildEntity(TConstArrayView<FPrefabLevel> InLevels, FName InChildName)
{
	FInheritedChildEntity InheritedChildEntity;
	for (int32 LevelIndex = 0; LevelIndex < InLevels.Num(); ++LevelIndex)
	{
		const FPrefabLevel& Level = InLevels[LevelIndex];
		if (Level.RemovesEntity(InChildName))
		{
			InheritedChildEntity.DecidingLevelIndex = LevelIndex;
			return InheritedChildEntity;
		}

		const FEntityMetaDataId TemplateChildId = HierarchyLoadingRules::FindChildByName(Level.GetTemplates(), Level.TemplateEntityId, InChildName);
		if (TemplateChildId.IsSet())
		{
			InheritedChildEntity.DecidingLevelIndex = LevelIndex;
			InheritedChildEntity.TemplateChildId = TemplateChildId;
			return InheritedChildEntity;
		}

		// The level's owned entities array saved whole: a name it does not have is not a child, whatever a farther level has
		if (Level.bOwnedEntitiesWhole)
		{
			InheritedChildEntity.DecidingLevelIndex = LevelIndex;
			return InheritedChildEntity;
		}
	}
	return InheritedChildEntity;
}

Compose::Private::FPrefabLevels Compose::Private::MakePrefabLevels(const FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	const FEntityMetaDataStore& Store = InEntityChain.GetStore();
	FPrefabLevels Result;
	if (InEntityChain.HasStoreEntity())
	{
		Result.OwnRemovedEntities = Store.FindOwnRemovedEntities(InEntityChain.StoreEntityId);
	}
	for (const Compose::Private::FPrefabLevelPath& TemplatePath : InEntityChain.LevelPaths)
	{
		GatherClassChainLevels(Store, TemplatePath, InClassMetaData, Result);
	}
	for (int32 LevelIndex = 0; LevelIndex < Result.Levels.Num(); ++LevelIndex)
	{
		const FPrefabLevel& Level = Result.Levels[LevelIndex];
		if (Level.GetTemplates().HasSavedRecord(Level.TemplateEntityId))
		{
			Result.InheritedRecordLevelIndex = LevelIndex;
			break;
		}
	}
	return Result;
}

/**
 * The compose mode the classes decide: set when loading fails the entity's class or an ancestor's, unset when the classes decide nothing.
 *
 * Results, when set:
 *   - with a placeholder class: only what its own level added (OwnAdditionsOnly);
 *   - when its class or an ancestor's is missing (not found, and no placeholder replaces it): CannotCompose. Loading creates neither the
 *     entity nor anything under such an ancestor; the hierarchy issues decide (ClassMissing).
 *
 * An ancestor created with a placeholder class decides nothing here: loading keeps the children that ancestor's own level added
 * (GatherParentEntityFacts), each created with its own class and template. Example: Truck_1, an instance of the deleted prefab P_Truck
 * (placeholders on), and its child Lamp_1, an instance of the prefab P_Lamp that the map added: Lamp_1 composes onto P_Lamp's values.
 */
static TOptional<Compose::Private::EComposeMode> TryDecideComposeModeFromClasses(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId, Compose::Private::FClassLoadResultCache& InOutClassLoadResults)
{
	// The class of the entity being composed
	switch (InOutClassLoadResults.Get(InStore.GetClassPath(InId)))
	{
	case Compose::Private::EClassLoadResult::Placeholder:
		return Compose::Private::EComposeMode::OwnAdditionsOnly;
	case Compose::Private::EClassLoadResult::Missing:
		return Compose::Private::EComposeMode::CannotCompose;
	default:
		break;
	}
	// The class of each ancestor entity, walking the entity tree up (GetParent), not the inheritance
	for (FEntityMetaDataId Parent = InStore.GetParent(InId); Parent.IsSet(); Parent = InStore.GetParent(Parent))
	{
		// Only a missing ancestor class: a placeholder ancestor keeps the children its own level added, with their own classes
		if (InOutClassLoadResults.Get(InStore.GetClassPath(Parent)) == Compose::Private::EClassLoadResult::Missing)
		{
			return Compose::Private::EComposeMode::CannotCompose;
		}
	}
	return {};
}

Compose::Private::EComposeMode Compose::Private::DecideComposeMode(const FPrefabInheritanceChain& InEntityChain, const FPrefabLevels& InLevels, const FEntityMetaDataComposedRecord* InInherited, FClassLoadResultCache& InOutClassLoadResults, bool& bOutBaseUnavailable)
{
	bOutBaseUnavailable = false;
	// Readable: MakeInheritanceChain adds a level path only when UEntityClassMetaData::FindOrLoad returns class metadata, which it does not for
	// an unreadable package, one cooked for editor, or a parent class cycle. A prefab saved without metadata still counts: it is caught below
	// (HasLevelWithUnknownMetaData)
	const bool bInsideReadablePrefabInstance = !InEntityChain.LevelPaths.IsEmpty();
	// Do the classes decide? Inside a readable prefab instance they are asked first: loading fails the entity whatever its levels hold
	if (bInsideReadablePrefabInstance)
	{
		if (TOptional<EComposeMode> ModeFromClasses = TryDecideComposeModeFromClasses(InEntityChain.GetStore(), InEntityChain.StoreEntityId, InOutClassLoadResults))
		{
			return *ModeFromClasses;
		}
	}
	// Is an inner prefab instance root or a parent class unreadable? Some level the entity inherits from is then missing
	if (InEntityChain.bInnerPrefabInstanceRootUnreadable || InLevels.HasUnreadableParentClass())
	{
		bOutBaseUnavailable = true;
		return EComposeMode::CannotCompose;
	}
	// Is an inherited record present? It is composed onto when no nearer level, and not the level it comes from, is unknown
	if (InInherited != nullptr)
	{
		if (HasLevelWithUnknownMetaData(InLevels.Levels, InLevels.InheritedRecordLevelIndex))
		{
			bOutBaseUnavailable = true;
			return EComposeMode::CannotCompose;
		}
		// The inherited level is unknown when its base is (BaseUnavailable), or when it holds two records of the record's type, of which the
		// store keeps the first, arbitrarily (DuplicateMetadata)
		const FPrefabLevel& Level = InLevels.Levels[InLevels.InheritedRecordLevelIndex];
		if (EnumHasAnyFlags(Level.GetTemplates().GetEntityIssues(Level.TemplateEntityId), EIssue::BaseUnavailable | EIssue::DuplicateMetadata))
		{
			bOutBaseUnavailable = true;
			return EComposeMode::CannotCompose;
		}
		return EComposeMode::OntoInherited;
	}

	// No inherited record, inside a readable prefab instance: composed onto the class defaults, when every level is known
	if (bInsideReadablePrefabInstance)
	{
		// A record holds only what its level overrides, so this one is applied onto what the parent levels resolve. A prefab
		// level without metadata resolves nothing: composing onto it would give class defaults wearing the overrides, an answer
		// that looks valid while being wrong. Loading builds the entity normally, so it is flagged instead of guessed.
		if (HasLevelWithUnknownMetaData(InLevels.Levels, InLevels.Levels.Num()))
		{
			bOutBaseUnavailable = true;
			return EComposeMode::CannotCompose;
		}
		return EComposeMode::OntoInherited;
	}

	// No prefab instance root: a record relative to a prefab with no readable prefab around it. Only the classes can decide; otherwise what
	// the record inherits cannot be read
	if (TOptional<EComposeMode> ModeFromClasses = TryDecideComposeModeFromClasses(InEntityChain.GetStore(), InEntityChain.StoreEntityId, InOutClassLoadResults))
	{
		return *ModeFromClasses;
	}
	bOutBaseUnavailable = true;
	return EComposeMode::CannotCompose;
}

void Compose::Private::GetOwnRemovalPlaceholderEntities(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<FName>& OutNames)
{
	OutNames.Reset();
	if (!InEntityChain.HasStoreEntity())
	{
		return;
	}
	// A placeholder counts as a removal only when it matches the child's archetype
	if (const TArray<FSoftObjectPath>* Placeholders = InEntityChain.GetStore().FindRemovalPlaceholderPaths(InEntityChain.StoreEntityId))
	{
		AppendEntitiesRemovedByPlaceholders(InEntityChain, *Placeholders, InClassMetaData, OutNames);
	}
}

const FEntityMetaDataComposedRecord* Compose::Private::SelectInheritedRecord(const FPrefabLevels& InLevels, const FEntityMetaDataSavedRecord& InLevelRecord, UEntityClassMetaData* InClassMetaData, bool& bOutHasBase)
{
	// A record relative to a prefab always has a base. A whole record was written when its entity had no inherited entity of its name, so it
	// normally has none. It gains one when a prefab level later gets an entity of the same name: loading finds that entity under the archetype
	// of the entity's outer and makes it the entity's archetype, when its class is the entity's class or a subclass of it
	// (HierarchyLoadingRules::CanInheritedEntityBeArchetype). The entity keeps its class and gets the inherited entity's components, so the
	// whole record is then composed onto the inherited record, as a record relative to a prefab is.
	// Example: a map adds the child Lamp under Truck_1, an instance of a prefab P_Truck; P_Truck later gains a child with the same name Lamp.
	if (InLevelRecord.Base == EEntityMetaDataRecordBase::Prefab)
	{
		bOutHasBase = true;
		return InLevels.FindInheritedRecord();
	}
	if (InLevels.Levels.IsEmpty())
	{
		bOutHasBase = false;
		return nullptr;
	}

	// Loading looks for the archetype in one place only: the entity of the same name in the nearest level (Levels[0]), whether or not that
	// level has a record. So that entity's class is the one checked, while the inherited record may come from a farther level.
	// When the classes do not pair, the record has no base and stays a whole value. Loading then keeps two entities, the inherited one
	// under the name and this level's renamed away (X_<base>_0), while the metadata lists one entity with this record. Only reached with
	// hand-made internal names (the editor keeps the unique suffix on rename).
	// @todo_sg_metadata flag it NotRepresentable, on the entity and on its parent's child list
	const FPrefabLevel& NearestLevel = InLevels.Levels[0];
	const FTopLevelAssetPath& NearestCounterpartClassPath = NearestLevel.GetTemplates().GetClassPath(NearestLevel.TemplateEntityId);
	bOutHasBase = HierarchyLoadingRules::CanInheritedEntityBeArchetype(NearestCounterpartClassPath, InLevelRecord.ClassPath, InClassMetaData);
	return bOutHasBase ? InLevels.FindInheritedRecord() : nullptr;
}

void Compose::Private::GatherParentEntityFacts(EIssue InParentEntityIssues, TFunctionRef<HierarchyLoadingRules::EEntityCreatedOnLoad()> InIsCreatedAsChild, TFunctionRef<bool()> InIsAddedAtItsOwnLevel, bool bInOwnRecordUnreadable, FHierarchyIssueFacts& OutFacts)
{
	OutFacts.bParentEntityBaseUnavailable = EnumHasAnyFlags(InParentEntityIssues, EIssue::BaseUnavailable);
	OutFacts.bCreationUnknown = false;
	OutFacts.Dropped = InParentEntityIssues & (EIssue::ClassMissing | EIssue::TemplateChildMissing);
	if (OutFacts.Dropped != EIssue::None)
	{
		return;
	}
	HierarchyLoadingRules::EEntityCreatedOnLoad Created = HierarchyLoadingRules::EEntityCreatedOnLoad::NotCreated;
	if (EnumHasAnyFlags(InParentEntityIssues, EIssue::PlaceholderClass))
	{
		// A placeholder class has no template: only the children the parent's own level added are created
		HierarchyLoadingRules::FChildEntityCreationFacts Facts;
		Facts.bParentEntityHasPlaceholderClass = true;
		Facts.bChildEntityRecordUnreadable = bInOwnRecordUnreadable;
		Created = HierarchyLoadingRules::DoesLoadingCreateChildEntity(Facts, InIsAddedAtItsOwnLevel);
	}
	else
	{
		Created = InIsCreatedAsChild();
	}
	// Unknown keeps the entity: dropping it would claim loading does not create it
	OutFacts.bCreationUnknown = Created == HierarchyLoadingRules::EEntityCreatedOnLoad::Unknown;
	OutFacts.Dropped = Created == HierarchyLoadingRules::EEntityCreatedOnLoad::NotCreated ? EIssue::TemplateChildMissing : EIssue::None;
}

EIssue Compose::Private::DecideHierarchyIssues(const FHierarchyIssueFacts& InFacts, const FPrefabLevels& InLevels)
{
	EIssue Issues = EIssue::None;
	EIssue Dropped = InFacts.Dropped;
	if (Dropped == EIssue::None)
	{
		switch (InFacts.ClassLoadResult)
		{
		case EClassLoadResult::Missing:
			Dropped = EIssue::ClassMissing;
			break;
		case EClassLoadResult::Placeholder:
			Issues |= EIssue::PlaceholderClass;
			break;
		default:
			break;
		}
	}
	if (Dropped != EIssue::None)
	{
		Issues |= Dropped;
	}
	else if (!InFacts.bHasOwnRecord && InLevels.InheritedRecordLevelIndex == INDEX_NONE)
	{
		Issues |= EIssue::RecordMissing;
	}
	for (const FPrefabLevel& Level : InLevels.Levels)
	{
		if (EnumHasAnyFlags(Level.GetTemplates().GetEntityIssues(Level.TemplateEntityId), EIssue::StaleRecord | EIssue::InheritsStaleRecord))
		{
			Issues |= EIssue::InheritsStaleRecord;
			break;
		}
	}
	bool bReadsInheritedRecord = !InFacts.bHasOwnRecord;
	if (bReadsInheritedRecord)
	{
		if (InFacts.bInheritedLevelsIncomplete)
		{
			Issues |= EIssue::BaseUnavailable;
		}
		else if (InLevels.InheritedRecordLevelIndex != INDEX_NONE)
		{
			// The record it reads is the nearest level's that has one: as unknown as that level when that level is BaseUnavailable, or when
			// a prefab saved without metadata, or a level whose record the scan could not use, is nearer than it (HasLevelWithUnknownMetaData)
			const FPrefabLevel& Level = InLevels.Levels[InLevels.InheritedRecordLevelIndex];
			// MetaDataUnreadable on that level is not passed down: its record was read whole, and a level whose record was dropped is nearer
			// (HasLevelWithUnknownMetaData). DuplicateMetadata is: which of its two records is read is arbitrary
			if (EnumHasAnyFlags(Level.GetTemplates().GetEntityIssues(Level.TemplateEntityId), EIssue::BaseUnavailable | EIssue::DuplicateMetadata) || HasLevelWithUnknownMetaData(InLevels.Levels, InLevels.InheritedRecordLevelIndex))
			{
				Issues |= EIssue::BaseUnavailable;
			}
			// The record it reads is that level's, under the names the nearer levels give it: as unrepresented as that level, or as a nearer
			// level without a record, which loading may rename (a template entity renamed on load reads NotRepresentable, FlagHierarchyIssues)
			for (int32 LevelIndex = 0; LevelIndex <= InLevels.InheritedRecordLevelIndex; ++LevelIndex)
			{
				const FPrefabLevel& NearerLevel = InLevels.Levels[LevelIndex];
				if (EnumHasAnyFlags(NearerLevel.GetTemplates().GetEntityIssues(NearerLevel.TemplateEntityId), EIssue::NotRepresentable))
				{
					Issues |= EIssue::NotRepresentable;
					break;
				}
			}
		}
	}
	// Under a parent whose base is unknown, or when whether loading creates the entity is unknown, everything about the entity is unknown,
	// and about every entity under it
	if (InFacts.bParentEntityBaseUnavailable || InFacts.bCreationUnknown)
	{
		Issues |= EIssue::BaseUnavailable;
	}
	return Issues;
}

} // namespace UE::EntityMetaData
