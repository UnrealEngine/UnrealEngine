// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Text/SlateTextHighlightRunRenderer.h"
#include "Rendering/DrawElements.h"
#include "Styling/SlateTypes.h"

FSlateTextHighlightRunRenderer::FSlateTextHighlightRunRenderer()
{

}

int32 FSlateTextHighlightRunRenderer::OnPaint( const FPaintArgs& Args, const FTextLayout::FLineView& Line, const TSharedRef< ISlateRun >& Run, const TSharedRef< ILayoutBlock >& Block, const FTextBlockStyle& DefaultStyle, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const 
{
	// Offset is already in absolute screen space (scroll + margin + justification applied by the caller).
	const FVector2f Location = Block->GetLocation();

	// The block size and offset values are pre-scaled, so we need to account for that when converting the block offsets into paint geometry
	const float InverseScale = Inverse(AllottedGeometry.Scale);

	// ETextJustify::Justify splits highlighted text into word and whitespace blocks that Left lays out as one block:
	// adjacent blocks of the same run, renderer and direction. A brush with rounded corners or a border is drawn across
	// all of them once, including their gaps, by the first of them that the layout paints (it skips culled blocks).
	float BoxLeft = Location.X;
	float BoxRight = Location.X + Block->GetBlockSize().X;
	bool bDrawsBox = true;
	const int32 BlockIndex = Line.BlockJustificationExpansions.IsEmpty() ? INDEX_NONE : Line.FindBlockIndex(Block);
	if (BlockIndex != INDEX_NONE)
	{
		const TSharedPtr< IRunRenderer > BlockRenderer = Block->GetRenderer();
		const TSharedRef< IRun > BlockRun = Block->GetRun();
		const TextBiDi::ETextDirection BlockDirection = Block->GetTextContext().TextDirection;
		auto IsInTheSameBox = [&Line, &BlockRenderer, &BlockRun, BlockDirection](const int32 OtherIndex)
		{
			const TSharedRef< ILayoutBlock >& Other = Line.Blocks[OtherIndex];
			return Other->GetRenderer() == BlockRenderer && Other->GetRun() == BlockRun && Other->GetTextContext().TextDirection == BlockDirection;
		};
		// A justified content block can have a gap before its glyphs, which its box covers too
		auto GetDisplayLeft = [&Line](const int32 OtherIndex)
		{
			return Line.Blocks[OtherIndex]->GetLocation().X - Line.GetBlockGapBefore(OtherIndex);
		};
		// As the layout culls blocks
		auto IsVisible = [&Line, &AllottedGeometry, &MyCullingRect, &GetDisplayLeft, InverseScale](const int32 OtherIndex)
		{
			const TSharedRef< ILayoutBlock >& Other = Line.Blocks[OtherIndex];
			const FVector2f LocalOffset = FVector2f(GetDisplayLeft(OtherIndex), Other->GetLocation().Y) * InverseScale;
			const FVector2f LocalSize = FVector2f(Line.GetBlockDisplayWidth(OtherIndex), Other->GetBlockSize().Y) * InverseScale;
			return FSlateRect::DoRectanglesIntersect(AllottedGeometry.GetRenderBoundingRect(FSlateRect(LocalOffset, LocalOffset + LocalSize)), MyCullingRect);
		};

		// Stop at the nearest earlier block of the group that the layout paints: it or a block before it draws the box.
		// Each painted block then only scans the culled blocks since the previous painted one, so a line stays linear.
		int32 FirstIndex = BlockIndex;
		while (FirstIndex > 0 && IsInTheSameBox(FirstIndex - 1))
		{
			if (IsVisible(FirstIndex - 1))
			{
				bDrawsBox = false;
				break;
			}
			--FirstIndex;
		}
		if (bDrawsBox)
		{
			BoxLeft = MAX_flt;
			BoxRight = -MAX_flt;
			for (int32 OtherIndex = FirstIndex; OtherIndex < Line.Blocks.Num() && (OtherIndex <= BlockIndex || IsInTheSameBox(OtherIndex)); ++OtherIndex)
			{
				const float OtherLeft = GetDisplayLeft(OtherIndex);
				BoxLeft = FMath::Min(BoxLeft, OtherLeft);
				BoxRight = FMath::Max(BoxRight, OtherLeft + Line.GetBlockDisplayWidth(OtherIndex));
			}
		}
	}

	// Every block's text goes above the box, whichever block drew it
	++LayerId;
	if (bDrawsBox)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			AllottedGeometry.ToPaintGeometry(TransformVector(InverseScale, FVector2f(BoxRight - BoxLeft, Line.Size.Y)), FSlateLayoutTransform(TransformPoint(InverseScale, FVector2f(BoxLeft, Location.Y)))),
			&DefaultStyle.HighlightShape,
			bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect,
			InWidgetStyle.GetColorAndOpacityTint() * DefaultStyle.HighlightShape.TintColor.GetColor(InWidgetStyle)
			);
	}

	FLinearColor InvertedHighlightColor = DefaultStyle.HighlightColor.GetColor(InWidgetStyle);
	InvertedHighlightColor.A = InWidgetStyle.GetForegroundColor().A;

	FWidgetStyle WidgetStyle( InWidgetStyle );
	WidgetStyle.SetForegroundColor( InvertedHighlightColor );

	// When highlighting text we want the actual text so do not replace any of it with ellipsis
	const ETextOverflowPolicy OverflowPolicy = ETextOverflowPolicy::Clip;

	return Run->OnPaint( Args, FTextArgs(Line, Block, DefaultStyle, OverflowPolicy, ETextOverflowDirection::NoOverflow), AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, WidgetStyle, bParentEnabled );
}

TSharedRef< FSlateTextHighlightRunRenderer > FSlateTextHighlightRunRenderer::Create()
{
	return MakeShareable( new FSlateTextHighlightRunRenderer() );
}
