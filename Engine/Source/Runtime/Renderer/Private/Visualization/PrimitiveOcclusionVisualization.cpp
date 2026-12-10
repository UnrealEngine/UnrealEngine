// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrimitiveOcclusionVisualization.h"
#include "ShowFlags/EditorShowFlags.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION

#include "ElementDrawer.h"
#include "Engine/Level.h"
#include "PrimitiveDrawingUtils.h"
#include "RenderBroker.h"
#include "RenderGraphBuilder.h"
#include "SceneExtensions.h"
#include "SceneOcclusion.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneViewState.h"
#include "ScreenPass.h"

static int32 GVisualizeOccludedPrimitives = 0;
static FAutoConsoleVariableRef CVarVisualizeOccludedPrimitives(
	TEXT("r.VisualizeOccludedPrimitives"),
	GVisualizeOccludedPrimitives,
	TEXT("Draw boxes for all occluded primitives.\n")
	TEXT(" 0: Do not draw bounding boxes for occluded primitives (default).\n")
	TEXT(" 1: Draw the primitive bounding boxes for all occluded primitives.\n")
	TEXT(" 2: Draw the primitive bounding boxes for all occluded primitives after expansion. See r.Expand*BBoxes* for expansion.\n"),
	ECVF_RenderThreadSafe | ECVF_Cheat
);

static int32 GVisualizePrimitiveBBoxes = 0;
static FAutoConsoleVariableRef CVarVisualizePrimitiveBBoxes(
	TEXT("r.VisualizePrimitiveBBoxes"),
	GVisualizePrimitiveBBoxes,
	TEXT("Draw boxes for all primitives.\n")
	TEXT(" 0: Do not draw bounding boxes for all primitives (default).\n")
	TEXT(" 1: Draw bounding boxes only after expansion. See r.Expand*BBoxes for expansion.\n")
	TEXT(" 2: Draw bounding boxes for both before expansion and after expansion."),
	ECVF_RenderThreadSafe | ECVF_Cheat
);

static int32 GShowPrecomputedVisibilityCells = 0;
static FAutoConsoleVariableRef CVarShowPrecomputedVisibilityCells(
	TEXT("r.ShowPrecomputedVisibilityCells"),
	GShowPrecomputedVisibilityCells,
	TEXT("If not zero, draw all precomputed visibility cells."),
	ECVF_RenderThreadSafe
);

static int32 GShowRelevantPrecomputedVisibilityCells = 0;
static FAutoConsoleVariableRef CVarShowRelevantPrecomputedVisibilityCells(
	TEXT("r.ShowRelevantPrecomputedVisibilityCells"),
	GShowRelevantPrecomputedVisibilityCells,
	TEXT("If not zero, draw relevant precomputed visibility cells only."),
	ECVF_RenderThreadSafe
);

namespace UE::Renderer::PrimitiveOcclusion
{
	namespace
	{
		bool IsBoundsViewModeEnabled()
		{
			return GVisualizeOccludedPrimitives != 0 || GVisualizePrimitiveBBoxes != 0;
		}

		bool IsPrecomputedVisibilityCellsViewModeEnabled(const FEngineShowFlags& EngineShowFlags)
		{
			return EngineShowFlags.As<FPrecomputedVisibilityShowFlags>().Cells || GShowPrecomputedVisibilityCells != 0 || GShowRelevantPrecomputedVisibilityCells != 0;
		}

		FOcclusionBoundsParameters GetViewModeBoundsParameters()
		{
			return FOcclusionBoundsParameters
			{
				.Occluded = GVisualizeOccludedPrimitives == 2 ? EOcclusionBoundsOccluded::Expanded
					: GVisualizeOccludedPrimitives != 0 ? EOcclusionBoundsOccluded::Unexpanded
					: EOcclusionBoundsOccluded::None,
				.Queried = GVisualizePrimitiveBBoxes == 2 ? EOcclusionBoundsQueried::UnexpandedAndExpanded
					: GVisualizePrimitiveBBoxes != 0 ? EOcclusionBoundsQueried::Expanded
					: EOcclusionBoundsQueried::None,
			};
		}

