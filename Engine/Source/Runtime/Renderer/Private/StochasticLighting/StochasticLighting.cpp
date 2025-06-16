// Copyright Epic Games, Inc. All Rights Reserved.

#include "StochasticLighting.h"
#include "RendererPrivate.h"
#include "Lumen/LumenScreenProbeGather.h"
#include "Lumen/LumenReflections.h"
#include "MegaLights/MegaLights.h"
#include "BasePassRendering.h"

namespace StochasticLighting
{
	constexpr int32 TileSize = 8;
	constexpr int32 DownsampleFactor = 2;
}

class FStochasticLightingTileClassificationMarkCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FStochasticLightingTileClassificationMarkCS)
	SHADER_USE_PARAMETER_STRUCT(FStochasticLightingTileClassificationMarkCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTexturesStruct)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenFrontLayerTranslucencyGBufferParameters, FrontLayerTranslucencyGBufferParameters)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<uint>, RWLumenTileBitmask)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<uint>, RWMegaLightsTileBitmask)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, RWNormalTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWDownsampledSceneDepth)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<UNORM float3>, RWDownsampledWorldNormal)
		SHADER_PARAMETER_STRUCT_INCLUDE(LumenScreenProbeGather::FTileClassifyParameters, ScreenProbeGatherTileClassifyParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(LumenReflections::FCompositeParameters, ReflectionsCompositeParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(MegaLights::FTileClassifyParameters, MegaLightsTileClassifyParameters)
		SHADER_PARAMETER(uint32, ReflectionPass)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FForwardLightUniformParameters, ForwardLightStruct)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FHairStrandsViewUniformParameters, HairStrands)
		RDG_BUFFER_ACCESS(TileIndirectBuffer, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	class FCopyDepthAndNormal : SHADER_PERMUTATION_BOOL("COPY_DEPTH_AND_NORMAL");
	class FDownsampleDepthAndNormal : SHADER_PERMUTATION_BOOL("DOWNSAMPLE_DEPTH_AND_NORMAL");
	class FTileClassifyLumen : SHADER_PERMUTATION_BOOL("TILE_CLASSIFY_LUMEN");
	class FTileClassifyMegaLights : SHADER_PERMUTATION_BOOL("TILE_CLASSIFY_MEGALIGHTS");
	class FMaterialSource : SHADER_PERMUTATION_ENUM_CLASS("MATERIAL_SOURCE", StochasticLighting::EMaterialSource);
	class FOverflowTile : SHADER_PERMUTATION_BOOL("PERMUTATION_OVERFLOW_TILE");
	using FPermutationDomain = TShaderPermutationDomain<FCopyDepthAndNormal, FDownsampleDepthAndNormal, FTileClassifyLumen, FTileClassifyMegaLights, FMaterialSource, FOverflowTile>;

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		if (!Substrate::IsSubstrateEnabled())
		{
			PermutationVector.Set<FOverflowTile>(false);
		}

		if (PermutationVector.Get<FMaterialSource>() != StochasticLighting::EMaterialSource::GBuffer)
		{
			PermutationVector.Set<FCopyDepthAndNormal>(false);
			PermutationVector.Set<FDownsampleDepthAndNormal>(false);
			PermutationVector.Set<FOverflowTile>(false);
		}

		if (PermutationVector.Get<FOverflowTile>())
		{
			PermutationVector.Set<FCopyDepthAndNormal>(false);
			PermutationVector.Set<FDownsampleDepthAndNormal>(false);
		}

		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return DoesPlatformSupportLumenGI(Parameters.Platform) || MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static int32 GetGroupSize()
	{
		return 8;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		FForwardLightingParameters::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetGroupSize());

		FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FMaterialSource>() == StochasticLighting::EMaterialSource::FrontLayerGBuffer)
		{
			OutEnvironment.SetDefine(TEXT("FRONT_LAYER_TRANSLUCENCY"), 1);
		}
	}
};

IMPLEMENT_GLOBAL_SHADER(FStochasticLightingTileClassificationMarkCS, "/Engine/Private/StochasticLighting/StochasticLightingTileClassification.usf", "StochasticLightingTileClassificationMarkCS", SF_Compute);

