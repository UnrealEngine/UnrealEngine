// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PixelFormat.h"
#include "RenderGraphFwd.h"
#include "RHIFwd.h"
#include "Math/Vector4.h"
#include "Math/IntRect.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"

namespace Froxel
{
	struct FViewData;
}

struct FBuildHZBAsyncComputeParams
{
	FRDGPassRef Prerequisite = nullptr;
};

static constexpr EPixelFormat BuildHZBDefaultPixelFormat = PF_R16F;

struct FExtraParameters
{
	FVector4f InvDeviceZToWorldZTransform = FVector4f(0.0f, 0.0f, 1.0f, 0.0f);
	float SceneDepthBias = 0.0f;
	bool bLevel0Unscaled = false;
};

void BuildHZB(
	FRDGBuilder& GraphBuilder,
	FRDGTextureRef SceneDepth,
	FRDGTextureRef VisBufferTexture,
	const FIntRect ViewRect,
	ERHIFeatureLevel::Type FeatureLevel,
	EShaderPlatform ShaderPlatform,
	const TCHAR* ClosestHZBName,
	FRDGTextureRef* OutClosestHZBTexture,
	const TCHAR* FurthestHZBName,
	FRDGTextureRef* OutFurthestHZBTexture,
	EPixelFormat Format = BuildHZBDefaultPixelFormat,
	const FBuildHZBAsyncComputeParams* AsyncComputeParams = nullptr,
	const Froxel::FViewData* OutFroxelData = nullptr,
	FExtraParameters ExtraParameters = {});


// Build only the furthest HZB
void BuildHZBFurthest(
	FRDGBuilder& GraphBuilder,
	FRDGTextureRef SceneDepth,
	FRDGTextureRef VisBufferTexture,
	const FIntRect ViewRect,
	ERHIFeatureLevel::Type FeatureLevel,
	EShaderPlatform ShaderPlatform,
	const TCHAR* FurthestHZBName,
	FRDGTextureRef* OutFurthestHZBTexture,
	EPixelFormat Format = BuildHZBDefaultPixelFormat,
	const FBuildHZBAsyncComputeParams* AsyncComputeParams = nullptr,
	FExtraParameters ExtraParameters = {});

/** Inputs to build the HZB of one view, decided by the calling renderer. The furthest HZB is always built. */
struct FHZBInputs
{
	/** Scene depth to reduce; must be produced. */
	FRDGTextureRef SceneDepth = nullptr;
	/** Rect of SceneDepth to reduce (usually FSceneRenderer::GetHZBViewRect). */
	FIntRect ViewRect;
	ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;
	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	/** Only names the "BuildHZB(ViewId=%d)" event scope. */
	int32 ViewIndex = 0;
	/** Also build the closest-depth HZB. */
	bool bClosest = false;
	const TCHAR* FurthestName = TEXT("HZBFurthest");
	const TCHAR* ClosestName = TEXT("HZBClosest");
	EPixelFormat Format = BuildHZBDefaultPixelFormat;
	/** Optional: build on async compute. */
	const FBuildHZBAsyncComputeParams* AsyncComputeParams = nullptr;
	/** Optional: froxel side output of the build. */
	const Froxel::FViewData* FroxelViewData = nullptr;
};

struct FHZBOutputs
{
	FRDGTextureRef Furthest = nullptr;
	/** Null unless FHZBInputs::bClosest. */
	FRDGTextureRef Closest = nullptr;
	/** Extent of mip 0 (FViewInfo::HZBMipmap0Size). */
	FIntPoint Mip0Size = FIntPoint::ZeroValue;
};

/** Adds the passes building the HZB of one view. The caller owns view state writes and history extraction. */
FHZBOutputs AddHZBPasses(FRDGBuilder& GraphBuilder, const FHZBInputs& Inputs);
