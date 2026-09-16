// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "SceneGraphToolsetTypes.generated.h"

/** Whether the requested inspection completed within its declared scope and data projection. */
UENUM(BlueprintType)
enum class ESceneGraphCoverageStatus : uint8
{
	Unavailable,
	Partial,
	Complete
};

/** Shared by every tool result. An empty result establishes absence only when Status is Complete. */
USTRUCT(BlueprintType)
struct FSceneGraphCoverage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphCoverageStatus Status = ESceneGraphCoverageStatus::Unavailable;

	/** Exact requested scope. Loaded editor scopes never include unloaded cells, PIE or asset previews. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Scope;

	/** Stable reason codes for missing coverage, such as MaxNodes, MaxDepth, NestedInstancesExcluded or RegistryLoading. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> Reasons;

	/** Requested data categories. Unrequested properties/overrides/subobjects are not evidence of absence. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> IncludedData;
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

/** One overridden property on an entity or one of its components. */
USTRUCT(BlueprintType)
struct FSceneGraphOverrideEntry
{
	GENERATED_BODY()

	/** "entity" when the property is on the entity itself, otherwise the component's object name */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Owner;

	/**
	 * Path from the object's root to the overridden property, dot separated, e.g. "LocalTransform" or
	 * "LocalTransform.Translation". Elements of an object array or map appear under their object's name.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PropertyPath;

	/** Modified, Replace, Add, Remove, SubObjectsShadowing or Externalized. None is never listed. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Operation;

	/**
	 * True when this entry only records that something below it changed; the entries that follow name the properties
	 * that actually did. Counts of overridden properties skip these, so one changed leaf counts once rather than once
	 * per ancestor.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIntermediate = false;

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

	/** Always-overridden fields are excluded by ArchetypeHash but may still be saved per occurrence. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTopLevelAlwaysOverridden = false;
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
	 * Empty when the class has no single obvious asset reference.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ReferencedAsset;

	/** Objects outered below this one; also listed as separate rows when subobjects are requested */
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
	FString ClassPath;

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
struct FSceneGraphComponentInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ComponentPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString EntityPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphFieldAccessInfo FieldAccess;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RootOverrideOperation;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassName;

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
 * array of itself, and because a flat list is what makes MaxNodes truncation well defined: the first N nodes in
 * depth-first order are always a connected subtree rooted at node 0.
 */
USTRUCT(BlueprintType)
struct FSceneGraphEntityNode
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString EntityPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ParentEntityPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphFieldAccessInfo FieldAccess;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RootOverrideOperation;

	/** Index of this node in the Nodes array */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 Id = 0;

	/** Index of the parent node, or INDEX_NONE for the root */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 ParentId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 Depth = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphEntityOrigin Origin = ESceneGraphEntityOrigin::AuthoredHere;

	/**
	 * The prefab the entity's archetype lives in: the base prefab for InheritedFromBase, the nested prefab for NestedPrefabInstance,
	 * empty for AuthoredHere
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OriginPrefab;

	/** True when this entity is the root of a placed prefab instance, whether authored here or inherited */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsPrefabInstanceRoot = false;

	/** The prefab this entity is an instance of, when bIsPrefabInstanceRoot */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString InstanceOfPrefab;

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

	/** Overridden state of the entity object itself; see FSceneGraphComponentInfo::OverriddenState for values */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OverriddenState;

	/** Overrides recorded on the entity object itself. Component overrides are on the component entries. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphOverrideEntry> Overrides;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphComponentInfo> Components;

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

	/** Read access of the Verse field that owns this entity; see FSceneGraphComponentInfo::FieldReadAccess */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphVerseAccess FieldReadAccess;

	/** True when this prefab declares the field, false when the presence is inherited from an archetype */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bFieldDeclaredHere = true;

	/** Direct children the entity has, whether or not they were returned */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumChildren = 0;

	/** True when the children exist but were not walked; see ChildrenOmittedReason */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bChildrenOmitted = false;

	/** "NestedPrefabInstance" (pass bDescendIntoNestedInstances to walk them) or "MaxDepth" */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ChildrenOmittedReason;

	/** Package the entity is saved in. Differs from the prefab's own package when the entity is stored as an external file. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bInExternalPackage = false;
};

/** One prefab in an inheritance chain. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabChainLink
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PrefabPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString GeneratedClassName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/** Public, EpicInternal or Private */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString AccessSpecifier;

	/** The Verse path the prefab's class is reachable at, e.g. "/Project/Assets/Prefabs/PE_Example" */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString VersePath;
};

