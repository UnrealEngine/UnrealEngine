// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugViewModeVisualization.h"
#include "ShowFlags/ViewModeShowFlags.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/EditorShowFlags.h"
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
			ShowFlags.AsMutable<FViewModeShowFlags>().SetShaderComplexity(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetQuadOverdraw(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetShaderComplexityWithQuadOverdraw(false);
			ShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeLWCComplexity(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetPrimitiveDistanceAccuracy(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetMeshUVDensityAccuracy(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetMaterialTextureScaleAccuracy(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetRequiredTextureResolution(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetLODColoration(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetHLODColoration(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetStreamingTextureDeficit(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetStreamingTextureResidency(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetStreamingMeshLODDeficit(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetStreamingMeshLODResidency(false);
			ShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeShadowCasters(false);
			ShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeFarShadowCasters(false);
			ShowFlags.AsMutable<FViewModeShowFlags>().SetSampledTextures(false);
			ViewFamily.SetDebugViewShaderMode(DVSM_None);
		}
	}
}

#if UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES

#include "Algo/AllOf.h"
#include "ComplexityVisualization.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DebugViewModeVisualizationInternal.h"
#include "DepthCopy.h"
#include "LODColorationVisualization.h"
#include "Nanite/Nanite.h"
#include "PostProcess/PostProcessEndpoints.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SampledTexturesVisualization.h"
#include "SceneExtensions.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ShadowCastersVisualization.h"
#include "StreamingAccuracyVisualization.h"

#define LOCTEXT_NAMESPACE "DebugViewModeVisualization"

namespace UE::Renderer::DebugViewModes::Private
{
	namespace
	{
		const FEndpointMode* FindEndpointMode(EDebugViewShaderMode Mode, EDebugViewLODSource LODSource)
		{
			return GetEndpointModes().FindByPredicate([Mode, LODSource](const FEndpointMode& EndpointMode)
			{
				return EndpointMode.Mode == Mode && EndpointMode.LODSource == LODSource;
			});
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

		/** Draws the DebugViewMode mesh pass and Nanite's debug view into new textures. */
		FDebugViewPassOutputs AddDebugViewPasses(FRDGBuilder& GraphBuilder, FSceneRenderer& Renderer, const FSceneTextures& SceneTextures,
			TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, FRDGTextureRef Depth, const FEndpointMode& EndpointMode, const FInstancedStruct& Parameters)
		{
			RDG_EVENT_SCOPE(GraphBuilder, "%s", *EndpointMode.Endpoint.ToString());

			const FRDGTextureDesc& DepthDesc = SceneTextures.Depth.Target->Desc;
			const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(DepthDesc.Extent, PF_FloatRGBA, FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable);

			FDebugViewPassOutputs Outputs;
			Outputs.Color = GraphBuilder.CreateTexture(OutputDesc, EndpointMode.Group == EModeGroup::Complexity ? TEXT("MetaPass.Complexity") : TEXT("MetaPass.Color"));
			AddClearRenderTargetPass(GraphBuilder, Outputs.Color);

			switch (EndpointMode.Group)
			{
			case EModeGroup::Complexity:
				Complexity::AddPassOutputs(GraphBuilder, DepthDesc.Extent, EndpointMode.Mode, Outputs);
				break;
			case EModeGroup::SampledTextures:
				SampledTextures::AddPassOutputs(GraphBuilder, Renderer.Views, Parameters, Outputs);
				break;
			case EModeGroup::ShadowCasters:
				ShadowCasters::AddPassOutputs(GraphBuilder, DepthDesc.Extent, Outputs);
				break;
			default:
				break;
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
						*RasterResults, Outputs.Color, Depth, Depth);
				}
			}

			RenderDebugViewMode(GraphBuilder, Renderer.Views, Outputs.QuadOverdraw, Outputs.InstanceIds,
				FRenderTargetBinding(Outputs.Color, ERenderTargetLoadAction::ELoad),
				FDepthStencilBinding(Depth, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite),
				Outputs.SampledTexturesPicks);

			return Outputs;
		}

		FDebugViewPass MakeDebugViewPass(const FEndpointMode& EndpointMode, const FInstancedStruct& Parameters)
		{
			// Parameters of another type fail the requests when they're answered.
			return
			{
				.Mode = EndpointMode.Mode,
				.LODSource = EndpointMode.LODSource,
				.Parameters = GetEffectiveParameters(EndpointMode.Mode, GetParametersOfModeType(EndpointMode.Mode, Parameters)),
			};
		}

		/** The debug view pass to draw for the view family's render, if any, see FindDebugViewPass. */
		FDebugViewPass ChooseDebugViewPass(const FSceneRenderer& Renderer)
		{
			// The view family's debug view mode takes the pass, with the parameters the view mode compositor requests it with.
			if (ShouldCompose(Renderer.ViewFamily))
			{
				return MakeDebugViewPass(*FindViewModeEndpointMode(Renderer.ViewFamily), Renderer.ViewFamily.GetViewModeParameters());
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
					return MakeDebugViewPass(EndpointMode, Request->Parameters);
				}
			}
			return {};
		}
	}

	TConstArrayView<FEndpointMode> GetEndpointModes()
	{
		static const TArray<FEndpointMode> EndpointModes = []()
		{
			TArray<FEndpointMode> Modes;
			auto AddGroup = [&Modes](TConstArrayView<FEndpointMode> GroupModes, EModeGroup Group)
			{
				for (const FEndpointMode& GroupMode : GroupModes)
				{
					Modes.Add_GetRef(GroupMode).Group = Group;
				}
			};

			AddGroup(Complexity::GetEndpointModes(), EModeGroup::Complexity);
			AddGroup(StreamingAccuracy::GetEndpointModes(), EModeGroup::StreamingAccuracy);
			AddGroup(LODColoration::GetEndpointModes(), EModeGroup::LODColoration);
			AddGroup(SampledTextures::GetEndpointModes(), EModeGroup::SampledTextures);
			AddGroup(ShadowCasters::GetEndpointModes(), EModeGroup::ShadowCasters);
			return Modes;
		}();
		return EndpointModes;
	}

	const Nanite::FRasterResults* FindNaniteRasterResults(TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, const FViewInfo& View, int32 ViewIndex)
	{
		const int32 ResultsIndex = Nanite::ShouldDrawSceneViewsInOneNanitePass(View) ? View.PrimaryViewIndex : ViewIndex;
		if (!NaniteRasterResults.IsValidIndex(ResultsIndex) || !NaniteRasterResults[ResultsIndex].VisibleClustersSWHW)
		{
			return nullptr;
		}
		return &NaniteRasterResults[ResultsIndex];
	}

	TConstArrayView<const Requests::FRequest*> OfferEndpoint(Requests::FBroker& Broker, const FViewInfo& View, const FSceneViewFamily& ViewFamily,
		const FEndpointMode& EndpointMode, const FDebugViewPass* DebugViewPass, bool bHasRayTracedOverlay)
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
		else if (DebugViewPass && DebugViewPass->Mode == EndpointMode.Mode && DebugViewPass->LODSource == EndpointMode.LODSource)
		{
			return Requests;
		}
		else if (ViewFamily.UseDebugViewPS() && !ShouldCompose(ViewFamily))
		{
			FailRequests(Broker, Requests, LOCTEXT("DebugViewModeReplacesBasePass", "The view's debug view mode replaces the base pass."));
		}
		else if (!IsSupported(View, EndpointMode.Mode))
		{
			FailRequests(Broker, Requests, LOCTEXT("Unsupported", "The debug view mode needs a platform with debug view mode shaders, and isn't drawn with mobile multi-view."));
		}
		else if (!DebugViewPass)
		{
			FailRequests(Broker, Requests, LOCTEXT("UnsupportedByOtherView", "The debug view mode isn't supported by another view of the render, and is drawn for all or none."));
		}
		else
		{
			FailRequests(Broker, Requests, LOCTEXT("OtherDebugViewMode", "Another debug view mode is drawn for this render, and only one can be."));
		}
		return {};
	}

	void FailRequests(Requests::FBroker& Broker, TConstArrayView<const Requests::FRequest*> Requests, const FText& Reason)
	{
		for (const Requests::FRequest* Request : Requests)
		{
			Broker.Fail(*Request, Requests::EResultCode::Unavailable, Reason);
		}
	}

	void RespondToDrawnRequests(FRDGBuilder& GraphBuilder, Requests::FBroker& Broker, TConstArrayView<const Requests::FRequest*> Requests,
		const FEndpointMode& EndpointMode, const FInstancedStruct& DrawnParameters, const Requests::FResponseBuilder& Response)
	{
		for (const Requests::FRequest* Request : Requests)
		{
			if (GetEffectiveParameters(EndpointMode.Mode, Request->Parameters) != DrawnParameters)
			{
				Broker.Fail(*Request, Requests::EResultCode::Unavailable,
					LOCTEXT("OtherParameters", "The debug view mode is drawn with other parameters for this render, and only one set can be."));
				continue;
			}

			Broker.Respond(GraphBuilder, *Request, Requests::FResponseBuilder(Response));
		}
	}

	void AddColorLayersPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Color, const FScreenPassTexture& AuthoringOverlay,
		const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding)
	{
		using namespace UE::Renderer::ViewModes;

		const FViewLayer Layers[] =
		{
			// Opaque: the alpha is the materials' opacity, not coverage.
			{ .Texture = Color, .Flags = EDisplayCompositeFlags::Opaque },
			{ .Texture = AuthoringOverlay },
		};
		AddViewLayersPass(GraphBuilder, View, FScreenPassTexture(), false, Layers, Output, OutputEncoding);
	}
}

namespace UE::Renderer::DebugViewModes
{
	/** Holds the debug view pass of a render. */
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
				DebugViewPass = Private::ChooseDebugViewPass(SceneRenderer);
			}

			virtual void PostRender(FRDGBuilder& GraphBuilder) override
			{
				const FDebugViewPass* DrawnPass = DebugViewPass.Mode != DVSM_None ? &DebugViewPass : nullptr;
				ShadowCasters::RespondToEndpointRequests(GraphBuilder, SceneRenderer, DrawnPass, ShadowCastersClassifyInputs, bHasRayTracedOverlay);
			}

			FDebugViewPass DebugViewPass;

			/** The shadow caster modes' pass outputs, per view, drawn by RespondToEndpointRequests. Empty when not drawn. */
			TArray<ShadowCasters::FClassifyInputs, TInlineAllocator<1>> ShadowCastersClassifyInputs;

			SampledTextures::FMaterialRegistry SampledTexturesMaterials;

			bool bHasRayTracedOverlay = false;

		private:
			FSceneRenderer& SceneRenderer;
		};

		using ISceneExtension::ISceneExtension;

		virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override
		{
			FSceneRenderer* SceneRenderer = InSceneRenderer.AsSceneRenderer();
			if (EngineShowFlags.As<FEditorShowFlags>().HitProxies || !SceneRenderer || InSceneRenderer.Views.IsEmpty())
			{
				return nullptr;
			}

			return new FRenderer(*SceneRenderer);
		}
	};

	IMPLEMENT_SCENE_EXTENSION(FDebugViewModeSceneExtension);

	const FDebugViewPass* FindDebugViewPass(const FSceneViewFamily& ViewFamily)
	{
		if (!ViewFamily.HasSceneRenderer())
		{
			return nullptr;
		}

		const FSceneRendererBase* SceneRenderer = static_cast<const FSceneRendererBase*>(ViewFamily.GetSceneRenderer());
		const FDebugViewModeSceneExtension::FRenderer* ExtensionRenderer = SceneRenderer->GetSceneExtensionRendererPtr<FDebugViewModeSceneExtension::FRenderer>();
		// The pass draws the main view family's views only.
		return ExtensionRenderer && ExtensionRenderer->DebugViewPass.Mode != DVSM_None && Private::IsMainViewFamily(ViewFamily) ? &ExtensionRenderer->DebugViewPass : nullptr;
	}

	SampledTextures::FMaterialRegistry* SampledTextures::FindMaterialRegistry(const FSceneViewFamily& ViewFamily)
	{
		const FDebugViewPass* DebugViewPass = FindDebugViewPass(ViewFamily);
		if (!DebugViewPass || DebugViewPass->Mode != DVSM_SampledTextures)
		{
			return nullptr;
		}

		FSceneRendererBase* SceneRenderer = static_cast<FSceneRendererBase*>(ViewFamily.GetSceneRenderer());
		return &SceneRenderer->GetSceneExtensionRendererPtr<FDebugViewModeSceneExtension::FRenderer>()->SampledTexturesMaterials;
	}

	bool IsBasePassReplacedByViewMode(const FSceneViewFamily& ViewFamily)
	{
		return Private::ShouldCompose(ViewFamily);
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& Renderer, const FSceneTextures& SceneTextures,
		TConstArrayView<Nanite::FRasterResults> NaniteRasterResults, bool bHasRayTracedOverlay)
	{
		using namespace UE::Renderer::Requests;
		using namespace Private;

		FDebugViewModeSceneExtension::FRenderer* ExtensionRenderer = Renderer.GetSceneExtensionRendererPtr<FDebugViewModeSceneExtension::FRenderer>();
		if (!ExtensionRenderer)
		{
			return;
		}
		ExtensionRenderer->bHasRayTracedOverlay = bHasRayTracedOverlay;

		const FDebugViewPass* DebugViewPass = FindDebugViewPass(Renderer.ViewFamily);

		// The requests the pass draws, per view. The others fail.
		TArray<TConstArrayView<const FRequest*>, TInlineAllocator<2>> DrawnRequests;
		DrawnRequests.SetNum(Renderer.Views.Num());

		for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
		{
			const FViewInfo& View = Renderer.Views[ViewIndex];
			FBroker& Broker = FBroker::Get(View);

			for (const FEndpointMode& EndpointMode : GetEndpointModes())
			{
				// Offered after rendering, when they're answered.
				if (EndpointMode.Group == EModeGroup::ShadowCasters)
				{
					continue;
				}

				const TConstArrayView<const FRequest*> Requests = OfferEndpoint(Broker, View, Renderer.ViewFamily, EndpointMode, DebugViewPass, bHasRayTracedOverlay);
				if (!Requests.IsEmpty())
				{
					DrawnRequests[ViewIndex] = Requests;
				}
			}
		}

		// The pass is only chosen when its endpoint is requested, by a client or the view mode compositor.
		const FEndpointMode* DrawnEndpointMode = DebugViewPass && !bHasRayTracedOverlay ? FindEndpointMode(DebugViewPass->Mode, DebugViewPass->LODSource) : nullptr;
		if (!DrawnEndpointMode)
		{
			return;
		}

		const FRDGTextureRef Depth = AddDepthCopy(GraphBuilder, Renderer.Views, SceneTextures);
		const FDebugViewPassOutputs Outputs = AddDebugViewPasses(GraphBuilder, Renderer, SceneTextures, NaniteRasterResults, Depth, *DrawnEndpointMode, DebugViewPass->Parameters);

		// The deferred base pass is skipped for the view family's debug view mode, so the pass's depth stands in for the depth it writes,
		// e.g. of the opaque meshes a partial depth prepass leaves out. The mobile base pass is only skipped after a full depth prepass.
		if (IsBasePassReplacedByViewMode(Renderer.ViewFamily) && GetFeatureLevelShadingPath(Renderer.FeatureLevel) == EShadingPath::Deferred
			&& SceneTextures.Depth.Target->Desc.NumSamples == 1)
		{
			AddViewsDepthCopy(GraphBuilder, Renderer.Views, Depth, SceneTextures.Depth.Target, DepthCopy::EDepthCopyStencilMode::Keep);
		}

		if (DrawnEndpointMode->Group == EModeGroup::ShadowCasters)
		{
			ExtensionRenderer->ShadowCastersClassifyInputs = ShadowCasters::GetClassifyInputs(Renderer, Outputs, DrawnEndpointMode->Mode, NaniteRasterResults);
			return;
		}

		if (DrawnEndpointMode->Group == EModeGroup::SampledTextures)
		{
			// The response data snapshots the materials the passes' mesh processors register, which may still run in setup tasks
			for (FViewInfo& View : Renderer.Views)
			{
				if (FParallelMeshDrawCommandPass* Pass = View.ParallelMeshDrawCommandPasses[EMeshPass::DebugViewMode])
				{
					Pass->WaitForSetupTask();
				}
			}
		}

		for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
		{
			if (!DrawnRequests[ViewIndex].IsEmpty())
			{
				const FViewInfo& View = Renderer.Views[ViewIndex];
				RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);

				// Instanced stereo draws this view's meshes in the primary view's pass, which only picks in the primary view
				if (DrawnEndpointMode->Group == EModeGroup::SampledTextures && !View.ShouldRenderView())
				{
					FailRequests(FBroker::Get(View), DrawnRequests[ViewIndex],
						LOCTEXT("SampledTexturesSecondaryView", "The sampled textures pick isn't supported for the secondary view of instanced stereo."));
					continue;
				}

				// Not copied: nothing writes the resources afterwards.
				FResponseBuilder Response;
				Response.Textures.Add({ .Name = DrawnEndpointMode->Output, .Texture = FScreenPassTexture(Outputs.Color, View.ViewRect), .Flags = EResourceExportFlags::None });
				if (DrawnEndpointMode->Group == EModeGroup::SampledTextures)
				{
					SampledTextures::AddResponseOutputs(Response, View, Outputs.SampledTexturesPicks[ViewIndex], ExtensionRenderer->SampledTexturesMaterials);
				}
				RespondToDrawnRequests(GraphBuilder, FBroker::Get(View), DrawnRequests[ViewIndex], *DrawnEndpointMode, DebugViewPass->Parameters, Response);
			}
		}
	}

	void DisableViewModeWithoutCompositor(FSceneViewFamily& ViewFamily)
	{
		// Also when the views can't draw it, e.g. with mobile multi-view: nothing else visualizes it.
		if (!Private::FindViewModeEndpointMode(ViewFamily)
			|| (Private::ShouldCompose(ViewFamily) && UE::Renderer::ViewModes::FRenderTargetViewModeCompositor::ShouldCompose(ViewFamily)))
		{
			return;
		}

		DisableViewMode(ViewFamily);
	}
}

namespace UE::Renderer::DebugViewModes::ViewModes
{
	using namespace UE::Renderer::ViewModes;
	using namespace UE::Renderer::DebugViewModes::Private;

	namespace
	{
		class FDebugViewModeViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				if (!Private::ShouldCompose(Renderer.ViewFamily))
				{
					return false;
				}

				EndpointMode = Private::FindViewModeEndpointMode(Renderer.ViewFamily);

				// The debug view pass draws with the view family's parameters, which the request must match.
				const FInstancedStruct Parameters = Private::GetParametersOfModeType(EndpointMode->Mode, Renderer.ViewFamily.GetViewModeParameters());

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

				const FScreenPassTexture AuthoringOverlay = GetTexture(GetResponse(Renderer, Requested.AuthoringOverlay));

				switch (EndpointMode->Group)
				{
				case EModeGroup::Complexity:
					Complexity::Compose(GraphBuilder, Renderer, ViewIndex, *EndpointMode, DebugView, AuthoringOverlay, Output, OutputEncoding);
					break;
				case EModeGroup::StreamingAccuracy:
					StreamingAccuracy::Compose(GraphBuilder, Renderer, ViewIndex, *EndpointMode, DebugView, AuthoringOverlay, Output, OutputEncoding);
					break;
				case EModeGroup::LODColoration:
					LODColoration::Compose(GraphBuilder, Renderer, ViewIndex, *EndpointMode, DebugView, AuthoringOverlay, Output, OutputEncoding);
					break;
				case EModeGroup::SampledTextures:
					SampledTextures::Compose(GraphBuilder, Renderer, ViewIndex, *EndpointMode, DebugView, AuthoringOverlay, Output, OutputEncoding);
					break;
				case EModeGroup::ShadowCasters:
					ShadowCasters::Compose(GraphBuilder, Renderer, ViewIndex, *EndpointMode, DebugView, AuthoringOverlay, Output, OutputEncoding);
					break;
				}
			}

		private:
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
	const FDebugViewPass* FindDebugViewPass(const FSceneViewFamily& ViewFamily)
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
		// The skin cache mode still draws in the base pass.
		const EDebugViewShaderMode Mode = ViewFamily.GetDebugViewShaderMode();
		if (Mode != DVSM_None && Mode != DVSM_VisualizeGPUSkinCache)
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
