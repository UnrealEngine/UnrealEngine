// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "Math/Vector4.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorCompletions.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTimings.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"
#include "UObject/ObjectKey.h"

class UTexture;
struct FCharacterTattooBuilderUVTransferBuffers;
struct FCharacterTattooBuilderStampSurfaceGeometry;

namespace UE::CharacterEditTools::Tattoo::CPU
{
	/** P/W/M accumulators of one surface in float (CPU reference precision). Pixel (x, y) is at y * Resolution + x. */
	struct FAccumulators
	{
		int32 Resolution = 0;
		/** (P.rgb, W). */
		TArray<FVector4f> Accum;
		/** M. */
		TArray<float> Max;

		void Reset(int32 InResolution);
	};

	/** Resolved maps: Color = (W > 0 ? P / W : 0, M), Alpha = (M, M, M, M). */
	struct FMaps
	{
		int32 Resolution = 0;
		TArray<FLinearColor> Color;
		TArray<FLinearColor> Alpha;
	};

	/** One layer with its artwork as linear RGBA32F (FImage from the artwork reader). */
	struct FLayer
	{
		FVector2f Center = FVector2f(0.5f, 0.5f);
		FVector2f Size = FVector2f(1.0f, 1.0f);
		float AngleRadians = 0.0f;
		float Opacity = 1.0f;
		const FImage* Artwork = nullptr;
	};

	/** Bilinear, clamp-addressed sample of a linear RGBA32F image at UV (texel centres at (i + 0.5) / Size), as the SRV does. */
	FLinearColor SampleBilinear(const FImage& InImage, float InU, float InV);

	/** Premultiplied over / max coverage of the layers (bottom to top) into InOutAccumulators (prototype materials.py). */
	void Accumulate(FAccumulators& InOutAccumulators, TConstArrayView<FLayer> InLayers);

	/**
	 * Pixel-id coverage of the triangles (Corners = (TargetUV, SourceUV)) at their source or target UVs: pixel centres inside a
	 * triangle (top-left rule, vertices snapped to 1/256 pixel like the GPU rasteriser) get y * Resolution + x + 1, others 0.
	 */
	void RasterizeCoverage(int32 InResolution, TConstArrayView<FVector4f> InCorners, bool bInUseSourceUV, TArray<uint32>& OutIds);

	/** InSteps gutter steps (PadGeometryPixel): an uncovered pixel takes its first covered 4-neighbour in the order -x, +x, -y, +y. */
	void Dilate(int32 InResolution, TArray<uint32>& InOutIds, int32 InSteps);

	/** Out = In at the pixel each id maps to, 0 where the id is 0 (SampleGeometryPixel). */
	void Gather(TConstArrayView<uint32> InIds, const FAccumulators& InSource, FAccumulators& OutAccumulators);

	/**
	 * Rasterises the triangles at their target UVs into OutAccumulators (cleared, OutAccumulators.Resolution kept) and samples
	 * InSource bilinearly at the interpolated source UV clamped to half a texel (CopyClamped). Later triangles win on overlap.
	 */
	void Transfer(TConstArrayView<FVector4f> InCorners, const FAccumulators& InSource, FAccumulators& OutAccumulators);

	/** Resolve (materials.py ResolveColour/ResolveAlpha). */
	void Resolve(const FAccumulators& InAccumulators, FMaps& OutMaps);

	/** mixed_baker merge in place: Accum.rgb = C.rgb + Prev.rgb * (1 - sat(Wc)), W = Wc + Wp * (1 - sat(Wc)), M = max. */
	void Merge(const FAccumulators& InContribution, FAccumulators& InOutAccumulators);

	/** Bilinear (clamped) resample of the accumulators to InOutputSize, as the GPU scaled resolve samples them. */
	void Resample(const FAccumulators& InSource, int32 InOutputSize, FAccumulators& OutAccumulators);

	/** Prototype stamp_baker alpha: saturate(src.a * Opacity) * smoothstep(MinFacing, MinFacing + 0.2, Facing). */
	float StampAlpha(float InSourceAlpha, float InOpacity, float InMinFacing, float InFacing);

