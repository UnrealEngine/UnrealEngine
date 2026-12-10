// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintTextureData.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Texture.h"
#include "ImageCore.h"
#include "UObject/UObjectIterator.h"
#include "VT/MeshPaintVirtualTexture.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MeshPaintingCore
{
	bool CreateComponentMeshPaintTexture(UStaticMeshComponent* InStaticMeshComponent)
	{
		if (InStaticMeshComponent == nullptr || InStaticMeshComponent->GetMeshPaintTexture() != nullptr || !InStaticMeshComponent->CanMeshPaintTextureColors())
		{
			return false;
		}

		InStaticMeshComponent->Modify();

		const uint32 TextureSize = InStaticMeshComponent->GetMeshPaintTextureResolution();
		const uint32 TextureNumMips = FMath::FloorLog2(TextureSize) + 1;

		UMeshPaintVirtualTexture* NewTexture = NewObject<UMeshPaintVirtualTexture>(InStaticMeshComponent);
		NewTexture->GetPartial<FTextureBuildData>().Source.Init(TextureSize, TextureSize, 1, TextureNumMips, TSF_BGRA8);
		NewTexture->UpdateResource();

		InStaticMeshComponent->SetMeshPaintTexture(NewTexture);
		return true;
	}

	void CreateComponentMeshPaintTexture(UStaticMeshComponent& InOutComponent, FImageView const& InImage)
	{
		InOutComponent.Modify();

		UMeshPaintVirtualTexture* NewTexture = NewObject<UMeshPaintVirtualTexture>(&InOutComponent);
		NewTexture->GetPartial<FTextureBuildData>().Source.Init(InImage);
		NewTexture->UpdateResource();

		InOutComponent.SetMeshPaintTexture(NewTexture);
	}

	void RemoveComponentMeshPaintTexture(UStaticMeshComponent& InOutComponent)
	{
		// Remove happens in two steps. First the component texture, then the asset reference.
		if (InOutComponent.MeshPaintTexture != nullptr)
		{
			InOutComponent.Modify();
			InOutComponent.SetMeshPaintTexture(nullptr);
		}
		else if (InOutComponent.MeshPaintTextureAsset != nullptr)
		{
			InOutComponent.Modify();
			InOutComponent.SetMeshPaintTextureAsset(nullptr);
		}
	}

	uint32 GetMeshPaintTextureResourceSize(UMeshComponent const& InComponent)
	{
		UTexture* Texture = InComponent.GetMeshPaintTexture();
		// Check that the texture has finished compilation before reading platform data.
		if (Texture == nullptr || Texture->IsDefaultTexture())
		{
			return 0;
		}

		FTexturePlatformData** PlatformDataPtr = Texture->GetRunningPlatformData();
		if (PlatformDataPtr != nullptr && *PlatformDataPtr != nullptr)
		{
			return (*PlatformDataPtr)->GetPayloadSize(0);
		}
		return 0;
	}

	int32 GetMeshPaintTextureAssetUsageCount(UTexture const& InTexture)
	{
		int32 UsageCount = 0;
		for (TObjectIterator<UMeshComponent> It; It; ++It)
		{
			if (It->GetMeshPaintTexture() == &InTexture)
			{
				++UsageCount;
			}
		}
		return UsageCount;
	}

	bool CanFixTextureColors(TConstArrayView<UMeshComponent*> InComponents)
	{
		for (UMeshComponent* Component : InComponents)
		{
			UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Component);
			if (StaticMeshComponent == nullptr || !StaticMeshComponent->CanMeshPaintTextureColors())
			{
				continue;
			}

			if (UTexture* Texture = StaticMeshComponent->GetMeshPaintTexture())
			{
				if (StaticMeshComponent->GetMeshPaintTextureResolution() != Texture->GetPartial<FTextureBuildData>().Source.GetSizeX())
				{
					return true;
				}
			}
		}
		return false;
	}

	void FixTextureColors(TConstArrayView<UMeshComponent*> InComponents)
	{
		for (UMeshComponent* Component : InComponents)
		{
			UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Component);
			UTexture* Texture = (StaticMeshComponent != nullptr) ? StaticMeshComponent->GetMeshPaintTexture() : nullptr;
			if (Texture == nullptr)
			{
				continue;
			}

			const int32 TextureResolution = StaticMeshComponent->GetMeshPaintTextureResolution();
			if (TextureResolution == Texture->GetPartial<FTextureBuildData>().Source.GetSizeX())
			{
				continue;
			}

			FImage Image;
			if (Texture->GetPartial<FTextureBuildData>().Source.GetMipImage(Image, 0))
			{
				FImage ResizedImage(TextureResolution, TextureResolution, Image.NumSlices, Image.Format, Image.GammaSpace);
				FImageCore::ResizeImage(Image, ResizedImage);

				Texture->Modify();
				Texture->GetPartial<FTextureBuildData>().Source.Init(ResizedImage);
				Texture->PostEditChange();
			}
		}
	}
}