void StochasticLighting::TileClassificationMark(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FMinimalSceneTextures& SceneTextures,
	const FLumenFrontLayerTranslucencyGBufferParameters& FrontLayerTranslucencyGBuffer,
	StochasticLighting::EMaterialSource MaterialSource,
	EReflectionsMethod ReflectionsMethod,
	FRDGTextureUAVRef DepthHistoryUAV,
	FRDGTextureUAVRef NormalHistoryUAV,
	FRDGTextureUAVRef DownsampledSceneDepthUAV,
	FRDGTextureUAVRef DownsampledWorldNormalUAV,
	FRDGTextureUAVRef LumenTileBitmaskUAV,
	FRDGTextureUAVRef MegaLightsTileBitmaskUAV,
	ERDGPassFlags ComputePassFlags,
	bool bSubstrateOverflow)
{
	FStochasticLightingTileClassificationMarkCS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FStochasticLightingTileClassificationMarkCS::FCopyDepthAndNormal>(DepthHistoryUAV != nullptr);
	PermutationVector.Set<FStochasticLightingTileClassificationMarkCS::FDownsampleDepthAndNormal>(DownsampledSceneDepthUAV != nullptr);
	PermutationVector.Set<FStochasticLightingTileClassificationMarkCS::FTileClassifyLumen>(LumenTileBitmaskUAV != nullptr);
	PermutationVector.Set<FStochasticLightingTileClassificationMarkCS::FTileClassifyMegaLights>(MegaLightsTileBitmaskUAV != nullptr);
	PermutationVector.Set<FStochasticLightingTileClassificationMarkCS::FMaterialSource>(MaterialSource);
	PermutationVector.Set<FStochasticLightingTileClassificationMarkCS::FOverflowTile>(bSubstrateOverflow);
	auto ComputeShader = View.ShaderMap->GetShader<FStochasticLightingTileClassificationMarkCS>(PermutationVector);

	FStochasticLightingTileClassificationMarkCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FStochasticLightingTileClassificationMarkCS::FParameters>();
	PassParameters->View = View.ViewUniformBuffer;
	PassParameters->SceneTexturesStruct = SceneTextures.UniformBuffer;
	PassParameters->FrontLayerTranslucencyGBufferParameters = FrontLayerTranslucencyGBuffer;
	PassParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
	PassParameters->RWDepthTexture = DepthHistoryUAV;
	PassParameters->RWNormalTexture = NormalHistoryUAV;
	PassParameters->RWDownsampledSceneDepth = DownsampledSceneDepthUAV;
	PassParameters->RWDownsampledWorldNormal = DownsampledWorldNormalUAV;
	PassParameters->RWLumenTileBitmask = LumenTileBitmaskUAV;
	PassParameters->RWMegaLightsTileBitmask = MegaLightsTileBitmaskUAV;
	LumenScreenProbeGather::SetupTileClassifyParameters(View, PassParameters->ScreenProbeGatherTileClassifyParameters);
	LumenReflections::SetupCompositeParameters(View, ReflectionsMethod, PassParameters->ReflectionsCompositeParameters);
	MegaLights::SetupTileClassifyParameters(View, PassParameters->MegaLightsTileClassifyParameters);
	PassParameters->ReflectionPass = (uint32)(MaterialSource == StochasticLighting::EMaterialSource::FrontLayerGBuffer ? ELumenReflectionPass::FrontLayerTranslucency : ELumenReflectionPass::Opaque);
	PassParameters->ForwardLightStruct = View.ForwardLightingResources.ForwardLightUniformBuffer;
	PassParameters->HairStrands = HairStrands::BindHairStrandsViewUniformParameters(View);

	if (bSubstrateOverflow)
	{
		PassParameters->TileIndirectBuffer = View.SubstrateViewData.ClosureTileDispatchIndirectBuffer;
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("TileClassificationMark(Overflow)"),
			ComputePassFlags,
			ComputeShader,
			PassParameters,
			View.SubstrateViewData.ClosureTileDispatchIndirectBuffer,
			Substrate::GetClosureTileIndirectArgsOffset(/*InDownsampleFactor*/ 1));
	}
	else
	{
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("TileClassificationMark"),
			ComputePassFlags,
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(View.ViewRect.Size(), FStochasticLightingTileClassificationMarkCS::GetGroupSize()));
	}
}

bool FDeferredShadingSceneRenderer::RequiresStochasticLightingPass()
{
	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		FViewInfo& View = Views[ViewIndex];
		const FPerViewPipelineState& ViewPipelineState = GetViewPipelineState(View);

		if (ViewPipelineState.DiffuseIndirectMethod == EDiffuseIndirectMethod::Lumen
			|| ViewPipelineState.ReflectionsMethod == EReflectionsMethod::Lumen
			|| MegaLights::IsEnabled(ViewFamily))
		{
			return true;
		}
	}

	return false;
}

