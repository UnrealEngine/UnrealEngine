// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"

#if WITH_EDITORONLY_DATA

class FArrayProperty;
class FObjectProperty;
class FProperty;
class FPackageStructuredMetadataContext;
class UClass;
class UObject;

namespace UE::EntityMetaData::Record
{
struct FComponentLevel;
}

namespace verse
{
class component;
class entity;
}

/**
 * Rules applied when resolving one entity's record: components (rename on a name clash, pairing with the inherited component,
 * one per key type, replacements), what a level's save writes, and values (the asset path a material wrapper has once loaded).
 *
 * Each function reproduces a loading behavior that exists only as a step applied to live objects while a package loads (object
 * instancing, the Blueprint reinstancer, the entity's initialization, an asset's PostLoad), so there is nothing to call on plain data.
 * The rest of the record code calls these functions and applies no loading rule of its own. Each function says what loading does,
 * where the engine does it, and which tests pin it: when the engine changes one of these behaviors, those tests fail and point here.
 *
 * Index:
 * - IsComponentDroppedOnLoad: a component of a class that no longer exists is dropped, unless loading gives it a placeholder class
 *   (IsMissingClassReplacedByPlaceholder, declared in EntityMetaDataRecordLoadingRulesInternal.h for the tree rules too).
 * - GetComponentKeyClass: the key type that "one component per key type" compares.
 * - PairsWithArchetype / FindArchetypeComponent / IsArchetypeOfSubclass: an object (a component, a subobject at any depth, an array
 *   element) is paired with the object of its name, of its class or a subclass of it, under its outer's archetype.
 * - IsReferenceInstancedFromArchetype / KeepsValuesSavedFor: a subobject reference instancing gives is not saved, and values saved for
 *   an object a field no longer references are dropped.
 * - KeepsExportSubObjectClass / GetInheritedSubObjectClasses: an instance level's object keeps the class its package saved it with
 *   (GetInheritedSubObjectClasses, declared in EntityMetaDataRecordLoadingRulesInternal.h for the EntityMetaData module's compose too).
 * - IsElementListSavedWhole / IsElementInstanced / IsElementInheritedFromArchetype: an array of subobjects is saved whole or not at
 *   all; an element exists at a level while its array references it, or the level saved it; an element is derived from its owner's
 *   archetype's or created at its level.
 * - IsElementDefaultConstructedOnLoad / HasClassDefaultSubObject: an element the save leaves out, read without defaults, loads as a new
 *   object of the array's element class; a subobject starting from its class defaults gets its class default object's subobjects.
 * - ChooseObjectValuePath / IsOneObjectOnLoad: paths naming one object share its value.
 * - GetComponentsAddedByOverrides / GetComponentsRemovedByOverrides: what a level's save writes as added and removed components.
 * - DecideComponentClassConflict / MakeFreeComponentName: a level's component under the name of an inherited component of
 *   another class (replaced in place, renamed out of the way, left out, or read as the inherited class).
 * - PlaceInComponentOrder / KeepOneComponentPerKeyType: the components array order and the post-load dedup.
 * - RedirectClassPath: class redirects applied to a recorded class path.
 * - GetExportClassPathOnLoad / IsExportRenamedOnLoad: instance-only class redirects applied to the class of an object a package saves,
 *   and class redirects with value changes renaming it.
 * - FindExportClassOnLoad: the class in memory loading creates such an object with (GetExportClassPathOnLoad, then the other class
 *   redirects).
 * - IsSaved / SavesOwnedEntityRemovals: what a level's save writes (the objects, and the removals of child entities), answered by
 *   the save writing the record (FPackageStructuredMetadataContext): its export set for the objects of its package, its saveable test
 *   for the objects of other packages.
 * - ApplyMaterialPathFallback / GetMaterialPathFallback: the asset path a material wrapper saved with none has once loaded.
 *
 * Rules across entities (how loading meets a class, which children loading creates, removed-child placeholders) are in
 * EntityMetaDataTreeLoadingRules.h in the EntityMetaData module; the rules the package scan applies (a prefab's redirector among them) are
 * in EntityMetaDataScanLoadingRules.h next to it.
 */
