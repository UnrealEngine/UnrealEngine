// Copyright Epic Games, Inc. All Rights Reserved.

#include "TextLayoutTestCommon.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/ILayoutBlock.h"
#include "Framework/Text/ISlateLineHighlighter.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "Framework/Text/SlateImageRun.h"
#include "Framework/Text/SlatePasswordRun.h"
#include "Framework/Text/PlainTextLayoutMarshaller.h"
#include "Framework/Text/SlateTextHighlightRunRenderer.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Fonts/FontCache.h"
#include "Input/HittestGrid.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"
#include "Internationalization/TextChar.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Types/PaintArgs.h"
#include "Widgets/SWindow.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SlateCore::Tests::Private::Justify
{
	static const FString ParagraphText = TEXT("The quick brown fox jumps over the lazy dog while the cat watches from the window and the bird sings a song.");
	static const FString HebrewParagraphText = TEXT("\u05D4\u05E9\u05D5\u05E2\u05DC \u05D4\u05D7\u05D5\u05DD \u05D4\u05DE\u05D4\u05D9\u05E8 \u05E7\u05D5\u05E4\u05E5 \u05DE\u05E2\u05DC \u05D4\u05DB\u05DC\u05D1 \u05D4\u05E2\u05E6\u05DC\u05DF \u05D1\u05D6\u05DE\u05DF \u05E9\u05D4\u05D7\u05EA\u05D5\u05DC \u05E6\u05D5\u05E4\u05D4 \u05DE\u05D4\u05D7\u05DC\u05D5\u05DF \u05D5\u05D4\u05E6\u05D9\u05E4\u05D5\u05E8 \u05E9\u05E8\u05D4 \u05E9\u05D9\u05E8 \u05D9\u05E4\u05D4 \u05DE\u05D0\u05D5\u05D3.");
	/** "shalom 123 olam" repeated, so that every line mixes RTL words with an LTR number */
	static const FString MixedDirectionParagraphText = TEXT("\u05E9\u05DC\u05D5\u05DD 123 \u05E2\u05D5\u05DC\u05DD \u05E9\u05DC\u05D5\u05DD 456 \u05E2\u05D5\u05DC\u05DD \u05E9\u05DC\u05D5\u05DD 789 \u05E2\u05D5\u05DC\u05DD \u05E9\u05DC\u05D5\u05DD 1011 \u05E2\u05D5\u05DC\u05DD \u05E9\u05DC\u05D5\u05DD 1213 \u05E2\u05D5\u05DC\u05DD \u05E9\u05DC\u05D5\u05DD 1415 \u05E2\u05D5\u05DC\u05DD.");
	/** Hebrew whose long fourth word leaves the spaces of the first line stretched a lot */
	static const FString HebrewTextWithALongWord = TEXT("\u05D0\u05D1 \u05D2\u05D3 \u05D4\u05D5 \u05D6\u05D7\u05D8\u05D9\u05DB\u05DC\u05DE\u05E0\u05E1\u05E2\u05E4\u05E6\u05E7\u05E8\u05E9\u05EA\u05D0\u05D1\u05D2\u05D3\u05D4\u05D5 \u05D6\u05D7 \u05D8\u05D9 \u05DB\u05DC.");
	/** Japanese without word separators, so there is nothing to stretch */
	static const FString CJKParagraphText = TEXT("\u65E5\u672C\u8A9E\u306E\u6587\u7AE0\u306F\u5358\u8A9E\u306E\u9593\u306B\u7A7A\u767D\u3092\u5165\u308C\u305A\u306B\u66F8\u304B\u308C\u308B\u306E\u3067\u3001\u4E21\u7AEF\u63C3\u3048\u3067\u306F\u6587\u5B57\u3068\u6587\u5B57\u306E\u9593\u306B\u5747\u7B49\u306B\u4F59\u767D\u3092\u5165\u308C\u3066\u884C\u306E\u5E45\u3092\u305D\u308D\u3048\u308B\u5FC5\u8981\u304C\u3042\u308A\u307E\u3059\u3002");
	/** Japanese phrases separated by ideographic spaces (U+3000) */
	static const FString IdeographicSpaceParagraphText = TEXT("\u4ECA\u65E5\u306F\u3000\u6674\u308C\u3067\u3059\u3000\u660E\u65E5\u306F\u3000\u96E8\u3067\u3057\u3087\u3046\u3000\u9031\u672B\u306F\u3000\u5BB6\u65CF\u3068\u3000\u516C\u5712\u306B\u3000\u884C\u304D\u305F\u3044\u3068\u3000\u601D\u3044\u307E\u3059\u3000\u697D\u3057\u307F\u3067\u3059\u3002");
	static constexpr float WrapWidth = 200.0f;
	static constexpr float Tolerance = 1.0f;
	/** For positions that only add floats to the unstretched glyph positions */
	static constexpr float PreciseTolerance = 0.01f;
	static constexpr TCHAR ZeroWidthSpace = TCHAR(0x200B);
	static constexpr TCHAR SoftHyphen = TCHAR(0x00AD);

	class FNullLineHighlighter : public ISlateLineHighlighter
	{
	public:
		virtual int32 OnPaint(const FPaintArgs& Args, const FTextLayout::FLineView& Line, const FVector2D Offset, const float Width, const FTextBlockStyle& DefaultStyle, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			return LayerId;
		}
	};

	inline FTextBlockStyle MakeTextStyle(const int32 FontSize = 12)
	{
		return FTextBlockStyle().SetFont(FCoreStyle::GetDefaultFontStyle("Regular", FontSize));
	}
	/** Resets the layout to the given scale, margin, wrap width and justification, and lays out the given lines */
	inline void LayoutLines(FTextLayout& TextLayout, TArray<FTextLayout::FNewLineData>&& Lines, const ETextJustify::Type Justification, const float Scale = 1.0f, const float InWrapWidth = WrapWidth, const FMargin& Margin = FMargin(0.0f))
	{
		TextLayout.ClearLines();
		TextLayout.SetScale(Scale);
		TextLayout.SetMargin(Margin);
		TextLayout.SetVisibleSize(FVector2f(FMath::Max(WrapWidth, InWrapWidth), 400.0f));
		TextLayout.SetScaledScrollOffset(FVector2f::Zero());
		TextLayout.SetWrappingWidth(InWrapWidth);
		TextLayout.SetLineHeightPercentage(1.0f);
		TextLayout.SetJustification(Justification);
		TextLayout.AddLines(Lines);
		TextLayout.UpdateLayout();
	}

	inline void LayoutParagraphs(FTextLayout& TextLayout, const TArray<FString>& Paragraphs, const ETextJustify::Type Justification, const float Scale = 1.0f, const float InWrapWidth = WrapWidth, const FMargin& Margin = FMargin(0.0f), const FTextBlockStyle* TextStyle = nullptr)
	{
		static const FTextBlockStyle DefaultTextStyle = MakeTextStyle();

		TArray<FTextLayout::FNewLineData> Lines;
		for (const FString& Paragraph : Paragraphs)
		{
			Lines.Add(CreateBasicNewLineData(MakeShared<FString>(Paragraph), TextStyle ? TextStyle : &DefaultTextStyle));
		}
		LayoutLines(TextLayout, MoveTemp(Lines), Justification, Scale, InWrapWidth, Margin);
	}

	inline bool IsLastViewOfModel(const TArray<FTextLayout::FLineView>& LineViews, int32 LineViewIndex)
	{
		return !LineViews.IsValidIndex(LineViewIndex + 1) || LineViews[LineViewIndex + 1].ModelIndex != LineViews[LineViewIndex].ModelIndex;
	}
	inline float GetExpansion(const FTextLayout::FLineView& LineView, int32 BlockIndex)
	{
		return LineView.BlockJustificationExpansions.IsEmpty() ? 0.0f : LineView.BlockJustificationExpansions[BlockIndex];
	}

	/** Grapheme cluster boundaries of a string, both ends included */
	inline TSet<int32> GetGraphemeBoundaries(const FString& Text)
	{
		TSet<int32> Boundaries;
		TSharedRef<IBreakIterator> GraphemeBreakIterator = FBreakIterator::CreateCharacterBoundaryIterator();
		GraphemeBreakIterator->SetStringRef(&Text);
		Boundaries.Add(0);
		for (int32 Boundary = GraphemeBreakIterator->MoveToNext(); Boundary != INDEX_NONE; Boundary = GraphemeBreakIterator->MoveToNext())
		{
			Boundaries.Add(Boundary);
		}
		GraphemeBreakIterator->ClearString();
		return Boundaries;
	}

	inline bool IsInvisibleChar(const TCHAR Char)
	{
		return FTextChar::IsWhitespace(Char) || Char == TCHAR(0x3000) || Char == ZeroWidthSpace || Char == SoftHyphen;
	}

	/**
	 * End of the content of a line: its trailing whitespace and zero width spaces are not stretched
	 * (a soft hyphen at the end of a line is drawn)
	 */
	inline int32 GetContentEnd(const FString& Text, const FTextRange& Range)
	{
		int32 ContentEnd = Range.EndIndex;
		while (ContentEnd > Range.BeginIndex && (FTextChar::IsWhitespace(Text[ContentEnd - 1]) || Text[ContentEnd - 1] == ZeroWidthSpace))
		{
			--ContentEnd;
		}
		return ContentEnd;
	}
	/**
	 * The shares that a grapheme cluster starting with the given character gets on a stretched line:
	 * one per word separator
	 */
	inline int32 GetInterWordShares(const TCHAR ClusterStart)
	{
		return FTextChar::IsWhitespace(ClusterStart) ? 1 : 0;
	}

	/** The glyphs that a layout paints for its text elements, in the order they are drawn */
	struct FPaintedText
	{
		struct FGlyph
		{
			uint32 GlyphIndex = 0;
			int32 SourceIndex = 0;
		};
		TArray<FGlyph> Glyphs;

		TArray<FGlyph> GetGlyphsIn(const FTextRange& Range) const
		{
			return Glyphs.FilterByPredicate([&Range](const FGlyph& Glyph) { return Range.Contains(Glyph.SourceIndex); });
		}
	};

	inline FPaintedText PaintText(const FSlateTextLayout& TextLayout, const FSlateRect& CullingRect)
	{
		const FVector2f PaintSize(2000.0f, 2000.0f);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform());
		TextLayout.OnPaint(PaintArgs, Geometry, CullingRect, ElementList, 0, FWidgetStyle(), true);

		FPaintedText Painted;
		for (const FSlateShapedTextElement& Element : ElementList.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_ShapedText)>())
		{
			const FShapedGlyphSequencePtr& ShapedText = Element.GetShapedGlyphSequence();
			if (!ShapedText.IsValid())
			{
				continue;
			}
			for (const FShapedGlyphEntry& Glyph : ShapedText->GetGlyphsToRender())
			{
				Painted.Glyphs.Add(FPaintedText::FGlyph{ Glyph.GlyphIndex, Glyph.SourceIndex });
			}
		}
		return Painted;
	}

	/**
	 * Left and right edges of the boxes that a layout paints (its run renderer highlights), sorted left to right,
	 * in the paint space of the layout
	 */
	inline TArray<TPair<double, double>> PaintBoxes(const FSlateTextLayout& TextLayout, const float Scale = 1.0f, const TOptional<FSlateRect>& CullingRect = TOptional<FSlateRect>())
	{
		const FVector2f PaintSize(2000.0f, 2000.0f);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform(Scale));
		TextLayout.OnPaint(PaintArgs, Geometry, CullingRect.Get(Geometry.GetLayoutBoundingRect()), ElementList, 0, FWidgetStyle(), true);

		TArray<TPair<double, double>> Boxes;
		for (const FSlateBoxElement& Box : ElementList.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			Boxes.Emplace(Box.GetPosition().X, Box.GetPosition().X + Box.GetLocalSize().X * Scale);
		}
		Boxes.Sort([](const TPair<double, double>& A, const TPair<double, double>& B) { return A.Key < B.Key; });
		return Boxes;
	}

	/** Left and right edges of the plain text elements that a layout paints (e.g. password bullets), in window space */
	inline TArray<TPair<double, double>> PaintPlainTextExtents(const FSlateTextLayout& TextLayout, const FSlateRect& CullingRect)
	{
		const FVector2f PaintSize(2000.0f, 2000.0f);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform());
		TextLayout.OnPaint(PaintArgs, Geometry, CullingRect, ElementList, 0, FWidgetStyle(), true);

		TArray<TPair<double, double>> Extents;
		for (const FSlateTextElement& Element : ElementList.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
		{
			Extents.Emplace(Element.GetPosition().X, Element.GetPosition().X + Element.GetLocalSize().X);
		}
		return Extents;
	}

	/**
	 * A text element that a layout paints: the pen of its first glyph, the text it draws,
	 * and whether the batcher must end it with an ellipsis
	 */
	struct FPaintedTextElement
	{
		FTextRange SourceRange;
		double Left = 0.0;
		double Width = 0.0;
		uint32 FirstGlyphIndex = 0;
		int32 NumGlyphs = 0;
		bool bForcesEllipsis = false;
		FLinearColor Tint;
		int32 OutlineSize = 0;
	};

	/**
	 * Paints the layout with the given render transform (about the top left corner),
	 * culling rect and clip (both in window space).
	 * Without a clip the batcher ends no text with an ellipsis.
	 */
	inline TArray<FPaintedTextElement> PaintTextElementsClippedTo(const FSlateTextLayout& TextLayout, const FSlateRect& CullingRect, const TOptional<FSlateRect>& ClipRect, const FSlateRenderTransform& RenderTransform = FSlateRenderTransform())
	{
		const FVector2f PaintSize(2000.0f, 2000.0f);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform()).MakeChild(RenderTransform, FVector2f::ZeroVector);
		if (ClipRect.IsSet())
		{
			ElementList.PushClip(FSlateClippingZone(ClipRect.GetValue()));
		}
		TextLayout.OnPaint(PaintArgs, Geometry, CullingRect, ElementList, 0, FWidgetStyle(), true);
		if (ClipRect.IsSet())
		{
			ElementList.PopClip();
		}

		TArray<FPaintedTextElement> Elements;
		for (const FSlateShapedTextElement& Element : ElementList.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_ShapedText)>())
		{
			const FShapedGlyphSequencePtr& ShapedText = Element.GetShapedGlyphSequence();
			if (!ShapedText.IsValid() || ShapedText->GetGlyphsToRender().IsEmpty())
			{
				continue;
			}
			FPaintedTextElement& Painted = Elements.AddDefaulted_GetRef();
			int32 MinSourceIndex = MAX_int32;
			int32 MaxSourceIndex = MIN_int32;
			for (const FShapedGlyphEntry& Glyph : ShapedText->GetGlyphsToRender())
			{
				MinSourceIndex = FMath::Min(MinSourceIndex, Glyph.SourceIndex);
				MaxSourceIndex = FMath::Max(MaxSourceIndex, Glyph.SourceIndex);
			}
			Painted.SourceRange = FTextRange(MinSourceIndex, MaxSourceIndex + 1);
			Painted.Left = Element.GetPosition().X + ShapedText->GetGlyphsToRender()[0].XOffset;
			Painted.Width = ShapedText->GetMeasuredWidth();
			Painted.FirstGlyphIndex = ShapedText->GetGlyphsToRender()[0].GlyphIndex;
			Painted.NumGlyphs = ShapedText->GetGlyphsToRender().Num();
			Painted.bForcesEllipsis = Element.OverflowArgs.bIsLastVisibleBlock && Element.OverflowArgs.bIsNextBlockClipped;
			Painted.Tint = Element.GetTint();
			Painted.OutlineSize = ShapedText->GetFontOutlineSettings().OutlineSize;
		}
		return Elements;
	}

	/** Paints the layout clipped to its culling rect, as a widget that clips to its bounds */
	inline TArray<FPaintedTextElement> PaintTextElements(const FSlateTextLayout& TextLayout, const FSlateRect& CullingRect, const FSlateRenderTransform& RenderTransform = FSlateRenderTransform())
	{
		return PaintTextElementsClippedTo(TextLayout, CullingRect, CullingRect, RenderTransform);
	}

	/** The overflow ellipsis as the batcher shapes it: localized text, which can be more than one glyph */
	struct FEllipsisGlyphs
	{
		uint32 FirstGlyphIndex = 0;
		int32 NumGlyphs = 0;

		bool Matches(const FPaintedTextElement& Element) const
		{
			return NumGlyphs > 0 && Element.NumGlyphs == NumGlyphs && Element.FirstGlyphIndex == FirstGlyphIndex;
		}
	};

	inline int32 CountWhitespace(const FString& Text, const FTextRange& Range)
	{
		int32 NumWhitespace = 0;
		for (int32 Index = Range.BeginIndex; Index < Range.EndIndex; ++Index)
		{
			NumWhitespace += FTextChar::IsWhitespace(Text[Index]) ? 1 : 0;
		}
		return NumWhitespace;
	}

	inline bool IsWhitespaceBlock(const FTextLayout& TextLayout, const FTextLayout::FLineView& LineView, const TSharedRef<ILayoutBlock>& Block)
	{
		const FString& Text = *TextLayout.GetLineModels()[LineView.ModelIndex].Text;
		const FTextRange Range = Block->GetTextRange();
		for (int32 Index = Range.BeginIndex; Index < Range.EndIndex; ++Index)
		{
			if (!IsInvisibleChar(Text[Index]))
			{
				return false;
			}
		}
		return true;
	}

	/** Content-space extent of the visible (non-whitespace) blocks of a line */
	inline TPair<float, float> GetInkExtent(const FTextLayout& TextLayout, const FTextLayout::FLineView& LineView)
	{
		float Left = MAX_flt;
		float Right = -MAX_flt;
		for (const TSharedRef<ILayoutBlock>& Block : LineView.Blocks)
		{
			if (!IsWhitespaceBlock(TextLayout, LineView, Block))
			{
				Left = FMath::Min(Left, Block->GetLocation().X);
				Right = FMath::Max(Right, Block->GetLocation().X + Block->GetBlockSize().X);
			}
		}
		return TPair<float, float>(Left, Right);
	}

	/** Content-space extent of a line without its trailing whitespace (leading whitespace included) */
	inline TPair<float, float> GetContentExtent(const FTextLayout& TextLayout, const FTextLayout::FLineView& LineView)
	{
		const FString& Text = *TextLayout.GetLineModels()[LineView.ModelIndex].Text;
		int32 LastVisibleIndex = INDEX_NONE;
		for (int32 Index = LineView.Range.BeginIndex; Index < LineView.Range.EndIndex; ++Index)
		{
			LastVisibleIndex = IsInvisibleChar(Text[Index]) ? LastVisibleIndex : Index;
		}

		float Left = MAX_flt;
		float Right = -MAX_flt;
		for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
		{
			const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[BlockIndex];
			if (Block->GetTextRange().BeginIndex <= LastVisibleIndex)
			{
				Left = FMath::Min(Left, Block->GetLocation().X);
				Right = FMath::Max(Right, Block->GetLocation().X + Block->GetBlockSize().X);
			}
		}
		return TPair<float, float>(Left, Right);
	}

	inline int32 FindMostStretchedBlock(const FTextLayout::FLineView& LineView)
	{
		int32 MostStretchedBlockIndex = INDEX_NONE;
		for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
		{
			if (GetExpansion(LineView, BlockIndex) > 0.0f && (MostStretchedBlockIndex == INDEX_NONE || GetExpansion(LineView, BlockIndex) > GetExpansion(LineView, MostStretchedBlockIndex)))
			{
				MostStretchedBlockIndex = BlockIndex;
			}
		}
		return MostStretchedBlockIndex;
	}

	inline int32 FindBlockIndex(const FTextLayout::FLineView& LineView, const int32 TextIndex)
	{
		return LineView.Blocks.IndexOfByPredicate([TextIndex](const TSharedRef<ILayoutBlock>& Block) { return Block->GetTextRange().Contains(TextIndex); });
	}

	/**
	 * A line break iterator with a single candidate per paragraph,
	 * like a custom one that never breaks inside a long phrase
	 */
	class FParagraphBreakIterator : public IBreakIterator
	{
	public:
		virtual void SetString(FString&& InString) override { OwnedString = MoveTemp(InString); String = OwnedString; Position = 0; }
		virtual void SetStringRef(FStringView InString) override { OwnedString.Reset(); String = InString; Position = 0; }
		virtual int32 GetCurrentPosition() const override { return Position; }
		virtual int32 ResetToBeginning() override { return Position = 0; }
		virtual int32 ResetToEnd() override { return Position = String.Len(); }
		virtual int32 MoveToPrevious() override { return MoveToCandidateBefore(Position); }
		virtual int32 MoveToNext() override { return MoveToCandidateAfter(Position); }
		virtual int32 MoveToCandidateBefore(const int32 InIndex) override
		{
			Position = (InIndex > String.Len()) ? String.Len() : 0;
			return (InIndex > 0) ? Position : INDEX_NONE;
		}
		virtual int32 MoveToCandidateAfter(const int32 InIndex) override
		{
			Position = String.Len();
			return (InIndex < String.Len()) ? Position : INDEX_NONE;
		}

	private:
		FString OwnedString;
		FStringView String;
		int32 Position = 0;
	};

	/** A layout block that counts the lookups of its renderer, which the grouping of highlighted blocks compares */
	class FCountingLayoutBlock : public ILayoutBlock
	{
	public:
		FCountingLayoutBlock(const TSharedRef<IRun>& InRun, const FTextRange& InRange, const FVector2f InSize, const FLayoutBlockTextContext& InTextContext, const TSharedPtr<IRunRenderer>& InRenderer, const TSharedRef<int32>& InNumRendererLookups)
			: Run(InRun)
			, Range(InRange)
			, Size(InSize)
			, TextContext(InTextContext)
			, Renderer(InRenderer)
			, NumRendererLookups(InNumRendererLookups)
		{
		}

		virtual TSharedRef<IRun> GetRun() const override { return Run; }
		virtual FTextRange GetTextRange() const override { return Range; }
		virtual FVector2f GetBlockSize() const override { return Size; }
		virtual FLayoutBlockTextContext GetTextContext() const override { return TextContext; }
		virtual TSharedPtr<IRunRenderer> GetRenderer() const override
		{
			++*NumRendererLookups;
			return Renderer;
		}
		virtual void SetLocation(const FVector2f& InLocation) override { Location = InLocation; }
		virtual FVector2f GetLocation() const override { return Location; }

PRAGMA_DISABLE_DEPRECATION_WARNINGS
		virtual FVector2D GetSize() const override { return FVector2D(Size); }
		virtual void SetLocationOffset(const FVector2D& InLocationOffset) override { Location = FVector2f(InLocationOffset); }
		virtual FVector2D GetLocationOffset() const override { return FVector2D(Location); }
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	private:
		TSharedRef<IRun> Run;
		FTextRange Range;
		FVector2f Size;
		FVector2f Location = FVector2f::ZeroVector;
		FLayoutBlockTextContext TextContext;
		TSharedPtr<IRunRenderer> Renderer;
		TSharedRef<int32> NumRendererLookups;
	};

	/** A text run whose blocks count the lookups of their renderer */
	class FCountingTextRun : public FSlateTextRun
	{
	public:
		static TSharedRef<FCountingTextRun> Create(const TSharedRef<const FString>& InText, const FTextBlockStyle& InStyle, const TSharedRef<int32>& InNumRendererLookups)
		{
			return MakeShareable(new FCountingTextRun(InText, InStyle, InNumRendererLookups));
		}

		virtual TSharedRef<ILayoutBlock> CreateBlock(int32 StartIndex, int32 EndIndex, FVector2D Size, const FLayoutBlockTextContext& InTextContext, const TSharedPtr<IRunRenderer>& Renderer) override
		{
			return MakeShared<FCountingLayoutBlock>(SharedThis(this), FTextRange(StartIndex, EndIndex), FVector2f(Size), InTextContext, Renderer, NumRendererLookups);
		}

		virtual TSharedRef<IRun> Clone() const override
		{
			return MakeShareable(new FCountingTextRun(*this));
		}

	private:
		FCountingTextRun(const TSharedRef<const FString>& InText, const FTextBlockStyle& InStyle, const TSharedRef<int32>& InNumRendererLookups)
			: FSlateTextRun(FRunInfo(), InText, InStyle)
			, NumRendererLookups(InNumRendererLookups)
		{
		}

		TSharedRef<int32> NumRendererLookups;
	};

	/** Exposes the protected display offset so tests can check where lines end up on screen */
	class FTestTextLayout : public FSlateTextLayout
	{
	public:
		static TSharedRef<FTestTextLayout> Create(SWidget* InOwner)
		{
			TSharedRef<FTestTextLayout> Layout = MakeShareable(new FTestTextLayout(InOwner));
			Layout->AggregateChildren();
			return Layout;
		}

		using FTextLayout::GetLineViewHorizontalDisplayOffset;

	private:
		explicit FTestTextLayout(SWidget* InOwner)
			: FSlateTextLayout(InOwner, MakeTextStyle(), false /* bLazyViewGeneration */)
		{
		}
	};
}

