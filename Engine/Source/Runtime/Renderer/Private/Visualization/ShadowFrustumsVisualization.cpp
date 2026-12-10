// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShadowFrustumsVisualization.h"
#include "ShowFlags/EditorShowFlags.h"
#include "RenderTargetViewModeCompositor.h"

UE_IMPLEMENT_MODULAR_SHOW_FLAGS(FShadowFrustumsShowFlags, ShadowFrustums, SFG_Advanced)

#if UE_WITH_RENDER_VISUALIZATION

#include "ElementDrawer.h"
#include "LightSceneInfo.h"
#include "PrimitiveDrawingUtils.h"
#include "RenderBroker.h"
#include "RenderGraphBuilder.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "ScreenPass.h"
#include "ShadowRendering.h"
#include "Shadows/ShadowSceneExtension.h"

static TAutoConsoleVariable<int32> CVarDrawPreshadowFrustum(
	TEXT("r.Shadow.DrawPreshadowFrustums"),
	0,
	TEXT("visualize preshadow frustums when the shadowfrustums show flag is enabled"),
	ECVF_RenderThreadSafe);

namespace UE::Renderer::ShadowFrustums
{
	namespace
	{
		FColor GetCascadeColor(int32 SplitIndex)
		{
			switch (SplitIndex)
			{
			case 0: return FColor::Red;
			case 1: return FColor::Yellow;
			case 2: return FColor::Green;
			case 3: return FColor::Blue;
			default: return FColor::White;
			}
		}

		void DrawShadowFrustum(FPrimitiveDrawInterface& PDI, const FViewInfo& View, const FProjectedShadowInfo& ProjectedShadowInfo)
		{
			if (!ProjectedShadowInfo.IsWholeSceneDirectionalShadow())
			{
				ProjectedShadowInfo.RenderFrustumWireframe(&PDI);
				return;
			}

			const FColor Color = GetCascadeColor(ProjectedShadowInfo.CascadeSettings.ShadowSplitIndex);

			const FMatrix ViewMatrix = View.ViewMatrices.GetWorldToView();
			const FMatrix ProjectionMatrix = View.ViewMatrices.GetViewToClip();
			const FVector4 ViewOrigin = View.ViewMatrices.GetViewOrigin();

			const float AspectRatio = ProjectionMatrix.M[1][1] / ProjectionMatrix.M[0][0];
			const float ActualFOV = (ViewOrigin.W > 0.0f) ? FMath::Atan(1.0f / ProjectionMatrix.M[0][0]) : PI / 4.0f;

			const float Near = ProjectedShadowInfo.CascadeSettings.SplitNear;
			const float Mid = ProjectedShadowInfo.CascadeSettings.FadePlaneOffset;
			const float Far = ProjectedShadowInfo.CascadeSettings.SplitFar;

			// The camera subfrustum of the cascade, white over its fade range.
			DrawFrustumWireframe(&PDI, (ViewMatrix * FPerspectiveMatrix(ActualFOV, AspectRatio, 1.0f, Near, Mid)).Inverse(), Color, 0);
			DrawFrustumWireframe(&PDI, (ViewMatrix * FPerspectiveMatrix(ActualFOV, AspectRatio, 1.0f, Mid, Far)).Inverse(), FColor::White, 0);

			// The shadow map projection bounds.
			DrawFrustumWireframe(&PDI, FMatrix(ProjectedShadowInfo.TranslatedWorldToClipInnerMatrix.Inverse()) * FTranslationMatrix(-ProjectedShadowInfo.PreShadowTranslation), Color, 0);
		}

		/** Draws the frustums of the shadows the view sees, and returns how many it drew. */
		int32 DrawShadowFrustums(FPrimitiveDrawInterface& PDI, const FSceneRenderer& SceneRenderer, const FViewInfo& View, bool bPreshadows)
		{
			int32 ShadowCount = 0;
			for (const FLightSceneInfoCompact& LightSceneInfoCompact : SceneRenderer.Scene->LightSceneData.LightSceneInfoCompact.GetReadView())
			{
				const FLightSceneInfo* LightSceneInfo = LightSceneInfoCompact.LightSceneInfo;
				const FVisibleLightInfo& VisibleLightInfo = SceneRenderer.VisibleLightInfos[LightSceneInfo->Id];
				const FVisibleLightViewInfo& VisibleLightViewInfo = View.VisibleLightInfos[LightSceneInfo->Id];
				for (int32 ShadowIndex = 0; ShadowIndex < VisibleLightInfo.AllProjectedShadows.Num(); ++ShadowIndex)
				{
					const FProjectedShadowInfo& ProjectedShadowInfo = *VisibleLightInfo.AllProjectedShadows[ShadowIndex];

					// Set for the shadows relevant to the view and not occluded.
					const bool bVisible = VisibleLightViewInfo.ProjectedShadowVisibilityMap.IsValidIndex(ShadowIndex) && VisibleLightViewInfo.ProjectedShadowVisibilityMap[ShadowIndex];
					if (bVisible && ProjectedShadowInfo.bPreShadow == bPreshadows)
					{
						DrawShadowFrustum(PDI, View, ProjectedShadowInfo);
						++ShadowCount;
					}
				}
			}
			return ShadowCount;
		}

		/** Draws the volumes the mobile renderer culls CSM receivers to, and returns how many it drew. */
		int32 DrawMobileCSMReceiverVolumes(FPrimitiveDrawInterface& PDI, const FViewInfo& View)
		{
			for (const FMobileCSMVisibilityInfo::FReceiverVolume& Volume : View.MobileCSMVisibilityInfo.ReceiverVolumes)
			{
				DrawFrustumWireframe(&PDI, Volume.CameraFrustumToWorld, FColor::Emerald, 0);
				DrawFrustumWireframe(&PDI, Volume.ShadowFrustumToWorld, FColor::Cyan, 0);
			}
			return View.MobileCSMVisibilityInfo.ReceiverVolumes.Num();
		}

