// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Text/SlateTextRun.h"
#include "Algo/BinarySearch.h"
#include "Rendering/DrawElements.h"
#include "Fonts/FontCache.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/DefaultLayoutBlock.h"
#include "Framework/Text/ShapedTextCache.h"
#include "Framework/Text/SlateTextUtils.h"
#include "Framework/Text/RunUtils.h"
#include "Fonts/ShapedTextFwd.h"

namespace UE::Slate::Private
{
	/** The font the drop shadow of the text is drawn with */
	static FSlateFontInfo GetDropShadowFont(const FTextBlockStyle& Style)
	{
		FSlateFontInfo ShadowFontInfo = Style.Font;
		if (Style.ShadowColorAndOpacity != Style.Font.OutlineSettings.OutlineColor)
		{
			// Replace the outline color
			ShadowFontInfo.OutlineSettings.OutlineColor = Style.ShadowColorAndOpacity;
			ShadowFontInfo.OutlineSettings.OutlineMaterial = nullptr;
			if (!ShadowFontInfo.OutlineSettings.bApplyOutlineToDropShadows)
			{
				ShadowFontInfo.OutlineSettings.OutlineSize = 0;
			}
		}
		return ShadowFontInfo;
	}
}

namespace UE::Slate::Private::TextJustify
{
	/**
	 * Whether the element batcher can end text drawn with this render transform (without its layout scale)
	 * with an ellipsis: as in FSlateElementBatcher::AddShapedTextElement, only rotations by multiples of 90 degrees,
	 * which keep the clip axis-aligned.
	 */
	static bool SupportsOverflowEllipsis(const FMatrix2x2& Matrix)
	{
		float A, B, C, D;
		Matrix.GetMatrix(A, B, C, D);
		auto IsZero = [](const float Value) { return FMath::IsNearlyZero(Value, UE_KINDA_SMALL_NUMBER); };
		auto IsUnit = [](const float Value) { return FMath::IsNearlyEqual(1.0f, FMath::Abs(Value), UE_KINDA_SMALL_NUMBER); };
		return (IsZero(A) && IsZero(D) && IsUnit(B) && IsUnit(C)) || (IsZero(B) && IsZero(C) && IsUnit(A) && IsUnit(D));
	}