namespace UE::EntityMetaData::RecordLoadingRules
{

/**
 * Whether loading drops a component of InClassPath, a class not in memory (or replaced by a newer version) whose package is not on
 * disk (a deleted Verse class, a native class whose module is gone): the component's import fails and the entity's initialization
 * removes it (entity::Initialize), silently, and the entity loads as usual. A class whose package is on disk but not loaded may exist:
 * the metadata cannot tell without loading it. The same test tells a subobject whose class import fails (KeepsValuesSavedFor), and an
 * instance level's subobject saved with a class not in memory, which keeps the parent level's class when its import fails and makes the
 * level not represented otherwise (Record::ApplyExportSubObjectClasses).
 * Edge case: when IsMissingClassReplacedByPlaceholder holds for the class, loading keeps the component with a placeholder class instead;
 * the caller checks that first (ComposeEntityRecordLevel keeps such a component unresolved, flagged EIssue::PlaceholderClass).
 * Pinned by: Parity.VerseClassDeleted, StaleRecord.TypesAndProperties.
 */
bool IsComponentDroppedOnLoad(const FTopLevelAssetPath& InClassPath);

/**
 * The key type of a component class, the class the engine compares (verse::component::GetComponentKeyType) when it keeps one component
 * per key type; null for no component class in memory.
 * Pinned by: Parity.ComponentStructure.
 */
const UClass* GetComponentKeyClass(const UClass* InClass);

/**
 * Whether loading pairs an object named InName, of InClass, with Candidate (named InCandidateName, of InCandidateClass), an object of the
 * outer's archetype, as the object's archetype: the archetype search takes the outer's archetype's object that has the object's name and
 * whose class is InClass or a subclass (FindArchetypeFromRequiredInfoImpl, FindObjectWithOuter with the class); with none, the class
 * default object.
 * Users: components (FindArchetypeComponent, the entity's archetype being the outer's), and subobjects at every depth, array elements
 * included (ConvertPayload in EntityMetaDataComponentLevel.cpp): a subobject continues the parent level's object of its name, whatever
 * field holds either.
 * Pinned by: KnownEngineBehavior.ArchetypeByClassAndName, Parity.ComponentStructure, Parity.NestedSubObjects.
 */
bool PairsWithArchetype(FName InName, const UClass& InClass, FName InCandidateName, const UClass* InCandidateClass);

/**
 * Whether InSubObject, in the field InProperty of InOwner, is the object instancing gives that field: an instance of the subobject that
 * InOwner's archetype holds there. No save writes such a reference, not even one that writes every property of the owner (a Replace root;
 * nor a save without an override set, which writes only what differs from the archetype): tagged serialization finds an instanced subobject identical to its template of the same class and name
 * (FObjectPropertyBase::StaticIdentical), so only its values are saved, and on load the field takes whatever object instancing gives it then
 * (FObjectPropertyBase::InstanceSubobjects): the saved values reach the field only while that object is still the one they were saved for
 * (KeepsValuesSavedFor).
 * A subobject named otherwise than the template never matches: in the editor GetArchetype finds the archetype by outer and name
 * (FindArchetypeFromRequiredInfoImpl), with no cache outside reinstancing.
 * Pinned by: Parity.NestedSubObjects (NSO_N_* with a property redirect for the renamed fields).
 */
bool IsReferenceInstancedFromArchetype(const UObject& InOwner, const FObjectProperty& InProperty, const UObject& InSubObject);

/**
 * Whether the values a level saved for the subobject at InSavedForNameChain, of InExportClass, at a single field the level did not set,
 * still apply when the field resolves, at that level, to the subobject at InResolvedNameChain. Both chains are subobject name chains under
 * the component (FEntityMetaDataSavedComponentSubObjectEntry::SubObjectNameChain).
 *
 * Results, false (the values are dropped) when:
 *   - the chains differ: loading reads the values into the object they were saved for (its export, found by outer chain and name), which the
 *     field references only while the field's template is still that object. When the parent level replaced the field's object since (even
 *     by one of the same name under another outer), or the field was renamed (a property redirect reads the saved reference only where the
 *     level set it), the saved object is orphaned and its values reach nothing;
 *   - an instance-only redirect removes InExportClass: loading never creates the object;
 *   - the saved object's class no longer exists after class redirects (see IsComponentDroppedOnLoad), a placeholder class in memory included:
 *     loading cannot create that object of its class, and the field gets the object instancing gives it, with its archetype's values.
 *
 * Example: Truck_1 saved Grain = 7 for the DirtTexture_0 directly under Body ([DirtTexture_0]); P_Truck has since put in Tan.Dirt a new
 * DirtTexture_0 created inside TanWrapper_0, so Truck_1's field resolves to [TanWrapper_0, DirtTexture_0]: same name, another object, false.
 *
 * Pinned by: Parity.NestedSubObjects (NSO_C_D2, NSO_N_Single with a property redirect), Parity.NestedSubObjectsPairedByName (NC_Replace_Edit),
 * Parity.SubObjectClassRename.NoClassRedirect.
 */
bool KeepsValuesSavedFor(const TArray<FName>& InSavedForNameChain, const FSoftClassPath& InExportClass, const TArray<FName>& InResolvedNameChain);

/**
 * Whether an object of an instance level keeps InExportClass, the class its package saved it with (its export), over InInheritedClass, the
 * class of the same-named object the parent level gives the object's path now.
 *
 * Loading creates each export of the class the export table names, with the same-named object under its outer's archetype as archetype,
 * and the field ends up referencing that export, as for KEB_SameNameSubObjectsShareOneObject (the holder's default subobjects enter the
 * instancing graph under their archetypes, FObjectInstancingGraph::GetInstancedSubobject). Measured: the instance keeps its class after
 * the archetype's same-named object changed class (a class default whose field now holds another class under the same object name), until
 * the object is replaced.
 *
 * Not on a prefab level: compiling or regenerating a prefab instances its objects again from their archetypes (measured: NSO_R_ModAlt, PW).
 * Not for a component its package saved of another class than the one it resolves to: loading drops that component and its objects
 * (DecideComponentClassConflict). Null for a class not in memory: nothing kept.
 * Pinned by: Parity.NestedSubObjects (NSO_W_Ctrl, NSO_W_Edit; KEB_InstanceSubObjectKeepsSavedClass).
 */
bool KeepsExportSubObjectClass(const UClass* InExportClass, const UClass* InInheritedClass);

/**
 * Whether a level saved its array of subobjects whole, its element list replacing the inherited one, from the operation the override
 * system recorded on the array at that level. An array without ExperimentalOverridableLogic (every Verse array) is overridden whole
 * (FArrayProperty::SerializeItem): any operation but SubObjectsShadowing saves all of the array; with none (or SubObjectsShadowing), the
 * parent level's list applies, and each element's values still follow the element by name (PairsWithArchetype).
 * Pinned by: Parity.NestedSubObjects (NSO_I_Add, NSO_I_Remove, NSO_I_ElemEdit, NSO_P2_Elem).
 */
bool IsElementListSavedWhole(EOverriddenPropertyOperation InArrayOperation);

/**
 * Whether an element of an array of subobjects is an object at a level: listed in the array at that level (bInListed), or saved by the
 * level itself (bInHeldByLevel), referenced or not. Instancing creates only the objects the array references
 * (FArrayProperty::InstanceSubobjects): a parent level's element missing from the level's list (saved whole before the parent level got
 * the element) is never created, so the derived levels find no object of that name to pair with and start from the class defaults.
 * Pinned by: Parity.NestedSubObjects (NSO_P2_Add).
 */
bool IsElementInstanced(bool bInListed, bool bInHeldByLevel);

/**
 * Whether InElement, an element of an array of subobjects of InOwner, is derived from an element of InOwner's archetype (its archetype's
 * outer is InOwner's archetype), rather than created at InOwner's level (its archetype a class default object): the test instancing makes
 * to start an element from the archetype's element (FArrayProperty::InstanceSubobjects). An element created at the level is the level's
 * own with everything below it, which loading reads from the level's package.
 * Pinned by: Parity.NestedSubObjects (NSO_I_Add, NSO_P2_Add, NSO_N_Add).
 */
bool IsElementInheritedFromArchetype(const UObject& InOwner, const UObject& InElement);

/**
 * Whether loading puts a new object in place of an element of InArray the save left out (an object its package does not save, written as
 * a null reference, FLinkerSave::MapObject), when the element is read without defaults (bInReadWithoutDefaults: its list saved whole,
 * read through SerializeContainerItem with no defaults, FArrayProperty::SerializeItem; or an element added at its level, read the same way
 * from "Added" there [unverified]). FObjectProperty::PostSerializeObjectItem sees null on a CPF_NonNullable property with no default and,
 * with CoreUObject.NonNullableBehavior at CreateDefaultObjectIfPossible (its default), makes a new object of the property's class (not
 * abstract) with class defaults under the element's holder (FObjectPropertyBase::ConstructDefaultObjectValueIfNecessary); otherwise the
 * element stays null. The metadata does not represent that object: the writer flags the entity
 * (FEntityMetaDataSavedRecord::bNotRepresentable), whose readers then return Unavailable.
 * @todo_sg_metadata mirror the object loading makes
 * Pinned by: Parity.ArrayElementStandIn.
 */
bool IsElementDefaultConstructedOnLoad(const FArrayProperty& InArray, bool bInReadWithoutDefaults);

/**
 * Whether a subobject of InClass starting from its class defaults at a level (no archetype in the parent level: an object the level put
 * there itself, or a kept element whose archetype element the parent level renamed away) gets, in InField, the subobject (or elements) its
 * class default object holds there, whatever the level saved: instancing creates them from the class default object's subobjects for every
 * field the level did not save (the object's template is the class default object: FLinkerLoad::CreateExport, FObjectInitializer's
 * destructor). The metadata holds no entry for such a subobject when the level never saved it: compose flags the entity
 * (FEntityMetaDataSavedRecord::bNotRepresentable).
 * Pinned by: Parity.ArrayElementStandIn (the kept element of a list saved whole, its prefab's element renamed away).
 */
bool HasClassDefaultSubObject(const UClass& InClass, const FProperty& InField);

/**
 * The names of the elements the class default object of InClass holds in its array of subobjects InArray that are its own subobjects: what
 * a subobject of InClass starting from its class defaults gets in that array when the level did not save the array (HasClassDefaultSubObject).
 * Example: a class whose defaults hold Parts = [Part_A, Part_B], both created in its constructor: [Part_A, Part_B].
 * Pinned by: Parity.ArrayElementStandIn.
 */
void GetClassDefaultElements(const UClass& InClass, const FArrayProperty& InArray, TArray<FName>& OutNames);

/**
 * Among InPaths, which name one object at a level (the same object names from the component down), the one whose value is the object's:
 * one the level holds itself (Add in InOwnOperations), else one it saved values for; null when the level has none of its own (the values
 * are then the parent level's object's at every path). The objects of one outer have unique names, so two fields referencing a subobject
 * of one name reference the same object (when IsOneObjectOnLoad): an instance's own object in a field and its prefab's later same-named
 * element are one object, the instance's, with the instance's values.
 * Pinned by: Parity.NestedSubObjects (NSO_I_New, NSO_Z_New).
 */
const FEntityMetaDataRecordPath* ChooseObjectValuePath(TConstArrayView<FEntityMetaDataRecordPath> InPaths, const TMap<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& InOwnOperations);

/**
 * Whether the level's own object named InHeldName, of InHeldClass, and an inherited same-named object at another path (named InOtherName,
 * of InOtherClass, a subobject of the parent level) are one object once loaded. Loading resolves the level's object's archetype by name
 * and class (FindArchetypeFromRequiredInfoImpl). When the inherited object pairs with it (PairsWithArchetype), the level's object is a
 * default subobject (its archetype is not its class default object, UObjectBaseUtility::IsDefaultSubobject), its owner's
 * PostLoadSubobjects puts it in the instancing graph under that archetype (UObject::PostLoadSubobjects,
 * FObjectInstancingGraph::AddNewInstance), and instancing the inherited object's field finds it as that object's instance
 * (FObjectInstancingGraph::GetInstancedSubobject): one object, the level's, whatever order its package's exports post-load in. Otherwise
 * instancing meets the level's object by name (FObjectInstancingGraph::GetInstancedSubobject) and renames it out of the way, or reuses it
 * as is only when it is already post-loaded and of the inherited object's class: an export-order-dependent outcome the record does not
 * represent, so the caller leaves the component unresolved. Names come from classes (MakeUniqueObjectName), so the same name with
 * unpaired classes needs objects renamed by hand.
 * Pinned by: Parity.NestedSubObjects (NSO_I_New: the level's object exported before its owner; NSO_Z_New: after it; one object in both).
 */
bool IsOneObjectOnLoad(FName InHeldName, const UClass& InHeldClass, FName InOtherName, const UClass* InOtherClass);

/**
 * The component of InArchetype loading pairs InComponent with (PairsWithArchetype): the one of its name whose class is InComponent's class
 * or a subclass (FindArchetypeFromRequiredInfoImpl).
 * Searches the archetype's Components array, while loading searches every object outered to the archetype. The two differ after a derived
 * prefab deleted an inherited component: loading the prefab drops the copy from Components without renaming or destroying it, and until the
 * next garbage collection an instance's component of that class and name (class + index, as names are made) pairs with the leftover copy.
 * Once the engine renames the dropped copy away, loading gives class defaults, which is what this answers.
 * Pairs whether or not the archetype's package saves the candidate, as loading does: its lookup by outer, class and name
 * (FindArchetypeFromRequiredInfoImpl, FindObjectWithOuter) ignores RF_Transient, so in the session a component pairs with, and folds onto
 * the values of, a template component its prefab's save leaves out. Which components the entity inherits is another question: the
 * record's inherited components are the ones the prefab's file gives (IsSaved on the template components, BuildEntityRecord), which a
 * reader composes against.
 * @todo_sg_metadata link the engine issue for the component a derived prefab deleted staying outered to its default object
 * Pinned by: KnownEngineBehavior.ArchetypeByClassAndName, Parity.ComponentStructure, Parity.SaveableTemplate (FindArchetype).
 */
const verse::component* FindArchetypeComponent(const verse::entity& InArchetype, const verse::component& InComponent);

/**
 * Whether InInherited, of a subclass of InClass, is the archetype loading gives a component of InClass under its name: the archetype search
 * takes the archetype's object of that name whose class is the component's class or a subclass (FindArchetypeFromRequiredInfoImpl), and
 * instancing then renames nothing (FObjectInstancingGraph::GetInstancedSubobject).
 * Pinned by: Parity.ComponentStructure.
 */
bool IsArchetypeOfSubclass(const FEntityMetaDataComposedComponent& InInherited, const UClass& InClass);

/**
 * Whether InEntity's save writes its Components array whole. Loading then takes the array as saved: every component it lists is created, and
 * a component the archetype gains later is not (measured: Parity.EntityOverriddenWhole). The record then writes its components map whole.
 *
 * When the save writes the array whole:
 *   - InEntity has an override set, and the set records the array whole: the array overridden whole (Replace), or no node for the array
 *     while InEntity is overridden whole at its root;
 *   - InEntity has no override set (FOverridableManager::GetOverriddenProperties null), and its array is not Identical to its archetype's:
 *     the save then writes the array as a plain property, whole. In practice every array but an empty one over an empty one.
 *
 * Example: Truck_1, an instance of a prefab P_Truck, pasted from a copy made while it was overridden whole; P_Truck later adds a Siren:
 * Truck_1 loads without a Siren. The same for Truck_1 without an override set (pasted from text without override operations).
 * Pinned by: Parity.EntityOverriddenWhole, Parity.EntityWithoutOverrideSet.
 */
bool IsComponentsArrayOverriddenWhole(const verse::entity& InEntity);

/**
 * Whether InEntity's save writes its OwnedEntities array whole, by the rule of IsComponentsArrayOverriddenWhole (an override set recording
 * the array whole, or no override set and an array not Identical to the archetype's). Loading then
 * takes the array as saved: every child it lists is created, a child the archetype gains later is not, and one the archetype loses still is
 * (measured: Parity.EntityOverriddenWhole). The record then says so (FEntityMetaDataRecordDecoded::bOwnedEntitiesWhole).
 *
 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child entity Cab, pasted from a copy made while it was overridden
 * whole; P_Truck later deletes Cab and adds Siren: Truck_1 loads with its Cab and without a Siren.
 * Pinned by: Parity.EntityOverriddenWhole.
 */
bool IsOwnedEntitiesArrayOverriddenWhole(const verse::entity& InEntity);

/**
 * The components of InEntity the override system records as added on its Components array, by name: loading creates them whatever the
 * archetype has. Every component of InEntity when the save writes the array whole (IsComponentsArrayOverriddenWhole, which includes an
 * entity without an override set): loading creates every element of an array saved whole. Empty when the override system records nothing
 * on the array (an array as the archetype has it).
 *
 * Example: a prefab P_Truck with a mesh Body, and Truck_1, an instance of P_Truck whose Components array is overridden whole: Body is added,
 * and Truck_1 still has a Body once P_Truck loses its own.
 * Pinned by: Parity.Combinations (ComponentReplaceSameName, LateRemoveMesh, ComponentsOverriddenWhole in LateRemoveMesh),
 * Parity.EntityOverriddenWhole, Parity.EntityWithoutOverrideSet.
 */
TSet<FName> GetComponentsAddedByOverrides(const verse::entity& InEntity);

/**
 * The components of InEntity's archetype the override system records as removed from InEntity's Components array, by name, in OutRemoved:
 * what InEntity's save writes. Empty, with bOutArraySavedWhole false, when nothing is removed (the array as the archetype has it).
 * bOutArraySavedWhole is true when the save writes the array whole (IsComponentsArrayOverriddenWhole): the array overridden whole, InEntity
 * overridden whole at its root with no node for the array, or InEntity without an override set (an array not Identical to the
 * archetype's). OutRemoved is then empty, and every archetype component InEntity no longer has is removed.
 * The duplicates of a key type the entity's initialization dropped are never recorded, and loading instances them again.
 * After a load that compiled the prefab, a removal of a component of a prefab child entity can be keyed on an object that is no longer the
 * archetype's component (KEB_ComponentRemovalLostOnCompileOnLoad): it is not found here, and the save writes no removal either.
 *
 * Example: a prefab P_Truck with the components Body and Siren, and Truck_1, an instance of P_Truck whose level deleted Siren: OutRemoved
 * holds Siren and bOutArraySavedWhole is false. With Truck_1's Components array overridden whole instead, OutRemoved is empty and
 * bOutArraySavedWhole is true: Siren is removed because Truck_1 no longer has it.
 * Pinned by: Parity.ComponentStructure, Parity.EntityOverriddenWhole, Parity.EntityWithoutOverrideSet, Probe.ComponentRemovalLostOnCompileOnLoad.
 */
void GetComponentsRemovedByOverrides(const verse::entity& InEntity, TSet<FName>& OutRemoved, bool& bOutArraySavedWhole);

/** How a level's component meets an inherited component of its name; see DecideComponentClassConflict. */
enum class EComponentClassConflict : uint8
{
	/** No inherited component of another class: folds onto the inherited one of its name and class, or starts from its class defaults. */
	None,

