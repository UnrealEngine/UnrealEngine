// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Entity.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"

#include "SceneGraphEditorTypes.generated.h"

class UEntityPrefab;

/** A Verse Scene Graph entity. */
USTRUCT(BlueprintType)
struct FSceneGraphEntityInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UBaseEntity> Entity;

	/** Friendly Verse name (the outliner label); keeps a uniquifying _<id> suffix. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TSubclassOf<UBaseEntity> EntityClass;
};

/** A component attached to a Verse Scene Graph entity. */
USTRUCT(BlueprintType)
struct FSceneGraphEntityComponentInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UBaseComponent> Component;

	/** Friendly Verse name. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ComponentName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TSubclassOf<UBaseComponent> ComponentClass;
};

/** A Verse Scene Graph class that can be instantiated: either an entity class or a component class. */
USTRUCT(BlueprintType)
struct FSceneGraphEntityClassInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSoftClassPath ClassPath;

	/** Friendly name (a prefab _C suffix is stripped). */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassName;

	/** True for a prefab class (a generated _C class); false for a plain native/Verse class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsPrefab = false;
};

/**
 * A Verse prefab asset, with the two handles that make it usable: the entity holding its contents,
 * and the class its placed instances are made from.
 */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UEntityPrefab> Prefab;

	/** Friendly asset name (no generated-class _C suffix). */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Name;

	/** The class to place instances of the prefab from. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TSubclassOf<UBaseEntity> GeneratedClass;

	/** The entity class the prefab derives from: another prefab's generated class, or a native class such as the entity base. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TSubclassOf<UBaseEntity> ParentClass;

	/** The prefab's contents, as an entity. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UBaseEntity> RootEntity;
};

/** A prefab built from placed entities, and the instance now standing in the scene where they were. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabConversion
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPrefabInfo Prefab;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphEntityInfo Instance;
};

/** Whether the requested inspection completed within its declared scope and data projection. */
UENUM(BlueprintType)
enum class ESceneGraphCoverageStatus : uint8
{
	Unavailable,
	Partial,
	Complete
};

/** Status block of the SceneGraphToolset results. Subsystem results list ESceneGraphCoverageGap instead. */
USTRUCT(BlueprintType)
struct FSceneGraphCoverage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphCoverageStatus Status = ESceneGraphCoverageStatus::Unavailable;

	/** Exact requested scope. Loaded editor scopes never include unloaded cells, PIE or asset previews. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Scope;

	/** Stable reason codes for missing coverage */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> Reasons;

	/** Requested data categories. Unrequested properties/overrides/subobjects are not evidence of absence. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> IncludedData;
};

/**
 * Something inside a result's requested scope that the tool could not inspect. A result with no gaps covered its whole
 * scope; what a cap the caller set dropped is reported by the result's counts and flags, not here.
 */
UENUM(BlueprintType)
enum class ESceneGraphCoverageGap : uint8
{
	/** The asset registry is still scanning, so prefabs and classes it has not discovered yet are missing. */
	AssetRegistryLoading,

	/** A listed prefab's registry entry has no parent class tag, so its ParentClassPath is unset without loading it. */
	MissingParentMetadata,

	/** An entity was invalid or reached twice through the parent links; the walk stopped there. */
	InvalidOwnership,

	/** An entity, component or subobject still needs load or postload; it and what hangs below it were skipped. */
	NotFullyLoaded,

	/** An object under an entity is invalid; it was skipped. */
	InvalidObject,

	/** A transform component was invalid or still loading, so the entity's local transform was not read. */
	LocalTransformUnavailable,

	/** The Verse field owning an entity or component did not resolve, so its access is unknown. */
	FieldAccessUnresolved,

	/** The prefab has no asset registry entry, so the Verse metadata saved with it is unavailable. */
	VerseRegistryEntryUnavailable,

	/** The prefab's registry entry carries no Verse metadata tag. */
	MissingVerseMetadata,

	/** The prefab's Verse metadata tag did not parse. */
	InvalidVerseMetadata,
};

