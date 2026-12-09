// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionMaterialCacheCommon.h"
#include "Materials/MaterialInterface.h"
#include "MaterialCachedData.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"

bool UE::MeshPartition::IsMaterialCacheEnabled(UWorld* World)
{
	EShaderPlatform ShaderPlatform;
	if (World)
	{
		ShaderPlatform = World->GetShaderPlatform();
	}
	else
	{
		ShaderPlatform = GetMaxShaderPlatformChecked();
	}
	
	return IsMaterialCacheEnabled(ShaderPlatform);
}

void UE::MeshPartition::UpdateMaterialCacheTextures(
	USceneComponent* Owner,
	UMaterialInterface* Material,
	const FIntPoint& TileCount,
	float WorldUnitsPerUV,
	TArray<TObjectPtr<UMaterialCacheVirtualTexture>>& Textures,
	UMaterialCacheField* Field
)
{
	// Release old textures
	for (TObjectPtr<UMaterialCacheVirtualTexture> VirtualTexture : Textures)
	{
		VirtualTexture->Unregister();
		VirtualTexture->ReleaseResource();
	}
	
	Textures.Empty();
	
	// Base the texture set on the tags used in the material
	const FMaterialCachedExpressionData& ExpressionData = Material->GetCachedExpressionData();

	// Create a texture per used tag
	for (TObjectPtr<UObject> TagObj : ExpressionData.MaterialCacheTags)
	{
		UMaterialCacheVirtualTextureTag* Tag = Cast<UMaterialCacheVirtualTextureTag>(TagObj.Get());
		UMaterialCacheVirtualTexture* VirtualTexture = NewObject<UMaterialCacheVirtualTexture>(Owner->GetOuter());
		VirtualTexture->OwningComponent = Owner;
		VirtualTexture->Tag = Tag;
		VirtualTexture->TileCount = TileCount;
		VirtualTexture->WorldUnitsPerUV = WorldUnitsPerUV;
		VirtualTexture->Field = Field;
		
		// Combined shading pass, as a single material is shared across all primitives
		VirtualTexture->bSharedShading = true;
		
		VirtualTexture->UpdateResource();
		Textures.Add(VirtualTexture);
	}
}
