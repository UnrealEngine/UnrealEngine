// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"

class UMaterialCacheVirtualTexture;
class UWorld;

namespace UE::MeshPartition
{
	MESHPARTITION_API bool IsMaterialCacheEnabled(UWorld* World);
	
	MESHPARTITION_API void UpdateMaterialCacheTextures(
		class USceneComponent* Owner,
		class UMaterialInterface* Material,
		const FIntPoint& TileCount,
		float WorldUnitsPerUV,
		TArray<TObjectPtr<UMaterialCacheVirtualTexture>>& Textures,
		class UMaterialCacheField* Field = nullptr
	);
}
