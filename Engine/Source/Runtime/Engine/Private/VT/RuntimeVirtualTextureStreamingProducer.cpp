// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VT/RuntimeVirtualTextureStreamingProducer.h"

#include "VirtualTexturing.h"
#include "VT/UploadingVirtualTexture.h"
#include "VT/VirtualTexture.h"
#include "VT/VirtualTextureBuiltData.h"
#include "VT/VirtualTextureLevelRedirector.h"

namespace RuntimeVirtualTexture
{
	IVirtualTexture* CreateStreamingTextureProducer(
		UVirtualTexture2D* InStreamingTexture,
		FVTProducerDescription const& InOwnerProducerDesc,
		FVTProducerDescription& OutStreamingProducerDesc)
	{
		OutStreamingProducerDesc = InOwnerProducerDesc;

		if(InStreamingTexture != nullptr)
		{
			OutStreamingProducerDesc.Name = InStreamingTexture->GetFName();

			FTexturePlatformData* StreamingTextureData = InStreamingTexture->GetPlatformData();
			if(ensure(StreamingTextureData != nullptr))
			{
				FVirtualTextureBuiltData* VTData = StreamingTextureData->VTData;
				if(ensure(VTData != nullptr))
				{
					ensure(InOwnerProducerDesc.TileSize == VTData->TileSize);
					ensure(InOwnerProducerDesc.TileBorderSize == VTData->TileBorderSize);
					ensure(VTData->GetNumMips() > 0);

					// Note that streaming data may have mips added/removed during cook.
					const uint32 BlockWidthInTiles = VTData->GetWidthInTiles();
					const uint32 BlockHeightInTiles = VTData->GetHeightInTiles();
					const uint32 NumLevels = FMath::CeilLogTwo(FMath::Max(BlockWidthInTiles, BlockHeightInTiles));
					const uint32 NumOwnerLevels = FMath::CeilLogTwo(FMath::Max(InOwnerProducerDesc.BlockWidthInTiles, InOwnerProducerDesc.BlockHeightInTiles));

					// Clamp the streaming texture size to the runtime virtual texture.
					const uint32 FirstMipToUse = NumLevels > NumOwnerLevels ? NumLevels - NumOwnerLevels : 0;

					OutStreamingProducerDesc.BlockWidthInTiles = BlockWidthInTiles >> FirstMipToUse;
					OutStreamingProducerDesc.BlockHeightInTiles = BlockHeightInTiles >> FirstMipToUse;
					OutStreamingProducerDesc.MaxLevel = NumLevels - FirstMipToUse;

					for (uint32 LayerIndex = 0u; LayerIndex < VTData->GetNumLayers(); ++LayerIndex)
					{
						OutStreamingProducerDesc.LayerFallbackColor[LayerIndex] = VTData->LayerFallbackColors[LayerIndex];
					}

					return new FUploadingVirtualTexture(InStreamingTexture->GetFName(), VTData, FirstMipToUse);
				}
			}
		}

		return nullptr;
	}

	IVirtualTexture* BindStreamingTextureProducer(
		IVirtualTexture* InProducer,
		IVirtualTexture* InStreamingProducer,
		int32 InTransitionLevel)
	{
		return (InStreamingProducer == nullptr) ? InProducer : new FVirtualTextureLevelRedirector(InProducer, InStreamingProducer, InTransitionLevel);
	}
}