		FPrecomputedVisibilityCellsParameters GetViewModeCellsParameters()
		{
			return FPrecomputedVisibilityCellsParameters{ .bRelevantOnly = GShowRelevantPrecomputedVisibilityCells != 0 };
		}

		/** The record kinds DrawBounds draws for Parameters, as bits indexed by EBoundsRecordKind. */
		uint8 GetDrawnRecordKinds(const FOcclusionBoundsParameters& Parameters)
		{
			auto Bit = [](EBoundsRecordKind Kind)
			{
				return uint8(1u << uint8(Kind));
			};

			uint8 Kinds = 0;
			if (Parameters.Occluded == EOcclusionBoundsOccluded::Unexpanded)
			{
				Kinds |= Bit(EBoundsRecordKind::Occluded);
			}
			if (Parameters.Occluded == EOcclusionBoundsOccluded::Expanded)
			{
				Kinds |= Bit(EBoundsRecordKind::OccludedExpanded);
			}
			if (Parameters.Occluded != EOcclusionBoundsOccluded::None)
			{
				Kinds |= Bit(EBoundsRecordKind::PrecomputedOccluded);
			}
			if (Parameters.Queried == EOcclusionBoundsQueried::UnexpandedAndExpanded)
			{
				Kinds |= Bit(EBoundsRecordKind::QueriedUnexpanded);
			}
			if (Parameters.Queried != EOcclusionBoundsQueried::None)
			{
				Kinds |= Bit(EBoundsRecordKind::QueriedExpanded);
			}
			return Kinds;
		}

		/** Draws the bounds Parameters selects from the records, and returns how many it drew. Keep in sync with GetDrawnRecordKinds. */
		int32 DrawBounds(FPrimitiveDrawInterface& PDI, TConstArrayView<FBoundsRecord> Records, const FOcclusionBoundsParameters& Parameters)
		{
			const FColor OccludedColor(50, 255, 50);
			const FColor QueriedUnexpandedColor(0, 155, 0);
			const FColor QueriedExpandedColor(155, 0, 0);
			const FColor PrecomputedOccludedColor(100, 50, 50);

			int32 BoxCount = 0;
			auto DrawBox = [&PDI, &BoxCount](const FBox& Box, const FColor& Color)
			{
				DrawWireBox(&PDI, Box, Color, SDPG_Foreground);
				++BoxCount;
			};

			for (const FBoundsRecord& Record : Records)
			{
				switch (Record.Kind)
				{
				case EBoundsRecordKind::Occluded:
					if (Parameters.Occluded == EOcclusionBoundsOccluded::Unexpanded)
					{
						DrawBox(Record.Box, OccludedColor);
					}
					break;

				case EBoundsRecordKind::QueriedUnexpanded:
					// Occluded unexpanded bounds are already drawn as occluded.
					if (Parameters.Queried == EOcclusionBoundsQueried::UnexpandedAndExpanded
						&& !(Parameters.Occluded == EOcclusionBoundsOccluded::Unexpanded && Record.bOccluded))
					{
						DrawBox(Record.Box, QueriedUnexpandedColor);
					}
					break;

				case EBoundsRecordKind::OccludedExpanded:
					if (Parameters.Occluded == EOcclusionBoundsOccluded::Expanded)
					{
						DrawBox(Record.Box, OccludedColor);
					}
					break;

				case EBoundsRecordKind::QueriedExpanded:
					// Occluded expanded bounds are already drawn as occluded.
					if (Parameters.Queried != EOcclusionBoundsQueried::None
						&& !(Parameters.Occluded == EOcclusionBoundsOccluded::Expanded && Record.bOccluded))
					{
						DrawBox(Record.Box, QueriedExpandedColor);
					}
					break;

				case EBoundsRecordKind::PrecomputedOccluded:
					if (Parameters.Occluded != EOcclusionBoundsOccluded::None)
					{
						DrawBox(Record.Box, PrecomputedOccludedColor);
					}
					break;
				}
			}
			return BoxCount;
		}

