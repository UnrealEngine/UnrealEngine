// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compose/EntityMetaDataCompose.h"
#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataResolve.h"
#include "EntityMetaDataTestHooksPrivate.h"
#include "EntityMetaDataPackageScan.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "LoadingRules/EntityMetaDataHierarchyLoadingRules.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "MetaData/Compose/EntityMetaDataComposeEntityRecordLevel.h"
#include "MetaData/Compose/EntityMetaDataComposeLevelReport.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRulesInternal.h"
#include "MetaData/Record/EntityMetaDataComponentLevelCodec.h"
#include "Algo/AnyOf.h"
#include "Containers/Array.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataLog.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "UObject/PropertyBagRepository.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::EntityMetaData
{

/**
 * Composes one entity's record: what its own level wrote, composed over what its parent levels compose to, into OutComposed.
 *
 * Results, by the mode DecideComposeMode picks:
 *   - OntoInherited: folded over the inherited record, or over the class defaults when the levels hold none. A component naming a class
 *     that is gone flags StaleRecord.
 *   - OwnAdditionsOnly (a placeholder class): only the components this level added.
 *   - CannotCompose (BaseUnavailable): an empty composed record.
 *   - For compose, OutComposed is the pool's composed slot for the record (FMetadataPool::ComposedStorage, an FEntityMetaDataComposedRecord).
 *   - Each component is resolved by the engine over what it inherits (Compose::ComposeEntityRecordLevel).
 *   - Compose adds to the entity the issues compose decided (FEntityMetaDataComposedRecord::Issues: NotRepresentable, StaleRecord) and
 *     bOutBaseUnavailable.
 *
 * Composing starts from the element, because the element is the level's own record as the scan decoded and prepared it, and composing never
 * writes to it. So composing again after a prefab is saved starts from exactly what this level wrote: the only package read again is the saved
 * prefab, by the class metadata.
 *
 * No inherited value is not an issue for records, unlike for other metadata structs. A level that overrode nothing writes nothing at all,
 * and the farthest level resolves against the class defaults, which are always there.
 *
 * Example: a prefab P_Truck with a mesh component Body, and Truck_1, an instance of P_Truck in a map M that sets Body's color to tan:
 *   - Truck_1's composed record holds P_Truck's composed record with Body's color tan (the instance's override, applied over the prefab's
 *     values).
 */
void Compose::Private::ComposeRecord(const FPrefabInheritanceChain& InEntityChain, const FPrefabLevels& InLevels, const FEntityMetaDataSavedRecord& InLevelRecord, UEntityClassMetaData* InClassMetaData, FClassLoadResultCache& InOutClassLoadResults, FEntityMetaDataComposedRecord& OutComposed, bool& bOutBaseUnavailable, Compose::FComposeLevelReport* OutReport)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ComposeRecord);
	const FEntityMetaDataStore& Store = InEntityChain.GetStore();
	bool bHasBase = false;
	const FEntityMetaDataComposedRecord* Inherited = SelectInheritedRecord(InLevels, InLevelRecord, InClassMetaData, bHasBase);

	// A record written against a base the metadata cannot read has nothing to compose onto: everything the entity inherited
	// rather than wrote is missing, and the class defaults wearing this level's overrides would be a guess no consumer could
	// tell from the real value, so nothing is resolved (see DecideComposeMode). A base that is readable but has no child of
	// this name is a different case, decided over the tree (TemplateChildMissing).
	bOutBaseUnavailable = false;
	const EComposeMode Mode = bHasBase ? DecideComposeMode(InEntityChain, InLevels, Inherited, InOutClassLoadResults, bOutBaseUnavailable) : EComposeMode::OntoInherited;

	if (Mode == EComposeMode::CannotCompose)
	{
		// Nothing resolved (see DecideComposeMode): no component, no issue of compose's own
		OutComposed = FEntityMetaDataComposedRecord();
	}
	// With a placeholder class (OwnAdditionsOnly) there is nothing to fold onto, so only the components this level added resolve: its
	// modifications and removals name inherited components the placeholder does not have, as loading does.
	else if (!Compose::ComposeEntityRecordLevel(Mode == EComposeMode::OntoInherited ? Inherited : nullptr, InLevelRecord, OutComposed, Store.HoldsPrefabLevels(), OutReport))
	{
		// A component naming a class that is gone since the record was written: as for a record naming a removed type
		OutComposed.Issues |= EIssue::StaleRecord;
	}
	// A record naming no entity class that could not be resolved (StaleRecord, on the entity besides what this compose finds, or from the
	// fold): what the record wrote is unknown, so any of its components may differ, as for a component list that cannot be read
	// (FEntityMetaDataComposedRecord::bComponentListUnknown)
	const bool bEntityStale = EnumHasAnyFlags(Store.GetEntityIssues(InEntityChain.StoreEntityId), EIssue::StaleRecord);
	if (InLevelRecord.ClassPath.IsNull() && (bEntityStale || EnumHasAnyFlags(OutComposed.Issues, EIssue::StaleRecord)))
	{
		OutComposed.bComponentListUnknown = true;
	}
	// @todo_sg_metadata Add the components the entity's initialization creates once it is loaded (KEB_ComponentCreatesTransformOnInitialization,
	// a known gap). When a world entity with a mesh and no transform_component initializes, the mesh creates transform_component_0. The record
	// holds only what the levels saved: a world entity whose prefab gained a mesh after the entity was saved, or a template-only child whose
	// template child has a mesh and no transform_component, reads no transform_component.
}