	/** The inherited component, of a subclass of the level's class, is the level component's archetype: read over it in the level's class. */
	ReadOverSubclass,

	/** The level put its component in place of the inherited one: the level's component replaces it, from its class defaults. */
	ReplaceInPlace,

	/** Added under a name the inherited level got since, on an instance: renamed out of the way (MakeFreeComponentName). */
	Rename,

	/** Loading does not create the component from this level's entry: left out. */
	LeaveOut,

	/** Read over the inherited component with the inherited class's types. */
	ReadAsInheritedClass,
};

/**
 * How a level's component of InClass, saved with InOperation, meets the inherited component of its name (InInheritedComponent, or null), as loading
 * builds it:
 * - an inherited component of a subclass is its archetype, on an instance as on a prefab level (the level's class stays);
 * - a component this level put in place of the inherited one (bInListedAsReplacingInherited, an Add) replaces it: loading never instances
 *   the inherited one;
 * - a modified component whose inherited class changed since the level was saved: loading takes the inherited component of the new
 *   class; an instance's values of the old class are dropped, a prefab level's values are read over the inherited component, by name;
 * - a component added under a name the inherited level got since: on an instance, renamed out of the way when loading instances the
 *   inherited one under the name, keeping its values (FObjectInstancingGraph::GetInstancedSubobject: MakeUniqueObjectName on the same base
 *   name); on a prefab level, which the base prefab's compile reinstances, paired with the inherited one by name alone and its values
 *   copied onto it by property name, whatever the two classes (FBlueprintCompileReinstancer::PreCreateSubObjectsForReinstantiation_Inner).
 * Every case but None needs two classes under one name on two levels. The editor gives that name to two component classes of the same short
 * name in different packages (a Verse class of each of two Verse packages, or the mesh classes of two mesh assets of the same folder path in
 * two plugins): it names a new component after its class's short name and the first free index, without the package. Code naming a component
 * itself does it with any two classes.
 * Pinned by: KnownEngineBehavior.ArchetypeByClassAndName, Parity.ComponentStructure, Parity.Combinations
 * (ComponentAddNameTakenLater, ComponentReplaceSameName, LateReclassMesh), Parity.ComponentClassConflict (the editor's names, and loading, for
 * Rename, ReplaceInPlace, LeaveOut and ReadAsInheritedClass).
 */
EComponentClassConflict DecideComponentClassConflict(const FEntityMetaDataComposedComponent* InInheritedComponent, const UClass& InClass, EOverriddenPropertyOperation InOperation, bool bInListedAsReplacingInherited, bool bInPrefabLevel);

/**
 * Where loading renames a component out of the way of an inherited one: the first name of InName's base name, numbered from _0,
 * that is not InName and that neither InComposed nor InEntries has, as MakeUniqueObjectName picks it for a base name under an outer
 * that has made no name of that base yet (UObjectGlobals.cpp).
 * Pinned by: Parity.Combinations (ComponentAddNameTakenLater).
 */
FName MakeFreeComponentName(FName InName, const TMap<FName, FEntityMetaDataComposedComponent>& InComposed, const TMap<FName, FEntityMetaDataSavedComponentLevel>& InEntries);

/**
 * A component's place in the components array: the inherited component's place when the component is loaded as (or over) the inherited
 * one; otherwise appended, as loading appends a level's added components after the inherited ones (FArrayProperty::SerializeItem).
 * Pinned by: Parity.ComponentStructure.
 */
void PlaceInComponentOrder(FName InName, bool bInLoadedOverInherited, TArray<FName>& InOutOrder);

/**
 * The post-load dedup (entity::Initialize, RemoveComponentByPredicate): one component per key type, the later in the components array
 * kept, key types compared as classes. Drops from InOutOrder the names InOutComponents does not hold on entry, and moves the others from
 * InOutComponents into OutShadowed; their names stay in InOutOrder, which a prefab level stores with them (ComponentOrder). The dedup
 * runs on live entities only: a prefab level's default object keeps the others, so its derived levels compose over them.
 * Pinned by: Parity.ComponentStructure.
 */
void KeepOneComponentPerKeyType(TArray<FName>& InOutOrder, TMap<FName, FEntityMetaDataComposedComponent>& InOutComponents, TMap<FName, FEntityMetaDataComposedComponent>& OutShadowed);

/**
 * A class path after class redirects, as the linker redirects an import's class; the path itself when none applies. Applied to the
 * record's class and, through FindClassFollowingRedirects, to every component entry's class.
 * Pinned by: Parity.PropertyRedirects.
 */
FString RedirectClassPath(const FString& InClassPath);

/**
 * RedirectClassPath of a top-level path, asked with the path's own names (FCoreRedirectObjectName of an FTopLevelAssetPath): no name of the
 * whole path is made. A redirect leading inside another object (its result has an outer) names no top-level class: refused with a log,
 * the null path.
 */
FTopLevelAssetPath RedirectClassPath(const FTopLevelAssetPath& InClassPath);

/**
 * The class loading creates an object of a level's package with, given the class InClassPath the package's export table names for it.
 *
 * Why it exists: instance-only class redirects apply only to objects saved in a package (exports), never to class references. So the
 * record applies them here, on an export's class path, and FindClassFollowingRedirects follows the other class redirects.
 *
 * Returns:
 * - InClassPath itself when no instance-only class redirect applies (FindClassFollowingRedirects follows the other class redirects);
 * - the class path the instance-only redirect leads to when one applies;
 * - the null path, with bOutDropped set, when the instance-only redirect removes the class: loading filters the export out and never
 *   creates the object;
 * - the null path when a redirect leads inside another object (RedirectClassPath refuses it).
 *
 * Which exports: the objects below an entity that the package saves (a component, or a subobject at any depth) whose name is not a class
 * default object's: at an instance level and at a prefab's class default level alike, only the class default object itself is spared, not
 * the components and subobjects it holds.
 * Which redirect: Type_Class | Category_InstanceOnly (an ActiveClassRedirects entry with InstanceOnly=true), looked up on the class the
 * other class redirects lead to, as LinkerLoad.cpp FixupExportMap looks it up.
 *
 * Example: a truck prefab whose root holds a mesh component of the truck mesh class
 * /VersePrototypeAssets/_Verse/Assets.PrototypeAssets-Meshes-Vehicles-MT-Meshes-Valet_BasicTruck_Monster_Proto (TruckMesh). With the
 * instance-only redirect TruckMesh -> /CharacterSandbox/_Verse/Assets.Content-Characters-UEFN_Mannequin-Meshes-SKM_UEFN_Mannequin
 * (MannequinMesh) registered, GetExportClassPathOnLoad(TruckMesh) returns MannequinMesh: loading creates the component as a MannequinMesh at
 * the prefab's class default level and on every instance. With TruckMesh registered as removed (Category_InstanceOnly | Category_Removed),
 * it returns None and sets bOutDropped: loading gives the entity no mesh component.
 *
 * Pinned by: Parity.ClassRedirectKinds (InstanceOnly, InstanceOnlyRemoved).
 */
FTopLevelAssetPath GetExportClassPathOnLoad(const FTopLevelAssetPath& InClassPath, bool& bOutDropped);

/** The class loading creates an object of a level's package with, as FindExportClassOnLoad finds it. */
struct FExportClassOnLoad
{
	/** The class in memory (Generated::FindClassFollowingRedirects); null when it is not in memory, replaced by a newer version, or removed. */
	UClass* Class = nullptr;