	/**
	 * Copies the glyphs of a block with the interior justification gaps of its line put between them.
	 * The layout puts no gap inside a glyph (see GetIndicesInsideGlyphs), so each gap goes after the glyph before it.
	 * Each gap is an invisible glyph of its own, as whitespace is,
	 * so the batcher never ends the text with an ellipsis inside a gap.
	 * Advances are whole pixels, so the gaps are rounded cumulatively:
	 * every glyph stays within half a pixel of where the layout puts it.
	 */
	static FShapedGlyphSequenceRef MakeJustifiedShapedText(const FShapedGlyphSequence& ShapedText, const FTextRange& BlockRange, const bool bIsLeftToRight, TConstArrayView<FTextLayout::FLineView::FJustificationGap> Gaps)
	{
		using FJustificationGap = FTextLayout::FLineView::FJustificationGap;

		TArray<float, TInlineAllocator<64>> CumulativeGapWidths;
		CumulativeGapWidths.SetNumUninitialized(Gaps.Num() + 1);
		CumulativeGapWidths[0] = 0.0f;
		for (int32 GapIndex = 0; GapIndex < Gaps.Num(); ++GapIndex)
		{
			CumulativeGapWidths[GapIndex + 1] = CumulativeGapWidths[GapIndex] + Gaps[GapIndex].Width;
		}
		const float TotalGapWidth = CumulativeGapWidths.Last();

		// The gaps left of a glyph are those at or before its first character in LTR text,
		// and those after it in RTL text
		auto GetShiftOf = [&Gaps, &CumulativeGapWidths, TotalGapWidth, bIsLeftToRight](const FShapedGlyphEntry& Glyph) -> int32
		{
			const float WidthAtOrBefore = CumulativeGapWidths[Algo::UpperBoundBy(Gaps, Glyph.SourceIndex, &FJustificationGap::TextIndex)];
			return FMath::RoundToInt32(bIsLeftToRight ? WidthAtOrBefore : TotalGapWidth - WidthAtOrBefore);
		};

		// The gap glyph takes the font of the glyph before it (or after it, at the start),
		// which the batcher reads even for invisible glyphs
		auto MakeGapGlyph = [](const FShapedGlyphEntry& Neighbour, const int32 Width)
		{
			FShapedGlyphEntry GapGlyph = Neighbour;
			GapGlyph.XAdvance = static_cast<int16>(Width);
			GapGlyph.YAdvance = 0;
			GapGlyph.XOffset = 0;
			GapGlyph.YOffset = 0;
			GapGlyph.Kerning = 0;
			GapGlyph.NumCharactersInGlyph = 0;
			GapGlyph.NumGraphemeClustersInGlyph = 0;
			GapGlyph.bIsVisible = false;
			return GapGlyph;
		};

		// Glyphs are in visual order
		const TArray<FShapedGlyphEntry>& SourceGlyphs = ShapedText.GetGlyphsToRender();
		TArray<FShapedGlyphEntry> Glyphs;
		Glyphs.Reserve(SourceGlyphs.Num() + Gaps.Num() + 1);
		int32 Shift = 0;
		for (const FShapedGlyphEntry& Glyph : SourceGlyphs)
		{
			// Source indices that go back in visual order would make a negative advance, so the shift never decreases
			const int32 GlyphShift = GetShiftOf(Glyph);
			if (GlyphShift > Shift)
			{
				Glyphs.Add(MakeGapGlyph(Glyphs.IsEmpty() ? Glyph : Glyphs.Last(), GlyphShift - Shift));
				Shift = GlyphShift;
			}
			Glyphs.Add(Glyph);
		}
		const int32 TotalShift = FMath::RoundToInt32(TotalGapWidth);
		if (TotalShift > Shift && Glyphs.Num() > 0)
		{
			Glyphs.Add(MakeGapGlyph(Glyphs.Last(), TotalShift - Shift));
		}

		// ShapedText is cluster-aligned or re-shaped for exactly the block range,
		// so that is the copy's source range too
		return MakeShared<FShapedGlyphSequence>(MoveTemp(Glyphs), ShapedText.GetTextBaseline(), ShapedText.GetMaxTextHeight(),
			ShapedText.GetFontMaterial(), ShapedText.IsMaterialStencil(), ShapedText.GetFontOutlineSettings(),
			FShapedGlyphSequence::FSourceTextRange(BlockRange.BeginIndex, BlockRange.Len()));
	}