/** Whether the entity's own record says it was created at its level (FEntityMetaDataSavedRecord::bCreatedAtThisLevel). */
static bool IsOwnRecordCreatedAtThisLevel(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId)
{
	const FEntityMetaDataSavedRecord* Record = InStore.FindMetadata<FEntityMetaDataSavedRecord>(InId);
	return Record != nullptr && Record->bCreatedAtThisLevel;
}

/**
 * Whether a child record of the entity whose levels are InParentEntityLevels exists once the package is loaded.
 *
 * Results: kept, not kept, or Unknown (see the two lists below).
 *
 * This is because loading creates a child it inherited from a template only while that template still has a child of that name, and
 * always creates a child some level added itself.
 *   - Measured by ManualOnly.EntityMetaData.Probe.EngineBugs: a prefab child renamed, moved or deleted since the package was saved is not
 *     created, overridden or not, while a child the instance added survives.
 *   - Matches loading on purpose, see KEB_InheritedChildNeedsTemplateChild in EntityMetaDataKnownEngineBehaviors.h.
 *
 * Kept when:
 *   - the nearest level of the parent's chain that decides about the child's name still has it (FindInheritedChildEntity: Found). A level that
 *     removed it, inline or by a removal placeholder, decides like one that lost it: the LateRemoveChild group of
 *     ManualOnly.EntityMetaData.Parity.Combinations pins a prefab removing a child a derived level's package still exports. A prefab level
 *     that saved its owned entities array whole (FPrefabLevel::bOwnedEntitiesWhole) decides about every name: without a template child of
 *     the child's name there, the child is not kept;
 *   - or the child's own record says it was created at its level (FEntityMetaDataSavedRecord::bCreatedAtThisLevel);
 *   - or the parent's own record saved its owned entities array whole (FEntityMetaDataRecordDecoded::bOwnedEntitiesWhole): loading takes the
 *     array as saved.
 *
 * Unknown (HierarchyLoadingRules::EEntityCreatedOnLoad::Unknown) instead of not kept when a fact that could keep the child cannot be read:
 *   - the child's or the parent's own record (MetaDataUnreadable with no record kept: a package saved with entity metadata off, a damaged
 *     payload, a record of another format version): whether the child's level added it, or whether the parent's array was saved whole, is
 *     unknown;
 *   - a level of the parent's chain nearer than the level that decides about the child, or than every level when none does: a prefab
 *     loading finds but whose metadata cannot be read, as the parent's innermost prefab instance root
 *     (FPrefabInheritanceChain::bInnerPrefabInstanceRootUnreadable) or as a parent class of one of its chains
 *     (FPrefabLevels::FirstUnreadableParentClassLevelIndex).
 * The child then reads BaseUnavailable (DecideHierarchyIssues) rather than TemplateChildMissing, which would say loading drops it.
 *
 * It handles these cases:
 *   - A child the parent's own level removed, or a removal placeholder of the parent names, is not kept, even with a package of its own:
 *     the removal wins on load, unless the parent saved its owned entities array whole.
 *   - An entity created at its level always writes its record, so a child with no record of its own was inherited: kept only while its
 *     template exists.
 *   - A package saved before records existed has no record anywhere and cannot say either way. Its entities are RecordMissing: every
 *     reader returns Unavailable for them.
 *
 * Example: a prefab P_Truck with a child entity Trailer, and Truck_1, an instance of P_Truck in a map M. P_Truck renames Trailer to Cart
 * after map M was saved:
 *   - Truck_1's Trailer is not kept (P_Truck's template no longer has a child Trailer);
 *   - unless map M created Truck_1's Trailer itself (the Trailer record's bCreatedAtThisLevel is true): then it is kept.
 */
