// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VT/MeshPaintVirtualTexture.h"
#include "AssetDefinition_Texture2D.h"

#include "AssetDefinition_MeshPaintVirtualTexture.generated.h"

UCLASS()
class UAssetDefinition_MeshPaintVirtualTexture : public UAssetDefinition_Texture2D
{
	GENERATED_BODY()

public:
	// UAssetDefinition Begin
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_MeshPaintVirtualTexture", "Mesh Paint Texture"); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return UMeshPaintVirtualTexture::StaticClass(); }
	virtual bool CanImport() const override { return false; }
	// UAssetDefinition End
};
