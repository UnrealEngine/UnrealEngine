// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/PostProcessVisualizeCSMOverlay.h"
#include "ScenePrivate.h"
#include "SceneView.h"
#include "RenderGraphUtils.h"
#include "PixelShaderUtils.h"
#include "SceneRendering.h"
#include "ShadowRendering.h"
#include "Shadows/CSMSceneExtension.h"
#include "ScreenPass.h"
#include "RHIStaticStates.h"
#include "CanvasTypes.h"
#include "Engine/Engine.h"
#include "DebugViewModeHelpers.h"

#if WITH_DEBUG_VIEW_MODES

static TAutoConsoleVariable<int32> CVarVisualizeCSMOverlay(
	TEXT("r.Shadow.VisualizeCSMOverlay"),
	0,
	TEXT("Visualizes CSM + far shadow cascades with a color overlay per cascade.\n")
	TEXT(" 0: Off (default)\n")
	TEXT(" 1: On  - CSM 0..3 = Red/Yellow/Green/Blue, Far 0..3 = Cyan/Orange/Violet/White, Pink = Beyond all cascades\n"),
	ECVF_RenderThreadSafe);

bool IsVisualizeCSMOverlayEnabled(EShaderPlatform Platform)
{
	if (CVarVisualizeCSMOverlay.GetValueOnRenderThread() == 0)
	{
		return false;
	}

	// For now, this shader is never compiled for mobile devices(Android/iOS) so we don't allow it to run there
	return !IsMobilePlatform(Platform) || FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(Platform);
}

class FVisualizeCSMOverlayPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FVisualizeCSMOverlayPS);
	SHADER_USE_PARAMETER_STRUCT(FVisualizeCSMOverlayPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FForwardDirectionalLightShadowMapParameters, ForwardDirLightShadowStruct)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SceneDepthSampler)
		SHADER_PARAMETER(FScreenTransform, PassSvPositionToViewportUV)
		SHADER_PARAMETER(FScreenTransform, ViewportUVToDepthUV)
		SHADER_PARAMETER(FVector4f, CascadeAlphaFractions)
		SHADER_PARAMETER(FVector4f, FarCascadeAlphaFractions)
		SHADER_PARAMETER_ARRAY(FMatrix44f, FarTranslatedWorldToShadowMatrix, [4])
		SHADER_PARAMETER_ARRAY(FVector4f, FarShadowmapMinMax, [4])
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return AllowDebugViewmodes(Parameters.Platform) && (!IsMobilePlatform(Parameters.Platform) || FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(Parameters.Platform));
	}
};

IMPLEMENT_GLOBAL_SHADER(FVisualizeCSMOverlayPS, "/Engine/Private/PostProcessVisualizeCSMOverlay.usf", "MainPS", SF_Pixel);

