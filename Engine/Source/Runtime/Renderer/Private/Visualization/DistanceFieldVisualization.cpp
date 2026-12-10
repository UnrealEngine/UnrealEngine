// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DistanceFieldVisualization.cpp
=============================================================================*/

#include "DistanceFieldVisualization.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION

#include "Algo/AllOf.h"
#include "DistanceField/DistanceFieldSceneExtension.h"
#include "DistanceFieldAmbientOcclusion.h"
#include "DistanceFieldLightingPost.h"
#include "DistanceFieldLightingShared.h"
#include "GlobalDistanceField.h"
#include "Lumen/Lumen.h"
#include "PostProcess/DisplayComposite.h"
#include "ColorManagement/ColorSpace.h"
#include "ReflectionEnvironment.h"
#include "ReflectionEnvironmentSceneExtension.h"
#include "RenderBroker.h"
#include "ScenePrivate.h"
#include "SceneProxies/SkyLightSceneProxy.h"
#include "SceneRendering.h"
#include "SceneTextures.h"

#define LOCTEXT_NAMESPACE "DistanceFieldVisualization"

extern int32 GDistanceFieldOffsetDataStructure;

static TAutoConsoleVariable<int32> CVarDistanceFieldsVisualizeMonochrome(
	TEXT("r.DistanceFields.Visualize.Monochrome"),
	0,
	TEXT("Whether to render the distance field visualization in monochrome"),
	ECVF_RenderThreadSafe
);

class FVisualizeMeshDistanceFieldCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVisualizeMeshDistanceFieldCS);
	SHADER_USE_PARAMETER_STRUCT(FVisualizeMeshDistanceFieldCS, FGlobalShader);

	class FUseGlobalDistanceFieldDim : SHADER_PERMUTATION_BOOL("USE_GLOBAL_DISTANCE_FIELD");
	class FMonochromeVisualizationDim : SHADER_PERMUTATION_BOOL("MONOCHROME_VISUALIZATION");
	class FCoverageBasedExpand : SHADER_PERMUTATION_BOOL("GLOBALSDF_USE_COVERAGE_BASED_EXPAND");
	class FSimpleCoverageBasedExpand : SHADER_PERMUTATION_BOOL("GLOBALSDF_SIMPLE_COVERAGE_BASED_EXPAND");
	class FOffsetDataStructure : SHADER_PERMUTATION_INT("OFFSET_DATA_STRUCT", 3);
	using FPermutationDomain = TShaderPermutationDomain<FUseGlobalDistanceFieldDim, FMonochromeVisualizationDim, FCoverageBasedExpand, FSimpleCoverageBasedExpand, FOffsetDataStructure>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FForwardLightUniformParameters, ForwardLightStruct)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FReflectionUniformParameters, ReflectionStruct)
		SHADER_PARAMETER_STRUCT_INCLUDE(FDistanceFieldObjectBufferParameters, DistanceFieldObjectBuffers)
		SHADER_PARAMETER_STRUCT_INCLUDE(FDistanceFieldCulledObjectBufferParameters, DistanceFieldCulledObjectBuffers)
		SHADER_PARAMETER_STRUCT_INCLUDE(FDistanceFieldAtlasParameters, DistanceFieldAtlas)
		SHADER_PARAMETER_STRUCT_INCLUDE(FAOParameters, AOParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FGlobalDistanceFieldParameters2, GlobalDistanceFieldParameters)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWVisualizeMeshDistanceFields)
		SHADER_PARAMETER(FScreenTransform, OutputPixelToBufferUV)
		SHADER_PARAMETER(FIntPoint, OutputViewRectMin)
		SHADER_PARAMETER(FIntPoint, OutputViewRectSize)
		SHADER_PARAMETER(FMatrix44f, WorkingColorSpaceToRec709)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (!PermutationVector.Get<FCoverageBasedExpand>() && PermutationVector.Get<FSimpleCoverageBasedExpand>())
		{
			return false;
		}

		return ShouldCompileDistanceFieldAOShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("DOWNSAMPLE_FACTOR"), GAODownsampleFactor);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), GDistanceFieldAOTileSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), GDistanceFieldAOTileSizeY);
	}
};

