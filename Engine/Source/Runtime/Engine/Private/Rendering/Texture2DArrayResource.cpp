// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Texture2DArrayResource.cpp: Implementation of FTexture2DArrayResource used  by streamable UTexture2DArray.
=============================================================================*/

#include "Rendering/Texture2DArrayResource.h"
#include "EngineLogs.h"
#include "Engine/Texture2DArray.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "RHICommandList.h"

static const FName NAME_FTexture2DArrayResource("FTexture2DArrayResource");

//*****************************************************************************
//************************* FTexture2DArrayResource ***************************
//*****************************************************************************

FTexture2DArrayResource::FTexture2DArrayResource(UTexture2DArray* InOwner, const FStreamableRenderResourceState& InState) 
: FStreamableTextureResource(InOwner, InOwner->GetPlatformData(), InState, false)
{
	AddressU = InOwner->AddressX == TA_Wrap ? AM_Wrap : (InOwner->AddressX == TA_Clamp ? AM_Clamp : AM_Mirror);
	AddressV = InOwner->AddressY == TA_Wrap ? AM_Wrap : (InOwner->AddressY == TA_Clamp ? AM_Clamp : AM_Mirror);
	AddressW = InOwner->AddressZ == TA_Wrap ? AM_Wrap : (InOwner->AddressZ == TA_Clamp ? AM_Clamp : AM_Mirror);
	
	//
	// All resource requests assume LOD bias is baked in - however GetMipData doesn't, and we don't want to grab
	// that data if we don't have to. LODCountToAssetFirstLODIdx() is the index with LODBias, and RequestedFirstLODIdx()
	// isn't. (LODCountToAssetFirstLODIdx = RequestedFirstLODIdx + AssetLODBias).
	//
	if (InOwner->GetMipData(State.LODCountToAssetFirstLODIdx(State.NumRequestedLODs), AllMipsData) == false)
	{
		// This is fatal as we will crash trying to upload the data below, this way we crash at the cause.
		UE_LOGF(LogTexture, Fatal, "Corrupt texture [%ls]! Unable to load mips (bulk data missing)", *TextureName.ToString());
		return;
	}
	
	// AllMipsData has NumRequestedLODs - (GetNumMipsInTail() - 1)
	{
		// If zero, then it's unpacked which means there's 1 mip in the tail.
		const int32 MipsInTail = PlatformData->GetNumMipsInTail() ? PlatformData->GetNumMipsInTail() : 1;
		const int32 MipCountLostDueToPacking = MipsInTail - 1;
		check(AllMipsData.Num() == State.NumRequestedLODs - MipCountLostDueToPacking);
	}
}

FTexture2DArrayResource::FTexture2DArrayResource(UTexture2DArray* InOwner, const FTexture2DArrayResource* InProxiedResource)
	: FStreamableTextureResource(InOwner, InProxiedResource->PlatformData, FStreamableRenderResourceState(), false)
	, ProxiedResource(InProxiedResource)
{
}

void FTexture2DArrayResource::CreateTexture(FRHICommandListBase& RHICmdList)
{
	TArrayView<const FTexture2DMipMap*> MipsViewPostLODBias = GetPlatformMipsView();
	const FTexture2DMipMap& FirstMip = *MipsViewPostLODBias[State.RequestedFirstLODIdx()];

	const FString Name = TextureName.ToString();

	FRHITextureCreateDesc CreateDesc =
		FRHITextureCreateDesc::Create2DArray(*Name, FirstMip.SizeX, FirstMip.SizeY, FirstMip.SizeZ, PixelFormat)
		.SetNumMips(State.NumRequestedLODs)
		.SetFlags(CreationFlags)
		.SetExtData(PlatformData->GetExtData())
		.SetClassName(NAME_FTexture2DArrayResource)
		.SetOwnerName(GetOwnerName());

	// GetTextureData runs synchronously inside CreateTexture, so AllMipsData can be emptied below.
	const FRHITextureDataProvider DataProvider(
		[this](FRHITextureSubresourceIndex Subresource) { return GetTextureData(Subresource); },
		[this](FRHITextureSubresourceIndex Subresource) { DiscardTextureData(Subresource); });

	if (AllMipsData.Num() > 0)
	{
		CreateDesc.SetInitActionDataProvider(&DataProvider);
	}

	TextureRHI = RHICmdList.CreateTexture(CreateDesc);

	AllMipsData.Empty();
}

