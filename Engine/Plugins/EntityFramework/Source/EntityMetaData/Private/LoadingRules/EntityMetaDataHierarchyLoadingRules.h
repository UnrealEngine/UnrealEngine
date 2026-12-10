// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "EntityMetaDataStore.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

class UEntityClassMetaData;

namespace UE::EntityMetaData
{
struct FEntityClassMetaData;
}

namespace UE::EntityMetaData::HierarchyLoadingRules
{

/** The template entity of a template store at InTemplateEntityPath (the names down from the class default object), or an unset id. */
FEntityMetaDataId FindTemplateEntity(const FEntityMetaDataStore& InTemplates, FTemplateEntityPathView InTemplateEntityPath);

/** The child of the template entity InParentId of InStore with this name, or an unset id. */
FEntityMetaDataId FindChildByName(const FEntityMetaDataStore& InStore, FEntityMetaDataId InParentId, FName InName);

} // namespace UE::EntityMetaData::HierarchyLoadingRules

/**
 * The loading rules of the entity hierarchy, applied across entities.
 *
 * Results:
 *   - how loading meets an entity's class (found, missing, placeholder);
 *   - which children loading creates;
 *   - which archetype an inherited child takes;
 *   - which inherited child a removed-child placeholder removes.
 *
 * Every function here reproduces a behavior of loading that only exists as a step applied to live objects while a package loads (the
 * linker's class import, object instancing, the external objects override helper, the entity's initialization), so there is nothing to
 * call on plain data.
 *   - The rest of the metadata code calls these functions and applies no loading rule of its own.
 *   - Each function says what loading does, where the engine does it, and which tests pin it: when the engine changes one of these
 *     behaviors, those tests fail and point here.
 *
 * Related rules that live elsewhere:
 *   - the rules of this kind that the package scan and the class metadata apply while they read a package (the instance-only class
 *     redirects, a prefab loaded without compile on load, a renamed or moved prefab's redirector) are in EntityMetaDataScanLoadingRules.h,
 *     next to this file;
 *   - rules applied when resolving one entity's record (components: rename, pairing, one per type, replacements; values: asset path as
 *     loaded) are in EntityMetaDataRecordLoadingRules.h in the Entity module.
 */
namespace UE::EntityMetaData::HierarchyLoadingRules
{

/** How loading meets an entity's class; see EIssue::ClassMissing and PlaceholderClass. */
enum class EClassLoadResult : uint8
{
	Found,
	Missing,
	Placeholder,
};

/**
 * Whether loading finds an entity's class.
 *
 * Results:
 *   - Found: a class in memory, or one whose package is on disk, can be read and holds it (a prefab, with or without metadata);
 *   - Missing: any other class fails the import, so loading creates neither the entity nor anything inside it;
 *   - Placeholder: with instance data object placeholders on, loading creates the entity with a placeholder class instead, for any class
 *     that is not native (LinkerLoad.cpp, TryCreatePlaceholderClassImport, which allows Verse classes and entity prefabs:
 *     CanCreatePropertyBagPlaceholderTypeForImportClass).
 *
 * It also handles these cases:
 *   - a placeholder class left in memory by such a load is still the class loading cannot find;
 *   - a prefab class not in memory loads only with its parent class: when a class up its parent chain (as the packages name it, up to a
 *     class in memory) is not found, loading fails the prefab class too ("both will fail to load", FLinkerLoad::CreateExport). It is decided
 *     as for a class whose package is gone.
 *
 * Pinned by: Parity.MissingPrefab (every mode, placeholders off and on, a deleted parent prefab), Parity.VerseClassDeleted.
 */
EClassLoadResult DecideClassLoadResult(const FTopLevelAssetPath& InClassPath, UEntityClassMetaData& InClassMetaData);

/** What DoesLoadingCreateChildEntity decides from, gathered by the tree pass. */
struct FChildEntityCreationFacts
{
	/** The parent is created with a placeholder class (see EClassLoadResult::Placeholder): a placeholder class has no template. */
	bool bParentEntityHasPlaceholderClass = false;

	/** Some level of the parent's class chain has metadata, so the parent has inherited children. */
	bool bParentEntityHasPrefabLevels = false;

	/** The issues of the nearest prefab level's child of the same name, or null when no level has one. */
	const EIssue* NearestTemplateChildIssues = nullptr;

	/** The parent's own level saved its owned entities array whole (FEntityMetaDataRecordDecoded::bOwnedEntitiesWhole). */
	bool bParentEntityOwnedEntitiesWhole = false;

	/**
	 * The parent's own record could not be read (EIssue::MetaDataUnreadable, no record kept): whether the parent's level saved its owned
	 * entities array whole is unknown.
	 */
	bool bParentEntityRecordUnreadable = false;

	/**
	 * The child's own record could not be read (EIssue::MetaDataUnreadable, no record kept): whether the child's own level added it is
	 * unknown.
	 */
	bool bChildEntityRecordUnreadable = false;

