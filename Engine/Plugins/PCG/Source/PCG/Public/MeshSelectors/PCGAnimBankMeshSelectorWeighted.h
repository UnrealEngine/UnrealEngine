// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"
#include "MeshSelectors/PCGAnimBankMeshDescriptor.h"

#include "PCGAnimBankMeshSelectorWeighted.generated.h"

namespace PCGAnimBankMeshSelectorWeighted
{
	// Returns variation matching the overrides & the reverse culling flag
	FPCGAnimBankMeshInstanceList& GetInstanceList(
		TArray<FPCGAnimBankMeshInstanceList>& InstanceLists,
		bool bUseMaterialOverrides,
		const TArray<TSoftObjectPtr<UMaterialInterface>>& InMaterialOverrides,
		bool bInIsLocalToWorldDeterminantNegative,
		const UPCGPointData* InPointData);
}

USTRUCT(BlueprintType)
struct PCG_API FPCGAnimBankMeshSelectorWeightedEntry
{
	GENERATED_BODY()

	FPCGAnimBankMeshSelectorWeightedEntry() = default;
	FPCGAnimBankMeshSelectorWeightedEntry(TSoftObjectPtr<USkinnedAsset> InMesh, const TArray<FSoftAnimBankItem>& InBankItems, int32 InWeight);

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGSoftAnimBankMeshComponentDescriptor Descriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (ClampMin = "0"))
	int Weight = 1;

#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient, VisibleAnywhere, Category = Settings)
	FName DisplayName = NAME_None;
#endif
};

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGAnimBankMeshSelectorWeighted : public UPCGAnimBankMeshSelectorBase 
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

	/** Refresh MeshEntries display names */
	PCG_API void RefreshDisplayNames();
#endif // WITH_EDITOR

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (TitleProperty = "DisplayName"))
	TArray<FPCGAnimBankMeshSelectorWeightedEntry> MeshEntries;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;
};
