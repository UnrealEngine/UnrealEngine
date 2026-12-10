// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitDragReorderableTileView.h"

#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"

namespace UE::Audio::WidgetToolkit
{
	int32 DrawTileDropIndicator(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, EHorizontalAlignment InHorizontalAlignment)
	{
		// A solid line from the core style, which a game has too; the editor's dotted line brush is editor-only.
		constexpr float IndicatorWidth = 2.0f;

		const FVector2f TileSize = InAllottedGeometry.GetLocalSize();

		float IndicatorOffsetX = 0.0f;

		switch (InHorizontalAlignment)
		{
			case HAlign_Center:
				IndicatorOffsetX = 0.5f * (TileSize.X - IndicatorWidth);
				break;

			case HAlign_Right:
				IndicatorOffsetX = TileSize.X - IndicatorWidth;
				break;

			default:
				break;
		}

		const FGeometry IndicatorGeometry = InAllottedGeometry.MakeChild(FVector2f(IndicatorWidth, TileSize.Y), FSlateLayoutTransform(FVector2f(IndicatorOffsetX, 0.0f)));

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			InLayerId,
			IndicatorGeometry.ToPaintGeometry(),
			FCoreStyle::Get().GetBrush("WhiteBrush"),
			ESlateDrawEffect::None,
			FStyleColors::Select.GetSpecifiedColor() * InWidgetStyle.GetColorAndOpacityTint());

		return InLayerId + 1;
	}
}
