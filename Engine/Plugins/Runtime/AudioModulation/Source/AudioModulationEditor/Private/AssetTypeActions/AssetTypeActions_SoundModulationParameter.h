// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AssetTypeActions/AssetTypeActions_AudioDiffable.h"
#include "AudioModulationStyle.h"
#include "CoreMinimal.h"


class FAssetTypeActions_SoundModulationParameter : public FAssetTypeActions_AudioDiffable
{
public:
	// IAssetTypeActions Implementation
	virtual FText GetName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_SoundModulationParameter", "Modulation Parameter"); }
	virtual FColor GetTypeColor() const override { return UAudioModulationStyle::GetParameterColor(); }
	virtual UClass* GetSupportedClass() const override;
	virtual uint32 GetCategories() override { return EAssetTypeCategories::Sounds; }

	virtual const TArray<FText>& GetSubMenus() const override;
};
