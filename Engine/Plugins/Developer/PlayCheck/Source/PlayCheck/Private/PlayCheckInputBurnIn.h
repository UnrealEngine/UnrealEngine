// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SPlayCheckInputDeck.h"
#include "UObject/StrongObjectPtr.h"

class FWidgetRenderer;
class UTextureRenderTarget2D;

// The Deck burned into saved Fixed and Dilation frames: the live display's own widget, rendered offscreen
// once per distinct view state and composited into each frame by the stamp pass. Only the inputs the capture used are shown,
// in display order, laid out once for the whole capture; a change strikes on the frame that first shows it and leaves an
// after-effect counted in saved frames.

// One rendered Deck: premultiplied BGRA, the render target having been cleared to transparent.
struct FPlayCheckDeckImage
{
	TArray<FColor> Pixels;
	FIntPoint Size = FIntPoint::ZeroValue;
};

// One record entry a burned control shows. ReachingKey is set only for a game reading.
struct FPlayCheckBurnedInput
{
	int32 InputIndex = INDEX_NONE;
	FString ReachingKey;
};

// The controls a burn-in draws, and the record entries each one shows: InputsByControl is parallel to Controls.
struct FPlayCheckBurnedDeck
{
	TArray<FPlayCheckDeckControl> Controls;
	TArray<TArray<FPlayCheckBurnedInput>> InputsByControl;
};

namespace UE::PlayCheck
{
	// The Deck's state on one saved frame, one control per Deck control, each folded from its inputs as live
	// (FoldDeckControlState). Per input: held and value from the held span, or from the press when the frame shows a carried
	// tap; Strike 1 on a frame that first shows a press or change of the input; AfterEffect 1 on a frame that first shows
	// only its release (a release does not strike, as live), and 1 - Age / (AfterEffectFrames + 1) for an Age of
	// 1..AfterEffectFrames saved frames since its last event; between when an event shown is from an unsaved frame or the
	// frame shows a carried tap; unregistered from the frame. KeyCaption from the held readings, a carried tap counting as
	// held.
	FPlayCheckDeckViewState MakeBurnedViewState(const FPlayCheckBurnedDeck& Deck, const FPlayCheckInputFrameState& Frame, int32 AfterEffectFrames);

	// The controls for the used inputs, from the record's descriptions only, so any channel's inputs are burned in, folded
	// as the live display folds them: a driven key that reaches an action is dropped, entries that are the same input by
	// path (an action's injected and reading entries) share a control, and a key that reaches nothing gets its own.
	// Labelled as the live display labels them.
	FPlayCheckBurnedDeck MakeBurnedDeck(const FPlayCheckPlayerInputRecord& Record, TConstArrayView<int32> UsedInputs, EPlayCheckInputLabelStyle LabelStyle);

	// Premultiplied over: each destination channel becomes source + destination * (1 - source alpha). Clipped to the frame
	// on every edge, so an image placed partly or wholly outside it writes only inside.
	void CompositeDeckImage(TArray<FColor>& FramePixels, int32 FrameWidth, int32 FrameHeight, const FPlayCheckDeckImage& Image, FIntPoint Origin);

	// A view state's hash with each value quantised to the hundredth the caption prints and the strike and after-effect to
	// 1/256, so equal states hash equal; the key caption is compared exactly.
	uint32 HashDeckViewState(const FPlayCheckDeckViewState& ViewState);

	// Whether two view states are equal at the hash's quantisation.
	bool IsSameDeckViewState(const FPlayCheckDeckViewState& First, const FPlayCheckDeckViewState& Second);

	// capture.InputDisplay.BurnInRendersPerTick, clamped to 1..64.
	int32 GetBurnInRendersPerTick();
}

// Renders the Deck offscreen through FWidgetRenderer and reads it back. Game thread only.
class FPlayCheckDeckRenderer
{
public:
	// Null when nothing can render here (FApp::CanEverRender() is false, or Slate is not up).
	static TUniquePtr<FPlayCheckDeckRenderer> Create(const FPlayCheckDeckLayout& Layout, TConstArrayView<FPlayCheckDeckControl> Controls,
		const FPlayCheckDeckSettings& Settings);

	~FPlayCheckDeckRenderer();

	FPlayCheckDeckRenderer(const FPlayCheckDeckRenderer&) = delete;
	FPlayCheckDeckRenderer& operator=(const FPlayCheckDeckRenderer&) = delete;

	// Draws the Deck at ViewState and reads the pixels back, waiting for the render thread.
	FPlayCheckDeckImage Render(const FPlayCheckDeckViewState& ViewState);

	FIntPoint GetSize() const { return Size; }

private:
	FPlayCheckDeckRenderer() = default;

	// Released through BeginCleanup: the render thread may still hold its Slate renderer.
	FWidgetRenderer* WidgetRenderer = nullptr;
	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
	TSharedPtr<SPlayCheckInputDeck> Deck;
	FIntPoint Size = FIntPoint::ZeroValue;
};
