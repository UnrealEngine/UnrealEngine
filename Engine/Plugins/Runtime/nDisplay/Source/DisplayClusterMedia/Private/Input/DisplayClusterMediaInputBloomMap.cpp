// Copyright Epic Games, Inc. All Rights Reserved.

#include "Input/DisplayClusterMediaInputBloomMap.h"

#include "DisplayClusterMediaLog.h"

#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_Bloom.h"
#include "DisplayClusterRootActor.h"
#include "Game/IDisplayClusterGameManager.h"
#include "IDisplayCluster.h"
#include "IDisplayClusterCallbacks.h"
#include "IDisplayClusterShaders.h"
#include "Render/IDisplayClusterRenderManager.h"
#include "Render/PostProcess/DisplayClusterBloomMap.h"
#include "Render/Viewport/IDisplayClusterViewportManager.h"
#include "Render/Viewport/IDisplayClusterViewportManagerProxy.h"
#include "ShaderParameters/DisplayClusterShaderParameters_Media.h"

#include "MediaTexture.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "TextureResource.h"


FDisplayClusterMediaInputBloomMap::FDisplayClusterMediaInputBloomMap(
	const FString& InMediaId,
	const FString& InClusterNodeId,
	const FDisplayClusterConfiguration_BloomSettings& InBloomSettings,
	UMediaSource* InMediaSource
)
	: FDisplayClusterMediaInputBase(InMediaId, InClusterNodeId, InMediaSource)
	, MapSize(InBloomSettings.GetMapSize())
	, bDecodePQ(InBloomSettings.Encoding == EDisplayClusterConfigurationBloomMapEncoding::PQ)
	, TransportScale(InBloomSettings.GetTransportScale())
{
}

FDisplayClusterMediaInputBloomMap::~FDisplayClusterMediaInputBloomMap()
{
	IDisplayCluster::Get().GetCallbacks().OnDisplayClusterPreSubmitViewFamilies().RemoveAll(this);
}

bool FDisplayClusterMediaInputBloomMap::Play()
{
	if (FDisplayClusterMediaInputBase::Play())
	{
		IDisplayCluster::Get().GetCallbacks().OnDisplayClusterPreSubmitViewFamilies().AddRaw(this, &FDisplayClusterMediaInputBloomMap::OnPreSubmitViewFamilies);

		UE_LOGF(LogDisplayClusterMedia, Log, "Bloom map '%ls': map %d, %ls, transport scale %g.",
			*GetMediaId(), MapSize, bDecodePQ ? TEXT("PQ") : TEXT("linear"), TransportScale);

		return true;
	}

	return false;
}

void FDisplayClusterMediaInputBloomMap::Stop()
{
	IDisplayCluster::Get().GetCallbacks().OnDisplayClusterPreSubmitViewFamilies().RemoveAll(this);

	if (TSharedPtr<IDisplayClusterViewportManagerProxy, ESPMode::ThreadSafe> ViewportManagerProxy = ViewportManagerProxyWeakPtr.Pin())
	{
		ENQUEUE_RENDER_COMMAND(DisplayClusterMediaBloomMapStop)([ViewportManagerProxy](FRHICommandListImmediate&)
			{
				UE::DisplayCluster::Bloom::SetReceivedMap_RenderThread(*ViewportManagerProxy, nullptr);
			});
	}
	ViewportManagerProxyWeakPtr.Reset();

	FDisplayClusterMediaInputBase::Stop();
}