	/**
	 * Draws the ellipsis that ends the visible text inside the visible part of a stretched whitespace block,
	 * which has no glyphs to end.
	 */
	static int32 PaintEllipsisInStretchedWhitespace(const FTextBlockStyle& Style, const FTextArgs& TextArgs, const float BlockDisplayWidth, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, const ESlateDrawEffect DrawEffects, const TOptional<FVector2f>& DrawShadowOffset, const FVector2f& DrawTextOffset)
	{
		// The batcher ends other text at its clip, and only when that clip is an axis-aligned scissor rect
		// that the transform keeps axis-aligned. Otherwise it drops the ellipsis of any other text,
		// so this one would end nothing.
		const FSlateRenderTransform& RenderTransform = AllottedGeometry.GetAccumulatedRenderTransform();
		const TOptional<FSlateClippingState> ClippingState = OutDrawElements.GetClippingState();
		if (!ClippingState.IsSet() || !ClippingState->ScissorRect.IsSet() || !ClippingState->ScissorRect->IsAxisAligned()
			|| !SupportsOverflowEllipsis(Concatenate(Inverse(AllottedGeometry.Scale), RenderTransform).GetMatrix()))
		{
			return LayerId;
		}

		const TSharedRef<ILayoutBlock>& Block = TextArgs.Block;
		const FLayoutBlockTextContext BlockTextContext = Block->GetTextContext();
		const float LayoutScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
		const FShapedGlyphSequenceRef EllipsisText = BlockTextContext.ShapedTextCache->FindOrAddOverflowEllipsisText(LayoutScale, BlockTextContext, Style.Font);
		const float EllipsisWidth = static_cast<float>(EllipsisText->GetMeasuredWidth());

		// The part of the stretched block inside the clip, in layout units like the block.
		// Not the culling rect, which CullingBoundsExtension can make wider than the clip.
		// The transform keeps the clip axis-aligned, so its local bounds are those of two opposite corners.
		const FSlateRect LocalClip = TransformRect(Inverse(RenderTransform), ClippingState->ScissorRect->GetBoundingBox());
		const float BlockLeft = Block->GetLocation().X;
		const float VisibleLeft = FMath::Max(BlockLeft, LocalClip.Left * AllottedGeometry.Scale);
		const float VisibleRight = FMath::Min(BlockLeft + BlockDisplayWidth, LocalClip.Right * AllottedGeometry.Scale);

		// The ellipsis follows the text before it in reading order:
		// on the left of the visible whitespace in left-to-right text, on the right in right-to-left text.
		// It may be clipped when the visible part is narrower than it.
		const float EllipsisLeft = (TextArgs.OverflowDirection == ETextOverflowDirection::RightToLeft) ? VisibleRight - EllipsisWidth : VisibleLeft;

		const float InverseScale = Inverse(AllottedGeometry.Scale);
		auto MakeEllipsis = [&OutDrawElements, &LayerId, &AllottedGeometry, &Block, &InWidgetStyle, &Style, EllipsisLeft, EllipsisWidth, InverseScale, DrawEffects]
			(const FShapedGlyphSequenceRef& Ellipsis, const FVector2f& DrawOffset, const FLinearColor& Tint)
		{
			const FVector2f EllipsisLocation(EllipsisLeft, Block->GetLocation().Y);
			FSlateDrawElement::MakeShapedText(
				OutDrawElements,
				++LayerId,
				AllottedGeometry.ToPaintGeometry(TransformVector(InverseScale, FVector2f(EllipsisWidth, Block->GetBlockSize().Y)), FSlateLayoutTransform(TransformPoint(InverseScale, EllipsisLocation + DrawOffset))),
				Ellipsis,
				DrawEffects,
				Tint,
				InWidgetStyle.GetColorAndOpacityTint() * Style.Font.OutlineSettings.OutlineColor
			);
		};
		if (DrawShadowOffset.IsSet())
		{
			// The batcher draws the ellipsis of the regular shadow text with the shadow's outline settings
			const FShapedGlyphSequenceRef ShadowEllipsisText = BlockTextContext.ShapedTextCache->FindOrAddOverflowEllipsisText(LayoutScale, BlockTextContext, UE::Slate::Private::GetDropShadowFont(Style));
			MakeEllipsis(ShadowEllipsisText, DrawShadowOffset.GetValue(), InWidgetStyle.GetColorAndOpacityTint() * Style.ShadowColorAndOpacity);
		}
		MakeEllipsis(EllipsisText, DrawTextOffset, InWidgetStyle.GetColorAndOpacityTint() * Style.ColorAndOpacity.GetColor(InWidgetStyle));
		return LayerId;
	}
}

TSharedRef< FSlateTextRun > FSlateTextRun::Create( const FRunInfo& InRunInfo, const TSharedRef< const FString >& InText, const FTextBlockStyle& Style )
{
	return MakeShareable( new FSlateTextRun( InRunInfo, InText, Style ) );
}

TSharedRef< FSlateTextRun > FSlateTextRun::Create( const FRunInfo& InRunInfo, const TSharedRef< const FString >& InText, const FTextBlockStyle& Style, const FTextRange& InRange )
{
	return MakeShareable( new FSlateTextRun( InRunInfo, InText, Style, InRange ) );
}

FTextRange FSlateTextRun::GetTextRange() const 
{
	return Range;
}

void FSlateTextRun::SetTextRange( const FTextRange& Value )
{
	Range = Value;
}

