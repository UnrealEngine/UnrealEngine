// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"
#include "PCGAnimBankMeshSelectorWeighted.h"

#include "PCGAnimBankMeshSelectorWeightedByCategory.generated.h"

USTRUCT(BlueprintType)
struct PCG_API FPCGAnimBankMeshWeightedByCategoryEntryList
{
	GENERATED_BODY()

	FPCGAnimBankMeshWeightedByCategoryEntryList() = default;

	FPCGAnimBankMeshWeightedByCategoryEntryList(const FString& InCategoryEntry, const TArray<FPCGAnimBankMeshSelectorWeightedEntry>& InWeightedMeshEntries)
	: CategoryEntry(InCategoryEntry)
	, WeightedMeshEntries(InWeightedMeshEntries)
	{
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	FString CategoryEntry;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool IsDefault = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (TitleProperty = "DisplayName"))
	TArray<FPCGAnimBankMeshSelectorWeightedEntry> WeightedMeshEntries;
};

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGAnimBankMeshSelectorWeightedByCategory : public UPCGAnimBankMeshSelectorBase 
{
	GENERATED_BODY()

public:
	virtual bool SelectInstances(
		FPCGAnimBankMeshSpawnerContext& Context,
		const UPCGAnimBankMeshSpawnerSettings* Settings,
		const UPCGPointData* InPointData,
		TArray<FPCGAnimBankMeshInstanceList>& OutMeshInstances,
		UPCGPointData* OutPointData) const override;

	// ~Begin UObject interface
	virtual void PostLoad() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual void PostEditImport() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	// ~End UObject interface

	// Refresh MeshEntries display names
	PCG_API void RefreshDisplayNames();
#endif // WITH_EDITOR

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FName CategoryAttribute;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	TArray<FPCGAnimBankMeshWeightedByCategoryEntryList> Entries;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;
};
