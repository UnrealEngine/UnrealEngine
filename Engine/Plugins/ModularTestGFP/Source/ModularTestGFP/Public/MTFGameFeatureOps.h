// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "E2E/MTFOpRegistry.h"

#include "MTFGameFeatureOps.generated.h"

USTRUCT(BlueprintType)
struct FMTFGameFeaturePluginInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MTF|GameFeatures")
	FString PluginName;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|GameFeatures")
	FString PluginURL;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|GameFeatures")
	FName StateName;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|GameFeatures")
	bool bLoadedAsBuiltIn = false;
};

USTRUCT(BlueprintType)
struct FMTFListGameFeaturesResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MTF|GameFeatures")
	TArray<FMTFGameFeaturePluginInfo> Plugins;
};

UCLASS(MinimalAPI)
class UMTFGameFeatureServerOps : public UMTFServerOpHandler
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "MTF|GameFeatures")
	MODULARTESTGFP_API FMTFListGameFeaturesResult ListGameFeatures();

private:
	MODULARTESTGFP_API FMTFListGameFeaturesResult ListGameFeatures_Impl();
};

UCLASS(MinimalAPI)
class UMTFGameFeatureClientOps : public UMTFClientOpHandler
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "MTF|GameFeatures")
	MODULARTESTGFP_API FMTFListGameFeaturesResult ListGameFeatures();

private:
	MODULARTESTGFP_API FMTFListGameFeaturesResult ListGameFeatures_Impl();
};