int16 FSlateTextRun::GetBaseLine( float Scale ) const 
{
	const TSharedRef< FSlateFontMeasure > FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	return FontMeasure->GetBaseline( Style.Font, Scale ) - ( FMath::Min(0.0f, Style.ShadowOffset.Y) + Style.Font.OutlineSettings.OutlineSize ) * Scale;
}

int16 FSlateTextRun::GetMaxHeight( float Scale ) const 
{
	const TSharedRef< FSlateFontMeasure > FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	return FontMeasure->GetMaxCharacterHeight( Style.Font, Scale ) + ( FMath::Abs(Style.ShadowOffset.Y) + Style.Font.OutlineSettings.OutlineSize ) * Scale;
}

FVector2D FSlateTextRun::Measure( int32 BeginIndex, int32 EndIndex, float Scale, const FRunTextContext& TextContext ) const 
{
	const FVector2d OutlineSize = GetOutlineSize(BeginIndex, EndIndex, Scale);
	const FVector2d ShadowSize = GetShadowSize(BeginIndex, EndIndex, Scale);
	
	if (EndIndex - BeginIndex == 0)
	{
		return FVector2D(0, GetMaxHeight(Scale) + OutlineSize.Y + ShadowSize.Y) + OutlineSize + ShadowSize;
	}
	
	// Use the full text range (rather than the run range) so that text that spans runs will still be shaped correctly
	return ShapedTextCacheUtil::MeasureShapedText(TextContext.ShapedTextCache, FCachedShapedTextKey(FTextRange(0, Text->Len()), Scale, TextContext, Style.Font), FTextRange(BeginIndex, EndIndex), **Text, TextContext.LoadingFontFaces) + OutlineSize + ShadowSize;
}

int8 FSlateTextRun::GetKerning(int32 CurrentIndex, float Scale, const FRunTextContext& TextContext) const
{
	const int32 PreviousIndex = CurrentIndex - 1;
	if ( PreviousIndex < 0 || CurrentIndex == Text->Len() )
	{
		return 0;
	}

	// Use the full text range (rather than the run range) so that text that spans runs will still be shaped correctly
	return ShapedTextCacheUtil::GetShapedGlyphKerning(TextContext.ShapedTextCache, FCachedShapedTextKey(FTextRange(0, Text->Len()), Scale, TextContext, Style.Font), PreviousIndex, **Text, TextContext.LoadingFontFaces);
}

FVector2d FSlateTextRun::GetOutlineSize(int32 StartIndex, int32 EndIndex, float Scale) const
{
	// Offset the measured shaped text by the outline since the outline was not factored into the size of the text
	// Need to add the outline offsetting to the beginning and the end because it surrounds both sides.
	const float ScaledOutlineSize = Style.Font.OutlineSettings.OutlineSize * Scale;

	return FVector2D((StartIndex == Range.BeginIndex ? ScaledOutlineSize : 0) + (EndIndex == Range.EndIndex ? ScaledOutlineSize : 0), ScaledOutlineSize);
}

FVector2d FSlateTextRun::GetShadowSize(int32 StartIndex, int32 EndIndex, float Scale) const
{
	// For positive values of ShadowOffset, add the shadow's width if we're measuring the end of the text run
	// For negative offsets, add if we're measuring the beginning
	if ((Style.ShadowOffset.X > 0 && (EndIndex == Range.EndIndex)) || (Style.ShadowOffset.X < 0 && (StartIndex == Range.BeginIndex)))
	{
		return FVector2d(FMath::Abs(Style.ShadowOffset.X * Scale), FMath::Abs(Style.ShadowOffset.Y * Scale));
	}

	return FVector2d(0.0f, FMath::Abs(Style.ShadowOffset.Y * Scale));
}

