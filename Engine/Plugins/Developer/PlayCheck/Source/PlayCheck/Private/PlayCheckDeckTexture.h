// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SPlayCheckInputDeck.h"
#include "UObject/StrongObjectPtr.h"

class FTextureRenderTargetResource;
class FWidgetRenderer;
class UTextureRenderTarget2D;

// The live input display's Deck drawn offscreen on the GPU, for the render-target Realtime recorder to blend into its frames.
// The render target holds no Slate overlay, so the recorder composites this texture where the overlay would sit. Slate draws
// it gamma-corrected into a non-sRGB 8-bit target, premultiplied as it blends into a window's backbuffer, so a One /
// InvSrcAlpha blend over the frame reproduces the live display. It is drawn only when what it shows changed and never read
// back. Game thread only.
class FPlayCheckDeckTexture
{
public:
	// Null when nothing can render here (FApp::CanEverRender() is false, or Slate is not up).
	static TUniquePtr<FPlayCheckDeckTexture> Create();

	~FPlayCheckDeckTexture();

	FPlayCheckDeckTexture(const FPlayCheckDeckTexture&) = delete;
	FPlayCheckDeckTexture& operator=(const FPlayCheckDeckTexture&) = delete;

	// Lays the Deck out against FrameSize and draws it, only when the controls, the settings or the frame size changed since
	// the last draw, or the view state did (UE::PlayCheck::IsSameDeckViewState). True when it drew.
	bool Update(TConstArrayView<FPlayCheckDeckControl> Controls, const FPlayCheckDeckSettings& Settings, const FPlayCheckDeckViewState& ViewState,
		FIntPoint FrameSize);

	// The target the last draw went to; null before the first. Replaced when the Deck's size changes.
	FTextureRenderTargetResource* GetResource() const;

	// The Deck's size in pixels, and its top-left corner in the frame, as the Fixed burn-in's stamp pass places it.
	FIntPoint GetSize() const { return Size; }
	FIntPoint GetOrigin() const { return Origin; }

private:
	FPlayCheckDeckTexture() = default;

	// Released through BeginCleanup: the render thread may still hold its Slate renderer.
	FWidgetRenderer* WidgetRenderer = nullptr;
	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
	TSharedPtr<SPlayCheckInputDeck> Deck;

	// What the last draw showed.
	bool bContentSet = false;
	TArray<FPlayCheckDeckControl> DrawnControls;
	FPlayCheckDeckSettings DrawnSettings;
	FIntPoint DrawnFrameSize = FIntPoint::ZeroValue;
	FPlayCheckDeckViewState DrawnViewState;

	FIntPoint Size = FIntPoint::ZeroValue;
	FIntPoint Origin = FIntPoint::ZeroValue;
};
