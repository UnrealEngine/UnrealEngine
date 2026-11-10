// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "VerseAssetsConfig.generated.h"

USTRUCT()
struct FVerseAssetParameterConfig
{
	GENERATED_BODY()

	UPROPERTY()
	FString ParameterType;

	UPROPERTY()
	uint32 PublicVersion = UINT32_MAX;
};

USTRUCT()
struct FVerseAssetConfig
{
	GENERATED_BODY()

	bool IsAssetAvailableAtUploadedFNVersion(uint32 InVerseUploadedAtFNVersion) const { return InVerseUploadedAtFNVersion == UINT32_MAX || InVerseUploadedAtFNVersion >= PublicVersion; }
	bool IsParameterizedAssetAvailableAtUploadedFNVersion(uint32 InVerseUploadedAtFNVersion) const { return InVerseUploadedAtFNVersion == UINT32_MAX || InVerseUploadedAtFNVersion >= ParameterizedVersion; }
	SOLARIS_API bool IsParameterAvailableAtUploadedFNVersion(const FString& ParameterType, uint32 InVerseUploadedAtFNVersion) const;

	UPROPERTY()
	FString AssetType;

	UPROPERTY()
	uint32 PublicVersion = UINT32_MAX;

	UPROPERTY()
	uint32 ParameterizedVersion = UINT32_MAX;

	UPROPERTY()
	uint32 MinUploadedAtFNVersion = 0;

	UPROPERTY()
	TArray<FVerseAssetParameterConfig> ParameterConfigs;
};

UCLASS(MinimalAPI, Config = VerseEngine)
class UVerseAssetsConfig : public UObject
{
public:
	GENERATED_BODY()

	virtual void PostInitProperties() override;

	const TArray<FVerseAssetConfig>& GetAssetConfigList() const { return AssetConfigs; }
	const FVerseAssetConfig* GetAssetConfig(const FString& AssetType) const
	{
		return GetAssetConfigList().FindByPredicate([AssetType](const FVerseAssetConfig& Config) { return Config.AssetType == AssetType; });
	}

private:

	UPROPERTY(Config)
	TArray<FVerseAssetConfig> AssetConfigs;
};
