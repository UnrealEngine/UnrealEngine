// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckViewportSizing.h"

#include "Engine/GameViewportClient.h"
#include "PlayCheckModule.h"
#include "Rendering/RenderingCommon.h"
#include "Slate/SceneViewport.h"

namespace UE::PlayCheck
{
	EViewportSizing ClassifyViewportSizing(const UGameViewportClient& ViewportClient)
	{
		const FSceneViewport* const SceneViewport = ViewportClient.GetGameViewport();
		if (SceneViewport == nullptr)
		{
			return EViewportSizing::NoSceneViewport;
		}
		// FSceneViewport keeps UseSeparateRenderTarget private; ISlateViewport has it public. Without a separate target the
		// viewport is the window's backbuffer, and SetFixedViewportSize would resize the window's swapchain.
		return static_cast<const ISlateViewport&>(*SceneViewport).UseSeparateRenderTarget()
			? EViewportSizing::Sizable
			: EViewportSizing::DrawsToWindow;
	}

	FViewportSizeOverride::FViewportSizeOverride(UGameViewportClient& InViewportClient, const FIntPoint InSize, const int32 InPlayerNumber)
		: ViewportClient(&InViewportClient)
		, Size(InSize)
		, PlayerNumber(InPlayerNumber)
	{
		check(ClassifyViewportSizing(InViewportClient) == EViewportSizing::Sizable);
		check(Size.X > 0 && Size.Y > 0);
		FSceneViewport* const SceneViewport = InViewportClient.GetGameViewport();
		bPriorFixedSize = SceneViewport->HasFixedSize();
		PriorSize = SceneViewport->GetSizeXY();
		SceneViewport->SetFixedViewportSize(Size.X, Size.Y);
		const FIntPoint AppliedRenderSize = SceneViewport->GetSizeXY();
		if (AppliedRenderSize != Size)
		{
			// The engine sets the fixed flag before it looks for the window to resize, and a fixed viewport is never resized
			// by its paint, so without a window it would stay at its old size for the whole capture.
			SceneViewport->SetFixedViewportSize(bPriorFixedSize ? PriorSize.X : 0, bPriorFixedSize ? PriorSize.Y : 0);
			UE_LOGF(LogPlayCheck, Warning,
				"Player %d's viewport could not be fixed at %dx%d (it still reports %dx%d: no window was found to resize it), so this capture films it at its own size",
				PlayerNumber, Size.X, Size.Y, AppliedRenderSize.X, AppliedRenderSize.Y);
			return;
		}
		bApplied = true;
		UE_LOGF(LogPlayCheck, Log,
			"Player %d's viewport fixed at %dx%d for the capture (it rendered at %dx%d%ls)",
			PlayerNumber, Size.X, Size.Y, PriorSize.X, PriorSize.Y, bPriorFixedSize ? TEXT(", a fixed size set before the capture") : TEXT(""));
	}

	FViewportSizeOverride::~FViewportSizeOverride()
	{
		Restore(TEXT("released"));
	}

	void FViewportSizeOverride::Restore(const TCHAR* const Reason)
	{
		if (!bApplied)
		{
			return;
		}
		bApplied = false;

		UGameViewportClient* const Client = ViewportClient.Get();
		FSceneViewport* const SceneViewport = Client != nullptr ? Client->GetGameViewport() : nullptr;
		if (SceneViewport == nullptr)
		{
			UE_LOGF(LogPlayCheck, Log,
				"Player %d's viewport is gone (%ls), so its %dx%d capture size has nothing to restore", PlayerNumber, Reason, Size.X, Size.Y);
			return;
		}
		const FIntPoint CurrentRenderSize = SceneViewport->GetSizeXY();
		if (!SceneViewport->HasFixedSize() || CurrentRenderSize != Size)
		{
			UE_LOGF(LogPlayCheck, Display,
				"Player %d's viewport is no longer at the capture's %dx%d (%ls, now %dx%d%ls): someone else changed it, so it is left as it is",
				PlayerNumber, Size.X, Size.Y, Reason, CurrentRenderSize.X, CurrentRenderSize.Y,
				SceneViewport->HasFixedSize() ? TEXT(", fixed") : TEXT(""));
			return;
		}
		if (bPriorFixedSize)
		{
			SceneViewport->SetFixedViewportSize(PriorSize.X, PriorSize.Y);
			UE_LOGF(LogPlayCheck, Log,
				"Player %d's viewport restored to the fixed %dx%d it had before the capture (%ls)", PlayerNumber, PriorSize.X, PriorSize.Y, Reason);
		}
		else
		{
			// Back at its own size now rather than at its next paint, which a minimized window never gets, so a capture that
			// follows films that size; the paint after that follows its panel again.
			if (PriorSize.X > 0 && PriorSize.Y > 0)
			{
				SceneViewport->SetFixedViewportSize(PriorSize.X, PriorSize.Y);
			}
			SceneViewport->SetFixedViewportSize(0, 0);
			UE_LOGF(LogPlayCheck, Log,
				"Player %d's viewport released from the capture's %dx%d back to its own size, %dx%d before the capture (%ls)",
				PlayerNumber, Size.X, Size.Y, PriorSize.X, PriorSize.Y, Reason);
		}
	}

	bool FViewportSizeOverride::ChangedRenderSize() const
	{
		return PriorSize != Size;
	}
}
