// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIFwd.h"

class FSceneViewStateReference;
class FSceneViewStateInterface;

/**
 * Owns the FSceneViewStateReference of one viewport context.
 * FSceneViewStateReference must be destroyed on the game thread (see FSceneViewStateInterface::Destroy()),
 * but the render thread may hold the last reference (viewport proxy, preview keep-alive).
 * In that case the destructor forwards the release to the game thread.
 */
class FDisplayClusterViewport_ViewState
{
public:
	UE_NONCOPYABLE(FDisplayClusterViewport_ViewState);

	/** Allocates the scene view state. Game thread only. */
	FDisplayClusterViewport_ViewState(const EShaderPlatform InShaderPlatform);
	~FDisplayClusterViewport_ViewState();

	/** Scene view state for FSceneViewInitOptions::SceneViewStateInterface. */
	FSceneViewStateInterface* GetReference() const;

	/** Engine reference, for the public IDisplayClusterViewport::GetOrCreateViewState() API. */
	const TSharedPtr<FSceneViewStateReference, ESPMode::ThreadSafe>& GetSceneViewStateReference() const
	{
		return SceneViewStateReference;
	}

private:
	TSharedPtr<FSceneViewStateReference, ESPMode::ThreadSafe> SceneViewStateReference;
};
