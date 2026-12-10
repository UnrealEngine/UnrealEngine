// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Texture2DResource.cpp: Implementation of FTexture2DResource used  by streamable UTexture2D.
=============================================================================*/

#include "Rendering/Texture2DResource.h"
#include "Texture2DMipMap.h"
#include "RHIResources.h"
#include "RenderAssetsLogs.h"
#include "Engine/Texture2D.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "Containers/ResourceArray.h"

const static FName NAME_FTexture2DResource("FTexture2DResource");

// TODO Only adding this setting to allow backwards compatibility to be forced.  The default
// behavior is to NOT do this.  This variable should be removed in the future.  #ADDED 4.13
static TAutoConsoleVariable<int32> CVarForceHighestMipOnUITexturesEnabled(
	TEXT("r.ForceHighestMipOnUITextures"),
	0,
	TEXT("If set to 1, texutres in the UI Group will have their highest mip level forced."),
	ECVF_RenderThreadSafe);

/**
 * Minimal initialization constructor.
 *
 * @param InOwner			UTexture2D which this FTexture2DResource represents.
 * @param InState			
 */
FTexture2DResource::FTexture2DResource(UTexture2D* InOwner, const FStreamableRenderResourceState& InState)
	: FStreamableTextureResource(InOwner, InOwner->GetPlatformData(), InState, true)
{
	InitRHIMipData.AcquireMipData(InOwner, this, InState);
	CacheSamplerStateInitializer(InOwner);
}

FTexture2DResource::FTexture2DResource(UTexture2D* InOwner, const FTexture2DResource* InProxiedResource)
	: FStreamableTextureResource(InOwner, InProxiedResource->PlatformData, FStreamableRenderResourceState(), true)
	, ProxiedResource(InProxiedResource)
{
	CacheSamplerStateInitializer(InOwner);
}

/**
 * Destructor, freeing MipData in the case of resource being destroyed without ever 
 * having been initialized by the rendering thread via InitRHI.
 */
FTexture2DResource::~FTexture2DResource()
{
}

void FTexture2DResource::CacheSamplerStateInitializer(const UTexture2D* InOwner)
{
	float DefaultMipBias = 0;
	if (PlatformData && LODGroup == TEXTUREGROUP_UI && CVarForceHighestMipOnUITexturesEnabled.GetValueOnAnyThread() > 0)
	{
		DefaultMipBias = -PlatformData->Mips.Num();
	}

	// Set FStreamableTextureResource sampler state settings as it is UTexture2D specific.
	AddressU = InOwner->AddressX == TA_Wrap ? AM_Wrap : (InOwner->AddressX == TA_Clamp ? AM_Clamp : AM_Mirror);
	AddressV = InOwner->AddressY == TA_Wrap ? AM_Wrap : (InOwner->AddressY == TA_Clamp ? AM_Clamp : AM_Mirror);
	MipBias = UTexture2D::GetGlobalMipMapLODBias() + DefaultMipBias;
}

void FTexture2DResource::InitRHI(FRHICommandListBase& RHICmdList)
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

void FTexture2DResource::CreateTexture(FRHICommandListBase& RHICmdList)
{
	const int32 RequestedMipIdx = State.RequestedFirstLODIdx();
	const FTexture2DMipMap* RequestedMip = GetPlatformMip(RequestedMipIdx);
	const FString Name = TextureName.ToString();

	FRHITextureCreateDesc Desc =
		FRHITextureCreateDesc::Create2D(*Name, RequestedMip->SizeX, RequestedMip->SizeY, PixelFormat)
		.SetNumMips(State.NumRequestedLODs)
		.SetFlags(CreationFlags)
		.SetExtData(PlatformData->GetExtData())
		.SetClassName(NAME_FTexture2DResource)
		.SetOwnerName(GetOwnerName());

	// Created with just the requested LODs, so the RHI's mip 0 is the requested first LOD.
	const int32 ResourceMipOffset = State.RequestedFirstLODIdx();

	const FRHITextureDataProvider DataProvider(
		[this, ResourceMipOffset](FRHITextureSubresourceIndex Subresource) { return GetTextureData(Subresource, ResourceMipOffset); },
		[this, ResourceMipOffset](FRHITextureSubresourceIndex Subresource) { DiscardTextureData(Subresource, ResourceMipOffset); });

	Desc.SetInitActionDataProvider(&DataProvider);

	TextureRHI = RHICmdList.CreateTexture(Desc);
}