BEGIN_DEFINE_SPEC(FTextLayoutJustify, "Slate.Core.Text.TextLayout.Justify", EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)
	TSharedPtr<SBox> ParentWidget;
	TSharedPtr<UE::SlateCore::Tests::Private::Justify::FTestTextLayout> TextLayout;
	TSharedPtr<UE::SlateCore::Tests::Private::Justify::FTestTextLayout> ReferenceLayout;

	void TestJustifiedLinesSpanWrapWidth(float Scale);
	void TestRightToLeftParagraph(const FString& Paragraph, float Scale);
	void TestHitTestRoundTrip(const FString& Paragraph, ETextFlowDirection FlowDirection, float Scale = 1.0f);
	void TestBlocksAreContiguous(const FString& What, const FTextLayout::FLineView& LineView, float InTolerance);
	void TestExpansionsAreProportionalToWhitespace(const FString& Paragraph);
	void TestStretchedLinesSpanWrapWidth(const FString& What, const FString& Paragraph, ETextFlowDirection FlowDirection = ETextFlowDirection::LeftToRight);
	void TestEqualShares(const FString& What, const FTextLayout::FLineView& LineView, const FString& Text, int32 ContentEnd);
	void TestHighlightsFollowExpansions(const FString& Paragraph, ETextFlowDirection FlowDirection, float Scale = 1.0f);
	void TestClusterShares(const FString& What, int32 LineViewIndex, TFunctionRef<int32(TCHAR)> GetExpectedShares, bool bSpansWrapWidth = true);
	/** The glyphs of the overflow ellipsis in the default style */
	UE::SlateCore::Tests::Private::Justify::FEllipsisGlyphs GetEllipsisGlyphs();
	/** Carets on the stretched lines of the layout, trailing whitespace included, stay inside the layout */
	void TestCaretsStayInsideTheLayout(const FString& What);
END_DEFINE_SPEC(FTextLayoutJustify)

UE::SlateCore::Tests::Private::Justify::FEllipsisGlyphs FTextLayoutJustify::GetEllipsisGlyphs()
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
	if (!TestNotNull(TEXT("Slate has a renderer"), Renderer))
	{
		return FEllipsisGlyphs();
	}
	const FShapedGlyphSequenceRef Ellipsis = Renderer->GetFontCache()->ShapeOverflowEllipsisText(MakeTextStyle().Font, 1.0f);
	const TArray<FShapedGlyphEntry>& Glyphs = Ellipsis->GetGlyphsToRender();
	if (!TestFalse(TEXT("The overflow ellipsis has glyphs"), Glyphs.IsEmpty()))
	{
		return FEllipsisGlyphs();
	}
	return FEllipsisGlyphs{ Glyphs[0].GlyphIndex, Glyphs.Num() };
}

void FTextLayoutJustify::TestCaretsStayInsideTheLayout(const FString& What)
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	const TArray<FTextLayout::FLineView>& LineViews = TextLayout->GetLineViews();
	const double LayoutWidth = TextLayout->GetDrawSize().X;
	int32 NumStretchedLines = 0;
	for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
	{
		const FTextLayout::FLineView& LineView = LineViews[LineViewIndex];
		if (LineView.BlockJustificationExpansions.IsEmpty())
		{
			continue;
		}
		++NumStretchedLines;
		const FString& Text = *TextLayout->GetLineModels()[LineView.ModelIndex].Text;
		const int32 ContentEnd = GetContentEnd(Text, LineView.Range);
		TestTrue(FString::Printf(TEXT("%s: line %d ends with trailing whitespace"), *What, LineViewIndex), ContentEnd < LineView.Range.EndIndex);
		for (int32 TextIndex = ContentEnd; TextIndex <= LineView.Range.EndIndex; ++TextIndex)
		{
			// The caret at the end of the line, as the End key puts it, is at the soft wrap
			const double CaretX = TextLayout->GetLocationAt(FTextLocation(LineView.ModelIndex, TextIndex), TextIndex == LineView.Range.EndIndex).X;
			TestTrue(FString::Printf(TEXT("%s: line %d: the caret at %d (%.2f) is inside the layout (0 to %.2f)"), *What, LineViewIndex, TextIndex, CaretX, LayoutWidth),
				CaretX >= -PreciseTolerance && CaretX <= LayoutWidth + PreciseTolerance);
		}
	}
	TestTrue(FString::Printf(TEXT("%s: some line is stretched"), *What), NumStretchedLines > 0);
}

void FTextLayoutJustify::TestBlocksAreContiguous(const FString& What, const FTextLayout::FLineView& LineView, float InTolerance)
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	const FString& Text = *TextLayout->GetLineModels()[LineView.ModelIndex].Text;
	int32 LastVisibleIndex = INDEX_NONE;
	for (int32 Index = LineView.Range.BeginIndex; Index < LineView.Range.EndIndex; ++Index)
	{
		LastVisibleIndex = IsInvisibleChar(Text[Index]) ? LastVisibleIndex : Index;
	}

	// The unstretched extent of the content (every block but the trailing whitespace):
	// a block's unstretched start is its display left without its kerning and the expansions of the blocks before it
	double TotalExpansion = 0.0;
	double ContentLeft = MAX_dbl;
	double ContentRight = -MAX_dbl;
	for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
	{
		const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[BlockIndex];
		const FTextRange BlockRange = Block->GetTextRange();
		const float Expansion = GetExpansion(LineView, BlockIndex);

		TestTrue(FString::Printf(TEXT("%s: block %d has no negative expansion"), *What, BlockIndex), Expansion >= 0.0f);
		if (!IsWhitespaceBlock(*TextLayout, LineView, Block))
		{
			TestEqual(FString::Printf(TEXT("%s: content block %d is not stretched"), *What, BlockIndex), Expansion, 0.0f);
		}
		TestEqual(FString::Printf(TEXT("%s: block %d display width is its size and its expansion"), *What, BlockIndex), LineView.GetBlockDisplayWidth(BlockIndex), Block->GetBlockSize().X + Expansion, PreciseTolerance);
		TestEqual(FString::Printf(TEXT("%s: block %d display width by index and by block agree"), *What, BlockIndex), LineView.GetBlockDisplayWidth(BlockIndex), LineView.GetBlockDisplayWidth(Block));
		if (BlockIndex + 1 < LineView.Blocks.Num())
		{
			TestEqual(FString::Printf(TEXT("%s: block %d starts where block %d and its expansion end"), *What, BlockIndex + 1, BlockIndex),
				LineView.Blocks[BlockIndex + 1]->GetLocation().X, LineView.Blocks[BlockIndex]->GetLocation().X + LineView.GetBlockDisplayWidth(BlockIndex), InTolerance);
		}

		if (!BlockRange.IsEmpty() && BlockRange.BeginIndex <= LastVisibleIndex)
		{
			const int8 Kerning = Block->GetRun()->GetKerning(BlockRange.BeginIndex, TextLayout->GetScale(), Block->GetTextContext());
			const double UnstretchedLeft = LineView.Blocks[BlockIndex]->GetLocation().X - Kerning - TotalExpansion;
			ContentLeft = FMath::Min(ContentLeft, UnstretchedLeft);
			ContentRight = FMath::Max(ContentRight, UnstretchedLeft + Block->GetBlockSize().X);
		}
		TotalExpansion += Expansion;
	}

	if (!LineView.BlockJustificationExpansions.IsEmpty())
	{
		const double TargetWidth = (TextLayout->GetWrappingWidth() - TextLayout->GetMargin().GetTotalSpaceAlong<Orient_Horizontal>()) * TextLayout->GetScale();
		TestEqual(FString::Printf(TEXT("%s: the expansions add up to the stretch"), *What), TotalExpansion, TargetWidth - (ContentRight - ContentLeft), static_cast<double>(PreciseTolerance));
	}
}

void FTextLayoutJustify::TestClusterShares(const FString& What, int32 LineViewIndex, TFunctionRef<int32(TCHAR)> GetExpectedShares, bool bSpansWrapWidth)
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	// The caller lays out the same text as Left in ReferenceLayout, which gives the unstretched glyph positions
	const TArray<FTextLayout::FLineView>& LineViews = TextLayout->GetLineViews();
	const TArray<FTextLayout::FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
	if (!TestTrue(FString::Printf(TEXT("%s: line %d exists in both layouts"), *What, LineViewIndex), LineViews.IsValidIndex(LineViewIndex) && ReferenceLineViews.IsValidIndex(LineViewIndex))
		|| !TestTrue(FString::Printf(TEXT("%s: line %d holds the same text as Left"), *What, LineViewIndex), LineViews[LineViewIndex].Range == ReferenceLineViews[LineViewIndex].Range))
	{
		return;
	}

	const FTextLayout::FLineView& LineView = LineViews[LineViewIndex];
	const FString& Text = *TextLayout->GetLineModels()[LineView.ModelIndex].Text;
	const int32 ContentEnd = GetContentEnd(Text, LineView.Range);
	TArray<int32> Boundaries = GetGraphemeBoundaries(Text).Array().FilterByPredicate([&LineView, ContentEnd](const int32 Boundary) { return Boundary >= LineView.Range.BeginIndex && Boundary <= ContentEnd; });
	Boundaries.Sort();

	auto GetCaretX = [&LineView](const FTextLayout& Layout, const int32 TextIndex)
	{
		return Layout.GetLocationAt(FTextLocation(LineView.ModelIndex, TextIndex), TextIndex == LineView.Range.EndIndex).X;
	};

	// The extra advance each cluster gets on the stretched line, compared with Left
	TArray<double> ExtraAdvances;
	TArray<int32> ExpectedShares;
	double TotalExtraAdvance = 0.0;
	int32 TotalExpectedShares = 0;
	for (int32 Index = 0; Index + 1 < Boundaries.Num(); ++Index)
	{
		const int32 ClusterBegin = Boundaries[Index];
		const int32 ClusterEnd = Boundaries[Index + 1];
		const double Advance = FMath::Abs(GetCaretX(*TextLayout, ClusterEnd) - GetCaretX(*TextLayout, ClusterBegin));
		const double ReferenceAdvance = FMath::Abs(GetCaretX(*ReferenceLayout, ClusterEnd) - GetCaretX(*ReferenceLayout, ClusterBegin));
		ExtraAdvances.Add(Advance - ReferenceAdvance);
		ExpectedShares.Add(GetExpectedShares(Text[ClusterBegin]));
		TotalExtraAdvance += ExtraAdvances.Last();
		TotalExpectedShares += ExpectedShares.Last();
	}

	if (TotalExpectedShares <= 0)
	{
		AddError(FString::Printf(TEXT("%s: line %d has no justification opportunities"), *What, LineViewIndex));
		return;
	}
	const double Share = TotalExtraAdvance / TotalExpectedShares;
	TestTrue(FString::Printf(TEXT("%s: line %d is stretched"), *What, LineViewIndex), Share > PreciseTolerance);
	for (int32 Index = 0; Index < ExtraAdvances.Num(); ++Index)
	{
		TestEqual(FString::Printf(TEXT("%s: line %d: the cluster at %d is followed by %d equal shares of stretched whitespace"), *What, LineViewIndex, Boundaries[Index], ExpectedShares[Index]),
			ExtraAdvances[Index], ExpectedShares[Index] * Share, static_cast<double>(PreciseTolerance));
	}

	if (bSpansWrapWidth)
	{
		const double ContentWidth = FMath::Abs(GetCaretX(*TextLayout, ContentEnd) - GetCaretX(*TextLayout, LineView.Range.BeginIndex));
		TestEqual(FString::Printf(TEXT("%s: line %d spans the wrapping width"), *What, LineViewIndex), ContentWidth, static_cast<double>(TextLayout->GetWrappingWidth() * TextLayout->GetScale()), static_cast<double>(PreciseTolerance));
	}
}

void FTextLayoutJustify::TestJustifiedLinesSpanWrapWidth(float Scale)
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify, Scale);
	const TArray<FTextLayout::FLineView>& LineViews = TextLayout->GetLineViews();
	if (!TestTrue(TEXT("The paragraph must wrap onto at least three lines"), LineViews.Num() >= 3))
	{
		return;
	}

	for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num() - 1; ++LineViewIndex)
	{
		const FTextLayout::FLineView& LineView = LineViews[LineViewIndex];
		if (!TestFalse(FString::Printf(TEXT("Line %d must be stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty())
			|| !TestEqual(FString::Printf(TEXT("Line %d has one expansion per block"), LineViewIndex), LineView.BlockJustificationExpansions.Num(), LineView.Blocks.Num()))
		{
			continue;
		}

		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
		TestEqual(FString::Printf(TEXT("Line %d starts at the paragraph start"), LineViewIndex), InkExtent.Key, 0.0f, Tolerance);
		TestEqual(FString::Printf(TEXT("Line %d ink spans the wrapping width"), LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth * Scale, Tolerance);
		TestEqual(FString::Printf(TEXT("Line %d is displayed at the paragraph start"), LineViewIndex), TextLayout->GetLineViewHorizontalDisplayOffset(LineView), 0.0f, Tolerance);
		TestBlocksAreContiguous(FString::Printf(TEXT("Line %d"), LineViewIndex), LineView, Tolerance);

		for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
		{
			if (LineView.BlockJustificationExpansions[BlockIndex] > 0.0f)
			{
				TestTrue(FString::Printf(TEXT("Line %d: only whitespace blocks are stretched"), LineViewIndex), IsWhitespaceBlock(*TextLayout, LineView, LineView.Blocks[BlockIndex]));
			}
		}
	}

	TestTrue(TEXT("The last line of the paragraph must not be stretched"), LineViews.Last().BlockJustificationExpansions.IsEmpty());

	// Stretching must not grow the desired size beyond the wrapping width,
	// or auto-wrapped text would widen its own wrapping width
	LayoutParagraphs(*ReferenceLayout, { ParagraphText }, ETextJustify::Left, Scale);
	TestTrue(TEXT("Justified text is not reported wider than Left text or the wrapping width"), TextLayout->GetSize().X <= FMath::Max(ReferenceLayout->GetSize().X, WrapWidth) + UE_KINDA_SMALL_NUMBER);
}

void FTextLayoutJustify::TestRightToLeftParagraph(const FString& Paragraph, float Scale)
{
	using namespace UE::SlateCore::Tests::Private::Justify;
	using FLineView = FTextLayout::FLineView;

	TextLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
	LayoutParagraphs(*TextLayout, { Paragraph }, ETextJustify::Justify, Scale);
	ReferenceLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
	LayoutParagraphs(*ReferenceLayout, { Paragraph }, ETextJustify::Left, Scale);

	const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
	if (!TestTrue(TEXT("The paragraph must wrap onto at least three lines"), LineViews.Num() >= 3))
	{
		return;
	}
	TestTrue(TEXT("An RTL justified paragraph is visually right aligned"), TextLayout->GetVisualJustification() == ETextJustify::Right);

	// Right-aligned lines align to the layout width, so stretched trailing whitespace must not widen it
	TestTrue(TEXT("RTL justified text is not reported wider than Left text or the wrapping width"), TextLayout->GetSize().X <= FMath::Max(ReferenceLayout->GetSize().X, WrapWidth) + UE_KINDA_SMALL_NUMBER);

	// The last line is not stretched and has no trailing whitespace,
	// so it is right aligned exactly like Left in an RTL paragraph
	const FLineView& ReferenceLastLine = ReferenceLayout->GetLineViews().Last();
	const float LayoutRight = ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLastLine) + GetInkExtent(*ReferenceLayout, ReferenceLastLine).Value;
	for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
	{
		const FLineView& LineView = LineViews[LineViewIndex];
		TestTrue(FString::Printf(TEXT("Line %d has an RTL base direction"), LineViewIndex), LineView.TextBaseDirection == TextBiDi::ETextDirection::RightToLeft);

		const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
		TestEqual(FString::Printf(TEXT("Line %d ink ends at the paragraph start (right edge)"), LineViewIndex), DisplayOffset + InkExtent.Value, LayoutRight, Tolerance);
		if (IsLastViewOfModel(LineViews, LineViewIndex))
		{
			TestTrue(TEXT("The last line of an RTL paragraph must not be stretched"), LineView.BlockJustificationExpansions.IsEmpty());
		}
		else
		{
			// A line holding a single word has no inter-word whitespace to stretch
			const FString TrimmedLineText = Paragraph.Mid(LineView.Range.BeginIndex, LineView.Range.Len()).TrimStartAndEnd();
			int32 WhitespaceIndex = INDEX_NONE;
			if (!TrimmedLineText.FindChar(TEXT(' '), WhitespaceIndex))
			{
				TestTrue(FString::Printf(TEXT("Single-word RTL line %d must not be stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
				continue;
			}

			TestFalse(FString::Printf(TEXT("RTL line %d must be stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			TestEqual(FString::Printf(TEXT("RTL line %d ink spans the wrapping width"), LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth * Scale, Tolerance);
			TestBlocksAreContiguous(FString::Printf(TEXT("RTL line %d"), LineViewIndex), LineView, Tolerance);
		}
	}
}

void FTextLayoutJustify::TestHitTestRoundTrip(const FString& Paragraph, ETextFlowDirection FlowDirection, float Scale)
{
	using namespace UE::SlateCore::Tests::Private::Justify;
	using FLineView = FTextLayout::FLineView;

	TextLayout->SetTextFlowDirection(FlowDirection);
	LayoutParagraphs(*TextLayout, { Paragraph }, ETextJustify::Justify, Scale);
	ReferenceLayout->SetTextFlowDirection(FlowDirection);
	LayoutParagraphs(*ReferenceLayout, { Paragraph }, ETextJustify::Left, Scale);

	const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
	if (!TestTrue(TEXT("The paragraph must wrap"), LineViews.Num() >= 2) || !TestFalse(TEXT("The first line must be stretched"), LineViews[0].BlockJustificationExpansions.IsEmpty()))
	{
		return;
	}

	const FLineView& LineView = LineViews[0];
	const FString& Text = *TextLayout->GetLineModels()[0].Text;
	// GetLocationAt returns the bottom of the caret, so probe the middle of the line instead
	const double LineMiddleY = LineView.OffsetY + TextLayout->GetVerticalDisplayOffset() + LineView.TextHeight * 0.5f;
	const int32 ContentEnd = GetContentEnd(Text, LineView.Range);
	for (int32 TextIndex = LineView.Range.BeginIndex; TextIndex < LineView.Range.EndIndex; ++TextIndex)
	{
		// The trailing whitespace hangs past the stretched content, where carets stop at the edge of the layout
		if (TextIndex >= ContentEnd)
		{
			const double TrailingCaretX = TextLayout->GetLocationAt(FTextLocation(0, TextIndex + 1), true).X;
			TestTrue(FString::Printf(TEXT("Index %d: the caret after trailing whitespace is inside the layout"), TextIndex + 1),
				TrailingCaretX >= -PreciseTolerance && TrailingCaretX <= TextLayout->GetDrawSize().X + PreciseTolerance);
			continue;
		}

		const int32 BlockIndex = FindBlockIndex(LineView, TextIndex);
		if (!TestTrue(FString::Printf(TEXT("Index %d is in a block"), TextIndex), BlockIndex != INDEX_NONE))
		{
			continue;
		}
		const bool bIsRightToLeft = LineView.Blocks[BlockIndex]->GetTextContext().TextDirection == TextBiDi::ETextDirection::RightToLeft;
		const double Forward = bIsRightToLeft ? -1.0 : 1.0;

		const FVector2D CaretLocation = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, TextIndex), false)));
		const FVector2D NextCaretLocation = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, TextIndex + 1), true)));

		// Hitting just inside the leading part of a character must return the caret position before it
		const FTextLocation HitLocation = TextLayout->GetTextLocationAt(FVector2D(CaretLocation.X + 0.5 * Forward * Scale, LineMiddleY));
		TestEqual(FString::Printf(TEXT("Index %d: hit-test round trip"), TextIndex), HitLocation.GetOffset(), TextIndex);

		// The caret after the last character of a run of one direction is at the edge of the next run,
		// which is not the edge of this character
		const int32 NextBlockIndex = FindBlockIndex(LineView, TextIndex + 1);
		if (NextBlockIndex != INDEX_NONE && LineView.Blocks[NextBlockIndex]->GetTextContext().TextDirection != LineView.Blocks[BlockIndex]->GetTextContext().TextDirection)
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("Index %d: carets move in the text direction"), TextIndex), (NextCaretLocation.X - CaretLocation.X) * Forward > 0.0);

		// A character owns the stretched whitespace after it:
		// hitting its last quarter, or the middle of that whitespace, returns the caret after it
		const double ReferenceAdvance = FMath::Abs(ReferenceLayout->GetLocationAt(FTextLocation(0, TextIndex + 1), true).X - ReferenceLayout->GetLocationAt(FTextLocation(0, TextIndex), false).X);
		const double Stretch = FMath::Abs(NextCaretLocation.X - CaretLocation.X) - ReferenceAdvance;
		if (Stretch > PreciseTolerance && FTextChar::IsWhitespace(Text[TextIndex]) == IsWhitespaceBlock(*TextLayout, LineView, LineView.Blocks[BlockIndex]))
		{
			const double TrailingPart = FMath::Lerp(CaretLocation.X, NextCaretLocation.X, 0.75);
			const FTextLocation TrailingHitLocation = TextLayout->GetTextLocationAt(FVector2D(TrailingPart, LineMiddleY));
			TestEqual(FString::Printf(TEXT("Index %d: hitting the end of a stretched character"), TextIndex), TrailingHitLocation.GetOffset(), TextIndex + 1);

			const FTextLocation StretchHitLocation = TextLayout->GetTextLocationAt(FVector2D(NextCaretLocation.X - Forward * Stretch * 0.5, LineMiddleY));
			TestEqual(FString::Printf(TEXT("Index %d: hitting the stretched whitespace after the character"), TextIndex), StretchHitLocation.GetOffset(), TextIndex + 1);
		}
	}

	// The caret before each word must sit on that word's leading edge,
	// not at the end of the unstretched space before it
	const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
	for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
	{
		const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[BlockIndex];
		if (Block->GetTextRange().BeginIndex > LineView.Range.BeginIndex && !IsWhitespaceBlock(*TextLayout, LineView, Block))
		{
			const bool bIsRightToLeft = Block->GetTextContext().TextDirection == TextBiDi::ETextDirection::RightToLeft;
			const float LeadingEdge = Block->GetLocation().X + (bIsRightToLeft ? Block->GetBlockSize().X : 0.0f);
			const FVector2D CaretLocation = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Block->GetTextRange().BeginIndex), false)));
			TestEqual(FString::Printf(TEXT("Caret before block %d is at the block"), BlockIndex), CaretLocation.X, static_cast<double>(LeadingEdge + DisplayOffset), static_cast<double>(Tolerance));
		}
	}
}