/** A prefab asset as the asset registry knows it, without loading it. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabSummary
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PrefabPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/**
	 * Class path of the prefab's parent class from the asset registry, e.g. ".../PE_Example.PE_Example_C".
	 * A native class for a prefab with no base prefab.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ParentClassPath;

	/** True when ParentClassPath is another prefab's generated class */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bDerivesFromPrefab = false;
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

/** One loaded level's scene graph root, with the size of what hangs off it. */
USTRUCT(BlueprintType)
struct FSceneGraphWorldLevelInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString LevelPackage;

	/** Path of the level entity root; pass it to GetWorldEntityTree to walk this level alone */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RootEntityPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumChildren = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumComponentsExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumPrefabInstanceRoots = 0;
};

/**
 * A walk of the entities placed in the loaded levels. Same node encoding as a prefab description, so a consumer that
 * reads one reads the other; origins are relative to the level: AuthoredHere means authored in the level itself,
 * NestedPrefabInstance means part of a placed prefab instance. Nothing is InheritedFromBase in a level.
 */
USTRUCT(BlueprintType)
struct FSceneGraphWorldTree
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphWorldLevelInfo> Levels;

	/** Depth-first. When several levels are walked, each level root has ParentId -1. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityNode> Nodes;

	/** Every entity under the walked roots, regardless of the walk's limits */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumNodesReturned = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTruncated = false;

	/** Entities authored directly in the level, outside any prefab instance */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumAuthoredInLevel = 0;

	/** Instance roots among the returned nodes; unlike NumDistinctPrefabs this one is subject to the walk's limits */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumPrefabInstanceRoots = 0;

	/** Prefabs instanced anywhere under the walked roots, regardless of the walk's limits */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumDistinctPrefabs = 0;

	/**
	 * Overrides recorded in the level against prefab archetypes, across the returned nodes -- the per-instance deltas.
	 * Counts the properties that changed, not the ancestors recorded on the way down to them.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumOverriddenProperties = 0;

	/** Returned entities saved in a package other than their level's (one-file-per-actor style external packages) */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesInExternalPackages = 0;

	/**
	 * Every object under the returned nodes counted by class -- entities, components and the subobjects outered to
	 * them -- most numerous first. This is what the editor actually has to construct, which the entity count
	 * understates: expect several objects per entity beyond its components.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphClassCount> ObjectClassCounts;

	/** Total across ObjectClassCounts. Subject to the walk's limits, unlike NumEntitiesExpanded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumObjectsTotal = 0;
};

/**
 * One instanced-static-mesh component in the level: content that is drawn as instances rather than as entities. The
 * crowd is the worked example -- it was moved out of the scene graph into instanced actors, so it does not appear in
 * any entity walk at all.
 */
USTRUCT(BlueprintType)
struct FSceneGraphInstancedMeshPopulation
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ComponentPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ComponentClassPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ActorClassPath;

	/** The label shown in the outliner, which is what a person recognises the actor by */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ActorLabel;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ActorPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ActorClassName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ComponentName;

	/** InstancedStaticMeshComponent, or HierarchicalInstancedStaticMeshComponent when it carries its own LOD tree */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ComponentClassName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString LevelPackage;

	/** True when the actor is saved in its own package (one-file-per-actor), as World Partition actors are */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bInExternalPackage = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString StaticMesh;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> Materials;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumInstances = 0;

	/**
	 * Per-instance float channels. This is the variation an instanced representation keeps for free -- colour, animation
	 * phase, tier -- and it is exactly what a per-entity copy would have to reproduce some other way, so a non-zero
	 * value here is the real cost of a translation back to entities.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumCustomDataFloats = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumLODs = 0;

	/**
	 * Name of the component's ECollisionEnabled value: NoCollision, QueryOnly, PhysicsOnly, QueryAndPhysics, ProbeOnly or
	 * QueryAndProbe. "Unknown" if the engine adds a value this tool does not name yet, so consumers should treat any
	 * string outside that set as collision state they cannot reason about rather than as no collision.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString CollisionEnabled;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bCastShadow = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bCastFarShadow = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FVector BoundsOrigin = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FVector BoundsExtent = FVector::ZeroVector;

	/** Instance positions rounded to a centimetre. Below NumInstances means instances sit on top of each other. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumDistinctPositions = 0;

	/** Only when the caller asked for them, and only up to the cap */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FTransform> InstanceTransforms;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bInstanceTransformsTruncated = false;
};

/**
 * What the reported instances would cost if each became an entity. Every number here is a projection from the stated
 * model, not a measurement -- it exists to be compared against a world walk's NumObjectsTotal, which is measured.
 */