/** The operation the override system recorded on a property. None is never listed. */
UENUM(BlueprintType)
enum class ESceneGraphOverrideOperation : uint8
{
	/** Something nested under this property differs. */
	Modified,
	/** This property and everything under it differs. */
	Replace,
	/** Present on the instance, absent from the archetype. */
	Add,
	/** Absent from the instance, present in the archetype. */
	Remove,
	/** Serialization bookkeeping for sub-objects, not a difference a creator made. */
	SubObjectsShadowing,
	/** The elements are stored externally, not a difference a creator made. */
	Externalized,
};

/** One recorded override: a property that differs from the archetype on an entity or one of its components. */
USTRUCT(BlueprintType)
struct FSceneGraphOverrideEntry
{
	GENERATED_BODY()

	/** The entity or component the override is recorded on. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UObject> Object;

	/**
	 * Path from the object's root to the overridden property, dot separated, e.g. "LocalTransform" or
	 * "LocalTransform.Translation". An element of an object array or map is its exported reference, Class'Path'.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PropertyPath;

	/** TopLevelProperty as the details panel labels it. Empty when the property does not resolve. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphOverrideOperation Operation = ESceneGraphOverrideOperation::Modified;

	/**
	 * True when this entry only records that something below it changed; the entries that follow name the properties
	 * that actually did. Counts of overridden properties skip these, so one changed leaf counts once rather than once
	 * per ancestor.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIntermediate = false;

	/** The element, when the operation is recorded on an element of an object array or map. A removed element is not listed. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UObject> SubObject;

	/** Reflected top-level property containing this override; flags below apply to that property, not every nested field. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString TopLevelProperty;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTopLevelPropertyResolved = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTopLevelTransient = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTopLevelDuplicateTransient = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTopLevelSkipSerialization = false;

	/** Always-overridden fields may still be saved per occurrence. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTopLevelAlwaysOverridden = false;
};

/** A placed prefab instance's local changes, capped by MaxResults. */
USTRUCT(BlueprintType)
struct FSceneGraphOverrideList
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphOverrideEntry> Overrides;

	/** Changes recorded on the instance, before MaxResults. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumOverrides = 0;
};

/** One loaded level's scene graph root, with the size of what hangs off it. */
USTRUCT(BlueprintType)
struct FSceneGraphWorldLevelInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString LevelPackage;

	/** The level entity root. Pass it to ListEntities or DescribeWorld to walk this level alone. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphEntityInfo Root;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumChildren = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumComponentsExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumPrefabInstanceRoots = 0;
};

/** Entities found under a root, with the coverage of the walk that found them. */
USTRUCT(BlueprintType)
struct FSceneGraphEntityList
{
	GENERATED_BODY()

	/** Set when an entity under the root was invalid or still loading, so what hangs below it was not visited. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<ESceneGraphCoverageGap> CoverageGaps;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityInfo> Entities;

	/** Matches under the root, before MaxResults. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumMatchingEntities = 0;
};

/** The classes the editor offers under a Scene Graph base class, with registry readiness coverage. */
USTRUCT(BlueprintType)
struct FSceneGraphClassList
{
	GENERATED_BODY()

	/** AssetRegistryLoading while the asset registry scans, as unloaded prefab classes come from it. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<ESceneGraphCoverageGap> CoverageGaps;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityClassInfo> Classes;

	/** Matches before MaxResults. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumMatchingClasses = 0;
};

/** A prefab asset as the asset registry knows it, without loading it. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabSummary
{
	GENERATED_BODY()

	/** The asset's object path. Accepted wherever a prefab handle is, loading the asset then. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSoftObjectPath PrefabPath;

	/** The asset name, which the name filter matches. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/**
	 * Class path of the prefab's parent class from the asset registry, e.g. ".../PE_Example.PE_Example_C".
	 * A native class for a prefab with no base prefab. Null when the registry has no parent tag for the asset.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSoftClassPath ParentClassPath;

	/** True when ParentClassPath is another prefab's generated class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bDerivesFromPrefab = false;
};

/** Prefab assets as the asset registry knows them, with its readiness. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabList
{
	GENERATED_BODY()

	/** AssetRegistryLoading while the asset registry scans; MissingParentMetadata when a listed prefab has no parent class tag. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<ESceneGraphCoverageGap> CoverageGaps;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPrefabSummary> Prefabs;

	/** Matches in the current registry snapshot, before MaxResults. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumMatchingPrefabs = 0;
};

/** One prefab in an inheritance chain. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabChainLink
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPrefabInfo Prefab;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/** Public, EpicInternal or Private */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString AccessSpecifier;

