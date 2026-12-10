// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheDebug.h"
#include "MaterialCache/MaterialCache.h"
#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RHIStaticStates.h"
#include "ShaderParameterStruct.h"
#include "HAL/IConsoleManager.h"
#include "MaterialCache/IMaterialCacheVirtualTextureAllocation.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "MaterialCache/MaterialCacheVirtualTextureAllocator.h"
#include "VT/VirtualTexturePhysicalSpace.h"
#include "VT/VirtualTextureProducer.h"
#include "VT/VirtualTextureSystem.h"

#include <atomic>

static TAutoConsoleVariable CVarMCDebug_MaxSurveyTiles(
	TEXT("r.MaterialCache.Debug.MaxSurveyTiles"),
	128,
	TEXT("Maximum number of tiles a single debug view may survey along each axis, clipped tiles are reported by the viewer"),
	ECVF_Default
);

namespace MaterialCacheDebug
{
	enum class EDecodeMode : uint32
	{
		None   = 0,
		YCoCg  = 1,
		Single = 2
	};

	static constexpr uint32 InvalidPage = 0xFFFFFFFFu;

	struct FState
	{
		FCriticalSection Mutex;
		TArray<FTextureInfo> Textures;
		int32 ConsumerCount = 0;
		std::atomic<bool> bCapture { false };
	};

	static FState GState;
}

class FMaterialCacheDebugViewPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheDebugViewPS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheDebugViewPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, PhysicalTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, PhysicalTextureSampler)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PageTable)
		SHADER_PARAMETER(FVector2f, ViewOriginInTexels)
		SHADER_PARAMETER(FVector2f, TexelsPerPixel)
		SHADER_PARAMETER(FVector2f, MipSizeInTexels)
		SHADER_PARAMETER(FVector2f, InvPhysicalTextureSize)
		SHADER_PARAMETER(FIntPoint, VisibleTileMin)
		SHADER_PARAMETER(FIntPoint, VisibleTileCount)
		SHADER_PARAMETER(int32, TileSizeInTexels)
		SHADER_PARAMETER(int32, TileBorderSizeInTexels)
		SHADER_PARAMETER(int32, PhysicalTileSizeInTexels)
		SHADER_PARAMETER(uint32, DecodeMode)
		SHADER_PARAMETER(uint32, ChannelMode)
		SHADER_PARAMETER(FLinearColor, BackgroundColor)
		SHADER_PARAMETER(FLinearColor, NonResidentColor)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheDebugViewPS, "/Engine/Private/MaterialCache/MaterialCacheDebugView.usf", "MainPS", SF_Pixel);

class FMaterialCacheDebugProbeCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheDebugProbeCS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheDebugProbeCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, ProbeRawTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, ProbeDecodedTexture)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, ProbeOutput)
		SHADER_PARAMETER(FIntPoint, ProbePhysicalTexel)
		SHADER_PARAMETER(uint32, ProbeLayerIndex)
		SHADER_PARAMETER(uint32, DecodeMode)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMaterialCacheDebugProbeCS, "/Engine/Private/MaterialCache/MaterialCacheDebugView.usf", "ProbeTexelCS", SF_Compute);

namespace MaterialCacheDebug
{
	struct FResolvedAllocation
	{
		const FMaterialCacheVirtualTextureAllocation* Allocation = nullptr;

		FVirtualTextureProducer* Producer = nullptr;
	};

	static FResolvedAllocation FindAllocation(uint64 TextureId)
	{
		TArray<FMaterialCacheVirtualTextureAllocator::FDebugAllocation> Allocations;
		FMaterialCacheVirtualTextureAllocator::Get().GetDebugAllocations(Allocations);

		FResolvedAllocation Resolved;

		for (const FMaterialCacheVirtualTextureAllocator::FDebugAllocation& DebugAllocation : Allocations)
		{
			if (reinterpret_cast<uint64>(DebugAllocation.Allocation) == TextureId)
			{
				Resolved.Allocation = DebugAllocation.Allocation;
				Resolved.Producer   = DebugAllocation.Producer;
				break;
			}
		}

		if (!Resolved.Allocation || !Resolved.Allocation->VirtualTexture || !Resolved.Producer)
		{
			return FResolvedAllocation();
		}

		return Resolved;
	}

