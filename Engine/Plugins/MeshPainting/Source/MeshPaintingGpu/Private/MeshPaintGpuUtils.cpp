// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintGpuUtils.h"

#include "Algo/Unique.h"
#include "Containers/Map.h"
#include "MeshPaintGpuSubsystem.h"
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
		if (!FApp::CanEverRender() || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
		{
			return false;
		}

		// The working textures live on the editor subsystem.
		if (UMeshPaintGpuSubsystem::Get() == nullptr)
		{
			return false;
		}

		// The format capabilities below are only known once the RHI is up. Answering before that must not be remembered.
		if (!ensureMsgf(GIsRHIInitialized, TEXT("CanRunGpuBackend was called before the RHI was initialized.")))
		{
			return false;
		}

		// The dab pass paints in place, so it loads the working texture and the stroke layer color through unordered access
		// views, in the working format. PF_A32B32G32R32F serves every kind of source, GetWorkingTextureFormat falls back to it
		// when the GPU can't load PF_A16B16G16R16. The layer mask falls back to PF_R32_FLOAT, whose typed loads every SM5 GPU supports.
		static const bool bHasTypedUAVLoads = []() -> bool
		{
			if (!RHIIsTypedUAVLoadSupported(PF_A32B32G32R32F))
			{
				UE_LOGF(LogMeshPaintGpu, Log, "The GPU paint backend is not available, this GPU can't load %ls through an unordered access view, the minimum working format. Textures are painted on the CPU.", GetPixelFormatString(PF_A32B32G32R32F));
				return false;
			}
			return true;
		}();
		return bHasTypedUAVLoads;
	}

	EPixelFormat ChooseWorkingTextureFormat(const bool bInFloatSource, const bool bInHasUnorm16TypedUAVLoad, const bool bInHasFloat32TypedUAVLoad)
	{
		if (!bInFloatSource && bInHasUnorm16TypedUAVLoad)
		{
			return PF_A16B16G16R16;
		}
		return bInHasFloat32TypedUAVLoad ? PF_A32B32G32R32F : PF_Unknown;
	}

	EPixelFormat GetWorkingTextureFormat(const bool bInFloatSource)
	{
		// The 16 bit working format comes with a 16 bit stroke mask, so the GPU has to load both.
		const bool bHasUnorm16TypedUAVLoad = RHIIsTypedUAVLoadSupported(PF_A16B16G16R16) && RHIIsTypedUAVLoadSupported(PF_G16);
		return ChooseWorkingTextureFormat(bInFloatSource, bHasUnorm16TypedUAVLoad, RHIIsTypedUAVLoadSupported(PF_A32B32G32R32F));
	}

	EPixelFormat GetLayerMaskFormat(const EPixelFormat InWorkingFormat)
	{
		// Each pass composes the working texture again from the stored mask. A mask coarser than the working texture would
		// round away paint a pass wrote, and the next pass on the texel would take it back out. A 16 bit mask is as fine as
		// a 16 bit working texture, where the difference is at most one step of the texture. A float one needs a float mask.
		return (InWorkingFormat == PF_A16B16G16R16) ? PF_G16 : PF_R32_FLOAT;
	}

	namespace Private
	{
		/** Copies what a readback that is ready holds into texels, row by row. */
		static void CopyReadbackTexels(FRHIGPUTextureReadback& InOutReadback, const EPixelFormat InFormat, const int32 InWidth, const int32 InHeight, TArray<FLinearColor>& OutTexels)
		{
			FRHIGPUTextureReadback& Readback = InOutReadback;
			const int32 Width = InWidth;
			const int32 Height = InHeight;
			int32 RowPitchInPixels = 0;
			uint8 const* Data = (uint8 const*)Readback.Lock(RowPitchInPixels);
			if (!ensure(Data != nullptr))
			{
				return;
			}

			OutTexels.SetNumUninitialized(Width * Height);
			const EPixelFormat Format = InFormat;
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
					case PF_G16:
						Texel = FLinearColor(((uint16 const*)Data)[SourceIndex] / 65535.0f, 0.0f, 0.0f, 1.0f);
						break;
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
	}

	void ReadTextureRect_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FRHITexture* InTexture, FIntRect const& InRect, TArray<FLinearColor>& OutTexels)
	{
		TArray<FLinearColor> Unused;
		ReadTextureRects_RenderThread(InOutRHICmdList, InTexture, nullptr, InRect, OutTexels, Unused);
	}

	void ReadTextureRects_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FRHITexture* InFirstTexture, FRHITexture* InSecondTexture, FIntRect const& InRect, TArray<FLinearColor>& OutFirstTexels, TArray<FLinearColor>& OutSecondTexels)
	{
		check(IsInRenderingThread());
		check(InFirstTexture != nullptr);

		const int32 Width = InRect.Width();
		const int32 Height = InRect.Height();
		OutFirstTexels.Reset();
		OutSecondTexels.Reset();
		if (Width <= 0 || Height <= 0)
		{
			return;
		}

		FRHIGPUTextureReadback FirstReadback(TEXT("MeshPaintReadback"));
		FRHIGPUTextureReadback SecondReadback(TEXT("MeshPaintReadback"));
		const auto EnqueueCopy = [&InOutRHICmdList, &InRect, Width, Height](FRHIGPUTextureReadback& InOutReadback, FRHITexture* InTexture)
		{
			InOutRHICmdList.Transition(FRHITransitionInfo(InTexture, ERHIAccess::Unknown, ERHIAccess::CopySrc));
			InOutReadback.EnqueueCopy(InOutRHICmdList, InTexture, FIntVector(InRect.Min.X, InRect.Min.Y, 0), 0, FIntVector(Width, Height, 1));
			InOutRHICmdList.Transition(FRHITransitionInfo(InTexture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));
		};
		EnqueueCopy(FirstReadback, InFirstTexture);
		if (InSecondTexture != nullptr)
		{
			EnqueueCopy(SecondReadback, InSecondTexture);
		}

		// The caller wants the data now. A readback is normally ready after one flush, the loop covers RHIs that need more.
		const auto AreReady = [&FirstReadback, &SecondReadback, InSecondTexture]() -> bool
		{
			return FirstReadback.IsReady() && (InSecondTexture == nullptr || SecondReadback.IsReady());
		};
		constexpr int32 MaxFlushes = 64;
		for (int32 FlushIndex = 0; FlushIndex < MaxFlushes && !AreReady(); ++FlushIndex)
		{
			InOutRHICmdList.SubmitAndBlockUntilGPUIdle();
		}
		if (!ensure(AreReady()))
		{
			return;
		}

		Private::CopyReadbackTexels(FirstReadback, InFirstTexture->GetFormat(), Width, Height, OutFirstTexels);
		if (InSecondTexture != nullptr)
		{
			Private::CopyReadbackTexels(SecondReadback, InSecondTexture->GetFormat(), Width, Height, OutSecondTexels);
		}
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

	void BuildPageFlushRects(TBitArray<> const& InTiles, const FIntPoint InTextureSize, const int32 InTileSize, const int32 InPageSize, const int32 InBorderTexels, TArray<FIntRect>& OutRects)
	{
		// The rectangles are tight around the set tiles of each page, not aligned to pages. The virtual texture system re-produces
		// every page a flushed rectangle overlaps or touches, grown by that page's border, on every mip, so a page aligned
		// rectangle would also re-produce the neighbours of every painted page.
		// The cost follows the set tiles and the pages that hold them, not the size of the texture.
		OutRects.Reset();
		if (InTileSize <= 0 || InPageSize <= 0 || InTextureSize.X <= 0 || InTextureSize.Y <= 0)
		{
			return;
		}

		const int32 NumTilesPerRow = FMath::DivideAndRoundUp(InTextureSize.X, InTileSize);
		const int32 NumPagesPerRow = FMath::DivideAndRoundUp(InTextureSize.X, InPageSize);
		const int32 BorderTexels = FMath::Max(InBorderTexels, 0);

		// The bounds of the set tiles of each page that holds one, keyed by page rather than a slot per page of the texture: a
		// stroke touches few pages of a large texture.
		TMap<int32, FIntRect> BoundsByPage;
		for (TConstSetBitIterator<> TileIt(InTiles); TileIt; ++TileIt)
		{
			const FIntPoint TileOrigin((TileIt.GetIndex() % NumTilesPerRow) * InTileSize, (TileIt.GetIndex() / NumTilesPerRow) * InTileSize);
			if (TileOrigin.Y >= InTextureSize.Y)
			{
				break;
			}
			const FIntRect TileRect(TileOrigin, FIntPoint(FMath::Min(TileOrigin.X + InTileSize, InTextureSize.X), FMath::Min(TileOrigin.Y + InTileSize, InTextureSize.Y)));
			// A tile only spans pages when the page size is not a multiple of the tile size.
			for (int32 PageY = TileRect.Min.Y / InPageSize; PageY <= (TileRect.Max.Y - 1) / InPageSize; ++PageY)
			{
				for (int32 PageX = TileRect.Min.X / InPageSize; PageX <= (TileRect.Max.X - 1) / InPageSize; ++PageX)
				{
					FIntRect TileInPage = TileRect;
					TileInPage.Clip(FIntRect(PageX * InPageSize, PageY * InPageSize, (PageX + 1) * InPageSize, (PageY + 1) * InPageSize));
					if (FIntRect* Bounds = BoundsByPage.Find(PageX + PageY * NumPagesPerRow))
					{
						Bounds->Union(TileInPage);
					}
					else
					{
						BoundsByPage.Add(PageX + PageY * NumPagesPerRow, TileInPage);
					}
				}
			}
		}
		TArray<int32> Pages;
		BoundsByPage.GenerateKeyArray(Pages);
		Pages.Sort();

		// Merging keeps the number of flushes down, and must not re-produce more pages than the separate rectangles. The pages a
		// rectangle re-produces are its page columns times its page rows. Pages next to each other in a row whose bounds have the
		// same rows of texels share their page rows, so their bounds reach the union of their page columns and nothing else.
		// Likewise a run extends the rectangle above it only when both span the same columns of texels and touch.
		TArray<FIntRect> Rects;
		TMap<FIntPoint, int32> RectIndexByColumns;
		int32 RunStart = 0;
		while (RunStart < Pages.Num())
		{
			const int32 Row = Pages[RunStart] / NumPagesPerRow;
			FIntRect RunBounds = BoundsByPage.FindChecked(Pages[RunStart]);
			int32 RunEnd = RunStart + 1;
			while (RunEnd < Pages.Num() && Pages[RunEnd] == Pages[RunEnd - 1] + 1 && Pages[RunEnd] / NumPagesPerRow == Row)
			{
				FIntRect const& PageBounds = BoundsByPage.FindChecked(Pages[RunEnd]);
				if (PageBounds.Min.Y != RunBounds.Min.Y || PageBounds.Max.Y != RunBounds.Max.Y)
				{
					break;
				}
				RunBounds.Union(PageBounds);
				++RunEnd;
			}
			const FIntPoint Columns(RunBounds.Min.X, RunBounds.Max.X);
			int32* RectIndex = RectIndexByColumns.Find(Columns);
			// Touching means the rectangle ends at the top of this page row, so it ended on the row above.
			if (RectIndex != nullptr && Rects[*RectIndex].Max.Y == RunBounds.Min.Y)
			{
				Rects[*RectIndex].Union(RunBounds);
			}
			else
			{
				RectIndexByColumns.Add(Columns, Rects.Add(RunBounds));
			}
			RunStart = RunEnd;
		}

		OutRects.Reserve(Rects.Num());
		for (FIntRect const& Rect : Rects)
		{
			OutRects.Emplace(
				FIntPoint(FMath::Max(Rect.Min.X - BorderTexels, 0), FMath::Max(Rect.Min.Y - BorderTexels, 0)),
				FIntPoint(FMath::Min(Rect.Max.X + BorderTexels, InTextureSize.X), FMath::Min(Rect.Max.Y + BorderTexels, InTextureSize.Y)));
		}
	}

	int32 CountPagesReproducedByFlush(TConstArrayView<FIntRect> InRects, const FIntPoint InTextureSize, const int32 InPageSize, const int32 InPageBorderTexels)
	{
		if (InPageSize <= 0 || InTextureSize.X <= 0 || InTextureSize.Y <= 0)
		{
			return 0;
		}

		const FIntPoint NumPages(FMath::DivideAndRoundUp(InTextureSize.X, InPageSize), FMath::DivideAndRoundUp(InTextureSize.Y, InPageSize));
		const double PageSize = (double)InPageSize;
		TArray<int32> Pages;
		for (FIntRect const& Rect : InRects)
		{
			// Page P spans P * PageSize - Border to (P + 1) * PageSize + Border, and touching counts as overlapping.
			const FIntPoint FirstPage(
				FMath::Max(FMath::CeilToInt32((Rect.Min.X - InPageBorderTexels - PageSize) / PageSize), 0),
				FMath::Max(FMath::CeilToInt32((Rect.Min.Y - InPageBorderTexels - PageSize) / PageSize), 0));
			const FIntPoint LastPage(
				FMath::Min(FMath::FloorToInt32((Rect.Max.X + InPageBorderTexels) / PageSize), NumPages.X - 1),
				FMath::Min(FMath::FloorToInt32((Rect.Max.Y + InPageBorderTexels) / PageSize), NumPages.Y - 1));
			for (int32 PageY = FirstPage.Y; PageY <= LastPage.Y; ++PageY)
			{
				for (int32 PageX = FirstPage.X; PageX <= LastPage.X; ++PageX)
				{
					Pages.Add(PageX + PageY * NumPages.X);
				}
			}
		}
		Pages.Sort();
		return Algo::Unique(Pages);
	}
}
