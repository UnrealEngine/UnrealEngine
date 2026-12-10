// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SlidingPanelAreaStyle.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateImageBrush.h"
#include "Misc/Paths.h"
#include "Styling/StyleColors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SlidingPanelAreaStyle)

const FName FSlidingPanelAreaStyle::TypeName(TEXT("FSlidingPanelAreaStyle"));

FSlidingPanelAreaStyle::FSlidingPanelAreaStyle()
	: PanelBrush(FSlateColorBrush(FStyleColors::Panel))
	// The scroll box edge shadow, stretched as an image so its falloff spans the whole shadow width. Tinted so even the
	// darkest edge stays translucent.
	, PanelShadowBrush(FSlateImageBrush(
		FPaths::EngineContentDir() / TEXT("Slate/Common/ScrollBoxShadowRight.png"),
		FVector2f(8.0f, 16.0f),
		FLinearColor(0.0f, 0.0f, 0.0f, 0.6f)))
	// Matches the highlighted handle of the default splitter style.
	, ResizeHighlightBrush(FSlateColorBrush(FStyleColors::Secondary))
{
}

void FSlidingPanelAreaStyle::GetResources(TArray<const FSlateBrush*>& OutBrushes) const
{
	OutBrushes.Add(&PanelBrush);
	OutBrushes.Add(&PanelShadowBrush);
	OutBrushes.Add(&ResizeHighlightBrush);
}

const FSlidingPanelAreaStyle& FSlidingPanelAreaStyle::GetDefault()
{
	static FSlidingPanelAreaStyle Default;
	return Default;
}
