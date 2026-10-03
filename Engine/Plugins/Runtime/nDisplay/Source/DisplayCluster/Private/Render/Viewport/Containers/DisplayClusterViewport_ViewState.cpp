// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/Viewport/Containers/DisplayClusterViewport_ViewState.h"

#include "Async/Async.h"
#include "SceneViewStateReference.h"

FDisplayClusterViewport_ViewState::FDisplayClusterViewport_ViewState(const EShaderPlatform InShaderPlatform)
	: SceneViewStateReference(MakeShared<FSceneViewStateReference, ESPMode::ThreadSafe>())
{
	check(IsInGameThread());

	SceneViewStateReference->Allocate(InShaderPlatform);
}

FDisplayClusterViewport_ViewState::~FDisplayClusterViewport_ViewState()
{
	if (SceneViewStateReference.IsValid() && !IsInGameThread())
	{
		// FSceneViewState::Destroy() then enqueues the GPU release after all rendering already queued.
		AsyncTask(ENamedThreads::GameThread, [SceneViewStateReference = MoveTemp(SceneViewStateReference)]() mutable
		{
			SceneViewStateReference.Reset();
		});
	}
}

FSceneViewStateInterface* FDisplayClusterViewport_ViewState::GetReference() const
{
	return SceneViewStateReference.IsValid() ? SceneViewStateReference->GetReference() : nullptr;
}