	static uint32 GetLocalTextureIndex(const FVirtualTextureProducer& Producer, uint32 LayerIndex)
	{
		const uint32 GroupIndex = Producer.GetPhysicalGroupIndexForTextureLayer(LayerIndex);

		uint32 LocalTextureIndex = 0u;
		for (uint32 i = 0u; i < LayerIndex; i++)
		{
			if (Producer.GetPhysicalGroupIndexForTextureLayer(i) == GroupIndex)
			{
				LocalTextureIndex++;
			}
		}

		return LocalTextureIndex;
	}

	static EDecodeMode GetDecodeMode(const FMaterialCacheLayer& Layer)
	{
		if (Layer.bYCoCg)
		{
			return EDecodeMode::YCoCg;
		}

		if (IsMaterialCacheFormatSingleSource(Layer.StorageFormat))
		{
			return EDecodeMode::Single;
		}

		return EDecodeMode::None;
	}

	static void CaptureTextures(TArray<FTextureInfo>& OutTextures)
	{
		TArray<FMaterialCacheVirtualTextureAllocator::FDebugAllocation> Allocations;
		FMaterialCacheVirtualTextureAllocator::Get().GetDebugAllocations(Allocations);

		// Page residency is tracked per pool, collect the pools we come across only once
		TMap<uint32, FUintVector2> ProducerCounts;
		TSet<const FVirtualTexturePhysicalSpace*> VisitedPools;

		OutTextures.Reset(Allocations.Num());

		for (const FMaterialCacheVirtualTextureAllocator::FDebugAllocation& DebugAllocation : Allocations)
		{
			if (!DebugAllocation.Allocation)
			{
				continue;
			}

			const FMaterialCacheVirtualTextureAllocation& Allocation = *DebugAllocation.Allocation;
			const FVTProducerDescription&                 ProducerDesc = Allocation.Description.ProducerDesc;

			FTextureInfo& Info = OutTextures.AddDefaulted_GetRef();
			Info.Id                = reinterpret_cast<uint64>(DebugAllocation.Allocation);
			Info.AllocationIndex   = Allocation.AllocationIndex;
			Info.TagGuid           = Allocation.Description.TagLayout.Guid;
			Info.TileSize          = static_cast<int32>(ProducerDesc.TileSize);
			Info.TileBorderSize    = static_cast<int32>(ProducerDesc.TileBorderSize);
			Info.SourceSizeInTiles = FIntPoint(static_cast<int32>(ProducerDesc.BlockWidthInTiles), static_cast<int32>(ProducerDesc.BlockHeightInTiles));
			Info.RequestedLevel    = static_cast<int32>(DebugAllocation.RequestedLevel);

			for (const FMaterialCacheLayer& Layer : Allocation.Description.TagLayout.Layers)
			{
				FLayerInfo& LayerInfo = Info.Layers.AddDefaulted_GetRef();
				LayerInfo.Name          = GetMaterialCacheLayerDecoration(Layer);
				LayerInfo.StorageFormat = Layer.StorageFormat;
				LayerInfo.bIsSRGB       = Layer.bIsSRGB;
				LayerInfo.bYCoCg        = Layer.bYCoCg;

				if (LayerInfo.Name.IsEmpty())
				{
					LayerInfo.Name = TEXT("Unknown");
				}
			}

			// Backing allocations are allowed to fail, everything below requires one
			const IAllocatedVirtualTexture* VirtualTexture = Allocation.VirtualTexture;
			if (!VirtualTexture)
			{
				continue;
			}

			Info.bHasBacking  = true;
			Info.AdaptiveBias = static_cast<int32>(VirtualTexture->GetAllocatedAdaptiveBias());
			Info.NumMips      = static_cast<int32>(VirtualTexture->GetMaxLevel()) + 1;
			Info.SpaceId      = static_cast<int32>(VirtualTexture->GetSpaceID());
			Info.SizeInTiles  = FIntPoint(static_cast<int32>(VirtualTexture->GetWidthInTiles()), static_cast<int32>(VirtualTexture->GetHeightInTiles()));
			Info.SizeInTexels = Info.SizeInTiles * Info.TileSize;

			const FVirtualTextureProducer* Producer = DebugAllocation.Producer;
			if (!Producer)
			{
				continue;
			}

			for (uint32 GroupIndex = 0u; GroupIndex < Producer->GetNumPhysicalGroups(); GroupIndex++)
			{
				const FVirtualTexturePhysicalSpace* PhysicalSpace = Producer->GetPhysicalSpaceForPhysicalGroup(GroupIndex);

				bool bAlreadyVisited = false;
				VisitedPools.Add(PhysicalSpace, &bAlreadyVisited);

				if (!bAlreadyVisited)
				{
					PhysicalSpace->GetPagePool().CollectProducerCounts(ProducerCounts);
				}
			}

			if (const FUintVector2* Counts = ProducerCounts.Find(Allocation.ProducerHandle.PackedValue))
			{
				Info.ResidentTileCount = static_cast<int32>(Counts->X);
				Info.LockedTileCount   = static_cast<int32>(Counts->Y);
			}
		}
	}

