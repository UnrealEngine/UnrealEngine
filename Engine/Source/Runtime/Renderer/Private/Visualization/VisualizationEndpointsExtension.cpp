// Copyright Epic Games, Inc. All Rights Reserved.

#include "CSMDepthBuffersVisualization.h"
#include "GBufferHintsVisualization.h"
#include "IESAtlasVisualization.h"
#include "IlluminanceMeterVisualization.h"
#include "LightFunctionAtlasVisualization.h"
#include "LocalFogVolumeVisualization.h"
#include "RectLightAtlasVisualization.h"
#include "RenderTargetViewModeCompositor.h"
#include "SceneExtensions.h"
#include "SceneRendering.h"
#include "ShadingModelVisualization.h"
#include "SkyAtmosphereVisualization.h"
#include "SparseVolumeTextureStreamingVisualization.h"
#include "SubsurfaceVisualization.h"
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
				CSMDepthBuffers::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				GBufferHints::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				IESAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				IlluminanceMeter::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				LightFunctionAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				LocalFogVolume::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				RectLightAtlas::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				ShadingModels::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				SkyAtmosphere::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				SparseVolumeTextureStreaming::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
				Subsurface::RespondToEndpointRequests(GraphBuilder, SceneRenderer);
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
