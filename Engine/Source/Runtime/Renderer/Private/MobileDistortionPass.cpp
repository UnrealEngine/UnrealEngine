// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
MobileDistortionPass.cpp - Mobile specific rendering of primtives with refraction
=============================================================================*/

#include "MobileDistortionPass.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "TranslucentRendering.h"
#include "DynamicPrimitiveDrawing.h"
#include "MeshDrawCommands.h"
#include "PostProcess/PostProcessing.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "SceneTextures.h"
#include "SceneUtils.h"
#include "DistortionRendering.h"

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FMobileDistortionPassUniformParameters, RENDERER_API)
	SHADER_PARAMETER_STRUCT(FSceneTextureUniformParameters, SceneTextures)
	SHADER_PARAMETER(FVector4f, DistortionParams)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

IMPLEMENT_STATIC_UNIFORM_BUFFER_STRUCT(FMobileDistortionPassUniformParameters, "MobileDistortionPass", SceneTextures);



bool IsMobileDistortionBeforeTranslucency(EShaderPlatform ShaderPlatform)
{
	return IsMobileDeferredShadingEnabled(ShaderPlatform) && FMobileSceneRenderer::RequiresMultiPass(1, ShaderPlatform);
}

bool ShouldRenderMobileDistortion(const FViewInfo& View)
{
	// Occlusion is tested against the resolved SceneDepth, which mobile MSAA does not provide.
	// Multiview is not supported, distortion targets are single layer.
	return
		View.Family->EngineShowFlags.As<FPrimitiveShowFlags>().Translucency &&
		View.bHasDistortionPrimitives &&
		UE::Distortion::IsEnabled(*View.Family) &&
		GetDefaultMSAACount(ERHIFeatureLevel::ES3_1) <= 1 &&
		!View.bIsMobileMultiViewEnabled &&
		HasAnyDraw(View.ParallelMeshDrawCommandPasses[EMeshPass::Distortion]);
}

BEGIN_SHADER_PARAMETER_STRUCT(FMobileDistortionPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMobileDistortionPassUniformParameters, Pass)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

TRDGUniformBufferRef<FMobileDistortionPassUniformParameters> CreateMobileDistortionPassUniformBuffer(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
	auto* Parameters = GraphBuilder.AllocParameters<FMobileDistortionPassUniformParameters>();

	ESceneTextureSetupMode SetupMode = ESceneTextureSetupMode::GBuffers | ESceneTextureSetupMode::SceneDepth;
	if (View.bCustomDepthStencilValid)
	{
		SetupMode |= ESceneTextureSetupMode::CustomDepth;
	}

	SetupSceneTextureUniformParameters(GraphBuilder, View.GetSceneTexturesChecked(), View.GetFeatureLevel(), SetupMode, Parameters->SceneTextures);
	SetupDistortionParams(Parameters->DistortionParams, View);

	return GraphBuilder.CreateUniformBuffer(Parameters);
}

static void AddMobileDistortionAccumulatePass(
	FRDGBuilder& GraphBuilder,
	FScene* Scene,
	const FViewInfo& View,
	FRDGTextureRef DistortionTexture,
	FRDGTextureRef SceneDepthTexture,
	FExclusiveDepthStencil DepthStencilAccess)
{
	FParallelMeshDrawCommandPass* Pass = View.ParallelMeshDrawCommandPasses[EMeshPass::Distortion];
	check(Pass);

	FMobileDistortionPassParameters* PassParameters = GraphBuilder.AllocParameters<FMobileDistortionPassParameters>();
	PassParameters->View = View.GetShaderParameters();
	PassParameters->Pass = CreateMobileDistortionPassUniformBuffer(GraphBuilder, View);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(DistortionTexture, ERenderTargetLoadAction::EClear);
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, DepthStencilAccess);

	Pass->BuildRenderingCommands(GraphBuilder, Scene->GPUScene, PassParameters->InstanceCullingDrawParams);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Distortion::Accumulate"),
		PassParameters,
		ERDGPassFlags::Raster,
		[&View, Pass, PassParameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_FSceneRender_RenderDistortion_Accumulate_Meshes);
			FSceneRenderer::SetStereoViewport(RHICmdList, View);
			Pass->Draw(RHICmdList, &PassParameters->InstanceCullingDrawParams);
		});
}