TSharedRef< ILayoutBlock > FSlateTextRun::CreateBlock( int32 BeginIndex, int32 EndIndex, FVector2D Size, const FLayoutBlockTextContext& TextContext, const TSharedPtr< IRunRenderer >& Renderer )
{
	return FDefaultLayoutBlock::Create( SharedThis( this ), FTextRange( BeginIndex, EndIndex ), FVector2f(Size), TextContext, Renderer );
}
int32 FSlateTextRun::OnPaint(const FPaintArgs& PaintArgs, const FTextArgs& TextArgs, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (Text->IsEmpty())
	{
		return LayerId;
	}
#if !UE_BUILD_SHIPPING
	static const auto CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.LogPaintedText"));
	if (CVar->GetBool())
	{
		UE_LOGF(LogSlate, Log, "FSlateTextRun: '%ls'.", **Text);
	}
#endif
	const ESlateDrawEffect DrawEffects = bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

	const TSharedRef<ILayoutBlock>& Block = TextArgs.Block;
	const FTextBlockStyle& DefaultStyle = TextArgs.DefaultStyle;
	const FTextLayout::FLineView& Line = TextArgs.Line;

	const bool ShouldDropShadow = Style.ShadowColorAndOpacity.A > 0.f && Style.ShadowOffset.SizeSquared() > 0.f;
	const FTextRange BlockRange = Block->GetTextRange();
	const FLayoutBlockTextContext BlockTextContext = Block->GetTextContext();

	// The block size and offset values are pre-scaled, so we need to account for that when converting the block offsets into paint geometry
	const float InverseScale = Inverse(AllottedGeometry.Scale);

	// A negative shadow offset should be applied as a positive offset to the text to avoid clipping issues
	const FVector2f DrawShadowOffset(
		(Style.ShadowOffset.X > 0.0f) ? Style.ShadowOffset.X * AllottedGeometry.Scale : 0.0f,
		(Style.ShadowOffset.Y > 0.0f) ? Style.ShadowOffset.Y * AllottedGeometry.Scale : 0.0f
	);
	const FVector2f DrawTextOffset(
		(Style.ShadowOffset.X < 0.0f) ? -Style.ShadowOffset.X * AllottedGeometry.Scale : 0.0f,
		(Style.ShadowOffset.Y < 0.0f) ? -Style.ShadowOffset.Y * AllottedGeometry.Scale : 0.0f
	);

	// Make sure we have up-to-date shaped text to work with
	// We use the full line view range (rather than the run range) so that text that spans runs will still be shaped correctly
	FShapedGlyphSequenceRef ShapedText = ShapedTextCacheUtil::GetShapedTextSubSequence(
		BlockTextContext.ShapedTextCache,
		FCachedShapedTextKey(Line.Range, AllottedGeometry.GetAccumulatedLayoutTransform().GetScale(), BlockTextContext, Style.Font),
		BlockRange,
		**Text,
		BlockTextContext.TextDirection
	);

	// The gaps that a justified line puts between the glyphs of this block are drawn as invisible glyphs between them
	const TConstArrayView<FTextLayout::FLineView::FJustificationGap> InteriorGaps = Line.GetInteriorJustificationGaps(BlockRange);
	auto GetJustifiedShapedText = [this, &Block, &BlockRange, &BlockTextContext, &InteriorGaps](const FShapedGlyphSequenceRef& SourceShapedText) -> FShapedGlyphSequenceRef
	{
		if (!JustifiedShapedTextCache)
		{
			JustifiedShapedTextCache = MakeUnique<FJustifiedShapedTextCache>();
			JustifiedShapedTextCache->StartBlock = Block.ToWeakPtr();
		}
		FJustifiedBlockShapedText& BlockEntry = JustifiedShapedTextCache->Blocks.FindOrAdd(&Block.Get());
		if (!BlockEntry.Block.HasSameObject(&Block.Get()))
		{
			// A block of an earlier layout had this address, and a block of that layout is still held elsewhere
			BlockEntry = FJustifiedBlockShapedText{ Block.ToWeakPtr() };
		}
		for (const FJustifiedShapedText& Entry : BlockEntry.Entries)
		{
			if (Entry.Source.HasSameObject(&SourceShapedText.Get()))
			{
				return Entry.ShapedText.ToSharedRef();
			}
		}
		const bool bIsLeftToRight = BlockTextContext.TextDirection == TextBiDi::ETextDirection::LeftToRight;
		FShapedGlyphSequenceRef JustifiedShapedText = UE::Slate::Private::TextJustify::MakeJustifiedShapedText(*SourceShapedText, BlockRange, bIsLeftToRight, InteriorGaps);
		// Shaped text changes with the scale and the font
		BlockEntry.Entries.RemoveAll([](const FJustifiedShapedText& Entry) { return !Entry.Source.IsValid(); });
		BlockEntry.Entries.Add(FJustifiedShapedText{ SourceShapedText.ToWeakPtr(), JustifiedShapedText });
		return JustifiedShapedText;
	};
	// The glyphs of earlier layouts are released here rather than in BeginLayout,
	// which a subclass may override without calling ours
	if (JustifiedShapedTextCache && !JustifiedShapedTextCache->StartBlock.IsValid())
	{
		JustifiedShapedTextCache.Reset();
	}
	if (!InteriorGaps.IsEmpty())
	{
		ShapedText = GetJustifiedShapedText(ShapedText);
	}

	// A block stretched by ETextJustify::Justify whose glyphs are all invisible (whitespace)
	// has nothing to draw but the ellipsis it may end with
	const int32 BlockIndex = Line.BlockJustificationExpansions.IsEmpty() ? INDEX_NONE : Line.FindBlockIndex(Block);
	if (BlockIndex != INDEX_NONE && Line.BlockJustificationExpansions[BlockIndex] > 0.0f
		&& !ShapedText->GetGlyphsToRender().ContainsByPredicate([](const FShapedGlyphEntry& Glyph) { return Glyph.bIsVisible; }))
	{
		if (SlateTextUtils::IsEllipsisPolicy(TextArgs.OverflowPolicy) && TextArgs.OverflowDirection != ETextOverflowDirection::NoOverflow
			&& TextArgs.bIsLastVisibleBlock && TextArgs.bIsNextBlockClipped)
		{
			LayerId = UE::Slate::Private::TextJustify::PaintEllipsisInStretchedWhitespace(Style, TextArgs, Line.GetBlockDisplayWidth(BlockIndex), AllottedGeometry,
				OutDrawElements, LayerId, InWidgetStyle, DrawEffects, ShouldDropShadow ? TOptional<FVector2f>(DrawShadowOffset) : TOptional<FVector2f>(), DrawTextOffset);
		}
		return LayerId;
	}

	// The glyphs of a content block with gaps between them are drawn over its display width without the gaps beside it
	const FVector2f DrawSize((BlockIndex != INDEX_NONE) ? Line.GetBlockGlyphsWidth(BlockIndex) : Block->GetBlockSize().X, Block->GetBlockSize().Y);

	FTextOverflowArgs OverflowArgs;
	if (SlateTextUtils::IsEllipsisPolicy(TextArgs.OverflowPolicy) && TextArgs.OverflowDirection != ETextOverflowDirection::NoOverflow)
	{
		OverflowArgs.OverflowTextPtr = BlockTextContext.ShapedTextCache->FindOrAddOverflowEllipsisText(AllottedGeometry.GetAccumulatedLayoutTransform().GetScale(), BlockTextContext, Style.Font);
		OverflowArgs.OverflowDirection = TextArgs.OverflowDirection;
		OverflowArgs.OverflowPolicy = TextArgs.OverflowPolicy;
		OverflowArgs.bIsLastVisibleBlock = TextArgs.bIsLastVisibleBlock;
		OverflowArgs.bIsNextBlockClipped = TextArgs.bIsNextBlockClipped;
	}

	// Draw the optional shadow
	if (ShouldDropShadow)
	{
		FShapedGlyphSequenceRef ShadowShapedText = ShapedText;
		if (Style.ShadowColorAndOpacity != Style.Font.OutlineSettings.OutlineColor)
		{
			// Create new shaped text for drop shadow
			ShadowShapedText = ShapedTextCacheUtil::GetShapedTextSubSequence(
				BlockTextContext.ShapedTextCache,
				FCachedShapedTextKey(Line.Range, AllottedGeometry.GetAccumulatedLayoutTransform().GetScale(), BlockTextContext, UE::Slate::Private::GetDropShadowFont(Style)),
				BlockRange,
				**Text,
				BlockTextContext.TextDirection
				);
			if (!InteriorGaps.IsEmpty())
			{
				ShadowShapedText = GetJustifiedShapedText(ShadowShapedText);
			}
		}

		FSlateDrawElement::MakeShapedText(
			OutDrawElements,
			++LayerId,
			AllottedGeometry.ToPaintGeometry(TransformVector(InverseScale, DrawSize), FSlateLayoutTransform(TransformPoint(InverseScale, Block->GetLocation() + DrawShadowOffset))),
			ShadowShapedText,
			DrawEffects,
			InWidgetStyle.GetColorAndOpacityTint() * Style.ShadowColorAndOpacity,
			InWidgetStyle.GetColorAndOpacityTint() * Style.Font.OutlineSettings.OutlineColor,
			OverflowArgs
		);
	}

	// Draw the text itself
	FSlateDrawElement::MakeShapedText(
		OutDrawElements,
		++LayerId,
		AllottedGeometry.ToPaintGeometry(TransformVector(InverseScale, DrawSize), FSlateLayoutTransform(TransformPoint(InverseScale, Block->GetLocation() + DrawTextOffset))),
		ShapedText,
		DrawEffects,
		InWidgetStyle.GetColorAndOpacityTint() * Style.ColorAndOpacity.GetColor(InWidgetStyle),
		InWidgetStyle.GetColorAndOpacityTint() * Style.Font.OutlineSettings.OutlineColor,
		OverflowArgs
	);

	return LayerId;
}

