// Copyright Epic Games, Inc. All Rights Reserved.

#include "LandscapeUtilsPrivate.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "LandscapeComponent.h"
#include "LandscapeProxy.h"
#include "LandscapeInfo.h"

#if WITH_EDITOR
#include "EditorDirectories.h"
#include "ObjectTools.h"
#include "AssetRegistry/AssetRegistryModule.h"
#endif

// Channel remapping
extern const size_t ChannelOffsets[4];

namespace UE::Landscape::Private
{

bool DoesPlatformSupportEditLayers(EShaderPlatform InShaderPlatform)
{
	// Edit layers work on the GPU and are only available on SM5+ and in the editor : 
	return IsFeatureLevelSupported(InShaderPlatform, ERHIFeatureLevel::SM5)
		&& !IsConsolePlatform(InShaderPlatform)
		&& !IsMobilePlatform(InShaderPlatform);
}

int32 ComputeMaxDeltasOffsetForMip(int32 InMipIndex, int32 InNumRelevantMips)
{
	int32 Offset = 0;
	for (int32 X = 0; X < InMipIndex; ++X)
	{
		Offset += InNumRelevantMips - 1 - X;
	}
	return Offset;
}

int32 ComputeMaxDeltasCountForMip(int32 InMipIndex, int32 InNumRelevantMips)
{
	return InNumRelevantMips - 1 - InMipIndex;
}

int32 ComputeMipToMipMaxDeltasIndex(int32 InSourceMipIndex, int32 InDestinationMipIndex, int32 InNumRelevantMips)
{
	check((InSourceMipIndex >= 0) && (InSourceMipIndex < InNumRelevantMips));
	check((InDestinationMipIndex > InSourceMipIndex) && (InDestinationMipIndex < InNumRelevantMips));
	return ComputeMaxDeltasOffsetForMip(InSourceMipIndex, InNumRelevantMips) + InDestinationMipIndex - InSourceMipIndex - 1;
}

int32 ComputeMipToMipMaxDeltasCount(int32 InNumRelevantMips)
{
	int32 Count = 0;
	for (int32 MipIndex = 0; MipIndex < InNumRelevantMips - 1; ++MipIndex)
	{
		Count += InNumRelevantMips - 1 - MipIndex;
	}
	return Count;
}

#if WITH_EDITOR

int32 LandscapeMobileWeightTextureArray = 0;
static FAutoConsoleVariableRef CVarLandscapeMobileWeightTextureArray(
	TEXT("landscape.MobileWeightTextureArray"),
	LandscapeMobileWeightTextureArray,
	TEXT("Use Texture Arrays for weights on Mobile platforms"),
	ECVF_ReadOnly | ECVF_MobileShaderChange);

bool IsMobileWeightmapTextureArrayEnabled()
{
	return LandscapeMobileWeightTextureArray != 0;	
}
	
bool UseWeightmapTextureArray(EShaderPlatform InPlatform)
{
	return IsMobilePlatform(InPlatform) && (LandscapeMobileWeightTextureArray != 0);	
}
#endif //!WITH_EDITOR

FIntPoint FLandscapeComponent2DIndexerKeyFuncs::GetKey(ULandscapeComponent* InComponent)
{
	return InComponent->GetComponentKey();
}

FLandscapeComponent2DIndexer CreateLandscapeComponent2DIndexer(const ULandscapeInfo* InInfo)
{
	TArray<ULandscapeComponent*> AllValidComponents;
	InInfo->XYtoComponentMap.GenerateValueArray(AllValidComponents);
	return FLandscapeComponent2DIndexer(AllValidComponents);
}

int32 BlitHeightChannelsToUint16 (uint16* DestBuffer, const FBlitBuffer2DDesc& Dest, uint32* SrcBuffer, const FBlitBuffer2DDesc& Src, FIntRect ClipRect)
{
	check(Dest.Rect.Height() * Dest.Stride <= Dest.BufferSize);
	check(Src.Rect.Height() * Src.Stride <= Src.BufferSize);
	FIntRect BlitRect = Dest.Rect;
	BlitRect.Clip(Src.Rect);
	BlitRect.Clip(ClipRect);
	if (BlitRect.IsEmpty())
	{
		return 0;
	}

	FIntPoint ReadOffset = BlitRect.Min - Src.Rect.Min;
	FIntPoint WriteOffset = BlitRect.Min - Dest.Rect.Min;
	FIntPoint BlitSize = BlitRect.Size();

	for (int32 Y = BlitRect.Min.Y; Y < BlitRect.Max.Y; ++Y)
	{
		// Set up the pointers that describe the start and end of each scanline to copy.
		int32 SrcY = Y - Src.Rect.Min.Y;
		uint32* Read = SrcBuffer + (SrcY * Src.Stride) + ReadOffset.X;
		uint32* ReadEnd = Read + BlitSize.X;
		int32 DestY = Y - Dest.Rect.Min.Y;
		uint16* Write = DestBuffer + (DestY * Dest.Stride) + WriteOffset.X;
		uint16* WriteEnd = Write + BlitSize.X;

		check(Read >= SrcBuffer);
		check(ReadEnd <= SrcBuffer + (Src.Stride * Src.BufferSize));
		check(Read <= ReadEnd);
		check(Write >= DestBuffer);
		check(WriteEnd <= DestBuffer + Dest.BufferSize);
		check(Write <= WriteEnd);

		for (; Read < ReadEnd && Write < WriteEnd; ++Read, ++Write)
		{
			FColor HeightAndNormal(*Read);
			uint16 HeightValue = (static_cast<uint16>(HeightAndNormal.R) << 8) | static_cast<uint16>(HeightAndNormal.G);
			*Write = HeightValue;
		}
		check(Read == ReadEnd && Write == WriteEnd);
	}
	return BlitRect.Area();
};

} // end namespace UE::Landscape::Private