IMPLEMENT_GLOBAL_SHADER(FVisualizeMeshDistanceFieldCS, "/Engine/Private/DistanceFieldVisualization.usf", "VisualizeMeshDistanceFieldCS", SF_Compute);

namespace UE::Renderer::DistanceField
{
	namespace
	{
		const Requests::FEndpointOffer& GetAOEndpointOffer()
		{
			static const Requests::FEndpointOffer Offer =
			{
				.EndpointName = AOEndpoint,
				.PrimaryOutput = AOEndpointOutput,
				.Description = INVTEXT(
					"The distance field ambient occlusion of the scene: the occlusion the render applies to its sky light (or with\n"
					"r.AOApplyToStaticIndirect, to its static indirect lighting) when it renders distance field AO, otherwise rendered for the request.\n"
					"AmbientOcclusion: PF_R16F at render resolution, visibility from 0 (occluded) to 1, before the sky light's minimum occlusion;\n"
					"upsampled from the half resolution occlusion using scene depth and normals\n"
					"Rendered for requests by deferred shading only; mobile answers only when multi-pass deferred shading renders distance field AO. Not in shipping builds.")
			};
			return Offer;
		}

		// Traces the pixels of Mapping.Output.ViewRect, at the positions of Mapping.Input they map to.
		void RenderDistanceFieldVisualization(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer, const FViewInfo& View, bool bGlobalDistanceField, bool bMonochrome,
			const Requests::FOutputTextureMapping& Mapping)
		{
			FScene& Scene = *SceneRenderer.Scene;
			const FDistanceFieldSceneExtension& DistanceFieldSceneData = Scene.GetExtension<FDistanceFieldSceneExtension>();
			const FDistanceFieldAOParameters DFAOParameters = FDistanceFieldAOParameters(DistanceFieldSceneData.GetDefaultMaxDistanceFieldOcclusionDistance());


			FDistanceFieldCulledObjectBufferParameters CulledObjectBufferParameters;

			if (!bGlobalDistanceField)
			{
				FRDGBufferRef ObjectIndirectArguments = nullptr;
				AllocateDistanceFieldCulledObjectBuffers(
					GraphBuilder,
					FMath::DivideAndRoundUp(DistanceFieldSceneData.NumObjectsInBuffer, 256) * 256,
					ObjectIndirectArguments,
					CulledObjectBufferParameters);

				CullObjectsToView(GraphBuilder, Scene, View, DFAOParameters, CulledObjectBufferParameters);
			}

			const FIntRect OutputRect = Mapping.Output.ViewRect;
			const FIntPoint GroupCount = FIntPoint::DivideAndRoundUp(OutputRect.Size(), FIntPoint(GDistanceFieldAOTileSizeX, GDistanceFieldAOTileSizeY));

			// Maps the half resolution pixels of Mapping.Input to scene texture pixels: pixel i of the view traces the full resolution pixel 2i of
			// the view, the top left of the pixels it covers.
			const FIntPoint InputOriginRemainder = View.ViewRect.Min - (View.ViewRect.Min / GAODownsampleFactor) * GAODownsampleFactor;
			const FScreenTransform InputToBufferPixel(FVector2f(GAODownsampleFactor), FVector2f(InputOriginRemainder) - 0.5f * (GAODownsampleFactor - 1));
			const FIntPoint BufferSize = View.GetSceneTexturesConfig().Extent;

			auto* PassParameters = GraphBuilder.AllocParameters<FVisualizeMeshDistanceFieldCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->ForwardLightStruct = View.ForwardLightingResources.ForwardLightUniformBuffer;
			PassParameters->ReflectionStruct = CreateReflectionUniformBuffer(GraphBuilder, View);
			PassParameters->DistanceFieldObjectBuffers = DistanceFieldSceneData.SetupObjectBufferParameters(GraphBuilder);
			PassParameters->DistanceFieldCulledObjectBuffers = CulledObjectBufferParameters;
			PassParameters->DistanceFieldAtlas = DistanceFieldSceneData.SetupAtlasParameters(GraphBuilder);
			PassParameters->AOParameters = ::DistanceField::SetupAOShaderParameters(DFAOParameters);
			PassParameters->GlobalDistanceFieldParameters = SetupGlobalDistanceFieldParameters(View.GlobalDistanceFieldInfo.ParameterData);
			PassParameters->OutputPixelToBufferUV = Mapping.OutputToInput * InputToBufferPixel / BufferSize;
			PassParameters->OutputViewRectMin = OutputRect.Min;
			PassParameters->OutputViewRectSize = OutputRect.Size();
			PassParameters->WorkingColorSpaceToRec709 = FMatrix44f(UE::Color::FColorSpaceTransform::GetWorkingColorSpaceToSRGB());
			// Only gives the ray directions: the rays start at the camera.
			PassParameters->SceneTextures = View.GetSceneTexturesChecked()->UniformBuffer;
			PassParameters->RWVisualizeMeshDistanceFields = GraphBuilder.CreateUAV(Mapping.Output.Texture);

			FVisualizeMeshDistanceFieldCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FVisualizeMeshDistanceFieldCS::FUseGlobalDistanceFieldDim>(bGlobalDistanceField);
			PermutationVector.Set<FVisualizeMeshDistanceFieldCS::FMonochromeVisualizationDim>(bMonochrome);
			const bool bLumenEnabled = SceneRenderer.IsLumenEnabled(View);
			PermutationVector.Set<FVisualizeMeshDistanceFieldCS::FCoverageBasedExpand>(bLumenEnabled);
			PermutationVector.Set<FVisualizeMeshDistanceFieldCS::FSimpleCoverageBasedExpand>(bLumenEnabled && Lumen::UseGlobalSDFSimpleCoverageBasedExpand());
			PermutationVector.Set<FVisualizeMeshDistanceFieldCS::FOffsetDataStructure>(GDistanceFieldOffsetDataStructure);

			auto ComputeShader = View.ShaderMap->GetShader<FVisualizeMeshDistanceFieldCS>(PermutationVector);

			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("VisualizeMeshDistanceFieldCS"), ComputeShader, PassParameters, FIntVector(GroupCount.X, GroupCount.Y, 1));
		}