FScreenPassTexture AddMobileDistortionPasses(FRDGBuilder& GraphBuilder, FScene* Scene, const FViewInfo& View, const FScreenPassTexture& SceneColor)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, Distortion, "Distortion");

	const FIntPoint Extent = SceneColor.Texture->Desc.Extent;
	const EShaderPlatform ShaderPlatform = View.GetShaderPlatform();

	ETextureCreateFlags DistortionTextureFlags = TexCreate_None;
	if (UE::PixelFormat::HasCapabilities(GetDistortionOffsetFormat(ShaderPlatform), EPixelFormatCapabilities::LossyCompressible))
	{
		DistortionTextureFlags |= TexCreate_LossyCompressionLowBitrate;
	}
	FRDGTextureRef DistortionTexture = CreateDistortionOffsetTexture(GraphBuilder, Extent, 1, ShaderPlatform, DistortionTextureFlags);

	// No stencil in the post-process chain, so depth test only and apply to every pixel of a new scene color
	AddMobileDistortionAccumulatePass(GraphBuilder, Scene, View, DistortionTexture, View.GetSceneTextures().Depth.Resolve, FExclusiveDepthStencil::DepthRead_StencilNop);

	const FRDGTextureDesc DistortedSceneColorDesc = FRDGTextureDesc::Create2D(Extent, SceneColor.Texture->Desc.Format, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable);
	FRDGTextureRef DistortedSceneColorTexture = GraphBuilder.CreateTexture(DistortedSceneColorDesc, TEXT("DistortedSceneColor"));

	AddDistortionApplyPass(GraphBuilder, View, SceneColor.Texture, DistortionTexture, DistortedSceneColorTexture, nullptr);

	return FScreenPassTexture(DistortedSceneColorTexture, SceneColor.ViewRect);
}

void FMobileSceneRenderer::RenderDistortion(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FRDGTextureRef SceneColorTexture,
	FRDGTextureRef SceneDepthTexture)
{
	check(SceneDepthTexture);
	check(SceneColorTexture);

	QUICK_SCOPE_CYCLE_COUNTER(STAT_FSceneRenderer_RenderDistortion);
	SCOPED_NAMED_EVENT(RenderDistortion, FColor::Emerald);
	RDG_EVENT_SCOPE_STAT(GraphBuilder, Distortion, "Distortion");

	FRDGTextureRef DistortionTexture = CreateDistortionOffsetTexture(GraphBuilder, SceneDepthTexture->Desc.Extent, SceneDepthTexture->Desc.NumSamples, View.GetShaderPlatform());
	AddMobileDistortionAccumulatePass(GraphBuilder, Scene, View, DistortionTexture, SceneDepthTexture, FExclusiveDepthStencil::DepthRead_StencilWrite);

	FRDGTextureDesc DistortedSceneColorDesc = SceneColorTexture->Desc;
	// Remove fast clear flag on the DistoredSceneColor which is used in the Apply and Merge passes.
	// This can save the Fast clear eliminate in the Merge pass when the RTV is transient allocated.
	EnumAddFlags(DistortedSceneColorDesc.Flags, TexCreate_NoFastClear);
	EnumRemoveFlags(DistortedSceneColorDesc.Flags, TexCreate_FastVRAM);
	FRDGTextureRef DistortedSceneColorTexture = GraphBuilder.CreateTexture(DistortedSceneColorDesc, TEXT("DistortedSceneColor"));

	AddDistortionApplyPass(GraphBuilder, View, SceneColorTexture, DistortionTexture, DistortedSceneColorTexture, SceneDepthTexture);
	AddDistortionMergePass(GraphBuilder, View, DistortedSceneColorTexture, SceneColorTexture, SceneDepthTexture);
}