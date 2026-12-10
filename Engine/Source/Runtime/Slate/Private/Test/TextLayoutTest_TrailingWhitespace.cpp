// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextLayoutTestCommon.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SlateCore::Tests::Private::TrailingWhitespace
{
	/** A Latin sentence with two Hebrew words, each of which wraps onto a line of its own at the default wrapping width */
	static const FString MixedText =
		TEXT("Your rival is: \u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD and friends are here");
	/** A Hebrew sentence ending in Latin words, which wrap onto lines without Hebrew at the default wrapping width */
	static const FString RightToLeftWithLatinText =
		TEXT("\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD hello world and friends");
	static const FString LatinText = TEXT("The quick brown fox jumps over the lazy dog.");
	static const FString HebrewText =
		TEXT("\u05D4\u05E9\u05D5\u05E2\u05DC \u05D4\u05D7\u05D5\u05DD \u05D4\u05DE\u05D4\u05D9\u05E8 ")
		TEXT("\u05E7\u05D5\u05E4\u05E5 \u05DE\u05E2\u05DC \u05D4\u05DB\u05DC\u05D1 \u05D4\u05E2\u05E6\u05DC\u05DF.");

	static const float DefaultWrappingWidth = 80.0f;

	/** Set explicitly so the base direction doesn't depend on Slate.DefaultTextFlowDirection or on bidi detection */
	inline ETextFlowDirection GetFlowDirection(const FString& Text)
	{
		return Text == RightToLeftWithLatinText || Text == HebrewText
			? ETextFlowDirection::RightToLeft
			: ETextFlowDirection::LeftToRight;
	}

	inline FTextBlockStyle MakeTextStyle()
	{
		return FTextBlockStyle().SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 12));
	}

	/** Exposes the protected display offset so tests can check where wrapped lines are placed */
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

	struct FWrappedLine
	{
		float Offset = 0.0f;
		float Width = 0.0f;
		float JustificationWidth = 0.0f;
		/** Whether the line is stretched by ETextJustify::Justify */
		bool bStretched = false;
		/** Whether the line has content (blocks that are not only whitespace) of both directions */
		bool bMixesDirections = false;
		/**
		 * Where the visible content of the line (its blocks that are not only whitespace) starts and ends,
		 * in display space
		 */
		float InkLeft = 0.0f;
		float InkRight = 0.0f;
		TextBiDi::ETextDirection FirstBlockDirection = TextBiDi::ETextDirection::LeftToRight;
		TextBiDi::ETextDirection LastBlockDirection = TextBiDi::ETextDirection::LeftToRight;
		/** The direction of the block holding the line's last logical character, whose text the trailing whitespace ends */
		TextBiDi::ETextDirection LastLogicalBlockDirection = TextBiDi::ETextDirection::LeftToRight;
		/** The line's text, blocks and widths, for failure messages */
		FString Description;
	};

	struct FWrappedLayout
	{
		TArray<FWrappedLine> Lines;
		/** The width lines are aligned within: the wrapping width, or the draw width when that is wider */
		float AlignmentWidth = 0.0f;
	};

	struct FLayoutParams
	{
		ETextShapingMethod Shaping = ETextShapingMethod::FullShaping;
		/** Unset: GetFlowDirection of the text */
		TOptional<ETextFlowDirection> FlowDirection;
		float WrappingWidth = DefaultWrappingWidth;
	};

	/** The block with the largest end index, a non-empty one on ties, as FTextLayout picks it */
	inline int32 FindLastLogicalBlockIndex(const FTextLayout::FLineView& LineView)
	{
		int32 LastLogicalBlockIndex = 0;
		for (int32 BlockIndex = 1; BlockIndex < LineView.Blocks.Num(); ++BlockIndex)
		{
			const FTextRange BlockRange = LineView.Blocks[BlockIndex]->GetTextRange();
			const FTextRange LastLogicalRange = LineView.Blocks[LastLogicalBlockIndex]->GetTextRange();
			if (BlockRange.EndIndex > LastLogicalRange.EndIndex
				|| (BlockRange.EndIndex == LastLogicalRange.EndIndex
					&& LastLogicalRange.IsEmpty() && !BlockRange.IsEmpty()))
			{
				LastLogicalBlockIndex = BlockIndex;
			}
		}
		return LastLogicalBlockIndex;
	}

	inline const TCHAR* DescribeDirection(const TextBiDi::ETextDirection Direction)
	{
		return Direction == TextBiDi::ETextDirection::RightToLeft ? TEXT("RTL") : TEXT("LTR");
	}

	inline FString DescribeLine(const FString& Text, const FTextLayout::FLineView& LineView, const FWrappedLine& Line)
	{
		FString Description = FString::Printf(TEXT("\"%s\" Width %.2f JustificationWidth %.2f Offset %.2f, blocks:"),
			*Text.Mid(LineView.Range.BeginIndex, LineView.Range.Len()), Line.Width, Line.JustificationWidth, Line.Offset);
		for (const TSharedRef<ILayoutBlock>& Block : LineView.Blocks)
		{
			const FTextRange BlockRange = Block->GetTextRange();
			Description += FString::Printf(TEXT(" [%d,%d) %s \"%s\""), BlockRange.BeginIndex, BlockRange.EndIndex,
				DescribeDirection(Block->GetTextContext().TextDirection), *Text.Mid(BlockRange.BeginIndex, BlockRange.Len()));
		}
		return Description;
	}

	inline FWrappedLayout LayOutWrapped(SWidget* Owner, const FString& Text, const ETextJustify::Type Justification,
		const FLayoutParams& Params = FLayoutParams())
	{
		static const FTextBlockStyle TextStyle = MakeTextStyle();

		TSharedRef<FTestTextLayout> TextLayout = FTestTextLayout::Create(Owner);
		TextLayout->SetTextShapingMethod(Params.Shaping);
		TextLayout->SetTextFlowDirection(Params.FlowDirection.Get(GetFlowDirection(Text)));
		TextLayout->SetJustification(Justification);
		TextLayout->SetWrappingWidth(Params.WrappingWidth);
		TextLayout->SetVisibleSize(FVector2f(Params.WrappingWidth, 100.0f));
		TextLayout->AddLine(CreateBasicNewLineData(MakeShared<FString>(Text), &TextStyle));
		TextLayout->UpdateLayout();

		FWrappedLayout Layout;
		Layout.AlignmentWidth = FMath::Max(Params.WrappingWidth, FVector2f(TextLayout->GetDrawSize()).X);
		for (const FTextLayout::FLineView& LineView : TextLayout->GetLineViews())
		{
			FWrappedLine& Line = Layout.Lines.AddDefaulted_GetRef();
			Line.Offset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
			Line.Width = LineView.Size.X;
			Line.JustificationWidth = LineView.JustificationWidth;
			Line.bStretched = !LineView.BlockJustificationExpansions.IsEmpty();
			Line.InkLeft = MAX_flt;
			Line.InkRight = -MAX_flt;
			TOptional<TextBiDi::ETextDirection> ContentDirection;
			for (const TSharedRef<ILayoutBlock>& Block : LineView.Blocks)
			{
				const FTextRange BlockRange = Block->GetTextRange();
				if (!Text.Mid(BlockRange.BeginIndex, BlockRange.Len()).TrimStartAndEnd().IsEmpty())
				{
					const TextBiDi::ETextDirection BlockDirection = Block->GetTextContext().TextDirection;
					Line.bMixesDirections |= ContentDirection.IsSet() && ContentDirection.GetValue() != BlockDirection;
					ContentDirection = BlockDirection;
					Line.InkLeft = FMath::Min(Line.InkLeft, Line.Offset + Block->GetLocation().X);
					Line.InkRight = FMath::Max(Line.InkRight, Line.Offset + Block->GetLocation().X + Block->GetBlockSize().X);
				}
			}
			Line.FirstBlockDirection = LineView.Blocks[0]->GetTextContext().TextDirection;
			Line.LastBlockDirection = LineView.Blocks.Last()->GetTextContext().TextDirection;
			Line.LastLogicalBlockDirection =
				LineView.Blocks[FindLastLogicalBlockIndex(LineView)]->GetTextContext().TextDirection;
			Line.Description = DescribeLine(Text, LineView, Line);
		}
		return Layout;
	}
}

