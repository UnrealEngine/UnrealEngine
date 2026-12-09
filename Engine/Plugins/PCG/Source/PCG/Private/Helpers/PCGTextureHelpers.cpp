// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGTextureHelpers.h"

#include "PCGContext.h"
#include "PCGTextureReadback.h"
#include "Data/PCGRenderTargetData.h"
#include "Data/PCGTextureData.h"

#include "RHIStaticStates.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h"

#include <atomic>

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace PCGTextureHelpers
{
	namespace Private
	{
		/** Maps an EPixelFormat to an ETextureSourceFormat. Returns TSF_Invalid if no direct mapping exists. */
		ETextureSourceFormat GetTextureSourceFormat(EPixelFormat InFormat)
		{
			switch (InFormat)
			{
			case PF_G8:              return TSF_G8;
			case PF_B8G8R8A8:        return TSF_BGRA8;
			case PF_G16:             return TSF_G16;
			case PF_R16F:            return TSF_R16F;
			case PF_FloatRGBA:       return TSF_RGBA16F;
			case PF_R32_FLOAT:       return TSF_R32F;
			case PF_A32B32G32R32F:   return TSF_RGBA32F;
			default:                 return TSF_Invalid;
			}
		}

		/** Returns a readback-compatible EPixelFormat for the given input format.
		 * Prefers the input format when it supports UAV and has a direct ETextureSourceFormat mapping.
		 * Falls back to a format at matching precision and channel count otherwise.
		 */
		EPixelFormat GetReadbackFormat(EPixelFormat InFormat)
		{
			if (UE::PixelFormat::HasCapabilities(InFormat, EPixelFormatCapabilities::UAV) && GetTextureSourceFormat(InFormat) != TSF_Invalid)
			{
				return InFormat;
			}

			// Fallback: pick a format with matching precision. ETextureSourceFormat has no 2-channel entries, so 2/3-channel formats are promoted to 4-channel.
			const FPixelFormatInfo& FormatInfo = GPixelFormats[InFormat];
			const int32 BytesPerComponent = FormatInfo.BlockBytes / FMath::Max(FormatInfo.NumComponents, 1);

			if (BytesPerComponent >= 4)
			{
				// 32-bit
				return (FormatInfo.NumComponents <= 1) ? PF_R32_FLOAT : PF_A32B32G32R32F;
			}
			else if (BytesPerComponent >= 2 || IsFloatFormat(InFormat) || IsHDR(InFormat))
			{
				// 16-bit
				return (FormatInfo.NumComponents <= 1) ? PF_R16F : PF_FloatRGBA;
			}
			else
			{
				// 8-bit
				return (FormatInfo.NumComponents <= 1) ? PF_G8 : PF_B8G8R8A8;
			}
		}

#if WITH_EDITOR
		/** Sets compression and color space settings on a texture to match its source format.
		 * TC_Default uses LDR compression which is lossy for HDR and grayscale formats.
		 */
		void ApplyCompressionSettings(UTexture2D& Texture, ETextureSourceFormat InFormat)
		{
			// The readback data is always linear: the readback samples the source through its SRV (which decodes sRGB sources) and writes
			// to a non-sRGB target. sRGB must be off for every format, otherwise readers (e.g. AssetUtils::ReadTexture for BGRA8/G8, or
			// sampling) would decode the already linear values a second time.
			Texture.SRGB = false;

			switch (InFormat)
			{
			// Uncompressed formats are preferred because BC6H is RGB-only and discards the alpha channel.
			case TSF_RGBA16F:
				Texture.CompressionSettings = TC_HDR;
				break;
			case TSF_RGBA32F:
				Texture.CompressionSettings = TC_HDR_F32;
				break;
			case TSF_R16F:
				Texture.CompressionSettings = TC_HalfFloat;
				break;
			case TSF_R32F:
				Texture.CompressionSettings = TC_SingleFloat;
				break;
			case TSF_G8:
			case TSF_G16:
				Texture.CompressionSettings = TC_Grayscale;
				break;
			case TSF_BGRA8:
			default:
				Texture.CompressionSettings = TC_Default;
				break;
			}
		}
#endif // WITH_EDITOR
	}

	struct FReadbackBatch::FSharedState
	{
		/** Written by the readback callbacks (one element each), read on the game thread once NumOutstanding reaches 0. */
		TArray<FReadbackImage> Images;
		std::atomic<int32> NumOutstanding = 0;
	};

	FReadbackBatch::FReadbackBatch()
		: SharedState(MakeShared<FSharedState, ESPMode::ThreadSafe>())
	{
	}

	FReadbackBatch::~FReadbackBatch() = default;

	void FReadbackBatch::Init(TArray<TObjectPtr<const UPCGTexture2DSingleBaseData>> InSources)
	{
		check(IsInGameThread());

		// Fresh shared state, so that callbacks of a previous batch still in flight never write into this one.
		SharedState = MakeShared<FSharedState, ESPMode::ThreadSafe>();
		SharedState->Images.SetNum(InSources.Num());
		SharedState->NumOutstanding = InSources.Num();

		Sources = MoveTemp(InSources);
		States.Init(EState::Pending, Sources.Num());
	}

	bool FReadbackBatch::Poll(FPCGContext* InContextToWake)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PCGTextureHelpers::FReadbackBatch::Poll);
		check(IsInGameThread());

		for (int32 Index = 0; Index < Sources.Num(); ++Index)
		{
			if (States[Index] == EState::Dispatched)
			{
				continue;
			}

			const UPCGTexture2DSingleBaseData* Source = Sources[Index];

			// No source: completes immediately with an empty image.
			UTexture* SourceTexture = nullptr;
			bool bSourceValid = (Source != nullptr);

			if (bSourceValid && Source->GetResourceType() == EPCGTextureResourceType::TextureObject)
			{
				SourceTexture = Source->GetTexture();
				bSourceValid = (SourceTexture != nullptr);
			}

			if (SourceTexture)
			{
				// Render target data already has a fully initialized GPU resource.
				// Calling UpdateResource() on it would re-create the resource and discard the content.
				if (States[Index] == EState::Pending && !Source->IsA<UPCGRenderTargetData>())
				{
					SourceTexture->UpdateResource();
					States[Index] = EState::UpdatingResource;
				}

				if (SourceTexture->HasPendingInitOrStreaming())
				{
					continue;
				}
			}

			FTextureRHIRef TextureRHI = bSourceValid ? Source->GetRHI() : nullptr;

			// If the texture could not be acquired, readback cannot happen for this source.
			ensure(!bSourceValid || TextureRHI);

			States[Index] = EState::Dispatched;

			if (!TextureRHI)
			{
				SharedState->NumOutstanding.fetch_sub(1, std::memory_order_release);
				continue;
			}

			const FIntVector TextureSize = TextureRHI->GetDesc().GetSize();

			FPCGTextureReadbackDispatchParams Params;
			Params.SourceTexture = TextureRHI;
			Params.SourceSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			Params.SourceTextureIndex = Source->GetTextureSlice();
			Params.SourceDimensions = FIntPoint(TextureSize.X, TextureSize.Y);
			Params.OutputFormat = Private::GetReadbackFormat(Source->GetFormat());

			// Set before dispatch, the callback only fills in the data and size.
			SharedState->Images[Index].Format = Params.OutputFormat;

			TWeakPtr<FPCGContextHandle> ContextHandle;
			if (InContextToWake)
			{
				ContextHandle = InContextToWake->GetOrCreateHandle();
			}

			FPCGTextureReadbackInterface::Dispatch(Params,
				[SharedState = SharedState, Index, ContextHandle, SourceDimensions = Params.SourceDimensions](void* OutBuffer, int32 ReadbackWidth, int32 ReadbackHeight)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(PCGTextureHelpers::FReadbackBatch::DispatchCallback);

				FReadbackImage& Image = SharedState->Images[Index];

				const int64 BytesPerPixel = GPixelFormats[Image.Format].BlockBytes;
				const int64 DstPitch = SourceDimensions.X * BytesPerPixel;
				const int64 SrcPitch = ReadbackWidth * BytesPerPixel;

				if (ReadbackWidth == SourceDimensions.X)
				{
					Image.Data.SetNumUninitialized(DstPitch * SourceDimensions.Y);
					FMemory::Memcpy(Image.Data.GetData(), OutBuffer, Image.Data.Num());
				}
				else if (ensure(ReadbackWidth > SourceDimensions.X))
				{
					// Readback rows may be padded for GPU alignment (e.g. D3D12 256-byte row pitch).
					// Copy row-by-row, stripping the padding to produce a tightly packed buffer.
					Image.Data.SetNumUninitialized(DstPitch * SourceDimensions.Y);
					ParallelFor(SourceDimensions.Y, [&Image, OutBuffer, DstPitch, SrcPitch](int32 Row)
					{
						FMemory::Memcpy(
							Image.Data.GetData() + Row * DstPitch,
							static_cast<const uint8*>(OutBuffer) + Row * SrcPitch,
							DstPitch);
					});
				}
				// Otherwise the readback is smaller than the source and is unusable: leave the image empty so it is reported as failed.

				if (!Image.Data.IsEmpty())
				{
					Image.Width = SourceDimensions.X;
					Image.Height = SourceDimensions.Y;
				}

				SharedState->NumOutstanding.fetch_sub(1, std::memory_order_release);

				if (TSharedPtr<FPCGContextHandle> SharedHandle = ContextHandle.Pin())
				{
					if (FPCGContext* Context = SharedHandle->GetContext())
					{
						Context->bIsPaused = false;
					}
				}
			});
		}

		return SharedState->NumOutstanding.load(std::memory_order_acquire) == 0;
	}

	TConstArrayView<FReadbackImage> FReadbackBatch::GetImages() const
	{
		check(SharedState->NumOutstanding.load(std::memory_order_acquire) == 0);
		return SharedState->Images;
	}

	void FReadbackBatch::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObjects(Sources);
	}

	bool IsTextureReady(const UTexture& InTexture)
	{
#if WITH_EDITOR
		if (InTexture.IsCompiling())
		{
			return false;
		}
#endif

		return !InTexture.HasPendingInitOrStreaming();
	}