const TArray< TSharedRef<SWidget> >& FSlateTextRun::GetChildren()
{
	static TArray< TSharedRef<SWidget> > NoChildren;
	return NoChildren;
}

void FSlateTextRun::ArrangeChildren( const TSharedRef< ILayoutBlock >& Block, const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren ) const 
{
	// no widgets
}

int32 FSlateTextRun::GetTextIndexAt( const TSharedRef< ILayoutBlock >& Block, const FVector2D& Location, float Scale, ETextHitPoint* const OutHitPoint ) const
{
	const FVector2f BlockOffset = Block->GetLocation();
	const FVector2f BlockSize = Block->GetBlockSize();

	const double Left = BlockOffset.X;
	const double Top = BlockOffset.Y;
	const double Right = BlockOffset.X + BlockSize.X;
	const double Bottom = BlockOffset.Y + BlockSize.Y;

	const bool ContainsPoint = Location.X >= Left && Location.X < Right && Location.Y >= Top && Location.Y < Bottom;

	if ( !ContainsPoint )
	{
		return INDEX_NONE;
	}

	const FTextRange BlockRange = Block->GetTextRange();
	const FLayoutBlockTextContext BlockTextContext = Block->GetTextContext();

	// Use the full text range (rather than the run range) so that text that spans runs will still be shaped correctly
	const int32 Index = ShapedTextCacheUtil::FindCharacterIndexAtOffset(BlockTextContext.ShapedTextCache, FCachedShapedTextKey(FTextRange(0, Text->Len()), Scale, BlockTextContext, Style.Font), BlockRange, **Text, Location.X - BlockOffset.X);
	if (OutHitPoint)
	{
		*OutHitPoint = RunUtils::CalculateTextHitPoint(Index, BlockRange, BlockTextContext.TextDirection);
	}

	return Index;
}