static HierarchyLoadingRules::EEntityCreatedOnLoad ExistsWhenLoaded(FEntityMetaDataId InChildId, FEntityMetaDataId InParentId, const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, const Compose::Private::FPrefabLevels& InParentEntityLevels, FName InChildName, UEntityClassMetaData* InClassMetaData)
{
	// The child and the parent are entities of the store of the parent's chain
	const FEntityMetaDataStore& Store = InParentEntityChain.GetStore();
	const TConstArrayView<Compose::Private::FPrefabLevel> ParentEntityLevels = InParentEntityLevels.Levels;
	HierarchyLoadingRules::FChildEntityCreationFacts Facts;
	Facts.bParentEntityHasPrefabLevels = !ParentEntityLevels.IsEmpty();
	const FEntityMetaDataSavedRecord* ParentEntityRecord = Store.FindMetadata<FEntityMetaDataSavedRecord>(InParentId);
	Facts.bParentEntityOwnedEntitiesWhole = ParentEntityRecord != nullptr && ParentEntityRecord->Decoded.bOwnedEntitiesWhole;
	// A removal of the parent's own level, or a removal placeholder that names the child, wins on load over the child's own package
	// (KEB_UndoneExternalChildRemovalKeptOnDisk), as Read::GetResolvedChildren decides; a parent whose owned entities array was saved whole
	// takes its children as saved
	if (!Facts.bParentEntityOwnedEntitiesWhole && ((InParentEntityLevels.OwnRemovedEntities != nullptr && InParentEntityLevels.OwnRemovedEntities->Contains(InChildName)) || HierarchyLoadingRules::IsRemovedByRemovalPlaceholder(InParentEntityChain, InChildName, InClassMetaData)))
	{
		return HierarchyLoadingRules::EEntityCreatedOnLoad::NotCreated;
	}
	// A record the scan dropped says nothing; one it kept is known even when another payload of the entity was unreadable
	Facts.bParentEntityRecordUnreadable = ParentEntityRecord == nullptr && EnumHasAnyFlags(Store.GetEntityIssues(InParentId), EIssue::MetaDataUnreadable);
	Facts.bChildEntityRecordUnreadable = Store.FindMetadata<FEntityMetaDataSavedRecord>(InChildId) == nullptr && EnumHasAnyFlags(Store.GetEntityIssues(InChildId), EIssue::MetaDataUnreadable);
	EIssue NearestIssues = EIssue::None;
	// A level that removed the child is as good as no template child: loading finds no archetype for it there
	const Compose::Private::FInheritedChildEntity InheritedChildEntity = Compose::Private::FindInheritedChildEntity(ParentEntityLevels, InChildName);
	if (InheritedChildEntity.GetState() == Compose::Private::EInheritedChildEntity::Found)
	{
		NearestIssues = ParentEntityLevels[InheritedChildEntity.DecidingLevelIndex].GetTemplates().GetEntityIssues(InheritedChildEntity.TemplateChildId);
		Facts.NearestTemplateChildIssues = &NearestIssues;
	}
	// The levels nearer than the first one whose metadata cannot be read are known; an unreadable innermost prefab instance root's levels
	// would be the farthest of all (FPrefabInheritanceChain::LevelPaths lists the outermost prefab instance root first)
	int32 NumKnownLevels = ParentEntityLevels.Num();
	if (InParentEntityLevels.HasUnreadableParentClass())
	{
		NumKnownLevels = InParentEntityLevels.FirstUnreadableParentClassLevelIndex;
	}
	if (InParentEntityLevels.HasUnreadableParentClass() || InParentEntityChain.bInnerPrefabInstanceRootUnreadable)
	{
		Facts.bNearerLevelUnreadable = InheritedChildEntity.DecidingLevelIndex == INDEX_NONE || InheritedChildEntity.DecidingLevelIndex >= NumKnownLevels;
	}
	return HierarchyLoadingRules::DoesLoadingCreateChildEntity(Facts, [&Store, InChildId]() { return IsOwnRecordCreatedAtThisLevel(Store, InChildId); });
}

