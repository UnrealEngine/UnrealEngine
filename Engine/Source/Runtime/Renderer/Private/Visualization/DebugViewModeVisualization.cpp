// Copyright Epic Games, Inc. All Rights Reserved.

#include "DebugViewModeVisualization.h"
#include "DebugViewModeHelpers.h"
#include "RenderTargetViewModeCompositor.h"
#include "SceneView.h"

namespace UE::Renderer::DebugViewModes
{
	namespace
	{
		/** Renders the view family without its compositor-drawn debug view mode. */
		void DisableViewMode(FSceneViewFamily& ViewFamily)
		{
			// Other passes test the show flags too, e.g. the base pass blends additively for shader complexity.
			FEngineShowFlags& ShowFlags = ViewFamily.EngineShowFlags;
			ShowFlags.SetShaderComplexity(false);
			ShowFlags.SetQuadOverdraw(false);
			ShowFlags.SetShaderComplexityWithQuadOverdraw(false);
			ShowFlags.SetVisualizeLWCComplexity(false);
			ShowFlags.SetPrimitiveDistanceAccuracy(false);
			ShowFlags.SetMeshUVDensityAccuracy(false);
			ShowFlags.SetMaterialTextureScaleAccuracy(false);
			ShowFlags.SetRequiredTextureResolution(false);
			ShowFlags.SetLODColoration(false);
			ShowFlags.SetHLODColoration(false);
			ShowFlags.SetStreamingTextureDeficit(false);
			ShowFlags.SetStreamingTextureResidency(false);
			ShowFlags.SetStreamingMeshLODDeficit(false);
			ShowFlags.SetStreamingMeshLODResidency(false);
			ShowFlags.SetVisualizeShadowCasters(false);
			ShowFlags.SetVisualizeFarShadowCasters(false);
			ViewFamily.SetDebugViewShaderMode(DVSM_None);
		}
	}
}

#if UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES

#include "Algo/AllOf.h"
#include "ComplexityVisualization.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DebugViewModeParameters.h"
#include "DebugViewModeRendering.h"
#include "DepthCopy.h"
#include "LODColorationLegend.h"
#include "Nanite/Nanite.h"
#include "Nanite/NaniteVisualize.h"
#include "PostProcess/DisplayComposite.h"
#include "PostProcess/PostProcessEndpoints.h"
#include "RenderBroker.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneExtensions.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ScreenPass.h"
#include "ShadowCastersVisualization.h"
#include "StreamingAccuracyLegend.h"
#include "UnrealEngine.h"
#include "UObject/NameTypes.h"

#define LOCTEXT_NAMESPACE "DebugViewModeVisualization"

namespace UE::Renderer::DebugViewModes
{
	namespace
	{
		/** A debug view mode offered as an endpoint. */
		struct FEndpointMode
		{
			EDebugViewShaderMode Mode;

			/** For the modes that draw LOD indices, what they stand for. */
			EDebugViewLODSource LODSource = EDebugViewLODSource::None;

			FName Endpoint;
			FName Output;

			/** The mode Nanite's debug view draws Nanite geometry with. None leaves Nanite's pixels black. */
			Nanite::EDebugViewMode NaniteMode = Nanite::EDebugViewMode::None;

			FText Description;
		};

