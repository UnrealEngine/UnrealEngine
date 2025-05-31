// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetTypeCategories.h"
#include "AssetTypeActions_Base.h"

#define UE_API COMPUTEFRAMEWORKEDITOR_API

class FAssetTypeActions_ComputeKernelFromText : public FAssetTypeActions_Base
{
public:
	UE_API FAssetTypeActions_ComputeKernelFromText(EAssetTypeCategories::Type InAssetCategoryBit = EAssetTypeCategories::Animation);

protected:
	//~ Begin FAssetTypeActions_Base Interface.
	UE_API FText GetName() const override;
	UE_API FColor GetTypeColor() const override;
	UE_API UClass* GetSupportedClass() const override;
	UE_API uint32 GetCategories() override;
	UE_API const TArray<FText>& GetSubMenus() const override;
	//~ End FAssetTypeActions_Base Interface.

private:
	EAssetTypeCategories::Type AssetCategoryBit;
};

#undef UE_API