#if PLATFORM_SUPPORTS_VIRTUAL_TEXTURES
void FTexture2DResource::CreatePartiallyResidentTexture(FRHICommandListBase& RHICmdList)
{
	const FString Name = TextureName.ToString();
	const int32 CurrentFirstMip = State.RequestedFirstLODIdx();

	check(bUsePartiallyResidentMips);

	FRHITextureCreateDesc Desc =
		FRHITextureCreateDesc::Create2D(*Name, SizeX, SizeY, PixelFormat)
		.SetNumMips(State.MaxNumLODs)
		.SetFlags(CreationFlags | ETextureCreateFlags::Virtual)
		.SetFirstVirtualMipLevel(CurrentFirstMip)
		.SetExtData(PlatformData->GetExtData())
		.SetClassName(NAME_FTexture2DResource)
		.SetOwnerName(GetOwnerName());

	// Created with the whole mip chain, so the RHI's mip indices are already resource mip indices.
	const FRHITextureDataProvider DataProvider(
		[this](FRHITextureSubresourceIndex Subresource) { return GetTextureData(Subresource, 0); },
		[this](FRHITextureSubresourceIndex Subresource) { DiscardTextureData(Subresource, 0); });

	Desc.SetInitActionDataProvider(&DataProvider);

	TextureRHI = RHICmdList.CreateTexture(Desc);
}
#endif

FRHITextureDataProvider::FSubresourceData FTexture2DResource::GetTextureData(FRHITextureSubresourceIndex Subresource, int32 ResourceMipOffset)
{
	const int32 ResourceMipIdx = Subresource.MipIndex + ResourceMipOffset;

	FRHITextureDataProvider::FSubresourceData Result;
	if (!InitRHIMipData.Data.IsValidIndex(ResourceMipIdx) || InitRHIMipData.Data[ResourceMipIdx] == nullptr)
	{
		return Result;
	}

	const FMipData::FMipSizeInfo& SizeInfo = InitRHIMipData.MipSizeInfo[ResourceMipIdx];

	uint32 RowPitch = 0;
	const uint32 TightPackedSize = CalculateTightPackedMipSize(SizeInfo.SizeX, SizeInfo.SizeY, PixelFormat, RowPitch);

	// For offline-processed textures the serialized size is the platform-tiled size, not the tight-packed one.
	const uint64 DataSize = (SizeInfo.DataSize > 0) ? (uint64)SizeInfo.DataSize : (uint64)TightPackedSize;

#if !WITH_EDITORONLY_DATA
	// Offline-processed mips are platform-tiled, so their serialized size legitimately differs.
	UE_CLOGF(!EnumHasAnyFlags(CreationFlags, TexCreate_OfflineProcessed) && (uint64)SizeInfo.DataSize != (uint64)TightPackedSize,
		LogTextureUpload, Warning,
		"Texture '%ls' mip %d: serialized size %llu doesn't match calculated size %u (%dx%d, format %d)",
		*TextureName.ToString(), ResourceMipIdx, (uint64)SizeInfo.DataSize, TightPackedSize, SizeInfo.SizeX, SizeInfo.SizeY, (int32)PixelFormat);
#endif

	Result.Data     = InitRHIMipData.Data[ResourceMipIdx];
	Result.Size     = DataSize;
	Result.RowPitch = RowPitch;
	return Result;
}

void FTexture2DResource::DiscardTextureData(FRHITextureSubresourceIndex Subresource, int32 ResourceMipOffset)
{
	const int32 ResourceMipIdx = Subresource.MipIndex + ResourceMipOffset;
	if (InitRHIMipData.Data.IsValidIndex(ResourceMipIdx) && InitRHIMipData.Data[ResourceMipIdx])
	{
		InitRHIMipData.FreeMip(ResourceMipIdx);
	}
}

uint64 FTexture2DResource::GetPlatformMipsSize(uint32 NumMips) const
{
	if (PlatformData && NumMips > 0)
	{
		FRHICalcTextureSizeResult Result{};

#if PLATFORM_SUPPORTS_VIRTUAL_TEXTURES
		// Must be consistent with the logic in FStreamableTextureResource::InitRHI
		if (bUsePartiallyResidentMips && (!IsPartiallyResidentReducedMemoryEnabled() || NumMips > State.NumNonStreamingLODs))
		{
			const FRHITextureDesc Desc =
				FRHITextureCreateDesc::Create2D(TEXT("Temp"), SizeX, SizeY, PixelFormat)
				.SetNumMips(State.MaxNumLODs)
				.SetFlags(CreationFlags | TexCreate_Virtual);

			Result = RHICalcTexturePlatformSize(Desc, State.LODCountToFirstLODIdx(NumMips));
		}
		else
#endif
		{
			const FIntPoint MipExtents = CalcMipMapExtent(SizeX, SizeY, PixelFormat, State.RequestedFirstLODIdx());

			const FRHITextureDesc Desc =
				FRHITextureCreateDesc::Create2D(TEXT("Temp"), MipExtents, PixelFormat)
				.SetNumMips(NumMips)
				.SetFlags(CreationFlags)
				.SetExtData(PlatformData->GetExtData());

			Result = RHICalcTexturePlatformSize(Desc);
		}

		return Result.Size;
	}

	return 0;
}