/**
 * Load GBuffer data once and transform it for subsequent lighting passes
 * This includes full res depth and normal copy for opaque before it gets overwritten by water or other translucency writing depth
 */
void FDeferredShadingSceneRenderer::StochasticLightingTileClassificationMark(FRDGBuilder& GraphBuilder, FLumenSceneFrameTemporaries& FrameTemporaries, const FSceneTextures& SceneTextures)
{
	const ERDGPassFlags ComputePassFlags = ERDGPassFlags::Compute;

	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		FViewInfo& View = Views[ViewIndex];
		const FPerViewPipelineState& ViewPipelineState = GetViewPipelineState(View);

		if (ViewPipelineState.DiffuseIndirectMethod == EDiffuseIndirectMethod::Lumen 
			|| ViewPipelineState.ReflectionsMethod == EReflectionsMethod::Lumen
			|| MegaLights::IsEnabled(ViewFamily))
		{
			const FSceneTextureParameters& SceneTextureParameters = GetSceneTextureParameters(GraphBuilder, SceneTextures);
			const bool bCopyDepthAndNormal = View.ViewState && !View.bStatePrevViewInfoIsReadOnly;
			const bool bDownsampleDepthAndNormal = ViewPipelineState.DiffuseIndirectMethod == EDiffuseIndirectMethod::Lumen && LumenScreenProbeGather::IsUsingDownsampledDepthAndNormal(View);
			const bool bTileClassifyLumen = ViewPipelineState.DiffuseIndirectMethod == EDiffuseIndirectMethod::Lumen || ViewPipelineState.ReflectionsMethod == EReflectionsMethod::Lumen;
			const bool bTileClassifyMegaLights = MegaLights::IsEnabled(ViewFamily);

			FRDGTextureRef DepthHistory = nullptr;
			FRDGTextureRef NormalHistory = nullptr;

			if (bCopyDepthAndNormal)
			{
				DepthHistory = FrameTemporaries.DepthHistory.CreateSharedRT(GraphBuilder,
					FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, PF_R32_FLOAT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
					FrameTemporaries.ViewExtent,
					TEXT("StochasticLighting.DepthHistory"));

				NormalHistory = FrameTemporaries.NormalHistory.CreateSharedRT(GraphBuilder,
					FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, PF_A2B10G10R10, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
					FrameTemporaries.ViewExtent,
					TEXT("StochasticLighting.NormalAndShadingInfoHistory"));
			}

			FRDGTextureRef DownsampledSceneDepth = nullptr;
			FRDGTextureRef DownsampledWorldNormal = nullptr;
			if (bDownsampleDepthAndNormal)
			{
				FIntPoint DownsampledBufferSize = FIntPoint::DivideAndRoundUp(SceneTextures.Config.Extent, StochasticLighting::DownsampleFactor);

				DownsampledSceneDepth = FrameTemporaries.DownsampledSceneDepth.CreateSharedRT(GraphBuilder,
					FRDGTextureDesc::Create2D(DownsampledBufferSize, PF_R32_FLOAT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
					FrameTemporaries.ViewExtent,
					TEXT("StochasticLighting.DownsampledSceneDepth"));

				DownsampledWorldNormal = FrameTemporaries.DownsampledWorldNormal.CreateSharedRT(GraphBuilder,
					FRDGTextureDesc::Create2D(DownsampledBufferSize, PF_A2B10G10R10, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
					FrameTemporaries.ViewExtent,
					TEXT("StochasticLighting.DownsampledWorldNormal"));
			}

			FRDGTextureRef LumenTileBitmask = nullptr;
			if (bTileClassifyLumen)
			{
				const FIntPoint BufferSize = Substrate::GetSubstrateTextureResolution(View, SceneTextures.Config.Extent);
				const FIntPoint BufferSizeInTiles = FIntPoint::DivideAndRoundUp(BufferSize, StochasticLighting::TileSize);
				const uint32 ClosureCount = Substrate::GetSubstrateMaxClosureCount(View);

				LumenTileBitmask = FrameTemporaries.LumenTileBitmask.CreateSharedRT(GraphBuilder,
					FRDGTextureDesc::Create2DArray(BufferSizeInTiles, PF_R8_UINT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV, ClosureCount),
					FrameTemporaries.ViewExtent,
					TEXT("StochasticLighting.LumenTileBitmask"));
			}

			FRDGTextureRef MegaLightsTileBitmask = nullptr;
			if (bTileClassifyMegaLights)
			{
				const FIntPoint BufferSizeInTiles = FIntPoint::DivideAndRoundUp(SceneTextures.Config.Extent, StochasticLighting::TileSize);

				MegaLightsTileBitmask = FrameTemporaries.MegaLightsTileBitmask.CreateSharedRT(GraphBuilder,
					FRDGTextureDesc::Create2D(BufferSizeInTiles, PF_R8_UINT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
					FrameTemporaries.ViewExtent,
					TEXT("StochasticLighting.MegaLightsTileBitmask"));
			}

			FLumenFrontLayerTranslucencyGBufferParameters FrontLayerTranslucencyGBuffer;
			FrontLayerTranslucencyGBuffer.FrontLayerTranslucencyNormal = nullptr;
			FrontLayerTranslucencyGBuffer.FrontLayerTranslucencySceneDepth = nullptr;

			FRDGTextureUAVRef DepthHistoryUAV = DepthHistory ? GraphBuilder.CreateUAV(DepthHistory, ERDGUnorderedAccessViewFlags::SkipBarrier) : nullptr;
			FRDGTextureUAVRef NormalHistoryUAV = NormalHistory ? GraphBuilder.CreateUAV(NormalHistory, ERDGUnorderedAccessViewFlags::SkipBarrier) : nullptr;
			FRDGTextureUAVRef DownsampledSceneDepthUAV = DownsampledSceneDepth ? GraphBuilder.CreateUAV(DownsampledSceneDepth, ERDGUnorderedAccessViewFlags::SkipBarrier) : nullptr;
			FRDGTextureUAVRef DownsampledWorldNormalUAV = DownsampledWorldNormal ? GraphBuilder.CreateUAV(DownsampledWorldNormal, ERDGUnorderedAccessViewFlags::SkipBarrier) : nullptr;
			FRDGTextureUAVRef LumenTileBitmaskUAV = LumenTileBitmask ? GraphBuilder.CreateUAV(LumenTileBitmask, ERDGUnorderedAccessViewFlags::SkipBarrier) : nullptr;
			FRDGTextureUAVRef MegaLightsTileBitmaskUAV = MegaLightsTileBitmask ? GraphBuilder.CreateUAV(MegaLightsTileBitmask, ERDGUnorderedAccessViewFlags::SkipBarrier) : nullptr;

			StochasticLighting::TileClassificationMark(
				GraphBuilder,
				View,
				SceneTextures,
				FrontLayerTranslucencyGBuffer,
				StochasticLighting::EMaterialSource::GBuffer,
				ViewPipelineState.ReflectionsMethod,
				DepthHistoryUAV,
				NormalHistoryUAV,
				DownsampledSceneDepthUAV,
				DownsampledWorldNormalUAV,
				LumenTileBitmaskUAV,
				MegaLightsTileBitmaskUAV,
				ComputePassFlags);

			if (Lumen::SupportsMultipleClosureEvaluation(View))
			{
				StochasticLighting::TileClassificationMark(
					GraphBuilder,
					View,
					SceneTextures,
					FrontLayerTranslucencyGBuffer,
					StochasticLighting::EMaterialSource::GBuffer,
					ViewPipelineState.ReflectionsMethod,
					DepthHistoryUAV,
					NormalHistoryUAV,
					DownsampledSceneDepthUAV,
					DownsampledWorldNormalUAV,
					LumenTileBitmaskUAV,
					MegaLightsTileBitmaskUAV,
					ComputePassFlags,
					/*bSubstrateOverflow*/ true);
			}
		}
	}
}

void FDeferredShadingSceneRenderer::QueueExtractStochasticLighting(FRDGBuilder& GraphBuilder, FLumenSceneFrameTemporaries& FrameTemporaries)
{
	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		FViewInfo& View = Views[ViewIndex];

		if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
		{
			if (FrameTemporaries.DepthHistory.GetRenderTarget())
			{
				GraphBuilder.QueueTextureExtraction(FrameTemporaries.DepthHistory.GetRenderTarget(), &View.ViewState->StochasticLighting.SceneDepthHistory);
			}
			else
			{
				View.ViewState->StochasticLighting.SceneDepthHistory = nullptr;
			}

			if (FrameTemporaries.NormalHistory.GetRenderTarget())
			{
				GraphBuilder.QueueTextureExtraction(FrameTemporaries.NormalHistory.GetRenderTarget(), &View.ViewState->StochasticLighting.SceneNormalHistory);
			}
			else
			{
				View.ViewState->StochasticLighting.SceneNormalHistory = nullptr;
			}
		}
	}
}