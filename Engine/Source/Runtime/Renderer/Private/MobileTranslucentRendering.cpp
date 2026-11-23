// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneRendering.h"
#include "RenderCore.h"
#include "TranslucentRendering.h"

bool FMobileSceneRenderer::ShouldRenderMobileTranslucency(const FViewInfo& View, ETranslucencyPass::Type TranslucencyPass, TArrayView<FViewInfo> FamilyViewInfos)
{
	const FSceneViewFamily& ViewFamily = *View.Family;

	return !ViewFamily.UseDebugViewPS() && ViewFamily.EngineShowFlags.Translucency && ShouldRenderTranslucency(TranslucencyPass, FamilyViewInfos);
}

void FMobileSceneRenderer::RenderTranslucency(FRHICommandList& RHICmdList, const FViewInfo& View, EMeshPass::Type InStandardTranslucencyMeshPass, const FInstanceCullingDrawParams* InTranslucencyInstanceCullingDrawParams)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(RenderTranslucency);
	SCOPE_CYCLE_COUNTER(STAT_TranslucencyDrawTime);

	RHI_BREADCRUMB_EVENT_STAT(RHICmdList, Translucency, "Translucency");

	RHICmdList.SetViewport(View.ViewRect.Min.X, View.ViewRect.Min.Y, 0.0f, View.ViewRect.Max.X, View.ViewRect.Max.Y, 1.0f);

	if (auto* Pass = View.ParallelMeshDrawCommandPasses[InStandardTranslucencyMeshPass])
	{
		Pass->Draw(RHICmdList, InTranslucencyInstanceCullingDrawParams);
	}
}