void FTextLayoutJustify::TestExpansionsAreProportionalToWhitespace(const FString& Paragraph)
{
	using namespace UE::SlateCore::Tests::Private::Justify;
	using FLineView = FTextLayout::FLineView;

	LayoutParagraphs(*TextLayout, { Paragraph }, ETextJustify::Justify);
	const FLineView& LineView = TextLayout->GetLineViews()[0];
	if (!TestFalse(TEXT("The first line must be stretched"), LineView.BlockJustificationExpansions.IsEmpty()))
	{
		return;
	}

	float TotalExpansion = 0.0f;
	float MaxExpansion = 0.0f;
	float SharePerChar = -1.0f;
	int32 NumStretchedBlocks = 0;
	int32 MaxCharsInBlock = 0;
	for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
	{
		const float Expansion = GetExpansion(LineView, BlockIndex);
		if (Expansion <= 0.0f)
		{
			continue;
		}

		const int32 NumChars = CountWhitespace(Paragraph, LineView.Blocks[BlockIndex]->GetTextRange());
		if (NumChars <= 0)
		{
			AddError(FString::Printf(TEXT("Stretched block %d holds no whitespace"), BlockIndex));
			continue;
		}
		TotalExpansion += Expansion;
		MaxExpansion = FMath::Max(MaxExpansion, Expansion);
		MaxCharsInBlock = FMath::Max(MaxCharsInBlock, NumChars);
		++NumStretchedBlocks;

		const float BlockSharePerChar = Expansion / NumChars;
		if (SharePerChar < 0.0f)
		{
			SharePerChar = BlockSharePerChar;
		}
		TestEqual(FString::Printf(TEXT("Stretched whitespace in block %d (%d characters) gets the same share per character"), BlockIndex, NumChars), BlockSharePerChar, SharePerChar, 0.01f);
	}

	TestTrue(TEXT("The first line has at least three stretched whitespace blocks"), NumStretchedBlocks >= 3);
	TestTrue(TEXT("The first line has a stretched block of several whitespace characters"), MaxCharsInBlock >= 2);
	TestTrue(TEXT("No single block absorbs all of the extra space"), MaxExpansion < TotalExpansion - UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("The stretched content spans the wrapping width"), GetContentExtent(*TextLayout, LineView).Value - GetContentExtent(*TextLayout, LineView).Key, WrapWidth, Tolerance);
}

void FTextLayoutJustify::TestStretchedLinesSpanWrapWidth(const FString& What, const FString& Paragraph, ETextFlowDirection FlowDirection)
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	TextLayout->SetTextFlowDirection(FlowDirection);
	LayoutParagraphs(*TextLayout, { Paragraph }, ETextJustify::Justify);
	const TArray<FTextLayout::FLineView>& LineViews = TextLayout->GetLineViews();
	if (!TestTrue(FString::Printf(TEXT("%s: the paragraph must wrap onto at least two lines"), *What), LineViews.Num() >= 2))
	{
		return;
	}

	for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num() - 1; ++LineViewIndex)
	{
		const FTextLayout::FLineView& LineView = LineViews[LineViewIndex];
		TestFalse(FString::Printf(TEXT("%s: line %d must be stretched"), *What, LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
		TestEqual(FString::Printf(TEXT("%s: line %d ink spans the wrapping width"), *What, LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);
		TestBlocksAreContiguous(FString::Printf(TEXT("%s: line %d"), *What, LineViewIndex), LineView, Tolerance);
	}
	TestTrue(FString::Printf(TEXT("%s: the last line is not stretched"), *What), LineViews.Last().BlockJustificationExpansions.IsEmpty());
}

void FTextLayoutJustify::TestEqualShares(const FString& What, const FTextLayout::FLineView& LineView, const FString& Text, int32 ContentEnd)
{
	using namespace UE::SlateCore::Tests::Private::Justify;

	// Each space before the end of the content is one opportunity, and must be stretched in its own block
	TArray<int32> ExpectedBlockShares;
	int32 ExpectedNumShares = 0;
	for (const TSharedRef<ILayoutBlock>& Block : LineView.Blocks)
	{
		const FTextRange BlockRange = Block->GetTextRange();
		ExpectedBlockShares.Add(CountWhitespace(Text, FTextRange(BlockRange.BeginIndex, FMath::Max(BlockRange.BeginIndex, FMath::Min(BlockRange.EndIndex, ContentEnd)))));
		ExpectedNumShares += ExpectedBlockShares.Last();
	}

	float TotalExpansion = 0.0f;
	for (const float Expansion : LineView.BlockJustificationExpansions)
	{
		TotalExpansion += Expansion;
	}
	if (!TestTrue(FString::Printf(TEXT("%s: the line is stretched"), *What), ExpectedNumShares > 0 && TotalExpansion > 0.0f))
	{
		return;
	}

	// Every opportunity gets the same space: each block holds one share per space in it
	const float Share = TotalExpansion / ExpectedNumShares;
	for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
	{
		TestEqual(FString::Printf(TEXT("%s: block %d holds one equal share per space in it"), *What, BlockIndex), GetExpansion(LineView, BlockIndex) / Share, static_cast<float>(ExpectedBlockShares[BlockIndex]), PreciseTolerance);
	}
}

void FTextLayoutJustify::TestHighlightsFollowExpansions(const FString& Paragraph, ETextFlowDirection FlowDirection, float Scale)
{
	using namespace UE::SlateCore::Tests::Private::Justify;
	using FLineView = FTextLayout::FLineView;

	TextLayout->SetTextFlowDirection(FlowDirection);
	LayoutParagraphs(*TextLayout, { Paragraph }, ETextJustify::Justify, Scale);
	if (!TestFalse(TEXT("The first line must be stretched"), TextLayout->GetLineViews()[0].BlockJustificationExpansions.IsEmpty()))
	{
		return;
	}

	// A single character, a word, and a span across a space
	const int32 FirstSpace = Paragraph.Find(TEXT(" "));
	const int32 SecondSpace = Paragraph.Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromStart, FirstSpace + 1);
	const TArray<FTextRange> Ranges = { FTextRange(1, 2), FTextRange(FirstSpace + 1, SecondSpace), FTextRange(1, SecondSpace - 1) };
	TSharedRef<FNullLineHighlighter> Highlighter = MakeShared<FNullLineHighlighter>();
	TArray<FTextLineHighlight> LineHighlights;
	for (int32 RangeIndex = 0; RangeIndex < Ranges.Num(); ++RangeIndex)
	{
		LineHighlights.Add(FTextLineHighlight(0, Ranges[RangeIndex], RangeIndex + 1, Highlighter));
	}
	TextLayout->SetLineHighlights(LineHighlights);
	TextLayout->UpdateIfNeeded();

	const FLineView& LineView = TextLayout->GetLineViews()[0];
	if (!TestEqual(TEXT("One overlay highlight per range"), LineView.OverlayHighlights.Num(), Ranges.Num()))
	{
		return;
	}

	// Highlights are ordered by z-order, which is the order of the ranges
	const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
	const bool bIsRightToLeft = FlowDirection == ETextFlowDirection::RightToLeft;
	for (int32 RangeIndex = 0; RangeIndex < Ranges.Num(); ++RangeIndex)
	{
		const FTextRange& Range = Ranges[RangeIndex];
		const FTextLayout::FLineViewHighlight& Highlight = LineView.OverlayHighlights[RangeIndex];
		const FVector2D Start = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Range.BeginIndex), false)));
		const FVector2D End = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Range.EndIndex), bIsRightToLeft)));
		TestTrue(FString::Printf(TEXT("Range %d runs in the text direction"), RangeIndex), bIsRightToLeft ? End.X < Start.X : End.X > Start.X);
		TestEqual(FString::Printf(TEXT("Highlight %d starts at the shifted text"), RangeIndex), static_cast<double>(Highlight.Offset.X + DisplayOffset), FMath::Min(Start.X, End.X), static_cast<double>(PreciseTolerance));
		TestEqual(FString::Printf(TEXT("Highlight %d has the width of the shifted text"), RangeIndex), static_cast<double>(Highlight.Width), FMath::Abs(End.X - Start.X), static_cast<double>(PreciseTolerance));
	}

	// The highlight of every character of the line is the space up to the caret after it, stretched whitespace included
	for (int32 TextIndex = LineView.Range.BeginIndex; TextIndex + 1 < LineView.Range.EndIndex; ++TextIndex)
	{
		TextLayout->SetLineHighlights({ FTextLineHighlight(0, FTextRange(TextIndex, TextIndex + 1), 1, Highlighter) });
		TextLayout->UpdateIfNeeded();
		const FLineView& UpdatedLineView = TextLayout->GetLineViews()[0];
		if (!TestEqual(FString::Printf(TEXT("Character %d has one highlight"), TextIndex), UpdatedLineView.OverlayHighlights.Num(), 1))
		{
			continue;
		}
		const FVector2D Start = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, TextIndex), false)));
		const FVector2D End = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, TextIndex + 1), bIsRightToLeft)));
		TestEqual(FString::Printf(TEXT("Character %d highlight width"), TextIndex), static_cast<double>(UpdatedLineView.OverlayHighlights[0].Width), FMath::Abs(End.X - Start.X), static_cast<double>(PreciseTolerance));
	}
}

