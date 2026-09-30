// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCrc.h"
#include "PCGElement.h"

class UClass;
class UPCGManagedInstancedMeshComponent;
struct FPCGMeshSpawnerContextBase;
struct FPCGTaggedData;

/** Shared behavior for mesh spawner elements. */
class FPCGMeshSpawnerElementBase : public IPCGElement
{
protected:
	/** Managed resource type owned by this spawner. */
	virtual UClass* GetManagedResourceClass() const = 0;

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