	/** The Verse path the prefab's class is reachable at, e.g. "/Project/Assets/Prefabs/PE_Example" */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString VersePath;
};

/** The base prefabs a prefab derives from, nearest first, and the native class the chain ends at. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabParentChain
{
	GENERATED_BODY()

	/** Empty when the prefab derives from a native class directly. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPrefabChainLink> ParentChain;

	/** The first class up the chain that no prefab generated. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TSubclassOf<UBaseEntity> NativeBaseClass;
};

/** Where an entity in a prefab's tree comes from. This is the distinction a flat class check cannot make. */
UENUM(BlueprintType)
enum class ESceneGraphEntityOrigin : uint8
{
	/** Created in this prefab asset. Its archetype is a native class default object. */
	AuthoredHere,

	/**
	 * Inherited from a prefab this one derives from. Its archetype is the matching entity in the base prefab's default
	 * object, so any difference from that archetype is a property override recorded on this prefab.
	 */
	InheritedFromBase,

	/**
	 * Part of an instance of another prefab placed inside this one. The root of such an instance carries the other
	 * prefab's generated class; entities beneath it are archetyped to that prefab's default object.
	 */
	NestedPrefabInstance
};

/** Why an entity's children were left out of a tree, when they were. */
UENUM(BlueprintType)
enum class ESceneGraphChildrenOmission : uint8
{
	/** The children were walked, or there are none. */
	None,

	/** The entity is the root of a nested prefab instance and the walk was asked not to descend into those. */
	NestedPrefabInstance,

	/** The entity sits at MaxDepth. */
	MaxDepth
};

/**
 * A Verse access specifier as authored on an asset or field. Level is the specifier keyword (public, internal,
 * protected, private, scoped, epic_internal); Specifier is the exact text Verse would see, e.g. "<scoped{/A,/B}>".
 */
USTRUCT(BlueprintType)
struct FSceneGraphVerseAccess
{
	GENERATED_BODY()

	/** False when no specifier is stored; field access resolves through its declaration and falls back to Public. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bSet = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Level;

	/** For scoped: the module paths granted access. For internal/private/protected: the single path the access is relative to. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> Scopes;

	/** Formatted exactly as the Verse digest emits it, scopes sorted; empty when not set */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Specifier;
};

/** Effective field access resolved at the declaration, separately from the value stored on an inherited object. */
USTRUCT(BlueprintType)
struct FSceneGraphFieldAccessInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bResolved = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphVerseAccess EffectiveReadAccess;

	/** Subobject that declares this field, and the object owning that declaration. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString DeclaringObjectPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString DeclaringOwnerPath;

	/** Local access edit on an inherited presence; inherited copies of the same specifier do not set this. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bHasInvalidLocalAccessOverride = false;
};

/** One reflected property and its current value, as text. */
USTRUCT(BlueprintType)
struct FSceneGraphPropertyValue
{
	GENERATED_BODY()

	/** Verse field name with the "__verse_0x..._" mangling removed */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Name;

	/** The reflected property name as the override system records it */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RawName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Type;

	/** Export-text form of the value. Verse value wrappers export as "(Value=...)". */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Value;

	/** False when override tracking is unavailable; bOverridden=false then does not establish absence of an override. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bOverrideStateKnown = false;

	/** Effective recorded operation, including an enclosing whole-object Replace; NotTracked when unavailable. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OverrideOperation;

	/** True for an effective operation on this property or below it, including whole-object replacement. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bOverridden = false;
};

/**
 * One object outered to an entity or component that is neither an entity nor a component: the Verse asset-reference
 * wrappers (UVerseAssetPtr and friends), mesh value objects, and anything else the scene graph materialises per
 * instance. These outnumber the components on a typical map and are invisible in the entity/component view, which is
 * why they are reported separately.
 */
USTRUCT(BlueprintType)
struct FSceneGraphSubobjectInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ObjectPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassName;

