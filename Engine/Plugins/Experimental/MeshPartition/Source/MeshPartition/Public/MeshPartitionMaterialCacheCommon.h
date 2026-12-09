// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"

class UMaterialCacheField;
class UMaterialCacheVirtualTexture;
class UMaterialInterface;
class USceneComponent;
class UWorld;

namespace UE::MeshPartition
{
	MESHPARTITION_API bool IsMaterialCacheEnabled(UWorld* World);

	MESHPARTITION_API void UpdateMaterialCacheTextures(
		USceneComponent* Owner,
		UMaterialInterface* Material,
		const FIntPoint& TileCount,
		float WorldUnitsPerUV,
		TArray<TObjectPtr<UMaterialCacheVirtualTexture>>& Textures,
		UMaterialCacheField* Field = nullptr
	);
}
