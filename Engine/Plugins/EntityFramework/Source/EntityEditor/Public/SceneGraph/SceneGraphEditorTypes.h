// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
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

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TObjectPtr<UBaseEntity> Entity;

	/** Friendly Verse name (the outliner label); keeps a uniquifying _<id> suffix. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TSubclassOf<UBaseEntity> EntityClass;
};

/** A component attached to a Verse Scene Graph entity. */
USTRUCT(BlueprintType)
struct FEntityComponentInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TObjectPtr<UBaseComponent> Component;

	/** Friendly Verse name. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	FString ComponentName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TSubclassOf<UBaseComponent> ComponentClass;
};

/** A Verse Scene Graph class that can be instantiated: either an entity class or a component class. */
USTRUCT(BlueprintType)
struct FEntityClassInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	FSoftClassPath ClassPath;

	/** Friendly name (a prefab _C suffix is stripped). */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	FString ClassName;

	/** True for a prefab class (a generated _C class); false for a plain native/Verse class. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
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

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TObjectPtr<UEntityPrefab> Prefab;

	/** Friendly asset name (no generated-class _C suffix). */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	FString Name;

	/** The class to place instances of the prefab from. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TSubclassOf<UBaseEntity> GeneratedClass;

	/** The entity class the prefab derives from; unset when it derives from the plain entity base. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TSubclassOf<UBaseEntity> ParentClass;

	/** The prefab's contents, as an entity. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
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
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TObjectPtr<UObject> Object;

	/** The changed property, named as the details panel shows it. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	FString PropertyName;

	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	EPrefabOverrideChange Change = EPrefabOverrideChange::Modified;

	/** The added or removed object, for an Added or Removed change; unset otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "SceneGraphEditorSubsystem")
	TObjectPtr<UObject> SubObject;
};