uint32 FTexture2DResource::CalculateTightPackedMipSize(int32 MipSizeX, int32 MipSizeY, EPixelFormat PixelFormat, uint32& OutPitch)
{
	const FPixelFormatInfo& Format = GPixelFormats[PixelFormat];

	uint32 NumColumns = FMath::DivideAndRoundUp(MipSizeX, Format.BlockSizeX); // Num-of columns in the source data (in blocks)
	uint32 NumRows    = FMath::DivideAndRoundUp(MipSizeY, Format.BlockSizeY); // Num-of rows in the source data (in blocks)

	if (PixelFormat == PF_PVRTC2 || PixelFormat == PF_PVRTC4)
	{
		// PVRTC has minimum 2 blocks width and height
		NumColumns = FMath::Max<uint32>(NumColumns, 2);
		NumRows = FMath::Max<uint32>(NumRows, 2);
	}

	const uint32 SrcPitch   = NumColumns * Format.BlockBytes; // Num-of bytes per row in the source data
	const uint32 EffectiveSize = Format.BlockBytes * NumColumns * NumRows;

	OutPitch = SrcPitch;
	return EffectiveSize;
}

void FTexture2DResource::WarnRequiresTightPackedMip(int32 SizeX,int32 SizeY,EPixelFormat PixelFormat,
	uint32 Pitch)
{
	uint32 ExpectedPitch;
	uint32 ExpectedSize = CalculateTightPackedMipSize(SizeX,SizeY,PixelFormat,ExpectedPitch);

	if ( Pitch != 0 && Pitch != ExpectedPitch )
	{
		UE_LOGF(LogTexture,Warning,"Requires tight packed pitch, expected: %d (%dx%d = %d total), saw: %d",
			ExpectedPitch,SizeX,SizeY,ExpectedSize,Pitch);
	}
}

FTexture2DResource::FMipData::FMipData() = default;
FTexture2DResource::FMipData::FMipData(FMipData&&) = default;
FTexture2DResource::FMipData::~FMipData()
{
	// Make sure we're not leaking memory if InitRHI has never been called.
	ReleaseMipData();
}

void FTexture2DResource::FMipData::AcquireMipData(UTexture2D* InOwner, FTexture2DResource* InResource, const FStreamableRenderResourceState& InState)
{
	ReleaseMipData();

	TextureName = InResource->TextureName;

	// Retrieve initial mip data.
	Data.AddZeroed(InState.MaxNumLODs);
	MipSizeInfo.SetNum(InState.MaxNumLODs);
	PixelFormat = InResource->GetPixelFormat();

	int32 AssetFirstMipToLoad = InState.LODCountToAssetFirstLODIdx(InState.NumRequestedLODs);	// takes lod bias into account
	int32 LocalFirstMipToLoad = InState.LODCountToFirstLODIdx(InState.NumRequestedLODs);		// ignores bias

	TArray<int64, TInlineAllocator<MAX_TEXTURE_MIP_COUNT>> DataSize;
	DataSize.AddZeroed(InState.MaxNumLODs);
	InOwner->GetInitialMipData(
		AssetFirstMipToLoad,
		TArrayView<void*>(Data).RightChop(LocalFirstMipToLoad),
		TArrayView<int64>(DataSize).RightChop(LocalFirstMipToLoad));


	// Copy the mip size data and the allocated data size
	for (int32 MipIndex = 0; MipIndex < InState.MaxNumLODs; ++MipIndex)
	{
		const FTexture2DMipMap& MipMap = *InResource->GetPlatformMip(MipIndex);
		FMipSizeInfo& MipSizeInfoRef = MipSizeInfo[MipIndex];
		MipSizeInfoRef.SizeX = MipMap.SizeX;
		MipSizeInfoRef.SizeY = MipMap.SizeY;
		MipSizeInfoRef.DataSize = DataSize[MipIndex];
	}
}

void FTexture2DResource::FMipData::ReleaseMipData()
{
	for (void* DataAllocation : Data)
	{
		// free any mip data that was copied 
		FMemory::Free(DataAllocation);
	}
	Data.Reset();
	MipSizeInfo.Reset();
	PixelFormat = EPixelFormat::PF_Unknown;
}

void FTexture2DResource::FMipData::FreeMip(int32 MipIndex)
{
	if (!ensure(Data.IsValidIndex(MipIndex)))
	{
		return;
	}

	void*& DataAllocation = Data[MipIndex];
	FMemory::Free(DataAllocation);
	DataAllocation = nullptr;
}

