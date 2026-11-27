// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintGpuUtils.h"

#include "Misc/App.h"
#include "PixelFormat.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "RHIGPUReadback.h"

DEFINE_LOG_CATEGORY(LogMeshPaintGpu);

namespace UE::MeshPaintingGpu
{
	bool CanRunGpuBackend()
	{
		return FApp::CanEverRender() && !GUsingNullRHI && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	}

	void ReadTextureRect_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FRHITexture* InTexture, FIntRect const& InRect, TArray<FLinearColor>& OutTexels)
	{
		check(IsInRenderingThread());
		check(InTexture != nullptr);

		const int32 Width = InRect.Width();
		const int32 Height = InRect.Height();
		OutTexels.Reset();
		if (Width <= 0 || Height <= 0)
		{
			return;
		}

		FRHIGPUTextureReadback Readback(TEXT("MeshPaintReadback"));
		InOutRHICmdList.Transition(FRHITransitionInfo(InTexture, ERHIAccess::Unknown, ERHIAccess::CopySrc));
		Readback.EnqueueCopy(InOutRHICmdList, InTexture, FIntVector(InRect.Min.X, InRect.Min.Y, 0), 0, FIntVector(Width, Height, 1));
		InOutRHICmdList.Transition(FRHITransitionInfo(InTexture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));

		// The caller wants the data now. A readback is normally ready after one flush, the loop covers RHIs that need more.
		constexpr int32 MaxFlushes = 64;
		for (int32 FlushIndex = 0; FlushIndex < MaxFlushes && !Readback.IsReady(); ++FlushIndex)
		{
			InOutRHICmdList.SubmitAndBlockUntilGPUIdle();
		}
		if (!ensure(Readback.IsReady()))
		{
			return;
		}

		int32 RowPitchInPixels = 0;
		uint8 const* Data = (uint8 const*)Readback.Lock(RowPitchInPixels);
		if (!ensure(Data != nullptr))
		{
			return;
		}

		OutTexels.SetNumUninitialized(Width * Height);
		const EPixelFormat Format = InTexture->GetFormat();
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const int64 SourceIndex = (int64)Y * RowPitchInPixels + X;
				FLinearColor& Texel = OutTexels[Y * Width + X];
				switch (Format)
				{
				case PF_R32_FLOAT:
					Texel = FLinearColor(((float const*)Data)[SourceIndex], 0.0f, 0.0f, 1.0f);
					break;
				case PF_A32B32G32R32F:
					Texel = ((FLinearColor const*)Data)[SourceIndex];
					break;
				case PF_A16B16G16R16:
				{
					uint16 const* Source = (uint16 const*)Data + SourceIndex * 4;
					Texel = FLinearColor(Source[0] / 65535.0f, Source[1] / 65535.0f, Source[2] / 65535.0f, Source[3] / 65535.0f);
					break;
				}
				case PF_R8G8:
				{
					uint8 const* Source = Data + SourceIndex * 2;
					Texel = FLinearColor(Source[0] / 255.0f, Source[1] / 255.0f, 0.0f, 1.0f);
					break;
				}
				default:
					checkNoEntry();
					break;
				}
			}
		}
		Readback.Unlock();
	}

	TArray<FLinearColor> ReadTextureRect(FRHITexture* InTexture, FIntRect const& InRect)
	{
		check(IsInGameThread());

		TArray<FLinearColor> Texels;
		ENQUEUE_RENDER_COMMAND(MeshPaintReadTextureRect)([InTexture, InRect, &Texels](FRHICommandListImmediate& RHICmdList)
		{
			ReadTextureRect_RenderThread(RHICmdList, InTexture, InRect, Texels);
		});
		FlushRenderingCommands();
		return Texels;
	}

	TArray<FLinearColor> ReadTexture(FRHITexture* InTexture)
	{
		const FIntVector Size = InTexture->GetSizeXYZ();
		return ReadTextureRect(InTexture, FIntRect(0, 0, Size.X, Size.Y));
	}
}
