// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	uint32 UninitializedPropertyCount = 0;

	// Objects the component owns, reached through editable properties, with a required field that isn't set and can't be edited
	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	uint32 IncompleteValueCount = 0;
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

	TWeakObjectPtr<const UClass> Prefab;

	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	ECorePrefabType Type;
};

// Override state of entity and component rows as presented: the engine state minus placement and non-instance
// noise. An absent column means NoOverrides.
USTRUCT(meta = (DisplayName = "User Facing Override"))
struct FUserFacingOverrideColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// SubObjectsHasOverrides: only a descendant entity has overrides. Any other value is the object's own state.
	EOverriddenState UserFacingOverriddenState = EOverriddenState::NoOverrides;
	// A removed child has no row to carry a badge, so the descendant badge stays up even while the row is expanded.
	bool bHasRemovedChild = false;
};

// Dirties an entity row whose IDO status alerts (placeholders, loose properties) need re-evaluating because a
// descendant changed. Set by the IDO status sync queries in EntitySyncQueries.cpp.
USTRUCT(meta = (DisplayName = "Entity IDO Status Dirty"))
struct FEntityIDOStatusDirtyTag final : public FEditorDataStorageTag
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

// Tag on rows representing an entity defined in a prefab but explicitly removed on the instanced prefab.
USTRUCT(meta = (DisplayName = "Prefab Removed Entity"))
struct FPrefabRemovedEntityTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Tag on the transient entity that wraps a prefab's archetype while the prefab is edited in place.
USTRUCT(meta = (DisplayName = "Prefab Edit-In-Place Wrapper"))
struct FEntityPrefabEditInPlaceWrapperTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// An entity's archetype (the prefab CDO child it was instantiated from). Useful since GetArchetype() resolves from the object's
// outer + name, which deletion trashes, so this stored copy is the reliable source during transactions like Undo/Redo.
USTRUCT(meta = (DisplayName = "Archetype"))
struct FEntityArchetypeColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<verse::entity> Archetype;
};