void FTextLayoutJustify::Define()
{
	using namespace UE::SlateCore::Tests::Private;
	using namespace UE::SlateCore::Tests::Private::Justify;
	using FLineView = FTextLayout::FLineView;

	BeforeEach([this]()
	{
		ParentWidget = SNew(SBox);
		TextLayout = FTestTextLayout::Create(ParentWidget.Get());
		ReferenceLayout = FTestTextLayout::Create(ParentWidget.Get());

		// Set explicitly, so that neither depends on Slate.DefaultTextFlowDirection or Slate.DefaultTextShapingMethod
		for (FTestTextLayout* Layout : { TextLayout.Get(), ReferenceLayout.Get() })
		{
			Layout->SetTextFlowDirection(ETextFlowDirection::LeftToRight);
			Layout->SetTextShapingMethod(ETextShapingMethod::FullShaping);
		}
	});

	AfterEach([this]()
	{
		TextLayout.Reset();
		ReferenceLayout.Reset();
		ParentWidget.Reset();
	});

	It("StretchesSoftWrappedLinesToTheWrapWidth", [this]()
	{
		TestJustifiedLinesSpanWrapWidth(1.0f);
	});

	It("StretchesSoftWrappedLinesToTheWrapWidthAtDPIScale", [this]()
	{
		TestJustifiedLinesSpanWrapWidth(2.0f);
	});

	It("KeepsTheWrappingOfLeft", [this]()
	{
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		LayoutParagraphs(*ReferenceLayout, { ParagraphText }, ETextJustify::Left);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
		if (!TestEqual(TEXT("Justify wraps into the same number of lines as Left"), LineViews.Num(), ReferenceLineViews.Num()))
		{
			return;
		}
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
		{
			TestTrue(FString::Printf(TEXT("Line %d covers the same text as Left"), LineViewIndex), LineViews[LineViewIndex].Range == ReferenceLineViews[LineViewIndex].Range);
			TestEqual(FString::Printf(TEXT("Line %d has the same height as Left"), LineViewIndex), LineViews[LineViewIndex].Size.Y, ReferenceLineViews[LineViewIndex].Size.Y);
		}

		TestFalse(TEXT("The first line is stretched, unlike Left's"), LineViews[0].BlockJustificationExpansions.IsEmpty());
		TestEqual(TEXT("The first line ends at the wrapping width"), GetInkExtent(*TextLayout, LineViews[0]).Value, WrapWidth, Tolerance);

		// The last line of a paragraph is laid out exactly like Left
		const FLineView& LastLine = LineViews.Last();
		const FLineView& ReferenceLastLine = ReferenceLineViews.Last();
		TestEqual(TEXT("The last line has the same width as Left"), LastLine.Size.X, ReferenceLastLine.Size.X, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("The last line has the same display offset as Left"), TextLayout->GetLineViewHorizontalDisplayOffset(LastLine), ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLastLine), UE_KINDA_SMALL_NUMBER);
		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LastLine);
		const TPair<float, float> ReferenceInkExtent = GetInkExtent(*ReferenceLayout, ReferenceLastLine);
		TestEqual(TEXT("The last line ink ends where Left's does"), InkExtent.Value, ReferenceInkExtent.Value, Tolerance);
	});

	It("DoesNotStretchHardBrokenLines", [this]()
	{
		// The first paragraph fits on one line, so it ends with a hard line-break and must not be stretched
		LayoutParagraphs(*TextLayout, { TEXT("A short line"), ParagraphText, TEXT("Another short one") }, ETextJustify::Justify);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			const bool bIsLastViewOfModel = IsLastViewOfModel(LineViews, LineViewIndex);
			TestTrue(FString::Printf(TEXT("Line %d (paragraph %d) is stretched only when it is soft-wrapped"), LineViewIndex, LineView.ModelIndex), LineView.BlockJustificationExpansions.IsEmpty() == bIsLastViewOfModel);
			if (bIsLastViewOfModel)
			{
				TestEqual(FString::Printf(TEXT("Line %d (paragraph %d) is aligned to the paragraph start"), LineViewIndex, LineView.ModelIndex), TextLayout->GetLineViewHorizontalDisplayOffset(LineView), 0.0f, Tolerance);
			}
		}
	});

	It("JustifiesTwoLineParagraphs", [this]()
	{
		// Cut the paragraph after the first two words of its second line
		LayoutParagraphs(*ReferenceLayout, { ParagraphText }, ETextJustify::Left);
		const int32 SecondLineBegin = ReferenceLayout->GetLineViews()[1].Range.BeginIndex;
		const int32 FirstSpace = ParagraphText.Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromStart, SecondLineBegin);
		const int32 SecondSpace = ParagraphText.Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromStart, FirstSpace + 1);
		const FString TwoLineText = ParagraphText.Left(SecondSpace);

		LayoutParagraphs(*TextLayout, { TwoLineText }, ETextJustify::Justify);
		LayoutParagraphs(*ReferenceLayout, { TwoLineText }, ETextJustify::Left);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
		if (!TestEqual(TEXT("The paragraph wraps onto exactly two lines"), LineViews.Num(), 2) || !TestEqual(TEXT("Left wraps it onto two lines too"), ReferenceLineViews.Num(), 2))
		{
			return;
		}

		TestFalse(TEXT("The first line is stretched"), LineViews[0].BlockJustificationExpansions.IsEmpty());
		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineViews[0]);
		TestEqual(TEXT("The first line ink spans the wrapping width"), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);

		const FLineView& SecondLine = LineViews[1];
		const FLineView& ReferenceSecondLine = ReferenceLineViews[1];
		TestTrue(TEXT("The second (last) line is not stretched"), SecondLine.BlockJustificationExpansions.IsEmpty());
		TestEqual(TEXT("The second line is a single block like Left's"), SecondLine.Blocks.Num(), ReferenceSecondLine.Blocks.Num());
		TestEqual(TEXT("The second line has Left's width"), SecondLine.Size.X, ReferenceSecondLine.Size.X);
		TestEqual(TEXT("The second line has Left's display offset"), TextLayout->GetLineViewHorizontalDisplayOffset(SecondLine), ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceSecondLine));
	});

	It("DoesNotStretchSingleWordLines", [this]()
	{
		// Each word gets a line of its own, so there is no inter-word whitespace to stretch.
		// The paragraph after it shows that the layout does stretch
		const FString SingleWordText = TEXT("Antidisestablishmentarianism Floccinaucinihilipilification Pneumonoultramicroscopic");
		LayoutParagraphs(*TextLayout, { SingleWordText, ParagraphText }, ETextJustify::Justify);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		int32 NumSingleWordLines = 0;
		bool bStretchesSecondParagraph = false;
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			if (LineView.ModelIndex == 0)
			{
				++NumSingleWordLines;
				TestTrue(FString::Printf(TEXT("Single-word line %d must not be stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
				TestEqual(FString::Printf(TEXT("Single-word line %d starts at the paragraph start"), LineViewIndex), GetInkExtent(*TextLayout, LineView).Key, 0.0f, Tolerance);
			}
			else
			{
				bStretchesSecondParagraph |= !LineView.BlockJustificationExpansions.IsEmpty();
			}
		}
		TestTrue(TEXT("Each word wraps onto its own line"), NumSingleWordLines >= 3);
		TestTrue(TEXT("The wrapped paragraph after them is stretched"), bStretchesSecondParagraph);
	});

	It("BehavesAsLeftWithoutWrapping", [this]()
	{
		LayoutParagraphs(*TextLayout, { ParagraphText, TEXT("A short line") }, ETextJustify::Justify, 1.0f, 0.0f);
		LayoutParagraphs(*ReferenceLayout, { ParagraphText, TEXT("A short line") }, ETextJustify::Left, 1.0f, 0.0f);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
		if (!TestEqual(TEXT("One line per paragraph"), LineViews.Num(), 2) || !TestEqual(TEXT("Left has one line per paragraph"), ReferenceLineViews.Num(), 2))
		{
			return;
		}
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			const FLineView& ReferenceLineView = ReferenceLineViews[LineViewIndex];
			TestTrue(FString::Printf(TEXT("Line %d is not stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			TestEqual(FString::Printf(TEXT("Line %d has Left's blocks"), LineViewIndex), LineView.Blocks.Num(), ReferenceLineView.Blocks.Num());
			TestEqual(FString::Printf(TEXT("Line %d has Left's width"), LineViewIndex), LineView.Size.X, ReferenceLineView.Size.X);
			TestEqual(FString::Printf(TEXT("Line %d has Left's display offset"), LineViewIndex), TextLayout->GetLineViewHorizontalDisplayOffset(LineView), ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLineView));
		}
		TestTrue(TEXT("Same layout size as Left"), FVector2f(TextLayout->GetSize()) == FVector2f(ReferenceLayout->GetSize()));

		// The same text is stretched once it wraps
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		TestFalse(TEXT("The paragraph is stretched when it wraps"), TextLayout->GetLineViews()[0].BlockJustificationExpansions.IsEmpty());
	});

	It("AppliesTheMargin", [this]()
	{
		const FMargin Margin(10.0f, 4.0f, 20.0f, 6.0f);
		const float Scale = 2.0f;
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify, Scale, WrapWidth, Margin);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		if (!TestTrue(TEXT("The paragraph must wrap onto at least two lines"), LineViews.Num() >= 2))
		{
			return;
		}
		const float ExpectedWidth = (WrapWidth - Margin.GetTotalSpaceAlong<Orient_Horizontal>()) * Scale;
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num() - 1; ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
			TestFalse(FString::Printf(TEXT("Line %d must be stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			TestEqual(FString::Printf(TEXT("Line %d ink spans the wrapping width without the margin"), LineViewIndex), InkExtent.Value - InkExtent.Key, ExpectedWidth, Tolerance);
			TestEqual(FString::Printf(TEXT("Line %d starts after the left margin"), LineViewIndex), TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + InkExtent.Key, Margin.Left * Scale, Tolerance);
		}
		TestTrue(TEXT("Justified text with a margin is not reported wider than the wrapping width"), TextLayout->GetSize().X <= WrapWidth + Tolerance);
	});

	It("StretchesInterWordWhitespaceProportionally", [this]()
	{
		// A double space gets twice the extra advance of a single space
		TestExpansionsAreProportionalToWhitespace(TEXT("One two  three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen."));
	});

	It("StretchesConsecutiveSpacesAndTabs", [this]()
	{
		TestExpansionsAreProportionalToWhitespace(TEXT("Alpha \tbeta   gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho."));
	});

	It("KeepsLeadingIndentRigid", [this]()
	{
		LayoutParagraphs(*TextLayout, { FString(TEXT("    ")) + ParagraphText }, ETextJustify::Justify);
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestFalse(TEXT("The first line must be stretched"), LineView.BlockJustificationExpansions.IsEmpty()))
		{
			return;
		}

		const TSharedRef<ILayoutBlock>& IndentBlock = LineView.Blocks[0];
		TestTrue(TEXT("The indent is a block of its own"), IndentBlock->GetTextRange() == FTextRange(0, 4));
		TestEqual(TEXT("The indent is not stretched"), GetExpansion(LineView, 0), 0.0f);
		TestEqual(TEXT("The indent starts the line"), IndentBlock->GetLocation().X, 0.0f, Tolerance);
		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
		TestEqual(TEXT("The first word follows the indent"), InkExtent.Key, IndentBlock->GetBlockSize().X, Tolerance);
		TestEqual(TEXT("The indented line ends at the wrapping width"), InkExtent.Value, WrapWidth, Tolerance);
	});

#if UE_ENABLE_ICU // Without ICU, bidirectional analysis and line breaking only know left-to-right text and spaces
	It("KeepsRightToLeftLeadingIndentRigid", [this]()
	{
		const FString IndentedText = FString(TEXT("    ")) + HebrewParagraphText;
		TextLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
		LayoutParagraphs(*TextLayout, { IndentedText }, ETextJustify::Justify);
		ReferenceLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
		LayoutParagraphs(*ReferenceLayout, { HebrewParagraphText }, ETextJustify::Left);

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestFalse(TEXT("The first line must be stretched"), LineView.BlockJustificationExpansions.IsEmpty()))
		{
			return;
		}

		const int32 IndentBlockIndex = FindBlockIndex(LineView, 0);
		if (!TestTrue(TEXT("The indent is in a block"), IndentBlockIndex != INDEX_NONE))
		{
			return;
		}
		const TSharedRef<ILayoutBlock>& IndentBlock = LineView.Blocks[IndentBlockIndex];
		TestTrue(TEXT("The indent is a block of its own"), IndentBlock->GetTextRange() == FTextRange(0, 4));
		TestEqual(TEXT("The indent is not stretched"), GetExpansion(LineView, IndentBlockIndex), 0.0f);

		const TPair<float, float> ContentExtent = GetContentExtent(*TextLayout, LineView);
		TestEqual(TEXT("The indent is the rightmost part of the line"), IndentBlock->GetLocation().X + IndentBlock->GetBlockSize().X, ContentExtent.Value, Tolerance);
		TestEqual(TEXT("The indented line spans the wrapping width"), ContentExtent.Value - ContentExtent.Key, WrapWidth, Tolerance);

		const FLineView& ReferenceLastLine = ReferenceLayout->GetLineViews().Last();
		const float LayoutRight = ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLastLine) + GetInkExtent(*ReferenceLayout, ReferenceLastLine).Value;
		TestEqual(TEXT("The indent ends at the paragraph start (right edge)"), TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + ContentExtent.Value, LayoutRight, Tolerance);
	});
#endif

	It("JustifiesRightToLeftParagraphs", [this]()
	{
		TestRightToLeftParagraph(ParagraphText, 1.0f);
	});

#if UE_ENABLE_ICU
	It("JustifiesHebrewParagraphs", [this]()
	{
		TestRightToLeftParagraph(HebrewParagraphText, 1.0f);
	});

	It("JustifiesHebrewParagraphsAtDPIScale", [this]()
	{
		TestRightToLeftParagraph(HebrewParagraphText, 2.0f);
	});

	It("JustifiesMixedDirectionLines", [this]()
	{
		TextLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
		LayoutParagraphs(*TextLayout, { MixedDirectionParagraphText }, ETextJustify::Justify);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		if (!TestTrue(TEXT("The paragraph must wrap onto at least two lines"), LineViews.Num() >= 2))
		{
			return;
		}

		const FString& Text = *TextLayout->GetLineModels()[0].Text;
		const double LineMiddleY = LineViews[0].OffsetY + TextLayout->GetVerticalDisplayOffset() + LineViews[0].TextHeight * 0.5f;
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num() - 1; ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			TestFalse(FString::Printf(TEXT("Line %d must be stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
			TestEqual(FString::Printf(TEXT("Line %d ink spans the wrapping width"), LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);
			TestBlocksAreContiguous(FString::Printf(TEXT("Mixed-direction line %d"), LineViewIndex), LineView, Tolerance);

			const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
			bool bHasLeftToRightBlock = false;
			for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
			{
				const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[BlockIndex];
				const FTextRange BlockRange = Block->GetTextRange();
				if (FChar::IsDigit(Text[BlockRange.BeginIndex]))
				{
					bHasLeftToRightBlock |= Block->GetTextContext().TextDirection == TextBiDi::ETextDirection::LeftToRight;
					TestEqual(FString::Printf(TEXT("Line %d: the number in block %d is not stretched"), LineViewIndex, BlockIndex), GetExpansion(LineView, BlockIndex), 0.0f);
				}

				// The middle of stretched whitespace belongs to that whitespace
				if (GetExpansion(LineView, BlockIndex) > 0.0f && LineViewIndex == 0)
				{
					const double StretchMiddle = DisplayOffset + Block->GetLocation().X + LineView.GetBlockDisplayWidth(BlockIndex) * 0.5;
					const int32 HitOffset = TextLayout->GetTextLocationAt(FVector2D(StretchMiddle, LineMiddleY)).GetOffset();
					TestTrue(FString::Printf(TEXT("Line %d: hitting the middle of the stretched whitespace in block %d lands in it"), LineViewIndex, BlockIndex), HitOffset >= BlockRange.BeginIndex && HitOffset <= BlockRange.EndIndex);
				}
			}
			TestTrue(FString::Printf(TEXT("Line %d has an LTR number"), LineViewIndex), bHasLeftToRightBlock);
		}
	});
#endif

	It("HitTestsTheShiftedGlyphs", [this]()
	{
		TestHitTestRoundTrip(ParagraphText, ETextFlowDirection::LeftToRight);
	});

#if UE_ENABLE_ICU
	It("HitTestsTheShiftedRightToLeftGlyphs", [this]()
	{
		TestHitTestRoundTrip(HebrewParagraphText, ETextFlowDirection::RightToLeft);
	});
#endif

	It("HighlightsCoverTheStretchedWhitespace", [this]()
	{
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);

		const FTextRange FirstLineRange = TextLayout->GetLineViews()[0].Range;
		const FTextRange SecondWordRange(4, 9); // "quick"
		const FTextRange SpanRange(4, 15); // "quick brown", across stretched whitespace
		TSharedRef<FNullLineHighlighter> Highlighter = MakeShared<FNullLineHighlighter>();
		TextLayout->SetLineHighlights({
			FTextLineHighlight(0, FirstLineRange, 1, Highlighter),
			FTextLineHighlight(0, SecondWordRange, 2, Highlighter),
			FTextLineHighlight(0, SpanRange, 3, Highlighter),
		});
		TextLayout->UpdateIfNeeded();

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestEqual(TEXT("Three overlay highlights on the first line"), LineView.OverlayHighlights.Num(), 3))
		{
			return;
		}

		// Highlights are ordered by z-order, but sort them by size so the test does not depend on that
		TArray<FTextLayout::FLineViewHighlight> Highlights = LineView.OverlayHighlights;
		Highlights.Sort([](const FTextLayout::FLineViewHighlight& A, const FTextLayout::FLineViewHighlight& B) { return A.Width < B.Width; });

		const FTextLayout::FLineViewHighlight& LineHighlight = Highlights[2];
		TestEqual(TEXT("A full-line highlight is a single span starting at the line start"), LineHighlight.Offset.X, 0.0f, Tolerance);
		TestTrue(TEXT("A full-line highlight covers the whole stretched line"), LineHighlight.Width >= WrapWidth - Tolerance);
		TestEqual(TEXT("A full-line highlight is as wide as the line"), LineHighlight.Width, LineView.Size.X, Tolerance);

		const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		auto TestHighlightCovers = [this, DisplayOffset](const TCHAR* What, const FTextLayout::FLineViewHighlight& Highlight, const FTextRange& Range)
		{
			const FVector2D Start = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Range.BeginIndex), false)));
			const FVector2D End = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Range.EndIndex), false)));
			TestEqual(FString::Printf(TEXT("%s starts at the shifted text"), What), static_cast<double>(Highlight.Offset.X + DisplayOffset), End.X < Start.X ? End.X : Start.X, static_cast<double>(Tolerance));
			TestEqual(FString::Printf(TEXT("%s has the width of the shifted text"), What), static_cast<double>(Highlight.Width), FMath::Abs(End.X - Start.X), static_cast<double>(Tolerance));
		};
		TestHighlightCovers(TEXT("A word highlight"), Highlights[0], SecondWordRange);
		TestHighlightCovers(TEXT("A highlight across stretched whitespace"), Highlights[1], SpanRange);
	});

#if UE_ENABLE_ICU
	It("HighlightsRightToLeftWords", [this]()
	{
		TextLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
		LayoutParagraphs(*TextLayout, { HebrewParagraphText }, ETextJustify::Justify);

		const int32 FirstSpace = HebrewParagraphText.Find(TEXT(" "));
		const int32 SecondSpace = HebrewParagraphText.Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromStart, FirstSpace + 1);
		const FTextRange FirstLineRange = TextLayout->GetLineViews()[0].Range;
		const FTextRange SecondWordRange(FirstSpace + 1, SecondSpace);
		const FTextRange SpanRange(0, SecondSpace);
		TSharedRef<FNullLineHighlighter> Highlighter = MakeShared<FNullLineHighlighter>();
		TextLayout->SetLineHighlights({
			FTextLineHighlight(0, FirstLineRange, 1, Highlighter),
			FTextLineHighlight(0, SecondWordRange, 2, Highlighter),
			FTextLineHighlight(0, SpanRange, 3, Highlighter),
		});
		TextLayout->UpdateIfNeeded();

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestFalse(TEXT("The first line must be stretched"), LineView.BlockJustificationExpansions.IsEmpty())
			|| !TestEqual(TEXT("Three overlay highlights on the first line"), LineView.OverlayHighlights.Num(), 3))
		{
			return;
		}

		TArray<FTextLayout::FLineViewHighlight> Highlights = LineView.OverlayHighlights;
		Highlights.Sort([](const FTextLayout::FLineViewHighlight& A, const FTextLayout::FLineViewHighlight& B) { return A.Width < B.Width; });
		TestEqual(TEXT("A full-line highlight is as wide as the line"), Highlights[2].Width, LineView.Size.X, Tolerance);

		const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		auto TestHighlightCovers = [this, DisplayOffset](const TCHAR* What, const FTextLayout::FLineViewHighlight& Highlight, const FTextRange& Range)
		{
			// In RTL text the start of a range is its right edge
			const FVector2D Start = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Range.BeginIndex), false)));
			const FVector2D End = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, Range.EndIndex), true)));
			TestTrue(FString::Printf(TEXT("%s runs right to left"), What), End.X < Start.X);
			TestEqual(FString::Printf(TEXT("%s starts at the left edge of the shifted text"), What), static_cast<double>(Highlight.Offset.X + DisplayOffset), End.X, static_cast<double>(Tolerance));
			TestEqual(FString::Printf(TEXT("%s has the width of the shifted text"), What), static_cast<double>(Highlight.Width), Start.X - End.X, static_cast<double>(Tolerance));
		};
		TestHighlightCovers(TEXT("An RTL word highlight"), Highlights[0], SecondWordRange);
		TestHighlightCovers(TEXT("An RTL highlight across stretched whitespace"), Highlights[1], SpanRange);
	});
#endif

	It("PaintsRunRendererHighlightsWithoutGaps", [this]()
	{
		// The long word does not fit on the first line, so the spaces of the first line are stretched a lot
		LayoutParagraphs(*TextLayout, { TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph.") }, ETextJustify::Justify);

		// Highlight the most stretched space of the first line together with the words on either side of it
		int32 StretchedBlockIndex = INDEX_NONE;
		{
			const FLineView& LineView = TextLayout->GetLineViews()[0];
			float MaxExpansion = 0.0f;
			for (int32 BlockIndex = 1; BlockIndex + 1 < LineView.Blocks.Num(); ++BlockIndex)
			{
				if (GetExpansion(LineView, BlockIndex) > MaxExpansion)
				{
					MaxExpansion = GetExpansion(LineView, BlockIndex);
					StretchedBlockIndex = BlockIndex;
				}
			}
			if (!TestTrue(TEXT("The first line has a space stretched by more than the tolerance"), StretchedBlockIndex != INDEX_NONE && MaxExpansion > 2.0f * Tolerance))
			{
				return;
			}
		}
		const FTextRange HighlightRange(TextLayout->GetLineViews()[0].Blocks[StretchedBlockIndex - 1]->GetTextRange().BeginIndex, TextLayout->GetLineViews()[0].Blocks[StretchedBlockIndex + 1]->GetTextRange().EndIndex);
		TextLayout->SetRunRenderers({ FTextRunRenderer(0, HighlightRange, FSlateTextHighlightRunRenderer::Create()) });
		TextLayout->UpdateIfNeeded();

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		TestFalse(TEXT("The first line is still stretched with a run renderer"), LineView.BlockJustificationExpansions.IsEmpty());

		const FVector2f PaintSize(WrapWidth, 400.0f);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform());
		TextLayout->OnPaint(PaintArgs, Geometry, Geometry.GetLayoutBoundingRect(), ElementList, 0, FWidgetStyle(), true);

		TArray<TPair<float, float>> Boxes;
		for (const FSlateBoxElement& Box : ElementList.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			const FVector2f Position = FVector2f(Box.GetPosition());
			const FVector2f Size = FVector2f(Box.GetLocalSize());
			Boxes.Emplace(Position.X, Position.X + Size.X);
		}
		Boxes.Sort([](const TPair<float, float>& A, const TPair<float, float>& B) { return A.Key < B.Key; });
		// Left lays the highlighted words and space out as one block, so a brush with rounded corners is drawn once
		if (!TestEqual(TEXT("One highlight box for the words and the stretched space, as Left draws"), Boxes.Num(), 1))
		{
			return;
		}

		const FVector2D Start = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, HighlightRange.BeginIndex), false)));
		const FVector2D End = FVector2D(FVector2f(TextLayout->GetLocationAt(FTextLocation(0, HighlightRange.EndIndex), false)));
		TestEqual(TEXT("The highlight starts at the first word"), static_cast<double>(Boxes[0].Key), Start.X, static_cast<double>(Tolerance));
		TestEqual(TEXT("The highlight ends at the last word"), static_cast<double>(Boxes.Last().Value), End.X, static_cast<double>(Tolerance));
	});

	It("DrawsAHighlightOnceForTheBlocksThatLeftLaysOutAsOne", [this]()
	{
		// Justify splits a highlighted range into the word and space blocks that Left lays out as one block.
		// A brush with rounded corners drawn once per block would show its corners inside the highlight.
		const FTextRange HighlightRange(4, 15); // "quick brown"
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		LayoutParagraphs(*ReferenceLayout, { ParagraphText }, ETextJustify::Left);
		for (FTestTextLayout* Layout : { TextLayout.Get(), ReferenceLayout.Get() })
		{
			Layout->SetRunRenderers({ FTextRunRenderer(0, HighlightRange, FSlateTextHighlightRunRenderer::Create()) });
			Layout->UpdateIfNeeded();
		}
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestFalse(TEXT("The first line is stretched"), LineView.BlockJustificationExpansions.IsEmpty())
			|| !TestTrue(TEXT("The first line holds the highlight"), LineView.Range.Contains(HighlightRange.EndIndex)))
		{
			return;
		}

		const double Start = TextLayout->GetLocationAt(FTextLocation(0, HighlightRange.BeginIndex), false).X;
		const double End = TextLayout->GetLocationAt(FTextLocation(0, HighlightRange.EndIndex), false).X;
		const TArray<TPair<double, double>> ReferenceBoxes = PaintBoxes(*ReferenceLayout);
		const TArray<TPair<double, double>> Boxes = PaintBoxes(*TextLayout);
		TestEqual(TEXT("Left draws one highlight box"), ReferenceBoxes.Num(), 1);
		if (TestEqual(TEXT("Justify draws as many highlight boxes as Left"), Boxes.Num(), ReferenceBoxes.Num()))
		{
			TestEqual(TEXT("The highlight starts at the caret before it"), Boxes[0].Key, Start, static_cast<double>(Tolerance));
			TestEqual(TEXT("The highlight ends at the caret after it"), Boxes[0].Value, End, static_cast<double>(Tolerance));
		}

		// With the first word culled, as in a scrolled text box, the stretched space after it draws the whole highlight
		const double FirstWordEnd = TextLayout->GetLocationAt(FTextLocation(0, 9), false).X;
		const TArray<TPair<double, double>> CulledBoxes = PaintBoxes(*TextLayout, 1.0f, FSlateRect(static_cast<float>(FirstWordEnd) + 1.0f, 0.0f, 2000.0f, 2000.0f));
		if (TestEqual(TEXT("First word culled: one highlight box"), CulledBoxes.Num(), 1))
		{
			TestEqual(TEXT("First word culled: the highlight starts at the caret before it"), CulledBoxes[0].Key, Start, static_cast<double>(Tolerance));
			TestEqual(TEXT("First word culled: the highlight ends at the caret after it"), CulledBoxes[0].Value, End, static_cast<double>(Tolerance));
		}
	});

	It("FindsTheBlockThatDrawsTheHighlightOfALongLineInLinearTime", [this]()
	{
		// A highlight across a long justified line spans thousands of word and space blocks.
		// Each painted block must find the one that draws the box without rescanning the blocks before it.
		const FTextBlockStyle TextStyle = MakeTextStyle();
		const TSharedRef<FString> Text = MakeShared<FString>();
		for (int32 WordIndex = 0; WordIndex < 2000; ++WordIndex)
		{
			Text->Append(TEXT("ab "));
		}
		const TSharedRef<int32> NumRendererLookups = MakeShared<int32>(0);
		auto LayoutText = [this, &Text, &TextStyle, &NumRendererLookups](const ETextJustify::Type Justification, const float InWrapWidth)
		{
			TArray<FTextLayout::FNewLineData> Lines;
			Lines.Emplace(Text, TArray<TSharedRef<IRun>>{ FCountingTextRun::Create(Text, TextStyle, NumRendererLookups) });
			LayoutLines(*TextLayout, MoveTemp(Lines), Justification, 1.0f, InWrapWidth);
		};
		LayoutText(ETextJustify::Left, 0.0f);
		LayoutText(ETextJustify::Justify, TextLayout->GetSize().X * 0.9f);
		TextLayout->SetRunRenderers({ FTextRunRenderer(0, FTextRange(0, Text->Len()), FSlateTextHighlightRunRenderer::Create()) });
		TextLayout->UpdateIfNeeded();

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 NumBlocks = LineView.Blocks.Num();
		if (!TestFalse(TEXT("The first line is stretched"), LineView.BlockJustificationExpansions.IsEmpty())
			|| !TestTrue(TEXT("The first line has thousands of blocks"), NumBlocks >= 3000))
		{
			return;
		}

		// Some lookups are made for every painted block, whatever the grouping does
		const int32 MaxLookupsPerBlock = 10;
		const float LineRight = LineView.Size.X;
		const float LineMiddle = LineView.Size.Y * 0.5f;
		for (const bool bCullsTheFirstHalf : { false, true })
		{
			const TCHAR* What = bCullsTheFirstHalf ? TEXT("First half culled") : TEXT("Whole line");
			*NumRendererLookups = 0;
			const double StartTime = FPlatformTime::Seconds();
			const TArray<TPair<double, double>> Boxes = PaintBoxes(*TextLayout, 1.0f, FSlateRect(bCullsTheFirstHalf ? LineRight * 0.5f : 0.0f, 0.0f, LineRight + 1.0f, LineMiddle));
			AddInfo(FString::Printf(TEXT("%s: %d blocks painted in %.1f ms with %d renderer lookups"), What, NumBlocks, (FPlatformTime::Seconds() - StartTime) * 1000.0, *NumRendererLookups));
			TestTrue(FString::Printf(TEXT("%s: at most %d renderer lookups per block"), What, MaxLookupsPerBlock), *NumRendererLookups <= MaxLookupsPerBlock * NumBlocks);
			if (TestEqual(FString::Printf(TEXT("%s: one highlight box"), What), Boxes.Num(), 1))
			{
				TestEqual(FString::Printf(TEXT("%s: the highlight starts at the start of the line"), What), Boxes[0].Key, 0.0, static_cast<double>(Tolerance));
				TestTrue(FString::Printf(TEXT("%s: the highlight reaches the end of the line"), What), Boxes[0].Value >= LineRight - Tolerance);
			}
		}
	});

	It("ShiftsInlineRunsWithoutStretchingThem", [this]()
	{
		static const FTextBlockStyle RegularStyle = MakeTextStyle(12);
		static const FTextBlockStyle LargeStyle = MakeTextStyle(16);
		static FSlateBrush ImageBrush;
		ImageBrush.ImageSize = FVector2f(16.0f, 16.0f);

		const FString FirstRunText = TEXT("Alpha ");
		const FString SecondRunText = TEXT("beta ");
		const FString ThirdRunText = TEXT(" gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau.");
		const int32 ImageIndex = FirstRunText.Len() + SecondRunText.Len();

		TSharedPtr<IRun> ImageRun;
		auto MakeRichLine = [&FirstRunText, &SecondRunText, &ThirdRunText, ImageIndex, &ImageRun]() -> FTextLayout::FNewLineData
		{
			TSharedRef<FString> Text = MakeShared<FString>(FirstRunText + SecondRunText + TEXT("\u00A0") + ThirdRunText);
			TArray<TSharedRef<IRun>> Runs;
			Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, RegularStyle, FTextRange(0, FirstRunText.Len())));
			Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, LargeStyle, FTextRange(FirstRunText.Len(), ImageIndex)));
			ImageRun = FSlateImageRun::Create(FRunInfo(), Text, &ImageBrush, TAttribute<int16>(int16(0)), FTextRange(ImageIndex, ImageIndex + 1));
			Runs.Add(ImageRun.ToSharedRef());
			Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, RegularStyle, FTextRange(ImageIndex + 1, Text->Len())));
			return FTextLayout::FNewLineData(Text, MoveTemp(Runs));
		};

		TArray<FTextLayout::FNewLineData> ReferenceLines;
		ReferenceLines.Add(MakeRichLine());
		LayoutLines(*ReferenceLayout, MoveTemp(ReferenceLines), ETextJustify::Left);
		const TSharedPtr<IRun> ReferenceImageRun = ImageRun;

		TArray<FTextLayout::FNewLineData> Lines;
		Lines.Add(MakeRichLine());
		LayoutLines(*TextLayout, MoveTemp(Lines), ETextJustify::Justify);

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const FLineView& ReferenceLineView = ReferenceLayout->GetLineViews()[0];
		if (!TestTrue(TEXT("The image is on the first line"), LineView.Range.Contains(ImageIndex) && ReferenceLineView.Range.Contains(ImageIndex))
			|| !TestFalse(TEXT("The first line must be stretched"), LineView.BlockJustificationExpansions.IsEmpty()))
		{
			return;
		}

		const int32 ImageBlockIndex = LineView.Blocks.IndexOfByPredicate([&ImageRun](const TSharedRef<ILayoutBlock>& Block) { return &Block->GetRun().Get() == ImageRun.Get(); });
		const int32 ReferenceImageBlockIndex = ReferenceLineView.Blocks.IndexOfByPredicate([&ReferenceImageRun](const TSharedRef<ILayoutBlock>& Block) { return &Block->GetRun().Get() == ReferenceImageRun.Get(); });
		if (!TestTrue(TEXT("The image has a block"), ImageBlockIndex != INDEX_NONE && ReferenceImageBlockIndex != INDEX_NONE))
		{
			return;
		}

		const TSharedRef<ILayoutBlock>& ImageBlock = LineView.Blocks[ImageBlockIndex];
		const TSharedRef<ILayoutBlock>& ReferenceImageBlock = ReferenceLineView.Blocks[ReferenceImageBlockIndex];
		TestEqual(TEXT("The image is not stretched"), GetExpansion(LineView, ImageBlockIndex), 0.0f);
		TestEqual(TEXT("The image keeps its size"), ImageBlock->GetBlockSize().X, ImageBrush.ImageSize.X);
		TestEqual(TEXT("The image keeps its size, as in Left"), ImageBlock->GetBlockSize().X, ReferenceImageBlock->GetBlockSize().X);
		TestTrue(TEXT("The image is shifted by the stretched whitespace before it"), ImageBlock->GetLocation().X > ReferenceImageBlock->GetLocation().X + Tolerance);

		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
		TestEqual(TEXT("The rich line ink spans the wrapping width"), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);
		TestBlocksAreContiguous(TEXT("Rich line"), LineView, 2.0f * Tolerance);

		bool bStretchesLargeRun = false;
		for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
		{
			const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[BlockIndex];
			if (GetExpansion(LineView, BlockIndex) > 0.0f)
			{
				TestTrue(FString::Printf(TEXT("Only whitespace block %d is stretched"), BlockIndex), IsWhitespaceBlock(*TextLayout, LineView, Block));
				bStretchesLargeRun |= Block->GetTextRange().BeginIndex >= FirstRunText.Len() && Block->GetTextRange().EndIndex <= ImageIndex;
			}
		}
		TestTrue(TEXT("Whitespace of the second text style is stretched too"), bStretchesLargeRun);
	});