FVector2D FSlateTextRun::GetLocationAt( const TSharedRef< ILayoutBlock >& Block, int32 Offset, float Scale ) const
{
	const FVector2f BlockOffset = Block->GetLocation();
	const FTextRange& BlockRange = Block->GetTextRange();
	const FLayoutBlockTextContext BlockTextContext = Block->GetTextContext();

	// Use the full text range (rather than the run range) so that text that spans runs will still be shaped correctly
	const FTextRange RangeToMeasure = RunUtils::CalculateOffsetMeasureRange(Offset, BlockRange, BlockTextContext.TextDirection);
	const FVector2D OffsetLocation = ShapedTextCacheUtil::MeasureShapedText(BlockTextContext.ShapedTextCache, FCachedShapedTextKey(FTextRange(0, Text->Len()), Scale, BlockTextContext, Style.Font), RangeToMeasure, **Text);

	return FVector2D(BlockOffset) + OffsetLocation;
}

void FSlateTextRun::Move(const TSharedRef<FString>& NewText, const FTextRange& NewRange)
{
	Text = NewText;
	Range = NewRange;

#if TEXT_LAYOUT_DEBUG
	DebugSlice = FString::ConstructFromPtrSize( (**Text) + NewRange.BeginIndex, NewRange.EndIndex - NewRange.BeginIndex );
#endif
}

