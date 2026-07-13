// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "UObject/OverridableManager.h"

#include "EntityIdentificationColumns.generated.h"

class UClass;
namespace verse { class entity; }

USTRUCT(meta = (DisplayName = "Entity"))
struct FEntityTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Simulation Entity"))
struct FSimulationEntityTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Level Entity"))
struct FLevelEntityTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Tag added to verse::component rows
USTRUCT(meta = (DisplayName = "Entity Component"))
struct FEntityComponentTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Number of Uninitialized Properties"))
struct FUninitializedPropertiesColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	uint32 UninitializedPropertyCount;
};

USTRUCT(meta = (DisplayName = "Is mangled name label"))
struct FIsMangledNameLabelTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

UENUM()
enum class ECorePrefabType : uint8
{
	Blueprint,
	Verse
};

USTRUCT(meta = (DisplayName = "Prefab"))
struct FPrefabColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	TObjectPtr<const UClass> Prefab;

	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	ECorePrefabType Type;
};

// Entities can have a separate user-facing override that is shown in the UI over the state in FObjectOverrideColumn
USTRUCT(meta = (DisplayName = "User Facing Override"))
struct FEntityUserFacingOverrideColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	EOverriddenState UserFacingOverriddenState;
};

// Entity components can have a separate user-facing override that is shown in the UI over the state in FObjectOverrideColumn
USTRUCT(meta = (DisplayName = "Component User Facing Override"))
struct FComponentUserFacingOverrideColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	EOverriddenState UserFacingOverriddenState;
};

// Dirties an entity row whose aggregated FEntityUserFacingOverrideColumn needs recomputing because a descendant
// changed. Set by the sync-propagation observer + user-facing override processors in EntitySyncQueries.cpp.
USTRUCT(meta = (DisplayName = "Entity Override Aggregate Dirty"))
struct FEntityOverrideAggregateDirtyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Column on rows representing a component defined in an entity's prefab but explicitly removed on the instanced entity.
USTRUCT(meta = (DisplayName = "Prefab Removed Component Class"))
struct FPrefabRemovedComponentColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<UClass> RemovedComponentClass;
};

// Column on rows representing an entity defined in a prefab but explicitly removed on the instanced prefab.
USTRUCT(meta = (DisplayName = "Prefab Removed Entity"))
struct FPrefabRemovedEntityColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<verse::entity> ArchetypeEntity;
};