/**
 * Whether loading would give this entity subobjects of other classes than the record it inherits says.
 *
 * Asked only for an instance entity that has no record of its own. One with a record applies its package's saved classes in its own fold
 * (ApplyExportSubObjectClasses).
 *
 * This is needed because such an entity takes every value from the record it inherits from its prefab.
 *   - But loading creates the subobjects its own package saved (a material slot's wrapper subobject, for example) with the class that
 *     package saved them with, even after the prefab changed that class (KEB_InstanceSubObjectKeepsSavedClass).
 *   - The inherited record then describes subobjects loading does not create: the entity is flagged NotRepresentable instead of read wrong.
 *
 * Steps:
 *   - the scan keeps the classes of the subobjects the entity's package saved, per component (FEntityMetaDataExportClasses);
 *   - each component of the inherited record is compared with them by its name;
 *   - except a component loading does not take from the record that way (RecordLoadingRules::GetInheritedSubObjectClasses): one its package
 *     saved with another class, or one an instance-only class redirect removes, whose subobjects loading drops.
 *
 * Example: a prefab P_Truck whose mesh component's material slot 0 holds a wrapper of class A; Truck_1, an instance of P_Truck with no record
 * of its own, saved in a map M. P_Truck then changes the slot 0 wrapper to class B and map M is not saved again.
 *   - Loading map M gives Truck_1 a wrapper of class A, the inherited record says B: returns true.
 */
static bool KeepsExportClassesTheRecordLacks(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId, const Compose::Private::FPrefabLevels& InLevels)
{
	if (InStore.FindMetadata<FEntityMetaDataExportClasses>(InId) == nullptr)
	{
		return false;
	}
	const FEntityMetaDataComposedRecord* Record = InLevels.FindInheritedRecord();
	// Taken after the inherited record is found (the levels, whose gathering can read class metadata, FindOrLoad, were gathered before): from
	// here to the end nothing reads or changes a store, so the pool element it points into stays where it is
	const FEntityMetaDataExportClasses* Saved = InStore.FindMetadata<FEntityMetaDataExportClasses>(InId);
	if (Record == nullptr || Saved == nullptr)
	{
		return false;
	}
	for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : Record->Components)
	{
		const FEntityMetaDataComponentHeader* Header = Pair.Value.Header.GetPtrOrNull();
		if (Header == nullptr || RecordLoadingRules::GetInheritedSubObjectClasses(*Saved, Pair.Key, Pair.Value.Class, /*bPrefabLevel*/ false) != Record::EInheritedSubObjectClasses::KeepExportClass)
		{
			continue;
		}
		if (Record::KeepsAnyExportSubObjectClass(*Header, *Saved, Pair.Key))
		{
			return true;
		}
	}
	return false;
}

/**
 * Whether loading creates the entity under another name than the one the store holds it by: a class redirect with value changes renames
 * the entity, or an entity it is inside of. The scan flags the renamed entity only (FEntityRecord::bRenamedOnLoad), so the store's ancestors
 * are walked: that covers the entities its package saves inside it and the children an owner saves in packages of their own, whose saved
 * paths go through the old name.
 */
static bool IsRenamedOnLoad(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId)
{
	for (FEntityMetaDataId Current = InId; Current.IsSet(); Current = InStore.GetParent(Current))
	{
		if (InStore.GetRecord(Current).bRenamedOnLoad)
		{
			return true;
		}
	}
	return false;
}

/**
 * Whether the package of an instance's entity without a record of its own saves a component or subobject that a class redirect with value
 * changes renames on load: the entity's FEntityMetaDataExportClasses, the classes of what the package saves below the entity. The entity
 * reads its record from its parent levels, whose names loading no longer gives that object.
 *
 * Example: Truck_1, an instance of P_Truck with no record of its own whose map package saves the mesh component Body, and the value change
 * Body -> emr_body registered on the mesh's class: loading creates Truck_1's component as emr_body.
 */