void RenderVisualizeCSMOverlay( FRDGBuilder& GraphBuilder, TArrayView<FViewInfo> Views, const FMinimalSceneTextures& SceneTextures,	const FScene* Scene, const FVisibleLightInfoArray& VisibleLightInfos)
{
	RDG_EVENT_SCOPE(GraphBuilder, "VisualizeCSMOverlay");

	FRHIBlendState* BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_Zero, BF_One>::GetRHI();

	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		const FViewInfo& View = Views[ViewIndex];

		// Gather this view's cascades into the dense slot mapping the shader indexes with - LightGridInjection compacts populated slots down
		// (CompactNearCascadeSlots / CompactFarCascadeSlots), so alpha, matrices and end-depths must all agree on that same numbering.
		// Bounds must stay tied to the same constants that compaction walks, or the two produce different dense numbering.
		static_assert(GMaxForwardShadowCascades <= 4 && GMaxForwardFarShadowCascades <= 4, "Overlay packs cascade slots into FVector4f / [4] shader arrays");
		const FProjectedShadowInfo* NearCascades[GMaxForwardShadowCascades] = {};
		const FProjectedShadowInfo* FarCascades[GMaxForwardFarShadowCascades] = {};
		// Must be the light the light grid picked, not DirectionalLights[0] - the shader classifies against that light's ForwardDirLightShadowStruct.
		const FLightSceneProxy* SelectedProxy = View.ForwardLightingResources.SelectedForwardDirectionalLightProxy;
		const FLightSceneInfo* SelectedLightInfo = SelectedProxy ? SelectedProxy->GetLightSceneInfo() : nullptr;
		if (Scene && SelectedLightInfo)
		{
			const SceneData::FLightId SceneLightId = SelectedLightInfo->Id;
			if (VisibleLightInfos.IsValidIndex(SceneLightId))
			{
				const FViewInfo* DependentSceneView = IStereoRendering::IsAPrimaryView(View) ? &View : View.GetPrimaryView();
				auto ViewMatches = [DependentSceneView, &View](const FProjectedShadowInfo* ShadowInfo)
				{
					return !ShadowInfo->DependentView || ShadowInfo->DependentView == DependentSceneView || ShadowInfo->DependentView == &View;
				};

				int32 FarShadowSplitIndexBase = MAX_int32;
				for (const FProjectedShadowInfo* ShadowInfo : VisibleLightInfos[SceneLightId].AllProjectedShadows)
				{
					if (ShadowInfo->IsSampledFarShadowCascade() && ViewMatches(ShadowInfo))
					{
						FarShadowSplitIndexBase = FMath::Min(FarShadowSplitIndexBase, ShadowInfo->CascadeSettings.ShadowSplitIndex);
					}
				}

				const FProjectedShadowInfo* NearBySlot[GMaxForwardShadowCascades] = {};
				const FProjectedShadowInfo* FarBySlot[GMaxForwardFarShadowCascades] = {};
				for (const FProjectedShadowInfo* ShadowInfo : VisibleLightInfos[SceneLightId].AllProjectedShadows)
				{
					if (!ViewMatches(ShadowInfo) || !ShadowInfo->IsWholeSceneDirectionalShadow() || ShadowInfo->HasVirtualShadowMap()
						|| !ShadowInfo->bAllocated || ShadowInfo->bIsDynamicOnly)
					{
						continue;
					}
					const bool bFar = ShadowInfo->CascadeSettings.bFarShadowCascade;
					if (bFar && FarShadowSplitIndexBase == MAX_int32)
					{
						continue;
					}

					const int32 Slot = bFar ? (ShadowInfo->CascadeSettings.ShadowSplitIndex - FarShadowSplitIndexBase) : ShadowInfo->CascadeSettings.ShadowSplitIndex;
					const int32 SlotCount = bFar ? GMaxForwardFarShadowCascades : GMaxForwardShadowCascades;
					if (Slot >= 0 && Slot < SlotCount)
					{
						(bFar ? FarBySlot : NearBySlot)[Slot] = ShadowInfo;
					}
				}

				int32 OutSlot = 0;
				for (int32 Slot = 0; Slot < GMaxForwardShadowCascades; ++Slot)
				{
					if (NearBySlot[Slot])
					{
						NearCascades[OutSlot++] = NearBySlot[Slot];
					}
				}

				OutSlot = 0;
				for (int32 Slot = 0; Slot < GMaxForwardFarShadowCascades; ++Slot)
				{
					if (FarBySlot[Slot])
					{
						FarCascades[OutSlot++] = FarBySlot[Slot];
					}
				}
			}
		}

		// Validity-mode reuse shows steady half alpha with a one-frame full-alpha pop on re-render; interval mode fades toward the next re-render.
		FVector4f CascadeAlphaFractions(1.0f, 1.0f, 1.0f, 1.0f);
		FVector4f FarCascadeAlphaFractions(1.0f, 1.0f, 1.0f, 1.0f);
		if (Scene && CVarCSMShadowDepthReuse.GetValueOnRenderThread())
		{
			const uint32 CurrentFrame = Scene->GetFrameNumberRenderThread();
			const int32 NearInterval = FMath::Max(1, CVarCSMShadowDepthReuseInterval.GetValueOnRenderThread());
			// Far cascades fade on the interval the renderer actually uses for their static pass: FarInterval when set (>=0), otherwise the near Interval.
			const int32 FarIntervalCVar = CVarCSMShadowDepthReuseFarInterval.GetValueOnRenderThread();
			const int32 FarInterval = FMath::Max(1, FarIntervalCVar >= 0 ? FarIntervalCVar : CVarCSMShadowDepthReuseInterval.GetValueOnRenderThread());
			const FCSMSceneExtension& CSMExt = Scene->GetExtension<FCSMSceneExtension>();

			auto ComputeAlpha = [&CSMExt, CurrentFrame](const FProjectedShadowInfo* ShadowInfo, int32 Interval, float& OutAlpha)
			{
				const TArray<FCSMDepthReuse>* DepthReuseArray = CSMExt.GetCSMDepthReuseData(ShadowInfo->GetLightSceneInfo().Id);
				const int32 ReuseIndex = ShadowInfo->GetCSMShadowDepthReuseIndex();
				if (!DepthReuseArray || !DepthReuseArray->IsValidIndex(ReuseIndex))
				{
					return;
				}
				const FCSMDepthReuse& DepthReuse = (*DepthReuseArray)[ReuseIndex];
				if (!DepthReuse.PreviousAtlas.IsValid() || DepthReuse.FrozenSplitFar <= 0.0f)
				{
					return;
				}
				if (ShadowInfo->IsCSMValidityReuseEligible())
				{
					OutAlpha = (DepthReuse.PreviousRenderDepthFrameNumber == CurrentFrame) ? 1.0f : 0.5f;
				}
				else if (Interval > 1)
				{
					const uint32 FramesUsed = (CurrentFrame - DepthReuse.PreviousRenderDepthFrameNumber) % (uint32)Interval;
					const uint32 FramesRemaining = (uint32)Interval - FramesUsed;
					OutAlpha = float(FramesRemaining - 1) / float(Interval - 1);
				}
			};

			for (int32 Slot = 0; Slot < GMaxForwardShadowCascades; ++Slot)
			{
				if (NearCascades[Slot]) { ComputeAlpha(NearCascades[Slot], NearInterval, CascadeAlphaFractions[Slot]); }
			}
			for (int32 Slot = 0; Slot < GMaxForwardFarShadowCascades; ++Slot)
			{
				if (FarCascades[Slot]) { ComputeAlpha(FarCascades[Slot], FarInterval, FarCascadeAlphaFractions[Slot]); }
			}
		}

		// The desktop forward UB only carries near-cascade matrices, so the overlay plumbs the far ones itself to classify against them.
		FMatrix44f FarTranslatedWorldToShadowMatrix[GMaxForwardFarShadowCascades];
		FVector4f FarShadowmapMinMax[GMaxForwardFarShadowCascades];
		for (int32 Slot = 0; Slot < GMaxForwardFarShadowCascades; ++Slot)
		{
			FarTranslatedWorldToShadowMatrix[Slot] = FMatrix44f::Identity;
			FarShadowmapMinMax[Slot] = FVector4f(0, 0, 0, 0);
		}
		{
			const FMatrix TranslatedWorldToWorld = FTranslationMatrix(-View.ViewMatrices.GetPreViewTranslation());
			for (int32 Slot = 0; Slot < GMaxForwardFarShadowCascades; ++Slot)
			{
				if (const FProjectedShadowInfo* ShadowInfo = FarCascades[Slot])
				{
					FVector4f MinMax(0, 0, 0, 0);
					const FMatrix WorldToShadow = ShadowInfo->GetWorldToShadowMatrix(MinMax);
					FarTranslatedWorldToShadowMatrix[Slot] = FMatrix44f(TranslatedWorldToWorld * WorldToShadow);
					FarShadowmapMinMax[Slot] = MinMax;
				}
			}
		}

		FVisualizeCSMOverlayPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FVisualizeCSMOverlayPS::FParameters>();

		PassParameters->ViewUniformBuffer = View.ViewUniformBuffer;
		PassParameters->ForwardDirLightShadowStruct = View.ForwardLightingResources.ForwardDirLightShadowUniformBuffer
			? View.ForwardLightingResources.ForwardDirLightShadowUniformBuffer
			: CreateDummyForwardDirLightShadowUniformBuffer(GraphBuilder);
		PassParameters->SceneDepthTexture = SceneTextures.Depth.Resolve;
		PassParameters->SceneDepthSampler = TStaticSamplerState<SF_Point>::GetRHI();
		PassParameters->PassSvPositionToViewportUV = FScreenTransform::SvPositionToViewportUV(View.ViewRect);
		PassParameters->ViewportUVToDepthUV = FScreenTransform::ChangeTextureBasisFromTo(
			FScreenPassTextureViewport(SceneTextures.Depth.Resolve, View.ViewRect),
			FScreenTransform::ETextureBasis::ViewportUV,
			FScreenTransform::ETextureBasis::TextureUV);
		PassParameters->CascadeAlphaFractions      = CascadeAlphaFractions;
		PassParameters->FarCascadeAlphaFractions   = FarCascadeAlphaFractions;
		for (int32 K = 0; K < GMaxForwardFarShadowCascades; ++K)
		{
			PassParameters->FarTranslatedWorldToShadowMatrix[K] = FarTranslatedWorldToShadowMatrix[K];
			PassParameters->FarShadowmapMinMax[K]               = FarShadowmapMinMax[K];
		}
		PassParameters->RenderTargets[0] = FRenderTargetBinding(SceneTextures.Color.Target, ERenderTargetLoadAction::ELoad);

		TShaderMapRef<FVisualizeCSMOverlayPS> PixelShader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass<FVisualizeCSMOverlayPS>(
			GraphBuilder, View.ShaderMap,
			RDG_EVENT_NAME("VisualizeCSMOverlay View:%d", ViewIndex),
			PixelShader, PassParameters, View.ViewRect, BlendState);

		// Diagnostic snapshot of the GPU-bound shadow params to show as part of an on screen legend
		uint32 DiagNumCascades = 0;
		FVector4f DiagCascadeEndDepths(0.0f);
		uint32 DiagNumFarCascades = 0;
		FVector4f DiagFarShadowEndDepths(0.0f);
		if (const FForwardDirectionalLightShadowMapParameters* DirShadowParams = View.ForwardLightingResources.ForwardDirLightShadowParameters)
		{
			DiagNumCascades = DirShadowParams->NumDirectionalLightCascades;
			DiagCascadeEndDepths = DirShadowParams->CascadeEndDepths;
			DiagNumFarCascades = DirShadowParams->NumFarShadowCascades;
			DiagFarShadowEndDepths = DirShadowParams->FarShadowEndDepths;
		}

		const FScreenPassRenderTarget LegendOutput(SceneTextures.Color.Target, View.UnscaledViewRect, ERenderTargetLoadAction::ELoad);
		AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("CSMOverlayLegend View:%d", ViewIndex), View, LegendOutput,
			[DiagNumCascades, DiagCascadeEndDepths, DiagNumFarCascades, DiagFarShadowEndDepths](FCanvas& Canvas)
			{
				static const FLinearColor Colors[9] = 
				{
					FLinearColor(1, 0, 0),    FLinearColor(1, 1, 0),   FLinearColor(0, 1, 0),    FLinearColor(0, 0, 1),
					FLinearColor(0, 1, 1),    FLinearColor(1, 0.5, 0), FLinearColor(0.5, 0, 1),  FLinearColor(1, 1, 1),
					FLinearColor(1, 0, 1)
				};
				static const TCHAR* Labels[9] = 
				{
					TEXT("CSM Cascade 0"), TEXT("CSM Cascade 1"), TEXT("CSM Cascade 2"), TEXT("CSM Cascade 3"),
					TEXT("Far Cascade 0"), TEXT("Far Cascade 1"), TEXT("Far Cascade 2"), TEXT("Far Cascade 3"),
					TEXT("Beyond Cascades")
				};

				UFont* Font = GEngine->GetSmallFont();
				const int32 LineHeight = 16;
				for (int32 i = 0; i < 9; ++i)
				{
					Canvas.DrawShadowedString(20, 20 + i * LineHeight, Labels[i], Font, Colors[i]);
				}

				// Unused cascade slots are initialized to MAX_FLT but display them as 0.0 to keep the legend readable
				auto SanitizeForDisplay = [](float V) { return V >= MAX_FLT ? 0.0f : V; };

				const FString DiagLine1 = FString::Printf(TEXT("NumDirCascades=%u  NumFarCascades=%u"), DiagNumCascades, DiagNumFarCascades);
				const FString DiagLine2 = FString::Printf(TEXT("CSMEndDepths=[%.1f, %.1f, %.1f, %.1f]"),
					SanitizeForDisplay(DiagCascadeEndDepths.X), SanitizeForDisplay(DiagCascadeEndDepths.Y),
					SanitizeForDisplay(DiagCascadeEndDepths.Z), SanitizeForDisplay(DiagCascadeEndDepths.W));
				const FString DiagLine3 = FString::Printf(TEXT("FarShadowEndDepths=[%.1f, %.1f, %.1f, %.1f]"),
					SanitizeForDisplay(DiagFarShadowEndDepths.X), SanitizeForDisplay(DiagFarShadowEndDepths.Y),
					SanitizeForDisplay(DiagFarShadowEndDepths.Z), SanitizeForDisplay(DiagFarShadowEndDepths.W));
				Canvas.DrawShadowedString(20, 20 + 9 * LineHeight + 8,  *DiagLine1, Font, FLinearColor::White);
				Canvas.DrawShadowedString(20, 20 + 10 * LineHeight + 8, *DiagLine2, Font, FLinearColor::White);
				Canvas.DrawShadowedString(20, 20 + 11 * LineHeight + 8, *DiagLine3, Font, FLinearColor::White);
			});
	}
}

#endif // WITH_DEBUG_VIEW_MODES
