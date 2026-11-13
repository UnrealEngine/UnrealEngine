// Copyright Epic Games, Inc. All Rights Reserved.

#include "MotionVectorsVisualization.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION

#include "RenderGraphBuilder.h"
#include "SceneRendering.h"

namespace UE::Renderer::MotionVectors::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		class FMotionVectorsViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				const FEngineShowFlags& EngineShowFlags = Renderer.ViewFamily.EngineShowFlags;
				if (!EngineShowFlags.VisualizeMotionVectors && !EngineShowFlags.VisualizeReprojection)
				{
					return false;
				}

				ViewRequests.SetNum(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					ViewRequests[ViewIndex] = AddViewRequest(Renderer, ViewIndex, VisualizationEndpoint);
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
				const FMotionVectorsVisualizationResponseData* Data = Response ? Response->Data.GetPtr<FMotionVectorsVisualizationResponseData>() : nullptr;
				const FScreenPassTexture Color = GetTexture(Response, VisualizationEndpointOutput);
				if (!Data || !Color.IsValid())
				{
					return;
				}

				RDG_EVENT_SCOPE(GraphBuilder, "MotionVectorsVisualization");
				AddDrawDisplayTexturePass(GraphBuilder, Renderer.Views[ViewIndex], Color, Data->Encoding, Output, OutputEncoding);
			}

		private:
			/** Per view. */
			TArray<TSharedPtr<const Requests::FRequest>, TInlineAllocator<1>> ViewRequests;
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FMotionVectorsViewModeCompositor>();
	}
}

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::MotionVectors::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