BEGIN_DEFINE_SPEC(FTextLayoutTrailingWhitespace, "Slate.Core.Text.TextLayout.TrailingWhitespace",
	EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)
	using FWrappedLine = UE::SlateCore::Tests::Private::TrailingWhitespace::FWrappedLine;
	using FWrappedLayout = UE::SlateCore::Tests::Private::TrailingWhitespace::FWrappedLayout;

	static constexpr float Tolerance = 0.01f;

	TSharedPtr<SBox> ParentWidget;

	/** The visible content of every line starts at the left edge: only trailing whitespace on the left is left of it */
	void TestStartsAtTheLeftEdge(const FString& What, const FWrappedLayout& Layout, bool bTrailingWhitespaceOnTheLeft);
	/** The visible content of every line ends at the right edge: only trailing whitespace on the right passes it */
	void TestEndsAtTheRightEdge(const FString& What, const FWrappedLayout& Layout, bool bTrailingWhitespaceOnTheRight);
	bool TestWraps(const FString& What, const FWrappedLayout& Layout);
	/** Some line that ends at a soft wrap is stretched, so the alignment is not only that of unstretched lines */
	void TestSomeWrappedLineIsStretched(const FString& What, const FWrappedLayout& Layout);
	/**
	 * The visible content of every stretched line, measured from its blocks,
	 * spans the wrapping width from the paragraph's start edge
	 */
	void TestStretchedInkSpansTheWidth(const FString& What, const FWrappedLayout& Layout, float WrappingWidth, bool bStartsOnTheRight);
	/**
	 * Some line that ends at a soft wrap has an edge block whose direction differs from that of its last logical block.
	 * Only such lines tell whether the trailing whitespace is placed by the edge block or by the last logical block.
	 */
	void TestSomeWrappedLineHasAnEdgeBlockOfTheOtherDirection(const FString& What, const FWrappedLayout& Layout,
		TextBiDi::ETextDirection FWrappedLine::* EdgeBlockDirection);