	void CaptureState()
	{
		if (!GState.bCapture.load(std::memory_order_relaxed))
		{
			return;
		}

		TArray<FTextureInfo> Textures;
		CaptureTextures(Textures);

		FScopeLock Lock(&GState.Mutex);
		GState.Textures = MoveTemp(Textures);
	}

	void AddStateRef()
	{
		check(IsInGameThread());

		GState.ConsumerCount++;
		GState.bCapture.store(true, std::memory_order_relaxed);
	}

	void ReleaseStateRef()
	{
		check(IsInGameThread());
		check(GState.ConsumerCount > 0);

		if (--GState.ConsumerCount == 0)
		{
			GState.bCapture.store(false, std::memory_order_relaxed);

			FScopeLock Lock(&GState.Mutex);
			GState.Textures.Empty();
		}
	}

	void GetTextures(TArray<FTextureInfo>& OutTextures)
	{
		FScopeLock Lock(&GState.Mutex);
		OutTextures = GState.Textures;
	}

	static FViewResult RenderEmptyView(FRDGBuilder& GraphBuilder, const FViewRequest& Request, FRDGTextureRef Output)
	{
		AddClearRenderTargetPass(GraphBuilder, Output, Request.BackgroundColor);

		return FViewResult();
	}

	FViewResult RenderView(FRDGBuilder& GraphBuilder, const FViewRequest& Request, FRDGTextureRef Output)
	{
		check(IsInRenderingThread());
		check(Output);

		const FResolvedAllocation Resolved = FindAllocation(Request.TextureId);
		if (!Resolved.Allocation)
		{
			return RenderEmptyView(GraphBuilder, Request, Output);
		}

		const FMaterialCacheVirtualTextureAllocation* Allocation = Resolved.Allocation;
		FVirtualTextureProducer*                     Producer   = Resolved.Producer;

		const FMaterialCacheLayerArray& Layers = Allocation->Description.TagLayout.Layers;
		if (!Layers.IsValidIndex(Request.LayerIndex))
		{
			return RenderEmptyView(GraphBuilder, Request, Output);
		}

		const IAllocatedVirtualTexture& VirtualTexture = *Allocation->VirtualTexture;

		const int32 TileSize       = static_cast<int32>(Allocation->Description.ProducerDesc.TileSize);
		const int32 TileBorderSize = static_cast<int32>(Allocation->Description.ProducerDesc.TileBorderSize);
		const int32 AdaptiveBias   = static_cast<int32>(VirtualTexture.GetAllocatedAdaptiveBias());

		// Levels are relative to the current backing allocation, producers are always addressed at their finest
		const int32 MipLevel   = FMath::Clamp(Request.MipLevel, 0, static_cast<int32>(VirtualTexture.GetMaxLevel()));
		const int32 LocalLevel = MipLevel + AdaptiveBias;

		if (LocalLevel > static_cast<int32>(Producer->GetMaxLevel()))
		{
			return RenderEmptyView(GraphBuilder, Request, Output);
		}

		const FIntPoint TileCount(
			FMath::Max(1, static_cast<int32>(VirtualTexture.GetWidthInTiles()) >> MipLevel),
			FMath::Max(1, static_cast<int32>(VirtualTexture.GetHeightInTiles()) >> MipLevel)
		);

		const FIntPoint MipSizeInTexels = TileCount * TileSize;
		const FIntPoint OutputSize      = Output->Desc.Extent;

		const FVector2f ViewSizeInTexels = FVector2f(static_cast<float>(OutputSize.X), static_cast<float>(OutputSize.Y)) * Request.TexelsPerPixel;

		const FIntPoint VisibleMin(
			FMath::Clamp(FMath::FloorToInt(Request.ViewOriginInTexels.X), 0, MipSizeInTexels.X - 1),
			FMath::Clamp(FMath::FloorToInt(Request.ViewOriginInTexels.Y), 0, MipSizeInTexels.Y - 1)
		);

		const FIntPoint VisibleMax(
			FMath::Clamp(FMath::CeilToInt(Request.ViewOriginInTexels.X + ViewSizeInTexels.X), VisibleMin.X + 1, MipSizeInTexels.X),
			FMath::Clamp(FMath::CeilToInt(Request.ViewOriginInTexels.Y + ViewSizeInTexels.Y), VisibleMin.Y + 1, MipSizeInTexels.Y)
		);

		const FIntPoint TileMin(VisibleMin.X / TileSize, VisibleMin.Y / TileSize);
		const FIntPoint TileMax((VisibleMax.X - 1) / TileSize, (VisibleMax.Y - 1) / TileSize);

		const FIntPoint FullTileWindow = TileMax - TileMin + FIntPoint(1, 1);

		// The survey window is bounded, zooming out far enough on a fine mip would otherwise walk the entire texture
		const int32 MaxTilesPerAxis = FMath::Max(1, CVarMCDebug_MaxSurveyTiles->GetInt());

		const FIntPoint TileWindow(
			FMath::Min(FullTileWindow.X, MaxTilesPerAxis),
			FMath::Min(FullTileWindow.Y, MaxTilesPerAxis)
		);

		FViewResult Result;
		Result.bValid            = true;
		Result.MipLevel          = MipLevel;
		Result.VisibleTileCount  = TileWindow.X * TileWindow.Y;
		Result.ClippedTileCount  = FullTileWindow.X * FullTileWindow.Y - Result.VisibleTileCount;

		const uint32 GroupIndex        = Producer->GetPhysicalGroupIndexForTextureLayer(static_cast<uint32>(Request.LayerIndex));
		const uint32 LocalTextureIndex = GetLocalTextureIndex(*Producer, static_cast<uint32>(Request.LayerIndex));

		FVirtualTexturePhysicalSpace* PhysicalSpace = Producer->GetPhysicalSpaceForPhysicalGroup(GroupIndex);
		const FTexturePagePool&       PagePool      = PhysicalSpace->GetPagePool();

		TArray<uint32> PageTableData;
		PageTableData.SetNumUninitialized(TileWindow.X * TileWindow.Y);

		for (int32 Y = 0; Y < TileWindow.Y; Y++)
		{
			for (int32 X = 0; X < TileWindow.X; X++)
			{
				const FIntPoint Tile = TileMin + FIntPoint(X, Y);

				const uint32 LocalAddress = FMath::MortonCode2(static_cast<uint32>(Tile.X)) | (FMath::MortonCode2(static_cast<uint32>(Tile.Y)) << 1);

				const uint32 PhysicalAddress = PagePool.FindPageAddress(
					Allocation->ProducerHandle,
					static_cast<uint8>(GroupIndex),
					LocalAddress,
					static_cast<uint8>(LocalLevel)
				);

				uint32 PageValue = InvalidPage;

				if (PhysicalAddress != ~0u)
				{
					const FIntVector PhysicalLocation = PhysicalSpace->GetPhysicalLocation(static_cast<uint16>(PhysicalAddress));

					PageValue = (static_cast<uint32>(PhysicalLocation.X) & 0xFFFFu) | (static_cast<uint32>(PhysicalLocation.Y) << 16u);
					Result.ResidentTileCount++;
				}

				PageTableData[Y * TileWindow.X + X] = PageValue;
			}
		}

		TRefCountPtr<IPooledRenderTarget> PhysicalTexture = PhysicalSpace->GetPhysicalTexture(static_cast<int32>(LocalTextureIndex));
		if (!PhysicalTexture)
		{
			return RenderEmptyView(GraphBuilder, Request, Output);
		}

		FRDGTextureRef PhysicalTextureRDG = GraphBuilder.RegisterExternalTexture(PhysicalTexture);

		// Match the view the material would sample the layer through
		FRDGTextureSRVDesc PhysicalSRVDesc = FRDGTextureSRVDesc::Create(PhysicalTextureRDG);
		PhysicalSRVDesc.SRGBOverride = Layers[Request.LayerIndex].bIsSRGB ? SRGBO_Default : SRGBO_ForceDisable;

		const int32 PhysicalSize = static_cast<int32>(PhysicalSpace->GetTextureSize());

		FMaterialCacheDebugViewPS::FParameters* Parameters = GraphBuilder.AllocParameters<FMaterialCacheDebugViewPS::FParameters>();
		Parameters->PhysicalTexture          = GraphBuilder.CreateSRV(PhysicalSRVDesc);
		Parameters->PhysicalTextureSampler   = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters->PageTable                = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCacheDebug.PageTable"), PageTableData));
		Parameters->ViewOriginInTexels       = Request.ViewOriginInTexels;
		Parameters->TexelsPerPixel           = FVector2f(Request.TexelsPerPixel, Request.TexelsPerPixel);
		Parameters->MipSizeInTexels          = FVector2f(static_cast<float>(MipSizeInTexels.X), static_cast<float>(MipSizeInTexels.Y));
		Parameters->InvPhysicalTextureSize   = FVector2f(1.0f / static_cast<float>(PhysicalSize), 1.0f / static_cast<float>(PhysicalSize));
		Parameters->VisibleTileMin           = TileMin;
		Parameters->VisibleTileCount         = TileWindow;
		Parameters->TileSizeInTexels         = TileSize;
		Parameters->TileBorderSizeInTexels   = TileBorderSize;
		Parameters->PhysicalTileSizeInTexels = TileSize + TileBorderSize * 2;
		Parameters->DecodeMode               = static_cast<uint32>(Request.bDecode ? GetDecodeMode(Layers[Request.LayerIndex]) : EDecodeMode::None);
		Parameters->ChannelMode              = static_cast<uint32>(Request.ChannelMode);
		Parameters->BackgroundColor          = Request.BackgroundColor;
		Parameters->NonResidentColor         = Request.NonResidentColor;
		Parameters->RenderTargets[0]         = FRenderTargetBinding(Output, ERenderTargetLoadAction::ENoAction);

		TShaderMapRef<FMaterialCacheDebugViewPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GetGlobalShaderMap(GMaxRHIShaderPlatform),
			RDG_EVENT_NAME("MaterialCacheDebugView"),
			PixelShader,
			Parameters,
			FIntRect(FIntPoint::ZeroValue, OutputSize)
		);