uint64 FTexture2DArrayResource::GetPlatformMipsSize(uint32 NumMips) const
{
	if (PlatformData && NumMips > 0)
	{
		const FIntPoint MipExtents = CalcMipMapExtent(SizeX, SizeY, PixelFormat, State.LODCountToFirstLODIdx(NumMips));

		const FRHITextureDesc Desc =
			FRHITextureCreateDesc::Create2DArray(TEXT("Temp"), MipExtents, SizeZ, PixelFormat)
			.SetNumMips(NumMips)
			.SetFlags(CreationFlags)
			.SetExtData(PlatformData->GetExtData());

		return RHICalcTexturePlatformSize(Desc).Size;
	}

	return 0;
}

void FTexture2DArrayResource::InitRHI(FRHICommandListBase& RHICmdList)
{
	if (ProxiedResource)
	{
		ResolvePendingTextureReference();
		TextureRHI = ProxiedResource->TextureRHI;
		RHICmdList.UpdateTextureReference(TextureReferenceRHI, TextureRHI);
		SamplerStateRHI = ProxiedResource->SamplerStateRHI;
		DeferredPassSamplerStateRHI = ProxiedResource->DeferredPassSamplerStateRHI;
	}
	else
	{
		FStreamableTextureResource::InitRHI(RHICmdList);
	}
}

FRHITextureDataProvider::FSubresourceData FTexture2DArrayResource::GetTextureData(FRHITextureSubresourceIndex Subresource) const
{
	FRHITextureDataProvider::FSubresourceData Result;

	if (!AllMipsData.IsValidIndex(Subresource.MipIndex))
	{
		return Result;
	}

	const uint32 ArrayCount = SizeZ;
	const FMemoryView MipView = AllMipsData[Subresource.MipIndex].GetView();
	const uint64 ArraySliceDataSize = MipView.GetSize() / ArrayCount;
	const FMemoryView SliceMipDataView = MipView.Mid(Subresource.ArrayIndex * ArraySliceDataSize, ArraySliceDataSize);

	// AllMipsData is indexed relative to the requested LOD range, GetPlatformMip() over the full post-LODBias range.
	const FTexture2DMipMap& MipMap = *GetPlatformMip(State.RequestedFirstLODIdx() + Subresource.MipIndex);

	const int32 BlockSizeX = GPixelFormats[PixelFormat].BlockSizeX;
	const int32 BlockBytes = GPixelFormats[PixelFormat].BlockBytes;

	// PVRTC pads to a 2x2 block minimum and a packed tail holds several mips, so neither is plainly row-pitched.
	// Report no pitch so the RHI copies them verbatim.
	const bool bPVRTC = (PixelFormat == PF_PVRTC2 || PixelFormat == PF_PVRTC4);
	const bool bPackedMipTail = (PlatformData->GetNumMipsInTail() > 1) && (Subresource.MipIndex == AllMipsData.Num() - 1);
	const bool bOpaqueLayout = bPVRTC || bPackedMipTail;

	Result.Data     = SliceMipDataView.GetData();
	Result.Size     = SliceMipDataView.GetSize();
	Result.RowPitch = bOpaqueLayout ? 0 : FMath::DivideAndRoundUp<int32>(MipMap.SizeX, BlockSizeX) * BlockBytes;
	return Result;
}

void FTexture2DArrayResource::DiscardTextureData(FRHITextureSubresourceIndex Subresource)
{
	// Slices of a mip share one buffer, so it can only be reclaimed once the last slice has been served.
	if (Subresource.ArrayIndex == (int32)SizeZ - 1 && AllMipsData.IsValidIndex(Subresource.MipIndex))
	{
		AllMipsData[Subresource.MipIndex].Reset();
	}
}
