// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"

#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSelectorSimpleStruct.generated.h"

class UPCGBasePointData;
class UPCGMeshSpawnerSettingsBase;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;

/** Spawns one of several meshes per point, chosen at random with equal probability, all sharing a single descriptor. */
USTRUCT(BlueprintType, DisplayName = "Simple")
struct FPCGMeshSelectorSimpleStruct : public FPCGMeshSelectorStructBase
{
	GENERATED_BODY()

	// ~Begin FPCGMeshSelectorStructBase interface
	PCG_API virtual bool SelectMeshInstances(
		FPCGMeshSpawnerContextBase& Context,
		const UPCGMeshSpawnerSettingsBase* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData) const override;

	PCG_API virtual void PostLoadFixup(UObject* Owner) override;

	PCG_API virtual void SetDescriptorTypes(const UScriptStruct* InWrapperStruct) override;
	// ~End FPCGMeshSelectorStructBase interface

	/** Meshes to pick from. Each point picks one of them, all equally likely. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (GetAllowedClasses = "GetAllowedMeshClasses"))
	TArray<FSoftObjectPath> Meshes;

	/** Descriptor every spawned instance starts from. The mesh picked from Meshes replaces the one it holds. */
	UPROPERTY(EditAnywhere, Category = MeshSelector, meta = (HideStructType))
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> TemplateDescriptor;
};
