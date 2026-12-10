// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

void FDisplayClusterViewport::ReleaseViewStates()
{
	check(IsInGameThread());

	ViewStates.Empty();
}

FSceneViewStateInterface* FDisplayClusterViewport::GetOrCreateViewStateInterface(uint32 InViewIndex)
{
	check(IsInGameThread());

	// ViewStates live only while the nDisplay scene is open: HandleEndScene() -> OnHandleEndScene() releases them.
	// Do not create them outside an open scene, otherwise they would outlive the scene (and its world) until the next end scene.
	// Nothing to release here: ending the scene already did it.
	if (!Configuration->IsSceneOpened())
	{
		// No current world: the scene has ended or the world was destroyed.
		// The ViewStates belong to that world and cannot be reused, so release them.
		ReleaseViewStates();
		
		return nullptr;
	}

	if(!ShouldUseViewStates())
	{
		// Release ViewState resources if they are not used for rendering.
		ReleaseViewStates();

		return nullptr;
	}

	// ViewStates are bound to the current UWorld from IDisplayClusterViewportConfiguration.
	// FDisplayClusterDeviceBase::GetExternalViewState() rejects requests for any other world,
	// so this never re-creates them for a foreign world.
	// Not null: IsSceneOpened() above already requires a current world.
	UWorld* CurrentWorld = Configuration->GetCurrentWorld();

	// One ViewState per view of this viewport (e.g. 1 for mono, 2 for stereo).
	// When the view layout changes, the existing ViewStates belong to different views, so reset all of them before resizing.
	const int32 MaxViewIndex = FMath::Max(0, Configuration->GetRenderFrameSettings().GetViewPerViewportAmount());
	if (ViewStates.Num() != MaxViewIndex)
	{
		ReleaseViewStates();
		ViewStates.SetNum(MaxViewIndex);
	}

	// Do not create or access ViewState for ViewIndex outside the configured range.
	// Out-of-range requests are rejected rather than clamped, so two views never share one ViewState.
	const int32 ViewIndex = static_cast<int32>(InViewIndex);
	if (ViewStates.IsValidIndex(ViewIndex))
	{
		return ViewStates[ViewIndex].GetForWorld(CurrentWorld);
	}

	// ViewIndex is outside the configured range.
	return nullptr;
}