	/** The class path after every class redirect, where Class was looked for; null when the class is removed or no path was given. */
	FTopLevelAssetPath ClassPath;

	/** An instance-only redirect removes the class: loading never creates the object. Class and ClassPath are then null. */
	bool bRemovedOnLoad = false;
};

/**
 * The class loading creates an object of a level's package with, given the class InSavedClassPath the package's export table names for it.
 *
 * Steps:
 *   1. GetExportClassPathOnLoad: the instance-only class redirects, which apply only to an object a package saves (an export).
 *   2. Generated::FindClassFollowingRedirects on that path: the class in memory, after the other class redirects and Verse rebuilds.
 *      Skipped when step 1 removes the class.
 *
 * When: a caller needs both steps for one export (a component or a subobject a package saves).
 *
 * Edge cases:
 *   - an instance-only redirect that removes the class: bRemovedOnLoad, Class and ClassPath null;
 *   - InSavedClassPath null: Class and ClassPath null, bRemovedOnLoad false.
 *
 * Example: a truck prefab's mesh component saved with the class TruckMesh, and the instance-only redirect TruckMesh -> MannequinMesh:
 *   - Class is the MannequinMesh class when it is in memory, and ClassPath its path;
 *   - with TruckMesh registered as removed instead (Category_InstanceOnly | Category_Removed), bRemovedOnLoad is true.
 *
 * Pinned by: Parity.ClassRedirectKinds (InstanceOnly, InstanceOnlyRemoved).
 */
FExportClassOnLoad FindExportClassOnLoad(const FTopLevelAssetPath& InSavedClassPath);

/**
 * Whether loading renames, or removes, an object of a level's package named InObjectName, given the class InClassPath the package's export
 * table names for it.
 *
 * Returns:
 * - true when a class redirect with value changes lists InObjectName, under InClassPath or under the class path the class redirects lead to
 *   (RedirectClassPath): loading renames the object to the new name, or removes it when the new name is None;
 * - false otherwise, and when InClassPath is null or InObjectName is None.
 *
 * Which exports: every object the package saves with that class and name (LinkerLoad.cpp FixupExportMap renames each export it reads). A
 * record names such an object by its saved name, so compose reads the entity as NotRepresentable instead
 * (FEntityMetaDataComposedRecord::Issues).
 * Which redirect: Type_Class with value changes (an ActiveClassRedirects entry with OldSubobjName / NewSubobjName).
 *
 * Example: a truck prefab whose root holds the mesh component Valet_BasicTruck_Monster_Proto_0 of the truck mesh class
 * /VersePrototypeAssets/_Verse/Assets.PrototypeAssets-Meshes-Vehicles-MT-Meshes-Valet_BasicTruck_Monster_Proto (TruckMesh). With the
 * class redirect TruckMesh -> TruckMesh and the value change Valet_BasicTruck_Monster_Proto_0 -> emr_body registered,
 * IsExportRenamedOnLoad(TruckMesh, Valet_BasicTruck_Monster_Proto_0) returns true: loading names the component emr_body while the record
 * names it Valet_BasicTruck_Monster_Proto_0. The same value change on a redirect from TruckMesh to another class also returns true (found
 * under TruckMesh).
 *
 * @todo_sg_metadata Follow the rename (the component or subobject under its new name, or left out when renamed to None) instead of flagging.
 * Pinned by: Parity.ClassRedirectKinds (ValueRename, ValueRenameNewClass).
 */
bool IsExportRenamedOnLoad(const FTopLevelAssetPath& InClassPath, FName InObjectName);

/**
 * IsExportRenamedOnLoad with the name loading gives the object: OutNewName, None when loading removes it (the redirect's new name is empty).
 * Returns false, with OutNewName None, when no class redirect with value changes lists InObjectName.
 *
 * Example: with the value change Valet_BasicTruck_Monster_Proto_0 -> emr_body registered on TruckMesh (see IsExportRenamedOnLoad), returns
 * true with OutNewName emr_body; with the value change Valet_BasicTruck_Monster_Proto_0 -> "" it returns true with OutNewName None.
 */
bool FindExportRenameOnLoad(const FTopLevelAssetPath& InClassPath, FName InObjectName, FName& OutNewName);

/**
 * Whether the save in progress, InSaveContext, writes InObject (a component, or a subobject of one at any depth). An object the save leaves
 * out has no place in the metadata, even when loading recreates it: for example a transient default subobject the constructor makes again,
 * or a component created at runtime such as the level root's replication component. InSaveContext is the save writing the record (the
 * record writer's context; a test that builds a record passes the queries of a simulated save).
 *
 * Why: the metadata describes what the package's file holds, and the file holds nothing of an object no save writes. The answer depends on
 * which package holds InObject, and the save answers both cases with one query (FPackageStructuredMetadataContext::IsSaved):
 * - InObject of the package being saved: the save's final export set, which also leaves out the objects a PreSave forces transient for
 *   that save (FObjectSaveOverride::bForceTransient) and the saveable objects nothing saved references: SavePackage exports the objects
 *   its roots reference and their default subobjects (SavePackage2.cpp, HarvestPackage); measured on every component's scene event
 *   subobjects (__verse_..._CollisionEvent and the others), which no record lists.
 * - InObject of another package (an archetype's: the prefab's template components and their subobjects): what that package's own save
 *   writes, predicted by SavePackage's saveable test as the save in progress computes it (FSaveContext::IsUnsaveable): not garbage, not
 *   RF_Transient (a non-native object), its class neither abstract, deprecated nor replaced by a newer version, and the same for each outer
 *   up to its package.
 *
 * Limit of the prediction: the saveable test answers about the object in memory, which is what loading in this session instances from and
 * what that package's next save writes. It does not know that package's own save overrides (an object a PreSave of that package forces
 * transient) or which of its objects that package's exports reference: such an object still counts as saved.
 *
 * An object the save leaves out: a component is not recorded, and the metadata's components of the entity do not have it (the level root's
 * replication component, created transient by ALevelEntity::AddEntitiesToScene, is a runtime object, and transient objects are not part
 * of the metadata). A single subobject field holding one:
 * - in a field the level does not save: recorded with the object instancing gives it from the archetype, as loading reads it (measured:
 *   GVL_TransientInherited);
 * - in a field the level saves (an operation on the field, its owner set at this level, or its owner saved whole): loading also gives the
 *   field the archetype's object (measured: GVL_TransientSlot), which the record cannot name, so the level is not representable and its
 *   readers return Unavailable.
 * An element of an array of subobjects: the archetype's element of its name where the level does not save the list, a new object of the
 * array's element class otherwise (IsElementDefaultConstructedOnLoad).
 * Pinned by: PackageTables, Parity.GeneratedValuesAgainstLoading (GVL_TransientSlot, GVL_TransientInherited, GVL_TransientUnderNew,
 * GVL_AddedMeshTransientSlot, level root), Generated.Values.UnsavedSubObjectInSavedField, Parity.ArrayElementStandIn, Format.SaveExports,
 * Parity.SaveableTemplate (ForcedTransient, DirtyPrefab).
 */
bool IsSaved(const FPackageStructuredMetadataContext& InSaveContext, const UObject& InObject);

/**
 * Whether the save of InEntity's package writes the child entities this level removed from what InEntity inherits: removals of an owned
 * entities array saved inline are Remove operations on its elements, each referencing the removed archetype child (an import). An entity
 * that saves its owned entities in their own packages (UBaseEntity::GetSaveOwnedEntitiesAsExternalFiles) saves none: each removal is a
 * placeholder package of its own (FEntityExternalObjectsOverrideHelper, Entity.cpp), which loading reads instead, and the scan too
 * (FEntityMetaDataStore::FindRemovalPlaceholderPaths). Loading reads the setting as RF_HasDynamicImports; at save time the two agree, since
 * entity::PreSave makes bSaveOwnedEntitiesAsExternalFiles equal to RF_HasDynamicImports before the save harvests the record.
 * Only meaningful while InEntity's package is being saved: outside a save the flag and the bool can disagree.
 * Pinned by: PackageTables, Parity.ChildStructure, Parity.Combinations (ChildRemove, Smoke).
 */
bool SavesOwnedEntityRemovals(const verse::entity& InEntity);

/**
 * Gives every material wrapper of InOutComponentLevel (the subobjects its header names whose class is a verse::material) with no asset path its
 * class's MaterialPath, as loading does once the wrapper is loaded: verse::material::PostLoad calls ResolveAssetPathFromMaterialPath
 * (AssetTypes.cpp), which sets AssetForEditor to MaterialPath when the wrapper holds no path; PostLoad records no override, and the derived
 * levels inherit the path. Applied to each level once composed, so the level's own saved values and the paths inherited from the parent
 * level arrive first, as PostLoad runs after a wrapper's values are loaded. A record holds the path a level saves (AssetForEditor, written
 * as any other property), never this one: the package does not save it.
 * Pinned by: Generated.Values.AssetPaths, Parity.GeneratedValuesAgainstLoading (GVL_MaterialPathOnly, GVL_AddedMesh*).
 */
void ApplyMaterialPathFallback(Record::FComponentLevel& InOutComponentLevel);

/**
 * The path a material wrapper with no path takes: its class's MaterialPath, as verse::material::PostLoad gives it
 * (ResolveAssetPathFromMaterialPath, AssetTypes.cpp), which is also how a class default object made by its Verse constructor, or a
 * wrapper made without it once the editor's next tick resolved it, gets its path in memory. None for any other object, or a material
 * class without one. Textures have no such class default.
 * Pinned by: Generated.Values.AssetPaths; Parity.GeneratedValuesAgainstLoading (GVL_MaterialPathOnly: a wrapper saved with no path, the
 * composed path compared with the one the reloaded wrapper holds).
 */
FSoftObjectPath GetMaterialPathFallback(const UObject& InObject);

} // namespace UE::EntityMetaData::RecordLoadingRules

#endif // WITH_EDITORONLY_DATA
