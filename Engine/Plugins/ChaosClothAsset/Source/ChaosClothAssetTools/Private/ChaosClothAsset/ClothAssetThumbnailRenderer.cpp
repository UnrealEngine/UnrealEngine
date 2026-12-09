// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ClothAssetThumbnailRenderer.h"

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothComponent.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetThumbnailRenderer)

namespace UE::Chaos::ClothAsset::Private
{
	static TAutoConsoleVariable<bool> CVarThumbnailEnable(TEXT("p.ChaosClothAsset.Thumbnail.Enable"), true, TEXT("Enable Cloth Asset and Outfit Asset thumbnail generation.\n Default: True."));
}

bool UChaosClothAssetThumbnailRenderer_Internal::CanVisualizeAsset(UObject* Object)
{
	return
		UE::Chaos::ClothAsset::Private::CVarThumbnailEnable.GetValueOnAnyThread() &&
		Cast<UChaosClothAssetBase>(Object) != nullptr;
}

TSubclassOf<USkinnedMeshComponent> UChaosClothAssetThumbnailRenderer_Internal::GetPreviewComponentClass() const
{
	return UChaosClothComponent::StaticClass();
}