static bool SavesExportRenamedOnLoad(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId)
{
	const FEntityMetaDataExportClasses* SavedClasses = InStore.FindMetadata<FEntityMetaDataExportClasses>(InId);
	if (SavedClasses == nullptr)
	{
		return false;
	}
	for (const TPair<FString, FSoftClassPath>& ExportKeyAndClass : SavedClasses->ClassesByExportKey)
	{
		// The export key is "Body" for a component and "Body.TanWrapper_0" for a subobject: its last name is the object's own name
		int32 Dot = INDEX_NONE;
		const FName ObjectName(ExportKeyAndClass.Key.FindLastChar(TEXT('.'), Dot) ? ExportKeyAndClass.Key.RightChop(Dot + 1) : ExportKeyAndClass.Key);
		FName NewName;
		if (Record::FindExportRenameOnLoad(ExportKeyAndClass.Value.GetAssetPath(), ObjectName, NewName))
		{
			return true;
		}
	}
	return false;
}

/**
 * Flags the compose-time issues decided over the hierarchy rather than per metadata struct, for one entity of the store (DecideHierarchyIssues).
 *
 * Results, the issues flagged:
 *   - TemplateChildMissing: a leftover child loading does not create, and its descendants;
 *   - ClassMissing: an entity whose class loading cannot find, and its descendants;
 *   - PlaceholderClass: the same entity created with a placeholder class, which keeps only the children its own level added;
 *   - InheritsStaleRecord: an entity folding from a stale level;
 *   - RecordMissing: no level has a record for the entity;
 *   - BaseUnavailable: an entity without a record of its own reading an unknown one, an entity whether loading creates it cannot be told
 *     (ExistsWhenLoaded answers Unknown), and every entity whose parent is BaseUnavailable;
 *   - NotRepresentable: an entity without a record of its own reading a NotRepresentable level's record, or such an instance entity (not in a
 *     prefab's template) whose package saved subobjects of other classes than the record it inherits says (KeepsExportClassesTheRecordLacks)
 *     or saved an object a class value redirect renames (SavesExportRenamedOnLoad); an entity loading creates under another name, or below
 *     one (IsRenamedOnLoad).
 *
 * Steps:
 *   - what drops the parent drops the entity;
 *   - whether loading creates the entity as its parent's child is decided from the parent's issues and levels;
 *   - the parent is composed first (ComposeEntityAndParents), so a dropped parent's descendants are dropped with it whatever the record
 *     order.
 */
static void FlagHierarchyIssues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, const Compose::Private::FPrefabLevels& InLevels, FEntityMetaDataId InParentId, UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore, Compose::Private::FClassLoadResultCache& InOutClassLoadResults)
{
	// No depth bound: the store's tree comes from path prefixes (FEntityMetaDataStore's parent is the nearest ancestor path), so it has no
	// cycle, and ComposeEntityAndParents composes the parent first through an unbounded walk up the same links
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::FlagHierarchyIssues);
	check(&InOutStore == InEntityChain.Store);
	const FEntityMetaDataId Id = InEntityChain.StoreEntityId;

	// What the parent, composed first (ComposeEntityAndParents), hands down (GatherParentEntityFacts). Whether loading creates this entity as the
	// parent's child is decided over the parent's levels
	Compose::Private::FHierarchyIssueFacts HierarchyFacts;
	// An entity whose package could not be read again keeps the record, class and parent read before (FEntityMetaDataStore::MarkContentsStale):
	// whether loading creates it and finds its class cannot be decided from those, and such a decision would rank before MetaDataUnreadable
	const bool bStaleContents = InOutStore.HasStaleContents(Id);
	if (InParentId.IsSet() && !bStaleContents)
	{
		Compose::Private::GatherParentEntityFacts(InOutStore.GetEntityIssues(InParentId), [&InOutStore, Id, InParentId, InClassMetaData]()
		{
			const Compose::Private::FPrefabInheritanceChain ParentEntity = Compose::Private::MakeInheritanceChain(InOutStore, InParentId, InClassMetaData);
			const Compose::Private::FPrefabLevels ParentEntityLevels = Compose::Private::MakePrefabLevels(ParentEntity, InClassMetaData);
			return ExistsWhenLoaded(Id, InParentId, ParentEntity, ParentEntityLevels, InOutStore.GetRecord(Id).Name, InClassMetaData);
		}, [&InOutStore, Id]() { return IsOwnRecordCreatedAtThisLevel(InOutStore, Id); }, InOutStore.FindMetadata<FEntityMetaDataSavedRecord>(Id) == nullptr && EnumHasAnyFlags(InOutStore.GetEntityIssues(Id), EIssue::MetaDataUnreadable), HierarchyFacts);
	}
	if (HierarchyFacts.Dropped == EIssue::None && !bStaleContents)
	{
		HierarchyFacts.ClassLoadResult = InOutClassLoadResults.Get(InOutStore.GetClassPath(Id));
	}
	HierarchyFacts.bHasOwnRecord = InOutStore.FindMetadata(Id, FEntityMetaDataSavedRecord::StaticStruct()) != nullptr;
	HierarchyFacts.bInheritedLevelsIncomplete = InLevels.HasUnreadableParentClass() || InEntityChain.bInnerPrefabInstanceRootUnreadable;
	EIssue Issues = DecideHierarchyIssues(HierarchyFacts, InLevels);
	// An instance's entity its package exports without a record of its own reads its record from the parent levels, but loading creates
	// the subobjects the package saved under that entity with the classes the package saved them with (KEB_InstanceSubObjectKeepsSavedClass):
	// where one of those classes differs from the class the inherited record names, the record does not describe the entity
	if (!HierarchyFacts.bHasOwnRecord && !InOutStore.HoldsPrefabLevels() && (KeepsExportClassesTheRecordLacks(InOutStore, Id, InLevels) || SavesExportRenamedOnLoad(InOutStore, Id)))
	{
		Issues |= EIssue::NotRepresentable;
	}
	// An entity loading creates under the name a class value redirect gives, or one below it: its saved path names no entity loading creates
	if (IsRenamedOnLoad(InOutStore, Id))
	{
		Issues |= EIssue::NotRepresentable;
	}
	InOutStore.AddEntityIssue(Id, Issues);
}

