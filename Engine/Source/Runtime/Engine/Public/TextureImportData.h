// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Texture.h"

#include "TextureImportData.generated.h"

#define UE_API ENGINE_API

#if WITH_EDITORONLY_DATA

/** Engine part of UTexture: where the texture was imported from. */
UPARTIAL(UTexture)
struct FTextureImportData
{
	GENERATED_BODY()

	UE_API void PostInitProperties();
	UE_API void PostLoad();

	UPROPERTY()
	FString SourceFilePath_DEPRECATED;

	UPROPERTY(VisibleAnywhere, Instanced, Category=ImportSettings)
	TObjectPtr<class UAssetImportData> AssetImportData;
};

#endif // WITH_EDITORONLY_DATA

#undef UE_API
