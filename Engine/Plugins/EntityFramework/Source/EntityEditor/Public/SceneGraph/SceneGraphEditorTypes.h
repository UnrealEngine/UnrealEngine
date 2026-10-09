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
struct FEntityInfo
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
struct FEntityComponentInfo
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
struct FEntityClassInfo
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
struct FPrefabInfo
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

	/** The entity class the prefab derives from; unset when it derives from the plain entity base. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TSubclassOf<UBaseEntity> ParentClass;

	/** The prefab's contents, as an entity. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UBaseEntity> RootEntity;
};

/** How a prefab instance's value differs from the prefab it comes from. */
UENUM(BlueprintType)
enum class EPrefabOverrideChange : uint8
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
struct FPrefabOverride
{
	GENERATED_BODY()

	/** The entity or component the change was recorded on. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	TObjectPtr<UObject> Object;

	/** The changed property, named as the details panel shows it. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	FString PropertyName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraph")
	EPrefabOverrideChange Change = EPrefabOverrideChange::Modified;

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
	FEntityInfo Root;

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