/**
 * A value that changes when what composing reads outside the store and the class metadata changes at runtime.
 *
 * What it covers, and when each changes in an editor session:
 *   - where recorded property names and class paths lead (Generated::GetRecordReadRevision): whenever the engine's redirects change, e.g. a
 *     game feature plugin mounted while editing reads its [CoreRedirects];
 *   - the record rules registered (Rules::GetComponentRecordRulesRevision): at startup with each component module; later only for a module
 *     loaded after a world composed, or a rule patched by Live Coding;
 *   - whether the engine's instance data object placeholders replace missing type imports (the placeholders on, with their feature
 *     ReplaceMissingTypeImportsOnLoad): set by config at startup, changed only from the console.
 *
 * A change can reach any entity, so a compose that finds it changed since the store's last one composes the whole store
 * (MarkAllComposeDirtyIfInputsChanged). Checking costs three reads per compose.
 *
 * The result is never 0, the value of a store never composed.
 */
uint32 Compose::Private::GetComposeInputsHash()
{
	uint32 Inputs = HashCombineFast(Rules::GetComponentRecordRulesRevision(), Generated::GetRecordReadRevision());
	Inputs = HashCombineFast(Inputs, ::GetTypeHash(UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectFeatureEnabled(UE::FPropertyBagRepository::EPlaceholderObjectFeature::ReplaceMissingTypeImportsOnLoad)));
	return Inputs | 1;
}

bool Compose::Private::AreComposeInputsCurrent(const FEntityMetaDataStore& InStore)
{
	return InStore.GetComposeInputsHash() == Compose::Private::GetComposeInputsHash();
}

/** The depth of the open FComposeInputsSyncScope: only the outermost syncs. Game thread. */
static int32 GComposeInputsSyncDepth = 0;

Compose::Private::FComposeInputsSyncScope::FComposeInputsSyncScope(UEntityClassMetaData* InClassMetaData)
{
	check(IsInGameThread());
	if (GComposeInputsSyncDepth++ == 0 && InClassMetaData != nullptr)
	{
		InClassMetaData->SyncComposeInputs();
	}
}

Compose::Private::FComposeInputsSyncScope::~FComposeInputsSyncScope()
{
	--GComposeInputsSyncDepth;
}

bool Compose::Private::AreComposeInputsSynced()
{
	return GComposeInputsSyncDepth > 0;
}

