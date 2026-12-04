// Copyright Epic Games, Inc. All Rights Reserved.

#include "SparseVolumeTexture/SparseVolumeTextureImportData.h"

#include "EditorFramework/AssetImportData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SparseVolumeTextureImportData)

#if WITH_EDITORONLY_DATA

void FSparseVolumeTextureImportData::PostInitProperties()
{
	if (!GetOwner().HasAnyFlags(RF_ClassDefaultObject))
	{
		AssetImportData = NewObject<UAssetImportData>(&GetOwner(), "AssetImportData");
	}
}

#endif // WITH_EDITORONLY_DATA
