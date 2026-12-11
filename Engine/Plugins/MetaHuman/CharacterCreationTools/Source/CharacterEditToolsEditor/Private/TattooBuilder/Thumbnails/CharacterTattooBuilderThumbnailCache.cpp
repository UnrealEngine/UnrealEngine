// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/Thumbnails/CharacterTattooBuilderThumbnailCache.h"

#include "TattooBuilder/CharacterTattooBuilderThumbnailPasses.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "TextureCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::CharacterEditToolsEditor::Tattoo::ThumbnailPrivate
{
	/**
	 * Resident LOD count InTexture needs so its top resident mip is at least InSize on its longer side (all LODs when even the
	 * largest is smaller). Returns 0 when the texture does not stream.
	 */
	static int32 GetRequiredResidentLODs(const UTexture2D& InTexture, int32 InSize)
	{
		const FStreamableRenderResourceState State = InTexture.GetStreamableResourceState();
		if (!State.IsValid() || State.MaxNumLODs <= 0)
		{
			return 0;
		}
		const int32 LargestLODSize = FMath::Max(FMath::Max(InTexture.GetSizeX(), InTexture.GetSizeY()) >> State.AssetLODBias, 1);
		int32 SkippedLODs = 0;
		while (SkippedLODs + 1 < State.MaxNumLODs && (LargestLODSize >> (SkippedLODs + 1)) >= InSize)
		{
			++SkippedLODs;
		}
		return State.MaxNumLODs - SkippedLODs;
	}

	static TAutoConsoleVariable<int32> CVarThumbnailBackend(
		TEXT("CharacterEditTools.TattooBuilder.ThumbnailBackend"),
		0,
		TEXT("Tattoo builder gallery thumbnails of presets without an authored thumbnail: 0 = auto (GPU when available), 1 = CPU, 2 = GPU."),
		ECVF_Default);

	static bool IsReadablePlatformFormat(EPixelFormat InFormat)
	{
		return InFormat == PF_B8G8R8A8 || InFormat == PF_R8G8B8A8;
	}

	/** InArtwork's top mip as an FImage: the editor source, else uncompressed platform data (transient textures). */
	static bool ReadArtwork(TNotNull<UTexture2D*> InArtwork, FImage& OutImage)
	{
#if WITH_EDITORONLY_DATA
		if (InArtwork->GetPartial<FTextureBuildData>().Source.IsValid() && InArtwork->GetPartial<FTextureBuildData>().Source.GetMipImage(OutImage, 0))
		{
			if (OutImage.Format == ERawImageFormat::BGRA8 || OutImage.Format == ERawImageFormat::G8)
			{
				OutImage.GammaSpace = InArtwork->SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear;
			}
			return OutImage.SizeX > 0 && OutImage.SizeY > 0;
		}
#endif
		const FTexturePlatformData* PlatformData = InArtwork->GetPlatformData();
		if (!PlatformData || PlatformData->Mips.IsEmpty() || !IsReadablePlatformFormat(PlatformData->PixelFormat))
		{
			return false;
		}
		const FTexture2DMipMap& Mip = PlatformData->Mips[0];
		const int64 Bytes = int64(Mip.SizeX) * Mip.SizeY * 4;
		if (Mip.SizeX <= 0 || Mip.SizeY <= 0 || Mip.BulkData.GetBulkDataSize() < Bytes)
		{
			return false;
		}
		const void* Data = Mip.BulkData.LockReadOnly();
		if (!Data)
		{
			Mip.BulkData.Unlock();
			return false;
		}
		OutImage.Init(Mip.SizeX, Mip.SizeY, ERawImageFormat::BGRA8, InArtwork->SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
		FMemory::Memcpy(OutImage.RawData.GetData(), Data, Bytes);
		Mip.BulkData.Unlock();
		if (PlatformData->PixelFormat == PF_R8G8B8A8)
		{
			for (FColor& Pixel : OutImage.AsBGRA8())
			{
				Swap(Pixel.R, Pixel.B);
			}
		}
		return true;
	}
}

FCharacterTattooBuilderThumbnailCache::FCharacterTattooBuilderThumbnailCache(EBackend InBackend, int32 InSize, int32 InCapacity)
	: Backend(InBackend)
	, Size(FMath::Clamp(InSize, 8, 1024))
	, Capacity(FMath::Max(1, InCapacity))
{
}

void FCharacterTattooBuilderThumbnailCache::GetContentRect(int32 InSourceW, int32 InSourceH, int32 InSize, FIntPoint& OutMin, FIntPoint& OutSize)
{
	// Same as AddTattooThumbnailDownsamplePass: fit the aspect inside the square, centred.
	const double Fit = FMath::Min(double(InSize) / FMath::Max(1, InSourceW), double(InSize) / FMath::Max(1, InSourceH));
	OutSize = FIntPoint(FMath::Clamp(FMath::RoundToInt32(InSourceW * Fit), 1, InSize), FMath::Clamp(FMath::RoundToInt32(InSourceH * Fit), 1, InSize));
	OutMin = FIntPoint((InSize - OutSize.X) / 2, (InSize - OutSize.Y) / 2);
}

bool FCharacterTattooBuilderThumbnailCache::MakeCPUPixels(UTexture2D* InArtwork, int32 InSize, TArray<FColor>& OutPixels)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::ThumbnailPrivate;
	if (!InArtwork || InSize <= 0)
	{
		return false;
	}
	FImage Source;
	if (!ReadArtwork(InArtwork, Source))
	{
		return false;
	}
	FImage Linear;
	Source.CopyTo(Linear, ERawImageFormat::RGBA32F, EGammaSpace::Linear);

	FIntPoint ContentMin;
	FIntPoint ContentSize;
	GetContentRect(Linear.SizeX, Linear.SizeY, InSize, ContentMin, ContentSize);
	FImage Content(ContentSize.X, ContentSize.Y, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	FImageCore::ResizeImage(Linear, Content, FImageCore::EResizeImageFilter::Box);

	FImage Square(InSize, InSize, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	FMemory::Memzero(Square.RawData.GetData(), Square.RawData.Num());
	const TArrayView64<FLinearColor> SquarePixels = Square.AsRGBA32F();
	const TArrayView64<FLinearColor> ContentPixels = Content.AsRGBA32F();
	for (int32 Y = 0; Y < ContentSize.Y; ++Y)
	{
		for (int32 X = 0; X < ContentSize.X; ++X)
		{
			FLinearColor Pixel = ContentPixels[int64(Y) * ContentSize.X + X];
			Pixel.A = FMath::Clamp(Pixel.A, 0.f, 1.f);
			SquarePixels[int64(ContentMin.Y + Y) * InSize + ContentMin.X + X] = Pixel;
		}
	}
	FImage Encoded;
	Square.CopyTo(Encoded, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	const TArrayView64<FColor> EncodedPixels = Encoded.AsBGRA8();
	OutPixels.SetNumUninitialized(InSize * InSize);
	FMemory::Memcpy(OutPixels.GetData(), EncodedPixels.GetData(), OutPixels.Num() * sizeof(FColor));
	return true;
}

UTexture2D* FCharacterTattooBuilderThumbnailCache::MakeCPU(UTexture2D* InArtwork, int32 InSize)
{
	TArray<FColor> Pixels;
	if (!MakeCPUPixels(InArtwork, InSize, Pixels))
	{
		return nullptr;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(InSize, InSize, PF_B8G8R8A8, NAME_None,
		TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor)));
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = true;
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	Texture->NeverStream = true;
	Texture->LODGroup = TEXTUREGROUP_UI;
	Texture->UpdateResource();
	return Texture;
}

UTextureRenderTarget2D* FCharacterTattooBuilderThumbnailCache::MakeGPU(UTexture2D* InArtwork, int32 InSize)
{
	if (!InArtwork || InSize <= 0 || !UE::CharacterEditTools::Shaders::IsTattooThumbnailShadersAvailable())
	{
		return nullptr;
	}
	if (InArtwork->IsCompiling())
	{
		FTextureCompilingManager::Get().FinishCompilation({ InArtwork });
	}
	// The pass samples the resident top mip: stream in only the mips down to the thumbnail size so it is never blurry,
	// without loading the full chain of a large artwork.
	const int32 RequiredResidentLODs = UE::CharacterEditToolsEditor::Tattoo::ThumbnailPrivate::GetRequiredResidentLODs(*InArtwork, InSize);
	if (InArtwork->GetStreamableResourceState().NumResidentLODs < RequiredResidentLODs)
	{
		InArtwork->StreamIn(RequiredResidentLODs, /*bHighPrio*/ true);
		InArtwork->WaitForStreaming();
	}
	FTextureResource* SourceResource = InArtwork->GetResource();
	if (!SourceResource)
	{
		return nullptr;
	}

	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Target->ClearColor = FLinearColor::Transparent;
	// sRGB R8G8B8A8 for Slate; the pass writes a linear R8G8B8A8 UAV texture and copies it in (typed RGBA8 UAV writes work everywhere).
	Target->InitCustomFormat(InSize, InSize, PF_R8G8B8A8, /*bInForceLinearGamma*/ false);
	Target->UpdateResourceImmediate(/*bClearRenderTarget*/ true);
	FTextureRenderTargetResource* TargetResource = Target->GameThread_GetRenderTargetResource();
	if (!TargetResource)
	{
		return nullptr;
	}
	const bool bSourceSRGB = InArtwork->SRGB;
	ENQUEUE_RENDER_COMMAND(TattooThumbnail)([SourceResource, TargetResource, bSourceSRGB](FRHICommandListImmediate& InRHICmdList)
	{
		FRHITexture* SourceRHI = SourceResource->TextureRHI.GetReference();
		FRHITexture* TargetRHI = TargetResource->GetRenderTargetTexture();
		if (!SourceRHI || !TargetRHI)
		{
			return;
		}
		FRDGBuilder GraphBuilder(InRHICmdList, RDG_EVENT_NAME("TattooThumbnail"));
		FRDGTextureRef Source = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(SourceRHI, TEXT("TattooBuilder.ThumbnailSource")));
		FRDGTextureRef Destination = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TargetRHI, TEXT("TattooBuilder.ThumbnailTarget")));
		UE::CharacterEditTools::Shaders::AddTattooThumbnailDownsamplePass(GraphBuilder, Source, bSourceSRGB, Destination);
		GraphBuilder.SetTextureAccessFinal(Destination, ERHIAccess::SRVMask);
		GraphBuilder.Execute();
	});
	return Target;
}

