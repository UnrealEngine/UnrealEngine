// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckStagedView.h"
#include "PlayCheckModule.h"
#include "Algo/AnyOf.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "SceneViewExtensionContext.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

FPlayCheckStagedView::FPlayCheckStagedView(const FAutoRegister& AutoRegister)
	: FSceneViewExtensionBase(AutoRegister)
{
	WorldTickStartHandle = FWorldDelegates::OnWorldTickStart.AddRaw(this, &FPlayCheckStagedView::OnWorldTickStart);
	ViewportRenderedHandle = UGameViewportClient::OnViewportRendered().AddRaw(this, &FPlayCheckStagedView::OnViewportRendered);
}

FPlayCheckStagedView::~FPlayCheckStagedView()
{
	Shutdown();
}

void FPlayCheckStagedView::Shutdown()
{
	FWorldDelegates::OnWorldTickStart.Remove(WorldTickStartHandle);
	UGameViewportClient::OnViewportRendered().Remove(ViewportRenderedHandle);
	WorldTickStartHandle.Reset();
	ViewportRenderedHandle.Reset();
	StagedPlayers.Reset();
	RefreshStagedViewports();
}

void FPlayCheckStagedView::Stage(const UObject& Owner, APlayerController& Controller, ACameraActor& Camera)
{
	check(IsInGameThread());
	StagedPlayers.RemoveAll([&Owner](const FStagedPlayer& StagedPlayer) { return StagedPlayer.Owner == &Owner; });
	FStagedPlayer& StagedPlayer = StagedPlayers.AddDefaulted_GetRef();
	StagedPlayer.Owner = &Owner;
	StagedPlayer.Controller = &Controller;
	StagedPlayer.Camera = &Camera;
	StagedPlayer.LocalPlayer = Controller.GetLocalPlayer();
	RefreshStagedViewports();
	// A player with no viewport (a headless run, an automation test's bare controller) has nothing to draw the shot in; it
	// stays staged, so the shot's bookkeeping holds, and draws nowhere.
	if (GetLiveViewport(StagedPlayer) == nullptr)
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckStagedView: '%ls' has no viewport, so nothing draws its staged view", *Controller.GetName());
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckStagedView: '%ls' draws from '%ls' (controller id %d); its view target stays '%ls'",
		*Controller.GetName(), *Camera.GetName(), StagedPlayer.LocalPlayer.IsValid() ? StagedPlayer.LocalPlayer->GetControllerId() : INDEX_NONE,
		*GetNameSafe(Controller.GetViewTarget()));
}

void FPlayCheckStagedView::Unstage(const UObject& Owner)
{
	check(IsInGameThread());
	for (int32 StagedIndex = StagedPlayers.Num() - 1; StagedIndex >= 0; --StagedIndex)
	{
		const FStagedPlayer& StagedPlayer = StagedPlayers[StagedIndex];
		if (StagedPlayer.Owner != &Owner)
		{
			continue;
		}
		// The first frame back on the player's camera starts its history over, as the first staged frame did. The cut goes to
		// the controller the local player has now, which is the one its viewport reads.
		const ULocalPlayer* const LocalPlayer = StagedPlayer.LocalPlayer.Get();
		APlayerController* const ViewingController = LocalPlayer != nullptr && LocalPlayer->PlayerController != nullptr
			? LocalPlayer->PlayerController.Get() : StagedPlayer.Controller.Get();
		if (ViewingController != nullptr && ViewingController->PlayerCameraManager != nullptr)
		{
			ViewingController->PlayerCameraManager->SetGameCameraCutThisFrame();
		}
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckStagedView: '%ls' draws from its own camera again", *GetNameSafe(ViewingController));
		StagedPlayers.RemoveAt(StagedIndex);
	}
	RefreshStagedViewports();
}

TOptional<bool> FPlayCheckStagedView::HasDrawnThisFrame(const UObject& Owner) const
{
	check(IsInGameThread());
	const FStagedPlayer* const StagedPlayer = StagedPlayers.FindByPredicate([&Owner](const FStagedPlayer& Candidate) { return Candidate.Owner == &Owner; });
	if (StagedPlayer == nullptr || GetLiveViewport(*StagedPlayer) == nullptr)
	{
		return TOptional<bool>();
	}
	return StagedPlayer->LastDrawnEngineFrame == GFrameCounter;
}

FPlayCheckStagedView::FScopedProjectionRead::FScopedProjectionRead(FPlayCheckStagedView& InStagedView)
	: StagedView(InStagedView)
{
	check(IsInGameThread());
	++StagedView.ProjectionReadCount;
}

FPlayCheckStagedView::FScopedProjectionRead::~FScopedProjectionRead()
{
	--StagedView.ProjectionReadCount;
}

void FPlayCheckStagedView::SetupViewFamily(FSceneViewFamily& InViewFamily)
{
	check(IsInGameThread());
	// A viewport whose world rendering is disabled still builds its players' views but renders none, and its HUD and UI then
	// project as the player; the gate stays shut for it.
	bDrawingGameView = Algo::AnyOf(StagedPlayers, [&InViewFamily](const FStagedPlayer& StagedPlayer)
	{
		const APlayerController* const Controller = StagedPlayer.Controller.Get();
		const ULocalPlayer* const LocalPlayer = Controller != nullptr ? Controller->GetLocalPlayer() : nullptr;
		return LocalPlayer != nullptr && LocalPlayer->ViewportClient != nullptr && LocalPlayer->ViewportClient->Viewport == InViewFamily.RenderTarget
			&& !LocalPlayer->ViewportClient->bDisableWorldRendering;
	});
}

