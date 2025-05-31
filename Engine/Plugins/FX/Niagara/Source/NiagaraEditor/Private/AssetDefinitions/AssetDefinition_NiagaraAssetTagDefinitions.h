// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetDefinitionDefault.h"
#include "NiagaraAssetTagDefinitions.h"
#include "AssetDefinition_NiagaraAssetTagDefinitions.generated.h"

#define UE_API NIAGARAEDITOR_API

UCLASS(MinimalAPI)
class UAssetDefinition_NiagaraAssetTagDefinitions : public UAssetDefinitionDefault
{
	GENERATED_BODY()

	UE_API UAssetDefinition_NiagaraAssetTagDefinitions();
	
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_NiagaraAssetTagDefinitions", "Niagara Asset Tag Definitions"); }
	virtual FLinearColor GetAssetColor() const override { return FLinearColor::White; }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return UNiagaraAssetTagDefinitions::StaticClass(); }
	UE_API virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
	UE_API virtual EAssetCommandResult PerformAssetDiff(const FAssetDiffArgs& DiffArgs) const override;
};

#undef UE_API