		/** Draws the cells Parameters selects, and fills in the response data. */
		FPrecomputedVisibilityCellsResponseData DrawPrecomputedVisibilityCells(FPrimitiveDrawInterface& PDI, const FPrecomputedVisibilityHandler& Handler, const FViewInfo& View,
			const FPrecomputedVisibilityCellsParameters& Parameters)
		{
			const FColor CellColor(50, 50, 255);
			const FColor ViewCellColor(50, 255, 50);

			FPrecomputedVisibilityCellsResponseData Data;
			const FVector ViewOrigin = GetPrecomputedVisibilityOrigin(View);
			FSceneViewState::VisitPrecomputedVisibilityCells(Handler, ViewOrigin, Parameters.bRelevantOnly, [&](const FBox& CellBounds, bool bInViewBucket)
			{
				const bool bViewCell = bInViewBucket && CellBounds.IsInside(ViewOrigin);
				Data.bViewInCell |= bViewCell;

				if (bViewCell)
				{
					DrawWireBox(&PDI, CellBounds, ViewCellColor, SDPG_Foreground);
					++Data.CellCount;
				}
				else if (Parameters.bRelevantOnly || View.GetCullingFrustum().IntersectBox(CellBounds.GetCenter(), CellBounds.GetExtent()))
				{
					DrawWireBox(&PDI, CellBounds, CellColor, SDPG_World);
					++Data.CellCount;
				}
			});
			return Data;
		}
	}

	class FPrimitiveOcclusionVisualizationExtension : public ISceneExtension
	{
		DECLARE_SCENE_EXTENSION(, FPrimitiveOcclusionVisualizationExtension);

	public:
		/** Records the bounds the occlusion culling works with when PrimitiveOcclusion.Bounds may be answered, and answers both endpoints after all rendering. */
		class FRenderer : public ISceneExtensionRenderer
		{
			DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FPrimitiveOcclusionVisualizationExtension);

		public:
			FRenderer(FSceneRenderer& InSceneRenderer)
				: ISceneExtensionRenderer(InSceneRenderer)
				, SceneRenderer(InSceneRenderer)
			{
			}

			virtual void PreVisibilityTasks(FRDGBuilder& GraphBuilder) override
			{
				// Offered ahead of the visibility tasks, so only what the requests and the view mode draw is recorded.
				uint8 RecordedKinds = IsBoundsViewModeEnabled() ? GetDrawnRecordKinds(GetViewModeBoundsParameters()) : 0;
				BoundsRequests.SetNum(SceneRenderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < SceneRenderer.Views.Num(); ++ViewIndex)
				{
					BoundsRequests[ViewIndex] = OfferBounds(SceneRenderer.Views[ViewIndex]);
					for (const Requests::FRequest* Request : BoundsRequests[ViewIndex])
					{
						RecordedKinds |= GetDrawnRecordKinds(GetBoundsParameters(*Request));
					}
				}

				if (RecordedKinds != 0)
				{
					// Sized once, before the visibility tasks hold on to the records.
					BoundsRecords.SetNum(SceneRenderer.AllViews.Num());
					for (FBoundsRecords& Records : BoundsRecords)
					{
						Records.Kinds = RecordedKinds;
					}
				}
			}

			virtual void PostRender(FRDGBuilder& GraphBuilder) override
			{
				for (int32 ViewIndex = 0; ViewIndex < SceneRenderer.Views.Num(); ++ViewIndex)
				{
					FViewInfo& View = SceneRenderer.Views[ViewIndex];
					RespondToBoundsRequests(GraphBuilder, View, BoundsRequests[ViewIndex]);
					RespondToPrecomputedVisibilityCellsRequests(GraphBuilder, View);
				}
			}