/** Marks the whole store dirty for composing when what composing reads outside it changed since its last compose (GetComposeInputsHash). */
static void MarkAllComposeDirtyIfInputsChanged(FEntityMetaDataStore& InOutStore)
{
	const uint32 CurrentInputs = Compose::Private::GetComposeInputsHash();
	if (InOutStore.GetComposeInputsHash() != CurrentInputs)
	{
		InOutStore.MarkAllComposeDirty();
		InOutStore.SetComposeInputsHash(CurrentInputs);
	}
}

namespace Compose
{

/** The issues composing decides, afresh every time it composes an entity; the scan-time ones (ScanTimeIssues) are facts about the file. */
static constexpr EIssue ComposeTimeIssues = EIssue::StaleRecord | EIssue::BaseUnavailable | EIssue::TemplateChildMissing | EIssue::InheritsStaleRecord | EIssue::RecordMissing | EIssue::ClassMissing | EIssue::PlaceholderClass | EIssue::NotRepresentable;

} // namespace Compose

/**
 * Composes one entity, unless it is composed already (not dirty for composing, FEntityRecord::bComposeDirty).
 *
 * Steps:
 *   1. its inputs;
 *   2. its levels, gathered once (MakeInheritanceChain, MakePrefabLevels);
 *   3. its records (ComposeRecord);
 *   4. its hierarchy issues (FlagHierarchyIssues); it is then no longer dirty.
 * Each entity is composed once however many entities ask for it, and always after what it reads.
 *
 * Its inputs:
 *   - its parent, which hands its hierarchy issues down to it, composed first by the same function;
 *   - the levels it folds from (its prefab chain, and the prefabs enclosing it). These are entities of class template stores, never of this
 *     store, composed already (see UEntityClassMetaData::FindOrLoad).
 * Nothing else of this store is read: not its children, its siblings, nor any other entity's composed record.
 */
static void ComposeEntityAndParents(FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore, Compose::Private::FClassLoadResultCache& InOutClassLoadResults)
{
#if WITH_DEV_AUTOMATION_TESTS
	++Tests::Hooks::GetWorkCounts().NumComposeCalls;
#endif
	if (!InOutStore.IsComposeDirty(InId))
	{
		return;
	}
	const FEntityMetaDataId Parent = InOutStore.GetParent(InId);
	if (Parent.IsSet())
	{
		// The parent entity first, for the hierarchy issues it hands down (FlagHierarchyIssues), not for the record fold: the inherited record
		// comes from a prefab's template store, never from this store
		ComposeEntityAndParents(Parent, InClassMetaData, InOutStore, InOutClassLoadResults);
	}

#if WITH_DEV_AUTOMATION_TESTS
	++Tests::Hooks::GetWorkCounts().NumComposed;
	Tests::Hooks::CaptureComposedEntity(InOutStore.GetEntityPath(InId));
#endif
	InOutStore.ClearComposeDirty(InId);

	// Compose-time issues are decided afresh and never carried over. They are statements about the class metadata as it was at the time,
	// and a prefab that has since become readable gives an orphaned payload its template back, or its child back. Only these: a scan-time
	// issue is a fact about the file, which composing cannot change.
	InOutStore.ClearEntityIssues(InId, Compose::ComposeTimeIssues);

	// The entity's levels, gathered once now that its parent is composed (the base and tree checks read the composed state of what it inherits
	// from), for its records' fold and its hierarchy issues alike
	const Compose::Private::FPrefabInheritanceChain EntityChain = Compose::Private::MakeInheritanceChain(InOutStore, InId, InClassMetaData);
	const Compose::Private::FPrefabLevels Levels = Compose::Private::MakePrefabLevels(EntityChain, InClassMetaData);
	// Only the override record composes, whole values included (see SelectInheritedRecord): every other payload (the scan's
	// FEntityMetaDataExportClasses, or a struct another writer of package structured metadata adds) is a whole-value struct, whose
	// composed value is the nearest level that has it. A second saved record of a DuplicateMetadata entity is not composed: no reader
	// reads it (FEntityMetaDataStore::FindSavedRecordRef).
	if (const FMetadataRef* RecordRef = InOutStore.FindSavedRecordRef(InId))
	{
		// The first compose of the pool sizes its composed slots here, which moves them: Composed stays valid only while nothing adds or removes
		// an element of this store's pools, which ComposeRecord does not (the inherited values come from the prefabs' template stores)
		FEntityMetaDataComposedRecord& Composed = InOutStore.GetMutableComposedRecord(*RecordRef);
		bool bBaseUnavailable = false;
		Compose::Private::ComposeRecord(EntityChain, Levels, *InOutStore.GetSavedRecord(*RecordRef), InClassMetaData, InOutClassLoadResults, Composed, bBaseUnavailable);
		if (bBaseUnavailable)
		{
			InOutStore.AddEntityIssue(InId, EIssue::BaseUnavailable);
		}
		// What compose found: StaleRecord, and NotRepresentable when loading builds part of the entity in a way no level of its record
		// represents (FEntityMetaDataComposedRecord::Issues), with which every reader of it returns Unavailable
		if (Composed.Issues != EIssue::None)
		{
			InOutStore.AddEntityIssue(InId, Composed.Issues);
		}
	}

	FlagHierarchyIssues(EntityChain, Levels, Parent, InClassMetaData, InOutStore, InOutClassLoadResults);
}