TSharedRef<IRun> FSlateTextRun::Clone() const
{
	return FSlateTextRun::Create(RunInfo, Text, Style, Range);
}

void FSlateTextRun::AppendTextTo(FString& AppendToText) const
{
	AppendToText.Append(**Text + Range.BeginIndex, Range.Len());
}

void FSlateTextRun::AppendTextTo(FString& AppendToText, const FTextRange& PartialRange) const
{
	check(Range.BeginIndex <= PartialRange.BeginIndex);
	check(Range.EndIndex >= PartialRange.EndIndex);

	AppendToText.Append(**Text + PartialRange.BeginIndex, PartialRange.Len());
}

const FRunInfo& FSlateTextRun::GetRunInfo() const
{
	return RunInfo;
}

ERunAttributes FSlateTextRun::GetRunAttributes() const
{
	return ERunAttributes::SupportsText | ERunAttributes::DrawsInteriorJustificationGaps;
}

void FSlateTextRun::GetIndicesInsideGlyphs(const TSharedRef< ILayoutBlock >& Block, float Scale, TArray< int32 >& OutTextIndices) const
{
	const FTextRange BlockRange = Block->GetTextRange();
	const FLayoutBlockTextContext BlockTextContext = Block->GetTextContext();

	// Shaped as GetLocationAt measures carets
	const FShapedGlyphSequenceRef ShapedText = ShapedTextCacheUtil::GetShapedTextSubSequence(BlockTextContext.ShapedTextCache,
		FCachedShapedTextKey(FTextRange(0, Text->Len()), Scale, BlockTextContext, Style.Font), BlockRange, **Text, BlockTextContext.TextDirection);
	for (const FShapedGlyphEntry& Glyph : ShapedText->GetGlyphsToRender())
	{
		for (int32 Offset = 1; Offset < Glyph.NumCharactersInGlyph; ++Offset)
		{
			OutTextIndices.Add(Glyph.SourceIndex + Offset);
		}
	}
}

FSlateTextRun::FSlateTextRun( const FRunInfo& InRunInfo, const TSharedRef< const FString >& InText, const FTextBlockStyle& InStyle ) 
	: RunInfo( InRunInfo )
	, Text( InText )
	, Style( InStyle )
	, Range( 0, Text->Len() )
#if TEXT_LAYOUT_DEBUG
	, DebugSlice( FString::ConstructFromPtrSize( **Text, Text->Len() ) )
#endif
{

}

FSlateTextRun::FSlateTextRun( const FRunInfo& InRunInfo, const TSharedRef< const FString >& InText, const FTextBlockStyle& InStyle, const FTextRange& InRange ) 
	: RunInfo( InRunInfo )
	, Text( InText )
	, Style( InStyle )
	, Range( InRange )
#if TEXT_LAYOUT_DEBUG
	, DebugSlice( FString::ConstructFromPtrSize( (**Text) + InRange.BeginIndex, InRange.EndIndex - InRange.BeginIndex ) )
#endif
{

}

FSlateTextRun::FSlateTextRun( const FSlateTextRun& Run ) 
	: RunInfo( Run.RunInfo )
	, Text( Run.Text )
	, Style( Run.Style )
	, Range( Run.Range )
#if TEXT_LAYOUT_DEBUG
	, DebugSlice( Run.DebugSlice )
#endif
{

}

void FSlateTextRun::ApplyFontSizeMultiplierOnTextStyle(float FontSizeMultiplier)
{
	if (FontSizeMultiplier != 0.0f)
	{
		Style.SetFontSize(Style.Font.Size * FontSizeMultiplier);
	}
}