END_DEFINE_SPEC(FTextLayoutTrailingWhitespace)

bool FTextLayoutTrailingWhitespace::TestWraps(const FString& What, const FWrappedLayout& Layout)
{
	return TestTrue(FString::Printf(TEXT("%s: the text wraps onto several lines"), *What), Layout.Lines.Num() > 1);
}

void FTextLayoutTrailingWhitespace::TestSomeWrappedLineIsStretched(const FString& What, const FWrappedLayout& Layout)
{
	bool bFound = false;
	for (int32 LineIndex = 0; LineIndex + 1 < Layout.Lines.Num(); ++LineIndex)
	{
		bFound |= Layout.Lines[LineIndex].bStretched;
	}
	TestTrue(FString::Printf(TEXT("%s: some wrapped line is stretched"), *What), bFound);
}

void FTextLayoutTrailingWhitespace::TestStretchedInkSpansTheWidth(const FString& What, const FWrappedLayout& Layout, float WrappingWidth, bool bStartsOnTheRight)
{
	for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
	{
		const FWrappedLine& Line = Layout.Lines[LineIndex];
		if (Line.bStretched)
		{
			TestEqual(FString::Printf(TEXT("%s: line %d content starts at the paragraph's start edge"), *What, LineIndex),
				bStartsOnTheRight ? Line.InkRight : Line.InkLeft, bStartsOnTheRight ? Layout.AlignmentWidth : 0.0f, Tolerance);
			TestEqual(FString::Printf(TEXT("%s: line %d content spans the wrapping width"), *What, LineIndex), Line.InkRight - Line.InkLeft, WrappingWidth, Tolerance);
		}
	}
}

void FTextLayoutTrailingWhitespace::TestSomeWrappedLineHasAnEdgeBlockOfTheOtherDirection(const FString& What,
	const FWrappedLayout& Layout, TextBiDi::ETextDirection FWrappedLine::* EdgeBlockDirection)
{
	bool bFound = false;
	for (int32 LineIndex = 0; LineIndex + 1 < Layout.Lines.Num(); ++LineIndex)
	{
		const FWrappedLine& Line = Layout.Lines[LineIndex];
		bFound |= Line.*EdgeBlockDirection != Line.LastLogicalBlockDirection;
	}

	if (!TestTrue(What, bFound))
	{
		for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
		{
			AddInfo(FString::Printf(TEXT("Line %d: %s"), LineIndex, *Layout.Lines[LineIndex].Description));
		}
	}
}