/**
 * Readies a compose: whether ComposeDirtyEntities (and the test hook Tests::Hooks::ComposeEntity) can compose.
 *
 * Called before composing, once the store is checked and the metadata held in use.
 *
 * Steps:
 *   - what composing reads outside the store is brought up to date: the property redirects, unless an FComposeInputsSyncScope synced them;
 *   - the whole store is marked dirty when an input changed since its last compose (MarkAllComposeDirtyIfInputsChanged);
 *   - OutClassLoadResults is readied.
 *
 * Returns false, with nothing done, without class metadata.
 */
static bool BeginCompose(UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore, Compose::Private::FClassLoadResultCache& OutClassLoadResults)
{
	if (InClassMetaData == nullptr)
	{
		return false;
	}
	// Records composed now follow the property redirects registered now; inside a world entry point they were synced once for every compose
	// it runs (FComposeInputsSyncScope)
	if (!Compose::Private::AreComposeInputsSynced())
	{
#if WITH_DEV_AUTOMATION_TESTS
		++Tests::Hooks::GetWorkCounts().NumComposeInputsRefreshes;
#endif
		Generated::RefreshMirroredPropertyRedirects();
	}
	MarkAllComposeDirtyIfInputsChanged(InOutStore);
	// Whether loading finds each class is asked once per compose: a prefab deleted or restored since is seen at the next one
	OutClassLoadResults.ClassMetaData = InClassMetaData;
	return true;
}

void Compose::ComposeDirtyEntities(UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore)
{
	check(IsInGameThread());
	if (!ensureMsgf(!InOutStore.IsBroadcastingChanging(), TEXT("Compose::ComposeDirtyEntities from an OnChanging listener of the store: refused (the change being announced has not been made yet)")))
	{
		return;
	}
	// Classes, defaults levels and generated structs are held across the compose: what would free them waits
	const FMetaDataUseScope UseScope;
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ComposeDirtyEntities);
	Compose::Private::FClassLoadResultCache ClassLoadResults;
	if (!BeginCompose(InClassMetaData, InOutStore, ClassLoadResults))
	{
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	++Tests::Hooks::GetWorkCounts().NumComposeBatches;
	Tests::Hooks::GetWorkCounts().NumComposeDirty += InOutStore.NumComposeDirty();
#endif

	TArray<FEntityMetaDataId> Dirty;
	InOutStore.TakeEntitiesToCompose(Dirty);
	for (const FEntityMetaDataId Id : Dirty)
	{
		ComposeEntityAndParents(Id, InClassMetaData, InOutStore, ClassLoadResults);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void Tests::Hooks::ComposeEntity(FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore)
{
	check(IsInGameThread());
	if (!ensureMsgf(!InOutStore.IsBroadcastingChanging(), TEXT("Tests::Hooks::ComposeEntity from an OnChanging listener of the store: refused (the change being announced has not been made yet)")))
	{
		return;
	}
	const FMetaDataUseScope UseScope;
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ComposeEntity);
	Compose::Private::FClassLoadResultCache ClassLoadResults;
	if (BeginCompose(InClassMetaData, InOutStore, ClassLoadResults))
	{
		ComposeEntityAndParents(InId, InClassMetaData, InOutStore, ClassLoadResults);
	}
}
#endif // WITH_DEV_AUTOMATION_TESTS

} // namespace UE::EntityMetaData