USTRUCT(BlueprintType)
struct FSceneGraphEntityEquivalent
{
	GENERATED_BODY()

	/** One per instance */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntities = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumTransformComponents = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumMeshComponents = 0;

	/** One per entity, assuming an always-relevant replication policy */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumReplicationComponents = 0;

	/** The verse::mesh value object every mesh component owns */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumMeshValueSubobjects = 0;

	/** One asset-pointer wrapper per referenced mesh and material, per instance */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumAssetReferenceSubobjects = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumObjectsTotal = 0;

	/** The assumptions above in one line, so the projection can be argued with rather than taken on trust */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Model;
};

/** Everything ListInstancedMeshPopulations has to say about the loaded levels. */
USTRUCT(BlueprintType)
struct FSceneGraphInstancedMeshReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphInstancedMeshPopulation> Populations;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumActors = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumComponents = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumInstances = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumDistinctMeshes = 0;

	/** The projection: what these instances would be as entities */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphEntityEquivalent AsEntities;

	/** True when MaxPopulations stopped the sweep. The totals then cover only the reported populations. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTruncated = false;
};

/** One placed instance of a prefab in the loaded levels. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabInstance
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ArchetypePath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString EntityPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString LevelPackage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FVector WorldLocation = FVector::ZeroVector;

	/** Override state of the instance root itself; HasOverrides / SubObjectsHasOverrides means the placement differs from the asset */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OverriddenState;

	/** Properties overridden on the instance root and its components (not on descendants), ancestors of a change excluded */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumRootOverrides = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ParentEntityPath;

	/** True when an ancestor is itself a prefab instance root, i.e. this placement comes from another prefab, not the level */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bNestedInsideAnotherInstance = false;

	/** The prefab of the nearest enclosing instance, when nested */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString EnclosingInstanceOfPrefab;
};

/** Everything DescribePrefab has to say about one asset. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabDescription
{
	GENERATED_BODY()

	/** Registry entry, metadata tag and successful import are tracked independently. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseRegistryEntryAvailable = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseMetadataTagAvailable = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseMetadataParsed = false;

	/** Diagnostic reconstruction, not a guarantee of the emitted Verse digest. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseClassStubIsApproximate = true;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PrefabPath;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/** Public, EpicInternal or Private */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString AccessSpecifier;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString GeneratedClassName;

	/** The native entity class at the bottom of the inheritance chain, normally "entity" */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString NativeBaseClassName;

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
	 * are defaults rather than answers; a VerseDataUnavailable finding says the same.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bVerseDataFromLastSave = false;

	/**
	 * Access and exposure problems found by cross-checking the fields above against each other, the package, and the
	 * reflection CVars. Empty means nothing contradicts itself, not that the access is what anyone intended -- and on
	 * a truncated walk the per-entity rules only saw the returned nodes, which FindingsPartialDueToTruncation reports.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphFinding> Findings;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumWarnings = 0;

	/** Prefabs this one derives from, nearest first. Empty when the prefab derives directly from a native class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPrefabChainLink> ParentChain;

	/** Depth-first, root first. See FSceneGraphEntityNode for how the tree is encoded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityNode> Nodes;

	/** Every entity the prefab expands to, descending through nested instances regardless of the walk's options */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesExpanded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumNodesReturned = 0;

	/** True when MaxNodes stopped the walk before it finished. Nodes is then a connected prefix of the tree. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTruncated = false;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumAuthoredHere = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumInheritedFromBase = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumNestedPrefabInstanceRoots = 0;

	/** Overridden properties across every returned entity and component, ancestors of a change excluded */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumOverriddenProperties = 0;

	/** Returned entities saved outside the prefab's own package */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesInExternalPackages = 0;

	/**
	 * Every object under the returned nodes counted by class -- entities, components and the subobjects outered to
	 * them -- most numerous first. This is what the editor actually has to construct, which the entity count
	 * understates: expect several objects per entity beyond its components.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphClassCount> ObjectClassCounts;

	/** Total across ObjectClassCounts. Subject to the walk's limits, unlike NumEntitiesExpanded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumObjectsTotal = 0;
};

/** One unique object in an instance-to-archetype graph. IDs are local to this report. */
USTRUCT(BlueprintType)
struct FSceneGraphArchetypeObject
{
	GENERATED_BODY()

