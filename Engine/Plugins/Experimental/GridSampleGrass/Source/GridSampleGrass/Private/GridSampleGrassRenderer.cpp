// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GridSampleGrassRenderer.h"

#include "CommonRenderResources.h"
#include "GlobalRenderResources.h"
#include "PipelineStateCache.h"
#include "GridSampleGrassSceneProxy.h"
#include "GridSampleGrassShaders.h"
#if !UE_SERVER
#include "PostProcess/MobilePostProcessInputs.h"
#include "PostProcess/PostProcessInputs.h"
#include "FXRenderingUtils.h"
#endif
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "GridSampleGrassInteractorComponent.h"

void FGridSampleGrassViewExtension::SetupViewFamily(FSceneViewFamily& InViewFamily)
{
	FSceneInterface* Scene = InViewFamily.Scene;
	UWorld* World = Scene ? Scene->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}

	FGridSampleGrassSceneRegistry::FFrameData FrameData;
	FGridSampleGrassInteractorRegistry::Get().Collect(World, FrameData.Interactors);
	FrameData.DeltaSeconds = InViewFamily.Time.GetDeltaWorldTimeSeconds();

	FGridSampleGrassSceneRegistry& Registry = FGridSampleGrassSceneRegistry::Get();
	ENQUEUE_RENDER_COMMAND(GridSampleGrassFrameData)([&Registry, Scene, MovedFrameData = MoveTemp(FrameData)](FRHICommandListImmediate&) mutable
	{
		Registry.SetFrameData_RenderThread(Scene, MoveTemp(MovedFrameData));
	});
}

void FGridSampleGrassViewExtension::PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
	if (!GridSampleGrassCVars::IsEnabled() || InView.bIsSceneCapture || InView.bIsReflectionCapture || InView.bIsPlanarReflection)
	{
		return;
	}
	FGridSampleGrassSceneRegistry::Get().AddPassesForView_RenderThread(GraphBuilder, InView);
}

#if !UE_SERVER
void FGridSampleGrassViewExtension::PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs)
{
	if (GridSampleGrassCVars::IsEnabled() && !View.bIsSceneCapture && Inputs.SceneTextures)
	{
		FGridSampleGrassSceneRegistry::Get().AddDebugOverlay_RenderThread(GraphBuilder, View, UE::FXRenderingUtils::GetRawViewRectUnsafe(View), Inputs.SceneTextures->GetContents()->SceneColorTexture);
	}
}

void FGridSampleGrassViewExtension::PrePostProcessPassMobile_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FMobilePostProcessingInputs& Inputs)
{
	if (GridSampleGrassCVars::IsEnabled() && !View.bIsSceneCapture && Inputs.SceneTextures)
	{
		FGridSampleGrassSceneRegistry::Get().AddDebugOverlay_RenderThread(GraphBuilder, View, UE::FXRenderingUtils::GetRawViewRectUnsafe(View), Inputs.SceneTextures->GetContents()->SceneColorTexture);
	}
}
#endif // !UE_SERVER

FGridSampleGrassSceneRegistry& FGridSampleGrassSceneRegistry::Get()
{
	static FGridSampleGrassSceneRegistry Singleton;
	return Singleton;
}

void FGridSampleGrassSceneRegistry::EnsureViewExtension_GameThread()
{
	check(IsInGameThread());
	if (!ViewExtension.IsValid())
	{
		ViewExtension = FSceneViewExtensions::NewExtension<FGridSampleGrassViewExtension>();
	}
}

void FGridSampleGrassSceneRegistry::ReleaseViewExtension_GameThread()
{
	check(IsInGameThread());
	ViewExtension.Reset();
}

void FGridSampleGrassSceneRegistry::Register_RenderThread(FGridSampleGrassSceneProxy* Proxy)
{
	Proxies.AddUnique(Proxy);
}

void FGridSampleGrassSceneRegistry::Unregister_RenderThread(FGridSampleGrassSceneProxy* Proxy)
{
	const void* Scene = &Proxy->GetScene();
	Proxies.RemoveSingleSwap(Proxy);

	// The last proxy for a scene takes the frame data entry with it, nothing else prunes the map, and scene addresses get reused.
	for (const FGridSampleGrassSceneProxy* Remaining : Proxies)
	{
		if (&Remaining->GetScene() == Scene)
		{
			return;
		}
	}
	SceneFrameData.Remove(Scene);
}

void FGridSampleGrassSceneRegistry::SetFrameData_RenderThread(const void* Scene, FFrameData&& FrameData)
{
	// Only scenes with grass keep an entry, or every preview and utility scene would add one for the process lifetime.
	for (const FGridSampleGrassSceneProxy* Proxy : Proxies)
	{
		if (&Proxy->GetScene() == Scene)
		{
			SceneFrameData.FindOrAdd(Scene) = MoveTemp(FrameData);
			return;
		}
	}
}

BEGIN_SHADER_PARAMETER_STRUCT(FGridSampleGrassDebugOverlayParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FGridSampleGrassDebugBlitPS::FParameters, PS)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

