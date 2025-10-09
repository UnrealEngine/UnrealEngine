// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetTypeActions/AssetTypeActions_AudioDiffable.h"
#include "AudioModulationStyle.h"
#include "CoreMinimal.h"

class FAssetTypeActions_SoundModulationPatch : public FAssetTypeActions_AudioDiffable
{
public:
	// IAssetTypeActions Implementation
	virtual FText GetName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_SoundModulationPatch", "Parameter Patch"); }
	virtual FColor GetTypeColor() const override { return UAudioModulationStyle::GetPatchColor(); }
	virtual const TArray<FText>& GetSubMenus() const override;
	virtual UClass* GetSupportedClass() const override;
	virtual uint32 GetCategories() override { return EAssetTypeCategories::Sounds; }

	virtual void OpenAssetEditor(const TArray<UObject*>& InObjects, TSharedPtr<IToolkitHost> ToolkitHost) override;
};