#if UE_ENABLE_ICU
	It("IgnoresZeroWidthFormatCharacters", [this]()
	{
		// Arabic words separated by a space followed or preceded by a ZWSP:
		// the line breaker can then leave a ZWSP after the last space of a line,
		// which must not turn that trailing space into stretched whitespace
		const FString Word = TEXT("\u0643\u0644\u0645\u0629");
		const FString SpaceThenZeroWidthSpace = FString(TEXT(" ")).AppendChar(ZeroWidthSpace);
		const FString ZeroWidthSpaceThenSpace = FString().AppendChar(ZeroWidthSpace).AppendChar(TEXT(' '));
		for (const FString& Separator : { SpaceThenZeroWidthSpace, ZeroWidthSpaceThenSpace })
		{
			FString Paragraph;
			for (int32 WordIndex = 0; WordIndex < 30; ++WordIndex)
			{
				Paragraph += (WordIndex > 0) ? Separator + Word : Word;
			}

			TextLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
			LayoutParagraphs(*TextLayout, { Paragraph }, ETextJustify::Justify);
			const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
			const FString What = (Separator[0] == ZeroWidthSpace) ? TEXT("ZWSP before space") : TEXT("ZWSP after space");
			if (!TestTrue(FString::Printf(TEXT("%s: the paragraph must wrap onto at least two lines"), *What), LineViews.Num() >= 2))
			{
				continue;
			}

			for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num() - 1; ++LineViewIndex)
			{
				const FLineView& LineView = LineViews[LineViewIndex];
				TestFalse(FString::Printf(TEXT("%s: line %d must be stretched"), *What, LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
				const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
				TestEqual(FString::Printf(TEXT("%s: line %d ink spans the wrapping width"), *What, LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);

				for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
				{
					if (GetExpansion(LineView, BlockIndex) > 0.0f)
					{
						const FTextRange BlockRange = LineView.Blocks[BlockIndex]->GetTextRange();
						TestTrue(FString::Printf(TEXT("%s: line %d: stretched block %d is followed by a word on the line"), *What, LineViewIndex, BlockIndex), Paragraph.Mid(BlockRange.EndIndex, LineView.Range.EndIndex - BlockRange.EndIndex).Contains(Word));
						TestEqual(FString::Printf(TEXT("%s: line %d: block %d stretches only its space"), *What, LineViewIndex, BlockIndex), CountWhitespace(Paragraph, BlockRange), 1);
					}
				}
			}
		}
	});
#endif

	It("KeepsItsWidthWhenEdited", [this]()
	{
		// Editing relayouts a single line model, which must report the same width as a full layout of the same text
		const FString SecondParagraph = TEXT("A second paragraph that is long enough to wrap onto more than one line of the layout.");
		LayoutParagraphs(*TextLayout, { ParagraphText, SecondParagraph }, ETextJustify::Justify);
		const double WidthBeforeEdit = TextLayout->GetSize().X;
		TestFalse(TEXT("The first line is stretched"), TextLayout->GetLineViews()[0].BlockJustificationExpansions.IsEmpty());

		auto TestMatchesFullLayout = [this](const TCHAR* What)
		{
			const TArray<FTextLayout::FLineModel>& LineModels = TextLayout->GetLineModels();
			LayoutParagraphs(*ReferenceLayout, { *LineModels[0].Text, *LineModels[1].Text }, ETextJustify::Justify);
			TestEqual(FString::Printf(TEXT("%s: same width as a full layout"), What), static_cast<double>(TextLayout->GetSize().X), static_cast<double>(ReferenceLayout->GetSize().X), static_cast<double>(UE_KINDA_SMALL_NUMBER));
			// A line whose content already fills the wrap width has nothing to stretch,
			// so look at every line of the edited paragraph
			const bool bAnyLineIsStretched = TextLayout->GetLineViews().ContainsByPredicate([](const FTextLayout::FLineView& LineView)
			{
				return LineView.ModelIndex == 0 && !LineView.BlockJustificationExpansions.IsEmpty();
			});
			TestTrue(FString::Printf(TEXT("%s: the edited paragraph is still stretched"), What), bAnyLineIsStretched);
		};

		for (int32 Keystroke = 0; Keystroke < 3; ++Keystroke)
		{
			// A keystroke on the last (unstretched) line of the first paragraph, and one on its first (stretched) line
			const int32 LastIndex = TextLayout->GetLineModels()[0].Text->Len() - 1;
			const TCHAR LastChar = (*TextLayout->GetLineModels()[0].Text)[LastIndex];
			TextLayout->RemoveAt(FTextLocation(0, LastIndex), 1);
			TextLayout->UpdateIfNeeded();
			TestMatchesFullLayout(TEXT("After deleting a character"));
			TextLayout->InsertAt(FTextLocation(0, LastIndex), LastChar);
			TextLayout->UpdateIfNeeded();
			TestEqual(FString::Printf(TEXT("Keystroke %d: the width is unchanged after retyping the character"), Keystroke), static_cast<double>(TextLayout->GetSize().X), WidthBeforeEdit, static_cast<double>(UE_KINDA_SMALL_NUMBER));

			TextLayout->InsertAt(FTextLocation(0, 1), TEXT('x'));
			TextLayout->UpdateIfNeeded();
			TestMatchesFullLayout(TEXT("After typing on a stretched line"));
			TextLayout->RemoveAt(FTextLocation(0, 1), 1);
			TextLayout->UpdateIfNeeded();
			TestEqual(FString::Printf(TEXT("Keystroke %d: the width is unchanged after deleting the typed character"), Keystroke), static_cast<double>(TextLayout->GetSize().X), WidthBeforeEdit, static_cast<double>(UE_KINDA_SMALL_NUMBER));
		}
	});

	It("LeavesOtherJustificationsUnchanged", [this]()
	{
		for (const ETextJustify::Type Justification : { ETextJustify::Left, ETextJustify::Center, ETextJustify::Right, ETextJustify::InvariantLeft, ETextJustify::InvariantRight })
		{
			LayoutParagraphs(*ReferenceLayout, { ParagraphText }, Justification);

			// Lay out as Justify first, then switch: the layout must end up identical to one that was never justified
			LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
			TestFalse(TEXT("Justify stretches the first line before it is left"), TextLayout->GetLineViews()[0].BlockJustificationExpansions.IsEmpty());
			TextLayout->SetJustification(Justification);
			TestTrue(FString::Printf(TEXT("Leaving Justify (to %d) dirties the layout"), static_cast<int32>(Justification)), TextLayout->IsLayoutDirty());
			TextLayout->UpdateIfNeeded();

			const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
			const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
			if (!TestEqual(TEXT("Same number of lines"), LineViews.Num(), ReferenceLineViews.Num()))
			{
				continue;
			}
			for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
			{
				const FLineView& LineView = LineViews[LineViewIndex];
				const FLineView& ReferenceLineView = ReferenceLineViews[LineViewIndex];
				TestTrue(TEXT("Lines of other justifications are never stretched"), LineView.BlockJustificationExpansions.IsEmpty() && ReferenceLineView.BlockJustificationExpansions.IsEmpty());
				TestEqual(TEXT("A single-run line is a single block"), ReferenceLineView.Blocks.Num(), 1);
				if (TestEqual(TEXT("Same number of blocks"), LineView.Blocks.Num(), ReferenceLineView.Blocks.Num()))
				{
					for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
					{
						TestTrue(FString::Printf(TEXT("Line %d: block %d has the same location"), LineViewIndex, BlockIndex), LineView.Blocks[BlockIndex]->GetLocation() == ReferenceLineView.Blocks[BlockIndex]->GetLocation());
						TestTrue(FString::Printf(TEXT("Line %d: block %d has the same size"), LineViewIndex, BlockIndex), LineView.Blocks[BlockIndex]->GetBlockSize() == ReferenceLineView.Blocks[BlockIndex]->GetBlockSize());
						TestEqual(FString::Printf(TEXT("Line %d: block %d display width is its size"), LineViewIndex, BlockIndex), LineView.GetBlockDisplayWidth(BlockIndex), LineView.Blocks[BlockIndex]->GetBlockSize().X);
					}
				}
				TestEqual(TEXT("Same line width"), LineView.Size.X, ReferenceLineView.Size.X);
				TestEqual(TEXT("Same draw width"), LineView.DrawWidth, ReferenceLineView.Size.X);
				TestEqual(TEXT("Same justification width"), LineView.JustificationWidth, ReferenceLineView.JustificationWidth);
				TestEqual(TEXT("Same display offset"), TextLayout->GetLineViewHorizontalDisplayOffset(LineView), ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLineView));
			}
			TestTrue(TEXT("Same layout size"), FVector2f(TextLayout->GetSize()) == FVector2f(ReferenceLayout->GetSize()));
		}

		// Switching between modes applied at render time must not relayout
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Left);
		TextLayout->SetJustification(ETextJustify::Center);
		TestFalse(TEXT("Left to Center does not dirty the layout"), TextLayout->IsLayoutDirty());
		TextLayout->SetJustification(ETextJustify::Justify);
		TestTrue(TEXT("Center to Justify dirties the layout"), TextLayout->IsLayoutDirty());
	});

	It("HighlightsFollowTheStretchedWhitespace", [this]()
	{
		TestHighlightsFollowExpansions(ParagraphText, ETextFlowDirection::LeftToRight);
	});

#if UE_ENABLE_ICU
	It("HighlightsFollowTheStretchedRightToLeftWhitespace", [this]()
	{
		TestHighlightsFollowExpansions(HebrewParagraphText, ETextFlowDirection::RightToLeft);
	});
#endif

	It("HitTestsAndHighlightsTheStretchedGlyphsAtDPIScale", [this]()
	{
		const float Scale = 2.0f;
		TestHitTestRoundTrip(ParagraphText, ETextFlowDirection::LeftToRight, Scale);
		TestHighlightsFollowExpansions(ParagraphText, ETextFlowDirection::LeftToRight, Scale);

		TextLayout->SetLineHighlights({});
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify, Scale);
		LayoutParagraphs(*ReferenceLayout, { ParagraphText }, ETextJustify::Left, Scale);
		TestClusterShares(TEXT("Stretched line at scale 2"), 0, &GetInterWordShares);

		// Run renderer highlight boxes, painted at the layout's scale
		const FTextRange HighlightRange(4, 15); // "quick brown"
		TextLayout->SetRunRenderers({ FTextRunRenderer(0, HighlightRange, FSlateTextHighlightRunRenderer::Create()) });
		TextLayout->UpdateIfNeeded();
		const TArray<TPair<double, double>> Boxes = PaintBoxes(*TextLayout, Scale);
		if (!TestEqual(TEXT("Scale 2: one highlight box for the words and the stretched space, as Left draws"), Boxes.Num(), 1))
		{
			return;
		}
		TestEqual(TEXT("Scale 2: the highlight starts at the caret before it"), Boxes[0].Key, static_cast<double>(TextLayout->GetLocationAt(FTextLocation(0, HighlightRange.BeginIndex), false).X), static_cast<double>(PreciseTolerance));
		TestEqual(TEXT("Scale 2: the highlight ends at the caret after it"), Boxes.Last().Value, static_cast<double>(TextLayout->GetLocationAt(FTextLocation(0, HighlightRange.EndIndex), false).X), static_cast<double>(PreciseTolerance));
	});

	It("StretchesOnlySpacesInLatinText", [this]()
	{
		TestStretchedLinesSpanWrapWidth(TEXT("Latin"), ParagraphText);
		LayoutParagraphs(*ReferenceLayout, { ParagraphText }, ETextJustify::Left);

		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
			{
				if (GetExpansion(LineView, BlockIndex) > 0.0f)
				{
					TestTrue(FString::Printf(TEXT("Line %d: only whitespace is stretched"), LineViewIndex), IsWhitespaceBlock(*TextLayout, LineView, LineView.Blocks[BlockIndex]));
				}
			}
			TestClusterShares(FString::Printf(TEXT("Latin line %d"), LineViewIndex), LineViewIndex, &GetInterWordShares);
		}
	});