			bool ShouldRecordBounds() const
			{
				return !BoundsRecords.IsEmpty();
			}

			FBoundsRecords* GetBoundsRecords(const FViewInfo& View)
			{
				const int32 ViewIndex = SceneRenderer.AllViews.IndexOfByKey(&View);
				return BoundsRecords.IsValidIndex(ViewIndex) ? &BoundsRecords[ViewIndex] : nullptr;
			}

			/** Gathered on first use. */
			const FElementDrawer* GetOverlayElementDrawer(int32 ViewIndex) const
			{
				check(SceneRenderer.Views.IsValidIndex(ViewIndex));
				if (Overlays.IsEmpty())
				{
					Overlays.SetNum(SceneRenderer.Views.Num());
				}

				FOverlay& Overlay = Overlays[ViewIndex];
				if (!Overlay.ElementDrawer)
				{
					FViewInfo& View = SceneRenderer.Views[ViewIndex];
					Overlay.ElementDrawer = View.Allocator.Create<FElementDrawer>(View);
					if (IsBoundsViewModeEnabled())
					{
						Overlay.Count += DrawBounds(*Overlay.ElementDrawer, GetCulledViewRecords(View), GetViewModeBoundsParameters());
					}

					const FPrecomputedVisibilityHandler* Handler = SceneRenderer.Scene->PrecomputedVisibilityHandler;
					if (Handler && IsPrecomputedVisibilityCellsViewModeEnabled(View.Family->EngineShowFlags))
					{
						Overlay.Count += DrawPrecomputedVisibilityCells(*Overlay.ElementDrawer, *Handler, View, GetViewModeCellsParameters()).CellCount;
					}
				}
				return Overlay.Count > 0 ? Overlay.ElementDrawer : nullptr;
			}

		private:
			using FBoundsRequests = TArray<const Requests::FRequest*, TInlineAllocator<1>>;

			struct FOverlay
			{
				FElementDrawer* ElementDrawer = nullptr;

				/** The boxes and cells drawn. */
				int32 Count = 0;
			};

			/** The records of the visibility packet that culled the view. */
			TConstArrayView<FBoundsRecord> GetCulledViewRecords(const FViewInfo& View) const
			{
				// Single pass stereo culls the secondary view with the visibility packet of the primary view.
				const FViewInfo* CulledView = View.bIsSinglePassStereo && View.StereoPass == EStereoscopicPass::eSSP_SECONDARY ? View.GetPrimaryView() : &View;
				const int32 ViewIndex = SceneRenderer.AllViews.IndexOfByKey(CulledView);
				return BoundsRecords.IsValidIndex(ViewIndex) ? TConstArrayView<FBoundsRecord>(BoundsRecords[ViewIndex].Records) : TConstArrayView<FBoundsRecord>();
			}

			static FOcclusionBoundsParameters GetBoundsParameters(const Requests::FRequest& Request)
			{
				const FOcclusionBoundsParameters* Parameters = Request.Parameters.GetPtr<FOcclusionBoundsParameters>();
				return Parameters ? *Parameters : FOcclusionBoundsParameters();
			}

			static FBoundsRequests OfferBounds(const FViewInfo& View)
			{
				using namespace UE::Renderer::Requests;
				static const FText Description = INVTEXT(
					"The bounds the occlusion culling of the view worked with, drawn as wireframes over the scene. Green: occluded primitives, unexpanded\n"
					"or expanded per the parameters. Red: the expanded bounds tested by occlusion queries. Dark green: the unexpanded bounds tested by\n"
					"occlusion queries. Dark red: primitives culled by precomputed visibility, drawn along with the occluded primitives.\n"
					"Wireframes: linear premultiplied B8G8R8A8 at render resolution, with coverage in alpha. Missing when there is nothing to draw.\n"
					"Parameters: which occluded and tested bounds to draw. Expanded bounds are grown per r.Expand*BBoxes*.\n"
					"Data: the number of boxes drawn.");

				return FBoundsRequests(FBroker::Get(View).Offer(View, {
					.EndpointName = BoundsEndpoint,
					.ParametersType = FOcclusionBoundsParameters::StaticStruct(),
					.PrimaryOutput = WireframesOutput,
					.Description = Description }));
			}

