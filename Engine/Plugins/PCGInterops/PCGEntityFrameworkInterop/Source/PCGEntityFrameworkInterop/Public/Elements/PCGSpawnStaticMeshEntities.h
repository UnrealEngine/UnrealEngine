// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerElementBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "MeshSelectors/PCGMeshEntityDescriptor.h"
#include "UObject/SoftObjectPtr.h"

#include "PCGSpawnStaticMeshEntities.generated.h"

/**
 * Spawns one child entity per selected instance under the target entity, each with a transform_component and the
 * mesh_component class generated for its mesh. Editor only.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), HideCategories = (Animation, InstanceDataPacker), meta = (PrioritizeCategories = "Settings"))
class UPCGSpawnStaticMeshEntitiesSettings : public UPCGMeshSpawnerSettingsBase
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
	virtual FName GetDefaultNodeName() const override { return FName("SpawnStaticMeshEntities"); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGSpawnStaticMeshEntitiesSettings", "NodeTitle", "Spawn Static Mesh Entities"); }
	virtual bool DisplayExecuteOnGPUSetting() const override { return false; }
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif

	// The mesh_component class of a mesh is only looked up in the editor.
	virtual bool IsEditorOnlySettings() const override { return true; }

	// Explicit: entity spawner, so it must not pick up the actor bit the mesh spawners declare.
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesEntities | EPCGNodeCapabilities::EditorOnly; }

protected:
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

	//~Begin UPCGMeshSpawnerSettingsBase interface
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const override { return FPCGMeshEntityDescriptorWrapper::StaticStruct(); }
	//~End UPCGMeshSpawnerSettingsBase interface

public:
	/** Entity the mesh entities are added under; otherwise the execution target entity. Never the level entity. Has to resolve to a loaded entity when set. */
	UPROPERTY(meta = (PCG_Overridable))
	TSoftObjectPtr<UObject> RootEntity; //@todo_pcg: Convert to TSoftObjectPtr<verse::entity> when possible.

	/** Mutes warnings for meshes that fail to load. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	bool bMuteOnEmptyStaticMesh = false;
};

/** Lets the mesh spawner base select and load the instances, then spawns one mesh entity per instance. */
class FPCGSpawnStaticMeshEntitiesElement : public FPCGMeshSpawnerElementBase
{
public:
	// Creates entities and components, so it must run on the game thread.
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual AActor* GetTargetActor(FPCGMeshSpawnerContextBase* Context) const override { return nullptr; }
	virtual UObject* GetTargetEntity(FPCGMeshSpawnerContextBase* Context) const override;
};
