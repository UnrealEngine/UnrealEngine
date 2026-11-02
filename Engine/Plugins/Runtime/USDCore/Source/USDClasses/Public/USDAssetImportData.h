// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorFramework/AssetImportData.h"

#include "USDAssetUserData.h"

#include "USDAssetImportData.generated.h"

UCLASS(MinimalAPI)
class UUsdAssetImportData : public UAssetImportData
{
	GENERATED_BODY()

public:
#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(all, "Use USD AssetUserData instead of AssetImportData for USD-specific info")
	UPROPERTY()
	FString PrimPath_DEPRECATED;
#endif // WITH_EDITORONLY_DATA

	// Likely a UUSDStageImportOptions, but we don't declare it here
	// to prevent an unnecessary module dependency on USDStageImporter
	UPROPERTY()
	TObjectPtr<class UObject> ImportOptions;
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
UCLASS(MinimalAPI)
class UE_DEPRECATED(all, "Use USD AssetUserData instead of AssetImportData for USD-specific info") UUsdAnimSequenceAssetImportData
	: public UUsdAssetImportData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	float LayerStartOffsetSeconds = 0.0f;
};

UCLASS(MinimalAPI)
class UE_DEPRECATED(all, "Use USD AssetUserData instead of AssetImportData for USD-specific info") UUsdMeshAssetImportData
	: public UUsdAssetImportData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<int32, FUsdPrimPathList> MaterialSlotToPrimPaths;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