		FFrustums& GetOrGatherFrustums(FSceneRenderer& SceneRenderer, FFrameCache& Cache, int32 ViewIndex, bool bPreshadows)
		{
			check(SceneRenderer.Views.IsValidIndex(ViewIndex));

			TArray<FFrustums, TInlineAllocator<1>>& ViewFrustums = bPreshadows ? Cache.FrustumsPreShadows : Cache.Frustums;
			if (ViewFrustums.IsEmpty())
			{
				ViewFrustums.SetNum(SceneRenderer.Views.Num());
			}

			FFrustums& Result = ViewFrustums[ViewIndex];
			if (!Result.ElementDrawer)
			{
				FViewInfo& View = SceneRenderer.Views[ViewIndex];
				Result.ElementDrawer = View.Allocator.Create<FElementDrawer>(View);
				Result.Data.ShadowCount = DrawShadowFrustums(*Result.ElementDrawer, SceneRenderer, View, bPreshadows);
				Result.Data.MobileCSMReceiverVolumeCount = DrawMobileCSMReceiverVolumes(*Result.ElementDrawer, View);
			}
			return Result;
		}
	}

	bool IsEndpointRequested(const FViewInfo& View)
	{
		if (View.Family->EngineShowFlags.As<FShadowFrustumsShowFlags>().Enabled)
		{
			return true;
		}

		Requests::FBroker& Broker = Requests::FBroker::Get(View);
		return Broker.IsGatheringEndpoints() || Broker.HasRequestForEndpointStartingWith(TEXT("Shadow.Frustums"));
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& SceneRenderer, FFrameCache& Cache)
	{
		if (SceneRenderer.ViewFamily.EngineShowFlags.As<FEditorShowFlags>().HitProxies || SceneRenderer.Views.IsEmpty() || !IsEndpointRequested(SceneRenderer.Views[0]))
		{
			return;
		}

		using namespace UE::Renderer::Requests;
		static const FText Description = INVTEXT(
			"The frustums of the shadows visible to the view, drawn as wireframes. Directional light cascades show the camera subfrustum they cover\n"
			"in the cascade color (red, yellow, green, blue, then white), white over the fade range, and their projection bounds in the cascade\n"
			"color. Other shadows show their projection frustum. The CSM receiver culling volumes of the mobile renderer are emerald (camera\n"
			"subfrustum) and cyan (projection bounds).\n"
			"Wireframes: linear premultiplied B8G8R8A8 at render resolution, with coverage in alpha. The scene occludes the frustums when its depth\n"
			"is kept. Missing when there is nothing to draw.\n"
			"Parameters: whether to draw the preshadows instead of the other shadows.\n"
			"Data: the number of shadows and mobile CSM receiver volumes drawn.");

		for (int32 ViewIndex = 0; ViewIndex < SceneRenderer.Views.Num(); ++ViewIndex)
		{
			const FViewInfo& View = SceneRenderer.Views[ViewIndex];
			FBroker& Broker = FBroker::Get(View);
			const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, {
				.EndpointName = Endpoint,
				.ParametersType = FShadowFrustumsParameters::StaticStruct(),
				.PrimaryOutput = EndpointOutput,
				.Description = Description });

			for (const FRequest* Request : Requests)
			{
				const FShadowFrustumsParameters* RequestParameters = Request->Parameters.GetPtr<FShadowFrustumsParameters>();
				const FShadowFrustumsParameters Parameters = RequestParameters ? *RequestParameters : FShadowFrustumsParameters();

				FFrustums& ViewFrustums = GetOrGatherFrustums(SceneRenderer, Cache, ViewIndex, Parameters.bPreshadows);

				FResponseBuilder Response;
				if (ViewFrustums.HasAny())
				{
					if (!ViewFrustums.Wireframes.IsValid())
					{
						ViewFrustums.Wireframes = RenderElementDrawerToOverlay(GraphBuilder, View, *ViewFrustums.ElementDrawer, TEXT("Shadow.Frustums"));
					}

					// Not copied: nothing draws into the wireframes afterwards.
					Response.Textures.Add({ .Name = EndpointOutput, .Texture = ViewFrustums.Wireframes, .Flags = EResourceExportFlags::None });
				}
				Response.Data = FInstancedStruct::Make(ViewFrustums.Data);
				Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
			}
		}
	}

	const FElementDrawer* GetOverlayElementDrawer(const FSceneRendererBase& SceneRenderer, int32 ViewIndex)
	{
		if (!SceneRenderer.Views[ViewIndex].Family->EngineShowFlags.As<FShadowFrustumsShowFlags>().Enabled)
		{
			return nullptr;
		}

		const FShadowSceneExtension::FRenderer* Renderer = SceneRenderer.GetSceneExtensionRendererPtr<FShadowSceneExtension::FRenderer>();
		if (!Renderer)
		{
			return nullptr;
		}

		const bool bPreshadows = CVarDrawPreshadowFrustum.GetValueOnRenderThread() != 0;
		const FFrustums& Frustums = GetOrGatherFrustums(Renderer->SceneRenderer, Renderer->ShadowFrustumsCache, ViewIndex, bPreshadows);
		return Frustums.HasAny() ? Frustums.ElementDrawer : nullptr;
	}
}

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::ShadowFrustums
{
	bool IsEndpointRequested(const FViewInfo& View)
	{
		return false;
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, FSceneRenderer& SceneRenderer, FFrameCache& Cache)
	{
	}

	const FElementDrawer* GetOverlayElementDrawer(const FSceneRendererBase& SceneRenderer, int32 ViewIndex)
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
