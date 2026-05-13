// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"

#include "USDPregenSettings.generated.h"

UCLASS(BlueprintType, config = USDPregen, defaultconfig, meta = (DisplayName = "USD Pregen"))
class USDPREGENINTERCHANGE_API UUSDPregenSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UUSDPregenSettings();

	/** Content directory where USD Pregen imports will place assets. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, config, Category = "USD Pregen", meta = (ContentDir))
	FDirectoryPath ImportContentPath;

	/**
	 * Pipeline stack used for USD Pregen scene imports via Interchange.
	 * These pipelines override the default Interchange pipeline stack when importing through the Pregen button.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, config, Category = "USD Pregen", meta = (AllowedClasses = "/Script/InterchangeCore.InterchangePipelineBase, /Script/InterchangeEngine.InterchangeBlueprintPipelineBase, /Script/InterchangeEngine.InterchangePythonPipelineAsset"))
	TArray<FSoftObjectPath> Pipelines;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
