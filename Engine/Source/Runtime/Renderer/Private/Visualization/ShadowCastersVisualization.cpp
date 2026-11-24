// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShadowCastersVisualization.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "Rendering/NaniteStreamingManager.h"
#include "Visualization/Legend.h"
#include "SceneRendering.h"
#include "SceneUniformBuffer.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"
#include "VisualizationData/VisualizationDataShared.h"

namespace UE::Renderer::ShadowCasters
{
	namespace
	{
		enum class EShadowCastersMode : uint8
		{
			Far = 0,
			Cached = 1,
			MAX,
		};

		void AddLegendCanvas(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, const FString& HeaderLabel,
			TConstArrayView<FVisualizationDataLegendEntry> Entries)
		{
			const FVector2f LegendAnchorPosition(Output.ViewRect.Min.X + 8, Output.ViewRect.Max.Y - 100);
			const FVector2f LegendSize(100.0f, 30.0f);
			TArray<FVisualizationDataLegendEntry, SceneRenderingAllocator> LegendEntries(Entries);

			FScreenPassRenderTarget LegendOutput = Output;
			LegendOutput.LoadAction = ERenderTargetLoadAction::ELoad;
			AddLegendCanvasPass(GraphBuilder, View, LegendOutput, HeaderLabel, LegendAnchorPosition, LegendSize, LegendEntries);
		}
	}

	class FVisualizeShadowCastersPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FVisualizeShadowCastersPS);
		SHADER_USE_PARAMETER_STRUCT(FVisualizeShadowCastersPS, FGlobalShader);

		class FModeDim                : SHADER_PERMUTATION_ENUM_CLASS("SHADOW_CASTERS_MODE", EShadowCastersMode);
		class FUseNaniteVisBufferDim  : SHADER_PERMUTATION_BOOL("USE_NANITE_VISBUFFER");
		class FUseVsmRichClassifierDim: SHADER_PERMUTATION_BOOL("USE_VSM_RICH_CLASSIFIER");
		using FPermutationDomain = TShaderPermutationDomain<FModeDim, FUseNaniteVisBufferDim, FUseVsmRichClassifierDim>;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
			SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
			SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FVirtualShadowMapUniformParameters, VirtualShadowMap)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, InstanceIdTexture)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ShadingTexture)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<UlongType>, VisBuffer64)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, VisibleClustersSWHW)
			SHADER_PARAMETER(FIntVector4, PageConstants) // Required by the Nanite cluster decode (NaniteDataDecode.ush) on the USE_NANITE_VISBUFFER path.
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, ClusterPageData)
			RENDER_TARGET_BINDING_SLOTS()
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			const FPermutationDomain PermutationVector(Parameters.PermutationId);

			if (PermutationVector.Get<FUseNaniteVisBufferDim>() && !DoesPlatformSupportNanite(Parameters.Platform))
			{
				return false;
			}

			// DVSM_ShadowCasters never runs on mobile so skip the permutation
			if (PermutationVector.Get<FModeDim>() == EShadowCastersMode::Cached && IsMobilePlatform(Parameters.Platform))
			{
				return false;
			}

			if (PermutationVector.Get<FUseVsmRichClassifierDim>())
			{
				if (PermutationVector.Get<FModeDim>() != EShadowCastersMode::Cached)
				{
					return false;
				}
				if (!DoesPlatformSupportVirtualShadowMaps(Parameters.Platform))
				{
					return false;
				}
			}

			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);

			FVirtualShadowMapArray::SetShaderDefines(OutEnvironment);

			const FPermutationDomain PermutationVector(Parameters.PermutationId);
			if (PermutationVector.Get<FUseVsmRichClassifierDim>())
			{
				// Required for FNaniteView / FInstanceViewData.
				OutEnvironment.SetDefine(TEXT("NANITE_USE_VIEW_UNIFORM_BUFFER"), 1);
			}
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FVisualizeShadowCastersPS, "/Engine/Private/PostProcessVisualizeShadowCasters.usf", "MainPS", SF_Pixel);

	FScreenPassTexture AddClassifyPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FClassifyInputs& Inputs)
	{
		check(Inputs.Shading.IsValid());
		check(Inputs.InstanceIds);

		const EShadowCastersMode Mode = Inputs.bFarShadowCasters ? EShadowCastersMode::Far : EShadowCastersMode::Cached;
		const bool bUseNaniteVisBuffer = Inputs.NaniteVisBuffer64 && Inputs.NaniteVisibleClustersSWHW && DoesPlatformSupportNanite(View.GetShaderPlatform());
		const bool bUseVsmRichClassifier = Mode == EShadowCastersMode::Cached && Inputs.VirtualShadowMap;

		const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(Inputs.Shading.Texture->Desc.Extent, PF_FloatRGBA, FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_RenderTargetable);
		const FScreenPassTexture Output(GraphBuilder.CreateTexture(OutputDesc, Inputs.bFarShadowCasters ? TEXT("Shadow.FarCasters") : TEXT("Shadow.Virtual.Casters")),
			Inputs.Shading.ViewRect);

		FRDGTextureRef VisBuffer64 = Inputs.NaniteVisBuffer64;
		if (!bUseNaniteVisBuffer)
		{
			const FRDGTextureDesc DummyDesc = FRDGTextureDesc::Create2D(FIntPoint(1, 1), PF_R32G32_UINT, FClearValueBinding::Black, TexCreate_ShaderResource);
			VisBuffer64 = GraphBuilder.CreateTexture(DummyDesc, TEXT("VisualizeShadowCasters.VisBuffer64Dummy"));
		}

		FVisualizeShadowCastersPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FVisualizeShadowCastersPS::FParameters>();
		PassParameters->View = View.GetShaderParameters();
		PassParameters->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
		// Null when the rich classifier permutation isn't used, which doesn't reference it.
		PassParameters->VirtualShadowMap = bUseVsmRichClassifier ? Inputs.VirtualShadowMap : nullptr;
		PassParameters->InstanceIdTexture = Inputs.InstanceIds;
		PassParameters->ShadingTexture = Inputs.Shading.Texture;
		PassParameters->VisBuffer64 = VisBuffer64;
		PassParameters->VisibleClustersSWHW = GraphBuilder.CreateSRV(bUseNaniteVisBuffer ? Inputs.NaniteVisibleClustersSWHW : GSystemTextures.GetDefaultByteAddressBuffer(GraphBuilder, 4u));
		PassParameters->PageConstants = bUseNaniteVisBuffer ? Inputs.NanitePageConstants : FIntVector4(ForceInitToZero);
		PassParameters->ClusterPageData = bUseNaniteVisBuffer
			? Nanite::GStreamingManager.GetClusterPageDataSRV(GraphBuilder)
			: GraphBuilder.CreateSRV(GSystemTextures.GetDefaultByteAddressBuffer(GraphBuilder, 4u));
		PassParameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ENoAction);

		FVisualizeShadowCastersPS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FVisualizeShadowCastersPS::FModeDim>(Mode);
		PermutationVector.Set<FVisualizeShadowCastersPS::FUseNaniteVisBufferDim>(bUseNaniteVisBuffer);
		PermutationVector.Set<FVisualizeShadowCastersPS::FUseVsmRichClassifierDim>(bUseVsmRichClassifier);
		TShaderMapRef<FVisualizeShadowCastersPS> PixelShader(View.ShaderMap, PermutationVector);

		// The instance IDs and visibility buffer are read at the output pixel, so the output has the input's extent and view rect.
		const FScreenPassTextureViewport Viewport(Output);
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("ClassifyShadowCasters"), View, Viewport, Viewport, PixelShader, PassParameters);

		return Output;
	}

	TRDGUniformBufferRef<FVirtualShadowMapUniformParameters> GetVirtualShadowMapClassifier(const FSceneRenderer& Renderer, int32 ViewIndex, bool bFarShadowCasters)
	{
		if (bFarShadowCasters || !DoesPlatformSupportVirtualShadowMaps(Renderer.Views[ViewIndex].GetShaderPlatform()))
		{
			return nullptr;
		}

		// Without rendered virtual shadow maps (e.g. r.Shadow.Virtual.Enable 0), the uniform buffer is a dummy.
		if (!Renderer.VirtualShadowMapArray.IsAllocated())
		{
			return nullptr;
		}
		return Renderer.VirtualShadowMapArray.GetUniformBuffer(ViewIndex);
	}

	void AddLegendPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, bool bFarShadowCasters, bool bVirtualShadowMapClassifier)
	{
		if (bFarShadowCasters)
		{
			const FVisualizationDataLegendEntry Entries[] =
			{
				{ NSLOCTEXT("RenderingVisualizationUtils", "FarShadowCastersCasts",  "Casts Far Shadow"),         FLinearColor(0.0f, 0.7f, 0.0f)    },
				{ NSLOCTEXT("RenderingVisualizationUtils", "FarShadowCastersNoCast", "Does Not Cast Far Shadow"), FLinearColor(0.35f, 0.35f, 0.35f) },
			};
			AddLegendCanvas(GraphBuilder, View, Output, TEXT("Far Shadow Casters"), Entries);
		}
		else if (bVirtualShadowMapClassifier)
		{
			const FVisualizationDataLegendEntry Entries[] =
			{
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersStatic",              "Static, Not Invalidating"),    FLinearColor(0.0f, 1.0f, 0.0f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersStaticInvalidating",  "Static, Invalidating"),        FLinearColor(1.0f, 0.0f, 0.0f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersDynamic",             "Dynamic, Not Invalidating"),   FLinearColor(0.0f, 1.0f, 1.0f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersDynamicInvalidating", "Dynamic, Invalidating"),       FLinearColor(0.5f, 0.0f, 0.5f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersDynamicMaybe",        "Dynamic, Maybe Invalidating"), FLinearColor(0.0f, 0.0f, 1.0f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersContact",             "Contact Shadow"),              FLinearColor(1.0f, 1.0f, 0.0f) },
			};
			AddLegendCanvas(GraphBuilder, View, Output, TEXT("Shadow Casters"), Entries);
		}
		else
		{
			const FVisualizationDataLegendEntry Entries[] =
			{
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersDegradedCasts",   "Casts Shadow"),        FLinearColor(0.0f, 1.0f, 0.0f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersDegradedContact", "Contact Shadow Only"), FLinearColor(1.0f, 1.0f, 0.0f) },
				{ NSLOCTEXT("RenderingVisualizationUtils", "ShadowCastersDegradedNone",    "No Shadow"),           FLinearColor(0.5f, 0.5f, 0.5f) },
			};
			AddLegendCanvas(GraphBuilder, View, Output, TEXT("Shadow Casters (VSM disabled - degraded)"), Entries);
		}
	}
}
