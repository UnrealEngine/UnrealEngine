// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** Meshes to pick from. Each point picks one of them, all equally likely. If the list is empty, pick up the one from the descriptor. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (GetAllowedClasses = "GetAllowedMeshClasses", GetAssetFilter = "ShouldFilterMeshAsset"))
	TArray<FSoftObjectPath> Meshes;

	/** Descriptor every spawned instance starts from. If there is any mesh in the Meshes list, it will replace the one this descriptor holds. */
	UPROPERTY(EditAnywhere, Category = MeshSelector, meta = (HideStructType))
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> TemplateDescriptor;
};
