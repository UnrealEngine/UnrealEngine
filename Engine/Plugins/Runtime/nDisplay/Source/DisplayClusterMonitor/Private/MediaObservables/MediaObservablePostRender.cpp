// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaObservables/MediaObservablePostRender.h"

#include "Render/IDisplayClusterRenderManager.h"
#include "Render/Viewport/IDisplayClusterViewport.h"
#include "Render/Viewport/IDisplayClusterViewportManager.h"
#include "Render/Viewport/IDisplayClusterViewportProxy.h"

#include "DisplayClusterMonitorLog.h"
#include "IDisplayCluster.h"
#include "IDisplayClusterCallbacks.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"


namespace UE::nDisplay::Monitor
{
	FMediaObservablePostRender::FMediaObservablePostRender(const FGuid& InObservableId, const FString& InObservableName, const FString& InResourceId)
		: FMediaObservableBase(InObservableId, InObservableName, InResourceId)
	{
	}


	bool FMediaObservablePostRender::StartCapture()
	{
		// Start capture
		const bool bStarted = Super::StartCapture();
		if (bStarted)
		{
			IDisplayCluster::Get().GetCallbacks().OnDisplayClusterPostRenderViewFamily_RenderThread().AddRaw(this, &FMediaObservablePostRender::OnPostRenderViewFamily_RenderThread);
		}

		return bStarted;
	}

	void FMediaObservablePostRender::StopCapture()
	{
		// Unsubscribe from external events/callbacks
		IDisplayCluster::Get().GetCallbacks().OnDisplayClusterPostRenderViewFamily_RenderThread().RemoveAll(this);

		// Stop capturing
		Super::StopCapture();
	}

	FIntPoint FMediaObservablePostRender::GetCaptureSize() const
	{
		// We need to get actual texture size of an internal viewport resource
		if (const IDisplayClusterRenderManager* const RenderMgr = IDisplayCluster::Get().GetRenderMgr())
		{
			if (const IDisplayClusterViewportManager* const ViewportMgr = RenderMgr->GetViewportManager())
			{
				if (const IDisplayClusterViewport* const Viewport = ViewportMgr->FindViewport(GetResourceId()))
				{
					const TArray<FDisplayClusterViewport_Context>& Contexts = Viewport->GetContexts();
					if (Contexts.Num() > 0)
					{
						return Contexts[0].ContextSize;
					}
				}
			}
		}

		return FIntPoint::ZeroValue;
	}

	void FMediaObservablePostRender::OnPostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, const FSceneViewFamily& /*ViewFamily*/, const IDisplayClusterViewportProxy* ViewportProxy)
	{
		checkSlow(ViewportProxy);

		if (ViewportProxy && ViewportProxy->GetId().Equals(GetResourceId(), ESearchCase::IgnoreCase))
		{
			TArray<FRHITexture*> Textures;
			TArray<FIntRect>     Regions;

			// Get RHI texture and pass it to the media capture pipeline
			if (ViewportProxy->GetResourcesWithRects_RenderThread(EDisplayClusterViewportResourceType::InternalRenderTargetEntireRectResource, Textures, Regions))
			{
				if (Textures.Num() > 0 && Regions.Num() > 0 && Textures[0])
				{
					FRDGTextureRef SrcTextureRef = RegisterExternalTexture(GraphBuilder, Textures[0], TEXT("DCObservablePostRender"));

					FMediaOutputTextureInfo TextureInfo{ SrcTextureRef, Regions[0] };
					ExportMediaData_RenderThread(GraphBuilder, TextureInfo);
				}
			}
		}
	}
}
