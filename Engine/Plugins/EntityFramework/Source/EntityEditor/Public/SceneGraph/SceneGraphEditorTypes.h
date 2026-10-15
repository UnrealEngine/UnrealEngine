// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Entity.h"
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

/** How a prefab instance's value differs from the prefab it comes from. */
UENUM(BlueprintType)
enum class ESceneGraphPrefabOverrideChange : uint8
{
	/** Something nested under this property differs. */
	Modified,
	/** This property and everything under it differs. */
	Replaced,
	/** Present on the instance, absent from the prefab. */
	Added,
	/** Absent from the instance, present in the prefab. */
	Removed,
};

/** One local change a prefab instance carries relative to its prefab. */
USTRUCT(BlueprintType)
struct FSceneGraphPrefabOverride
{
	GENERATED_BODY()

	/** The entity or component the change was recorded on. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UObject> Object;

	/** The changed property, named as the details panel shows it. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PropertyName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	ESceneGraphPrefabOverrideChange Change = ESceneGraphPrefabOverrideChange::Modified;

	/** The added or removed object, for an Added or Removed change; unset otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UObject> SubObject;
};

/** Whether the requested inspection completed within its declared scope and data projection. */
UENUM(BlueprintType)
enum class ESceneGraphCoverageStatus : uint8
{
	Unavailable,
	Partial,
	Complete
};

/** Shared by every inspection result. An empty result establishes absence only when Status is Complete. */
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

/** One loaded level's scene graph root, with the size of what hangs off it. */
USTRUCT(BlueprintType)
struct FSceneGraphWorldLevelInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString LevelPackage;

	/** The level entity root. Pass Root.Entity to FindEntities, or its path to the tree tools, to walk this level alone. */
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

/** The classes the editor offers under a Scene Graph base class, with registry readiness coverage. */
USTRUCT(BlueprintType)
struct FSceneGraphClassList
{
	GENERATED_BODY()

	/** Partial with RegistryLoading while the asset registry scans, as unloaded prefab classes come from it. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FSceneGraphCoverage Coverage;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TArray<FSceneGraphEntityClassInfo> Classes;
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