		void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer, const FViewInfo& View, bool bGlobalDistanceField)
		{
			using namespace UE::Renderer::Requests;
			static const FText MeshDescription = INVTEXT(
				"The scene's mesh distance fields, ray marched from the view's camera through each pixel, lit by the directional light (or a\n"
				"default one) and the sky light's diffuse lighting on a dark albedo, a color per instance unless Parameters.bMonochrome.\n"
				"Rays that miss show the sky light's reflection.\n"
				"Color: PF_FloatRGBA at half render resolution, linear Rec.709 luminance multiplied by Data.PreExposure, alpha 0\n"
				"A requested crop and scale is traced directly, at the cost of the output's pixels.\n"
				"Not in shipping builds.");
			static const FText GlobalDescription = INVTEXT(
				"The scene's global distance field, ray marched from the view's camera through each pixel, lit by the directional light (or a\n"
				"default one) and the sky light's diffuse lighting on a dark grey albedo. Rays that miss show the sky light's reflection.\n"
				"Color: PF_FloatRGBA at half render resolution, linear Rec.709 luminance multiplied by Data.PreExposure, alpha 0\n"
				"A requested crop and scale is traced directly, at the cost of the output's pixels.\n"
				"Not in shipping builds.");

			FBroker& Broker = FBroker::Get(View);
			const TConstArrayView<const FRequest*> Requests = bGlobalDistanceField
				? Broker.Offer(View, { .EndpointName = GlobalSDFEndpoint, .PrimaryOutput = ColorEndpointOutput, .Description = GlobalDescription })
				: Broker.Offer(View, { .EndpointName = MeshSDFEndpoint, .ParametersType = FMeshDistanceFieldVisualizationParameters::StaticStruct(), .PrimaryOutput = ColorEndpointOutput, .Description = MeshDescription });
			if (Requests.IsEmpty())
			{
				return;
			}

			const EShaderPlatform ShaderPlatform = View.GetShaderPlatform();
			FText FailureReason;
			// The visualization and object culling shaders are only compiled where distance field AO is, which excludes e.g. mobile
			// platforms without r.Mobile.DistanceFieldAO.
			if (!DoesPlatformSupportDistanceFields(ShaderPlatform) || !IsUsingDistanceFields(ShaderPlatform) || !ShouldCompileDistanceFieldAOShaders(ShaderPlatform)
				|| !View.GetSceneTexturesChecked())
			{
				FailureReason = LOCTEXT("DistanceFieldsUnavailable", "Distance fields or distance field AO are unsupported or disabled (r.DistanceFields, r.Mobile.DistanceFieldAO).");
			}
			// E.g. depth only scene captures don't set up the forward lights the visualization shades with.
			else if (SceneRenderer.GetRendererOutput() != FSceneRenderer::ERendererOutput::FinalSceneColor)
			{
				FailureReason = LOCTEXT("NoSceneColorOutput", "The render doesn't output scene color, e.g. a depth only scene capture.");
			}
			else if (bGlobalDistanceField && !View.GlobalDistanceFieldInfo.bInitialized)
			{
				FailureReason = LOCTEXT("GlobalDistanceFieldUnavailable", "The render didn't update the global distance field (r.AOGlobalDistanceField).");
			}
			else if (!bGlobalDistanceField && SceneRenderer.Scene->GetExtension<FDistanceFieldSceneExtension>().NumObjectsInBuffer == 0)
			{
				FailureReason = LOCTEXT("NoMeshDistanceFields", "The scene has no mesh distance fields.");
			}

			if (!FailureReason.IsEmpty())
			{
				for (const FRequest* Request : Requests)
				{
					Broker.Fail(*Request, EResultCode::Unavailable, FailureReason);
				}
				return;
			}

			RDG_EVENT_SCOPE(GraphBuilder, "DistanceFieldVisualization");

			FDistanceFieldVisualizationResponseData Data;
			Data.PreExposure = View.PreExposure;

			// The output without a transform: half resolution, rounding down, unlike GetDownscaledRect, keeps odd-sized views within the texture.
			const FIntPoint RectMin = View.ViewRect.Min / GAODownsampleFactor;
			const FScreenPassTextureViewport Input(GetBufferSizeForAO(View), FIntRect(RectMin, RectMin + View.ViewRect.Size() / GAODownsampleFactor));
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Input.Extent, PF_FloatRGBA, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV);

			for (const FRequest* Request : Requests)
			{
				// Traced straight at the requested crop and scale: the cost is per output pixel.
				FOutputTextureMapping Mapping;
				if (!Broker.MapOutputTexture(GraphBuilder, *Request, ColorEndpointOutput, Input, Desc, Mapping))
				{
					continue;
				}

				const FMeshDistanceFieldVisualizationParameters* Parameters = Request->Parameters.GetPtr<FMeshDistanceFieldVisualizationParameters>();
				const bool bMonochrome = Parameters && Parameters->bMonochrome;
				RenderDistanceFieldVisualization(GraphBuilder, SceneRenderer, View, bGlobalDistanceField, bMonochrome, Mapping);

				FResponseBuilder Response;
				Response.Textures.Add({ .Name = ColorEndpointOutput, .Texture = Mapping.Output, .Flags = EResourceExportFlags::TransformApplied });
				Response.Data = FInstancedStruct::Make(Data);
				Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
			}
		}
	}

	bool IsEndpointRequested(const FSceneViewFamily& ViewFamily, FName Endpoint)
	{
		if (ViewFamily.Views.IsEmpty())
		{
			return false;
		}

		TStringBuilder<64> EndpointName;
		Endpoint.AppendString(EndpointName);
		return Requests::FBroker::Get(*ViewFamily.Views[0]).HasRequestForEndpointStartingWith(EndpointName);
	}

	void RespondToAOEndpointRequests(FRDGBuilder& GraphBuilder, FViewInfo& View, const FSceneTextures& SceneTextures, FRDGTextureRef BentNormal)
	{
		using namespace UE::Renderer::Requests;

		FBroker& Broker = FBroker::Get(View);
		const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, GetAOEndpointOffer());
		if (Requests.IsEmpty())
		{
			return;
		}

		RDG_EVENT_SCOPE(GraphBuilder, "DistanceFieldAOVisualization");

		const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, PF_R16F, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable);
		FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("DistanceField.AO"));
		UpsampleBentNormalAO(GraphBuilder, View, SceneTextures, Texture, BentNormal, false, false);

		for (const FRequest* Request : Requests)
		{
			FResponseBuilder Response;
			// Not copied: nothing writes the texture after it's upsampled.
			Response.Textures.Add({ .Name = AOEndpointOutput, .Texture = FScreenPassTexture(Texture, View.ViewRect), .Flags = EResourceExportFlags::None });
			Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
		}
	}

	void RespondToAOEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& SceneRenderer, const FSceneTextures& SceneTextures)
	{
		using namespace UE::Renderer::Requests;

		FDistanceFieldSceneRenderer& DistanceFieldRenderer = SceneRenderer.GetSceneExtensionRenderer<FDistanceFieldSceneRenderer>();
		TArray<FViewInfo>& Views = SceneRenderer.Views;
		if (DistanceFieldRenderer.AreAllAOEndpointsOffered())
		{
			return;
		}

		const FScene& Scene = *SceneRenderer.Scene;
		const FDistanceFieldSceneExtension& DistanceFieldSceneData = Scene.GetExtension<FDistanceFieldSceneExtension>();
		// The occlusion distance of the sky light's shadowing, as the render would use.
		const float OcclusionMaxDistance = Scene.GetExtension<FReflectionEnvironmentSceneExtension>().GetSkyLightOcclusionMaxDistance(DistanceFieldSceneData.GetDefaultMaxDistanceFieldOcclusionDistance());
		const FDistanceFieldAOParameters Parameters(OcclusionMaxDistance);
		// The lighting traces the global distance field, which the scene update doesn't prepare for every render, e.g. when path tracing.
		const bool bGlobalDistanceFieldAvailable = !UseGlobalDistanceField(Parameters)
			|| Algo::AllOf(Views, [](const FViewInfo& View) { return View.GlobalDistanceFieldInfo.Clipmaps.Num() > 0; });
		if (bGlobalDistanceFieldAvailable
			&& IsEndpointRequested(SceneRenderer.ViewFamily, AOEndpoint)
			&& DistanceFieldSceneData.ShouldRenderDistanceFieldLighting(Views))
		{
			TArray<FRDGTextureRef> BentNormalTextures;
			DistanceFieldRenderer.RenderDistanceFieldLighting(GraphBuilder, SceneTextures, Parameters, BentNormalTextures, false);
		}

		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (DistanceFieldRenderer.IsAOEndpointOffered(ViewIndex))
			{
				continue;
			}
			DistanceFieldRenderer.SetAOEndpointOffered(ViewIndex);
			const FViewInfo& View = Views[ViewIndex];

			FBroker& Broker = FBroker::Get(View);
			for (const FRequest* Request : Broker.Offer(View, GetAOEndpointOffer()))
			{
				Broker.Fail(*Request, EResultCode::Unavailable, LOCTEXT("AOUnavailable", "The render has no distance field lighting: distance fields are unsupported or disabled, the scene has none, the global distance field isn't prepared (e.g. when path tracing), or there are multiple views (r.DistanceFieldAO.MultiView)."));
			}
		}
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer)
	{
		for (const FViewInfo& View : SceneRenderer.Views)
		{
			RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
			RespondToEndpointRequests(GraphBuilder, SceneRenderer, View, /* bGlobalDistanceField = */ false);
			RespondToEndpointRequests(GraphBuilder, SceneRenderer, View, /* bGlobalDistanceField = */ true);
		}
	}
}