void FTextLayoutTrailingWhitespace::TestStartsAtTheLeftEdge(
	const FString& What, const FWrappedLayout& Layout, bool bTrailingWhitespaceOnTheLeft)
{
	if (TestWraps(What, Layout))
	{
		for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
		{
			const FWrappedLine& Line = Layout.Lines[LineIndex];
			const float TrailingWhitespaceWidth =
				bTrailingWhitespaceOnTheLeft ? Line.Width - Line.JustificationWidth : 0.0f;
			TestEqual(FString::Printf(TEXT("%s: line %d"), *What, LineIndex),
				Line.Offset + TrailingWhitespaceWidth, 0.0f, Tolerance);
		}
	}
}

void FTextLayoutTrailingWhitespace::TestEndsAtTheRightEdge(
	const FString& What, const FWrappedLayout& Layout, bool bTrailingWhitespaceOnTheRight)
{
	if (TestWraps(What, Layout))
	{
		for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
		{
			const FWrappedLine& Line = Layout.Lines[LineIndex];
			const float VisibleWidth = bTrailingWhitespaceOnTheRight ? Line.JustificationWidth : Line.Width;
			TestEqual(FString::Printf(TEXT("%s: line %d"), *What, LineIndex),
				Line.Offset + VisibleWidth, Layout.AlignmentWidth, Tolerance);
		}
	}
}