	/** "CPU" stamp mode: the patch rasterised at its target UVs, blended "over" into the accumulators (GPU patch pass). */
	void RasterStampPatch(FAccumulators& InOutAccumulators, const FCharacterTattooBuilderStampPatch& InPatch, const FImage& InArtwork, float InOpacity, float InMinFacing);

	/** Projector depth map of the "GPU" stamp mode: (depth + 1) / 2, nearest kept, pushed back by half the texel slope (GPU depth pass). */
	void RasterStampDepth(int32 InResolution, TConstArrayView<FVector3f> InOccluderPositions, const FCharacterTattooBuilderStampProjector& InProjector, TArray<float>& OutDepth);

	/**
	 * "GPU" stamp mode receiver raster (GPU projector pass): connected triangles at UV0, projector clip + depth test, "over" blend.
	 * OutEdgeMask (optional, Resolution^2): 1 where a drawn pixel's visibility changes within +-InEdgeTexels depth texels (occlusion edges).
	 */
	void RasterStampProjector(FAccumulators& InOutAccumulators, const FCharacterTattooBuilderStampSurfaceGeometry& InGeometry, TConstArrayView<int32> InTriangles,
		const TArray<float>& InDepth, int32 InDepthResolution, float InBias, const FCharacterTattooBuilderStampProjector& InProjector, const FImage& InArtwork,
		float InOpacity, float InMinFacing, TArray<uint8>* OutEdgeMask = nullptr, int32 InEdgeTexels = 2);
}

/** Editor reader: Texture->Source mip 0 as linear RGBA32F (sRGB decoded when the texture is sRGB). False without source data. */
class FCharacterTattooBuilderDefaultArtworkReader final : public ICharacterTattooBuilderArtworkReader
{
public:
	virtual bool ReadLinear(UTexture* InTexture, FImage& OutImage) const override;
};

/** Test reader: images registered per texture (converted to linear RGBA32F on Add). */
class FCharacterTattooBuilderInMemoryArtworkReader final : public ICharacterTattooBuilderArtworkReader
{
public:
	void Add(const UTexture* InTexture, const FImage& InImage);
	virtual bool ReadLinear(UTexture* InTexture, FImage& OutImage) const override;

private:
	TMap<FObjectKey, FImage> Images;
};

/**
 * Reference backend (tests + benchmark baseline): the prototype math on the game thread with ParallelFor over rows, uploaded
 * into the same render targets with RHIUpdateTexture2D in a render command. InOnDone runs from Flush() or the next game-thread
 * task after the upload. Decoded artwork is cached up to 256 MiB (the newest image is retained if it alone exceeds the budget),
 * and dilated coverage maps are cached per transfer data, resolution and gutter (at most 2 resolutions per transfer data).
 * Artwork content is assumed immutable while the compositor lives; failed reads are not cached.
 */
class FCharacterTattooBuilderCPUCompositor final : public ICharacterTattooBuilderCompositor
{
public:
	explicit FCharacterTattooBuilderCPUCompositor(TSharedPtr<const ICharacterTattooBuilderArtworkReader> InArtworkReader = nullptr);
	virtual ~FCharacterTattooBuilderCPUCompositor() override;

	//~ Begin ICharacterTattooBuilderCompositor
	virtual ECharacterTattooBuilderBackend GetBackend() const override;
	virtual void Submit(FCharacterTattooBuilderCompositeRequest&& InRequest, FOnCharacterTattooBuilderCompositeDone InOnDone) override;
	virtual void CancelBefore(int64 InRevision) override;
	virtual void Flush() override;
	//~ End ICharacterTattooBuilderCompositor

	/** Optional per-surface outputs of CompositeSurface (tests). */
	struct FSurfaceDiagnostics
	{
		/** Resolution^2: 1 near occlusion edges of "GPU"-mode stamps (ProjectorVsReference allowance). */
		TArray<uint8> EdgeMask;
		int32 EdgeTexels = 2;
		/** Stamps drawn / skipped (no artwork, empty). */
		int32 StampsDrawn = 0;
	};

