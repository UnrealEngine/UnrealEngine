// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneViewExtension.h"
#include "NNEDenoiserSettings.h"

namespace UE::Renderer::Private
{
	class IPathTracingDenoiser;
	class IPathTracingSpatialTemporalDenoiser;
}

namespace UE::NNEDenoiser::Private
{

class FViewExtension final : public FSceneViewExtensionBase
{
	public:
		FViewExtension(const FAutoRegister& AutoRegister);
		virtual ~FViewExtension();

		void SetupViewFamily(FSceneViewFamily& InViewFamily) override { }
		void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override { }
			
		void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override;

		void PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;

	private:
		TUniquePtr<UE::Renderer::Private::IPathTracingDenoiser> DenoiserToSwap;
		TUniquePtr<UE::Renderer::Private::IPathTracingSpatialTemporalDenoiser> SpatialTemporalDenoiserToSwap;

		// Cached settings and CVar values
		bool bPathTracingEnabled = false;
		bool bDenoiserEnabled = true;
		EDenoiserRuntimeType RuntimeType;
		FString RuntimeName;
		FString AssetName;
		FString TemporalAssetName;
	};

} // namespace UE::NNEDenoiser::Private