			void RespondToBoundsRequests(FRDGBuilder& GraphBuilder, FViewInfo& View, TConstArrayView<const Requests::FRequest*> Requests)
			{
				using namespace UE::Renderer::Requests;

				if (Requests.IsEmpty())
				{
					return;
				}

				const TConstArrayView<FBoundsRecord> RecordView = GetCulledViewRecords(View);

				FBroker& Broker = FBroker::Get(View);
				for (const FRequest* Request : Requests)
				{
					FElementDrawer& ElementDrawer = *View.Allocator.Create<FElementDrawer>(View);
					FOcclusionBoundsResponseData Data;
					Data.BoxCount = DrawBounds(ElementDrawer, RecordView, GetBoundsParameters(*Request));

					FResponseBuilder Response;
					if (Data.BoxCount > 0)
					{
						// Not copied: nothing draws into the wireframes afterwards.
						const FScreenPassTexture Wireframes = RenderElementDrawerToOverlay(GraphBuilder, View, ElementDrawer, TEXT("PrimitiveOcclusion.Bounds"));
						Response.Textures.Add({ .Name = WireframesOutput, .Texture = Wireframes, .Flags = EResourceExportFlags::None });
					}
					Response.Data = FInstancedStruct::Make(Data);
					Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
				}
			}

			void RespondToPrecomputedVisibilityCellsRequests(FRDGBuilder& GraphBuilder, FViewInfo& View)
			{
				using namespace UE::Renderer::Requests;
				static const FText Description = INVTEXT(
					"The precomputed visibility cells of the scene, drawn as blue wireframes; the cell the view is in is green.\n"
					"Wireframes: linear premultiplied B8G8R8A8 at render resolution, with coverage in alpha. The scene occludes the cells other than the\n"
					"view's cell when its depth is kept. Missing when there is nothing to draw.\n"
					"Parameters: whether to draw only the cells of the hash bucket the view is in, instead of all cells in the view frustum.\n"
					"Data: the number of cells drawn, and whether the view is in a cell.");

				FBroker& Broker = FBroker::Get(View);
				const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, {
					.EndpointName = PrecomputedVisibilityCellsEndpoint,
					.ParametersType = FPrecomputedVisibilityCellsParameters::StaticStruct(),
					.PrimaryOutput = WireframesOutput,
					.Description = Description });
				if (Requests.IsEmpty())
				{
					return;
				}

				const FPrecomputedVisibilityHandler* Handler = SceneRenderer.Scene->PrecomputedVisibilityHandler;
				for (const FRequest* Request : Requests)
				{
					const FPrecomputedVisibilityCellsParameters* RequestParameters = Request->Parameters.GetPtr<FPrecomputedVisibilityCellsParameters>();
					const FPrecomputedVisibilityCellsParameters Parameters = RequestParameters ? *RequestParameters : FPrecomputedVisibilityCellsParameters();

					FResponseBuilder Response;
					FPrecomputedVisibilityCellsResponseData Data;
					if (Handler)
					{
						FElementDrawer& ElementDrawer = *View.Allocator.Create<FElementDrawer>(View);
						Data = DrawPrecomputedVisibilityCells(ElementDrawer, *Handler, View, Parameters);
						if (Data.CellCount > 0)
						{
							// Not copied: nothing draws into the wireframes afterwards.
							const FScreenPassTexture Wireframes = RenderElementDrawerToOverlay(GraphBuilder, View, ElementDrawer, TEXT("PrimitiveOcclusion.PrecomputedVisibilityCells"));
							Response.Textures.Add({ .Name = WireframesOutput, .Texture = Wireframes, .Flags = EResourceExportFlags::None });
						}
					}
					Response.Data = FInstancedStruct::Make(Data);
					Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
				}
			}

