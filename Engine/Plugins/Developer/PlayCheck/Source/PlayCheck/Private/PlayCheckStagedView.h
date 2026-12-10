// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineBaseTypes.h"
#include "HAL/CriticalSection.h"
#include "Misc/Optional.h"
#include "SceneViewExtension.h"
#include "UObject/WeakObjectPtrTemplates.h"

class ACameraActor;
class APlayerController;
class FViewport;
class ULocalPlayer;
class UObject;
class UWorld;

// Draws a staged camera's view in a player's viewport without making it the player's view target. The camera manager,
// APlayerController::GetPlayerViewPoint and everything that aims through them keep the player's own camera, so a staged
// shot does not turn the player's shots and throws toward the lens. The staged view is an observer's: primitives only
// their owner sees are hidden, and those their owner never sees are drawn.
class FPlayCheckStagedView final : public FSceneViewExtensionBase
{
public:
	FPlayCheckStagedView(const FAutoRegister& AutoRegister);
	virtual ~FPlayCheckStagedView() override;

	// Draws Controller's viewport from Camera until Owner unstages it; Owner stages one player at a time, and staging again
	// replaces its last one.
	void Stage(const UObject& Owner, APlayerController& Controller, ACameraActor& Camera);
	void Unstage(const UObject& Owner);

	// Whether Owner's staged view has been drawn in this engine frame. Unset when nothing can draw it: Owner stages nothing,
	// or its player has no viewport.
	TOptional<bool> HasDrawnThisFrame(const UObject& Owner) const;

	// Stops every callback into this extension and stages nothing more, for the module's shutdown: a frame still being
	// released can hold the extension past it.
	void Shutdown();

	// While one is alive, ULocalPlayer::GetProjectionData sees the staged view. Outside the game viewport's draw a projection
	// otherwise keeps the player's camera, so gameplay that deprojects the screen aims as the player does.
	class FScopedProjectionRead
	{
	public:
		explicit FScopedProjectionRead(FPlayCheckStagedView& InStagedView);
		~FScopedProjectionRead();

	private:
		FPlayCheckStagedView& StagedView;
	};

	//~ ISceneViewExtension
	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override;
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override;
	virtual void SetupViewPoint(APlayerController* Player, FMinimalViewInfo& InViewInfo) override;
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override;

protected:
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;

private:
	struct FStagedPlayer
	{
		const UObject* Owner = nullptr;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<ACameraActor> Camera;
		// The local player Controller had when staged, which keeps it if Controller hands it to another (a debug camera).
		TWeakObjectPtr<ULocalPlayer> LocalPlayer;
		// The view's temporal history (TSR, motion blur) belongs to the player's camera until the first staged frame that
		// renders cuts it.
		bool bCutPending = true;
		// Set when this frame's views of the player are set up, spent when their family renders.
		bool bViewSetUp = false;
		uint64 LastDrawnEngineFrame = MAX_uint64;
	};

	// The viewport Controller's local player draws in now, or null.
	static const FViewport* GetLiveViewport(const FStagedPlayer& StagedPlayer);
	bool IsOverriding() const;
	void RefreshStagedViewports();
	void OnWorldTickStart(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void OnViewportRendered(FViewport* Viewport);

	TArray<FStagedPlayer> StagedPlayers;

	// IsActiveThisFrame can be asked off the game thread, so it reads the staged players' viewports from this copy, refreshed on
	// every world tick and on every stage and unstage.
	mutable FCriticalSection StagedViewportsLock;
	TArray<const FViewport*> StagedViewports;

	// Between SetupViewFamily and BeginRenderViewFamily a staged player's viewport is building views it will render, the one
	// time its players' view points are read to draw rather than to aim.
	bool bDrawingGameView = false;
	int32 ProjectionReadCount = 0;
	FDelegateHandle WorldTickStartHandle;
	FDelegateHandle ViewportRenderedHandle;
};
