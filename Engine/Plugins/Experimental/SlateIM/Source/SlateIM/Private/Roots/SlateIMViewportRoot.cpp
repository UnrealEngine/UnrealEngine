// Copyright Epic Games, Inc. All Rights Reserved.


#if WITH_ENGINE
#include "SlateIMViewportRoot.h"

#if WITH_EDITOR
#include "IAssetViewport.h"
#endif
#include "SlateIM.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#endif


#if WITH_ENGINE
FSlateIMViewportRoot::FSlateIMViewportRoot(UGameViewportClient* InGameViewport)
	: GameViewport(InGameViewport)
{
	ensure(InGameViewport);
}

FSlateIMViewportRoot::FSlateIMViewportRoot(ULocalPlayer* InLocalPlayer)
	: GameViewport(InLocalPlayer ? InLocalPlayer->ViewportClient : nullptr)
	, LocalPlayer(InLocalPlayer)
{
	ensure(InLocalPlayer);
	ensure(GameViewport.IsValid());
}

#if WITH_EDITOR
FSlateIMViewportRoot::FSlateIMViewportRoot(TSharedPtr<IAssetViewport> InAssetViewport)
	: AssetViewport(InAssetViewport)
{
	ensure(InAssetViewport);
}
#endif // WITH_EDITOR

FSlateIMViewportRoot::~FSlateIMViewportRoot()
{
	if (ViewportCanvas)
	{
#if WITH_EDITOR
		if (TSharedPtr<IAssetViewport> AssetViewportPinned = AssetViewport.Pin())
		{
			AssetViewportPinned->RemoveOverlayWidget(ViewportCanvas.ToSharedRef());
		}
		else
#endif // WITH_EDITOR
		if (GameViewport.IsValid())
		{
			if (LocalPlayer.IsValid())
			{
				GameViewport->RemoveViewportWidgetForPlayer(LocalPlayer.Get(), ViewportCanvas.ToSharedRef());
			}
			else
			{
				GameViewport->RemoveGameLayerWidget(ViewportCanvas.ToSharedRef());
			}
		}
	}
}

void FSlateIMViewportRoot::UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData)
{
	if (Slot)
	{
		Slot->AttachWidget(Child);
	}
}

void FSlateIMViewportRoot::UpdateViewport(const SlateIM::FViewportRootLayout& Layout)
{
	if (!ViewportCanvas)
	{
		ViewportCanvas =
			SNew(SConstraintCanvas)
			+ SConstraintCanvas::Slot()
			.Anchors(Layout.Anchors)
			.Alignment(Layout.Alignment)
			.Expose(Slot);
		
#if WITH_EDITOR
		if (TSharedPtr<IAssetViewport> AssetViewportPinned = AssetViewport.Pin())
		{
			AssetViewportPinned->AddOverlayWidget(ViewportCanvas.ToSharedRef());
		}
		else
#endif // WITH_EDITOR
		if (GameViewport.IsValid())
		{
			int ZOrder = 10;
			if (LocalPlayer.IsValid())
			{
				GameViewport->AddViewportWidgetForPlayer(LocalPlayer.Get(), ViewportCanvas.ToSharedRef(), ZOrder);
			}
			else
			{
				GameViewport->AddGameLayerWidget(ViewportCanvas.ToSharedRef(), ZOrder);
			}
		}
	}
	else
	{
		Slot->SetAnchors(Layout.Anchors);
		Slot->SetAlignment(Layout.Alignment);
	}
	
	if (Layout.Size.IsSet())
	{
		Slot->SetAutoSize(false);
		Slot->SetOffset(FMargin(Layout.Offset.X, Layout.Offset.Y, Layout.Size->X, Layout.Size->Y));
	}
	else
	{
		Slot->SetAutoSize(true);
		Slot->SetOffset(Layout.Offset);
	}
}
#endif // WITH_ENGINE
