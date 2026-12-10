// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerElementBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "MeshSelectors/PCGMeshEntityDescriptor.h"
#include "Templates/SubclassOf.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "PCGSpawnStaticMeshEntities.generated.h"

class UPCGManagedSpawnedEntities;

namespace verse
{
	class entity;
	class mesh_component;
}

/**
 * Spawns one child entity per selected instance under the target entity, each with a transform_component and the
 * mesh_component class generated for its mesh.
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

	// Explicit: entity spawner, so it must not pick up the actor bit the mesh spawners declare.
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesEntities; }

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

/** Where the spawning of an execution is, so that it can go on in a later frame. */
USTRUCT()
struct FPCGSpawnStaticMeshEntitiesContext : public FPCGMeshSpawnerContextBase
{
	GENERATED_BODY()

	bool bSpawnStarted = false;
	TWeakObjectPtr<verse::entity> TargetEntity;
	FTransform ParentTransform;
	TObjectPtr<UPCGManagedSpawnedEntities> ManagedEntities;
	TMap<FSoftObjectPath, TSubclassOf<verse::mesh_component>> MeshComponentClasses;
	TSet<FString> ReportedIssues;

	/** The output points are recorded per mesh, and several instance lists can spawn the same mesh. */
	TSet<TSoftObjectPtr<UObject>> MeshesWithBoundsApplied;

	/** Index of the next instance to spawn in the instance list at CurrentDataIndex. */
	int32 CurrentInstanceIndex = 0;

protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;
};

/** Lets the mesh spawner base select and load the instances, then spawns one mesh entity per instance, over several frames if needed. */
class FPCGSpawnStaticMeshEntitiesElement : public FPCGMeshSpawnerElementBase
{
public:
	// Creates entities and components, so it must run on the game thread.
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual FPCGContext* CreateContext() override;
	virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual AActor* GetTargetActor(FPCGMeshSpawnerContextBase* Context) const override { return nullptr; }
	virtual UObject* GetTargetEntity(FPCGMeshSpawnerContextBase* Context) const override;
};