void FPlayCheckStagedView::SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)
{
	check(IsInGameThread());
	if (!bDrawingGameView)
	{
		return;
	}
	for (FStagedPlayer& StagedPlayer : StagedPlayers)
	{
		// Matched on the player as it is now, the same player SetupViewPoint gave the staged view point to.
		const ACameraActor* const Camera = StagedPlayer.Camera.Get();
		const APlayerController* const Controller = StagedPlayer.Controller.Get();
		const ULocalPlayer* const LocalPlayer = Controller != nullptr ? Controller->GetLocalPlayer() : nullptr;
		if (Camera == nullptr || LocalPlayer == nullptr || LocalPlayer->ViewportClient == nullptr
			|| InViewFamily.RenderTarget != LocalPlayer->ViewportClient->Viewport || InView.PlayerIndex != LocalPlayer->GetControllerId())
		{
			continue;
		}
		// The renderer tests owner-only primitives against the view's owner, which CalcSceneView took from the view target.
		InView.ViewActor = Camera;
		// What the player's own view hides (its controller's hidden actors, a pawn its camera clipped into) is that view's;
		// an observer sees them.
		InView.HiddenPrimitives.Empty();
		// Every view of the player cuts (a stereo pair shares one player), until a family holding them renders.
		if (StagedPlayer.bCutPending)
		{
			InView.bCameraCut = true;
		}
		StagedPlayer.bViewSetUp = true;
	}
}

void FPlayCheckStagedView::SetupViewPoint(APlayerController* Player, FMinimalViewInfo& InViewInfo)
{
	check(IsInGameThread());
	if (Player == nullptr || !IsOverriding())
	{
		return;
	}
	for (const FStagedPlayer& StagedPlayer : StagedPlayers)
	{
		const ACameraActor* const Camera = StagedPlayer.Camera.Get();
		if (Camera != nullptr && StagedPlayer.Controller.Get() == Player)
		{
			// The whole view the camera manager would have taken from the camera as a view target: pose, lens and post
			// process, without the player camera's first-person projection.
			FMinimalViewInfo StagedViewInfo;
			Camera->GetCameraComponent()->GetCameraView(0.0f, StagedViewInfo);
			InViewInfo = StagedViewInfo;
			return;
		}
	}
}

void FPlayCheckStagedView::BeginRenderViewFamily(FSceneViewFamily& InViewFamily)
{
	check(IsInGameThread());
	bDrawingGameView = false;
	for (FStagedPlayer& StagedPlayer : StagedPlayers)
	{
		if (StagedPlayer.bViewSetUp)
		{
			StagedPlayer.bCutPending = false;
			StagedPlayer.bViewSetUp = false;
			StagedPlayer.LastDrawnEngineFrame = GFrameCounter;
		}
	}
}

bool FPlayCheckStagedView::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	FScopeLock ScopeLock(&StagedViewportsLock);
	return Context.Viewport != nullptr && StagedViewports.Contains(Context.Viewport);
}

const FViewport* FPlayCheckStagedView::GetLiveViewport(const FStagedPlayer& StagedPlayer)
{
	const APlayerController* const Controller = StagedPlayer.Controller.Get();
	const ULocalPlayer* const LocalPlayer = Controller != nullptr ? Controller->GetLocalPlayer() : nullptr;
	return LocalPlayer != nullptr && LocalPlayer->ViewportClient != nullptr ? LocalPlayer->ViewportClient->Viewport : nullptr;
}

bool FPlayCheckStagedView::IsOverriding() const
{
	return bDrawingGameView || ProjectionReadCount > 0;
}

void FPlayCheckStagedView::RefreshStagedViewports()
{
	// Read from each player as it is now: a viewport can be replaced, or assigned to a player that had none, mid-shot.
	TArray<const FViewport*> LiveViewports;
	for (const FStagedPlayer& StagedPlayer : StagedPlayers)
	{
		if (const FViewport* const Viewport = GetLiveViewport(StagedPlayer))
		{
			LiveViewports.AddUnique(Viewport);
		}
	}
	FScopeLock ScopeLock(&StagedViewportsLock);
	StagedViewports = MoveTemp(LiveViewports);
}

void FPlayCheckStagedView::OnWorldTickStart(UWorld* /*World*/, ELevelTick /*TickType*/, float /*DeltaSeconds*/)
{
	// Backstop: the world's next tick is gameplay again whatever the last draw did.
	bDrawingGameView = false;
	RefreshStagedViewports();
}

void FPlayCheckStagedView::OnViewportRendered(FViewport* /*Viewport*/)
{
	// A draw that renders no world never reaches BeginRenderViewFamily; its views were set up but never drawn.
	bDrawingGameView = false;
	for (FStagedPlayer& StagedPlayer : StagedPlayers)
	{
		StagedPlayer.bViewSetUp = false;
	}
}
