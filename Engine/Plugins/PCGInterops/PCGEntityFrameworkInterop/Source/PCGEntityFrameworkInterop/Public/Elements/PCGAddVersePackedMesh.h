// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Elements/PCGMeshSpawnerElementBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "PackedMesh.h"
#include "PCGCommon.h"
#include "UObject/SoftObjectPtr.h"
#include "PCGAddVersePackedMesh.generated.h"

/**
 * Mesh descriptor for the Spawn Packed Mesh Entities node.
 * Same as the static mesh descriptor, except Use Default Collision is on by default, so each mesh collides using the
 * settings from its own asset. The static mesh descriptor defaults to NoCollision, which would leave a packed mesh made
 * with default settings without any collision.
 */
USTRUCT(DisplayName = "Packed Mesh")
struct FPCGPackedMeshDescriptorWrapper : public FPCGStaticMeshDescriptorWrapper
{
	GENERATED_BODY()

	FPCGPackedMeshDescriptorWrapper()
	{
		Descriptor.bUseDefaultCollision = true;
	}
};

/**
 * Bakes the input points into one packed mesh: a single child entity, centered on the points' bounds, with a
 * transform_component and a mesh_component holding the inlined packed mesh. The node does not split its output; a
 * partitioned PCG component gets one packed mesh per partition. Meshes, descriptors, material overrides and per-instance
 * custom data are selected the way the static mesh spawner selects them, and the input points are forwarded the way it
 * forwards them. Regenerate is cleanup followed by generate.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), hidecategories = (Animation), meta = (PrioritizeCategories = "Settings"))
class UPCGAddVersePackedMeshSettings : public UPCGMeshSpawnerSettingsBase
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif
	//~End UObject interface

	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName("AddEntityPackedMesh"); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGAddVersePackedMesh", "NodeTitle", "Spawn Packed Mesh Entities"); }
	// Packed meshes are baked on the CPU.
	virtual bool DisplayExecuteOnGPUSetting() const override { return false; }
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif

	// Explicit: entity spawner, so it must not pick up the actor bit the mesh spawners declare.
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesEntities; }

protected:
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

	//~Begin UPCGMeshSpawnerSettingsBase interface
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const override { return FPCGPackedMeshDescriptorWrapper::StaticStruct(); }
	//~End UPCGMeshSpawnerSettingsBase interface

public:
	/** Entity the packed mesh entity is added under; otherwise the execution target entity, otherwise the level entity. Has to resolve to a loaded entity when set. */
	UPROPERTY(BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<UObject> RootEntity;

	/** Mutes warnings for instances whose mesh is unset or fails to load. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	bool bMuteOnEmptyMesh = false;

	/** Passed to the builder. */
	UPROPERTY(EditAnywhere, Category = BuildSettings)
	FPackedMeshBuildSettings BuildSettings;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings, meta = (PCG_Overridable))
	bool bCollidable = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings, meta = (PCG_Overridable))
	bool bQueryable = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings, meta = (PCG_Overridable))
	bool bVisible = true;

	/** Runtime gate on the child mesh_component. Appearance stays at the component's class defaults so every batch descriptor wins. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bHiddenInGame = false;
};

/**
 * Selects, packs and loads its instances the way the mesh spawners do, then bakes them into a packed mesh instead of
 * spawning instanced mesh components.
 */
class FPCGAddVersePackedMeshElement : public FPCGMeshSpawnerElementBase
{
public:
	// Creates entities and components, so it must run on the game thread.
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	// The packed mesh goes under an entity, never on an actor; the execution target is not even an actor when the graph runs from an entity.
	virtual AActor* GetTargetActor(FPCGMeshSpawnerContextBase* Context) const override { return nullptr; }
	virtual UObject* GetTargetEntity(FPCGMeshSpawnerContextBase* Context) const override;
};
