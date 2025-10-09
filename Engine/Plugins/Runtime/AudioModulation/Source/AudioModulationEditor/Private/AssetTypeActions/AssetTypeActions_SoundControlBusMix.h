// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetTypeActions/AssetTypeActions_AudioDiffable.h"
#include "AudioModulationStyle.h"
#include "CoreMinimal.h"

class FAssetTypeActions_SoundControlBusMix : public FAssetTypeActions_AudioDiffable
{
public:
	// IAssetTypeActions Implementation
	virtual FText GetName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_SoundControlBusMix", "Control Bus Mix"); }
	virtual FColor GetTypeColor() const override { return UAudioModulationStyle::GetControlBusMixColor(); }
	virtual const TArray<FText>& GetSubMenus() const override;
	virtual UClass* GetSupportedClass() const override;
	virtual uint32 GetCategories() override { return EAssetTypeCategories::Sounds; }
};
