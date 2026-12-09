// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"

#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSelectorWeightedStruct.generated.h"

class UPCGBasePointData;
class UPCGMeshSpawnerSettingsBase;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;

/** One candidate descriptor and its relative likelihood of being picked. */
USTRUCT(BlueprintType)
struct FPCGMeshSelectorWeightedStructEntry
{
	GENERATED_BODY()

	FPCGMeshSelectorWeightedStructEntry() = default;

	/** Descriptor spawned when this entry is picked. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (HideStructType))
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> Descriptor;

	/** Relative likelihood of this entry being picked. Entries at or below zero never spawn. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (ClampMin = "0"))
	int Weight = 1;

#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient, VisibleAnywhere, Category = Settings, meta = (EditCondition = "false", EditConditionHides))
	FName DisplayName = NAME_None;
#endif // WITH_EDITORONLY_DATA
};

/** Spawns one of several descriptors per point, chosen at random with the given relative weights. */
USTRUCT(BlueprintType, DisplayName = "Weighted")
struct FPCGMeshSelectorWeightedStruct : public FPCGMeshSelectorStructBase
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

#if WITH_EDITOR
	PCG_API virtual void RefreshDisplayNames() override;
#endif // WITH_EDITOR
	// ~End FPCGMeshSelectorStructBase interface

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (TitleProperty = "DisplayName"))
	TArray<FPCGMeshSelectorWeightedStructEntry> MeshEntries;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	/** Attributes holding per-point material overrides, in slot order. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;
};
