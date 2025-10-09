// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetTypeActions/AssetTypeActions_AudioDiffable.h"

class UAudioSynesthesiaNRT;

/** FAssetTypeActions_AudioSynesthesiaNRT */
class FAssetTypeActions_AudioSynesthesiaNRT : public FAssetTypeActions_AudioDiffable
{
public:
	FAssetTypeActions_AudioSynesthesiaNRT(UAudioSynesthesiaNRT* InSynesthesia);

	//~ Begin FAssetTypeActions_Base
	virtual bool CanFilter() override;
	virtual FText GetName() const override;
	virtual FColor GetTypeColor() const override;
	virtual UClass* GetSupportedClass() const override;
	virtual uint32 GetCategories() override;
	virtual const TArray<FText>& GetSubMenus() const override;
	//~ End FAssetTypeActions_Base

private:
	UAudioSynesthesiaNRT* Synesthesia;
};
