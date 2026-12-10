// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCacheBuildStreamingMips.h"
#include "EngineModule.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "MaterialCache/IMaterialCacheVirtualTextureAllocation.h"
#include "MaterialCache/MaterialCacheRenderer.h"
#include "Misc/ScopedSlowTask.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderTargetPool.h"
#include "RendererInterface.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamGameInterface.h"
#include "SystemTextures.h"
#include "DumpGPU.h"
#include "GPUMessaging.h"
#include "RenderCaptureInterface.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Async/ParallelFor.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MaterialCacheStreamingMips"

static TAutoConsoleVariable<bool> CVarMaterialCacheSVTGPUCaptureOnFirst(
	TEXT("r.MaterialCache.SVT.GPUCaptureOnFirst"),
	false,
	TEXT("Trigger a GPU capture on the first SVT-tile render"),
	ECVF_Default
);

static TAutoConsoleVariable<bool> CVarMaterialCacheSVTDumpToDisk(
	TEXT("r.MaterialCache.SVT.DumpToDisk"),
	false,
	TEXT("Dump all rendered tiles to Saved/MaterialCacheSVT"),
	ECVF_Default
);

namespace MaterialCacheStreamingMips
{
	class FStagingResources : public FRenderResource
	{
	public:
		FStagingResources(const FMaterialCacheTagLayout& InLayout, int32 InTileSize, int32 InBorderSize, int32 InNumLayers)
			: Layout(InLayout)
			, PhysicalTileSize(InTileSize + InBorderSize * 2)
			, NumLayers(InNumLayers)
		{
			StagingFormats.SetNum(InNumLayers);
			
			// Source format as either gray-16 or full-8888
			for (int32 Layer = 0; Layer < InNumLayers; Layer++)
			{
				const EPixelFormat StorageFormat = InLayout.Layers[Layer].StorageFormat;
				StagingFormats[Layer] = IsMaterialCacheFormatSingleSource(StorageFormat) ? PF_G16 : PF_B8G8R8A8;
			}
		}

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
			// Create single-tile render targets
			for (int32 Layer = 0; Layer < NumLayers; Layer++)
			{
				FPooledRenderTargetDesc Desc = FPooledRenderTargetDesc::Create2DDesc(
					FIntPoint(PhysicalTileSize, PhysicalTileSize),
					StagingFormats[Layer],
					FClearValueBinding::None,
					TexCreate_ShaderResource,
					TexCreate_UAV,
					false
				);

				TRefCountPtr<IPooledRenderTarget> RenderTarget;
				GRenderTargetPool.FindFreeElement(RHICmdList, Desc, RenderTarget, TEXT("MaterialCache::SVTStaging"));
				RenderTargets.Add(MoveTemp(RenderTarget));
			}

			// Readback textures
			for (int32 Layer = 0; Layer < NumLayers; Layer++)
			{
				const FRHITextureCreateDesc StagingDesc =
					FRHITextureCreateDesc::Create2D(TEXT("MaterialCache::SVTReadback"))
					.SetExtent(PhysicalTileSize, PhysicalTileSize)
					.SetFormat(StagingFormats[Layer])
					.SetFlags(ETextureCreateFlags::CPUReadback)
					.SetInitialState(ERHIAccess::CopyDest);

				StagingTextures.Add(RHICmdList.CreateTexture(StagingDesc));
			}

			Fence = RHICreateGPUFence(TEXT("MaterialCache::Fence"));
		}

		virtual void ReleaseRHI() override
		{
			RenderTargets.Empty();
			StagingTextures.Empty();
			Fence.SafeRelease();
		}
		
		/** Source layout */
		FMaterialCacheTagLayout Layout;
		
		/** Physical properties */
		int32 PhysicalTileSize;
		int32 NumLayers;
		
		/** Source staging formats */
		TArray<EPixelFormat> StagingFormats;

		/** Single tile render targets */
		TArray<TRefCountPtr<IPooledRenderTarget>> RenderTargets;
		
		/** Host accesible targets */
		TArray<FTextureRHIRef> StagingTextures;
		
