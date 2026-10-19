// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "SceneGraph/SceneGraphEditorTypes.h"

#include "SceneGraphToolsetTypes.generated.h"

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

	/** Properties a creator changed on the instance root and its components (not on descendants); ancestors of a change and serialization bookkeeping excluded */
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

	/** Properties a creator changed on this object only; ancestors of a change and serialization bookkeeping excluded. */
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

	/** Path usable with GetPrefabArchetypeGraph, or as the prefab handle of SceneGraphEditorSubsystem.DescribePrefab. */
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

	/** Properties a creator changed across the root entity and attached components; ancestors of a change and serialization bookkeeping excluded. */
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