	/**
	 * The asset this object points at, when it is a wrapper around a single asset reference. Two wrappers naming the
	 * same asset are candidates for sharing one object, so this is what says whether a large population is redundant.
	 * Null when the class has no single obvious asset reference.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSoftObjectPath ReferencedAsset;

	/** Objects outered below this one; also listed as separate entries when subobjects are requested */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumNestedSubobjects = 0;
};

/**
 * How many objects of one class a walk saw, entities and components included. This is the population view: what the
 * editor actually has to construct, as opposed to the entity count the outliner shows.
 */
USTRUCT(BlueprintType)
struct FSceneGraphClassCount
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSoftClassPath ClassPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 Count = 0;

	/**
	 * Distinct assets referenced across those objects, when the class wraps an asset reference. Materially fewer than
	 * Count means the objects repeat each other and could in principle be shared.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumDistinctReferencedAssets = 0;
};

/** A component on an entity and the override state of its properties. */
USTRUCT(BlueprintType)
struct FSceneGraphComponentDescription
{
	GENERATED_BODY()

	/** The component as the handle struct GetComponents hands back: the object, its friendly Verse name and its class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphEntityComponentInfo Component;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphFieldAccessInfo FieldAccess;

	/**
	 * Operation recorded on the object as a whole: None, Modified, Replace, Add, Remove, SubObjectsShadowing or Externalized,
	 * or NotTracked when the object has no override tracking
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RootOverrideOperation;

	/** Every property declared below verse::component on this class, when the caller asked for properties */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPropertyValue> Properties;

	/** True for replication components; the three settings below are only meaningful when this is */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsReplication = false;

	/** Effective replication state, including ancestor state on placed entities; not the authored EnableReplication alone */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bReplicationEnabled = false;

	/** Relevant to every connection regardless of distance -- the setting an always-relevant replication policy forces on every entity */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bAlwaysRelevant = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	double NetCullDistance = 0.0;

	/**
	 * NoOverrides, HasOverrides, AllOverridden, SubObjectsHasOverrides, Added, or NotOverridable when the object does not use
	 * overridable serialization
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OverriddenState;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphOverrideEntry> Overrides;

	/**
	 * Read access of the Verse field that owns this component (the "?Name<access>" half of the field). Write access
	 * (the "var<access>" half) lives only in the editor's data storage and is not reported here.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphVerseAccess FieldReadAccess;

	/** True when this prefab declares the field, false when the presence is inherited from an archetype -- only a declaring object may author access */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bFieldDeclaredHere = true;

	/** True for mesh components; the four flags below are only meaningful when this is */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsMesh = false;

	/** Participates in physics collision. A marker component on a non-collidable mesh entity can never be reached through a hit. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bCollidable = false;

	/** Answers spatial queries (traces, overlaps) */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bQueryable = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bNeverDistanceCull = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bCastFarShadow = false;

	/** Objects outered to this component, nested ones included. Counted on every walk, whether or not they are listed. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumSubobjects = 0;

	/** Owned subobjects, including nested objects, when requested; OuterPath preserves their hierarchy */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphSubobjectInfo> Subobjects;
};

/**
 * One entity in a flattened tree. Trees are returned flat -- Id, ParentId and Depth -- because a struct cannot contain an
 * array of itself, and because a flat list is what makes MaxEntities truncation well defined: the first N entities in
 * depth-first order are always a connected subtree rooted at entity 0.
 */
USTRUCT(BlueprintType)
struct FSceneGraphEntityDescription
{
	GENERATED_BODY()

	/** The entity as the handle struct ListEntities hands back: the object, its friendly Verse name and its class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphEntityInfo Entity;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPath;

	/** The Scene Graph parent, which for the walk's root sits outside the report; null for a level root or a prefab's own root. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UBaseEntity> ParentEntity;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphFieldAccessInfo FieldAccess;

	/**
	 * Operation recorded on the object as a whole: None, Modified, Replace, Add, Remove, SubObjectsShadowing or Externalized,
	 * or NotTracked when the object has no override tracking
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RootOverrideOperation;

	/** Index of this entity in the Entities array */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 Id = 0;

	/** Index of the parent entity in the Entities array, or INDEX_NONE for the root */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 ParentId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 Depth = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphEntityOrigin Origin = ESceneGraphEntityOrigin::AuthoredHere;