			FSceneRenderer& SceneRenderer;

			/** Indexed like FSceneRenderer::Views. */
			TArray<FBoundsRequests> BoundsRequests;

			/** Indexed like FSceneRenderer::AllViews. Empty when nothing is recorded. */
			TArray<FBoundsRecords> BoundsRecords;

			/** Indexed like FSceneRenderer::Views. Mutable: gathered lazily by the authoring overlay, which only has a const scene renderer. */
			mutable TArray<FOverlay, TInlineAllocator<1>> Overlays;
		};

		using ISceneExtension::ISceneExtension;

		virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override
		{
			FSceneRenderer* SceneRenderer = InSceneRenderer.AsSceneRenderer();
			if (EngineShowFlags.As<FEditorShowFlags>().HitProxies || !SceneRenderer || InSceneRenderer.Views.IsEmpty())
			{
				return nullptr;
			}

			// Unless they are gathered for a listing, the endpoints are only offered to requests. The view modes draw into the authoring overlay.
			Requests::FBroker& Broker = Requests::FBroker::Get(InSceneRenderer.Views[0]);
			if (!IsBoundsViewModeEnabled()
				&& !Broker.IsGatheringEndpoints()
				&& !IsPrecomputedVisibilityCellsViewModeEnabled(EngineShowFlags)
				&& !Broker.HasRequestForEndpointStartingWith(TEXT("PrimitiveOcclusion.")))
			{
				return nullptr;
			}

			return new FRenderer(*SceneRenderer);
		}
	};

	IMPLEMENT_SCENE_EXTENSION(FPrimitiveOcclusionVisualizationExtension);

	bool ShouldRecordBounds(FSceneRenderer& SceneRenderer)
	{
		const FPrimitiveOcclusionVisualizationExtension::FRenderer* Renderer = SceneRenderer.GetSceneExtensionRendererPtr<FPrimitiveOcclusionVisualizationExtension::FRenderer>();
		return Renderer && Renderer->ShouldRecordBounds();
	}

	FBoundsRecords* GetBoundsRecords(FSceneRenderer& SceneRenderer, const FViewInfo& View)
	{
		FPrimitiveOcclusionVisualizationExtension::FRenderer* Renderer = SceneRenderer.GetSceneExtensionRendererPtr<FPrimitiveOcclusionVisualizationExtension::FRenderer>();
		return Renderer ? Renderer->GetBoundsRecords(View) : nullptr;
	}

	bool IsOverlayEnabled(const FEngineShowFlags& EngineShowFlags)
	{
		return IsBoundsViewModeEnabled() || IsPrecomputedVisibilityCellsViewModeEnabled(EngineShowFlags);
	}

	const FElementDrawer* GetOverlayElementDrawer(const FSceneRendererBase& SceneRenderer, int32 ViewIndex)
	{
		if (!IsOverlayEnabled(SceneRenderer.Views[ViewIndex].Family->EngineShowFlags))
		{
			return nullptr;
		}

		const FPrimitiveOcclusionVisualizationExtension::FRenderer* Renderer = SceneRenderer.GetSceneExtensionRendererPtr<FPrimitiveOcclusionVisualizationExtension::FRenderer>();
		return Renderer ? Renderer->GetOverlayElementDrawer(ViewIndex) : nullptr;
	}
}

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::PrimitiveOcclusion
{
	bool ShouldRecordBounds(FSceneRenderer& SceneRenderer)
	{
		return false;
	}

	FBoundsRecords* GetBoundsRecords(FSceneRenderer& SceneRenderer, const FViewInfo& View)
	{
		return nullptr;
	}

	bool IsOverlayEnabled(const FEngineShowFlags& EngineShowFlags)
	{
		return false;
	}

	const FElementDrawer* GetOverlayElementDrawer(const FSceneRendererBase& SceneRenderer, int32 ViewIndex)
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
