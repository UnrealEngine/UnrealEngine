// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/GraphSteps.h"
#include "Baking/HeadLightingCache.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "PooledRenderTarget.h"
#include "RenderGraphResources.h"
#include "Stylization/FNv1Reprojection.h"
#include "Stylization/LipCoverage.h"
#include "Stylization/StylizationPipeline.h"
#include "Templates/SharedPointer.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * One texture request on a baked head: the albedo chain of the Stylization App after synthesis (base stylization, cubic
 * enlargement to 1024 x 1024, lip color, FNv1 reprojection when the layout needs it), the compose with the per-mesh
 * lighting cache of the Baking part (HeadLightingCache.h), and one output pass to 8-bit BGRA.
 */
namespace UE::TextureSynthesis::Stylization
{
/**
 * Data of the request path that is the same for every request of the process: the lip coverage with its signed
 * distance and, for FNv1, the sampling map, each uploaded once into GPU buffers. Immutable; share it as
 * TSharedPtr<const FStylizationStaticGPUData>. The buffers are released on the render thread with the last reference.
 */
class FStylizationStaticGPUData
{
public:
	FStylizationStaticGPUData() = default;
	UE_API ~FStylizationStaticGPUData();
	FStylizationStaticGPUData(const FStylizationStaticGPUData&) = delete;
	FStylizationStaticGPUData& operator=(const FStylizationStaticGPUData&) = delete;

	/** The CPU data, kept for the validation of the settings. Map is null when the process has no FNv1 layout. */
	TSharedPtr<const FLipCoverage> Coverage;
	TSharedPtr<const FFNv1SamplingMap> Map;
	/** Coverage and signed distance, one float per texel of Coverage->Size. */
	TRefCountPtr<FRDGPooledBuffer> LipCoverage;
	TRefCountPtr<FRDGPooledBuffer> LipSignedDistance;
	/** The sampling map: one float2 and one uint per texel of Map->Size; null without a map. */
	TRefCountPtr<FRDGPooledBuffer> FNv1SourceUV;
	TRefCountPtr<FRDGPooledBuffer> FNv1Coverage;
	/** Wall-clock time of the upload. */
	double UploadSeconds = 0.0;
	int64 GPUBytes = 0;
};

/**
 * Uploads the static data. Coverage is required; Map may be null when only the layout without reprojection is used.
 * Blocks the calling thread until the upload is done; any thread, as RunTextureRequestGPU.
 */
UE_API bool CreateStylizationStaticGPUData(const TSharedPtr<const FLipCoverage>& Coverage, const TSharedPtr<const FFNv1SamplingMap>& Map,
	TSharedPtr<const FStylizationStaticGPUData>& OutData, FString& OutError);

/** The output layout of a request. */
struct FTextureRequestLayout
{
	/** Size of the output and of the lighting cache. FNv1: 2048 x 1024. FNv2: PreparedImageSize squared, the size of the lip stage. */
	FIntPoint AtlasSize = FIntPoint(FNv1OutputWidth, FNv1OutputHeight);
	/** FNv1: the lips-applied DHI image is reprojected into the FNv1 atlas. FNv2 uses the DHI layout and skips it. */
	bool bReproject = true;
};

struct FTextureRequestOptions
{
	/** Runs each step group in its own render graph with its own wait: input upload, base stylization, enlargement, lips, reprojection, compose, output and readback. */
	bool bPerStepDiagnostics = false;

	/**
	 * Writes the 8-bit output into FTextureRequestResult::OutputTexture instead of reading it back: OutPixels is then
	 * empty. Needs CanOutputRequestToTexture.
	 */
	bool bOutputToTexture = false;
};

struct FTextureRequestResult
{
	/** The steps in order. Normal mode: preparation, one graph, nothing else; diagnostic mode: one graph per step group. */
	TArray<UE::TextureSynthesis::Baking::FGPUStepTiming> Steps;
	/** Wall-clock time of the call. */
	double TotalSeconds = 0.0;
	FString RHIName;
	FString AdapterName;
	/**
	 * With FTextureRequestOptions::bOutputToTexture: the output as a pooled 2D texture of Layout.AtlasSize, one mip,
	 * PF_B8G8R8A8 without sRGB, holding the bytes OutPixels would hold. Release it on the render thread.
	 */
	TRefCountPtr<IPooledRenderTarget> OutputTexture;
};

/** Whether the RHI can write a request's output into a texture (FTextureRequestOptions::bOutputToTexture): typed UAV stores of PF_B8G8R8A8. */
UE_API bool CanOutputRequestToTexture();

/**
 * Reads back a texture that a request wrote (FTextureRequestResult::OutputTexture) into OutPixels, which must hold one
 * FColor per texel: the same bytes as the request's OutPixels. Any thread and blocking, like RunTextureRequestGPU.
 */
UE_API bool ReadBackRequestOutputTexture(const TRefCountPtr<IPooledRenderTarget>& Texture, TArrayView<FColor> OutPixels, double& OutSeconds, FString& OutError);

/**
 * Runs one texture request and blocks the calling thread until the 8-bit pixels are read back. Any thread: it runs its
 * graphs through UE::TextureSynthesis::Baking::RunBlockingGraph. Called from another thread, it never blocks the game
 * thread and never makes the render thread wait for the GPU (one fence poll per render command), within TextureSynthesis.WorkerReadbackTimeoutSeconds
 * (Private/Baking/GraphStepsPrivate.h).
 *
 * InputRGB8: the synthesized DHI albedo, 512 x 512 x 3 bytes, encoded sRGB, row-major, row 0 at the top.
 * Settings: base stylization, lip color, feather and opacity; Settings.bReproject must equal Layout.bReproject.
 * Cache: the per-mesh lighting cache of the head, baked at Layout.AtlasSize.
 * OutPixels: Layout.AtlasSize.X * Layout.AtlasSize.Y FColors, allocated by the caller (empty with Options.bOutputToTexture); BGRA, encoded sRGB, alpha 255,
 * row 0 at V = 0. Each channel is floor(clamp(x, 0, 1) * 255 + 0.5) of the lit display value; texels that the head does
 * not cover keep the albedo (black outside the FNv1 coverage).
 */
UE_API bool RunTextureRequestGPU(TConstArrayView<uint8> InputRGB8, const FStylizationPipelineSettings& Settings, const FStylizationStaticGPUData& Static,
	const UE::TextureSynthesis::Baking::FHeadLightingCache& Cache, const FTextureRequestLayout& Layout, const FTextureRequestOptions& Options, TArrayView<FColor> OutPixels,
	FTextureRequestResult& OutResult, FString& OutError);
}

#undef UE_API