	/**
	 * Computes one surface without uploading (tests, benchmark): the ordered UV/stamp graph, resampled to
	 * InOutputSize when > 0 and different from the request resolution. Adds the stage wall times to InOutTimings when set.
	 */
	bool CompositeSurface(const FCharacterTattooBuilderSurfaceRequest& InSurface, UE::CharacterEditTools::Tattoo::CPU::FMaps& OutMaps,
		FCharacterTattooBuilderStageTimings* InOutTimings = nullptr, int32 InOutputSize = 0, FSurfaceDiagnostics* OutDiagnostics = nullptr,
		int32 InStampDepthResolution = 1024, float InStampDepthBias = 0.002f);

	/** Stage timings of the last Submit (upload filled once it ran). */
	const FCharacterTattooBuilderStageTimings& GetLastStageTimings() const;

	/** Drops the decoded artwork and coverage caches (cold benchmark runs). */
	virtual void ResetCaches() override;

private:
	const FImage* FindOrReadArtwork(UTexture* InTexture);
	void TrimArtworkCache();
	TSharedPtr<const TArray<uint32>> FindOrBuildCoverage(const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>& InBuffers, int32 InResolution,
		int32 InGutter, bool bInSource, double& InOutBuildMs);
	TSharedPtr<const TArray<uint32>> FindOrBuildMaskCoverage(const TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry>& InMask, int32 InResolution,
		int32 InGutter, double& InOutBuildMs);
	/** CPU depth map of a "GPU"-mode stamp, reused by the other surfaces of the same request. */
	void RasterStampDepthCached(const FCharacterTattooBuilderCompositeStamp& InStamp, int32 InResolution, TArray<float>& OutDepth);
	/** Keeps at most MaxCachedResolutions resolutions per transfer/mask object. */
	void TrimCoverage(const void* InObject, int32 InResolution);

	TSharedPtr<const ICharacterTattooBuilderArtworkReader> ArtworkReader;
	/** The default reader reads Texture->Source, which only exists with editor-only data. */
	bool bDefaultArtworkReader = false;
	/** Without editor-only data the default reader can't read anything: said once, not per layer. */
	bool bReportedNoSourceData = false;
	TSharedRef<UE::CharacterEditTools::Tattoo::Private::FCompositorCompletions> Completions;
	struct FArtworkEntry
	{
		TSharedPtr<FImage> Image;
		uint64 LastUse = 0;
	};
	TMap<FObjectKey, FArtworkEntry> ArtworkCache;
	uint64 ArtworkUse = 0;

	struct FCoverageKey
	{
		/** Transfer buffers or skin mask geometry. */
		const void* Buffers = nullptr;
		int32 Resolution = 0;
		int32 Gutter = 0;
		bool bSource = false;

		bool operator==(const FCoverageKey& InOther) const
		{
			return Buffers == InOther.Buffers && Resolution == InOther.Resolution && Gutter == InOther.Gutter && bSource == InOther.bSource;
		}
		friend uint32 GetTypeHash(const FCoverageKey& InKey)
		{
			return HashCombine(HashCombine(::GetTypeHash(InKey.Buffers), ::GetTypeHash(InKey.Resolution)),
				HashCombine(::GetTypeHash(InKey.Gutter), ::GetTypeHash(InKey.bSource)));
		}
	};
	struct FCoverageEntry
	{
		TWeakPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers;
		TWeakPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask;
		TSharedPtr<TArray<uint32>> Ids;
		uint64 LastUse = 0;
	};
	TMap<FCoverageKey, FCoverageEntry> CoverageCache;
	uint64 CoverageUse = 0;

	struct FDepthCache
	{
		/** Held so the address can't be reused by other occluders. */
		TSharedPtr<const FCharacterTattooBuilderStampOccluders> Occluders;
		FCharacterTattooBuilderStampProjector Projector;
		int32 Resolution = 0;
		TArray<float> Depth;
	};
	FDepthCache LastDepth;
};
