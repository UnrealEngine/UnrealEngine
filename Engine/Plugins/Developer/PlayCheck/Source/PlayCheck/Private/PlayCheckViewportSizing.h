// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UGameViewportClient;

namespace UE::PlayCheck
{
	// Whether a capture may fix a game viewport's render size.
	enum class EViewportSizing : uint8
	{
		// An FSceneViewport with its own render target (a level-editor or floating PIE viewport): fixing its size changes
		// what the game renders at, and the window shows that picture scaled.
		Sizable,
		// An FSceneViewport that renders straight to its window (-game): fixing its size would resize the window's
		// swapchain, so it is never resized.
		DrawsToWindow,
		// No FSceneViewport to size.
		NoSceneViewport,
	};

	EViewportSizing ClassifyViewportSizing(const UGameViewportClient& ViewportClient);

	// Fixes a Sizable viewport at Size for as long as a capture films it, and puts back what it found: the fixed size
	// someone else had set, or its own size. Restore leaves alone a viewport whose size is no longer the one applied
	// (someone changed it since), and one that is gone.
	class FViewportSizeOverride
	{
	public:
		// PlayerNumber names the viewport in the log.
		FViewportSizeOverride(UGameViewportClient& ViewportClient, const FIntPoint Size, const int32 PlayerNumber);
		~FViewportSizeOverride();

		FViewportSizeOverride(const FViewportSizeOverride&) = delete;
		FViewportSizeOverride& operator=(const FViewportSizeOverride&) = delete;

		// Idempotent; Reason says in the log why the size is restored.
		void Restore(const TCHAR* const Reason);

		// False when the viewport did not take Size (no window was found to resize it): what it had is already put back,
		// and the capture films it at its own size.
		bool IsApplied() const { return bApplied; }

		// True when the viewport rendered at another size before the override, so its temporal history needs to settle.
		bool ChangedRenderSize() const;

		FIntPoint GetSize() const { return Size; }

	private:
		TWeakObjectPtr<UGameViewportClient> ViewportClient;
		const FIntPoint Size;
		const int32 PlayerNumber;
		bool bPriorFixedSize = false;
		FIntPoint PriorSize = FIntPoint::ZeroValue;
		bool bApplied = false;
	};
}