		TConstArrayView<FEndpointMode> GetEndpointModes()
		{
			static const FEndpointMode EndpointModes[] =
			{
				{
					.Mode = DVSM_ShaderComplexity,
					.Endpoint = ShaderComplexityEndpoint,
					.Output = ComplexityEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::ShaderComplexity,
					.Description = INVTEXT(
						"The shader cost of the draws covering each pixel, summed over the draws, including occluded and translucent ones.\n"
						"Complexity: RGBA16F at render resolution:\n"
						" R: pixel shader instructions / budget\n"
						" G: vertex shader instructions / budget\n"
						" B: draw count / 32\n"
						" A: unused\n"
						"Budget: MaxPixelShaderAdditiveComplexityCount (ES3.1: MaxES3PixelShaderAdditiveComplexityCount) of the engine ini.\n"
						"Nanite geometry is costed per material and pixel, against the budget + r.Nanite.Visualize.ComplexityOverhead, and counts as a single draw.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_ShaderComplexityContainedQuadOverhead,
					.Endpoint = ShaderComplexityContainedQuadOverheadEndpoint,
					.Output = ComplexityEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::ShaderComplexity,
					.Description = INVTEXT(
						"The shader cost of the draws covering each pixel, as MetaPass.ShaderComplexity, with the cost of the helper lanes of partially covered 2x2 quads.\n"
						"Complexity: RGBA16F at render resolution:\n"
						" R: pixel shader instructions / budget, per draw scaled by 4 / the number of pixels of the pixel's 2x2 quad the draw covers\n"
						" G: vertex shader instructions / budget\n"
						" B: draw count / 32\n"
						" A: unused\n"
						"Budget: MaxPixelShaderAdditiveComplexityCount (ES3.1: MaxES3PixelShaderAdditiveComplexityCount) of the engine ini.\n"
						"Nanite geometry is costed as in MetaPass.ShaderComplexity, without quad overhead.\n"
						"No quad overhead on Metal. Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_ShaderComplexityBleedingQuadOverhead,
					.Endpoint = ShaderComplexityBleedingQuadOverheadEndpoint,
					.Output = ComplexityEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::ShaderComplexity,
					.Description = INVTEXT(
						"The shader cost of the draws covering each pixel, as MetaPass.ShaderComplexity, charging each covered pixel a full 2x2 quad.\n"
						"Complexity: RGBA16F at render resolution:\n"
						" R: 4 x pixel shader instructions / budget\n"
						" G: vertex shader instructions / budget\n"
						" B: draw count / 32\n"
						" A: unused\n"
						"Budget: MaxPixelShaderAdditiveComplexityCount (ES3.1: MaxES3PixelShaderAdditiveComplexityCount) of the engine ini.\n"
						"Nanite geometry is costed as in MetaPass.ShaderComplexity, without quad overhead.\n"
						"No quad overhead on Metal. Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_QuadComplexity,
					.Endpoint = QuadComplexityEndpoint,
					.Output = ComplexityEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::ShaderComplexity,
					.Description = INVTEXT(
						"The 2x2 quad overdraw of the draws covering each pixel, including occluded and translucent ones.\n"
						"Complexity: RGBA16F at render resolution:\n"
						" R: quad overdraw / 16: summed over the draws, 4 / the number of pixels of the pixel's 2x2 quad the draw covers\n"
						" G: draw count / 16\n"
						" B: draw count / 16\n"
						" A: unused\n"
						"Nanite geometry is drawn as in MetaPass.ShaderComplexity.\n"
						"Metal counts every draw as a full quad. Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_LWCComplexity,
					.Endpoint = LWCComplexityEndpoint,
					.Output = ComplexityEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::LWCComplexity,
					.Description = INVTEXT(
						"The large world coordinate function usage of the materials of the draws covering each pixel, summed over the draws, including occluded and translucent ones.\n"
						"Complexity: RGBA16F at render resolution:\n"
						" R: (pixel shader LWC cost + 1) / r.ShaderComplexity.MaxLWCComplexity\n"
						" G: (vertex shader LWC cost + 1) / r.ShaderComplexity.MaxLWCComplexity\n"
						" B: unused\n"
						" A: unused\n"
						"LWC cost: the material's estimated LWC function usage.\n"
						"Nanite geometry is costed per material and pixel, with its compute shader cost, if any, in both R and G, and without the + 1.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_PrimitiveDistanceAccuracy,
					.Endpoint = PrimitiveDistanceAccuracyEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"How well the texture streamer's view distance of each primitive, computed on the CPU from its bounds, matches the distance of its pixels.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color of the accuracy log2(pixel distance) - log2(CPU distance), clamped to [-1.99, 1.99],\n"
						"      interpolated between the 5 StreamingAccuracyColors of the engine ini, for accuracies -2, -1, 0, 1 and 2\n"
						" A: unspecified\n"
						"Black where nothing is drawn; grey (0.015) where the primitive has no CPU distance.\n"
						"Not Nanite geometry, which is black.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_MeshUVDensityAccuracy,
					.Endpoint = MeshUVDensityAccuracyEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"How well the texture streamer's UV density of each mesh (world units per texel factor, built on the CPU) matches the UV density of its pixels.\n"
						"Parameters: FMeshUVDensityAccuracyParameters. TexCoordIndex picks the UV channel; INDEX_NONE (default) analyzes all of them.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color of the accuracy log2(CPU texel factor) - log2(pixel texel factor), clamped to [-1.99, 1.99],\n"
						"      interpolated between the 5 StreamingAccuracyColors of the engine ini, for accuracies -2, -1, 0, 1 and 2.\n"
						"      For all UV channels, alternating 8x8 pixel cells show the lowest and highest accuracy of the channels.\n"
						" A: unspecified\n"
						"Black where nothing is drawn; grey (0.015) where the mesh has no CPU texel factor.\n"
						"Not Nanite geometry, which is black.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_MaterialTextureScaleAccuracy,
					.Endpoint = MaterialTextureScaleAccuracyEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"How well the texture streamer's built texture coordinate scales of each material match the UV derivatives of its texture samples in the pixels.\n"
						"Parameters: FMaterialTextureScaleAccuracyParameters. TextureIndex picks the material texture; INDEX_NONE (default) analyzes all of them.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color of the accuracy log2(pixel scale / CPU scale), clamped to [-1.99, 1.99],\n"
						"      interpolated between the 5 StreamingAccuracyColors of the engine ini, for accuracies -2, -1, 0, 1 and 2,\n"
						"      times lerp(0.4, 1, luminance) of the analyzed texture's sample, or of the base color for all textures.\n"
						"      For all textures, alternating 8x8 pixel cells show the lowest and highest accuracy of the textures.\n"
						" A: unspecified\n"
						"Black where nothing is drawn; grey (0.015) times the base color luminance where no analyzed texture is sampled.\n"
						"Not Nanite geometry, which is black.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_RequiredTextureResolution,
					.Endpoint = RequiredTextureResolutionEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"Whether the resolution of a material texture suffices for the pixels sampling it.\n"
						"Parameters: FRequiredTextureResolutionParameters. TextureName picks the texture by name, otherwise TextureIndex by material texture index;\n"
						"without either (default), no texture is analyzed.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color of the accuracy log2(texture resolution / required resolution), clamped to [-1.99, 1.99],\n"
						"      interpolated between the 5 StreamingAccuracyColors of the engine ini, for accuracies -2, -1, 0, 1 and 2,\n"
						"      times lerp(0.4, 1, luminance) of the texture's sample. Required resolution: 1 / the smallest UV derivative.\n"
						" A: unspecified\n"
						"Black where nothing is drawn; grey (0.015) times the base color luminance where the texture isn't sampled.\n"
						"Not Nanite geometry, which is black.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_LODColoration,
					.LODSource = EDebugViewLODSource::LOD,
					.Endpoint = LODColorationEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"The LOD each mesh is drawn with.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color LODColorationColors[LOD] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive\n"
						" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
						"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
						"Not Nanite geometry, which is black.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_LODColoration,
					.LODSource = EDebugViewLODSource::HLOD,
					.Endpoint = HLODColorationEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"The HLOD level each mesh is drawn with.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color HLODColorationColors[Index] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
						"      Index: 0 not part of an HLOD, 1 part of an HLOD but drawn outside of it, 2 + N HLOD level N\n"
						" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
						"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
						"Not Nanite geometry, which is black.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_StreamingDeficit,
					.LODSource = EDebugViewLODSource::StreamingTextureDeficit,
					.Endpoint = StreamingTextureDeficitEndpoint,
					.Output = ColorEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
					.Description = INVTEXT(
						"How many mips the textures of each material are missing, relative to the mips the texture streamer wants.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
						"      Deficit: the largest number of wanted mips not resident, over the material's streamed textures\n"
						" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
						"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
						"Nanite geometry is colored by the same deficit, without the base color.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_StreamingDeficit,
					.LODSource = EDebugViewLODSource::StreamingTextureResidency,
					.Endpoint = StreamingTextureResidencyEndpoint,
					.Output = ColorEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
					.Description = INVTEXT(
						"How many mips the textures of each material are missing, relative to all their mips.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
						"      Deficit: the largest number of mips not resident, over the material's streamed textures\n"
						" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
						"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
						"Nanite geometry is colored by the same deficit, without the base color.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_StreamingDeficit,
					.LODSource = EDebugViewLODSource::StreamingMeshLODDeficit,
					.Endpoint = StreamingMeshLODDeficitEndpoint,
					.Output = ColorEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
					.Description = INVTEXT(
						"How many LODs each mesh is missing, relative to the LODs the mesh streamer wants.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
						"      Deficit: the number of wanted LODs not resident\n"
						" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
						"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
						"Nanite geometry is colored by the same deficit, without the base color.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_StreamingDeficit,
					.LODSource = EDebugViewLODSource::StreamingMeshLODResidency,
					.Endpoint = StreamingMeshLODResidencyEndpoint,
					.Output = ColorEndpointOutput,
					.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
					.Description = INVTEXT(
						"How many LODs each mesh is missing, relative to all its LODs.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
						"      Deficit: the number of LODs not resident\n"
						" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
						"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
						"Nanite geometry is colored by the same deficit, without the base color.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_ShadowCasters,
					.Endpoint = ShadowCastersEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"How the opaque and masked instances cast shadows, classified with the virtual shadow maps rendered this frame.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color of the instance's class, times a simple shading of the surface (1 for Nanite geometry).\n"
						"      With virtual shadow maps: green static, red static invalidating the shadow cache, cyan dynamic,\n"
						"      purple (0.5, 0, 0.5) dynamic invalidating, blue dynamic maybe invalidating, yellow contact shadow only.\n"
						"      Without (r.Shadow.Virtual.Enable 0), by the primitive's flags: green casts shadows, yellow contact shadow only, grey (0.5) no shadow.\n"
						" A: 1 where an instance is drawn, 0 elsewhere\n"
						"Black where nothing or a translucent mesh is drawn.\n"
						"Needs a platform with virtual shadow maps. Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
				{
					.Mode = DVSM_FarShadowCasters,
					.Endpoint = FarShadowCastersEndpoint,
					.Output = ColorEndpointOutput,
					.Description = INVTEXT(
						"Whether the opaque and masked instances cast far shadows, by their primitive's flags.\n"
						"Color: RGBA16F at render resolution:\n"
						" RGB: linear color green (0, 0.7, 0) casts far shadows, grey (0.35) doesn't,\n"
						"      times a simple shading of the surface (1 for Nanite geometry)\n"
						" A: 1 where an instance is drawn, 0 elsewhere\n"
						"Black where nothing or a translucent mesh is drawn.\n"
						"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
				},
			};
			return EndpointModes;
		}

		const FEndpointMode* FindEndpointMode(EDebugViewShaderMode Mode, EDebugViewLODSource LODSource)
		{
			return GetEndpointModes().FindByPredicate([Mode, LODSource](const FEndpointMode& EndpointMode)
			{
				return EndpointMode.Mode == Mode && EndpointMode.LODSource == LODSource;
			});
		}

		bool IsComplexity(const FEndpointMode& EndpointMode)
		{
			return EndpointMode.Output == ComplexityEndpointOutput;
		}

		/** The shadow caster modes draw the instance IDs, and classify them once the shadows are rendered. */
		bool IsShadowCasters(EDebugViewShaderMode Mode)
		{
			return Mode == DVSM_ShadowCasters || Mode == DVSM_FarShadowCasters;
		}

		/** The parameters, or none when they're of another type than the debug view mode's. */
		FInstancedStruct GetParametersOfModeType(EDebugViewShaderMode Mode, const FInstancedStruct& Parameters)
		{
			return Parameters.GetScriptStruct() == GetDebugViewModeParametersType(Mode) ? Parameters : FInstancedStruct();
		}

		/** The parameters a debug view mode is drawn with: those given, or the defaults of its parameters type when none are. */
		FInstancedStruct GetEffectiveParameters(EDebugViewShaderMode Mode, const FInstancedStruct& Parameters)
		{
			if (Parameters.IsValid())
			{
				return Parameters;
			}

			FInstancedStruct DefaultParameters;
			if (const UScriptStruct* ParametersType = GetDebugViewModeParametersType(Mode))
			{
				DefaultParameters.InitializeAs(ParametersType);
			}
			return DefaultParameters;
		}

		/** Mobile multi-view renders the views into texture array slices, while the pass draws into a 2D texture. */
		bool IsSupported(const FSceneView& View, EDebugViewShaderMode Mode)
		{
			return !View.bIsMobileMultiViewEnabled && AllowDebugViewShaderMode(Mode, View.GetShaderPlatform(), View.GetFeatureLevel());
		}

		bool IsSupportedByAllViews(const FSceneViewFamily& ViewFamily, EDebugViewShaderMode Mode)
		{
			return Algo::AllOf(ViewFamily.Views, [Mode](const FSceneView* View)
			{
				return IsSupported(*View, Mode);
			});
		}

		/**
		 * The view's Nanite raster results, or null when Nanite didn't rasterize it, as it has no visible primitives. Instanced stereo
		 * rasterizes every view in one Nanite pass, so only the primary view's results are filled.
		 */
		const Nanite::FRasterResults* FindNaniteRasterResults(TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, const FViewInfo& View, int32 ViewIndex)
		{
			const int32 ResultsIndex = Nanite::ShouldDrawSceneViewsInOneNanitePass(View) ? View.PrimaryViewIndex : ViewIndex;
			if (!NaniteRasterResults.IsValidIndex(ResultsIndex) || !NaniteRasterResults[ResultsIndex].VisibleClustersSWHW)
			{
				return nullptr;
			}
			return &NaniteRasterResults[ResultsIndex];
		}

		bool UsesQuadOverdraw(EDebugViewShaderMode Mode)
		{
			return Mode == DVSM_QuadComplexity || Mode == DVSM_ShaderComplexityContainedQuadOverhead;
		}

		/** The endpoint of the view family's debug view mode, if any. */
		const FEndpointMode* FindViewModeEndpointMode(const FSceneViewFamily& ViewFamily)
		{
			if (!ViewFamily.UseDebugViewPS())
			{
				return nullptr;
			}

			const EDebugViewShaderMode Mode = ViewFamily.GetDebugViewShaderMode();
			return FindEndpointMode(Mode, GetDebugViewLODSource(Mode, ViewFamily.EngineShowFlags));
		}

		/** Whether the view family is its render's main one. Custom render passes render other view families, which the compositor doesn't compose. */
		bool IsMainViewFamily(const FSceneViewFamily& ViewFamily)
		{
			return static_cast<FSceneRendererBase*>(ViewFamily.GetSceneRenderer())->GetViewFamily() == &ViewFamily;
		}

		/** Whether the view mode compositor draws the view family's debug view mode. */
		bool ShouldCompose(const FSceneViewFamily& ViewFamily)
		{
			const FEndpointMode* EndpointMode = FindViewModeEndpointMode(ViewFamily);
			return EndpointMode && IsMainViewFamily(ViewFamily) && IsSupportedByAllViews(ViewFamily, EndpointMode->Mode);
		}

		void FailRequests(Requests::FBroker& Broker, TConstArrayView<const Requests::FRequest*> Requests, const FText& Reason)
		{
			for (const Requests::FRequest* Request : Requests)
			{
				Broker.Fail(*Request, Requests::EResultCode::Unavailable, Reason);
			}
		}

		/**
		 * Answers the requests drawn with these parameters with the texture, and fails the others: a debug view mode is drawn once, with
		 * a single set of parameters.
		 */
		void RespondWithTexture(FRDGBuilder& GraphBuilder, Requests::FBroker& Broker, TConstArrayView<const Requests::FRequest*> Requests,
			const FEndpointMode& EndpointMode, const FInstancedStruct& DrawnParameters, const FScreenPassTexture& Texture, Requests::EResourceExportFlags Flags)
		{
			for (const Requests::FRequest* Request : Requests)
			{
				if (GetEffectiveParameters(EndpointMode.Mode, Request->Parameters) != DrawnParameters)
				{
					Broker.Fail(*Request, Requests::EResultCode::Unavailable,
						LOCTEXT("OtherParameters", "The debug view mode is drawn with other parameters for this render, and only one set can be."));
					continue;
				}

				Requests::FResponseBuilder Response;
				Response.Textures.Add({ .Name = EndpointMode.Output, .Texture = Texture, .Flags = Flags });
				Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
			}
		}

		/**
		 * Copies depth over all the views in one pass. Per view passes don't load the depth outside their view, so a later view's copy can lose
		 * an earlier one's; and DepthCopy's per view HTile path requires view rects aligned to HTile tiles.
		 */
		void AddViewsDepthCopy(FRDGBuilder& GraphBuilder, TConstArrayView<FViewInfo> Views, FRDGTextureRef Source, FRDGTextureRef Destination, DepthCopy::EDepthCopyStencilMode StencilMode)
		{
			FIntRect ViewsRect = Views[0].ViewRect;
			for (const FViewInfo& View : Views)
			{
				ViewsRect.Union(View.ViewRect);
			}

			DepthCopy::AddDepthCopyPSPass(GraphBuilder, Views[0].ShaderMap, Source, Destination, ViewsRect, FIntPoint::ZeroValue, 0, StencilMode);

			// The pixel shader copy loses the HTile data.
			AddResummarizeHTilePass(GraphBuilder, Destination);
		}

		/**
		 * The depth the passes test against: the depth the base pass starts from, the prepass and Nanite depth, as the debug view modes count
		 * the draws hidden by later ones. A copy, as they write it, single sampled like the texture they draw into. Mobile answers after its
		 * main pass, so the depth is complete; mobile multisampled depth that isn't resolved starts from cleared depth.
		 */
		FRDGTextureRef AddDepthCopy(FRDGBuilder& GraphBuilder, TConstArrayView<FViewInfo> Views, const FSceneTextures& SceneTextures)
		{
			const FRDGTextureRef SceneDepth = SceneTextures.Depth.Target->Desc.NumSamples > 1 ? SceneTextures.Depth.Resolve : SceneTextures.Depth.Target;
			const FRDGTextureDesc& SceneDepthDesc = SceneTextures.Depth.Target->Desc;

			// Not the scene depth's flags: mobile scene depth can be memoryless.
			const FRDGTextureDesc DepthDesc = FRDGTextureDesc::Create2D(SceneDepthDesc.Extent, SceneDepthDesc.Format, SceneDepthDesc.ClearValue,
				TexCreate_DepthStencilTargetable | TexCreate_ShaderResource);
			FRDGTextureRef Depth = GraphBuilder.CreateTexture(DepthDesc, TEXT("MetaPass.Depth"));

			if (SceneDepth && HasBeenProduced(SceneDepth))
			{
				// Not AddCopyTexturePass, which doesn't copy depth on all platforms. The passes don't use stencil.
				AddViewsDepthCopy(GraphBuilder, Views, SceneDepth, Depth, DepthCopy::EDepthCopyStencilMode::Clear);
			}
			else
			{
				AddClearDepthStencilPass(GraphBuilder, Depth);
			}
			return Depth;
		}

		struct FOffscreenOutputs
		{
			FRDGTextureRef Color = nullptr;

			/** The shadow caster modes' instance IDs, 0xFFFFFFFF where none was drawn. */
			FRDGTextureRef InstanceIds = nullptr;
		};

		/** Draws the DebugViewMode mesh pass and Nanite's debug view of the views with an offscreen pass into new textures. */
		FOffscreenOutputs AddOffscreenPasses(FRDGBuilder& GraphBuilder, FSceneRenderer& Renderer, const FSceneTextures& SceneTextures,
			TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, FRDGTextureRef Depth, const FEndpointMode& EndpointMode)
		{
			RDG_EVENT_SCOPE(GraphBuilder, "%s", *EndpointMode.Endpoint.ToString());

			const FRDGTextureDesc& DepthDesc = SceneTextures.Depth.Target->Desc;
			const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(DepthDesc.Extent, PF_FloatRGBA, FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable);
			FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(OutputDesc, IsComplexity(EndpointMode) ? TEXT("MetaPass.Complexity") : TEXT("MetaPass.Color"));
			AddClearRenderTargetPass(GraphBuilder, OutputTexture);

			// See QuadOverdraw.ush.
			FRDGTextureRef QuadOverdraw = nullptr;
			if (UsesQuadOverdraw(EndpointMode.Mode))
			{
				const FIntPoint QuadExtent = FIntPoint::DivideAndRoundUp(DepthDesc.Extent, 2);
				const FRDGTextureDesc QuadOverdrawDesc = FRDGTextureDesc::Create2D(FIntPoint(2 * QuadExtent.X, QuadExtent.Y), PF_R32_UINT,
					FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV);
				QuadOverdraw = GraphBuilder.CreateTexture(QuadOverdrawDesc, TEXT("MetaPass.QuadOverdraw"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(QuadOverdraw), 0u);
			}

			FRDGTextureRef InstanceIds = nullptr;
			if (IsShadowCasters(EndpointMode.Mode))
			{
				const FRDGTextureDesc InstanceIdsDesc = FRDGTextureDesc::Create2D(DepthDesc.Extent, PF_R32_UINT, FClearValueBinding::None,
					TexCreate_ShaderResource | TexCreate_RenderTargetable | TexCreate_UAV);
				InstanceIds = GraphBuilder.CreateTexture(InstanceIdsDesc, TEXT("MetaPass.InstanceIds"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(InstanceIds), 0xFFFFFFFFu);
			}

			if (EndpointMode.NaniteMode != Nanite::EDebugViewMode::None && !NaniteRasterResults.IsEmpty())
			{
#if WITH_EDITOR
				Nanite::PrepareDebugDrawPerScene(*Renderer.Scene, EndpointMode.Mode);
#endif
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					const FViewInfo& View = Renderer.Views[ViewIndex];
					const Nanite::FRasterResults* RasterResults = FindNaniteRasterResults(NaniteRasterResults, View, ViewIndex);
					if (!RasterResults)
					{
						continue;
					}

					RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
					// The depth already holds the Nanite depth, emitted before the base pass.
					Nanite::RenderDebugViewMode(GraphBuilder, EndpointMode.NaniteMode, *Renderer.Scene, View, Renderer.ViewFamily,
						*RasterResults, OutputTexture, Depth, Depth);
				}
			}

			RenderDebugViewMode(GraphBuilder, Renderer.Views, QuadOverdraw, InstanceIds,
				FRenderTargetBinding(OutputTexture, ERenderTargetLoadAction::ELoad),
				FDepthStencilBinding(Depth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite));

			return { .Color = OutputTexture, .InstanceIds = InstanceIds };
		}

		FOffscreenPass MakeOffscreenPass(const FEndpointMode& EndpointMode, const FInstancedStruct& Parameters)
		{
			// Parameters of another type fail the requests when they're answered.
			return
			{
				.Mode = EndpointMode.Mode,
				.LODSource = EndpointMode.LODSource,
				.Parameters = GetEffectiveParameters(EndpointMode.Mode, GetParametersOfModeType(EndpointMode.Mode, Parameters)),
			};
		}

		/** The offscreen pass to draw for the view family's render, if any, see FindOffscreenPass. */
		FOffscreenPass ChooseOffscreenPass(const FSceneRenderer& Renderer)
		{
			// The view family's debug view mode takes the pass, with the parameters the view mode compositor requests it with.
			if (ShouldCompose(Renderer.ViewFamily))
			{
				return MakeOffscreenPass(*FindViewModeEndpointMode(Renderer.ViewFamily), Renderer.ViewFamily.GetViewModeParameters());
			}

			// The base pass draws the view family's other debug view modes with the mesh pass, which can't draw a second one.
			if (Renderer.ViewFamily.UseDebugViewPS())
			{
				return {};
			}

			// The requests are the view family's: a view with no request of its own still draws the pass when another view has one. The
			// mesh pass draws a single debug view mode, the first requested one all views support, with the parameters of its first request.
			const Requests::FBroker& Broker = Requests::FBroker::Get(Renderer.Views[0]);
			for (const FEndpointMode& EndpointMode : GetEndpointModes())
			{
				const Requests::FRequest* Request = Broker.FindRequestForEndpoint(EndpointMode.Endpoint);
				if (Request && IsSupportedByAllViews(Renderer.ViewFamily, EndpointMode.Mode))
				{
					return MakeOffscreenPass(EndpointMode, Request->Parameters);
				}
			}
			return {};
		}

		/**
		 * Offers the endpoint to the view. Returns the requests the offscreen pass draws, and fails the others: the mesh pass draws a single
		 * debug view mode.
		 */
		TConstArrayView<const Requests::FRequest*> OfferEndpoint(Requests::FBroker& Broker, const FViewInfo& View, const FSceneViewFamily& ViewFamily,
			const FEndpointMode& EndpointMode, const FOffscreenPass* OffscreenPass, bool bHasRayTracedOverlay)
		{
			const TConstArrayView<const Requests::FRequest*> Requests = Broker.Offer(View,
			{
				.EndpointName = EndpointMode.Endpoint,
				.ParametersType = GetDebugViewModeParametersType(EndpointMode.Mode),
				.PrimaryOutput = EndpointMode.Output,
				.Description = EndpointMode.Description,
			});
			if (Requests.IsEmpty())
			{
				return {};
			}

			if (bHasRayTracedOverlay)
			{
				FailRequests(Broker, Requests, LOCTEXT("NoBasePass", "Ray traced overlays don't draw the scene's meshes."));
			}
			else if (OffscreenPass && OffscreenPass->Mode == EndpointMode.Mode && OffscreenPass->LODSource == EndpointMode.LODSource)
			{
				return Requests;
			}
			else if (ViewFamily.UseDebugViewPS() && !ShouldCompose(ViewFamily))
			{
				FailRequests(Broker, Requests, LOCTEXT("OtherDebugViewMode", "The view's debug view mode replaces the base pass."));
			}
			else if (!IsSupported(View, EndpointMode.Mode))
			{
				FailRequests(Broker, Requests, LOCTEXT("Unsupported", "The debug view mode needs a platform with debug view mode shaders, and isn't drawn with mobile multi-view."));
			}
			else if (!OffscreenPass)
			{
				FailRequests(Broker, Requests, LOCTEXT("UnsupportedByOtherView", "The debug view mode isn't supported by another view of the render, and is drawn for all or none."));
			}
			else
			{
				FailRequests(Broker, Requests, LOCTEXT("OtherOffscreenDebugViewMode", "Another debug view mode is drawn for this render, and only one can be."));
			}
			return {};
		}
	}

	/** Holds the offscreen pass of a render. */
	class FDebugViewModeSceneExtension : public ISceneExtension
	{
		DECLARE_SCENE_EXTENSION(, FDebugViewModeSceneExtension);

	public:
		class FRenderer : public ISceneExtensionRenderer
		{
			DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FDebugViewModeSceneExtension);

		public:
			explicit FRenderer(FSceneRenderer& InSceneRenderer)
				: ISceneExtensionRenderer(InSceneRenderer)
				, SceneRenderer(InSceneRenderer)
			{
			}

			virtual void PreVisibilityTasks(FRDGBuilder& GraphBuilder) override
			{
				OffscreenPass = ChooseOffscreenPass(SceneRenderer);
			}

			virtual void PostRender(FRDGBuilder& GraphBuilder) override
			{
				RespondToShadowCastersRequests(GraphBuilder);
			}

			FOffscreenPass OffscreenPass;

			/** The shadow caster modes' offscreen pass, per view, drawn by RespondToEndpointRequests. Empty when not drawn. */
			TArray<ShadowCasters::FClassifyInputs, TInlineAllocator<1>> ShadowCastersViews;

			bool bHasRayTracedOverlay = false;

		private:
			/** The shadow casters are classified once the shadows are rendered. */
			void RespondToShadowCastersRequests(FRDGBuilder& GraphBuilder)
			{
				using namespace UE::Renderer::Requests;

				const FOffscreenPass* DrawnPass = OffscreenPass.Mode != DVSM_None ? &OffscreenPass : nullptr;
				for (const FEndpointMode& EndpointMode : GetEndpointModes())
				{
					if (!IsShadowCasters(EndpointMode.Mode))
					{
						continue;
					}

					for (int32 ViewIndex = 0; ViewIndex < SceneRenderer.Views.Num(); ++ViewIndex)
					{
						const FViewInfo& View = SceneRenderer.Views[ViewIndex];
						FBroker& Broker = FBroker::Get(View);

						const TConstArrayView<const FRequest*> Requests = OfferEndpoint(Broker, View, SceneRenderer.ViewFamily, EndpointMode, DrawnPass, bHasRayTracedOverlay);
						if (Requests.IsEmpty())
						{
							continue;
						}

						if (!ShadowCastersViews.IsValidIndex(ViewIndex))
						{
							FailRequests(Broker, Requests, LOCTEXT("NotDrawn", "The render didn't draw the scene's meshes."));
							continue;
						}

						RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
						RDG_EVENT_SCOPE(GraphBuilder, "%s", *EndpointMode.Endpoint.ToString());

						ShadowCasters::FClassifyInputs ClassifyInputs = ShadowCastersViews[ViewIndex];
						ClassifyInputs.VirtualShadowMap = ShadowCasters::GetVirtualShadowMapClassifier(SceneRenderer, ViewIndex, ClassifyInputs.bFarShadowCasters);
						const FScreenPassTexture Classified = ShadowCasters::AddClassifyPass(GraphBuilder, View, ClassifyInputs);

						RespondWithTexture(GraphBuilder, Broker, Requests, EndpointMode, OffscreenPass.Parameters, Classified, EResourceExportFlags::None);
					}
				}
			}

			FSceneRenderer& SceneRenderer;
		};

		using ISceneExtension::ISceneExtension;

		virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override
		{
			FSceneRenderer* SceneRenderer = InSceneRenderer.AsSceneRenderer();
			if (EngineShowFlags.HitProxies || !SceneRenderer || InSceneRenderer.Views.IsEmpty())
			{
				return nullptr;
			}

			return new FRenderer(*SceneRenderer);
		}
	};

	IMPLEMENT_SCENE_EXTENSION(FDebugViewModeSceneExtension);

	const FOffscreenPass* FindOffscreenPass(const FSceneViewFamily& ViewFamily)
	{
		if (!ViewFamily.HasSceneRenderer())
		{
			return nullptr;
		}

		const FSceneRendererBase* SceneRenderer = static_cast<const FSceneRendererBase*>(ViewFamily.GetSceneRenderer());
		const FDebugViewModeSceneExtension::FRenderer* ExtensionRenderer = SceneRenderer->GetSceneExtensionRendererPtr<FDebugViewModeSceneExtension::FRenderer>();
		// The pass draws the main view family's views only.
		return ExtensionRenderer && ExtensionRenderer->OffscreenPass.Mode != DVSM_None && IsMainViewFamily(ViewFamily) ? &ExtensionRenderer->OffscreenPass : nullptr;
	}

	bool IsBasePassReplacedByViewMode(const FSceneViewFamily& ViewFamily)
	{
		return ShouldCompose(ViewFamily);
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& Renderer, const FSceneTextures& SceneTextures,
		TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, bool bHasRayTracedOverlay)
	{
		using namespace UE::Renderer::Requests;

		FDebugViewModeSceneExtension::FRenderer* ExtensionRenderer = Renderer.GetSceneExtensionRendererPtr<FDebugViewModeSceneExtension::FRenderer>();
		if (!ExtensionRenderer)
		{
			return;
		}
		ExtensionRenderer->bHasRayTracedOverlay = bHasRayTracedOverlay;

		const FOffscreenPass* OffscreenPass = FindOffscreenPass(Renderer.ViewFamily);

		// The requests the pass draws, per view. The others fail.
		TArray<TConstArrayView<const FRequest*>, TInlineAllocator<2>> OffscreenRequests;
		OffscreenRequests.SetNum(Renderer.Views.Num());

		for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
		{
			const FViewInfo& View = Renderer.Views[ViewIndex];
			FBroker& Broker = FBroker::Get(View);

			for (const FEndpointMode& EndpointMode : GetEndpointModes())
			{
				// Offered after rendering, when they're answered.
				if (IsShadowCasters(EndpointMode.Mode))
				{
					continue;
				}

				const TConstArrayView<const FRequest*> Requests = OfferEndpoint(Broker, View, Renderer.ViewFamily, EndpointMode, OffscreenPass, bHasRayTracedOverlay);
				if (!Requests.IsEmpty())
				{
					OffscreenRequests[ViewIndex] = Requests;
				}
			}
		}

		// The pass is only chosen when its endpoint is requested, by a client or the view mode compositor.
		const FEndpointMode* OffscreenEndpointMode = OffscreenPass && !bHasRayTracedOverlay ? FindEndpointMode(OffscreenPass->Mode, OffscreenPass->LODSource) : nullptr;
		if (!OffscreenEndpointMode)
		{
			return;
		}

		const FRDGTextureRef Depth = AddDepthCopy(GraphBuilder, Renderer.Views, SceneTextures);
		const FOffscreenOutputs Outputs = AddOffscreenPasses(GraphBuilder, Renderer, SceneTextures, NaniteRasterResults, Depth, *OffscreenEndpointMode);

		// The deferred base pass is skipped for the view family's debug view mode, so the pass's depth stands in for the depth it writes,
		// e.g. of the opaque meshes a partial depth prepass leaves out. The mobile base pass is only skipped after a full depth prepass.
		if (IsBasePassReplacedByViewMode(Renderer.ViewFamily) && GetFeatureLevelShadingPath(Renderer.FeatureLevel) == EShadingPath::Deferred
			&& SceneTextures.Depth.Target->Desc.NumSamples == 1)
		{
			AddViewsDepthCopy(GraphBuilder, Renderer.Views, Depth, SceneTextures.Depth.Target, DepthCopy::EDepthCopyStencilMode::Keep);
		}

		if (IsShadowCasters(OffscreenEndpointMode->Mode))
		{
			ExtensionRenderer->ShadowCastersViews.SetNum(Renderer.Views.Num());
			for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
			{
				const FViewInfo& View = Renderer.Views[ViewIndex];
				ShadowCasters::FClassifyInputs& ClassifyInputs = ExtensionRenderer->ShadowCastersViews[ViewIndex];
				ClassifyInputs.Shading = FScreenPassTexture(Outputs.Color, View.ViewRect);
				ClassifyInputs.InstanceIds = Outputs.InstanceIds;
				ClassifyInputs.bFarShadowCasters = OffscreenEndpointMode->Mode == DVSM_FarShadowCasters;

				// Nanite geometry is classified from the visibility buffer.
				if (const Nanite::FRasterResults* RasterResults = FindNaniteRasterResults(NaniteRasterResults, View, ViewIndex))
				{
					ClassifyInputs.NaniteVisBuffer64 = RasterResults->VisBuffer64;
					ClassifyInputs.NaniteVisibleClustersSWHW = RasterResults->VisibleClustersSWHW;
					ClassifyInputs.NanitePageConstants = RasterResults->PageConstants;
				}
			}
			return;
		}

		for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
		{
			if (!OffscreenRequests[ViewIndex].IsEmpty())
			{
				const FViewInfo& View = Renderer.Views[ViewIndex];
				RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
				// Not copied: nothing writes the texture afterwards.
				RespondWithTexture(GraphBuilder, FBroker::Get(View), OffscreenRequests[ViewIndex], *OffscreenEndpointMode, OffscreenPass->Parameters,
					FScreenPassTexture(Outputs.Color, View.ViewRect), EResourceExportFlags::None);
			}
		}
	}

	void DisableViewModeWithoutCompositor(FSceneViewFamily& ViewFamily)
	{
		// Also when the views can't draw it, e.g. with mobile multi-view: nothing else visualizes it.
		if (!FindViewModeEndpointMode(ViewFamily)
			|| (ShouldCompose(ViewFamily) && UE::Renderer::ViewModes::FRenderTargetViewModeCompositor::ShouldCompose(ViewFamily)))
		{
			return;
		}

		DisableViewMode(ViewFamily);
	}
}

namespace UE::Renderer::DebugViewModes::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		class FDebugViewModeViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				if (!ShouldCompose(Renderer.ViewFamily))
				{
					return false;
				}

				EndpointMode = FindViewModeEndpointMode(Renderer.ViewFamily);

				// The offscreen pass draws with the view family's parameters, which the request must match.
				const FInstancedStruct Parameters = GetParametersOfModeType(EndpointMode->Mode, Renderer.ViewFamily.GetViewModeParameters());

				ViewRequests.SetNum(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					FViewRequests& Requested = ViewRequests[ViewIndex];
					Requested.DebugView = AddViewRequest(Renderer, ViewIndex, EndpointMode->Endpoint, 1.0f, Parameters);
					Requested.AuthoringOverlay = AddViewRequest(Renderer, ViewIndex, PostProcess::Endpoints::AuthoringOverlay);
				}
				return true;
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override
			{
				if (!ViewRequests.IsValidIndex(ViewIndex))
				{
					return;
				}

				const FViewRequests& Requested = ViewRequests[ViewIndex];
				const FScreenPassTexture DebugView = GetTexture(GetResponse(Renderer, Requested.DebugView));
				if (!DebugView.IsValid())
				{
					return;
				}

				RDG_EVENT_SCOPE(GraphBuilder, "DebugViewModeVisualization");

				const FViewInfo& View = Renderer.Views[ViewIndex];
				const FScreenPassTexture AuthoringOverlay = GetTexture(GetResponse(Renderer, Requested.AuthoringOverlay));

				if (IsComplexity(*EndpointMode))
				{
					ComposeComplexity(GraphBuilder, View, DebugView, AuthoringOverlay, Output, OutputEncoding);
				}
				else
				{
					ComposeColor(GraphBuilder, Renderer, ViewIndex, DebugView, AuthoringOverlay, Output, OutputEncoding);
				}
			}

		private:
			void ComposeComplexity(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Complexity, const FScreenPassTexture& AuthoringOverlay,
				const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const
			{
				// Colorized at the output resolution, so the legend is drawn at its size.
				const FIntPoint ColorizedSize = Output.ViewRect.Size();
				const FRDGTextureDesc ColorizedDesc = FRDGTextureDesc::Create2D(ColorizedSize, PF_B8G8R8A8, FClearValueBinding::None,
					TexCreate_ShaderResource | TexCreate_RenderTargetable);
				FRDGTextureRef Colorized = GraphBuilder.CreateTexture(ColorizedDesc, TEXT("MetaPass.ComplexityVisualization"));

				// It shows the part of the view that is presented, so the legend isn't cropped or scaled with the view.
				const FBox2f CropUVRect = GetViewCropUVRect(View);
				const FVector2f ComplexitySize(Complexity.ViewRect.Size());
				FScreenPassTexture CroppedComplexity = Complexity;
				CroppedComplexity.ViewRect = FIntRect(
					Complexity.ViewRect.Min + FIntPoint(FMath::RoundToInt(CropUVRect.Min.X * ComplexitySize.X), FMath::RoundToInt(CropUVRect.Min.Y * ComplexitySize.Y)),
					Complexity.ViewRect.Min + FIntPoint(FMath::RoundToInt(CropUVRect.Max.X * ComplexitySize.X), FMath::RoundToInt(CropUVRect.Max.Y * ComplexitySize.Y)));

				FColorizeComplexityInputs PassInputs;
				PassInputs.OverrideOutput = FScreenPassRenderTarget(Colorized, FIntRect(FIntPoint::ZeroValue, ColorizedSize), ERenderTargetLoadAction::ENoAction);
				PassInputs.SceneColor = CroppedComplexity;
				// The quad overhead is already in the complexity.
				SetupDebugViewModeComplexityInputs(PassInputs, EndpointMode->Mode, /*QuadOverdrawTexture=*/nullptr);
				AddColorizeComplexityPass(GraphBuilder, View, PassInputs);

				const FViewLayer Layers[] =
				{
					// The colors are display-referred, as they were drawn into the view family's target.
					{ .Texture = FScreenPassTexture(Colorized), .Flags = EDisplayCompositeFlags::SRGB, .bCroppedToOutput = true },
					{ .Texture = AuthoringOverlay },
				};
				AddViewLayersPass(GraphBuilder, View, FScreenPassTexture(), false, Layers, Output, OutputEncoding);
			}

			void ComposeColor(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassTexture& Color,
				const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const
			{
				const FViewInfo& View = Renderer.Views[ViewIndex];

				const FViewLayer Layers[] =
				{
					// Opaque: the alpha is the materials' opacity, not coverage.
					{ .Texture = Color, .Flags = EDisplayCompositeFlags::Opaque },
					{ .Texture = AuthoringOverlay },
				};
				AddViewLayersPass(GraphBuilder, View, FScreenPassTexture(), false, Layers, Output, OutputEncoding);

				if (EndpointMode->Mode == DVSM_LODColoration || EndpointMode->Mode == DVSM_StreamingDeficit)
				{
					AddLODColorationLegendPass(GraphBuilder, View, Output, EndpointMode->LODSource);
				}
				else if (IsShadowCasters(EndpointMode->Mode))
				{
					const bool bFarShadowCasters = EndpointMode->Mode == DVSM_FarShadowCasters;
					const bool bVirtualShadowMapClassifier = ShadowCasters::GetVirtualShadowMapClassifier(Renderer, ViewIndex, bFarShadowCasters) != nullptr;
					ShadowCasters::AddLegendPass(GraphBuilder, View, Output, bFarShadowCasters, bVirtualShadowMapClassifier);
				}
				else
				{
					AddStreamingAccuracyLegendPass(GraphBuilder, View, Output, EndpointMode->Mode);
				}
			}

			struct FViewRequests
			{
				TSharedPtr<const Requests::FRequest> DebugView;
				TSharedPtr<const Requests::FRequest> AuthoringOverlay;
			};

			const FEndpointMode* EndpointMode = nullptr;

			/** Per view. */
			TArray<FViewRequests, TInlineAllocator<1>> ViewRequests;
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FDebugViewModeViewModeCompositor>();
	}
}

#undef LOCTEXT_NAMESPACE

#else // UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES

namespace UE::Renderer::DebugViewModes
{
	const FOffscreenPass* FindOffscreenPass(const FSceneViewFamily& ViewFamily)
	{
		return nullptr;
	}

	bool IsBasePassReplacedByViewMode(const FSceneViewFamily& ViewFamily)
	{
		return false;
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& Renderer, const FSceneTextures& SceneTextures,
		TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, bool bHasRayTracedOverlay)
	{
	}

	void DisableViewModeWithoutCompositor(FSceneViewFamily& ViewFamily)
	{
		// Without the compositor nothing draws these debug view modes, and the base pass can't: it has no quad overdraw texture.
		// The skin cache and sampled textures modes still draw in the base pass and post-processing.
		const EDebugViewShaderMode Mode = ViewFamily.GetDebugViewShaderMode();
		if (Mode != DVSM_None && Mode != DVSM_VisualizeGPUSkinCache && Mode != DVSM_SampledTextures)
		{
			DisableViewMode(ViewFamily);
		}
	}
}

namespace UE::Renderer::DebugViewModes::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES
