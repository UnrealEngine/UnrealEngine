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

	UPROPERTY(Config, EditAnywhere, Category = "Workers")
	FString ServerWorkerExtraArgs;

	/** Added to every client worker; unlike suite client args, prewarmed clients stay claimable */
	UPROPERTY(Config, EditAnywhere, Category = "Workers")
	FString ClientWorkerExtraArgs;

	/** Added before ServerWorkerExtraArgs, so a launcher's -ini override can add args without replacing the project's */
	UPROPERTY(Config, EditAnywhere, Category = "Workers")
	FString AdditionalServerWorkerExtraArgs;

	/** Added before ClientWorkerExtraArgs, so a launcher's -ini override can add args without replacing the project's */
	UPROPERTY(Config, EditAnywhere, Category = "Workers")
	FString AdditionalClientWorkerExtraArgs;

	virtual FName GetCategoryName() const override { return FName("Game"); }
};