	/**
	 * The prefab the entity's archetype lives in: the base prefab for InheritedFromBase, the nested prefab for NestedPrefabInstance,
	 * null for AuthoredHere
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UEntityPrefab> OriginPrefab;

	/** True when this entity is the root of a placed prefab instance, whether authored here or inherited */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsPrefabInstanceRoot = false;

	/** The prefab this entity is an instance of, when bIsPrefabInstanceRoot; null otherwise */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UEntityPrefab> InstanceOfPrefab;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bHasTransformComponent = false;

	/** Local transform values were read successfully. Check this as well as component presence before querying T/R/S. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bHasLocalTransform = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FVector Translation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FVector Scale = FVector::OneVector;

	/** Set on world walks only: where the entity is in the world, so a finding can be flown to */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bHasGlobalTransform = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FVector GlobalTranslation = FVector::ZeroVector;

	/**
	 * Overridden state of the entity object itself: NoOverrides, HasOverrides, AllOverridden, SubObjectsHasOverrides, Added, or
	 * NotOverridable when it does not use overridable serialization
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OverriddenState;

	/** Overrides recorded on the entity object itself. Component overrides are on the component entries. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphOverrideEntry> Overrides;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphComponentDescription> Components;

	/**
	 * Objects outered to the entity itself, nested ones included, excluding its components and child entities -- those
	 * are reported as entries of their own and carry their own subobjects. Counted on every walk.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumSubobjects = 0;

	/** Owned subobjects, including nested objects, when requested; OuterPath preserves their hierarchy */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphSubobjectInfo> Subobjects;

	/** Properties declared below verse::entity on this entity's class, when the caller asked for properties */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPropertyValue> Properties;

	/** Read access of the Verse field that owns this entity; see FSceneGraphComponentDescription::FieldReadAccess */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphVerseAccess FieldReadAccess;

	/** True when this prefab declares the field, false when the presence is inherited from an archetype */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bFieldDeclaredHere = true;

	/** Direct children the entity has, whether or not they were returned */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumChildren = 0;

	/** Set when the entity has children that were not walked; NumChildren still counts them. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphChildrenOmission ChildrenOmitted = ESceneGraphChildrenOmission::None;

	/** Package the entity is saved in. Differs from the prefab's own package when the entity is stored as an external file. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bInExternalPackage = false;
};

/**
 * One thing worth a human's attention about a prefab's Verse access or exposure. Codes are stable identifiers a caller
 * can filter on; Message is the explanation.
 */
USTRUCT(BlueprintType)
struct FSceneGraphFinding
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ObjectPath;

	/**
	 * HalfAuthoredAccess, ConstructWiderThanRead, VerseAccessContradictsPackage, PackageExposedWithoutAuthoredAccess,
	 * StaleFieldAccessOnInheritedField, AccessReflectionDisabled, ConcreteReflectionDisabled, VerseDataUnavailable,
	 * FindingsPartialDueToTruncation
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Code;

	/** Warning: something is being silently ignored or contradicts itself. Info: worth knowing, not wrong. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Severity;

	/** "prefab", or the entity/component name the finding is about */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Subject;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Message;
};

/**
 * A walk of the entities placed in the loaded levels. Same entity encoding as a prefab description, so a consumer that
 * reads one reads the other; origins are relative to the level: AuthoredHere means authored in the level itself,
 * NestedPrefabInstance means part of a placed prefab instance. Nothing is InheritedFromBase in a level.
 */
USTRUCT(BlueprintType)
struct FSceneGraphWorldTree
{
	GENERATED_BODY()

	/** Entities and objects the walk could not inspect; empty when it saw everything under the walked roots. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<ESceneGraphCoverageGap> CoverageGaps;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphWorldLevelInfo> Levels;

	/** Depth-first. When several levels are walked, each level root has ParentId -1. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityDescription> Entities;

	/** Every entity under the walked roots, regardless of the walk's limits */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesReturned = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTruncated = false;

	/** Entities authored directly in the level, outside any prefab instance */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumAuthoredInLevel = 0;

	/** Instance roots among the returned entities; unlike NumDistinctPrefabs this one is subject to the walk's limits */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumPrefabInstanceRoots = 0;

	/** Prefabs instanced anywhere under the walked roots, regardless of the walk's limits */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumDistinctPrefabs = 0;

	/**
	 * Overrides recorded in the level against prefab archetypes, across the returned entities -- the per-instance deltas.
	 * Counts the properties a creator changed, not the ancestors recorded on the way down to them nor serialization bookkeeping.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumOverriddenProperties = 0;

	/** Returned entities saved in a package other than their level's (one-file-per-actor style external packages) */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesInExternalPackages = 0;

	/**
	 * Every object under the returned entities counted by class -- entities, components and the subobjects outered to
	 * them -- most numerous first. This is what the editor actually has to construct, which the entity count
	 * understates: expect several objects per entity beyond its components.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphClassCount> ObjectClassCounts;

	/** Total across ObjectClassCounts. Subject to the walk's limits, unlike NumEntitiesExpanded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumObjectsTotal = 0;
};

/** Everything DescribePrefab has to say about one asset. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabDescription
{
	GENERATED_BODY()

	/** Unavailable Verse metadata, and entities or objects the walk could not inspect. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<ESceneGraphCoverageGap> CoverageGaps;

	/** The described prefab, with its generated class and contents root. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPrefabInfo Prefab;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/** Public, EpicInternal or Private */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString AccessSpecifier;

	/** The Verse path the prefab's class is reachable at */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString VersePath;

	/**
	 * An approximate class declaration for this prefab, e.g. "PE_Example<public> := class<public><final><concrete>(entity){}",
	 * rebuilt the way the asset-reflection digest builds it. Prefabs are always <final> (SOL-9782). When access was not
	 * authored on the asset the name's specifier is approximated from the package access specifier.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString VerseClassStub;

	/** Verse access on the class name -- who may reference the type. Authored on the asset; unset falls back to package scope. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphVerseAccess ReadAccess;

	/** Verse access on construction -- who may write PE_Foo{}. Only emitted when both halves are authored. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphVerseAccess ConstructAccess;

	/** True when both ReadAccess and ConstructAccess are authored, which is the condition for Verse to use them */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseAccessAuthored = false;

	/** <concrete>: every field had a default at last save, so Verse may construct it with {} */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsConcrete = false;

	/** The root derives from simulation_entity */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsSimulationPrefab = false;

	/**
	 * True when bIsConcrete, ReadAccess and ConstructAccess came from the asset registry tag written at last save
	 * rather than the live object. False means the entry or tag was missing, or parsing failed, so these fields
	 * are defaults rather than answers; CoverageGaps says which, and a VerseDataUnavailable finding says the same.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseDataFromLastSave = false;

	/**
	 * Access and exposure problems found by cross-checking the fields above against each other, the package, and the
	 * reflection CVars. Empty means nothing contradicts itself, not that the access is what anyone intended -- and on
	 * a truncated walk the per-entity rules only saw the returned entities, which FindingsPartialDueToTruncation reports.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphFinding> Findings;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumWarnings = 0;

	/** The prefabs this one derives from, nearest first, and the native class the chain ends at. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPrefabParentChain ParentChain;

	/** Depth-first, root first. See FSceneGraphEntityDescription for how the tree is encoded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityDescription> Entities;

	/** Every entity the prefab expands to, descending through nested instances regardless of the walk's options */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesReturned = 0;

	/** True when MaxEntities stopped the walk before it finished. Entities is then a connected prefix of the tree. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTruncated = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumAuthoredHere = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumInheritedFromBase = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumNestedPrefabInstanceRoots = 0;

	/** Properties a creator changed across every returned entity and component; ancestors of a change and serialization bookkeeping excluded */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumOverriddenProperties = 0;

	/** Returned entities saved outside the prefab's own package */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesInExternalPackages = 0;

	/**
	 * Every object under the returned entities counted by class -- entities, components and the subobjects outered to
	 * them -- most numerous first. This is what the editor actually has to construct, which the entity count
	 * understates: expect several objects per entity beyond its components.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphClassCount> ObjectClassCounts;

	/** Total across ObjectClassCounts. Subject to the walk's limits, unlike NumEntitiesExpanded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumObjectsTotal = 0;
};