namespace UE::Renderer::DistanceField::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		class FDistanceFieldViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				// One at a time, in the order the old view modes were drawn over each other.
				const FEngineShowFlags& EngineShowFlags = Renderer.ViewFamily.EngineShowFlags;
				FName Endpoint;
				FInstancedStruct Parameters;
				if (EngineShowFlags.As<FVisualizeShowFlags>().VisualizeGlobalDistanceField)
				{
					Endpoint = GlobalSDFEndpoint;
					CompositeFlags = EDisplayCompositeFlags::Opaque | EDisplayCompositeFlags::SceneReferred;
				}
				else if (EngineShowFlags.As<FVisualizeShowFlags>().VisualizeMeshDistanceFields)
				{
					Endpoint = MeshSDFEndpoint;
					Parameters = FInstancedStruct::Make(FMeshDistanceFieldVisualizationParameters{ .bMonochrome = CVarDistanceFieldsVisualizeMonochrome.GetValueOnRenderThread() != 0 });
					CompositeFlags = EDisplayCompositeFlags::Opaque | EDisplayCompositeFlags::SceneReferred;
				}
				else if (EngineShowFlags.As<FVisualizeShowFlags>().VisualizeDistanceFieldAO)
				{
					Endpoint = AOEndpoint;
					CompositeFlags = EDisplayCompositeFlags::Opaque | EDisplayCompositeFlags::Monochrome;
				}
				else
				{
					return false;
				}

				ViewRequests.Reset(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					ViewRequests.Add(AddViewRequest(Renderer, ViewIndex, Endpoint, 1.0f, Parameters));
				}
				return true;
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override
			{
				if (!ViewRequests.IsValidIndex(ViewIndex))
				{
					return;
				}

				const Requests::FPendingResponse* Response = GetResponse(Renderer, ViewRequests[ViewIndex]);
				const FScreenPassTexture Texture = GetTexture(Response);
				if (!Response || !Texture.IsValid())
				{
					return;
				}

				// Replacing the view. The SDF views are lit, so scene-referred; AO is a bounded [0, 1] value, shown as is.
				const FDistanceFieldVisualizationResponseData* Data = Response->Data.GetPtr<FDistanceFieldVisualizationResponseData>();
				const FViewInfo& View = Renderer.Views[ViewIndex];
				AddDisplayCompositePass(GraphBuilder, View, Texture, Output, OutputEncoding, CompositeFlags, GetUncroppedViewRect(View, Output.ViewRect),
					FScreenPassTexture(), Data ? Data->PreExposure : 1.0f);
			}

		private:
			EDisplayCompositeFlags CompositeFlags = EDisplayCompositeFlags::Opaque;

			/** Per view. */
			TArray<TSharedPtr<const Requests::FRequest>, TInlineAllocator<1>> ViewRequests;
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FDistanceFieldViewModeCompositor>();
	}
}

#undef LOCTEXT_NAMESPACE

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::DistanceField
{
	bool IsEndpointRequested(const FSceneViewFamily& ViewFamily, FName Endpoint)
	{
		return false;
	}

	void RespondToAOEndpointRequests(FRDGBuilder& GraphBuilder, FViewInfo& View, const FSceneTextures& SceneTextures, FRDGTexture* BentNormal)
	{
	}

	void RespondToAOEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& SceneRenderer, const FSceneTextures& SceneTextures)
	{
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer)
	{
	}
}

namespace UE::Renderer::DistanceField::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
