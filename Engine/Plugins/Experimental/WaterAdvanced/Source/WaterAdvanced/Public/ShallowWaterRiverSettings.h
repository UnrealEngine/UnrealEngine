// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Materials/MaterialParameterCollection.h"
#include "ShallowWaterRiverSettings.generated.h"

UCLASS(config = Engine, defaultconfig, meta=(DisplayName="Water Advanced"))
class WATERADVANCED_API UShallowWaterRiverSettings : public UDeveloperSettings
{
	GENERATED_BODY()
	UShallowWaterRiverSettings();
	
public:
	virtual FName GetCategoryName() const override;	

	UPROPERTY(Config, BlueprintReadOnly, EditAnywhere, Category = "Shallow Water River")
	bool UseFFTPatch = true;
};
