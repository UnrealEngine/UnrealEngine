// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PixelFormat.h"
#include "RenderGraphFwd.h"

class FRHIGPUBufferReadback;

namespace MaterialCacheDebug
{
	enum class EChannelMode : uint8
	{
		RGB,
		R,
		G,
		B,
		A
	};

	struct FLayerInfo
	{
		FString Name;
		TEnumAsByte<EPixelFormat> StorageFormat = PF_Unknown;
		bool bIsSRGB = false;
		bool bYCoCg  = false;
	};

	struct FTextureInfo
	{
		uint64 Id = 0;
		uint32 AllocationIndex = 0;
		FGuid TagGuid;
		bool bHasBacking = false;
		FIntPoint SourceSizeInTiles = FIntPoint::ZeroValue;
		FIntPoint SizeInTiles  = FIntPoint::ZeroValue;
		FIntPoint SizeInTexels = FIntPoint::ZeroValue;
		int32 TileSize       = 0;
		int32 TileBorderSize = 0;
		int32 NumMips = 0;
		int32 AdaptiveBias = 0;
		int32 RequestedLevel = 0;
		int32 SpaceId = INDEX_NONE;
		int32 ResidentTileCount = 0;
		int32 LockedTileCount   = 0;
		TArray<FLayerInfo> Layers;
	};

	struct FViewRequest
	{
		uint64 TextureId = 0;
		int32 LayerIndex = 0;
		int32 MipLevel = 0;
		FVector2f ViewOriginInTexels = FVector2f::ZeroVector;
		float TexelsPerPixel = 1.0f;
		EChannelMode ChannelMode = EChannelMode::RGB;
		bool bDecode = true;
		FLinearColor BackgroundColor  = FLinearColor(0.02f, 0.02f, 0.02f, 1.0f);
		FLinearColor NonResidentColor = FLinearColor(0.08f, 0.0f, 0.12f, 1.0f);
	};

	struct FViewResult
	{
		bool bValid = false;
		int32 VisibleTileCount = 0;
		int32 ResidentTileCount = 0;
		int32 ClippedTileCount = 0;
		int32 MipLevel = 0;
	};

	struct FTexelRequest
	{
		uint64 TextureId = 0;
		int32 MipLevel = 0;
		FIntPoint Texel = FIntPoint::ZeroValue;
	};

	struct FTexelLayerValue
	{
		bool bResident = false;
		FIntPoint PhysicalPage = FIntPoint::ZeroValue;
		FVector4f Raw = FVector4f::Zero();
		FVector4f Decoded = FVector4f::Zero();
	};

	struct FTexelResult
	{
		bool bValid = false;
		int32 MipLevel = 0;
		FIntPoint Tile = FIntPoint::ZeroValue;
		FIntPoint TexelInTile = FIntPoint::ZeroValue;
		TArray<FTexelLayerValue> Layers;
	};

	RENDERER_API void AddStateRef();
	RENDERER_API void ReleaseStateRef();
	RENDERER_API void GetTextures(TArray<FTextureInfo>& OutTextures);
	RENDERER_API FViewResult RenderView(FRDGBuilder& GraphBuilder, const FViewRequest& Request, FRDGTextureRef Output);
	RENDERER_API FTexelResult ReadTexel(FRDGBuilder& GraphBuilder, const FTexelRequest& Request, FRHIGPUBufferReadback* Readback);
	RENDERER_API void ResolveTexel(FRHIGPUBufferReadback* Readback, FTexelResult& InOutResult);

	void CaptureState();
}