	/**
	 * A level of the parent's chain whose metadata cannot be read (a prefab loading finds without readable metadata, see
	 * Compose::Private::IsPrefabClassUnreadable) is nearer than the level NearestTemplateChildIssues comes from, or the parent's levels hold
	 * no child of the name at all: that unknown level may add, keep or remove the child.
	 */
	bool bNearerLevelUnreadable = false;
};

/** Whether loading creates a child entity, as far as the metadata can tell (DoesLoadingCreateChildEntity). */
enum class EEntityCreatedOnLoad : uint8
{
	/** Loading creates the child. */
	Created,

	/** Loading does not create the child: EIssue::TemplateChildMissing. */
	NotCreated,

	/**
	 * A fact the answer rests on cannot be read (FChildEntityCreationFacts: bParentEntityRecordUnreadable, bChildEntityRecordUnreadable,
	 * bNearerLevelUnreadable): the child is kept and reads Unavailable (EIssue::BaseUnavailable) rather than NotPresent, which would claim
	 * loading drops it.
	 */
	Unknown,
};

/**
 * Whether a child entity exists once its parent's package is loaded.
 *
 * Results:
 *   - a child inherited from a prefab's template is created only while that template still has a child of the same name, and only while
 *     the prefab level of that template child creates the template child itself (no ClassMissing or TemplateChildMissing on it);
 *   - a child that its own level added (InIsAddedAtItsOwnLevel, read from the child's own record) is always created;
 *   - a parent with a placeholder class has no template: only the children their own level added are created;
 *   - a parent with no prefab level in metadata: every child is created (every child is authored where it is saved);
 *   - a parent whose own level saved its owned entities array whole: every child it saved is created, its template's or not;
 *   - Unknown, never NotCreated, when no known fact creates the child and one that could is unreadable: the parent's record (its owned
 *     entities array may be whole), the child's record (its level may have added it), or a level of the parent's chain nearer than the
 *     nearest level that names the child.
 *
 * Example: a prefab P_Truck whose template has a child entity Wheel, and Truck_1, an instance of P_Truck placed in a map M:
 *   - Truck_1's Wheel after P_Truck's template renamed, moved or deleted Wheel: not created, overridden in map M or not (the template no
 *     longer has a Wheel);
 *   - a child entity Light that the user added under Truck_1 in map M: created (map M added Light);
 *   - Light again, with map M saved with entity metadata off (no record for Light, MetaDataUnreadable): Unknown (map M may have added
 *     Light, and does here).
 *
 * Pinned by: Probe.EngineBugs, StructureRecord.TemplateChildMissing, Parity.ChildStructure, Parity.MissingPrefab,
 * Parity.CommitOnSave.SavedWithoutMetaData, Parity.CommitOnSave.AddedChildRecordUnreadable, Parity.ParentChain.UnknownBase.
 */
EEntityCreatedOnLoad DoesLoadingCreateChildEntity(const FChildEntityCreationFacts& InFacts, TFunctionRef<bool()> InIsAddedAtItsOwnLevel);

/**
 * Whether loading can make an inherited entity of the same name, of the class at InInheritedEntityClassPath, the archetype of an entity of
 * the class at InEntityClassPath whose record was written with no base (a whole value).
 *
 * Results: true when the inherited entity's class is the entity's class or a subclass of it (not the other way around).
 *
 * This is because an entity's archetype is the entity of its name under its outer's archetype whose class is the entity's class or a subclass
 * of it (FindArchetypeFromRequiredInfoImpl, FindObjectWithOuter with the class, as for components:
 * UE::EntityMetaData::RecordLoadingRules::PairsWithArchetype).
 *   - When a parent level gains an entity of that name since, of that class or a subclass, loading merges the two: the entity keeps its own
 *     class and gets the inherited entity's components.
 *   - An inherited entity of any other class is not the entity's base.
 *
 * Steps: asked of the classes when both are in memory, else along the prefab parent chain InClassMetaData reads (loads nothing).
 *
 * Example (measured), with a prefab P_Base, Base_1, an instance of P_Base placed in a map M, and a plain entity Cargo that the user added
 * under Base_1 in map M. P_Base's template later gains a child Cargo that is an instance of a prefab P_Truck:
 *   - true (P_Truck's class is a subclass of the plain entity class);
 *   - so map M's Cargo keeps the plain entity class and gets the components of P_Base's Cargo.
 *
 * Pinned by: Parity.LoadingRuleCoverage.SameNameChildGainedByThePrefab (same class, and a truck prefab instance under a plain entity's name),
 * KnownEngineBehavior.ArchetypeByClassAndName, Parity.ParentChain.RenamedParentPrefab (a parent chain naming a renamed prefab by its old
 * path, through its redirector).
 */
bool CanInheritedEntityBeArchetype(const FTopLevelAssetPath& InInheritedEntityClassPath, const FTopLevelAssetPath& InEntityClassPath, UEntityClassMetaData* InClassMetaData);

/**
 * The archetype path of the inherited child InChildName of a parent entity: the entity of that name under the parent entity's archetype
 * (UObjectArchetype.cpp: an entity's archetype is the entity of the same name under its outer's archetype).
 *
 * Results:
 *   - the child's path under the template entity that is the parent entity's archetype;
 *   - unset when the parent entity's archetype is no template entity (no prefab around the parent has metadata), so the parent has no
 *     inherited children.
 *
 * It is used to match removal placeholders: a placeholder names the child it removes by the path of the child's archetype, not by the
 * child's name (DoesRemovalPlaceholderRemoveChild).
 *
 * Example, with a prefab P_Truck saved in /Game/P_Truck (class P_Truck_C) whose template has a child entity Cab:
 *   - Cab under Truck_1, an instance of P_Truck placed in a map: /Game/P_Truck.Default__P_Truck_C:Cab (Truck_1's archetype is P_Truck's
 *     default object);
 *   - a prefab P_Garage whose template holds GarageTruck, an instance of P_Truck, and a prefab P_GarageLarge derived from P_Garage that
 *     removes GarageTruck's child Cab: in P_GarageLarge's template store, /Game/P_Garage.Default__P_Garage_C:GarageTruck.Cab (GarageTruck's
 *     archetype is P_Garage's GarageTruck). The tag P_GarageLarge's save writes for the removal is the same path.
 *
 * Pinned by: Parity.InheritedNestedRemoval (the computed path equals each placeholder's saved tag),
 * Parity.InheritedNestedRemovalUnderMapAddedInstance (a nested instance the map added), and the same check in every single-session test
 * that saves removal placeholders (Tests::Utils::CheckRemovalPlaceholderArchetypePaths).
 */
FSoftObjectPath GetInheritedChildArchetypePath(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FName InChildName, UEntityClassMetaData* InClassMetaData);

/** The name of the child an archetype path names: its last path element. */
FName GetArchetypePathChildName(const FSoftObjectPath& InPath);

/**
 * Whether the placeholder at InPlaceholderPath removes InParentEntityChain's inherited child InChildName, matched as loading matches it.
 *
 * Results: true when the object at the placeholder's path is the child's archetype (FExternalObjectsOverrideHelper::ApplyTo), and loading
 * applies InParentEntityChain's placeholders (IsRemovalPlaceholderAppliedByLoading).
 *
 * Loading resolves that path with FSoftObjectPtr::Get, which follows no redirector, so a placeholder written before the prefab was renamed or
 * moved matches nothing.
 *
 * Pinned by: Parity.ChildStructure, Parity.Combinations (ChildRemove).
 */
bool DoesRemovalPlaceholderRemoveChild(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FName InChildName, const FSoftObjectPath& InPlaceholderPath, UEntityClassMetaData* InClassMetaData);

/** Whether one of InParentEntityChain's own removal placeholders removes its inherited child InChildName; see DoesRemovalPlaceholderRemoveChild. */
bool IsRemovedByRemovalPlaceholder(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FName InChildName, UEntityClassMetaData* InClassMetaData);

/**
 * Whether loading applies the removal placeholders InOwner holds.
 *
 * Results:
 *   - false when InOwner is an entity of a prefab's template (InOwner's store is that prefab's template store, InOwner not the prefab's root) that
 *     the parent prefab already has;
 *   - true for an entity the prefab placed itself: it is created from its export, with the RF_HasDynamicImports flag, and the placeholders
 *     of that entity apply;
 *   - true for the placeholders of the prefab's root and those of instances in a world.
 *
 * This is because, when the prefab loads, the live entity InOwner stands for already exists when its export is read (instanced from the parent
 * prefab's entity when the class default object is built).
 *   - So the linker reuses that entity without the RF_HasDynamicImports flag the export saved (FLinkerLoad::CreateExport).
 *   - FEntityExternalObjectsOverrideHelper::ShouldDelayOverridesLoadForEntity then delays that entity's external overrides, so the
 *     OwnedEntities external overrides handler (GetExternalOverrides, Entity.cpp) skips LoadExternalEntities.
 *   - The delayed path (entity::PostLoad, entity::PostLoadSubobjects) applies nothing to a template.
 *   - The child the placeholder removes stays in the prefab and in the prefab's instances.
 *   - Suspected engine bug (KEB_InheritedTemplateEntityDelaysExternalOverrides in EntityMetaDataKnownEngineBehaviors.h).
 *
 * Example, with a prefab P_Truck whose template has a child entity Cab, a prefab P_Garage whose template holds GarageTruck, an instance of
 * P_Truck, and a prefab P_GarageLarge derived from P_Garage. GarageTruck holds a removal placeholder for Cab:
 *   - in P_GarageLarge's template store: false (P_GarageLarge got GarageTruck from P_Garage);
 *   - in P_Garage's template store: true (P_Garage placed GarageTruck itself).
 *
 * Pinned by: Parity.InheritedNestedRemoval (an inherited instance, through a middle prefab too, and an inherited plain entity keep the
 * child; a placed instance removes it), Probe.InheritedNestedRemoval (the same cases reloaded after a session reset).
 */
bool IsRemovalPlaceholderAppliedByLoading(const Compose::Private::FPrefabInheritanceChain& InOwner, UEntityClassMetaData* InClassMetaData);

} // namespace UE::EntityMetaData::HierarchyLoadingRules
