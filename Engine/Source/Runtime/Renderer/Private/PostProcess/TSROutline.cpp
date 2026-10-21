// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/TSROutline.h"
#include "PostProcess/TemporalAA.h"
#include "PostProcess/PostProcessMaterial.h"
#include "PostProcess/PostProcessing.h"
#include "SceneRendering.h"
#include "MaterialShared.h"
#include "MaterialCachedData.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialExpressionOutlineLerp.h"
#include "Materials/MaterialInterface.h"
#include "RenderGraphUtils.h"

TAutoConsoleVariable<int32> CVarTSROutline(
	TEXT("r.TSR.Outline"), 0,
	TEXT("Accumulates the outline of post process materials using the Outline Lerp node in its own geometry validated TSR history\n")
	TEXT("and recombines it with the color after the upscale (RGB mode only).\n")
	TEXT(" 0: off (default), the node behaves as Lerp + Max;\n")
	TEXT(" 1: on."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineHistorySampleCount(
	TEXT("r.TSR.Outline.HistorySampleCount"), 16.0f,
	TEXT("Samples the outline history accumulates per output pixel on static content (color: r.TSR.History.SampleCount).\n")
	TEXT("Clamped to 1x..16x of the color's. Higher: steadier static lines, slower response of lines not tied to geometry."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineRotationErrorMultiplier(
	TEXT("r.TSR.Outline.RotationErrorMultiplier"), 6.0f,
	TEXT("Geometric validation tolerance in units of the per pixel DeviceZ error, on top of the parallax disocclusion's local depth variation."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineSlopeTolerance(
	TEXT("r.TSR.Outline.SlopeTolerance"), 1.0f,
	TEXT("Pixels of local depth slope added to the geometric validation tolerance (grazing planes sample a different depth every frame)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineVelocityWeightClampingSampleCount(
	TEXT("r.TSR.Outline.Velocity.WeightClampingSampleCount"), 0.0f,
	TEXT("Outline samples kept at >= r.TSR.Velocity.WeightClampingPixelSpeed of motion (like r.TSR.Velocity.WeightClampingSampleCount for the color).\n")
	TEXT(" <= 0: no velocity clamp (default); the shader receives a negative amplitude and keeps the full history under motion."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineRingFollowPixels(
	TEXT("r.TSR.Outline.RingFollowPixels"), 0.5f,
	TEXT("Moving silhouette ring texels reprojected within this many input pixels of the silhouette's motion keep a motion weighted history.\n")
	TEXT("Negative: off."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineResponsiveSampleCount(
	TEXT("r.TSR.Outline.ResponsiveSampleCount"), 2.0f,
	TEXT("Most samples the outline history keeps on responsive pixels (objects moving in world space, pixel-animated materials, the\n")
	TEXT("node's Responsive input), in units of r.TSR.History.SampleCount: a contour slides over an animating surface, so its line\n")
	TEXT("history must follow the frame within a couple of frames in both directions (default 2, like r.TSR.Velocity.WeightClampingSampleCount).\n")
	TEXT(" <= 0: no cap, the responsive clamp to the current taps' range alone."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineMovingObjectPixels(
	TEXT("r.TSR.Outline.MovingObjectPixels"), 0.5f,
	TEXT("A pixel whose object moves relative to the world by more than this many input pixels per frame (its reprojection against the\n")
	TEXT("camera-only reprojection of its depth), and the pixels next to it, are responsive: their line history follows the frame.\n")
	TEXT("Camera motion does not count. Motion is stored up to 4 pixels; larger values mark pixels at 4 or more. Negative: off."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarTSROutlineMovingSilhouetteThreshold(
	TEXT("r.TSR.Outline.MovingSilhouetteThreshold"), 0.05f,
	TEXT("Moving silhouette ring test: which depth dilation marks are treated as a silhouette moving relative to what is behind it.\n")
	TEXT(" >= 0: marks whose dilated velocity differs from a neighbor's by more than this many input pixels per frame (default 0.05:\n")
	TEXT("   above the velocity noise floor, below the slow parallax of distant silhouettes that trails with the reprojection edge test);\n")
	TEXT(" < 0: marks on a reprojection edge instead (no velocity loads, effective threshold about 0.1)."),
	ECVF_RenderThreadSafe);

bool IsTSROutlineEnabled(const FViewInfo& View)
{
	const int32 AlphaChannel = GetTSRMainPassConfig(View).AlphaChannel;
	const bool bSupportsAlpha = AlphaChannel >= 0 ? (AlphaChannel > 0) : IsPostProcessingWithAlphaChannelSupported();
	return GetMainTAAPassConfig(View) == EMainTAAPassConfig::TSR
		&& !bSupportsAlpha
		&& CVarTSROutline.GetValueOnRenderThread() != 0
		&& View.Family->EngineShowFlags.PostProcessing;
}

const FMaterial* FindTSROutlineMaterial(const FViewInfo& View, bool bManualStencilTest, TArrayView<const UMaterialInterface* const> BeforeDOF, TArrayView<const UMaterialInterface* const> AfterDOF, bool& bOutStencilTest)
{
	bOutStencilTest = false;
	for (TArrayView<const UMaterialInterface* const> Chain : { BeforeDOF, AfterDOF })
	{
		for (const UMaterialInterface* MaterialInterface : Chain)
		{
			if (!MaterialInterface || !MaterialInterface->IsPostProcessMaterial())
			{
				continue;
			}
			// The material the post process pass will draw.
			const FMaterial* Material = GetPostProcessMaterialToRender(View, bManualStencilTest, MaterialInterface);
			if (Material && Material->GetCachedExpressionData().bHasOutlineLerp)
			{
				// Only materials that write the scene color; a UserSceneTexture writer's lines never reach it.
				const FName UserSceneTextureOutput = MaterialInterface->GetRenderProxy()->GetUserSceneTextureOutput(Material);
				if (!(UserSceneTextureOutput.IsNone() || UserSceneTextureOutput == FName(TEXT("SceneColor"))))
				{
					continue;
				}
				bOutStencilTest = Material->IsStencilTestEnabled();
				return Material;
			}
		}
	}
	return nullptr;
}

FTSROutlineMaterialConstants GetTSROutlineMaterialConstants(const FMaterial* Material)
{
	const FMaterialCachedExpressionData& CachedData = Material->GetCachedExpressionData();
	FTSROutlineMaterialConstants Constants;
	if (CachedData.OutlineLerpParameters.Num() >= int32(EOutlineLerpCachedParameter::Num))
	{
		const TArray<float>& P = CachedData.OutlineLerpParameters;
		Constants.LuminanceFactors = FVector3f(P[int32(EOutlineLerpCachedParameter::LuminanceFactorR)], P[int32(EOutlineLerpCachedParameter::LuminanceFactorG)], P[int32(EOutlineLerpCachedParameter::LuminanceFactorB)]);
		Constants.DesaturationFraction = P[int32(EOutlineLerpCachedParameter::DesaturationFraction)];
		Constants.LineScaleMax = FMath::Max(P[int32(EOutlineLerpCachedParameter::LineScaleMax)], 0.001f);
		Constants.FocusFadeRadius = FMath::Max(P[int32(EOutlineLerpCachedParameter::FocusFadeRadius)], 0.0f);
	}
	return Constants;
}

FRDGTextureRef CreateTSROutlineSideOutput(FRDGBuilder& GraphBuilder, FIntPoint Extent, bool bClear)
{
	FRDGTextureRef Texture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Extent, PF_R16_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV),
		TEXT("TSR.Outline.SideOutput"));
	// Cleared to "no line" when a stencil test can leave texels unwritten.
	if (bClear)
	{
		const uint32 ClearValues[4] = { 0x00FFu, 0, 0, 0 };   // OUTLINE_SIDE_OUTPUT_CLEAR
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Texture), ClearValues);
	}
	return Texture;
}

float GetTSROutlineMovingSilhouetteThreshold()
{
	return CVarTSROutlineMovingSilhouetteThreshold.GetValueOnRenderThread();
}

float GetTSROutlineHistorySampleCount()
{
	return CVarTSROutlineHistorySampleCount.GetValueOnRenderThread();
}

float GetTSROutlineVelocityWeightClampingSampleCount()
{
	return CVarTSROutlineVelocityWeightClampingSampleCount.GetValueOnRenderThread();
}

void SetupTSROutlineParameters(
	FTSROutlineParameters& OutParameters,
	const FTSROutlineMaterialConstants& Constants,
	float ColorHistorySampleCount,
	float ColorHistoryHisteresis,
	bool bValidPrevDepth,
	FRDGTextureRef SceneDepthTexture,
	FRDGTextureRef PrevDepthHistoryTexture,
	FIntRect PrevInputViewportRect)
{
	OutParameters.LuminanceFactors = Constants.LuminanceFactors;
	OutParameters.DesaturationFraction = Constants.DesaturationFraction;
	OutParameters.LineScaleMax = Constants.LineScaleMax;
	OutParameters.FocusFadeRadius = Constants.FocusFadeRadius;
	OutParameters.SampleCountMultiplier = FMath::Clamp(GetTSROutlineHistorySampleCount() / FMath::Max(ColorHistorySampleCount, 1.0f), 1.0f, 16.0f);

	const float VelocitySampleCount = GetTSROutlineVelocityWeightClampingSampleCount();
	OutParameters.WeightClampingPixelSpeedAmplitude = VelocitySampleCount > 0.0f ? FMath::Clamp(1.0f - VelocitySampleCount * ColorHistoryHisteresis, 0.0f, 1.0f) : -1.0f;
	OutParameters.RingFollowPixels = CVarTSROutlineRingFollowPixels.GetValueOnRenderThread();
	OutParameters.ResponsiveSampleCount = CVarTSROutlineResponsiveSampleCount.GetValueOnRenderThread();
	OutParameters.MovingObjectPixels = CVarTSROutlineMovingObjectPixels.GetValueOnRenderThread();
	OutParameters.MovingSilhouetteThreshold = CVarTSROutlineMovingSilhouetteThreshold.GetValueOnRenderThread();
	OutParameters.RotationErrorMultiplier = FMath::Max(CVarTSROutlineRotationErrorMultiplier.GetValueOnRenderThread(), 0.0f);
	OutParameters.SlopeMultiplier = FMath::Max(CVarTSROutlineSlopeTolerance.GetValueOnRenderThread(), 0.0f);
	OutParameters.bValidPrevDepth = bValidPrevDepth ? 1 : 0;
	OutParameters.SceneDepthTexture = SceneDepthTexture;
	OutParameters.PrevDepthHistoryTexture = PrevDepthHistoryTexture;
	OutParameters.PrevDepthInfo = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(PrevDepthHistoryTexture->Desc.Extent, PrevInputViewportRect));
}