#if UE_ENABLE_ICU
	It("LeavesTextWithoutWordSeparatorsUnstretched", [this]()
	{
		// Japanese without spaces has no opportunity, so its lines are laid out like Left's.
		// The wrapped paragraph after it shows that the layout does stretch
		LayoutParagraphs(*TextLayout, { CJKParagraphText, ParagraphText }, ETextJustify::Justify);
		LayoutParagraphs(*ReferenceLayout, { CJKParagraphText, ParagraphText }, ETextJustify::Left);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
		if (!TestEqual(TEXT("Same number of lines as Left"), LineViews.Num(), ReferenceLineViews.Num()))
		{
			return;
		}

		int32 NumJapaneseLines = 0;
		bool bStretchesSecondParagraph = false;
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			const FLineView& ReferenceLineView = ReferenceLineViews[LineViewIndex];
			if (LineView.ModelIndex != 0)
			{
				bStretchesSecondParagraph |= !LineView.BlockJustificationExpansions.IsEmpty();
				continue;
			}

			++NumJapaneseLines;
			TestTrue(FString::Printf(TEXT("Line %d is not stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			TestEqual(FString::Printf(TEXT("Line %d has Left's width"), LineViewIndex), LineView.Size.X, ReferenceLineView.Size.X, UE_KINDA_SMALL_NUMBER);
			TestEqual(FString::Printf(TEXT("Line %d has Left's display offset"), LineViewIndex), TextLayout->GetLineViewHorizontalDisplayOffset(LineView), ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLineView), UE_KINDA_SMALL_NUMBER);
			for (int32 TextIndex = LineView.Range.BeginIndex; TextIndex <= LineView.Range.EndIndex; ++TextIndex)
			{
				const FTextLocation Location(0, TextIndex);
				TestEqual(FString::Printf(TEXT("Line %d: the caret at %d is where Left puts it"), LineViewIndex, TextIndex), static_cast<double>(TextLayout->GetLocationAt(Location, false).X), static_cast<double>(ReferenceLayout->GetLocationAt(Location, false).X), static_cast<double>(Tolerance));
			}
		}
		TestTrue(TEXT("The Japanese paragraph wraps onto at least two lines"), NumJapaneseLines >= 2);
		TestTrue(TEXT("The wrapped paragraph after it is stretched"), bStretchesSecondParagraph);
	});
#endif

	It("TreatsIdeographicSpacesAsWordSeparators", [this]()
	{
		// An ideographic space between two Latin words is a word separator like any other
		FString LatinText = ParagraphText;
		const int32 IdeographicSpaceIndex = LatinText.Find(TEXT(" "));
		LatinText[IdeographicSpaceIndex] = TCHAR(0x3000);
		TestStretchedLinesSpanWrapWidth(TEXT("Latin with U+3000"), LatinText);
		const FLineView& LatinLineView = TextLayout->GetLineViews()[0];
		const int32 SeparatorBlockIndex = FindBlockIndex(LatinLineView, IdeographicSpaceIndex);
		TestTrue(TEXT("The ideographic space is in a stretched block"), SeparatorBlockIndex != INDEX_NONE && GetExpansion(LatinLineView, SeparatorBlockIndex) > PreciseTolerance);

		// Japanese is stretched at its ideographic spaces only
		TestStretchedLinesSpanWrapWidth(TEXT("U+3000"), IdeographicSpaceParagraphText);
		LayoutParagraphs(*ReferenceLayout, { IdeographicSpaceParagraphText }, ETextJustify::Left);
		auto GetIdeographicSpaceShares = [](const TCHAR ClusterStart)
		{
			return ClusterStart == TCHAR(0x3000) ? 1 : 0;
		};
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < TextLayout->GetLineViews().Num(); ++LineViewIndex)
		{
			TestClusterShares(FString::Printf(TEXT("U+3000 line %d"), LineViewIndex), LineViewIndex, GetIdeographicSpaceShares);
		}
	});

	It("KeepsNoBreakSpacesRigid", [this]()
	{
		// U+00A0 glues words together, so it is never a word separator
		const FString NoBreakText = TEXT("It costs 10\u00A0EUR for 20\u00A0km and 30\u00A0kg of luggage on the long road home with friends and family.");
		TestStretchedLinesSpanWrapWidth(TEXT("NBSP"), NoBreakText);
		LayoutParagraphs(*ReferenceLayout, { NoBreakText }, ETextJustify::Left);
		bool bHasNoBreakSpace = false;
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < TextLayout->GetLineViews().Num(); ++LineViewIndex)
		{
			const FTextRange& Range = TextLayout->GetLineViews()[LineViewIndex].Range;
			bHasNoBreakSpace |= NoBreakText.Mid(Range.BeginIndex, Range.Len()).Contains(TEXT("\u00A0"));
			TestClusterShares(FString::Printf(TEXT("NBSP line %d"), LineViewIndex), LineViewIndex, &GetInterWordShares);
		}
		TestTrue(TEXT("A stretched line holds a no-break space"), bHasNoBreakSpace);
	});

	It("KeepsFixedWidthSpacesRigid", [this]()
	{
		// U+2009 encodes its width, so it is never a word separator
		const FString ThinSpaceText = TEXT("It costs 10\u2009EUR for 20\u2009km and 30\u2009kg of luggage on the long road home with friends and family.");
		auto GetSeparatorShares = [](const TCHAR ClusterStart)
		{
			return (FTextChar::IsWhitespace(ClusterStart) && ClusterStart != TCHAR(0x2009)) ? 1 : 0;
		};
		TestStretchedLinesSpanWrapWidth(TEXT("Thin space"), ThinSpaceText);
		LayoutParagraphs(*ReferenceLayout, { ThinSpaceText }, ETextJustify::Left);
		bool bHasThinSpace = false;
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < TextLayout->GetLineViews().Num(); ++LineViewIndex)
		{
			const FTextRange& Range = TextLayout->GetLineViews()[LineViewIndex].Range;
			bHasThinSpace |= ThinSpaceText.Mid(Range.BeginIndex, GetContentEnd(ThinSpaceText, Range) - Range.BeginIndex).Contains(TEXT("\u2009"));
			TestClusterShares(FString::Printf(TEXT("Thin space line %d"), LineViewIndex), LineViewIndex, GetSeparatorShares);
		}
		TestTrue(TEXT("A stretched line holds a thin space between words"), bHasThinSpace);
	});

	It("KeepsFixedWidthSpacesRigidBesideStretchedSpaces", [this]()
	{
		// A word separator followed by a thin space: the separator takes the line's share,
		// and the thin space keeps its width
		const FString Text = TEXT("The quick \u2009brown fox jumps over the lazy dog while the cat watches from the window and the bird sings.");
		const int32 ThinSpaceIndex = Text.Find(TEXT("\u2009"));
		LayoutParagraphs(*ReferenceLayout, { Text }, ETextJustify::Left);
		auto GetCaretX = [](const FTextLayout& Layout, const int32 TextIndex) { return static_cast<double>(Layout.GetLocationAt(FTextLocation(0, TextIndex), false).X); };
		const double SpaceWidth = GetCaretX(*ReferenceLayout, ThinSpaceIndex) - GetCaretX(*ReferenceLayout, ThinSpaceIndex - 1);
		const double ThinSpaceWidth = GetCaretX(*ReferenceLayout, ThinSpaceIndex + 1) - GetCaretX(*ReferenceLayout, ThinSpaceIndex);

		LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify);
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestTrue(TEXT("The first line is stretched and holds the thin space"), !LineView.BlockJustificationExpansions.IsEmpty() && LineView.Range.Contains(ThinSpaceIndex + 1)))
		{
			return;
		}
		TestEqual(TEXT("The thin space keeps its width"), GetCaretX(*TextLayout, ThinSpaceIndex + 1) - GetCaretX(*TextLayout, ThinSpaceIndex), ThinSpaceWidth, static_cast<double>(PreciseTolerance));
		TestTrue(TEXT("The space before it is stretched"), GetCaretX(*TextLayout, ThinSpaceIndex) - GetCaretX(*TextLayout, ThinSpaceIndex - 1) > SpaceWidth + PreciseTolerance);
		TestBlocksAreContiguous(TEXT("Thin space line"), LineView, PreciseTolerance);
	});

	It("KeepsAFixedWidthSpaceAndItsMarkInOneBlock", [this]()
	{
		// A thin space and the combining mark on it are one cluster,
		// so the word separator after them starts the next block, not the mark
		const FString Text = TEXT("The quick \u2009\u0301 brown fox jumps over the lazy dog while the cat watches from the window and the bird sings.");
		const int32 ThinSpaceIndex = Text.Find(TEXT("\u2009"));
		LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify);
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 BlockIndex = FindBlockIndex(LineView, ThinSpaceIndex);
		if (!TestTrue(TEXT("The first line is stretched and holds the thin space"), !LineView.BlockJustificationExpansions.IsEmpty() && LineView.Range.Contains(ThinSpaceIndex + 3) && BlockIndex != INDEX_NONE))
		{
			return;
		}
		TestEqual(TEXT("The thin space and its mark are one block"), LineView.Blocks[BlockIndex]->GetTextRange(), FTextRange(ThinSpaceIndex, ThinSpaceIndex + 2));
	});

	It("KeepsClustersThatStartWithASpaceOrANumberSignInOneBlock", [this]()
	{
		// A space followed by a combining mark is one grapheme cluster,
		// and so is U+0600 (a prepended format character) with the digit after it
		FString Text;
		for (int32 Repeat = 0; Repeat < 6; ++Repeat)
		{
			Text += TEXT("The mark \u0301is on a space and the sum \u0600\u0661\u0662 is right. ");
		}
		Text += TEXT("End.");
		const TSet<int32> Boundaries = GetGraphemeBoundaries(Text);
		if (Boundaries.Contains(Text.Find(TEXT("\u0301"))) || Boundaries.Contains(Text.Find(TEXT("\u0661"))))
		{
			// Without ICU the character boundary iterator moves by code unit, so there are no clusters to keep whole
			AddInfo(TEXT("The character boundary iterator does not form grapheme clusters (no ICU): nothing to test"));
			return;
		}
		LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();

		// The space is the base its mark is drawn on, so both are content, and so is the number sign with its digit.
		// Each is checked where a space precedes it on its line,
		// which a cluster classified with the whitespace before it would join
		struct FClusterBlock
		{
			const FLineView* LineView = nullptr;
			int32 BlockIndex = INDEX_NONE;
			int32 ClusterIndex = INDEX_NONE;
		};
		auto FindClusterBlock = [&Text, &LineViews](const TCHAR* Cluster) -> FClusterBlock
		{
			for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
			{
				const FLineView& LineView = LineViews[LineViewIndex];
				const int32 SpaceIndex = Text.Find(Cluster, ESearchCase::CaseSensitive, ESearchDir::FromStart, LineView.Range.BeginIndex + 1);
				const int32 BlockIndex = FindBlockIndex(LineView, SpaceIndex + 1);
				if (SpaceIndex != INDEX_NONE && SpaceIndex + FCString::Strlen(Cluster) <= LineView.Range.EndIndex && BlockIndex != INDEX_NONE)
				{
					return FClusterBlock{ &LineView, BlockIndex, SpaceIndex + 1 };
				}
			}
			return FClusterBlock();
		};
		const FClusterBlock Mark = FindClusterBlock(TEXT(" \u0301"));
		const FClusterBlock NumberSign = FindClusterBlock(TEXT(" \u0600\u0661"));
		if (TestNotNull(TEXT("A stretched line holds a space with its mark"), Mark.LineView)
			&& TestNotNull(TEXT("A stretched line holds a number sign with its digit"), NumberSign.LineView))
		{
			const TSharedRef<ILayoutBlock>& MarkBlock = Mark.LineView->Blocks[Mark.BlockIndex];
			TestTrue(TEXT("The space and its mark are one block"), MarkBlock->GetTextRange().Contains(Mark.ClusterIndex - 1));
			TestEqual(TEXT("The block of the space and its mark is content, so it is not stretched"), GetExpansion(*Mark.LineView, Mark.BlockIndex), 0.0f);
			TestFalse(TEXT("The space and its mark are drawn with the word around them"), IsWhitespaceBlock(*TextLayout, *Mark.LineView, MarkBlock));
			const TSharedRef<ILayoutBlock>& NumberSignBlock = NumberSign.LineView->Blocks[NumberSign.BlockIndex];
			TestTrue(TEXT("The number sign and its digit are one block, so it is content like the digit"), NumberSignBlock->GetTextRange().Contains(NumberSign.ClusterIndex + 1));
			TestEqual(TEXT("The block of the number sign and its digit is not stretched"), GetExpansion(*NumberSign.LineView, NumberSign.BlockIndex), 0.0f);
		}

		for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
		{
			for (const TSharedRef<ILayoutBlock>& Block : LineViews[LineViewIndex].Blocks)
			{
				// The line breaker may break between a space and its mark (it treats such a mark as a letter),
				// which is not a block split
				const int32 BlockBegin = Block->GetTextRange().BeginIndex;
				if (BlockBegin != LineViews[LineViewIndex].Range.BeginIndex && !Boundaries.Contains(BlockBegin))
				{
					AddError(FString::Printf(TEXT("Line %d: a block starts inside the cluster at %d"), LineViewIndex, BlockBegin));
				}
			}
		}
	});

	It("PlacesCaretsAndHighlightsOnZeroWidthWhitespaceBlocks", [this]()
	{
		// A renderer that ends after a space puts the zero width space that follows it in a block of its own.
		// That zero-width block takes no share of the stretch, but the stretched space before it pushes it right
		const FString Text = TEXT("Read this \u200Bwonderful book about the family and friends who came along to the party last night.");
		const int32 ZeroWidthSpaceIndex = Text.Find(TEXT("\u200B"));
		LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify);
		TextLayout->SetRunRenderers({ FTextRunRenderer(0, FTextRange(0, ZeroWidthSpaceIndex), FSlateTextHighlightRunRenderer::Create()) });
		TextLayout->UpdateIfNeeded();

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 BlockIndex = FindBlockIndex(LineView, ZeroWidthSpaceIndex);
		if (!TestTrue(TEXT("The zero width space is a zero-width block of its own, after a stretched space block"), BlockIndex > 0
				&& LineView.Blocks[BlockIndex]->GetTextRange() == FTextRange(ZeroWidthSpaceIndex, ZeroWidthSpaceIndex + 1) && LineView.Blocks[BlockIndex]->GetBlockSize().X == 0.0f
				&& LineView.Blocks[BlockIndex - 1]->GetTextRange() == FTextRange(ZeroWidthSpaceIndex - 1, ZeroWidthSpaceIndex) && GetExpansion(LineView, BlockIndex - 1) > PreciseTolerance))
		{
			return;
		}
		TestEqual(TEXT("The zero width space is not stretched"), GetExpansion(LineView, BlockIndex), 0.0f);
		TestBlocksAreContiguous(TEXT("Zero-width block line"), LineView, PreciseTolerance);

		const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		const double SpaceLeft = DisplayOffset + LineView.Blocks[BlockIndex - 1]->GetLocation().X;
		const double BlockLeft = DisplayOffset + LineView.Blocks[BlockIndex]->GetLocation().X;
		TestEqual(TEXT("The zero width space starts where the stretched space before it ends"), BlockLeft, SpaceLeft + LineView.GetBlockDisplayWidth(BlockIndex - 1), static_cast<double>(PreciseTolerance));
		TestEqual(TEXT("The caret before the zero width space is at its block's left"), static_cast<double>(TextLayout->GetLocationAt(FTextLocation(0, ZeroWidthSpaceIndex), false).X), BlockLeft, static_cast<double>(PreciseTolerance));
		TestEqual(TEXT("The caret after the zero width space is at the same place"), static_cast<double>(TextLayout->GetLocationAt(FTextLocation(0, ZeroWidthSpaceIndex + 1), false).X), BlockLeft, static_cast<double>(PreciseTolerance));

		TSharedRef<FNullLineHighlighter> Highlighter = MakeShared<FNullLineHighlighter>();
		TextLayout->SetLineHighlights({ FTextLineHighlight(0, FTextRange(ZeroWidthSpaceIndex, ZeroWidthSpaceIndex + 2), 1, Highlighter) });
		TextLayout->UpdateIfNeeded();
		const FLineView& HighlightedLineView = TextLayout->GetLineViews()[0];
		if (TestEqual(TEXT("The zero width space and the next character have one highlight"), HighlightedLineView.OverlayHighlights.Num(), 1))
		{
			const double End = static_cast<double>(TextLayout->GetLocationAt(FTextLocation(0, ZeroWidthSpaceIndex + 2), false).X);
			TestEqual(TEXT("The highlight starts at the zero width space"), static_cast<double>(HighlightedLineView.OverlayHighlights[0].Offset.X) + DisplayOffset, BlockLeft, static_cast<double>(PreciseTolerance));
			TestEqual(TEXT("The highlight ends at the caret after the next character"), static_cast<double>(HighlightedLineView.OverlayHighlights[0].Offset.X + HighlightedLineView.OverlayHighlights[0].Width) + DisplayOffset, End, static_cast<double>(PreciseTolerance));
		}
	});

	It("LeavesFormatCharactersAtLineEndsUnstretched", [this]()
	{
		// Words separated by a space and a soft hyphen or zero width space:
		// a line can end with the format character after its last space.
		// It stays with that trailing space, so it is neither content nor an opportunity of its own
		for (const TCHAR FormatChar : { SoftHyphen, ZeroWidthSpace })
		{
			const FString What = (FormatChar == SoftHyphen) ? TEXT("Soft hyphen") : TEXT("ZWSP");
			FString JoinedText;
			for (const TCHAR* Word : { TEXT("Extraordinarily"), TEXT("and"), TEXT("uncharacteristic"), TEXT("of"), TEXT("notwithstanding"), TEXT("the"), TEXT("incomprehensible"), TEXT("or"), TEXT("overwhelmingly"), TEXT("so"), TEXT("misunderstanding"), TEXT("a"), TEXT("counterproductive"), TEXT("to"), TEXT("disproportionate") })
			{
				JoinedText += JoinedText.IsEmpty() ? FString(Word) : FString(TEXT(" ")).AppendChar(FormatChar) + Word;
			}

			LayoutParagraphs(*TextLayout, { JoinedText }, ETextJustify::Justify);
			const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
			if (!TestTrue(FString::Printf(TEXT("%s: the text wraps"), *What), LineViews.Num() >= 2))
			{
				continue;
			}
			int32 NumStretchedLines = 0;
			for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
			{
				const FLineView& LineView = LineViews[LineViewIndex];
				int32 ContentEnd = LineView.Range.EndIndex;
				while (ContentEnd > LineView.Range.BeginIndex && IsInvisibleChar(JoinedText[ContentEnd - 1]))
				{
					--ContentEnd;
				}
				const int32 NumSpaces = CountWhitespace(JoinedText, FTextRange(LineView.Range.BeginIndex, ContentEnd));
				if (NumSpaces == 0)
				{
					TestTrue(FString::Printf(TEXT("%s: line %d has a single word, so it is not stretched"), *What, LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
					continue;
				}

				++NumStretchedLines;
				const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
				TestEqual(FString::Printf(TEXT("%s: line %d ink spans the wrapping width"), *What, LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);
				TestEqualShares(FString::Printf(TEXT("%s line %d"), *What, LineViewIndex), LineView, JoinedText, ContentEnd);
			}
			TestTrue(FString::Printf(TEXT("%s: a line holds several words and is stretched"), *What), NumStretchedLines > 0);
		}
	});

	It("SkipsTheInvisibleGlyphsOfStretchedWhitespace", [this]()
	{
		// A stretched whitespace block draws nothing,
		// so painting a justified paragraph makes one text element per other block
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		int32 NumStretchedBlocks = 0;
		int32 NumOtherBlocks = 0;
		for (const FLineView& LineView : TextLayout->GetLineViews())
		{
			for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
			{
				const bool bIsStretched = GetExpansion(LineView, BlockIndex) > 0.0f;
				NumStretchedBlocks += bIsStretched ? 1 : 0;
				NumOtherBlocks += bIsStretched ? 0 : 1;
			}
		}
		if (!TestTrue(TEXT("The paragraph has stretched whitespace"), NumStretchedBlocks > 0))
		{
			return;
		}

		const FSlateRect CullingRect(0.0f, 0.0f, 2000.0f, 2000.0f);
		const TArray<FPaintedTextElement> Elements = PaintTextElements(*TextLayout, CullingRect);
		const FPaintedText Painted = PaintText(*TextLayout, CullingRect);
		TestEqual(TEXT("One text element per block that is not stretched whitespace"), Elements.Num(), NumOtherBlocks);
		for (const FLineView& LineView : TextLayout->GetLineViews())
		{
			for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
			{
				if (GetExpansion(LineView, BlockIndex) > 0.0f)
				{
					TestEqual(FString::Printf(TEXT("Stretched block at %d draws no glyphs"), LineView.Blocks[BlockIndex]->GetTextRange().BeginIndex),
						Painted.GetGlyphsIn(LineView.Blocks[BlockIndex]->GetTextRange()).Num(), 0);
				}
			}
		}
	});

	It("ForcesTheEllipsisOnAStretchedSpaceBlock", [this]()
	{
		// A culling rect that ends inside the stretch of a space leaves that space as the last visible block
		// of the clipped paragraph, so it draws the ellipsis, right after the word before it
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		LayoutParagraphs(*TextLayout, { TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph.") }, ETextJustify::Justify);
		const FEllipsisGlyphs Ellipsis = GetEllipsisGlyphs();
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 SpaceBlockIndex = FindMostStretchedBlock(LineView);
		if (!TestTrue(TEXT("The first line has a space stretched by more than 2 px, and the paragraph wraps"), SpaceBlockIndex != INDEX_NONE && GetExpansion(LineView, SpaceBlockIndex) > 2.0f && TextLayout->GetLineViews().Num() >= 2))
		{
			return;
		}

		const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[SpaceBlockIndex];
		const double BlockLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + Block->GetLocation().X;
		const double ClipRight = BlockLeft + Block->GetBlockSize().X + GetExpansion(LineView, SpaceBlockIndex) * 0.5f;
		const TArray<FPaintedTextElement> Elements = PaintTextElements(*TextLayout, FSlateRect(0.0f, 0.0f, static_cast<float>(ClipRight), LineView.Size.Y + 1.0f));
		const FPaintedTextElement* EllipsisElement = Elements.FindByPredicate([&Ellipsis](const FPaintedTextElement& Element) { return Ellipsis.Matches(Element); });
		if (TestNotNull(TEXT("The clipped line ends with an ellipsis"), EllipsisElement))
		{
			TestEqual(TEXT("The ellipsis follows the word before the stretched space"), EllipsisElement->Left, BlockLeft, static_cast<double>(Tolerance));
		}
		TestFalse(TEXT("No other text element is asked to end with an ellipsis"), Elements.ContainsByPredicate([](const FPaintedTextElement& Element) { return Element.bForcesEllipsis; }));
	});

	It("DrawsTheEllipsisOfAStretchedSpaceInsideTheClip", [this]()
	{
		// A culling rect inside the stretch of a space, as when a text box scrolls:
		// that space is the only visible block of the last visible line, so it takes the ellipsis,
		// which must be drawn where it can be seen
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		const FEllipsisGlyphs Ellipsis = GetEllipsisGlyphs();
		TArray<bool> Directions = { false };
#if UE_ENABLE_ICU
		// Without ICU, bidirectional analysis lays every character out left to right
		Directions.Add(true);
#endif
		for (const bool bIsRightToLeft : Directions)
		{
			const TCHAR* What = bIsRightToLeft ? TEXT("RTL") : TEXT("LTR");
			TextLayout->SetTextFlowDirection(bIsRightToLeft ? ETextFlowDirection::RightToLeft : ETextFlowDirection::LeftToRight);
			LayoutParagraphs(*TextLayout, { bIsRightToLeft ? HebrewTextWithALongWord : FString(TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph.")) }, ETextJustify::Justify);
			const FLineView& LineView = TextLayout->GetLineViews()[0];
			const int32 SpaceBlockIndex = FindMostStretchedBlock(LineView);
			if (!TestTrue(FString::Printf(TEXT("%s: the first line has a space stretched by more than 4 px, and the paragraph wraps"), What), SpaceBlockIndex != INDEX_NONE && GetExpansion(LineView, SpaceBlockIndex) > 4.0f && TextLayout->GetLineViews().Num() >= 2))
			{
				continue;
			}

			const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[SpaceBlockIndex];
			const double BlockLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + Block->GetLocation().X;
			const double ClipLeft = BlockLeft + Block->GetBlockSize().X + 1.0;
			const double ClipRight = BlockLeft + LineView.GetBlockDisplayWidth(SpaceBlockIndex) - 1.0;
			const TArray<FPaintedTextElement> Elements = PaintTextElements(*TextLayout, FSlateRect(static_cast<float>(ClipLeft), 0.0f, static_cast<float>(ClipRight), LineView.Size.Y + 1.0f));
			const FPaintedTextElement* EllipsisElement = Elements.FindByPredicate([&Ellipsis](const FPaintedTextElement& Element) { return Ellipsis.Matches(Element); });
			if (TestNotNull(FString::Printf(TEXT("%s: the clipped line ends with an ellipsis"), What), EllipsisElement))
			{
				// In reading order the ellipsis follows the clipped text before the space
				if (bIsRightToLeft)
				{
					TestEqual(FString::Printf(TEXT("%s: the ellipsis ends at the right of the clip"), What), EllipsisElement->Left + EllipsisElement->Width, ClipRight, static_cast<double>(Tolerance));
				}
				else
				{
					TestEqual(FString::Printf(TEXT("%s: the ellipsis starts at the left of the clip"), What), EllipsisElement->Left, ClipLeft, static_cast<double>(Tolerance));
				}
			}
			TestFalse(FString::Printf(TEXT("%s: no text element is asked to end with an ellipsis outside the clip"), What), Elements.ContainsByPredicate([](const FPaintedTextElement& Element) { return Element.bForcesEllipsis; }));
		}
	});

	It("GivesTheEllipsisToTheWordBeforeATrailingSpaceThatOnlyTouchesTheClip", [this]()
	{
		// A stretched line ends its last word at the wrapping width, where its trailing space starts.
		// A clip that ends there shows nothing of the space, so the word must take the ellipsis.
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		const FString& Text = *TextLayout->GetLineModels()[0].Text;
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 TrailingBlockIndex = FindBlockIndex(LineView, LineView.Range.EndIndex - 1);
		if (!TestTrue(TEXT("The first line is stretched and ends with a space block, and the paragraph wraps"), !LineView.BlockJustificationExpansions.IsEmpty()
			&& TrailingBlockIndex != INDEX_NONE && FTextChar::IsWhitespace(Text[LineView.Range.EndIndex - 1])
			&& LineView.Blocks[TrailingBlockIndex]->GetBlockSize().X > 0.0f && TextLayout->GetLineViews().Num() >= 2))
		{
			return;
		}

		const TSharedRef<ILayoutBlock>& TrailingBlock = LineView.Blocks[TrailingBlockIndex];
		const float LineLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		const float ClipRight = LineLeft + TrailingBlock->GetLocation().X;
		TestEqual(TEXT("The trailing space starts at the wrapping width"), ClipRight, LineLeft + WrapWidth, Tolerance);

		const int32 LastWordIndex = GetContentEnd(Text, LineView.Range) - 1;
		const int32 TrailingBegin = TrailingBlock->GetTextRange().BeginIndex;
		const TArray<FPaintedTextElement> Elements = PaintTextElements(*TextLayout, FSlateRect(0.0f, 0.0f, ClipRight, LineView.Size.Y + 1.0f));
		TestTrue(TEXT("The last word is asked to end with an ellipsis"), Elements.ContainsByPredicate([LastWordIndex](const FPaintedTextElement& Element) { return Element.bForcesEllipsis && Element.SourceRange.Contains(LastWordIndex); }));
		TestFalse(TEXT("The trailing space is not"), Elements.ContainsByPredicate([TrailingBegin](const FPaintedTextElement& Element) { return Element.bForcesEllipsis && Element.SourceRange.BeginIndex >= TrailingBegin; }));
	});

	It("GivesTheEllipsisToTheWordBeforeATrailingSpaceAtTheClipEdgeUnderAWiderCullingRect", [this]()
	{
		// CullingBoundsExtension widens a widget's culling rect past its clip.
		// A trailing space that starts at the clip edge then overlaps the culling rect, but none of it is seen,
		// and the batcher would end it with an ellipsis at that edge, outside the clip.
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		const FString& Text = *TextLayout->GetLineModels()[0].Text;
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 TrailingBlockIndex = FindBlockIndex(LineView, LineView.Range.EndIndex - 1);
		if (!TestTrue(TEXT("The first line is stretched and ends with a space block, and the paragraph wraps"), !LineView.BlockJustificationExpansions.IsEmpty()
			&& TrailingBlockIndex != INDEX_NONE && FTextChar::IsWhitespace(Text[LineView.Range.EndIndex - 1])
			&& LineView.Blocks[TrailingBlockIndex]->GetBlockSize().X > 0.0f && TextLayout->GetLineViews().Num() >= 2))
		{
			return;
		}

		const TSharedRef<ILayoutBlock>& TrailingBlock = LineView.Blocks[TrailingBlockIndex];
		const float LineLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		const FSlateRect ClipRect(0.0f, 0.0f, LineLeft + TrailingBlock->GetLocation().X, LineView.Size.Y + 1.0f);
		const FSlateRect CullingRect(ClipRect.Left, ClipRect.Top, ClipRect.Right + 20.0f, ClipRect.Bottom);
		TestTrue(TEXT("The culling rect covers the trailing space"), CullingRect.Right > LineLeft + TrailingBlock->GetLocation().X + TrailingBlock->GetBlockSize().X);

		const int32 LastWordIndex = GetContentEnd(Text, LineView.Range) - 1;
		const int32 TrailingBegin = TrailingBlock->GetTextRange().BeginIndex;
		auto IsLastWordEllipsis = [LastWordIndex](const FPaintedTextElement& Element) { return Element.bForcesEllipsis && Element.SourceRange.Contains(LastWordIndex); };
		auto IsTrailingEllipsis = [TrailingBegin](const FPaintedTextElement& Element) { return Element.bForcesEllipsis && Element.SourceRange.BeginIndex >= TrailingBegin; };
		const TArray<FPaintedTextElement> Elements = PaintTextElementsClippedTo(*TextLayout, CullingRect, ClipRect);
		TestTrue(TEXT("The last word is asked to end with an ellipsis"), Elements.ContainsByPredicate(IsLastWordEllipsis));
		TestFalse(TEXT("The trailing space is not"), Elements.ContainsByPredicate(IsTrailingEllipsis));

		// Without a clip there is no edge to place an ellipsis at, and the culling rect still chooses the block
		TestTrue(TEXT("Unclipped, the trailing space in the culling rect is still asked to end with an ellipsis"), PaintTextElementsClippedTo(*TextLayout, CullingRect, TOptional<FSlateRect>()).ContainsByPredicate(IsTrailingEllipsis));
	});

	It("DrawsTheEllipsisOfAStretchedSpaceInsideTheClipRatherThanTheCullingRect", [this]()
	{
		// A widget's CullingBoundsExtension widens its culling rect past its clip.
		// The batcher ends other text at the clip, so the ellipsis in a stretched space must be inside the clip too.
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		const FEllipsisGlyphs Ellipsis = GetEllipsisGlyphs();
		auto IsEllipsis = [&Ellipsis](const FPaintedTextElement& Element) { return Ellipsis.Matches(Element); };
		TArray<bool> Directions = { false };
#if UE_ENABLE_ICU
		// Without ICU, bidirectional analysis lays every character out left to right
		Directions.Add(true);
#endif
		for (const bool bIsRightToLeft : Directions)
		{
			const TCHAR* What = bIsRightToLeft ? TEXT("RTL") : TEXT("LTR");
			TextLayout->SetTextFlowDirection(bIsRightToLeft ? ETextFlowDirection::RightToLeft : ETextFlowDirection::LeftToRight);
			LayoutParagraphs(*TextLayout, { bIsRightToLeft ? HebrewTextWithALongWord : FString(TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph.")) }, ETextJustify::Justify);
			const FLineView& LineView = TextLayout->GetLineViews()[0];
			const int32 SpaceBlockIndex = FindMostStretchedBlock(LineView);
			if (!TestTrue(FString::Printf(TEXT("%s: the first line has a space stretched by more than 6 px, and the paragraph wraps"), What), SpaceBlockIndex != INDEX_NONE && GetExpansion(LineView, SpaceBlockIndex) > 6.0f && TextLayout->GetLineViews().Num() >= 2))
			{
				continue;
			}

			// The clip lies inside the stretch of the space.
			// The culling rect extends it away from the text after the space in reading order,
			// so that the space stays the last visible block.
			const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[SpaceBlockIndex];
			const float BlockLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + Block->GetLocation().X;
			const FSlateRect ClipRect(BlockLeft + Block->GetBlockSize().X + 1.0f, 0.0f, BlockLeft + LineView.GetBlockDisplayWidth(SpaceBlockIndex) - 3.0f, LineView.Size.Y + 1.0f);
			const float CullingExtension = 20.0f;
			const FSlateRect CullingRect = bIsRightToLeft ? FSlateRect(ClipRect.Left, ClipRect.Top, ClipRect.Right + CullingExtension, ClipRect.Bottom)
				: FSlateRect(ClipRect.Left - CullingExtension, ClipRect.Top, ClipRect.Right, ClipRect.Bottom);
			const TArray<FPaintedTextElement> Elements = PaintTextElementsClippedTo(*TextLayout, CullingRect, ClipRect);
			const FPaintedTextElement* EllipsisElement = Elements.FindByPredicate(IsEllipsis);
			if (TestNotNull(FString::Printf(TEXT("%s: the clipped line ends with an ellipsis"), What), EllipsisElement))
			{
				if (bIsRightToLeft)
				{
					TestEqual(FString::Printf(TEXT("%s: the ellipsis ends at the right of the clip"), What), EllipsisElement->Left + EllipsisElement->Width, static_cast<double>(ClipRect.Right), static_cast<double>(Tolerance));
				}
				else
				{
					TestEqual(FString::Printf(TEXT("%s: the ellipsis starts at the left of the clip"), What), EllipsisElement->Left, static_cast<double>(ClipRect.Left), static_cast<double>(Tolerance));
				}
			}

			// Without a clip the batcher ends no other text with an ellipsis
			TestFalse(FString::Printf(TEXT("%s: unclipped, the stretched space draws no ellipsis"), What), PaintTextElementsClippedTo(*TextLayout, CullingRect, TOptional<FSlateRect>()).ContainsByPredicate(IsEllipsis));
		}
	});

	It("DrawsNoEllipsisOnAStretchedSpaceUnderATransformThatSkewsTheClip", [this]()
	{
		// The batcher ends no text with an ellipsis under a render transform that turns the clip into a parallelogram,
		// so neither does a stretched space, whose visible part can't be told from the bounds of that clip either
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		LayoutParagraphs(*TextLayout, { TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph.") }, ETextJustify::Justify);
		const FEllipsisGlyphs Ellipsis = GetEllipsisGlyphs();
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 SpaceBlockIndex = FindMostStretchedBlock(LineView);
		if (!TestTrue(TEXT("The first line has a space stretched by more than 2 px, and the paragraph wraps"), SpaceBlockIndex != INDEX_NONE && GetExpansion(LineView, SpaceBlockIndex) > 2.0f && TextLayout->GetLineViews().Num() >= 2))
		{
			return;
		}

		// x' = x + Shear * y keeps every line at its height, and the next block of the line right of the clip
		const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[SpaceBlockIndex];
		const double BlockLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + Block->GetLocation().X;
		const double ClipRight = BlockLeft + Block->GetBlockSize().X + GetExpansion(LineView, SpaceBlockIndex) * 0.5f;
		const FSlateRenderTransform Shear(FMatrix2x2f(1.0f, 0.0f, 0.25f, 1.0f));
		auto IsEllipsis = [&Ellipsis](const FPaintedTextElement& Element) { return Ellipsis.Matches(Element); };
		const FSlateRect CullingRect(0.0f, 0.0f, static_cast<float>(ClipRight), LineView.Size.Y + 1.0f);
		if (!TestTrue(TEXT("Unsheared, the stretched space draws the ellipsis"), PaintTextElements(*TextLayout, CullingRect).ContainsByPredicate(IsEllipsis)))
		{
			return;
		}
		const TArray<FPaintedTextElement> Elements = PaintTextElements(*TextLayout, CullingRect, Shear);
		TestFalse(TEXT("Sheared, the stretched space draws no ellipsis"), Elements.ContainsByPredicate(IsEllipsis));
		TestTrue(TEXT("Sheared, the words before the stretched space are drawn"), Elements.ContainsByPredicate([](const FPaintedTextElement& Element) { return Element.SourceRange.BeginIndex == 0; }));
	});

	It("DrawsTheShadowEllipsisOfAStretchedSpaceLikeTheShadowText", [this]()
	{
		// The regular drop shadow drops the outline unless bApplyOutlineToDropShadows,
		// and so does the batcher for its ellipsis
		const FEllipsisGlyphs Ellipsis = GetEllipsisGlyphs();
		const FLinearColor ShadowColor(0.0f, 0.0f, 0.0f, 0.5f);
		for (const bool bApplyOutlineToDropShadows : { false, true })
		{
			const TCHAR* What = bApplyOutlineToDropShadows ? TEXT("Outlined shadow") : TEXT("Shadow without outline");
			FTextBlockStyle DecoratedStyle = MakeTextStyle();
			DecoratedStyle.Font.OutlineSettings.OutlineSize = 2;
			DecoratedStyle.Font.OutlineSettings.OutlineColor = FLinearColor::Red;
			DecoratedStyle.Font.OutlineSettings.bApplyOutlineToDropShadows = bApplyOutlineToDropShadows;
			DecoratedStyle.SetShadowOffset(FVector2f(2.0f, 2.0f));
			DecoratedStyle.SetShadowColorAndOpacity(ShadowColor);
			TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
			LayoutParagraphs(*TextLayout, { TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph.") }, ETextJustify::Justify, 1.0f, WrapWidth, FMargin(0.0f), &DecoratedStyle);
			const FLineView& LineView = TextLayout->GetLineViews()[0];
			const int32 SpaceBlockIndex = FindMostStretchedBlock(LineView);
			if (!TestTrue(FString::Printf(TEXT("%s: the first line has a space stretched by more than 4 px, and the paragraph wraps"), What), SpaceBlockIndex != INDEX_NONE && GetExpansion(LineView, SpaceBlockIndex) > 4.0f && TextLayout->GetLineViews().Num() >= 2))
			{
				continue;
			}

			// Unclipped, the words show how the regular text draws its shadow
			const TArray<FPaintedTextElement> AllElements = PaintTextElements(*TextLayout, FSlateRect(0.0f, 0.0f, 2000.0f, 2000.0f));
			const FPaintedTextElement* WordShadow = AllElements.FindByPredicate([&ShadowColor](const FPaintedTextElement& Element) { return Element.Tint == ShadowColor; });
			if (!TestNotNull(FString::Printf(TEXT("%s: the words have a shadow"), What), WordShadow))
			{
				continue;
			}
			TestEqual(FString::Printf(TEXT("%s: the outline of the words' shadow"), What), WordShadow->OutlineSize, bApplyOutlineToDropShadows ? 2 : 0);

			const TSharedRef<ILayoutBlock>& Block = LineView.Blocks[SpaceBlockIndex];
			const double BlockLeft = TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + Block->GetLocation().X;
			const double ClipLeft = BlockLeft + Block->GetBlockSize().X + 1.0;
			const double ClipRight = BlockLeft + LineView.GetBlockDisplayWidth(SpaceBlockIndex) - 1.0;
			const TArray<FPaintedTextElement> Elements = PaintTextElements(*TextLayout, FSlateRect(static_cast<float>(ClipLeft), 0.0f, static_cast<float>(ClipRight), LineView.Size.Y + 1.0f));
			const TArray<FPaintedTextElement> Ellipses = Elements.FilterByPredicate([&Ellipsis](const FPaintedTextElement& Element) { return Ellipsis.Matches(Element); });
			const FPaintedTextElement* ShadowEllipsis = Ellipses.FindByPredicate([&ShadowColor](const FPaintedTextElement& Element) { return Element.Tint == ShadowColor; });
			const FPaintedTextElement* TextEllipsis = Ellipses.FindByPredicate([&ShadowColor](const FPaintedTextElement& Element) { return Element.Tint != ShadowColor; });
			if (TestNotNull(FString::Printf(TEXT("%s: the stretched space draws the ellipsis"), What), TextEllipsis) && TestNotNull(FString::Printf(TEXT("%s: and its shadow"), What), ShadowEllipsis))
			{
				TestEqual(FString::Printf(TEXT("%s: the ellipsis has the text's outline"), What), TextEllipsis->OutlineSize, 2);
				TestEqual(FString::Printf(TEXT("%s: the shadow ellipsis has the outline of the words' shadow"), What), ShadowEllipsis->OutlineSize, WordShadow->OutlineSize);
				TestEqual(FString::Printf(TEXT("%s: the shadow ellipsis is offset like the words' shadow"), What), ShadowEllipsis->Left - TextEllipsis->Left, 2.0, static_cast<double>(PreciseTolerance));
			}
		}
	});

	It("ResolvesLongRunsOfFormatCharacters", [this]()
	{
		// Zero width spaces before a space take its class: however many there are, they join its whitespace block
		auto LayOut = [this](const int32 NumZeroWidthSpaces) -> double
		{
			const FString Text = FString(TEXT("Alpha beta")) + FString::ChrN(NumZeroWidthSpaces, ZeroWidthSpace) + TEXT(" gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau.");
			const double StartTime = FPlatformTime::Seconds();
			LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify);
			return FPlatformTime::Seconds() - StartTime;
		};
		LayOut(1000);
		const double ShortTime = LayOut(4000);
		const double LongTime = LayOut(16000);
		AddInfo(FString::Printf(TEXT("Justified layout with 4000 zero width spaces: %.2f ms, with 16000: %.2f ms"), ShortTime * 1000.0, LongTime * 1000.0));

		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const int32 BlockIndex = FindBlockIndex(LineView, 10);
		if (TestTrue(TEXT("The zero width spaces start a stretched block"), BlockIndex != INDEX_NONE && !LineView.BlockJustificationExpansions.IsEmpty() && LineView.Blocks[BlockIndex]->GetTextRange().BeginIndex == 10))
		{
			TestEqual(TEXT("The zero width spaces and the space after them are one block"), LineView.Blocks[BlockIndex]->GetTextRange().EndIndex, 10 + 16000 + 1);
			TestTrue(TEXT("The block of the zero width spaces is stretched"), GetExpansion(LineView, BlockIndex) > PreciseTolerance);
		}
	});

	It("KeepsCaretsInStretchedTrailingWhitespaceInsideTheLayout", [this]()
	{
		// The caret the End key puts at the soft wrap of a stretched line
		// must be where an editable text box can show it
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		TestCaretsStayInsideTheLayout(TEXT("LTR"));
#if UE_ENABLE_ICU
		TextLayout->SetTextFlowDirection(ETextFlowDirection::RightToLeft);
		LayoutParagraphs(*TextLayout, { HebrewParagraphText }, ETextJustify::Justify);
		TestCaretsStayInsideTheLayout(TEXT("RTL"));
#endif
	});

	It("KeepsPasswordTextRigid", [this]()
	{
		// Every character of a password run is drawn as the same bullet:
		// stretching its spaces would show where they are
		auto LayOutPassword = [](FTextLayout& Layout, const ETextJustify::Type Justification)
		{
			TSharedRef<FPlainTextLayoutMarshaller> Marshaller = FPlainTextLayoutMarshaller::Create();
			Marshaller->SetIsPassword(true);
			LayoutLines(Layout, {}, Justification);
			Marshaller->SetText(ParagraphText, Layout);
			Layout.UpdateLayout();
		};
		LayOutPassword(*TextLayout, ETextJustify::Justify);
		LayOutPassword(*ReferenceLayout, ETextJustify::Left);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
		if (!TestTrue(TEXT("The password wraps"), LineViews.Num() >= 2) || !TestEqual(TEXT("Same lines as Left"), LineViews.Num(), ReferenceLineViews.Num()))
		{
			return;
		}
		for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			const FLineView& ReferenceLineView = ReferenceLineViews[LineViewIndex];
			TestTrue(FString::Printf(TEXT("Line %d is not stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			if (TestEqual(FString::Printf(TEXT("Line %d has Left's blocks"), LineViewIndex), LineView.Blocks.Num(), ReferenceLineView.Blocks.Num()))
			{
				for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
				{
					TestEqual(FString::Printf(TEXT("Line %d: block %d is where Left puts it"), LineViewIndex, BlockIndex), LineView.Blocks[BlockIndex]->GetLocation().X, ReferenceLineView.Blocks[BlockIndex]->GetLocation().X);
				}
			}
			for (int32 TextIndex = LineView.Range.BeginIndex; TextIndex <= LineView.Range.EndIndex; ++TextIndex)
			{
				const FTextLocation Location(LineView.ModelIndex, TextIndex);
				TestEqual(FString::Printf(TEXT("Line %d: the caret at %d is where Left puts it"), LineViewIndex, TextIndex), TextLayout->GetLocationAt(Location, false).X, ReferenceLayout->GetLocationAt(Location, false).X);
			}
		}
	});

	It("PlacesCaretsOnStretchedBlocksWithOutlinesAndShadows", [this]()
	{
		// Outlines and shadows pad the end of a run without moving the block after it,
		// so the caret after stretched whitespace that ends a run is at the next word
		static FTextBlockStyle DecoratedStyle = MakeTextStyle();
		DecoratedStyle.Font.OutlineSettings.OutlineSize = 4;
		DecoratedStyle.SetShadowOffset(FVector2f(3.0f, 3.0f));
		DecoratedStyle.SetShadowColorAndOpacity(FLinearColor::Black);
		// One run per word and the space after it. The long word does not fit on the first line,
		// so its spaces are stretched by many pixels.
		TSharedRef<FString> RichText = MakeShared<FString>(TEXT("Alpha beta gamma Antidisestablishment and a few more words to finish the paragraph."));
		TArray<TSharedRef<IRun>> Runs;
		for (int32 RunBegin = 0; RunBegin < RichText->Len(); )
		{
			const int32 Space = RichText->Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromStart, RunBegin);
			const int32 RunEnd = (Space == INDEX_NONE) ? RichText->Len() : Space + 1;
			Runs.Add(FSlateTextRun::Create(FRunInfo(), RichText, DecoratedStyle, FTextRange(RunBegin, RunEnd)));
			RunBegin = RunEnd;
		}
		TArray<FTextLayout::FNewLineData> Lines;
		Lines.Emplace(RichText, MoveTemp(Runs));
		LayoutLines(*TextLayout, MoveTemp(Lines), ETextJustify::Justify);
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		const float DisplayOffset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
		const double LineMiddleY = LineView.OffsetY + TextLayout->GetVerticalDisplayOffset() + LineView.TextHeight * 0.5f;
		int32 NumStretchedBlocks = 0;
		for (int32 BlockIndex = 0; BlockIndex + 1 < LineView.Blocks.Num(); ++BlockIndex)
		{
			if (GetExpansion(LineView, BlockIndex) <= 0.0f)
			{
				continue;
			}
			++NumStretchedBlocks;
			const FTextRange BlockRange = LineView.Blocks[BlockIndex]->GetTextRange();
			const double NextBlockLeft = DisplayOffset + LineView.Blocks[BlockIndex + 1]->GetLocation().X;
			const double CaretX = TextLayout->GetLocationAt(FTextLocation(0, BlockRange.EndIndex), false).X;
			TestEqual(FString::Printf(TEXT("The caret after the stretched block at %d is at the next word"), BlockRange.BeginIndex), CaretX, NextBlockLeft, static_cast<double>(Tolerance));
			const int32 HitOffset = TextLayout->GetTextLocationAt(FVector2D(NextBlockLeft - 1.0, LineMiddleY)).GetOffset();
			TestEqual(FString::Printf(TEXT("Hitting the end of the stretched block at %d returns the caret before the next word"), BlockRange.BeginIndex), HitOffset, BlockRange.EndIndex);
		}
		TestTrue(TEXT("The first line has stretched whitespace"), NumStretchedBlocks > 0);
	});

	It("KeepsPrependedCharactersOutsideTheBmpFastPathInTheirCluster", [this]()
	{
		// U+0D4E (Malayalam dot reph) is a prepended character, and so is part of a cluster with the space after it
		FString Text;
		for (int32 Repeat = 0; Repeat < 8; ++Repeat)
		{
			Text += TEXT("Alpha\u0D4E beta gamma delta ");
		}
		Text += TEXT("End.");
		const TSet<int32> Boundaries = GetGraphemeBoundaries(Text);
		const int32 SpaceIndex = Text.Find(TEXT("\u0D4E")) + 1;
		if (Boundaries.Contains(SpaceIndex))
		{
			AddInfo(TEXT("The character boundary iterator does not join U+0D4E to the space after it: nothing to test"));
			return;
		}
		LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		bool bIsStretched = false;
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
		{
			bIsStretched |= !LineViews[LineViewIndex].BlockJustificationExpansions.IsEmpty();
			for (const TSharedRef<ILayoutBlock>& Block : LineViews[LineViewIndex].Blocks)
			{
				const int32 BlockBegin = Block->GetTextRange().BeginIndex;
				if (BlockBegin != LineViews[LineViewIndex].Range.BeginIndex && !Boundaries.Contains(BlockBegin))
				{
					AddError(FString::Printf(TEXT("Line %d: a block starts inside the cluster at %d"), LineViewIndex, BlockBegin));
				}
			}
		}
		TestTrue(TEXT("Some line is stretched"), bIsStretched);
	});

	It("StretchesALineThatAFormatCharacterKeepsAtTheWrappingWidth", [this]()
	{
		// The space before a ZWSP at the end of a line is in the line's JustificationWidth,
		// which can then equal the wrapping width,
		// while that space is trailing whitespace that is not stretched: the words before it still have room to stretch
		const FString Text = TEXT("Alpha beta \u200Bgamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron.");
		const int32 LineEnd = Text.Find(TEXT("\u200B")) + 1;
		LayoutParagraphs(*ReferenceLayout, { Text }, ETextJustify::Left, 1.0f, 1000.0f);
		const float WrapAfterFormatChar = ReferenceLayout->GetLocationAt(FTextLocation(0, LineEnd), false).X + 2.0f;
		LayoutParagraphs(*ReferenceLayout, { Text }, ETextJustify::Left, 1.0f, WrapAfterFormatChar);
		if (!TestTrue(TEXT("Left ends the first line after the ZWSP"), ReferenceLayout->GetLineViews().Num() >= 2 && ReferenceLayout->GetLineViews()[0].Range.EndIndex == LineEnd))
		{
			return;
		}

		const float ExactWidth = ReferenceLayout->GetLineViews()[0].JustificationWidth;
		LayoutParagraphs(*TextLayout, { Text }, ETextJustify::Justify, 1.0f, ExactWidth);
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestTrue(TEXT("Justify ends the first line after the ZWSP too"), LineView.Range.EndIndex == LineEnd))
		{
			return;
		}
		TestFalse(TEXT("The first line is stretched"), LineView.BlockJustificationExpansions.IsEmpty());
		const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
		TestEqual(TEXT("The first line ink spans the wrapping width"), InkExtent.Value - InkExtent.Key, ExactWidth, Tolerance);
	});

	It("StretchesLinesWrappedPerCharacter", [this]()
	{
		// A line break iterator that keeps the whole paragraph as one candidate makes it wrap per character,
		// and those lines have spaces between their words
		TextLayout->SetLineBreakIterator(MakeShared<FParagraphBreakIterator>());
		TextLayout->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
		LayoutParagraphs(*TextLayout, { ParagraphText }, ETextJustify::Justify);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		if (!TestTrue(TEXT("The paragraph wraps onto at least three lines"), LineViews.Num() >= 3))
		{
			return;
		}
		// A line split inside a word is nearly full already:
		// it is stretched unless its shaped content reaches the wrapping width
		int32 NumStretchedLines = 0;
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			const TPair<float, float> InkExtent = GetInkExtent(*TextLayout, LineView);
			if (LineView.BlockJustificationExpansions.IsEmpty())
			{
				TestTrue(FString::Printf(TEXT("Line %d is stretched or full"), LineViewIndex), InkExtent.Value - InkExtent.Key >= WrapWidth - Tolerance);
				continue;
			}
			++NumStretchedLines;
			TestEqual(FString::Printf(TEXT("Line %d ink spans the wrapping width"), LineViewIndex), InkExtent.Value - InkExtent.Key, WrapWidth, Tolerance);
			TestBlocksAreContiguous(FString::Printf(TEXT("Line %d"), LineViewIndex), LineView, Tolerance);
		}
		TestTrue(TEXT("Lines wrapped per character are stretched"), NumStretchedLines > 0);
		TestTrue(TEXT("The last line is not stretched"), LineViews.Last().BlockJustificationExpansions.IsEmpty());

		// The per-character loop still visits every character once stretching re-points the character iterator
		FString LaidOutText;
		for (const FLineView& LineView : LineViews)
		{
			LaidOutText += ParagraphText.Mid(LineView.Range.BeginIndex, LineView.Range.Len());
		}
		TestEqual(TEXT("The lines hold the whole paragraph once"), LaidOutText, ParagraphText);
	});

	It("LaysOutEmptyTextAndBlankParagraphsLikeLeft", [this]()
	{
		// Paragraphs without content, and a paragraph that wraps into lines of only whitespace and format characters
		FString OnlySpaces;
		for (int32 Repeat = 0; Repeat < 120; ++Repeat)
		{
			OnlySpaces += TEXT(" \u200B");
		}
		const TArray<TArray<FString>> Cases = { { TEXT("") }, { TEXT("A"), TEXT(""), TEXT("B") }, { ParagraphText, TEXT(""), ParagraphText }, { OnlySpaces } };
		for (int32 CaseIndex = 0; CaseIndex < Cases.Num(); ++CaseIndex)
		{
			// The line breaker would hang the spaces after each ZWSP;
			// wrapping per character makes lines of nothing but them
			if (Cases[CaseIndex][0] == OnlySpaces)
			{
				for (FTestTextLayout* Layout : { TextLayout.Get(), ReferenceLayout.Get() })
				{
					Layout->SetLineBreakIterator(MakeShared<FParagraphBreakIterator>());
					Layout->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
				}
			}
			LayoutParagraphs(*TextLayout, Cases[CaseIndex], ETextJustify::Justify);
			LayoutParagraphs(*ReferenceLayout, Cases[CaseIndex], ETextJustify::Left);
			const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
			const TArray<FLineView>& ReferenceLineViews = ReferenceLayout->GetLineViews();
			if (!TestEqual(FString::Printf(TEXT("Case %d: same lines as Left"), CaseIndex), LineViews.Num(), ReferenceLineViews.Num()))
			{
				continue;
			}
			for (int32 LineViewIndex = 0; LineViewIndex < LineViews.Num(); ++LineViewIndex)
			{
				const FLineView& LineView = LineViews[LineViewIndex];
				const bool bHasContent = !TextLayout->GetLineModels()[LineView.ModelIndex].Text->Mid(LineView.Range.BeginIndex, LineView.Range.Len()).Replace(TEXT("\u200B"), TEXT("")).TrimStartAndEnd().IsEmpty();
				if (!bHasContent)
				{
					TestTrue(FString::Printf(TEXT("Case %d: line %d without content is not stretched"), CaseIndex, LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
					TestEqual(FString::Printf(TEXT("Case %d: line %d without content has Left's width"), CaseIndex, LineViewIndex), LineView.Size.X, ReferenceLineViews[LineViewIndex].Size.X);
					TestEqual(FString::Printf(TEXT("Case %d: line %d without content has Left's offset"), CaseIndex, LineViewIndex), TextLayout->GetLineViewHorizontalDisplayOffset(LineView), ReferenceLayout->GetLineViewHorizontalDisplayOffset(ReferenceLineViews[LineViewIndex]));
				}
				TestEqual(FString::Printf(TEXT("Case %d: line %d has Left's height"), CaseIndex, LineViewIndex), LineView.Size.Y, ReferenceLineViews[LineViewIndex].Size.Y);
			}
		}
		TestTrue(TEXT("The paragraph of only spaces and ZWSPs wraps"), TextLayout->GetLineViews().Num() >= 2);
	});

	It("DrawsTheSpaceThatEndsALineInAPasswordInsideTheWrappingWidth", [this]()
	{
		// A password draws its spaces as bullets, so a space that ends a soft-wrapped line is ink:
		// hanging it past the edge like invisible whitespace would clip it away where Left shows it
		static const FTextBlockStyle TextStyle = MakeTextStyle();
		const FString Before = TEXT("Alpha beta gamma ");
		const FString PasswordText = TEXT("delta epsilon ");
		const FString After = TEXT("zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau.");
		const FTextRange PasswordRange(Before.Len(), Before.Len() + PasswordText.Len());
		auto LayOut = [&Before, &PasswordText, &After, &PasswordRange](FTextLayout& Layout, const ETextJustify::Type Justification, const float InWrapWidth)
		{
			TSharedRef<FString> Text = MakeShared<FString>(Before + PasswordText + After);
			TArray<TSharedRef<IRun>> Runs;
			Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, TextStyle, FTextRange(0, PasswordRange.BeginIndex)));
			Runs.Add(FSlatePasswordRun::Create(FRunInfo(), Text, TextStyle, PasswordRange));
			Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, TextStyle, FTextRange(PasswordRange.EndIndex, Text->Len())));
			TArray<FTextLayout::FNewLineData> Lines;
			Lines.Emplace(Text, MoveTemp(Runs));
			LayoutLines(Layout, MoveTemp(Lines), Justification, 1.0f, InWrapWidth);
		};

		// A wrapping width a little past the bullet of the password's last space
		// (less than the next word) ends the first line there
		LayOut(*ReferenceLayout, ETextJustify::Left, 1000.0f);
		const float LineWrapWidth = ReferenceLayout->GetLocationAt(FTextLocation(0, PasswordRange.EndIndex), false).X + 12.0f;
		const double PasswordWidth = ReferenceLayout->GetLocationAt(FTextLocation(0, PasswordRange.EndIndex), false).X - ReferenceLayout->GetLocationAt(FTextLocation(0, PasswordRange.BeginIndex), false).X;
		LayOut(*TextLayout, ETextJustify::Justify, LineWrapWidth);
		const FLineView& LineView = TextLayout->GetLineViews()[0];
		if (!TestEqual(TEXT("The first line ends after the password"), LineView.Range.EndIndex, PasswordRange.EndIndex)
			|| !TestFalse(TEXT("The first line is stretched"), LineView.BlockJustificationExpansions.IsEmpty()))
		{
			return;
		}

		// The caret after the last space is on the next line, so measure the space's bullet by its block
		const int32 LastSpaceBlockIndex = FindBlockIndex(LineView, PasswordRange.EndIndex - 1);
		if (TestTrue(TEXT("The password, its last space included, is one block"), LastSpaceBlockIndex != INDEX_NONE && LineView.Blocks[LastSpaceBlockIndex]->GetTextRange() == PasswordRange))
		{
			const TSharedRef<ILayoutBlock>& PasswordBlock = LineView.Blocks[LastSpaceBlockIndex];
			TestEqual(TEXT("The bullet of the password's last space ends at the wrapping width"), PasswordBlock->GetLocation().X + LineView.GetBlockDisplayWidth(LastSpaceBlockIndex), LineWrapWidth, Tolerance);
			TestEqual(TEXT("The password is not stretched"), GetExpansion(LineView, LastSpaceBlockIndex), 0.0f);
		}

		// Clipped to the wrapping width, the password draws all of its bullets inside the clip
		const float ClipRight = TextLayout->GetLineViewHorizontalDisplayOffset(LineView) + LineWrapWidth;
		const TArray<TPair<double, double>> PasswordExtents = PaintPlainTextExtents(*TextLayout, FSlateRect(0.0f, 0.0f, ClipRight, LineView.Size.Y - 1.0f));
		double DrawnWidth = 0.0;
		for (const TPair<double, double>& Extent : PasswordExtents)
		{
			TestTrue(FString::Printf(TEXT("The bullets drawn from %.1f end inside the clip"), Extent.Key), Extent.Value <= static_cast<double>(ClipRight) + Tolerance);
			DrawnWidth += Extent.Value - Extent.Key;
		}
		TestEqual(TEXT("The bullets drawn inside the clip are as wide as the whole password"), DrawnWidth, PasswordWidth, static_cast<double>(Tolerance));
	});

#if WITH_FANCY_TEXT
	It("TreatsTheWhitespaceThatEndsALineInARigidRunAsTrailing", [this]()
	{
		// A hyperlink keeps the spaces between its words,
		// but a space it ends a soft-wrapped line with hangs past the edge like any other:
		// counting it as content would leave the last word short of the edge
		static const FTextBlockStyle TextStyle = MakeTextStyle();
		const FString Before = TEXT("Alpha beta gamma ");
		const FString RigidText = TEXT("delta epsilon ");
		const FString After = TEXT("zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau.");
		const FTextRange RigidRange(Before.Len(), Before.Len() + RigidText.Len());
		const int32 RigidContentEnd = RigidRange.EndIndex - 1;

		TArray<TPair<const TCHAR*, TFunction<TSharedRef<IRun>(const TSharedRef<FString>&)>>> RigidRuns;
		RigidRuns.Emplace(TEXT("Hyperlink"), [&RigidRange](const TSharedRef<FString>& Text) -> TSharedRef<IRun>
		{
			const FHyperlinkStyle& LinkStyle = FCoreStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
			return FSlateHyperlinkRun::Create(FRunInfo(), Text, LinkStyle, FSlateHyperlinkRun::FOnClick(), FSlateHyperlinkRun::FOnGenerateTooltip(), FSlateHyperlinkRun::FOnGetTooltipText(), RigidRange);
		});

		for (const TPair<const TCHAR*, TFunction<TSharedRef<IRun>(const TSharedRef<FString>&)>>& RigidRun : RigidRuns)
		{
			const TCHAR* What = RigidRun.Key;
			TSharedPtr<IRun> LastRigidRun;
			auto LayOut = [&](FTextLayout& Layout, const ETextJustify::Type Justification, const float InWrapWidth)
			{
				TSharedRef<FString> Text = MakeShared<FString>(Before + RigidText + After);
				LastRigidRun = RigidRun.Value(Text);
				TArray<TSharedRef<IRun>> Runs;
				Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, TextStyle, FTextRange(0, RigidRange.BeginIndex)));
				Runs.Add(LastRigidRun.ToSharedRef());
				Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, TextStyle, FTextRange(RigidRange.EndIndex, Text->Len())));
				TArray<FTextLayout::FNewLineData> Lines;
				Lines.Emplace(Text, MoveTemp(Runs));
				LayoutLines(Layout, MoveTemp(Lines), Justification, 1.0f, InWrapWidth);
			};

			// A wrapping width a little past the last word of the rigid run
			// (less than the next word) ends the first line with the run's trailing space
			LayOut(*ReferenceLayout, ETextJustify::Left, 1000.0f);
			const float LineWrapWidth = ReferenceLayout->GetLocationAt(FTextLocation(0, RigidContentEnd), false).X + 12.0f;
			LayOut(*TextLayout, ETextJustify::Justify, LineWrapWidth);
			const FLineView& LineView = TextLayout->GetLineViews()[0];
			if (!TestEqual(FString::Printf(TEXT("%s: the first line ends after the rigid run"), What), LineView.Range.EndIndex, RigidRange.EndIndex)
				|| !TestFalse(FString::Printf(TEXT("%s: the first line is stretched"), What), LineView.BlockJustificationExpansions.IsEmpty()))
			{
				continue;
			}

			const double LineLeft = TextLayout->GetLocationAt(FTextLocation(0, 0), false).X;
			const double ContentRight = TextLayout->GetLocationAt(FTextLocation(0, RigidContentEnd), false).X;
			TestEqual(FString::Printf(TEXT("%s: the last word of the rigid run ends at the wrapping width"), What), ContentRight - LineLeft, static_cast<double>(LineWrapWidth), static_cast<double>(Tolerance));

			const int32 ContentBlockIndex = FindBlockIndex(LineView, RigidRange.BeginIndex);
			if (TestTrue(FString::Printf(TEXT("%s: the words of the rigid run are one block"), What), ContentBlockIndex != INDEX_NONE && LineView.Blocks[ContentBlockIndex]->GetTextRange() == FTextRange(RigidRange.BeginIndex, RigidContentEnd)))
			{
				TestEqual(FString::Printf(TEXT("%s: the space between the words of the rigid run is not stretched"), What), GetExpansion(LineView, ContentBlockIndex), 0.0f);
			}
			const int32 TrailingBlockIndex = FindBlockIndex(LineView, RigidContentEnd);
			if (TestTrue(FString::Printf(TEXT("%s: the trailing space of the rigid run is a block of that run"), What), TrailingBlockIndex != INDEX_NONE && TrailingBlockIndex != ContentBlockIndex && &LineView.Blocks[TrailingBlockIndex]->GetRun().Get() == LastRigidRun.Get()))
			{
				TestEqual(FString::Printf(TEXT("%s: the trailing space of the rigid run is not stretched"), What), GetExpansion(LineView, TrailingBlockIndex), 0.0f);
			}
		}
	});

	It("KeepsHyperlinkRunsRigid", [this]()
	{
		// Each block of a hyperlink run is a widget sized to the block, which is what can be hovered and clicked.
		// A link is laid out as one piece of content, so all of it stays clickable,
		// while the whitespace around it stretches.
		static const FTextBlockStyle TextStyle = MakeTextStyle();
		const FHyperlinkStyle& LinkStyle = FCoreStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
		const FString LinkText = TEXT("jumps over");
		TArray<TSharedPtr<IRun>> LinkRuns;
		TArray<FTextRange> LinkRanges;
		auto MakeLinkLine = [&LinkStyle, &LinkText, &LinkRuns, &LinkRanges]() -> FTextLayout::FNewLineData
		{
			TSharedRef<FString> Text = MakeShared<FString>();
			TArray<TSharedRef<IRun>> Runs;
			LinkRuns.Reset();
			LinkRanges.Reset();
			auto AddTextRun = [&Text, &Runs](const TCHAR* RunText)
			{
				const int32 BeginIndex = Text->Len();
				Text->Append(RunText);
				Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, TextStyle, FTextRange(BeginIndex, Text->Len())));
			};
			for (int32 Repeat = 0; Repeat < 6; ++Repeat)
			{
				AddTextRun(TEXT("The quick brown fox "));
				const int32 LinkBegin = Text->Len();
				Text->Append(LinkText);
				LinkRanges.Emplace(LinkBegin, Text->Len());
				LinkRuns.Add(FSlateHyperlinkRun::Create(FRunInfo(), Text, LinkStyle, FSlateHyperlinkRun::FOnClick(), FSlateHyperlinkRun::FOnGenerateTooltip(), FSlateHyperlinkRun::FOnGetTooltipText(), LinkRanges.Last()));
				Runs.Add(LinkRuns.Last().ToSharedRef());
				AddTextRun((Repeat < 5) ? TEXT(" the lazy dog. ") : TEXT(" the lazy dog."));
			}
			return FTextLayout::FNewLineData(Text, MoveTemp(Runs));
		};

		TArray<FTextLayout::FNewLineData> Lines;
		Lines.Add(MakeLinkLine());
		LayoutLines(*TextLayout, MoveTemp(Lines), ETextJustify::Justify);
		const TArray<FLineView>& LineViews = TextLayout->GetLineViews();
		if (!TestTrue(TEXT("The text wraps"), LineViews.Num() >= 2))
		{
			return;
		}

		int32 NumWholeLinks = 0;
		for (int32 LineViewIndex = 0; LineViewIndex + 1 < LineViews.Num(); ++LineViewIndex)
		{
			const FLineView& LineView = LineViews[LineViewIndex];
			TestFalse(FString::Printf(TEXT("Line %d is stretched"), LineViewIndex), LineView.BlockJustificationExpansions.IsEmpty());
			TestBlocksAreContiguous(FString::Printf(TEXT("Line %d"), LineViewIndex), LineView, PreciseTolerance);

			for (int32 LinkIndex = 0; LinkIndex < LinkRanges.Num(); ++LinkIndex)
			{
				const FTextRange& LinkRange = LinkRanges[LinkIndex];
				if (LinkRange.BeginIndex < LineView.Range.BeginIndex || LinkRange.EndIndex > GetContentEnd(*TextLayout->GetLineModels()[0].Text, LineView.Range))
				{
					continue;
				}
				++NumWholeLinks;
				TArray<int32> LinkBlockIndices;
				for (int32 BlockIndex = 0; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
				{
					if (LinkRange.Contains(LineView.Blocks[BlockIndex]->GetTextRange().BeginIndex))
					{
						LinkBlockIndices.Add(BlockIndex);
						TestTrue(FString::Printf(TEXT("Line %d: block %d is the link's"), LineViewIndex, BlockIndex), &LineView.Blocks[BlockIndex]->GetRun().Get() == LinkRuns[LinkIndex].Get());
					}
				}
				if (TestEqual(FString::Printf(TEXT("Line %d: the link at %d is one block"), LineViewIndex, LinkRange.BeginIndex), LinkBlockIndices.Num(), 1))
				{
					const int32 LinkBlockIndex = LinkBlockIndices[0];
					TestTrue(FString::Printf(TEXT("Line %d: the block of the link at %d holds all of it"), LineViewIndex, LinkRange.BeginIndex), LineView.Blocks[LinkBlockIndex]->GetTextRange() == LinkRange);
					TestEqual(FString::Printf(TEXT("Line %d: the link at %d is not stretched, so its widget covers it"), LineViewIndex, LinkRange.BeginIndex),
						LineView.GetBlockDisplayWidth(LinkBlockIndex), LineView.Blocks[LinkBlockIndex]->GetBlockSize().X);
				}
			}
		}
		TestTrue(TEXT("A stretched line holds a whole link"), NumWholeLinks > 0);
	});
#endif // WITH_FANCY_TEXT
}

#endif // WITH_DEV_AUTOMATION_TESTS
