// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SparseVolumeTexture/SparseVolumeTexture.h"

#include "SparseVolumeTextureImportData.generated.h"

#define UE_API ENGINE_API

#if WITH_EDITORONLY_DATA

/** Engine part of UStreamableSparseVolumeTexture: where the texture was imported from. */
UPARTIAL(UStreamableSparseVolumeTexture)
struct FSparseVolumeTextureImportData
{
	GENERATED_BODY()

	UE_API void PostInitProperties();

	UPROPERTY(VisibleAnywhere, Instanced, Category=ImportSettings)
	TObjectPtr<class UAssetImportData> AssetImportData;
};

#endif // WITH_EDITORONLY_DATA

#undef UE_API