	/** Index in Objects. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 Id = INDEX_NONE;

	/** Exact identity; do not strip names when reasoning about inheritance. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ObjectPath;

	/** Actual object class, which can differ from the class of the enclosing CDO. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPath;

	/** Immediate UObject outer. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPath;

	/** Scene Graph parent for an entity; empty for other objects. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ParentEntityPath;

	/** Immediate GetArchetype result. Empty if terminal or unavailable; see bNeedsLoad. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ArchetypePath;

	/** Index of the immediate archetype if included in this report; otherwise INDEX_NONE. ArchetypePath can still be set at a limit. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 ArchetypeId = INDEX_NONE;

	/** True for a CDO itself, not merely an object contained in one. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsClassDefaultObject = false;

	/** RF_ArchetypeObject flag, independent of the CDO flag. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsArchetypeObject = false;

	/** Nearest CDO along self/Outer links; empty for ordinary world instances. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OwningCDOPath;

	/** Prefab that generated the owning CDO class; empty for native or non-prefab owners. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OwningPrefabPath;

	/** Path relative to the owning CDO; empty when this object is the CDO or has no owning CDO. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PathWithinCDO;

	/** Already-created default object of this object class. This is NOT necessarily its immediate archetype. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassCDOPath;

	/** Prefab that generated this object class; independent of OwningPrefabPath. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPrefabPath;

	/** Logical outermost package. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OuterPackageName;

	/** GetPackage result, accounting for external packages. Package identity is not a per-object disk-size measurement. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString StoragePackageName;

	/** Storage package differs from logical outermost package. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bInExternalPackage = false;

	/** Live state can differ from saved data when the storage package is dirty. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bStoragePackageDirty = false;

	/** Object still needs load/postload. Overrides and properties are not inspected in this case. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bNeedsLoad = false;

	/** False means missing tracking, not proof of no differences from the archetype. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bOverrideTrackingEnabled = false;

	/** Override-manager state, or NotOverridable / NotInspected. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString OverriddenState;

	/** Non-intermediate override entries on this object only. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumOverriddenProperties = 0;

	/** Recorded operations, when requested; no override tracking is enabled by inspection. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphOverrideEntry> Overrides;

	/** Optional live reflected values, including inherited fields; export text is diagnostic, not serialized byte accounting. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPropertyValue> Properties;

	/** Number of returned source chains containing this exact object; an observed dependency count, not a global edit-propagation guarantee. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumSourceChains = 0;

	/** Root-level override operation, including whole-object Replace that may have no property entries. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString RootOverrideOperation;

	/** Leaf overrides on local/global transform state only; other transform-component state is not placement. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumPlacementOverrides = 0;

	/** True for transform_component and subclasses. No properties are excluded from inspection. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bIsTransformComponent = false;

	/** First direct asset reference found by reflection, useful for asset wrappers; not a complete reference scan. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ReferencedAsset;
};

/** One inspected entity, component, subobject or explicitly requested object and its exact inheritance chain. */
USTRUCT(BlueprintType)
struct FSceneGraphArchetypeSource
{
	GENERATED_BODY()

	/** Source object identity. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ObjectPath;

	/** Containing source entity, if any. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString EntityPath;

	/** Entity, Component, Subobject, or Object. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Role;

	/** Indices in Objects, source first, followed by successive GetArchetype results. Does not substitute the class-superclass chain. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<int32> Chain;

	/** NoArchetype, Cycle, MaxChainDepth, MaxObjects, InvalidObject, or NotFullyLoaded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Termination;

	/** True only when the chain reached a null archetype without limits or invalid objects. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bComplete = false;
};

/** Read-only live inheritance evidence. Shared templates appear once in Objects and are referenced by source chains. */
USTRUCT(BlueprintType)
struct FSceneGraphArchetypeReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	/** Source scope and whether loaded-world or explicitly requested object. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString Scope;

	/** Source instances; a source can have a partial chain when a limit is reached. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphArchetypeSource> Sources;

	/** Unique instances, intermediate templates and CDOs reached by those chains. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphArchetypeObject> Objects;

	/** World entities visited before source/record limits; zero for the single-object API. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumEntitiesVisited = 0;

	/** An entity, object or chain-depth limit omitted data. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bTruncated = false;

	/** A source chain stopped before a null archetype, including cycles or objects needing load. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bHasIncompleteChains = false;

	/** Scope/coverage failures. Counts apply only to returned sources; unloaded cells and unrelated prefab assets are not surveyed. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> Warnings;
};

/** Package-level storage and dependency evidence from the asset registry; no dependent asset is loaded. */
USTRUCT(BlueprintType)
struct FSceneGraphPackingPackage
{
	GENERATED_BODY()

