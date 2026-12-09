// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCrc.h"
#include "PCGElement.h"
#include "Elements/PCGMeshSpawnerContextBase.h"

class AActor;
class UClass;
class UPCGManagedInstancedMeshComponent;
class UPCGMeshSpawnerSettingsBase;
struct FPCGTaggedData;

/** Shared behavior for mesh spawner elements. */
class FPCGMeshSpawnerElementBase : public IPCGElement
{
public:
	// ~Begin IPCGElement interface
	PCG_API virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	PCG_API virtual FPCGContext* CreateContext() override;
	PCG_API virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	PCG_API virtual bool ExecuteInternal(FPCGContext* Context) const override;
	PCG_API virtual void AbortInternal(FPCGContext* Context) const override;
	PCG_API virtual EPCGDataOverridePhase GetDataOverridePhase() const override;
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }
	// ~End IPCGElement interface

	/** Actor the spawned components attach to: the target actor of the settings when they have one, otherwise the execution target. */
	PCG_API virtual AActor* GetTargetActor(FPCGMeshSpawnerContextBase* Context) const;

	/**
	 * Entity the selected instances go under, for an element that generates entities instead of spawning instanced mesh
	 * components on a target actor. An input that has a target entity is prepared whether or not it has a target actor.
	 */
	virtual UObject* GetTargetEntity(FPCGMeshSpawnerContextBase* Context) const { return nullptr; }

	/** Populates components, or loads the mesh for output bounds when the input's resources are reused. */
	PCG_API void SpawnMeshInstances(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData* InPackedCustomData) const;

	/** Gives the output points spawning the descriptor's mesh that mesh's bounds, when the settings ask for it. Does nothing until the mesh is loaded. */
	PCG_API void ApplyMeshBoundsToOutputPoints(FPCGMeshSpawnerContextBase* Context, const FPCGMeshDescriptorWrapperBase& DescriptorWrapper) const;

	/** Does the same for every mesh selected in this execution, once per mesh. */
	PCG_API void ApplyMeshBoundsToOutputPoints(FPCGMeshSpawnerContextBase* Context) const;

private:
	/** Rejects unsupported component descriptors before any assets are loaded. */
	bool IsDescriptorValid(FPCGMeshSpawnerContextBase* Context, const FPCGMeshInstanceList& InstanceList) const;

	/** Appends instances after the shared execution has recorded the resource for reuse and cancellation. */
	void AddMeshInstances(FPCGMeshSpawnerContextBase* Context, UPCGManagedInstancedMeshComponent* ManagedResource, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData& PackedCustomData) const;

	/** Selects the component builder from the descriptor without appending instances. */
	UPCGManagedInstancedMeshComponent* GetOrCreateManagedComponent(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData& PackedCustomData) const;

	/** Applies shared spawn parameters to a builder whose descriptor has already been assigned. */
	template<typename TBuilderParams>
	void InitializeComponentBuilderParams(FPCGMeshSpawnerContextBase* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData& PackedCustomData, TBuilderParams& OutParams) const;

	/** Scatters point sequence indices into the selected instance lists before custom data packing. */
	void ExtractAnimationSequenceIndices(FPCGMeshSpawnerContextBase* Context) const;

	/** Managed resource type corresponding to the settings descriptor, or nullptr for descriptors that are not spawned as instanced mesh components. */
	UClass* GetManagedResourceClass(const UPCGMeshSpawnerSettingsBase* Settings) const;

	/** Computes execution identity and attempts whole-execution reuse once. */
	void PrepareResourceReuse(FPCGMeshSpawnerContextBase* Context) const;

	/** Computes input identity, including the primitive table, and attempts per-input reuse. */
	FPCGCrc PrepareInputResourceReuse(FPCGMeshSpawnerContextBase* Context, const FPCGTaggedData& Input, const FPCGTaggedData* PrimitiveTableInput = nullptr) const;

	/** Records a resource before appending instances, invalidating reuse when groups are merged. */
	void TrackResource(FPCGMeshSpawnerContextBase* Context, UPCGManagedInstancedMeshComponent* ManagedResource, const FPCGCrc& DataCrc) const;

	/** Makes complete resource groups eligible for the next execution. */
	void FinalizeResourceReuse(FPCGMeshSpawnerContextBase* Context) const;

	/** Releases partially populated resources after cancellation. */
	void ReleaseTouchedResources(FPCGMeshSpawnerContextBase* Context) const;
};
