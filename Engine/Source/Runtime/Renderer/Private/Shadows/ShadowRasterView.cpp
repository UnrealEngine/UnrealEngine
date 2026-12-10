// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shadows/ShadowRasterView.h"
#include "ScenePrivate.h"
#include "ShadowRendering.h"

extern int32 GPreshadowsForceLowestLOD;

namespace UE::Shadow
{

FMainViewCapture::FMainViewCapture(const FViewInfo& InMainView)
	: MainView(InMainView)
	, SceneView(InMainView.CreateDerivedSceneView())
	, UniformBufferInputs(InMainView.GetDerivedViewUniformBufferInputs())
	, UniformBufferParameters(*InMainView.CachedViewUniformShaderParameters)
	, PrevViewMatrices(InMainView.PrevViewInfo.ViewMatrices)
{
	// State every raster view of this main view shares.
	SceneView.bShouldBindInstancedViewUB = false;
	// Shadow casting is filtered against the main view's hidden and show-only primitives, so raster views don't need copies of them.
	SceneView.HiddenPrimitives.Empty();
	SceneView.ShowOnlyPrimitives.Reset();
	SceneView.SceneViewInitOptions.HiddenPrimitives.Empty();
	SceneView.SceneViewInitOptions.ShowOnlyPrimitives.Reset();
	// Shadow depth does not sample the global distance field: its clipmaps are centered on the main camera, not on the shadow.
	FViewInfo::SetupDefaultGlobalDistanceFieldUniformBufferParameters(UniformBufferParameters);

#if UE_SHADOW_DEBUG_DUMP
	bKeepUniformParametersForDebugDump = Debug::IsDumpPending();
#endif
}

static FViewMatrices MakeRasterViewMatrices(const FSceneView& MainView, const FProjectedShadowInfo& Shadow)
{
	// Only the view transform follows the light, so billboards align to it. The camera's unjittered projection and the matrices derived from
	// it (clip transforms, first person) stay, so camera-facing particles and camera-relative material inputs cast the shadow of what the camera sees.
	FViewMatrices ViewMatrices = MainView.ViewMatrices;
	ViewMatrices.HackRemoveTemporalAAProjectionJitter();
	ViewMatrices.OverrideTranslatedViewMatrix(Shadow.TranslatedWorldToView);
	return ViewMatrices;
}

FShadowRasterView::FShadowRasterView(const FMainViewCapture& MainViewCapture, const FProjectedShadowInfo& Shadow, FGPUSceneDynamicContext& DynamicContext)
	: MainView(MainViewCapture.MainView)
	, OpaqueView(MainViewCapture.SceneView)
	, DynamicPrimitiveCollector(&DynamicContext)
{
	// Off the render thread the view uniform buffer may only be created on a tagged parallel rendering task, and only where those are supported.
	check(IsInRenderingThread() || (FTaskTagScope::IsCurrentTag(ETaskTag::EParallelRenderingThread) && GSupportsParallelRenderingTasksWithSeparateRHIThread));

	// State every subject kind shares. Main FSceneView state comes from the capture, which the render thread no longer changes.
	const FSceneView& MainSceneView = MainViewCapture.SceneView;
	OpaqueView.ViewMatrices = MakeRasterViewMatrices(MainSceneView, Shadow);
	OpaqueView.LODDistanceFactor = MainSceneView.LODDistanceFactor * Shadow.GetLODDistanceFactor();

	EDrawDynamicFlags::Type UniformBufferDrawDynamicFlags = MainSceneView.DrawDynamicFlags;
	if (Shadow.CascadeSettings.bFarShadowCascade)
	{
		UniformBufferDrawDynamicFlags = EDrawDynamicFlags::Type(UniformBufferDrawDynamicFlags | EDrawDynamicFlags::FarShadowCascade);
	}

	{
		FViewInfo::FViewDependentUniformBufferInputs UniformBufferInputs = MainViewCapture.UniformBufferInputs;
		UniformBufferInputs.ViewRect = Shadow.GetOuterViewRect();
		UniformBufferInputs.DrawDynamicFlags = UniformBufferDrawDynamicFlags;

		FViewUniformShaderParameters UniformParameters = MainViewCapture.UniformBufferParameters;
		FViewInfo::SetupViewDependentUniformBufferParameters(OpaqueView, OpaqueView.ViewMatrices, MainViewCapture.PrevViewMatrices, UniformBufferInputs, UniformParameters);
		OpaqueView.ViewUniformBuffer = TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_SingleFrame);

#if UE_SHADOW_DEBUG_DUMP
		if (MainViewCapture.bKeepUniformParametersForDebugDump)
		{
			DebugUniformParameters = MakeUnique<FViewUniformShaderParameters>(UniformParameters);
		}
#endif
	}

	// Opaque subject state.
	const bool bForceLowestLOD = Shadow.bPreShadow && GPreshadowsForceLowestLOD;
	OpaqueView.DrawDynamicFlags = bForceLowestLOD ? EDrawDynamicFlags::ForceLowestLOD : UniformBufferDrawDynamicFlags;
	if (Shadow.IsWholeSceneDirectionalShadow())
	{
		OpaqueView.SetPreShadowTranslation(FVector::ZeroVector);
		OpaqueView.SetDynamicMeshElementsShadowCullFrustum(&Shadow.CascadeSettings.ShadowBoundsAccurate);
	}
	else
	{
		OpaqueView.SetPreShadowTranslation(Shadow.PreShadowTranslation);
		OpaqueView.SetDynamicMeshElementsShadowCullFrustum(&Shadow.CasterOuterFrustum);
	}

	// Translucent and heterogeneous volume subject state, copied from the opaque view so the shared state and uniform buffer are the same.
	if (Shadow.HasTranslucentOrHeterogeneousVolumeSubjects())
	{
		FSceneView& View = TranslucentAndVolumeView.Emplace(OpaqueView);
		View.DrawDynamicFlags = EDrawDynamicFlags::None;
		View.SetPreShadowTranslation(Shadow.PreShadowTranslation);
		View.SetDynamicMeshElementsShadowCullFrustum(&Shadow.CasterOuterFrustum);
	}
}

FPrimitiveViewRelevance FShadowRasterView::GetRelevance(const FPrimitiveSceneInfo& PrimitiveSceneInfo, ERasterSubjectKind Kind) const
{
	const FPrimitiveViewRelevance& MainViewRelevance = MainView.PrimitiveViewRelevanceMap[PrimitiveSceneInfo.GetSceneDataId()];
	if (MainViewRelevance.bInitializedThisFrame)
	{
		return MainViewRelevance;
	}

	return PrimitiveSceneInfo.Proxy->GetViewRelevance(&GetDrawView(Kind));
}

void FShadowRasterView::UploadDynamicPrimitives(FRDGBuilder& GraphBuilder, FGPUScene& GPUScene, UE::Renderer::Private::IShadowInvalidatingInstances* ShadowInvalidatingInstances)
{
	GPUScene.UploadDynamicPrimitiveShaderData(GraphBuilder, DynamicPrimitiveCollector, OpaqueView, MainView.SceneRendererPrimaryViewId, MainView.GetSceneUniforms(), ShadowInvalidatingInstances);
}

} // namespace UE::Shadow