bool FCharacterTattooBuilderThumbnailCache::ReadPixels(UTextureRenderTarget2D* InTarget, TArray<FColor>& OutPixels)
{
	FTextureRenderTargetResource* Resource = InTarget ? InTarget->GameThread_GetRenderTargetResource() : nullptr;
	if (!Resource)
	{
		return false;
	}
	FlushRenderingCommands();
	FReadSurfaceDataFlags Flags(RCM_UNorm, CubeFace_MAX);
	Flags.SetLinearToGamma(false);
	return Resource->ReadPixels(OutPixels, Flags);
}

FCharacterTattooBuilderThumbnailCache::EBackend FCharacterTattooBuilderThumbnailCache::GetResolvedBackend() const
{
	EBackend Resolved = Backend;
	if (Resolved == EBackend::Auto)
	{
		const int32 Override = UE::CharacterEditToolsEditor::Tattoo::ThumbnailPrivate::CVarThumbnailBackend.GetValueOnGameThread();
		Resolved = Override == 1 ? EBackend::CPU : EBackend::GPU;
	}
	if (Resolved == EBackend::GPU && !UE::CharacterEditTools::Shaders::IsTattooThumbnailShadersAvailable())
	{
		Resolved = EBackend::CPU;
	}
	return Resolved;
}