void FDisplayClusterMediaInputBloomMap::OnPreSubmitViewFamilies(TArray<FSceneViewFamilyContext*>&)
{
	// A frame-locked source waits for each frame, and the map node stops sending while the bloom is off.
	const ADisplayClusterRootActor* RootActor = IDisplayCluster::Get().GetGameMgr()->GetRootActor();
	const UDisplayClusterConfigurationData* ConfigData = RootActor ? RootActor->GetConfigData() : nullptr;
	if (!ConfigData || !ConfigData->StageSettings.BloomSettings.bEnabled)
	{
		return;
	}

	IDisplayClusterViewportManager* ViewportManager = IDisplayCluster::Get().GetRenderMgr()->GetViewportManager();
	IDisplayClusterViewportManagerProxy* ViewportManagerProxyPtr = ViewportManager ? ViewportManager->GetProxy() : nullptr;
	if (!ViewportManagerProxyPtr)
	{
		return;
	}

	TSharedPtr<IDisplayClusterViewportManagerProxy, ESPMode::ThreadSafe> ViewportManagerProxy = ViewportManagerProxyPtr->ToSharedPtr();
	ViewportManagerProxyWeakPtr = ViewportManagerProxy;

	ENQUEUE_RENDER_COMMAND(DisplayClusterMediaBloomMapImport)(
		[This = StaticCastSharedRef<FDisplayClusterMediaInputBloomMap>(AsShared()), ViewportManagerProxy](FRHICommandListImmediate& RHICmdList)
		{
			This->ImportMap_RenderThread(RHICmdList, *ViewportManagerProxy);
		});
}

void FDisplayClusterMediaInputBloomMap::ImportMap_RenderThread(FRHICommandListImmediate& RHICmdList, IDisplayClusterViewportManagerProxy& ViewportManagerProxy)
{
	UMediaTexture* PlayerTexture = GetMediaTexture();
	if (!PlayerTexture)
	{
		return;
	}

	PlayerTexture->JustInTimeRender();

	FRHITexture* ReceivedTexture = PlayerTexture->GetResource() ? PlayerTexture->GetResource()->GetTextureRHI().GetReference() : nullptr;
	const FIntPoint FacesSize(3 * MapSize, 2 * MapSize);
	// Before the first frame the media texture is a small placeholder. Either way the bloom keeps the last map it had,
	// and the viewports log when they have had none for a while.
	const FIntPoint ReceivedSize = ReceivedTexture ? ReceivedTexture->GetDesc().Extent : FIntPoint::ZeroValue;
	if (ReceivedSize.X < FacesSize.X || ReceivedSize.Y < FacesSize.Y)
	{
		UE_LOGF(LogDisplayClusterMedia, VeryVerbose, "Bloom map '%ls': received %dx%d on RT frame %llu, smaller than the map's six faces (%dx%d).",
			*GetMediaId(), ReceivedSize.X, ReceivedSize.Y, GFrameCounterRenderThread, FacesSize.X, FacesSize.Y);
		return;
	}

	FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("nDisplay.Bloom.MapImport"));

	FRDGTextureRef Image = RegisterExternalTexture(GraphBuilder, ReceivedTexture, TEXT("nDisplay.Bloom.ReceivedImage"));
	if (bDecodePQ)
	{
		FRDGTextureRef LinearImage = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(FacesSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable),
			TEXT("nDisplay.Bloom.ReceivedLinear"));

		const FIntRect FacesRect(FIntPoint::ZeroValue, FacesSize);
		FDisplayClusterShaderParameters_MediaPQ Parameters{ Image, FacesRect, LinearImage, FacesRect };
		IDisplayClusterShaders::Get().AddPQToLinearPass(GraphBuilder, Parameters);

		Image = LinearImage;
	}

	FRDGTextureRef MapCube = GraphBuilder.CreateTexture(
		FRDGTextureDesc::CreateCube(MapSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
		TEXT("nDisplay.Bloom.ReceivedMap"));
	IDisplayClusterShaders::Get().AddBloomMapUnpackPass(GraphBuilder, Image, TransportScale, MapCube);

	TRefCountPtr<IPooledRenderTarget> PooledMap;
	GraphBuilder.QueueTextureExtraction(MapCube, &PooledMap);
	GraphBuilder.Execute();

	UE::DisplayCluster::Bloom::SetReceivedMap_RenderThread(ViewportManagerProxy, PooledMap);
}
