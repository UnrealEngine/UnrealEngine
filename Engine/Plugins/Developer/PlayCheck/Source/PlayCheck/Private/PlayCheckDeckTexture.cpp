// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckDeckTexture.h"
#include "PlayCheckInputBurnIn.h"
#include "PlayCheckModule.h"
#include "Algo/Compare.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"

TUniquePtr<FPlayCheckDeckTexture> FPlayCheckDeckTexture::Create()
{
	check(IsInGameThread());
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		UE_LOGF(LogPlayCheck, Log, "input display: nothing can render here (CanEverRender=%d, Slate=%d), so no Deck is drawn into Realtime frames",
			FApp::CanEverRender() ? 1 : 0, FSlateApplication::IsInitialized() ? 1 : 0);
		return nullptr;
	}
	TUniquePtr<FPlayCheckDeckTexture> DeckTexture(new FPlayCheckDeckTexture());
	DeckTexture->Deck = SNew(SPlayCheckInputDeck);
	// Gamma-corrected into a non-sRGB 8-bit target, as Slate draws into a window's backbuffer, cleared to transparent.
	DeckTexture->WidgetRenderer = new FWidgetRenderer(/*bUseGammaCorrection*/ true, /*bInClearTarget*/ true);
	return DeckTexture;
}

FPlayCheckDeckTexture::~FPlayCheckDeckTexture()
{
	check(IsInGameThread());
	if (WidgetRenderer != nullptr)
	{
		BeginCleanup(WidgetRenderer);
		WidgetRenderer = nullptr;
	}
}

bool FPlayCheckDeckTexture::Update(const TConstArrayView<FPlayCheckDeckControl> Controls, const FPlayCheckDeckSettings& Settings,
	const FPlayCheckDeckViewState& ViewState, const FIntPoint FrameSize)
{
	check(IsInGameThread());
	const bool bContentChanged = !bContentSet || FrameSize != DrawnFrameSize || Settings != DrawnSettings || !Algo::Compare(Controls, DrawnControls);
	if (!bContentChanged && UE::PlayCheck::IsSameDeckViewState(ViewState, DrawnViewState))
	{
		return false;
	}

	if (bContentChanged)
	{
		const FPlayCheckDeckLayout Layout = UE::PlayCheck::BuildDeckLayout(Controls, FVector2f(FrameSize), Settings);
		const FIntPoint NewSize(FMath::Max(1, FMath::CeilToInt32(Layout.Size.X)), FMath::Max(1, FMath::CeilToInt32(Layout.Size.Y)));
		Deck->SetContent(Layout, Controls, Settings);
		if (!RenderTarget.IsValid() || NewSize != Size)
		{
			// A new target rather than a resize: the recorder's render thread may still be blending the old one, which it
			// holds by its RHI texture until it is handed this one.
			UTextureRenderTarget2D* const NewTarget = NewObject<UTextureRenderTarget2D>();
			NewTarget->ClearColor = FLinearColor::Transparent;
			NewTarget->InitCustomFormat(NewSize.X, NewSize.Y, PF_B8G8R8A8, /*bForceLinearGamma*/ true);
			NewTarget->UpdateResourceImmediate(true);
			RenderTarget.Reset(NewTarget);
		}
		Size = NewSize;
		const FVector2f DeckOrigin = UE::PlayCheck::ComputeDeckOrigin(Settings.Anchor, Settings.Offset, FVector2f(Size), FVector2f(FrameSize));
		Origin = FIntPoint(FMath::RoundToInt32(DeckOrigin.X), FMath::RoundToInt32(DeckOrigin.Y));
		bContentSet = true;
		DrawnControls = Controls;
		DrawnSettings = Settings;
		DrawnFrameSize = FrameSize;
		UE_LOGF(LogPlayCheck, Log, "input display: the Realtime frames' Deck holds %d control(s), %dx%d at %ls in a %dx%d frame, %d chip row(s)",
			Controls.Num(), Size.X, Size.Y, *Origin.ToString(), FrameSize.X, FrameSize.Y, Layout.ChipRows);
	}

	Deck->SetViewState(ViewState);
	WidgetRenderer->DrawWidget(RenderTarget.Get(), Deck.ToSharedRef(), 1.0f, FVector2D(Size), 0.0f);
	DrawnViewState = ViewState;
	return true;
}

FTextureRenderTargetResource* FPlayCheckDeckTexture::GetResource() const
{
	return RenderTarget.IsValid() ? RenderTarget->GameThread_GetRenderTargetResource() : nullptr;
}
