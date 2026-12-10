// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "PostProcess/PostProcessSelectionOutline.h"
#include "CoreMinimal.h"
#include "ClearQuad.h"
#include "CommonRenderResources.h"
#include "Containers/StaticArray.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "EditorPrimitivesRendering.h"
#include "Engine/Engine.h"
#include "GlobalShader.h"
#include "HairStrands/HairStrandsData.h"
#include "HAL/IConsoleManager.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "Logging/LogMacros.h"
#include "Math/Color.h"
#include "MeshDrawCommands.h"
#include "MeshPassProcessor.h"
#include "Misc/LargeWorldCoordinates.h"
#include "Nanite/NaniteCullRaster.h"
#include "Nanite/NaniteEditor.h"
#include "PixelShaderUtils.h"
#include "PostProcess/LensDistortion.h"
#include "PostProcess/PostProcessCompositePrimitivesCommon.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "RHIBreadcrumbs.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "SceneInterface.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneTexturesConfig.h"
#include "SceneUniformBuffer.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "Shader.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterStruct.h"
#include "Stats/Stats.h"
#include "StereoRendering.h"
#include "SystemTextures.h"
#include "UnrealClient.h"

namespace
{
static int32 GEnableSelectionOutlineColors = 0;
static FAutoConsoleVariableRef CVarEnableSelectionOutlineColors(
	TEXT("r.Viewport.EnableSelectionOutlineColors"),
	GEnableSelectionOutlineColors,
	TEXT("Enable Selection Outline Colors")
	);
	
class FSelectionOutlinePS : public FCompositePrimitiveShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FSelectionOutlinePS);
	SHADER_USE_PARAMETER_STRUCT(FSelectionOutlinePS, FCompositePrimitiveShaderBase);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Color)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Depth)

		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UndistortingDisplacementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  UndistortingDisplacementSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  DepthSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EditorPrimitivesDepth)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, EditorPrimitivesStencil)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OverlayLookupTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  OverlayLookupSampler)

		SHADER_PARAMETER(FScreenTransform, PassSvPositionToViewportUV)
		SHADER_PARAMETER(FScreenTransform, ViewportUVToColorUV)
		SHADER_PARAMETER(FScreenTransform, ViewportUVToDepthUV)
		SHADER_PARAMETER_ARRAY(FVector4f, OutlineColors, [8])
		SHADER_PARAMETER(int, OutlineColorIndexBits)
		SHADER_PARAMETER(float, SelectionHighlightIntensity)
		SHADER_PARAMETER(float, BSPSelectionIntensity)
		SHADER_PARAMETER(float, SecondaryViewportOffset)

		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (!IsPCPlatform(Parameters.Platform))
		{
			return false;
		}

		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return FCompositePrimitiveShaderBase::ShouldCompilePermutation(PermutationVector, Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FSelectionOutlinePS, "/Engine/Private/PostProcessSelectionOutline.usf", "MainPS", SF_Pixel);

// Erases the (non-Nanite) editor overlay color where the overlaid editor primitive is occluded by
// Nanite scene geometry.
class FSelectionOverlayOcclusionPS : public FCompositePrimitiveShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FSelectionOverlayOcclusionPS);
	SHADER_USE_PARAMETER_STRUCT(FSelectionOverlayOcclusionPS, FCompositePrimitiveShaderBase);
	using FPermutationDomain = FCompositePrimitiveShaderBase::FPermutationDomain;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EditorPrimitivesDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OverlayOcclusionNaniteDepth)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (!IsPCPlatform(Parameters.Platform))
		{
			return false;
		}
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return FCompositePrimitiveShaderBase::ShouldCompilePermutation(PermutationVector, Parameters.Platform);
	}
};
IMPLEMENT_GLOBAL_SHADER(FSelectionOverlayOcclusionPS, "/Engine/Private/PostProcessSelectionOutline.usf", "OverlayOcclusionPS", SF_Pixel);
} //! namespace

BEGIN_SHADER_PARAMETER_STRUCT(FSelectionOutlinePassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureShaderParameters, SceneTextures)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FSelectionOutlineClearBorderParameters, )
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