void FGridSampleGrassSceneRegistry::AddDebugOverlay_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FIntRect& ViewRect, FRDGTextureRef SceneColor)
{
	// One mode, showing seed, deformation, atlas, exclusion coverage and height at once along the bottom edge.
	if (GridSampleGrassCVars::GetDebugMode() != EGridSampleGrassDebugMode::AllOverlays || !SceneColor)
	{
		return;
	}

	const EGridSampleGrassDebugTexture OverlayTextures[5] = {
		EGridSampleGrassDebugTexture::Seed,
		EGridSampleGrassDebugTexture::Deformation,
		EGridSampleGrassDebugTexture::ImpostorAtlas,
		EGridSampleGrassDebugTexture::Coverage,
		EGridSampleGrassDebugTexture::Height };

	constexpr int32 OverlayGap = 8;
	constexpr int32 OverlayCount = UE_ARRAY_COUNT(OverlayTextures);
	const int32 OverlaySize = FMath::Min(ViewRect.Height() / 4, (ViewRect.Width() - (OverlayCount - 1) * OverlayGap) / OverlayCount);
	if (OverlaySize <= 0)
	{
		return;
	}
	const FSceneInterface* Scene = View.Family->Scene;
	const FString DebugField = GridSampleGrassCVars::GetDebugField();
	for (FGridSampleGrassSceneProxy* Proxy : Proxies)
	{
		if (&Proxy->GetScene() != Scene || (!DebugField.IsEmpty() && !Proxy->GetDebugName().Contains(DebugField)))
		{
			continue;
		}

		int32 SlotIndex = 0;
		for (const EGridSampleGrassDebugTexture DebugTexture : OverlayTextures)
		{
			FVector2f UVOffset;
			TRefCountPtr<IPooledRenderTarget> Pooled = Proxy->GetDebugTexture(DebugTexture, View, UVOffset);
			if (!Pooled.IsValid())
			{
				continue;
			}

			const int32 OverlayX = ViewRect.Min.X + SlotIndex * (OverlaySize + OverlayGap);

			FGridSampleGrassDebugOverlayParameters* Parameters = GraphBuilder.AllocParameters<FGridSampleGrassDebugOverlayParameters>();
			Parameters->PS.DebugTexture = GraphBuilder.RegisterExternalTexture(Pooled, TEXT("GridSampleGrass.DebugSource"));
			Parameters->PS.DebugSampler = DebugTexture == EGridSampleGrassDebugTexture::Seed ? TStaticSamplerState<SF_Point, AM_Wrap, AM_Wrap>::GetRHI() : TStaticSamplerState<SF_Point>::GetRHI();
			Parameters->PS.DebugUVOffset = UVOffset;
			Parameters->PS.DebugChannelMode = (DebugTexture == EGridSampleGrassDebugTexture::Coverage) ? 1u : (DebugTexture == EGridSampleGrassDebugTexture::Height) ? 2u : 0u;
			Parameters->RenderTargets[0] = FRenderTargetBinding(SceneColor, ERenderTargetLoadAction::ELoad);
			const FGridSampleGrassDebugBlitPS::FParameters PSParameters = Parameters->PS;
			const EShaderPlatform ShaderPlatform = View.GetShaderPlatform();
			++SlotIndex;

			GraphBuilder.AddPass(RDG_EVENT_NAME("GridSampleGrass.DebugOverlay %d", (int32)DebugTexture), Parameters, ERDGPassFlags::Raster,
				[PSParameters, OverlaySize, OverlayX, ViewRect, ShaderPlatform](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				TShaderMapRef<FGridSampleGrassDebugBlitVS> VertexShader(GetGlobalShaderMap(ShaderPlatform));
				TShaderMapRef<FGridSampleGrassDebugBlitPS> PixelShader(GetGlobalShaderMap(ShaderPlatform));

				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
				GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				GraphicsPSOInit.PrimitiveType = PT_TriangleList;
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

				RHICmdList.SetViewport((float)OverlayX, (float)(ViewRect.Max.Y - OverlaySize), 0.0f, (float)(OverlayX + OverlaySize), (float)ViewRect.Max.Y, 1.0f);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PSParameters);
				RHICmdList.DrawPrimitive(0, 1, 1);
			});
		}
		// One proxy's worth of overlays only; a second field in the same scene would draw over them.
		return;
	}
}

void FGridSampleGrassSceneRegistry::AddPassesForView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& View)
{
	const FSceneInterface* Scene = View.Family->Scene;
	const FFrameData* FrameData = SceneFrameData.Find(Scene);
	static const FFrameData DefaultFrameData;
	const FFrameData& Data = FrameData ? *FrameData : DefaultFrameData;

	for (FGridSampleGrassSceneProxy* Proxy : Proxies)
	{
		if (&Proxy->GetScene() == Scene)
		{
			Proxy->AddComputePasses_RenderThread(GraphBuilder, View, Data.Interactors, Data.DeltaSeconds);
		}
	}
}


FGridSampleGrassInteractorRegistry& FGridSampleGrassInteractorRegistry::Get()
{
	static FGridSampleGrassInteractorRegistry Singleton;
	return Singleton;
}

void FGridSampleGrassInteractorRegistry::Add(UGridSampleGrassInteractorComponent* Component)
{
	Components.AddUnique(Component);
}

void FGridSampleGrassInteractorRegistry::Remove(UGridSampleGrassInteractorComponent* Component)
{
	Components.RemoveSingleSwap(Component);
}

void FGridSampleGrassInteractorRegistry::Collect(const UWorld* World, TArray<FGridSampleGrassInteractor>& OutInteractors) const
{
	OutInteractors.Reset();
	for (const TWeakObjectPtr<UGridSampleGrassInteractorComponent>& WeakComponent : Components)
	{
		const UGridSampleGrassInteractorComponent* Component = WeakComponent.Get();
		if (Component && Component->GetWorld() == World)
		{
			FGridSampleGrassInteractor& Interactor = OutInteractors.AddDefaulted_GetRef();
			const FVector Location = Component->GetComponentLocation();
			Interactor.PositionCm = FVector2f((float)Location.X, (float)Location.Y);
			Interactor.RadiusCm = Component->RadiusCm;
			Interactor.VelocityCmPerSec = Component->GetVelocityCmPerSec();
		}
	}
}