UTexture* FCharacterTattooBuilderThumbnailCache::Get(UTexture2D* InArtwork)
{
	if (!InArtwork)
	{
		return nullptr;
	}
	FGuid ArtworkSourceId;
#if WITH_EDITORONLY_DATA
	const FTextureSource& ArtworkSource = InArtwork->GetPartial<FTextureBuildData>().Source;
	if (ArtworkSource.IsValid())
	{
		ArtworkSourceId = ArtworkSource.GetId();
	}
#endif
	const void* ResourceIdentity = InArtwork->GetResource();
	const bool bSRGB = InArtwork->SRGB;
	const FObjectKey Key(InArtwork);
	if (FEntry* Existing = Entries.Find(Key))
	{
		if (Existing->Artwork.Get() == InArtwork && Existing->Thumbnail && Existing->ArtworkSourceId == ArtworkSourceId
			&& Existing->ResourceIdentity == ResourceIdentity && Existing->bSRGB == bSRGB)
		{
			Existing->LastUse = ++UseCounter;
			return Existing->Thumbnail;
		}
		Entries.Remove(Key);
	}

	UTexture* Thumbnail = nullptr;
	if (GetResolvedBackend() == EBackend::GPU)
	{
		Thumbnail = MakeGPU(InArtwork, Size);
	}
	if (!Thumbnail)
	{
		Thumbnail = MakeCPU(InArtwork, Size);
	}
	if (!Thumbnail && GetResolvedBackend() == EBackend::CPU)
	{
		// The CPU can't read compressed platform data without a source: the GPU still can.
		Thumbnail = MakeGPU(InArtwork, Size);
	}
	if (!Thumbnail)
	{
		return nullptr;
	}
	FEntry& Entry = Entries.Add(Key);
	Entry.Artwork = InArtwork;
	Entry.Thumbnail = Thumbnail;
	Entry.ArtworkSourceId = ArtworkSourceId;
	Entry.ResourceIdentity = ResourceIdentity;
	Entry.bSRGB = bSRGB;
	Entry.LastUse = ++UseCounter;
	Evict();
	return Thumbnail;
}