	/** Exact package identity. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PackageName;

	/** Asset-registry package disk size, or -1 when unavailable. Not attributable to an object or a predicted packing saving. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int64 RegistryDiskSize = -1;

	/** Package is currently loaded. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bLoaded = false;

	/** Loaded package has unsaved changes; registry information can differ from live state. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bDirty = false;
};

/** A prefab whose registry parent-class chain reaches the candidate. */
USTRUCT(BlueprintType)
struct FSceneGraphDerivedPrefab
{
	GENERATED_BODY()

	/** Path usable with DescribePrefab or GetPrefabArchetypeGraph. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PrefabPath;

	/** Immediate parent class from registry metadata. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ParentClassPath;

	/** One means direct derived prefab. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 InheritanceDepth = 0;

	/** Generated-class tag was absent; conventional asset-path plus _C was used. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bGeneratedClassPathInferred = false;

	/** Package metadata; no derived prefab load is requested. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPackingPackage Package;
};

/** A loaded entity using the candidate class or a derived class. Override counts cover its root and attached components only. */
USTRUCT(BlueprintType)
struct FSceneGraphPackingPlacement
{
	GENERATED_BODY()

	/** Use GetWorldArchetypeGraph with this root to inspect descendant overrides and chains. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString EntityPath;

	/** Actual entity class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ClassPath;

	/** Exact immediate template, not just the class CDO. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString ArchetypePath;

	/** Actual entity class differs from candidate generated class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bDerivedClass = false;

	/** An enclosing scene entity is itself a prefab instance. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bNestedInPrefab = false;

	/** Non-intermediate property operations across root entity and attached components. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumRootOverrides = 0;

	/** Subset of root overrides on local/global transform values. A future freeze policy must explicitly decide whether these remain editable. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumRootPlacementOverrides = 0;

	/** Root/component override sets whose root operation is neither None nor Modified; property counts alone can miss these. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumRootWholeObjectOverrides = 0;

	/** Root/components without usable override tracking, including incompletely loaded objects; zero recorded overrides is inconclusive for these. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumRootUntrackedObjects = 0;

	/** Root entity storage package metadata. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPackingPackage Package;
};

/** Evidence for designing opt-in packing; this report neither marks a prefab packed nor decides that sharing is safe. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabPackingContext
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	/** Candidate asset. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PrefabPath;

	/** Candidate CDO; use GetPrefabArchetypeGraph to survey its contents. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString CDOPath;

	/** Package asset access (Public, EpicInternal, Private). */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString AccessSpecifier;

	/** Candidate storage metadata. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphPackingPackage Package;

	/** Direct and transitive derived prefabs from registry parent-class relationships. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphDerivedPrefab> DerivedPrefabs;

	/** Direct on-disk package referencers; may be maps, nesting prefabs or other references, not necessarily overriding consumers. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPackingPackage> ReferencerPackages;

	/** Direct on-disk package dependencies, not a transitive closure. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPackingPackage> DependencyPackages;

	/** Matching loaded editor entities, including derived classes and nested placements. Unloaded maps/cells are not inspected. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPackingPlacement> LoadedPlacements;

	/** Registry discovery is still in progress; absent assets/references are inconclusive. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bRegistryStillLoading = false;

	/** Registry prefab entries lacking parent metadata, so the derived-prefab inventory may be incomplete. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumPrefabsMissingParentTags = 0;

	/** Registry prefab entries requiring conventional generated-class names. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumInferredGeneratedClassPaths = 0;

	/** MaxResults omitted matching derived prefabs. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bDerivedPrefabsTruncated = false;

	/** MaxResults omitted direct referencers. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bReferencersTruncated = false;

	/** MaxResults omitted direct dependencies. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bDependenciesTruncated = false;

	/** MaxResults omitted matching loaded placements. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	bool bLoadedPlacementsTruncated = false;

	/** Coverage limitations or failures. No safety/eligibility verdict is inferred from counts. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FString> Warnings;
};

/** Registry discovery with explicit readiness and result-limit coverage. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabList
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPrefabSummary> Prefabs;

	/** Matches in the current registry snapshot, before MaxResults. Check Coverage for registry readiness. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	int32 NumMatchingPrefabs = 0;
};

/** The base prefabs a prefab derives from, nearest first, and the native class the chain ends at. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabParentChain
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPrefabChainLink> ParentChain;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString NativeBaseClassName;
};

/** The scene graph root of every level open for editing, with summary counts. */
USTRUCT(BlueprintType)
struct FSceneGraphWorldRoots
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphWorldLevelInfo> Levels;
};

/** Every placement of one prefab in the loaded levels, including placements nested inside other prefab instances. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabInstances
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphPrefabInstance> Instances;
};