void FTexture2DResource::FMipData::ApplyPostInitState(FRHICommandListBase& RHICmdList, const FStreamableRenderResourceState& InPostInitState, const FTextureRHIRef& InTextureRHI)
{
	const int32 RequestedMipIdx = InPostInitState.RequestedFirstLODIdx();
	int32 RHIMipOffset = InTextureRHI->GetDesc().NumMips - InPostInitState.NumRequestedLODs;

	// Read the resident mip-levels into the RHI texture.
	for (int32 RHIMipIdx = 0; RHIMipIdx < InPostInitState.NumRequestedLODs; ++RHIMipIdx)
	{
		const int32 ResourceMipIdx = RHIMipIdx + RequestedMipIdx;
		if (Data[ResourceMipIdx])
		{
			uint32 DestPitch = -1;
			uint64 Size = ~0ULL;
			void* TheMipData = RHICmdList.GetAsImmediate().LockTexture2D(InTextureRHI, RHIMipIdx + RHIMipOffset, RLM_WriteOnly, DestPitch, false /* bLockWithinMiptail */, true /* bFlushRHIThread */, &Size);
			//check(Size != ~0ULL);

			GetData(ResourceMipIdx, TheMipData, DestPitch, Size);
			RHICmdList.GetAsImmediate().UnlockTexture2D(InTextureRHI, RHIMipIdx + RHIMipOffset, false);
		}
	}
}

void FTexture2DResource::FMipData::GetData(uint32 MipIndex, void* Dest, uint32 DestPitch, uint64 DestSize)
{
	check(Data.IsValidIndex(MipIndex) && Data.Num() == MipSizeInfo.Num() && Data[MipIndex] != nullptr);
	const FMipData::FMipSizeInfo& SizeInfo = MipSizeInfo[MipIndex];

	uint32 SrcPitch;
	uint32 EffectiveSize = CalculateTightPackedMipSize(SizeInfo.SizeX, SizeInfo.SizeY, PixelFormat, SrcPitch);

	int64 DataSize = SizeInfo.DataSize;

	UE_LOGF(LogTextureUpload, Verbose, "Size: %dx%d , EffectiveSize=%d BulkDataSize=%lld , SrcPitch=%d DestPitch=%d Format=%d, DestSize=%lld",
		SizeInfo.SizeX, SizeInfo.SizeY,
		EffectiveSize, DataSize,
		SrcPitch, DestPitch, PixelFormat, DestSize);

	if ((uint64)DataSize > DestSize)
	{
		UE_LOGF(LogTextureUpload, Warning, "DestSize is reported smaller than BulkDataSize in upload! Either RHI is reporting wrong sizes or we are stomping memory! Size: %dx%d, EffectiveSize=%d, BulkDataSize=%lld, SrcPitch=%d, DestPitch=%d, Format=%d, DestSize=%lld",
			SizeInfo.SizeX, SizeInfo.SizeY,
			EffectiveSize, DataSize,
			SrcPitch, DestPitch, PixelFormat, DestSize);
		DataSize = DestSize; // don't overwrite memory
	}

	// for platforms that returned 0 pitch from Lock, we need to just use the bulk data directly, never do 
	// runtime block size checking, conversion, or the like
	if (DestPitch == 0)
	{
		FMemory::Memcpy(Dest, Data[MipIndex], DataSize);
	}
	else
	{
#if WITH_EDITORONLY_DATA
		// in Editor, Mip doesn't come from BulkData, it may be null
		// Data[] was set from Editor data
		// would be nice to check Data[MipIndex] size ! but it's not stored
		if (DataSize == 0)
		{
			DataSize = EffectiveSize;
		}
#endif

#if !WITH_EDITORONLY_DATA
		// only checking when !WITH_EDITORONLY_DATA ? because in Editor BulkDataSize == 0 , so not possible to check
		checkf((int64)EffectiveSize == DataSize,
			TEXT("Texture '%s', mip %d, has a DataSize [%lld] that doesn't match calculated size [%d]. Texture size %dx%d, format %d"),
			*TextureName.ToString(), MipIndex, DataSize, EffectiveSize, MipSizeInfo[0].SizeX, MipSizeInfo[0].SizeY, (int32)PixelFormat);
#endif

		// for platforms that returned 0 pitch from Lock, we need to just use the bulk data directly, never do 
		// runtime block size checking, conversion, or the like
		if (DestPitch == 0 || DestPitch == SrcPitch)
		{
			// checking Dest size before we memcpy would be nice!
			FMemory::Memcpy(Dest, Data[MipIndex], DataSize);
		}
		else
		{
			// Copy the texture data.
			CopyTextureData2D(Data[MipIndex], Dest, SizeInfo.SizeY, PixelFormat, SrcPitch, DestPitch);
		}
	}

	// Free data retrieved via GetCopy inside constructor.
	FreeMip(MipIndex);
}
