// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"

#include "PCGMeshSelectorWeightedByCategoryStruct.generated.h"

class UPCGBasePointData;
class UPCGMeshSpawnerSettingsBase;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;

/** The weighted entries that apply to one value of the category attribute. */
USTRUCT(BlueprintType)
struct FPCGWeightedByCategoryStructEntryList
{
	GENERATED_BODY()

	FPCGWeightedByCategoryStructEntryList() = default;

	/** Value of the category attribute this list applies to. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	FString CategoryEntry;

	/** Whether points whose category matches no list fall back to this one. Only the first default is used. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool IsDefault = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (TitleProperty = "DisplayName"))
	TArray<FPCGMeshSelectorWeightedStructEntry> WeightedMeshEntries;
};

/** Spawns a weighted random descriptor per point, from the entry list matching the point's category attribute. */
USTRUCT(BlueprintType, DisplayName = "Weighted By Category")
struct FPCGMeshSelectorWeightedByCategoryStruct : public FPCGMeshSelectorStructBase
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

	/** Attribute holding the category of each point. Must be a String attribute. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FName CategoryAttribute;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	TArray<FPCGWeightedByCategoryStructEntryList> Entries;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	/** Attributes holding per-point material overrides, in slot order. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;
};
