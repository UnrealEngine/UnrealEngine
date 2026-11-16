// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Input/DisplayClusterMediaInputBase.h"

#include "Templates/SharedPointer.h"

class FSceneViewFamilyContext;
class IDisplayClusterViewportManagerProxy;
struct FDisplayClusterConfiguration_BloomSettings;


/**
 * Bloom map input, on a render node. Before the node's views render, it reads the map image a map node sent, decodes it
 * and hands the map cube to nDisplay's bloom, which reads its wide stages from it.
 */
class FDisplayClusterMediaInputBloomMap
	: public FDisplayClusterMediaInputBase
{
public:

	FDisplayClusterMediaInputBloomMap(
		const FString& MediaId,
		const FString& ClusterNodeId,
		const FDisplayClusterConfiguration_BloomSettings& BloomSettings,
		UMediaSource* MediaSource
	);

	virtual ~FDisplayClusterMediaInputBloomMap() override;

public:

	//~ Begin FDisplayClusterMediaInputBase
	virtual bool Play() override;
	virtual void Stop() override;
	//~ End FDisplayClusterMediaInputBase

private:

	/** Queues this frame's import ahead of the views' rendering */
	void OnPreSubmitViewFamilies(TArray<FSceneViewFamilyContext*>&);

	/** Reads the media texture into a map cube and hands it to the viewport manager's bloom */
	void ImportMap_RenderThread(FRHICommandListImmediate& RHICmdList, IDisplayClusterViewportManagerProxy& ViewportManagerProxy);

private:

	/** Face size of the map received */
	const int32 MapSize;

	/** Whether the image is PQ-encoded (10-bit) rather than 16-bit float */
	const bool bDecodePQ;

	/** Scale the values were sent with */
	const float TransportScale;

	/** Proxy of the viewport manager the map was last handed to (game thread), so Stop can take it back */
	TWeakPtr<IDisplayClusterViewportManagerProxy, ESPMode::ThreadSafe> ViewportManagerProxyWeakPtr;
};
