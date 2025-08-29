// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "MegaPlant.h"
#include "MegaPlantLink.generated.h"

UCLASS(MinimalAPI)
class UMegaPlantLink : public UAssetUserData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = Settings)
	TObjectPtr<UMegaPlant> Source;
};
