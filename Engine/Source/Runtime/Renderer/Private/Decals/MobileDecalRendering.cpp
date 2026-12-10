// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MobileDecalRendering.cpp: Decals for mobile renderer
=============================================================================*/

#include "DataDrivenShaderPlatformInfo.h"
#include "Decals/DecalRendering.h"
#include "Decals/DecalRenderingCommon.h"
#include "MeshDrawCommands.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderCore.h"
#include "RenderGraphBuilder.h"
#include "RenderUtils.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "SceneRendering.h"
#include "Stats/Stats.h"

static bool DoesPlatformSupportDecals(EShaderPlatform ShaderPlatform)
{
	if (!IsMobileHDR())
	{
		// Vulkan uses sub-pass to fetch SceneDepth
		if (IsVulkanPlatform(ShaderPlatform) ||
			IsSimulatedPlatform(ShaderPlatform) ||
			// Some Androids support SceneDepth fetch
			(IsAndroidOpenGLESPlatform(ShaderPlatform) && GSupportsShaderDepthStencilFetch))
		{
			return true;
		}

		// Metal needs DepthAux to fetch depth, and its not availle in LDR mode
		return false;
	}

	// HDR always supports decals
	return true;
}

void FMobileSceneRenderer::RenderDecals(FRHICommandList& RHICmdList, FViewInfo& View, const EDecalRenderTargetMode InRenderTargetMode, const FInstanceCullingDrawParams* InInstanceCullingDrawParams)
{
	// The mesh decal passes hold the projected decals, which do not draw in views without decals (show flag included).
	if (!DoesPlatformSupportDecals(View.GetShaderPlatform()) || !AreDecalsEnabled(View) || View.bIsPlanarReflection)
	{
		return;
	}

	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(RenderDecals);
	SCOPE_CYCLE_COUNTER(STAT_DecalsDrawTime);

	// Mesh decals and projected decals (decal primitives), one mesh pass per render target mode.
	const EMeshPass::Type DecalMeshPassType = DecalRendering::GetMeshPassType(InRenderTargetMode);
	if (HasAnyDraw(View.ParallelMeshDrawCommandPasses[DecalMeshPassType]))
	{
		SCOPED_DRAW_EVENT(RHICmdList, Decals);
		RHICmdList.SetViewport(View.ViewRect.Min.X, View.ViewRect.Min.Y, 0, View.ViewRect.Max.X, View.ViewRect.Max.Y, 1);
		View.ParallelMeshDrawCommandPasses[DecalMeshPassType]->Draw(RHICmdList, InInstanceCullingDrawParams);
	}
}

void FMobileSceneRenderer::RenderDBuffer(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& InViews, FSceneTextures& SceneTextures, FDBufferTextures& DBufferTextures)
{
	RDG_EVENT_SCOPE(GraphBuilder, "RenderDBuffer");
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RenderDBuffer);

	for (int32 ViewIndex = 0; ViewIndex < InViews.Num(); ++ViewIndex)
	{
		FViewInfo& View = InViews[ViewIndex];

		if (!View.ShouldRenderView() || !AreDecalsEnabled(View))
		{
			continue;
		}

		// Mesh and projected decals of the DBuffer stage draw in the DBuffer mesh decal pass.
		AddDecalPass(GraphBuilder, View, SceneTextures, &DBufferTextures, EDecalRenderStage::BeforeBasePass);
	}
}
