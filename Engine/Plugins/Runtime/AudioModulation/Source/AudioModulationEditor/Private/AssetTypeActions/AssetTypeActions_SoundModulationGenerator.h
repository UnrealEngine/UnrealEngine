// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AssetTypeActions/AssetTypeActions_AudioDiffable.h"
#include "AudioModulationStyle.h"
#include "CoreMinimal.h"

class FAssetTypeActions_SoundModulationGenerator : public FAssetTypeActions_AudioDiffable
{
public:
	// IAssetTypeActions Implementation
	virtual FText GetName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_SoundModulationGenerator", "Modulation Generator"); }
	virtual FColor GetTypeColor() const override { return UAudioModulationStyle::GetModulationGeneratorColor(); }
	virtual const TArray<FText>& GetSubMenus() const override;
	virtual UClass* GetSupportedClass() const override;
	virtual uint32 GetCategories() override { return EAssetTypeCategories::Sounds; }
};