		return Result;
	}

	FTexelResult ReadTexel(FRDGBuilder& GraphBuilder, const FTexelRequest& Request, FRHIGPUBufferReadback* Readback)
	{
		check(IsInRenderingThread());
		check(Readback);

		FTexelResult Result;

		const FResolvedAllocation Resolved = FindAllocation(Request.TextureId);
		if (!Resolved.Allocation)
		{
			return Result;
		}

		const FMaterialCacheVirtualTextureAllocation* Allocation = Resolved.Allocation;
		FVirtualTextureProducer*                     Producer   = Resolved.Producer;

		const FMaterialCacheLayerArray& Layers = Allocation->Description.TagLayout.Layers;
		if (Layers.IsEmpty())
		{
			return Result;
		}

		const IAllocatedVirtualTexture& VirtualTexture = *Allocation->VirtualTexture;

		const int32 TileSize       = static_cast<int32>(Allocation->Description.ProducerDesc.TileSize);
		const int32 TileBorderSize = static_cast<int32>(Allocation->Description.ProducerDesc.TileBorderSize);
		const int32 AdaptiveBias   = static_cast<int32>(VirtualTexture.GetAllocatedAdaptiveBias());

		// Levels are relative to the current backing allocation, producers are always addressed at their finest
		const int32 MipLevel   = FMath::Clamp(Request.MipLevel, 0, static_cast<int32>(VirtualTexture.GetMaxLevel()));
		const int32 LocalLevel = MipLevel + AdaptiveBias;

		if (LocalLevel > static_cast<int32>(Producer->GetMaxLevel()))
		{
			return Result;
		}

		const FIntPoint TileCount(
			FMath::Max(1, static_cast<int32>(VirtualTexture.GetWidthInTiles()) >> MipLevel),
			FMath::Max(1, static_cast<int32>(VirtualTexture.GetHeightInTiles()) >> MipLevel)
		);

		const FIntPoint MipSizeInTexels = TileCount * TileSize;

		if (Request.Texel.X < 0 || Request.Texel.Y < 0 || Request.Texel.X >= MipSizeInTexels.X || Request.Texel.Y >= MipSizeInTexels.Y)
		{
			return Result;
		}

		Result.bValid      = true;
		Result.MipLevel    = MipLevel;
		Result.Tile        = FIntPoint(Request.Texel.X / TileSize, Request.Texel.Y / TileSize);
		Result.TexelInTile = Request.Texel - Result.Tile * TileSize;

		const uint32 LocalAddress = FMath::MortonCode2(static_cast<uint32>(Result.Tile.X)) | (FMath::MortonCode2(static_cast<uint32>(Result.Tile.Y)) << 1);

		const FIntPoint PhysicalTexelInTile = FIntPoint(TileBorderSize, TileBorderSize) + Result.TexelInTile;
		const int32     PhysicalTileSize    = TileSize + TileBorderSize * 2;

		// Two float4 per layer, raw then decoded, non-resident layers read back as zero
		FRDGBufferRef    OutputBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Layers.Num() * 2), TEXT("MaterialCacheDebug.Probe"));
		FRDGBufferUAVRef OutputUAV    = GraphBuilder.CreateUAV(OutputBuffer);

		AddClearUAVPass(GraphBuilder, OutputUAV, 0u);

		TShaderMapRef<FMaterialCacheDebugProbeCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		for (int32 LayerIndex = 0; LayerIndex < Layers.Num(); LayerIndex++)
		{
			FTexelLayerValue& Value = Result.Layers.AddDefaulted_GetRef();

			const uint32 GroupIndex        = Producer->GetPhysicalGroupIndexForTextureLayer(static_cast<uint32>(LayerIndex));
			const uint32 LocalTextureIndex = GetLocalTextureIndex(*Producer, static_cast<uint32>(LayerIndex));

			FVirtualTexturePhysicalSpace* PhysicalSpace = Producer->GetPhysicalSpaceForPhysicalGroup(GroupIndex);

			const uint32 PhysicalAddress = PhysicalSpace->GetPagePool().FindPageAddress(
				Allocation->ProducerHandle,
				static_cast<uint8>(GroupIndex),
				LocalAddress,
				static_cast<uint8>(LocalLevel)
			);

			if (PhysicalAddress == ~0u)
			{
				continue;
			}

			TRefCountPtr<IPooledRenderTarget> PhysicalTexture = PhysicalSpace->GetPhysicalTexture(static_cast<int32>(LocalTextureIndex));
			if (!PhysicalTexture)
			{
				continue;
			}

			const FIntVector PhysicalLocation = PhysicalSpace->GetPhysicalLocation(static_cast<uint16>(PhysicalAddress));

			Value.bResident    = true;
			Value.PhysicalPage = FIntPoint(PhysicalLocation.X, PhysicalLocation.Y);

			FRDGTextureRef PhysicalTextureRDG = GraphBuilder.RegisterExternalTexture(PhysicalTexture);

			// Raw skips the sRGB conversion, decoded matches the view the material samples the layer through
			FRDGTextureSRVDesc RawSRVDesc = FRDGTextureSRVDesc::Create(PhysicalTextureRDG);
			RawSRVDesc.SRGBOverride = SRGBO_ForceDisable;

			FRDGTextureSRVDesc DecodedSRVDesc = FRDGTextureSRVDesc::Create(PhysicalTextureRDG);
			DecodedSRVDesc.SRGBOverride = Layers[LayerIndex].bIsSRGB ? SRGBO_Default : SRGBO_ForceDisable;

			FMaterialCacheDebugProbeCS::FParameters* Parameters = GraphBuilder.AllocParameters<FMaterialCacheDebugProbeCS::FParameters>();
			Parameters->ProbeRawTexture     = GraphBuilder.CreateSRV(RawSRVDesc);
			Parameters->ProbeDecodedTexture = GraphBuilder.CreateSRV(DecodedSRVDesc);
			Parameters->ProbeOutput         = OutputUAV;
			Parameters->ProbePhysicalTexel  = Value.PhysicalPage * PhysicalTileSize + PhysicalTexelInTile;
			Parameters->ProbeLayerIndex     = static_cast<uint32>(LayerIndex);
			Parameters->DecodeMode          = static_cast<uint32>(GetDecodeMode(Layers[LayerIndex]));

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("MaterialCacheDebugProbe(Layer=%d)", LayerIndex),
				ComputeShader,
				Parameters,
				FIntVector(1, 1, 1)
			);
		}

		AddEnqueueCopyPass(GraphBuilder, Readback, OutputBuffer, Layers.Num() * 2 * sizeof(FVector4f));

		return Result;
	}

	void ResolveTexel(FRHIGPUBufferReadback* Readback, FTexelResult& InOutResult)
	{
		check(IsInRenderingThread());
		check(Readback);

		const uint32 NumBytes = InOutResult.Layers.Num() * 2 * sizeof(FVector4f);

		if (const FVector4f* Values = static_cast<const FVector4f*>(Readback->Lock(NumBytes)))
		{
			for (int32 LayerIndex = 0; LayerIndex < InOutResult.Layers.Num(); LayerIndex++)
			{
				InOutResult.Layers[LayerIndex].Raw     = Values[LayerIndex * 2 + 0];
				InOutResult.Layers[LayerIndex].Decoded = Values[LayerIndex * 2 + 1];
			}
		}

		Readback->Unlock();
	}
}
