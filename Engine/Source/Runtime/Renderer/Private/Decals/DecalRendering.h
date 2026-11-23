// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "RenderGraphFwd.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"

class FSceneViewFamily;
class FViewInfo;
enum class EDecalRenderStage : uint8;
enum class EDecalRenderTargetMode : uint8;
enum class EShadingPath;
struct FDBufferTextures;
struct FGraphicsPipelineRenderTargetsInfo;
struct FSceneTextures;
struct FSceneTexturesConfig;

/** Whether the view draws decals at all, from its show flags and custom render pass mode. */
bool AreDecalsEnabled(const FViewInfo& View);

/** Whether decals render to the DBuffer: the platform uses DBuffers and the view family is not in shader complexity mode. */
bool IsDBufferEnabled(const FSceneViewFamily& ViewFamily, EShaderPlatform ShaderPlatform);

/** Whether the deferred renderer runs the decal render stage for this view. */
bool IsDecalStageEnabled(const FViewInfo& View, EDecalRenderStage DecalRenderStage);

/** Whether any mesh decal pass of the render stage has draws in the view. Mesh decals and projected decals share those passes. */
bool HasAnyDecalDraws(EDecalRenderStage DecalRenderStage, const FViewInfo& View);

/**
 * Draws the decals of a render stage: the mesh decal passes, which hold both mesh decals and projected decal primitives.
 * @param InDBufferTextures Required by the BeforeBasePass stage, unused by the others.
 * @param InScreenSpaceAO Required by the AmbientOcclusion stage, unused by the others.
 */
void AddDecalPass(
	FRDGBuilder& GraphBuilder,
	FViewInfo& InView,
	FSceneTextures const& InSceneTextures,
	FDBufferTextures* InDBufferTextures,
	EDecalRenderStage InDecalRenderStage,
	FRDGTextureRef InScreenSpaceAO = nullptr);

/** Render targets of a mesh decal pass, for PSO precaching. */
void GetDecalRenderTargetsInfo(
	const FSceneTexturesConfig& Config,
	EDecalRenderTargetMode RenderTargetMode,
	FGraphicsPipelineRenderTargetsInfo& RenderTargetsInfo);

/**
 * Decal render stage of a mesh decal pass. The mobile scene color pass draws the emissive stage when the platform uses
 * DBuffer decals (their colour went to the DBuffer before the base pass), as the former mobile per-decal pass did.
 */
EDecalRenderStage GetMeshDecalPassRenderStage(
	ERHIFeatureLevel::Type InFeatureLevel, 
	EDecalRenderTargetMode InRenderTargetMode, 
	EShadingPath InShadingPath);

/** Keeps GBufferA for the next frame, when DBuffer decal normal reprojection is enabled (r.Decal.NormalReprojectionEnabled). */
void ExtractNormalsForNextFrameReprojection(
	FRDGBuilder& GraphBuilder,
	const FSceneTextures& SceneTextures,
	const TArray<FViewInfo>& Views);