// Selection outlines are rendered at no more than this resolution on either axis, then upsampled into the overlay,
// which bounds their cost on high resolution displays.
constexpr int32 SelectionOutlineMaxResolution = 2048;

static FIntPoint GetSelectionOutlineResolution(FIntPoint Resolution)
{
	const int32 MaxDimension = Resolution.GetMax();
	if (MaxDimension <= SelectionOutlineMaxResolution)
	{
		return Resolution;
	}

	const float Scale = float(SelectionOutlineMaxResolution) / float(MaxDimension);
	return FIntPoint(
		FMath::Clamp(FMath::RoundToInt(float(Resolution.X) * Scale), 1, SelectionOutlineMaxResolution),
		FMath::Clamp(FMath::RoundToInt(float(Resolution.Y) * Scale), 1, SelectionOutlineMaxResolution));
}

void AddSelectionOutlinePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FSceneUniformBuffer &SceneUniformBuffer,
	const FSelectionOutlineInputs& Inputs,
	const Nanite::FRasterResults* NaniteRasterResults,
	FRDGTextureRef& DepthStencilTexture,
	FAuthoringOverlay& Overlay)
{
	check(Inputs.SceneColor.IsValid());
	check(Inputs.StableSceneDepth.IsValid());
	check(Overlay.IsValid());

	const bool bNaniteEnabled = NaniteRasterResults != nullptr;

	RDG_EVENT_SCOPE_STAT(GraphBuilder, EditorPrimitives, "EditorSelectionOutlines");

	const uint32 NumSamples = View.GetSceneTexturesConfig().NumSamples;

	// Patch uniform buffers with updated state for rendering the outline mesh draw commands.
	const bool bIsInstancedStereoView = View.bIsInstancedStereoEnabled && IStereoRendering::IsStereoEyePass(View.StereoPass);

	// Stereo views are never capped: instanced stereo shares a double-wide depth stencil between views.
	const FIntPoint OutlineResolution = IStereoRendering::IsStereoEyePass(View.StereoPass)
		? Inputs.SceneColor.ViewRect.Size()
		: GetSelectionOutlineResolution(Inputs.SceneColor.ViewRect.Size());
	const bool bIsOutlineDownscaled = OutlineResolution != Inputs.SceneColor.ViewRect.Size();
	const FScreenPassTextureViewport OutlineViewport = bIsOutlineDownscaled
		? FScreenPassTextureViewport(OutlineResolution, FIntRect(FIntPoint::ZeroValue, OutlineResolution))
		: FScreenPassTextureViewport(Inputs.SceneColor);

	const FCompositePrimitiveView& EditorView = CreateCompositePrimitiveView(GraphBuilder, View, bIsInstancedStereoView ? View.ViewRect : OutlineViewport.Rect, NumSamples);

	const FScreenPassTexture StableSceneDepth = Inputs.StableSceneDepth;

	FRDGTextureMSAA OverlayColorTexture;

	// Generate custom depth / stencil for outline shapes.
	{
		FScreenPassTextureViewport DepthStencilViewport(OutlineViewport);
		RDG_EVENT_SCOPE(GraphBuilder, "OutlineDepth %dx%d", DepthStencilViewport.Rect.Width(), DepthStencilViewport.Rect.Height());

		FScene* Scene = View.Family->Scene->GetRenderScene();

		{
			FRDGTextureDesc OverlayColorDesc = Inputs.SceneColor.Texture->Desc;
			OverlayColorDesc.Reset();
			OverlayColorDesc.Extent = OutlineViewport.Extent;
			OverlayColorDesc.Format = PF_R8G8B8A8;
			OverlayColorDesc.ClearValue = FClearValueBinding::Transparent;
			OverlayColorDesc.Flags = TexCreate_RenderTargetable | TexCreate_ShaderResource;
			OverlayColorDesc.NumSamples = NumSamples;

			OverlayColorTexture = CreateTextureMSAA(GraphBuilder, OverlayColorDesc, TEXT("Editor.ColorOverlayMSAA"), TEXT("Editor.ColorOverlay"));
		}
		
		if (View.ShouldRenderView() || !DepthStencilTexture)
		{

			// If instanced stereo is enabled, we can only do traditional draws from the primary view, so we need to generate the secondary view's depth data at the same time.
			// To hold that secondary view depth data, we patch the depth stencil texture and its viewport to be double-wide.
			if (bIsInstancedStereoView /* Only primary ISR views have View.ShouldRenderView() == true */)
			{
				DepthStencilViewport = FScreenPassTextureViewport(View.ViewRectWithSecondaryViews);
			}

			{
				FRDGTextureDesc DepthStencilDesc = Inputs.SceneColor.Texture->Desc;
				DepthStencilDesc.Reset();
				DepthStencilDesc.Format = PF_DepthStencil;
				// This is a reversed Z depth surface, so 0.0f is the far plane.
				DepthStencilDesc.ClearValue = FClearValueBinding(0.f, 0);
				DepthStencilDesc.Flags = TexCreate_DepthStencilTargetable | TexCreate_ShaderResource;
				DepthStencilDesc.NumSamples = NumSamples;
				DepthStencilDesc.Extent = DepthStencilViewport.Extent;
				DepthStencilDesc.AliasableFormats.Add(PF_X24_G8);

				DepthStencilTexture = GraphBuilder.CreateTexture(DepthStencilDesc, TEXT("Editor.SelectionOutline"));
			}

			// Separate depth buffer holding Nanite scene depth, used ONLY to occlude the non-Nanite overlay color below.
			FRDGTextureRef OverlayOcclusionNaniteDepth = nullptr;
			if (bNaniteEnabled)
			{
				FRDGTextureDesc OcclusionDepthDesc = Inputs.SceneColor.Texture->Desc;
				OcclusionDepthDesc.Reset();
				OcclusionDepthDesc.Format = PF_DepthStencil;
				OcclusionDepthDesc.ClearValue = FClearValueBinding(0.f, 0);
				OcclusionDepthDesc.Flags = TexCreate_DepthStencilTargetable | TexCreate_ShaderResource;
				OcclusionDepthDesc.NumSamples = 1;
				OcclusionDepthDesc.Extent = DepthStencilViewport.Extent;
				OcclusionDepthDesc.AliasableFormats.Add(PF_X24_G8);
				OverlayOcclusionNaniteDepth = GraphBuilder.CreateTexture(OcclusionDepthDesc, TEXT("Editor.OverlayOcclusionNaniteDepth"));
			}

			// Clear editor depth + overlay color
			{
				auto* ClearParameters = GraphBuilder.AllocParameters<FSelectionOutlinePassParameters>();

				ClearParameters->RenderTargets[0] = FRenderTargetBinding(OverlayColorTexture.Target, OverlayColorTexture.Resolve, ERenderTargetLoadAction::EClear);
				ClearParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
					DepthStencilTexture,
					ERenderTargetLoadAction::EClear,
					ERenderTargetLoadAction::EClear,
					FExclusiveDepthStencil::DepthWrite_StencilWrite);

				GraphBuilder.AddPass(
					RDG_EVENT_NAME("EditorSelectionClear"),
					ClearParameters,
					ERDGPassFlags::Raster,
					[](FRDGAsyncTask, FRHICommandList&) { /* clear only */ });
			}

			// Seed Nanite scene depth into a separate occlusion buffer 
			if (bNaniteEnabled)
			{
				Nanite::EmitEditorNaniteSceneDepth(
					GraphBuilder,
					OverlayOcclusionNaniteDepth,
					*Scene,
					View,
					EditorView,
					*NaniteRasterResults);
			}

			// Draw non-Nanite editor selection.
			{
				auto* PassParameters = GraphBuilder.AllocParameters<FSelectionOutlinePassParameters>();

				PassParameters->RenderTargets[0] = FRenderTargetBinding(OverlayColorTexture.Target, OverlayColorTexture.Resolve, ERenderTargetLoadAction::ELoad);
				PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
					DepthStencilTexture,
					ERenderTargetLoadAction::ELoad,
					ERenderTargetLoadAction::ELoad,
					FExclusiveDepthStencil::DepthWrite_StencilWrite);

				const float ViewportScale = (float)Inputs.SceneColor.ViewRect.Width() / (float)View.ViewRect.Width(); // Outline selection can be before or after the primary upscale

				auto* Pass = const_cast<FViewInfo&>(View).ParallelMeshDrawCommandPasses[EMeshPass::EditorSelection];

				if (Pass)
				{
					PassParameters->View = EditorView.View.GetShaderParameters();
					PassParameters->SceneTextures = Inputs.SceneTextures;

					Pass->BuildRenderingCommands(GraphBuilder, Scene->GPUScene, PassParameters->InstanceCullingDrawParams);
				}

				GraphBuilder.AddPass(
					RDG_EVENT_NAME("EditorSelectionDepth"),
					PassParameters,
					ERDGPassFlags::Raster,
					[&View, Pass, DepthStencilViewport, PassParameters, ViewportScale](FRDGAsyncTask, FRHICommandList& RHICmdList)
				{
					if (Pass)
					{
						if (View.bIsInstancedStereoEnabled && View.StereoPass == EStereoscopicPass::eSSP_PRIMARY)
						{
							FSceneRenderer::SetStereoViewport(RHICmdList, View, ViewportScale);
						}
						else
						{
							RHICmdList.SetViewport(DepthStencilViewport.Rect.Min.X, DepthStencilViewport.Rect.Min.Y, 0.0f, DepthStencilViewport.Rect.Max.X, DepthStencilViewport.Rect.Max.Y, 1.0f);
						}

						// Run selection pass on static elements
						Pass->Draw(RHICmdList, &PassParameters->InstanceCullingDrawParams);
					}
				});
			}

			// Occlude the non-Nanite editor overlay color against Nanite scene geometry
			if (bNaniteEnabled && OverlayOcclusionNaniteDepth)
			{
				FSelectionOverlayOcclusionPS::FParameters* OcclusionParameters = GraphBuilder.AllocParameters<FSelectionOverlayOcclusionPS::FParameters>();
				OcclusionParameters->RenderTargets[0] = FRenderTargetBinding(OverlayColorTexture.Target, OverlayColorTexture.Resolve, ERenderTargetLoadAction::ELoad);
				OcclusionParameters->EditorPrimitivesDepth = DepthStencilTexture;
				OcclusionParameters->OverlayOcclusionNaniteDepth = OverlayOcclusionNaniteDepth;

				FSelectionOverlayOcclusionPS::FPermutationDomain PermutationVector;
				PermutationVector.Set<FSelectionOverlayOcclusionPS::FSampleCountDimension>(NumSamples);
				TShaderMapRef<FSelectionOverlayOcclusionPS> PixelShader(View.ShaderMap, PermutationVector);

				FPixelShaderUtils::AddFullscreenPass(
					GraphBuilder,
					View.ShaderMap,
					RDG_EVENT_NAME("EditorOverlayOcclusion"),
					PixelShader,
					OcclusionParameters,
					DepthStencilViewport.Rect);
			}
		}

		// If the depth stencil is double-wide, retarget the view rect to the appropriate side for remaining steps.
		if (bIsInstancedStereoView)
		{
			// Use View.ViewRect rather than SceneColor.ViewRect, since SceneColor may be single-wide (thus always 0,0 locked).
			DepthStencilViewport = FScreenPassTextureViewport(DepthStencilTexture->Desc.Extent, View.ViewRect);
		}

		// Render Nanite mesh outlines after regular mesh outline, but before borders
		if (bNaniteEnabled)
		{
			// Update editor view to true target view rect
			Nanite::DrawEditorSelection(GraphBuilder, DepthStencilTexture, OverlayColorTexture.Target, *Scene, View, EditorView, SceneUniformBuffer, NaniteRasterResults, StableSceneDepth.Texture, StableSceneDepth.ViewRect);
		}

		// Render HairStrands outlines
		if (HairStrands::HasViewHairStrandsData(View))
		{
			HairStrands::DrawEditorSelection(GraphBuilder, View, DepthStencilViewport.Rect, DepthStencilTexture);
		}

		// Clear the borders to get an outline around the objects if it's partly outside of the screen
		// Unnecessary for stereo (VR editor) views since the edge of the screen is not visible
		if (!IStereoRendering::IsStereoEyePass(View.StereoPass))
		{
			auto* PassParameters = GraphBuilder.AllocParameters<FSelectionOutlineClearBorderParameters>();

			PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
				DepthStencilTexture,
				ERenderTargetLoadAction::ELoad,
				ERenderTargetLoadAction::ELoad,
				FExclusiveDepthStencil::DepthWrite_StencilWrite);

			GraphBuilder.AddPass(
				RDG_EVENT_NAME("DrawOutlineBorder"),
				PassParameters,
				ERDGPassFlags::Raster,
				[DepthStencilViewport](FRDGAsyncTask, FRHICommandList& RHICmdList)
				{
					RHICmdList.SetViewport(DepthStencilViewport.Rect.Min.X, DepthStencilViewport.Rect.Min.Y, 0.0f, DepthStencilViewport.Rect.Max.X, DepthStencilViewport.Rect.Max.Y, 1.0f);

					FIntRect InnerRect = DepthStencilViewport.Rect;

					// 1 as we have an outline that is that thick
					InnerRect.InflateRect(-1);

					// top
					RHICmdList.SetScissorRect(true, DepthStencilViewport.Rect.Min.X, DepthStencilViewport.Rect.Min.Y, DepthStencilViewport.Rect.Max.X, InnerRect.Min.Y);
					DrawClearQuad(RHICmdList, false, FLinearColor(), true, 0.f, true, 0, DepthStencilViewport.Extent, FIntRect());
					// bottom
					RHICmdList.SetScissorRect(true, DepthStencilViewport.Rect.Min.X, InnerRect.Max.Y, DepthStencilViewport.Rect.Max.X, DepthStencilViewport.Rect.Max.Y);
					DrawClearQuad(RHICmdList, false, FLinearColor(), true, 0.f, true, 0, DepthStencilViewport.Extent, FIntRect());
					// left
					RHICmdList.SetScissorRect(true, DepthStencilViewport.Rect.Min.X, DepthStencilViewport.Rect.Min.Y, InnerRect.Min.X, DepthStencilViewport.Rect.Max.Y);
					DrawClearQuad(RHICmdList, false, FLinearColor(), true, 0.f, true, 0, DepthStencilViewport.Extent, FIntRect());
					// right
					RHICmdList.SetScissorRect(true, InnerRect.Max.X, DepthStencilViewport.Rect.Min.Y, DepthStencilViewport.Rect.Max.X, DepthStencilViewport.Rect.Max.Y);
					DrawClearQuad(RHICmdList, false, FLinearColor(), true, 0.f, true, 0, DepthStencilViewport.Extent, FIntRect());

					RHICmdList.SetScissorRect(false, 0, 0, 0, 0);
				}
			);
		}
	}

	// Render selection outlines into the overlay, or into an intermediate at the outline resolution when downscaled.
	FScreenPassTexture OutlineColor(Overlay.Color);
	if (bIsOutlineDownscaled)
	{
		const FRDGTextureDesc OutlineColorDesc = FRDGTextureDesc::Create2D(
			OutlineViewport.Extent,
			Overlay.Color.Texture->Desc.Format,
			FClearValueBinding::Transparent,
			TexCreate_RenderTargetable | TexCreate_ShaderResource);

		OutlineColor = FScreenPassTexture(GraphBuilder.CreateTexture(OutlineColorDesc, TEXT("Editor.SelectionOutlineColor")), OutlineViewport.Rect);
	}

	{
		const FScreenPassTextureViewport OutputViewport(OutlineColor);
		const FScreenPassTextureViewport ColorViewport(OutlineViewport);
		const FScreenPassTextureViewport DepthViewport(StableSceneDepth);

		FRHISamplerState* PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

		// In side-by-side stereo, the SceneColor texture can come in as single- or double-wide depending on what post-processing passes are enabled, and it can also be pre- or post-primary upscale
		// If it's double-wide, the left eye will always be on the left side of the texture, but the right eye may be on the left (0,0 aligned) or the right depending on preceding passes
		// If an instanced secondary view is on the left, it's depth stencil data will still be on the right, so we need to apply an offset to the outline shader when using instanced stencil data
		const bool bIsInstancedSecondaryView = bIsInstancedStereoView && View.StereoPass == EStereoscopicPass::eSSP_SECONDARY;
		const float SecondaryViewOffset = (bIsInstancedSecondaryView && Inputs.SceneColor.ViewRect.Min.X == 0) ? View.ViewRect.Min.X : 0.0f;

		FSelectionOutlinePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSelectionOutlinePS::FParameters>();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(OutlineColor.Texture, bIsOutlineDownscaled ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad);
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->Color = GetScreenPassTextureViewportParameters(ColorViewport);
		PassParameters->Depth = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(StableSceneDepth));

		PassParameters->UndistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
		PassParameters->UndistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		if (Inputs.LensDistortionLUT.IsEnabled())
		{
			PassParameters->UndistortingDisplacementTexture = Inputs.LensDistortionLUT.UndistortingDisplacementTexture;
		}

		PassParameters->DepthTexture = StableSceneDepth.Texture;
		PassParameters->DepthSampler = PointClampSampler;

		PassParameters->EditorPrimitivesDepth = DepthStencilTexture;
		PassParameters->EditorPrimitivesStencil = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateWithPixelFormat(DepthStencilTexture, PF_X24_G8));
		
		PassParameters->OverlayLookupTexture = OverlayColorTexture.Resolve;
		PassParameters->OverlayLookupSampler = PointClampSampler;
		
		PassParameters->OutlineColors[0] = View.SelectionOutlineColor;
		PassParameters->OutlineColors[1] = View.SubduedSelectionOutlineColor;
		
		PassParameters->PassSvPositionToViewportUV = FScreenTransform::SvPositionToViewportUV(OutputViewport.Rect);
		PassParameters->ViewportUVToColorUV = FScreenTransform::ChangeTextureBasisFromTo(
			ColorViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		PassParameters->ViewportUVToDepthUV = FScreenTransform::ChangeTextureBasisFromTo(
			DepthViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);

		if (GEnableSelectionOutlineColors)
		{
			for (int OutlineColorIndex = 2; OutlineColorIndex < PassParameters->OutlineColors.Num(); ++OutlineColorIndex)
			{
				PassParameters->OutlineColors[OutlineColorIndex] = View.AdditionalSelectionOutlineColors[OutlineColorIndex - 2];
			}
		}
		else
		{
			for (int OutlineColorIndex = 2; OutlineColorIndex < PassParameters->OutlineColors.Num(); ++OutlineColorIndex)
			{
				PassParameters->OutlineColors[OutlineColorIndex] = View.SelectionOutlineColor;
			}
		}
		PassParameters->OutlineColorIndexBits = 3;
		PassParameters->SelectionHighlightIntensity = GEngine->SelectionHighlightIntensity;
		PassParameters->BSPSelectionIntensity = GEngine->BSPSelectionHighlightIntensity;
		PassParameters->SecondaryViewportOffset = SecondaryViewOffset;

		FSelectionOutlinePS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FSelectionOutlinePS::FSampleCountDimension>(NumSamples);

		TShaderMapRef<FSelectionOutlinePS> PixelShader(View.ShaderMap, PermutationVector);

		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("OutlineColor %dx%d", OutputViewport.Rect.Width(), OutputViewport.Rect.Height()),
			PixelShader,
			PassParameters,
			OutputViewport.Rect,
			GetAuthoringOverlayBlendState());
	}

	// Premultiplied color, so bilinear filtering is correct.
	if (bIsOutlineDownscaled)
	{
		const FScreenPassTextureViewport InputViewport(OutlineColor);
		const FScreenPassTextureViewport OutputViewport(Overlay.Color);

		FCopyRectPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
		PassParameters->InputTexture = OutlineColor.Texture;
		PassParameters->InputSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(Overlay.Color.Texture, ERenderTargetLoadAction::ELoad);

		TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);
		TShaderMapRef<FCopyRectPS> PixelShader(View.ShaderMap);

		AddDrawScreenPass(
			GraphBuilder,
			RDG_EVENT_NAME("UpsampleOutline %dx%d -> %dx%d", InputViewport.Rect.Width(), InputViewport.Rect.Height(), OutputViewport.Rect.Width(), OutputViewport.Rect.Height()),
			View,
			OutputViewport,
			InputViewport,
			VertexShader,
			PixelShader,
			GetAuthoringOverlayBlendState(),
			PassParameters);
	}
}

#endif