		/** Shared fence */
		FGPUFenceRHIRef Fence;
	};

	static void CopyTileData(
		const uint8* SourceData, int32 SourcePatch,
		uint8* DestData, int32 DestWidth,
		FIntPoint DestTilePos, int32 TileSize,
		EPixelFormat Format)
	{
		const int32 BlockSizeX = GPixelFormats[Format].BlockSizeX;
		const int32 BlockSizeY = GPixelFormats[Format].BlockSizeY;
		const int32 BlockBytes = GPixelFormats[Format].BlockBytes;

		const int32 TileBlocksX   = FMath::DivideAndRoundUp(TileSize, BlockSizeX);
		const int32 TileBlocksY   = FMath::DivideAndRoundUp(TileSize, BlockSizeY);
		const int32 RenderBlocksX = FMath::DivideAndRoundUp(DestWidth, BlockSizeX);

		const int32 DestBlockX = DestTilePos.X / BlockSizeX;
		const int32 DestBlockY = DestTilePos.Y / BlockSizeY;

		for (int32 BlockY = 0; BlockY < TileBlocksY; BlockY++)
		{
			FMemory::Memcpy(
				DestData + ((DestBlockY + BlockY) * RenderBlocksX + DestBlockX) * BlockBytes, 
				SourceData + BlockY * SourcePatch,
				TileBlocksX * BlockBytes
			);
		}
	}

	bool Build(UMaterialCacheVirtualTexture* InTexture, UWorld* InWorld)
	{
		if (!InWorld)
		{
			return false;
		}
		
		// May not have any low mips
		if (!InTexture || InTexture->GetStreamLowMips() <= 0)
		{
			return false;
		}

		// May be headless
		FSceneInterface* Scene = InWorld->Scene;
		if (!Scene)
		{
			return false;
		}

		// Get the resource on the game thread
		FTextureResource* Resource = InTexture->GetResource();
		if (!Resource)
		{
			UE_LOGF(LogVirtualTexturing, Warning, "MaterialCache::SVT - Invalid resource");
			return false;
		}

		// Must have a valid layout, could be an empty tag
		const FMaterialCacheTagLayout Layout = InTexture->GetRuntimeLayout();
		if (Layout.Layers.IsEmpty())
		{
			UE_LOGF(LogVirtualTexturing, Warning, "MaterialCache::SVT - Tag has no runtime data");
			return false;
		}

		// Physical properties
		const int32 NumLayers          = Layout.Layers.Num();
		const int32 TileSize           = GetMaterialCacheTileWidth();
		const int32 BorderSize         = GetMaterialCacheTileBorderWidth();
		const int32 PhysicalTileSize   = TileSize + BorderSize * 2;
		const int32 BlockWidthInTiles  = InTexture->GetRuntimeTileCount().X;
		const int32 BlockHeightInTiles = InTexture->GetRuntimeTileCount().Y;

		// Determine actual low mip count against requested blocks
		const int32 MaxLevel      = InTexture->GetRuntimeMaxLevel();
		const int32 StreamLowMips = FMath::Clamp(InTexture->GetStreamLowMips(), 0, MaxLevel);

		if (StreamLowMips <= 0)
		{
			return false;
		}

		// We render the finest mip within the SVT range, the rest undergo typical mip reduction
		const int32 RenderLevel = MaxLevel - StreamLowMips;
		const int32 NumTilesX   = FMath::Max(1, BlockWidthInTiles >> RenderLevel);
		const int32 NumTilesY   = FMath::Max(1, BlockHeightInTiles >> RenderLevel);
		const int32 RenderSizeX = NumTilesX * TileSize;
		const int32 RenderSizeY = NumTilesY * TileSize;

		// Task dialog
		FScopedSlowTask Task(static_cast<float>(NumTilesX * NumTilesY), LOCTEXT("BuildMaterialCacheStreamingMips", "Building Material Cache Streaming Mips"));
		Task.MakeDialog(true);

		// Intermediate resources
		FStagingResources StagingResources(Layout, TileSize, BorderSize, NumLayers);
		BeginInitResource(&StagingResources);

		UE::RenderCommandPipe::FSyncScope SyncScope;

		// Render data per layer
		TArray<TArray64<uint8>> LayerStagingData;
		LayerStagingData.SetNum(NumLayers);
		for (int32 Layer = 0; Layer < NumLayers; Layer++)
		{
			LayerStagingData[Layer].SetNumZeroed(CalculateImageBytes(RenderSizeX, RenderSizeY, 0, StagingResources.StagingFormats[Layer]));
		}

		// Render tiles of the finest SVT level
		for (int32 TileY = 0; TileY < NumTilesY && !Task.ShouldCancel(); TileY++)
		{
			for (int32 TileX = 0; TileX < NumTilesX && !Task.ShouldCancel(); TileX++)
			{
				Task.EnterProgressFrame();

				const float DivisorX = static_cast<float>(BlockWidthInTiles) / static_cast<float>(1 << RenderLevel);
				const float DivisorY = static_cast<float>(BlockHeightInTiles) / static_cast<float>(1 << RenderLevel);
				
				// Virtual UV range
				const FVector2f UV(static_cast<float>(TileX) / DivisorX, static_cast<float>(TileY) / DivisorY);
				const FVector2f UVSize(1.0f / DivisorX, 1.0f / DivisorY);
				const FVector2f UVBorder = UVSize * (static_cast<float>(BorderSize) / static_cast<float>(TileSize));
				const FBox2f    UVRect(UV - UVBorder, UV + UVSize + UVBorder);

				// Single use GPU capture
				const bool bGPUCapture = CVarMaterialCacheSVTGPUCaptureOnFirst.GetValueOnGameThread();
				if (bGPUCapture)
				{
					CVarMaterialCacheSVTGPUCaptureOnFirst->Set(false, ECVF_SetByConsole);
				}
				
				// Enqueue 
				ENQUEUE_SCENE_UPDATE(MaterialCacheTile, Scene)([
					Scene, &StagingResources, &Layout, &LayerStagingData,
					bGPUCapture, NumLayers, TileSize, PhysicalTileSize, BorderSize,
					RenderSizeX, Resource,
					TileX, TileY, UVRect
				](FRHICommandListImmediate& RHICmdList)
				{
					// Texture may not have an allocation
					FMaterialCacheVirtualTextureAllocation* Allocation = UMaterialCacheVirtualTexture::GetAllocation(Resource);
					if (!Allocation)
					{
						UE_LOGF(LogVirtualTexturing, Error, "MaterialCache::SVT - Texture has no allocation");
						return;
					}
						
					// Single entry for this render
					// TODO: Could batch it all
					FMaterialCachePageEntry PageEntry;
					PageEntry.TileRect = FIntRect(FIntPoint::ZeroValue, FIntPoint(PhysicalTileSize, PhysicalTileSize));
					PageEntry.UVRect   = UVRect;

					// Create batch setup
					FMaterialCacheSetup Setup;
					Setup.Allocation = Allocation;
					Setup.TileSize = FIntPoint(PhysicalTileSize, PhysicalTileSize);
					for (int32 Layer = 0; Layer < NumLayers; Layer++)
					{
						Setup.PhysicalRenderTargets.Add(StagingResources.RenderTargets[Layer]);
					}
						
					// Actual tile rendering
					{
						FRDGBuilder GraphBuilder(RHICmdList);
						{
							RenderCaptureInterface::FScopedCapture GPUCapture(bGPUCapture, GraphBuilder, TEXT("MaterialCacheBake"));
							GPU_MESSAGE_SCOPE(GraphBuilder);
							
							// Must have system textures
							FRDGSystemTextures::Create(GraphBuilder);
							
							// Initializes primitive rendering utilities
							FScenePrimitiveRenderingContextScopeHelper RenderingScope(GetRendererModule().BeginScenePrimitiveRendering(GraphBuilder, *Scene));

							// Enqueue and render
							TArrayView<FMaterialCachePageEntry> Pages(&PageEntry, 1);
							MaterialCacheEnqueuePages(GraphBuilder, Layout, Setup, Pages);
							MaterialCacheRenderPages(GraphBuilder);

							// Copy to staging targets
							for (int32 Layer = 0; Layer < NumLayers; Layer++)
							{
								FRDGTextureRef SrcTexture = GraphBuilder.RegisterExternalTexture(StagingResources.RenderTargets[Layer]);
								FRDGTextureRef DstTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(StagingResources.StagingTextures[Layer], TEXT("MaterialCache::StagingCopy")));
								AddCopyTexturePass(GraphBuilder, SrcTexture, DstTexture, FRHICopyTextureInfo {});
							}
						}
						GraphBuilder.Execute();
					}

					// Mark fence state
					StagingResources.Fence->Clear();
					RHICmdList.WriteGPUFence(StagingResources.Fence);

					// Copy staged data
					for (int32 Layer = 0; Layer < NumLayers; Layer++)
					{
						void* TilePixels = nullptr;
						int32 StageTileWidth, StageTileHeight;
						RHICmdList.MapStagingSurface(StagingResources.StagingTextures[Layer], StagingResources.Fence, TilePixels, StageTileWidth, StageTileHeight);

						// May fail
						if (!TilePixels)
						{
							UE_LOGF(LogVirtualTexturing, Error, "MaterialCache::SVT - Failed to map staging data");
							continue;
						}
						
						// Derive layout
						const EPixelFormat Format = StagingResources.StagingFormats[Layer];
						const int32 BlockSizeX    = GPixelFormats[Format].BlockSizeX;
						const int32 BlockSizeY    = GPixelFormats[Format].BlockSizeY;
						const int32 BlockBytes    = GPixelFormats[Format].BlockBytes;
						const int32 SourcePitch   = FMath::DivideAndRoundUp(StageTileWidth, BlockSizeX) * BlockBytes;

						// Skip border
						const int32  BorderBlocksX = BorderSize / BlockSizeX;
						const int32  BorderBlocksY = BorderSize / BlockSizeY;
						const uint8* ContentStart = static_cast<const uint8*>(TilePixels) + BorderBlocksY * SourcePitch + BorderBlocksX * BlockBytes;

						// Copy tile contents without border
						const FIntPoint DstPos(TileX * TileSize, TileY * TileSize);
						CopyTileData(ContentStart, SourcePitch, LayerStagingData[Layer].GetData(), RenderSizeX, DstPos, TileSize, Format);
						RHICmdList.UnmapStagingSurface(StagingResources.StagingTextures[Layer]);
					}
				});
			}
		}

		// Cleanup
		BeginReleaseResource(&StagingResources);
		FlushRenderingCommands();

		if (Task.ShouldCancel())
		{
			return false;
		}

		// Layer post-processing
		for (int32 Layer = 0; Layer < NumLayers; Layer++)
		{
			uint8* Data = LayerStagingData[Layer].GetData();
			
			// Only relevant for 8888
			if (StagingResources.StagingFormats[Layer] != PF_B8G8R8A8)
			{
				continue;
			}
			
			// Color manipulation
			const bool bYCoCg     = Layout.Layers[Layer].bYCoCg;
			const bool bApplySRGB = Layout.Layers[Layer].bIsSRGB && !bYCoCg;

			ParallelFor(static_cast<int32>(LayerStagingData[Layer].Num() / 4), [Data, bYCoCg, bApplySRGB](int32 i)
			{
				uint8* Pixel  = Data + i * 4;
				const float B = Pixel[0] / 255.0f;
				const float G = Pixel[1] / 255.0f;
				const float R = Pixel[2] / 255.0f;
				const float A = Pixel[3] / 255.0f;

				// To linear
				FLinearColor Out;
				if (bYCoCg)
				{
					const float Y  = (R + 2.0f * G + B) * 0.25f;
					const float Co = (2.0f * R - 2.0f * B) * 0.25f + 128.0f / 255.0f;
					const float Cg = (-R + 2.0f * G - B) * 0.25f + 128.0f / 255.0f;
					Out = FLinearColor(Co, Cg, 0.0f, Y);
				}
				else
				{
					Out = FLinearColor(R, G, B, A);
				}

				// Color space handling
				FColor BGRA = Out.ToFColor(bApplySRGB);
				FMemory::Memcpy(Pixel, &BGRA, 4);
			});
		}

		// Debugging, dump all rendered tiles
		if (CVarMaterialCacheSVTDumpToDisk.GetValueOnGameThread())
		{
			static int32 FileCounter = 0;

			// Destination directory
			const FString DumpDir = FPaths::ProjectSavedDir() / TEXT("MaterialCacheSVT");
			IFileManager::Get().MakeDirectory(*DumpDir, true);

			for (int32 Layer = 0; Layer < NumLayers; Layer++)
			{
				TArray<FColor> Pixels;
				Pixels.SetNumUninitialized(RenderSizeX * RenderSizeY);

				// If G16, just convert it to something sensible
				if (StagingResources.StagingFormats[Layer] == PF_G16)
				{
					const auto* Data = reinterpret_cast<const uint16*>(LayerStagingData[Layer].GetData());
					for (int32 i = 0; i < RenderSizeX * RenderSizeY; i++)
					{
						uint8 Value = static_cast<uint8>(Data[i] >> 8);
						Pixels[i] = FColor(Value, Value, Value, 255);
					}
				}
				else
				{
					// Already in correct swizzle
					FMemory::Memcpy(Pixels.GetData(), LayerStagingData[Layer].GetData(), RenderSizeX * RenderSizeY * sizeof(FColor));

					// Hack
					for (FColor& Pixel : Pixels)
					{
						Pixel.A = 255;
					}
				}

				// Create PNG
				TArray64<uint8> PngData;
				FImageUtils::PNGCompressImageArray(RenderSizeX, RenderSizeY, Pixels, PngData);
				
				// Save it out
				FFileHelper::SaveArrayToFile(
					PngData, 
					*(DumpDir / FString::Printf(TEXT("SVT%d_Layer%d_%dx%d.png"), FileCounter++, Layer, RenderSizeX, RenderSizeY))
				);
			}
		}

		// Combine all layers into a single buffer for InitializeStreamingTexture
		int64 TotalSize = 0;
		for (int32 Layer = 0; Layer < NumLayers; Layer++)
		{
			TotalSize += LayerStagingData[Layer].Num();
		}

		TArray64<uint8> CombinedPixels;
		CombinedPixels.SetNumUninitialized(TotalSize);
		int64 Offset = 0;
		for (int32 Layer = 0; Layer < NumLayers; Layer++)
		{
			FMemory::Memcpy(CombinedPixels.GetData() + Offset, LayerStagingData[Layer].GetData(), LayerStagingData[Layer].Num());
			Offset += LayerStagingData[Layer].Num();
		}

		InTexture->InitializeStreamingTexture(RenderSizeX, RenderSizeY, CombinedPixels.GetData());

		return true;
	}
} // namespace MaterialCacheStreamingMips

#undef LOCTEXT_NAMESPACE
