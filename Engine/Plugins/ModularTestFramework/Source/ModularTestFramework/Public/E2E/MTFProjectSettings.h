// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPath.h"

#include "MTFProjectSettings.generated.h"

UCLASS(MinimalAPI, Config = Game, DefaultConfig, DisplayName = "Modular Test Framework")
class UModularTestFrameworkProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(Config, EditAnywhere, Category = "Defaults", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath DefaultMap;

	UPROPERTY(Config, EditAnywhere, Category = "Defaults", meta = (MetaClass = "/Script/Engine.GameModeBase"))
	FSoftClassPath DefaultGameMode;

	virtual FName GetCategoryName() const override { return FName("Game"); }
};
