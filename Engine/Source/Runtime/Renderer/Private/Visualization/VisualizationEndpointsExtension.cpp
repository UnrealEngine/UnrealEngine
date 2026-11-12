// Copyright Epic Games, Inc. All Rights Reserved.

#include "IlluminanceMeterVisualization.h"
#include "LightFunctionAtlasVisualization.h"
#include "LocalFogVolumeVisualization.h"
#include "RenderTargetViewModeCompositor.h"
#include "SceneExtensions.h"
#include "SceneRendering.h"
#include "ToonProfileVisualization.h"

#if UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::Visualization
{
	/**
	 * Answers the visualization endpoints of the systems that have no scene extension of their own, after all rendering.
	 */
	class FVisualizationEndpointsExtension : public ISceneExtension
	{
		DECLARE_SCENE_EXTENSION(, FVisualizationEndpointsExtension);

	public:
		class FRenderer : public ISceneExtensionRenderer
		{
			DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FVisualizationEndpointsExtension);

		public:
			explicit FRenderer(FSceneRendererBase& InSceneRenderer)
				: ISceneExtensionRenderer(InSceneRenderer)
			{
			}

			virtual void PostRender(FRDGBuilder& GraphBuilder) override
			{
				const FSceneRenderer& SceneRenderer = static_cast<const FSceneRenderer&>(GetSceneRenderer());
				IlluminanceMeter::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				LightFunctionAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				LocalFogVolume::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				ToonProfile::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
			}
		};

		using ISceneExtension::ISceneExtension;

		virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override
		{
			if (EngineShowFlags.HitProxies || !InSceneRenderer.GetViewFamily() || InSceneRenderer.Views.IsEmpty())
			{
				return nullptr;
			}

			return new FRenderer(InSceneRenderer);
		}
	};

	IMPLEMENT_SCENE_EXTENSION(FVisualizationEndpointsExtension);
}

#endif // UE_WITH_RENDER_VISUALIZATION