#if WITH_EDITOR
	void InitializeTextureFromImage(UTexture2D& InTexture, const FReadbackImage& InImage)
	{
		const ETextureSourceFormat SourceFormat = Private::GetTextureSourceFormat(InImage.Format);

		InTexture.Modify();
		InTexture.GetPartial<FTextureBuildData>().Source.Init(InImage.Width, InImage.Height, /*NewNumSlices=*/1, /*NewNumMips=*/1, SourceFormat, InImage.Data.GetData());

		Private::ApplyCompressionSettings(InTexture, SourceFormat);

		InTexture.UpdateResource();
	}

	UTexture2D* CreateTextureObject(UObject& InOuter, FName InBaseName)
	{
		// A texture directly outered to a (non-transient) package would be a top-level asset.
		if (InOuter.IsA<UPackage>() && &InOuter != GetTransientPackage())
		{
			return nullptr;
		}

		const FName ObjectName = MakeUniqueObjectName(&InOuter, UTexture2D::StaticClass(), InBaseName);

		// Not RF_Public/RF_Standalone: the texture is a plain subobject whose lifetime is driven by whoever references it.
		const EObjectFlags Flags = RF_Transactional | (InOuter.HasAnyFlags(RF_Transient) ? RF_Transient : RF_NoFlags);
		return NewObject<UTexture2D>(&InOuter, ObjectName, Flags);
	}
#endif // WITH_EDITOR
}
