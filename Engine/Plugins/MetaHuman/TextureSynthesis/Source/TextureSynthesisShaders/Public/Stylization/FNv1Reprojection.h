// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "ResourceSource.h"
#include "Stylization/StylizationTypes.h"
#include "Templates/SharedPointer.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * DHI to FNv1 reprojection of the Stylization App. Ports fnv1_reprojection.py: the sampling map built once on the CPU
 * from the four mapping files (load_obj, adjust_uv_corners, source_vertex_uvs, source_corner_overrides,
 * triangle_quality, target_triangles, build_sampling_map), and the GPU sampling and border expansion (sample_albedo,
 * expand_borders). The CPU port repeats the app's numpy float32 arithmetic operation by operation, with
 * _multiply_add as a double product and sum rounded to float32; the module builds with precise floating point so
 * that the compiler does not fuse or reorder. Shader: Shaders/Private/Stylization/FNv1Reprojection.usf.
 */
namespace UE::TextureSynthesis::Stylization
{
/** Per output texel of the FNv1 atlas: the DHI UV to sample and whether a target triangle covers the texel. */
struct FFNv1SamplingMap
{
	FIntPoint Size = FIntPoint::ZeroValue;
	/** (u, v) in 0 to 1 with v already flipped as the app stores it; (0, 0) where not covered. Row-major, row 0 at the top. */
	TArray<FVector2f> SourceUV;
	TArray<uint8> Coverage;
	/** SHA-256 of the four mapping files by asset id, from the app's manifest. */
	TMap<FString, FString> AssetSha256;
	FString Version;
	int32 CoveredTexels = 0;
};

/** The app's constants of reprojection_contract.py. */
constexpr int32 FNv1OutputWidth = 2048;
constexpr int32 FNv1OutputHeight = 1024;
constexpr int32 FNv1BorderPasses = 8;

/** The side of the prepared image: the cubic enlargement of the base stylization (compute.py prepare_reprojection_image), the input of the lips and the reprojection. */
constexpr int32 PreparedImageSize = 1024;

/**
 * Loads manifest.json and the four mapping files of AssetDirectory of a resource source, checks sizes and SHA-256 as
 * assets.py file_asset_entries does, and builds the sampling map of the given size.
 */
UE_API bool BuildFNv1SamplingMap(const IResourceSource& Source, const FString& AssetDirectory, FIntPoint Size, FFNv1SamplingMap& OutMap, FString& OutError);

/** The reprojection folder relative to a resource source: FNv1Reprojection. */
UE_API FString DefaultFNv1AssetDirectory();

/**
 * The 2048 x 1024 map from the assets of the default resource source (GetDefaultResourceSource), built once per
 * process and shared. Returns null with a reason on
 * failure. When StartDefaultFNv1SamplingMapBuild started the build and it is not complete, the call waits for it.
 */
UE_API TSharedPtr<const FFNv1SamplingMap> GetDefaultFNv1SamplingMap(FString& OutError);

/**
 * Starts the build of the bundled map on a background task, once per process, and returns at once. Call from the game
 * thread. The module TextureSynthesis calls it when it starts, so that the first head of the FNv1 layout does not
 * wait for the build. A build that fails logs a warning with the reason; GetDefaultFNv1SamplingMap then builds again
 * and returns the reason.
 */
UE_API void StartDefaultFNv1SamplingMapBuild();

struct FFNv1ReprojectionResult
{
	/** Byte values of the reprojected albedo, black where the expanded coverage is 0. */
	FRDGImage Albedo;
	/** 1 in xyz where a texel is covered after the border passes, 0 elsewhere. */
	FRDGImage ExpandedCoverage;
};

/** The sampling map in a render graph: SourceUV holds one float2 and Coverage one uint per output texel. */
struct FFNv1SamplingMapRDG
{
	FRDGBufferRef SourceUV = nullptr;
	FRDGBufferRef Coverage = nullptr;
	FIntPoint Size = FIntPoint::ZeroValue;
};
}

#undef UE_API
