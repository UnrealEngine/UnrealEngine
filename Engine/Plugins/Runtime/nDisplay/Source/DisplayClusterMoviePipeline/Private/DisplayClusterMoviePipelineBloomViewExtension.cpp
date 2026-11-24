// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterMoviePipelineBloomViewExtension.h"

#include "Render/Viewport/IDisplayClusterViewportProxy.h"

#include "ScreenPass.h"
#include "PostProcess/PostProcessMaterialInputs.h"

FDisplayClusterMoviePipelineBloomViewExtension::FDisplayClusterMoviePipelineBloomViewExtension(const TSharedRef<IDisplayClusterViewportProxy, ESPMode::ThreadSafe>& InViewportProxy, const uint32 InContextNum)
	: ViewportProxyWeakPtr(InViewportProxy)
	, ContextNum(InContextNum)
{ }

void FDisplayClusterMoviePipelineBloomViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	// The motion blur pass's callbacks run whether or not motion blur is enabled.
	if (PassId != EPostProcessingPass::MotionBlur)
	{
		return;
	}

	const TSharedPtr<IDisplayClusterViewportProxy, ESPMode::ThreadSafe> ViewportProxy = ViewportProxyWeakPtr.Pin();
	if (ViewportProxy.IsValid() && ViewportProxy->ShouldAddBloomPass_RenderThread(View, ContextNum))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FDisplayClusterMoviePipelineBloomViewExtension::PostProcessPassAfterMotionBlur_RenderThread));
	}
}

FScreenPassTexture FDisplayClusterMoviePipelineBloomViewExtension::PostProcessPassAfterMotionBlur_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
	const TSharedPtr<IDisplayClusterViewportProxy, ESPMode::ThreadSafe> ViewportProxy = ViewportProxyWeakPtr.Pin();
	if (ViewportProxy.IsValid())
	{
		return ViewportProxy->AddBloomPass_RenderThread(GraphBuilder, View, Inputs, ContextNum);
	}

	return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
}
