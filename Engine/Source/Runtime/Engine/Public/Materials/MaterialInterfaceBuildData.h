// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Guid.h"
#include "UObject/SoftObjectPath.h"

#include "MaterialInterfaceBuildData.generated.h"

class UAssetImportData;
class UThumbnailInfo;

#if WITH_EDITORONLY_DATA

/**
 * Editor-only build, authoring, and thumbnail/preview metadata for UMaterialInterface.
 */
UPARTIAL(UMaterialInterface)
struct FMaterialInterfaceBuildData
{
	GENERATED_BODY()

	FMaterialInterfaceBuildData()
		: bTextureStreamingDataSorted(false)
		, TextureStreamingDataVersion(0)
	{
	}

	/** Because of redirector, the texture names need to be resorted at each load in case they changed. */
	UPROPERTY(transient)
	bool bTextureStreamingDataSorted;

	UPROPERTY()
	int32 TextureStreamingDataVersion;

	/** List of all used but missing texture indices in TextureStreamingData. Used for visualization / debugging only. */
	UPROPERTY(transient)
	TArray<FMaterialTextureInfo> TextureStreamingDataMissingEntries;

	/** The mesh used by the material editor to preview the material. */
	UPROPERTY(EditAnywhere, Category=Previewing, meta=(AllowedClasses="/Script/Engine.StaticMesh,/Script/Engine.SkeletalMesh", ExactClass="true"))
	FSoftObjectPath PreviewMesh;

	/** Information for thumbnail rendering */
	UPROPERTY(VisibleAnywhere, Instanced, Category = Thumbnail)
	TObjectPtr<class UThumbnailInfo> ThumbnailInfo;

	UPROPERTY()
	TMap<FString, bool> LayerParameterExpansion;

	UPROPERTY()
	TMap<FString, bool> ParameterOverviewExpansion;

	/** Importing data and options used for this material */
	UPROPERTY(EditAnywhere, Instanced, Category = ImportSettings)
	TObjectPtr<class UAssetImportData> AssetImportData;

	/** Unique ID for this material, used for caching during distributed lighting */
	UPROPERTY()
	FGuid LightingGuid;
};

#endif // WITH_EDITORONLY_DATA