void FTextLayoutTrailingWhitespace::Define()
{
	using namespace UE::SlateCore::Tests::Private::TrailingWhitespace;

	BeforeEach([this]()
	{
		ParentWidget = SNew(SBox);
	});

	AfterEach([this]()
	{
		ParentWidget.Reset();
	});

	It("StartsRightToLeftWordsOfALeftToRightParagraphAtTheLeftEdge", [this]()
	{
		// Bidirectional analysis runs on each wrapped line, so the space ending a Hebrew word's line takes the paragraph's
		// left-to-right direction: the line starts with a right-to-left block, but its trailing space is on its right.
		const FWrappedLayout Left = LayOutWrapped(ParentWidget.Get(), MixedText, ETextJustify::Left);
		TestSomeWrappedLineHasAnEdgeBlockOfTheOtherDirection(
			TEXT("Some wrapped line starts with a block of the other direction than its last logical block"),
			Left, &FWrappedLine::FirstBlockDirection);
		TestStartsAtTheLeftEdge(TEXT("Left"), Left, false);
		TestStartsAtTheLeftEdge(TEXT("InvariantLeft"),
			LayOutWrapped(ParentWidget.Get(), MixedText, ETextJustify::InvariantLeft), false);
	});

	It("EndsLatinLinesOfARightToLeftParagraphAtTheRightEdge", [this]()
	{
		// Bidirectional analysis runs on each wrapped line, so the space after "world" takes the paragraph's
		// right-to-left direction: the line ends with a left-to-right block, but its trailing space is on its left.
		const FWrappedLayout InvariantRight =
			LayOutWrapped(ParentWidget.Get(), RightToLeftWithLatinText, ETextJustify::InvariantRight);
		TestSomeWrappedLineHasAnEdgeBlockOfTheOtherDirection(
			TEXT("Some wrapped line ends with a block of the other direction than its last logical block"),
			InvariantRight, &FWrappedLine::LastBlockDirection);
		TestEndsAtTheRightEdge(TEXT("InvariantRight"), InvariantRight, false);
		TestEndsAtTheRightEdge(TEXT("Left"),
			LayOutWrapped(ParentWidget.Get(), RightToLeftWithLatinText, ETextJustify::Left), false);
	});

#if UE_ENABLE_ICU // Without ICU, bidirectional analysis and line breaking only know left-to-right text and spaces
	It("StartsMixedDirectionLinesOfAJustifiedParagraphAtTheLeftEdge", [this]()
	{
		// Stretched lines span the whole width, and the lines that are not stretched align like Left.
		// The default width puts each Hebrew word on a line of its own,
		// so widen it until a stretched line holds both directions.
		FLayoutParams Params;
		FWrappedLayout Justify;
		for (float WrappingWidth = DefaultWrappingWidth; WrappingWidth <= 4.0f * DefaultWrappingWidth; WrappingWidth += 10.0f)
		{
			Params.WrappingWidth = WrappingWidth;
			Justify = LayOutWrapped(ParentWidget.Get(), MixedText, ETextJustify::Justify, Params);
			if (Justify.Lines.ContainsByPredicate([](const FWrappedLine& Line) { return Line.bStretched && Line.bMixesDirections; }))
			{
				break;
			}
		}
		TestTrue(TEXT("Justify: a stretched line holds text of both directions"), Justify.Lines.ContainsByPredicate([](const FWrappedLine& Line) { return Line.bStretched && Line.bMixesDirections; }));
		TestStartsAtTheLeftEdge(TEXT("Justify"), Justify, false);
		TestStretchedInkSpansTheWidth(TEXT("Justify"), Justify, Params.WrappingWidth, false);
	});

	It("EndsLatinLinesOfAJustifiedRightToLeftParagraphAtTheRightEdge", [this]()
	{
		// A stretched line measures up to the far edge of its content whichever side its trailing whitespace is on
		const FWrappedLayout Justify = LayOutWrapped(ParentWidget.Get(), RightToLeftWithLatinText, ETextJustify::Justify);
		TestSomeWrappedLineIsStretched(TEXT("Justify"), Justify);
		TestEndsAtTheRightEdge(TEXT("Justify"), Justify, false);
		TestStretchedInkSpansTheWidth(TEXT("Justify"), Justify, DefaultWrappingWidth, true);
	});
#endif

	// Guard: the trailing space of these lines is on their left.
	It("StartsLatinLinesOfARightToLeftParagraphAtTheLeftEdge", [this]()
	{
		TestStartsAtTheLeftEdge(TEXT("InvariantLeft"),
			LayOutWrapped(ParentWidget.Get(), RightToLeftWithLatinText, ETextJustify::InvariantLeft), true);
		TestStartsAtTheLeftEdge(TEXT("Right"),
			LayOutWrapped(ParentWidget.Get(), RightToLeftWithLatinText, ETextJustify::Right), true);
	});

	// Guard: without bidirectional analysis every block is left-to-right,
	// so trailing spaces stay on the right whatever the paragraph's direction.
	It("KeepsTrailingSpacesOnTheRightWithKerningOnlyShaping", [this]()
	{
		FLayoutParams Params;
		Params.Shaping = ETextShapingMethod::KerningOnly;
		Params.FlowDirection = ETextFlowDirection::RightToLeft;
		TestEndsAtTheRightEdge(TEXT("InvariantRight"),
			LayOutWrapped(ParentWidget.Get(), LatinText, ETextJustify::InvariantRight, Params), true);
		TestEndsAtTheRightEdge(TEXT("Left"),
			LayOutWrapped(ParentWidget.Get(), MixedText, ETextJustify::Left, Params), true);
		TestStartsAtTheLeftEdge(TEXT("InvariantLeft"),
			LayOutWrapped(ParentWidget.Get(), MixedText, ETextJustify::InvariantLeft, Params), false);
	});

	// Guard: every line of a left-to-right paragraph without right-to-left text has its trailing space on the right.
	It("KeepsTrailingSpacesOfALatinParagraphOnTheRight", [this]()
	{
		TestStartsAtTheLeftEdge(TEXT("Left"), LayOutWrapped(ParentWidget.Get(), LatinText, ETextJustify::Left), false);
		TestEndsAtTheRightEdge(TEXT("Right"), LayOutWrapped(ParentWidget.Get(), LatinText, ETextJustify::Right), true);
	});

	// Guard: every line of a right-to-left paragraph without Latin text has its trailing space on the left.
	// Left and Right follow the paragraph's direction, so Left puts its lines at the right edge.
	It("KeepsTrailingSpacesOfAHebrewParagraphOnTheLeft", [this]()
	{
		TestEndsAtTheRightEdge(TEXT("Left"), LayOutWrapped(ParentWidget.Get(), HebrewText, ETextJustify::Left), false);
		TestStartsAtTheLeftEdge(TEXT("Right"), LayOutWrapped(ParentWidget.Get(), HebrewText, ETextJustify::Right), true);
	});

	// Guard: Center places every line by its JustificationWidth, wherever its trailing space is.
	It("CentersMixedDirectionLinesWithoutTheirTrailingWhitespace", [this]()
	{
		const FWrappedLayout Center = LayOutWrapped(ParentWidget.Get(), MixedText, ETextJustify::Center);
		if (TestWraps(TEXT("Center"), Center))
		{
			for (int32 LineIndex = 0; LineIndex < Center.Lines.Num(); ++LineIndex)
			{
				const FWrappedLine& Line = Center.Lines[LineIndex];
				TestEqual(FString::Printf(TEXT("Center: line %d"), LineIndex),
					Line.Offset, (Center.AlignmentWidth - Line.JustificationWidth) * 0.5f, Tolerance);
			}
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
