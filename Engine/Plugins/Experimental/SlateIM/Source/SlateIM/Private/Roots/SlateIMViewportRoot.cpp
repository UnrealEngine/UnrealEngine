// Copyright Epic Games, Inc. All Rights Reserved.


#include "SlateIMViewportRoot.h"

#if WITH_EDITOR
#include "IAssetViewport.h"
#endif
#if WITH_ENGINE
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

void FSlateIMViewportRoot::UpdateRoot(const FStringView& Title, FVector2f Offset, FVector2f Size)
{
	if (!ViewportCanvas)
	{
		ViewportCanvas =
			SNew(SConstraintCanvas)
			+ SConstraintCanvas::Slot()
			.Offset(Offset)
			.AutoSize(true)
			.Anchors(FAnchors(0.f, 0.f, Size.X, Size.Y))
			.Alignment(FVector2D(.0f, .0f))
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
		Slot->SetOffset(Offset);
		Slot->SetAnchors(FAnchors(0.f, 0.f, Size.X, Size.Y));
	}
}

void FSlateIMViewportRoot::UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData)
{
	if (Slot)
	{
		Slot->AttachWidget(Child);
	}
}
#endif // WITH_ENGINE