bool FCharacterTattooBuilderThumbnailCache::Contains(const UTexture2D* InArtwork) const
{
	return InArtwork && Entries.Contains(FObjectKey(InArtwork));
}

bool FCharacterTattooBuilderThumbnailCache::IsThumbnailCurrent(const UTexture2D* InArtwork) const
{
	if (!InArtwork)
	{
		return false;
	}
	const FEntry* Existing = Entries.Find(FObjectKey(InArtwork));
	if (!Existing || Existing->Artwork.Get() != InArtwork || !Existing->Thumbnail)
	{
		return false;
	}
	FGuid ArtworkSourceId;
#if WITH_EDITORONLY_DATA
	const FTextureSource& ArtworkSource = InArtwork->GetPartial<FTextureBuildData>().Source;
	if (ArtworkSource.IsValid())
	{
		ArtworkSourceId = ArtworkSource.GetId();
	}
#endif
	return Existing->ArtworkSourceId == ArtworkSourceId && Existing->ResourceIdentity == InArtwork->GetResource() && Existing->bSRGB == InArtwork->SRGB;
}

bool FCharacterTattooBuilderThumbnailCache::ShouldRetry(const UTexture2D* InArtwork) const
{
	if (!InArtwork)
	{
		return false;
	}
	return InArtwork->IsCompiling();
}

void FCharacterTattooBuilderThumbnailCache::Reset()
{
	Entries.Reset();
}

int64 FCharacterTattooBuilderThumbnailCache::GetResidentBytes() const
{
	return int64(Entries.Num()) * Size * Size * 4;
}

void FCharacterTattooBuilderThumbnailCache::Evict()
{
	while (Entries.Num() > Capacity)
	{
		FObjectKey Oldest;
		uint64 OldestUse = MAX_uint64;
		for (const TPair<FObjectKey, FEntry>& Pair : Entries)
		{
			if (Pair.Value.LastUse < OldestUse)
			{
				OldestUse = Pair.Value.LastUse;
				Oldest = Pair.Key;
			}
		}
		Entries.Remove(Oldest);
	}
}

void FCharacterTattooBuilderThumbnailCache::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<FObjectKey, FEntry>& Pair : Entries)
	{
		Collector.AddReferencedObject(Pair.Value.Thumbnail);
	}
}

FString FCharacterTattooBuilderThumbnailCache::GetReferencerName() const
{
	return TEXT("FCharacterTattooBuilderThumbnailCache");
}

int32 FCharacterTattooBuilderThumbnailCache::Num() const
{
	return Entries.Num();
}
