// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/Viewport/DisplayClusterViewport.h"
#include "Render/Viewport/DisplayClusterViewportProxy.h"
#include "Render/Projection/IDisplayClusterProjectionPolicy.h"

#include "Misc/DisplayClusterLog.h"

#include "DisplayClusterRootActor.h"
#include "Components/DisplayClusterScreenComponent.h"
#include "Render/DisplayDevice/Components/DisplayClusterDisplayDeviceBaseComponent.h"

#include "SceneManagement.h"
#include "SceneViewStateReference.h"

///////////////////////////////////////////////////////////////////////////////////////
//          FDisplayClusterViewport
///////////////////////////////////////////////////////////////////////////////////////
UDisplayClusterDisplayDeviceBaseComponent* FDisplayClusterViewport::GetDisplayDeviceComponent(const EDisplayClusterRootActorType InRootActorType) const
{
	if (!ProjectionPolicy.IsValid())
	{
		// ignore viewports with uninitialized prj policy
		return nullptr;
	}

	if (!Configuration->IsSceneOpened())
	{
		return nullptr;
	}

	if (ADisplayClusterRootActor* RootActor = Configuration->GetRootActor(InRootActorType))
	{
		// Get display device ID assigned to the viewport
		const FString& DisplayDeviceId = GetRenderSettings().DisplayDeviceId;

		// Default Display Device
		if (DisplayDeviceId.IsEmpty())
		{
			return RootActor->GetDefaultDisplayDevice();
		}

		// Manual Display Device
		return RootActor->GetComponentByName<UDisplayClusterDisplayDeviceBaseComponent>(DisplayDeviceId);
	}

	return nullptr;
}

void FDisplayClusterViewport::CleanupViewState()
{
	check(IsInGameThread());

	for (TSharedPtr<FDisplayClusterViewport_ViewState, ESPMode::ThreadSafe>& ViewState : ViewStates)
	{
		if (ViewState.IsValid())
		{
			if (FSceneViewStateInterface* Ref = ViewState->GetReference())
			{
				Ref->ClearMIDPool();
			}
		}
	}
}

TSharedPtr<FSceneViewStateReference, ESPMode::ThreadSafe> FDisplayClusterViewport::GetOrCreateViewState(uint32 ViewIndex)
{
	const TSharedPtr<FDisplayClusterViewport_ViewState, ESPMode::ThreadSafe> ViewState = GetOrCreateViewportViewState(ViewIndex);

	return ViewState.IsValid() ? ViewState->GetSceneViewStateReference() : nullptr;
}

TSharedPtr<FDisplayClusterViewport_ViewState, ESPMode::ThreadSafe> FDisplayClusterViewport::GetOrCreateViewportViewState(uint32 ViewIndex)
{
	check(IsInGameThread());

	if(!ShouldUseViewStates())
	{
		// Release ViewState resources if they are not used for rendering.
		ViewStates.Empty();

		return nullptr;
	}

	// Do not create or access ViewState for ViewIndex outside the configured range.
	const uint32 MaxViewIndex = FMath::Max(0, Configuration->GetRenderFrameSettings().GetViewPerViewportAmount());
	if (ViewIndex >= MaxViewIndex)
	{
		return nullptr;
	}

	int32 RequiredAmount = (int32)ViewIndex - ViewStates.Num() + 1;
	if (RequiredAmount > 0)
	{
		ViewStates.AddDefaulted(RequiredAmount);
	}

	if (!ViewStates[ViewIndex].IsValid())
	{
		const UWorld* CurrentWorld = Configuration->GetCurrentWorld();
		const EShaderPlatform ShaderPlatform = CurrentWorld ? CurrentWorld->GetShaderPlatform() : GMaxRHIShaderPlatform;

		ViewStates[ViewIndex] = MakeShared<FDisplayClusterViewport_ViewState, ESPMode::ThreadSafe>(ShaderPlatform);
	}

	return ViewStates[ViewIndex];
}