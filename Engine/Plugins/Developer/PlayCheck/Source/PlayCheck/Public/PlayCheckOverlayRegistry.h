// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Visibility.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API PLAYCHECK_API

class SWidget;
class UGameViewportClient;

// The PlayCheck on-screen overlays a saved frame must leave out, and the one mechanism that leaves them out.
// This is the contract PlayCheck's live input display builds on, and it fixes how that display is drawn:
//
//   - Every PlayCheck on-screen overlay is a Slate widget registered here for its OWN player's viewport
//     client, usually added through UGameViewportClient::AddViewportWidgetContent. One player's overlay is
//     registered against that player's viewport client and is never touched when another player is filmed.
//   - A Fixed or Dilation frame with show-UI on is read from the player's window as it presents that frame,
//     cropped to the game viewport widget (FPlayCheckWindowFrameReader); nothing is redrawn for it. Every overlay
//     registered for the filmed viewport client is hidden (FScopedHideOverlays: EVisibility::Hidden, so it skips
//     paint but keeps its layout and desired size) from the tick the frame falls due until the next tick, by
//     which time the window has painted it, then put back as it was. The frame keeps the 3D view, the HUD
//     canvas, the game's own UMG and the debug canvas.
//   - Anything drawn through the HUD canvas or the debug-draw service (UDebugDrawService) is part of the
//     viewport's own draw, built before the screenshot; it cannot be left out of saved frames without also
//     vanishing from the screen. A PlayCheck overlay must therefore never be drawn that way.
//   - A show-UI-off frame is read from the viewport's render target, which holds no Slate at all, so nothing
//     is hidden there.
//   - A Realtime capture is deliberately left alone: with show-UI it records the backbuffer as presented,
//     overlays included, and without it composites the live input display's Deck into the render target it films.
//
// While it is hidden the registry owns the widget's visibility: it records the value the widget had and
// sets that value back, so an overlay must not bind its Visibility attribute to a delegate -- the restore
// would replace the binding with the value it read. The paint a frame is read from is the one on screen, so a
// registered overlay is off screen for every frame a show-UI capture reads: for the whole run of one that reads
// every frame.
class FPlayCheckOverlayRegistry
{
public:
	FPlayCheckOverlayRegistry() = default;

	FPlayCheckOverlayRegistry(const FPlayCheckOverlayRegistry&) = delete;
	FPlayCheckOverlayRegistry& operator=(const FPlayCheckOverlayRegistry&) = delete;

	// Registers Widget as a PlayCheck overlay shown in ViewportClient's viewport. Registering a widget again
	// moves it to the viewport client named last. Both are held weakly, so a widget or viewport that goes
	// away drops out on its own.
	UE_API void RegisterOverlay(const UGameViewportClient& ViewportClient, const TSharedRef<SWidget>& Widget);

	// Forgets Widget. Removing it from the viewport is the caller's job.
	UE_API void UnregisterOverlay(const TSharedRef<SWidget>& Widget);

	// Hides every overlay registered for one viewport client for as long as it lives, and puts back the
	// visibility each one had when it is destroyed. Hold it across exactly the paint a frame is read from. The
	// hidden widgets are held strongly for the scope, so one dropped from its viewport meanwhile is still put back.
	class FScopedHideOverlays
	{
	public:
		UE_API explicit FScopedHideOverlays(const UGameViewportClient& ViewportClient);
		UE_API ~FScopedHideOverlays();

		FScopedHideOverlays(const FScopedHideOverlays&) = delete;
		FScopedHideOverlays& operator=(const FScopedHideOverlays&) = delete;

	private:
		struct FHiddenOverlay
		{
			TSharedRef<SWidget> Widget;
			EVisibility RecordedVisibility;
		};
		TArray<FHiddenOverlay> HiddenOverlays;
	};

private:
	struct FOverlayEntry
	{
		TWeakObjectPtr<const UGameViewportClient> ViewportClient;
		TWeakPtr<SWidget> Widget;
	};

	// Drops every entry whose widget or viewport client has gone.
	void PruneDeadEntries();

	TArray<FOverlayEntry> Entries;
};

#undef UE_API
