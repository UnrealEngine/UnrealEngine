// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextLayoutTestCommon.h"
#include "Framework/Text/PlainTextLayoutMarshaller.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/SlateTextLayoutFactory.h"
#include "Input/HittestGrid.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Types/PaintArgs.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SlateTextBlockLayout.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SlateCore::Tests::Private::InvariantJustify
{
	static const FString LatinText = TEXT("The quick brown fox jumps over the lazy dog.");
	static const FString HebrewText =
		TEXT("\u05D4\u05E9\u05D5\u05E2\u05DC \u05D4\u05D7\u05D5\u05DD \u05D4\u05DE\u05D4\u05D9\u05E8 ")
		TEXT("\u05E7\u05D5\u05E4\u05E5 \u05DE\u05E2\u05DC \u05D4\u05DB\u05DC\u05D1 \u05D4\u05E2\u05E6\u05DC\u05DF.");

	/** Narrower than either text on one line, so a single line always overflows */
	static const float VisibleWidth = 80.0f;
	static const float VisibleHeight = 100.0f;
	static const float Tolerance = 0.01f;

	/** Set explicitly so the base direction doesn't depend on Slate.DefaultTextFlowDirection or on bidi detection */
	inline ETextFlowDirection GetFlowDirection(const FString& Text)
	{
		return Text == HebrewText ? ETextFlowDirection::RightToLeft : ETextFlowDirection::LeftToRight;
	}

	inline FTextBlockStyle MakeTextStyle()
	{
		return FTextBlockStyle().SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 12));
	}

	inline FPaintArgs MakePaintArgs(FHittestGrid& HittestGrid)
	{
		return FPaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
	}

	/**
	 * Paints Text on one line that overflows the visible width under the Ellipsis policy
	 * and returns the side the ellipsis is drawn from, NoOverflow when no shaped text carries an ellipsis.
	 */
	inline ETextOverflowDirection PaintEllipsisDirection(
		SWidget* Owner, const FString& Text, const ETextJustify::Type Justification)
	{
		static const FTextBlockStyle TextStyle = MakeTextStyle();

		TSharedRef<FSlateTextLayout> TextLayout = FSlateTextLayout::Create(Owner, TextStyle);
		TextLayout->SetTextShapingMethod(ETextShapingMethod::FullShaping);
		TextLayout->SetTextFlowDirection(GetFlowDirection(Text));
		TextLayout->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		TextLayout->SetJustification(Justification);
		TextLayout->SetVisibleSize(FVector2f(VisibleWidth, VisibleHeight));
		TextLayout->AddLine(CreateBasicNewLineData(MakeShared<FString>(Text), &TextStyle));
		TextLayout->UpdateLayout();

		const FVector2f PaintSize(VisibleWidth, VisibleHeight);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform());
		TextLayout->OnPaint(MakePaintArgs(HittestGrid), Geometry, Geometry.GetLayoutBoundingRect(),
			ElementList, 0, FWidgetStyle(), true);

		const auto& ShapedTextElements =
			ElementList.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_ShapedText)>();
		for (const FSlateShapedTextElement& Element : ShapedTextElements)
		{
			if (Element.OverflowArgs.OverflowDirection != ETextOverflowDirection::NoOverflow)
			{
				return Element.OverflowArgs.OverflowDirection;
			}
		}
		return ETextOverflowDirection::NoOverflow;
	}

	/** Horizontal scroll an FSlateTextBlockLayout chose when painting, and the width of its one unwrapped line */
	struct FNoWrapScroll
	{
		float Scroll = -1.0f;
		float LineWidth = -1.0f;
	};

	/** Lays out Text without wrapping in an FSlateTextBlockLayout narrower than the text and paints it */
	inline FNoWrapScroll PaintNoWrapScroll(SWidget* Owner, const FString& Text, const ETextJustify::Type Justification)
	{
		static const FTextBlockStyle TextStyle = MakeTextStyle();

		TSharedPtr<FSlateTextLayout> CreatedLayout;
		FSlateTextBlockLayout BlockLayout(Owner, TextStyle,
			TOptional<ETextShapingMethod>(ETextShapingMethod::FullShaping), TOptional<ETextFlowDirection>(GetFlowDirection(Text)),
			FCreateSlateTextLayout::CreateLambda([&CreatedLayout](SWidget* InOwner, const FTextBlockStyle& InStyle)
			{
				TSharedRef<FSlateTextLayout> NewLayout = FSlateTextLayout::Create(InOwner, InStyle);
				CreatedLayout = NewLayout;
				return NewLayout;
			}),
			FPlainTextLayoutMarshaller::Create(), nullptr);

		const FSlateTextBlockLayout::FWidgetDesiredSizeArgs DesiredSizeArgs(
			FText::FromString(Text), FText::GetEmpty(), 0.0f, false, ETextWrappingPolicy::DefaultWrapping,
			ETextTransformPolicy::None, FMargin(0.0f), 1.0f, Justification);
		BlockLayout.ComputeDesiredSize(DesiredSizeArgs, 1.0f);

		const FVector2f PaintSize(VisibleWidth, VisibleHeight);
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(PaintSize);
		FSlateWindowElementList ElementList(Window);
		FHittestGrid HittestGrid;
		const FGeometry Geometry = FGeometry::MakeRoot(PaintSize, FSlateLayoutTransform());
		BlockLayout.OnPaint(MakePaintArgs(HittestGrid), Geometry, Geometry.GetLayoutBoundingRect(),
			ElementList, 0, FWidgetStyle(), true);

		FNoWrapScroll Result;
		if (CreatedLayout.IsValid())
		{
			Result.Scroll = CreatedLayout->GetUnscaledScrollOffset().X;
			const TArray<FTextLayout::FLineView>& LineViews = CreatedLayout->GetLineViews();
			Result.LineWidth = LineViews.Num() == 1 ? LineViews[0].Size.X : -1.0f;
		}
		return Result;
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
		using FTextLayout::CalculateLineViewVisualJustification;

	private:
		explicit FTestTextLayout(SWidget* InOwner)
			: FSlateTextLayout(InOwner, MakeTextStyle(), false /* bLazyViewGeneration */)
		{
		}
	};

	/** Where each line of a soft-wrapped layout is placed, with the widths that placement is measured from */
	struct FWrappedLine
	{
		float Offset = 0.0f;
		float Width = 0.0f;
		float JustificationWidth = 0.0f;
	};

	struct FWrappedLayout
	{
		TArray<FWrappedLine> Lines;
		/** The width lines are aligned within: the visible width, or the draw width when that is wider */
		float AlignmentWidth = 0.0f;
	};

	/** Lays out Text soft-wrapped at VisibleWidth */
	inline FWrappedLayout LayOutWrapped(SWidget* Owner, const FString& Text, const ETextJustify::Type Justification)
	{
		static const FTextBlockStyle TextStyle = MakeTextStyle();

		TSharedRef<FTestTextLayout> TextLayout = FTestTextLayout::Create(Owner);
		TextLayout->SetTextShapingMethod(ETextShapingMethod::FullShaping);
		TextLayout->SetTextFlowDirection(GetFlowDirection(Text));
		TextLayout->SetJustification(Justification);
		TextLayout->SetWrappingWidth(VisibleWidth);
		TextLayout->SetVisibleSize(FVector2f(VisibleWidth, VisibleHeight));
		TextLayout->AddLine(CreateBasicNewLineData(MakeShared<FString>(Text), &TextStyle));
		TextLayout->UpdateLayout();

		FWrappedLayout Layout;
		Layout.AlignmentWidth = FMath::Max(VisibleWidth, FVector2f(TextLayout->GetDrawSize()).X);
		for (const FTextLayout::FLineView& LineView : TextLayout->GetLineViews())
		{
			const float Offset = TextLayout->GetLineViewHorizontalDisplayOffset(LineView);
			Layout.Lines.Add({ Offset, LineView.Size.X, LineView.JustificationWidth });
		}
		return Layout;
	}

	/** The visual justification of a layout of Text, and of each of its lines */
	struct FVisualJustifications
	{
		ETextJustify::Type Layout = ETextJustify::Left;
		TArray<ETextJustify::Type> Lines;
	};

	inline FVisualJustifications GetVisualJustifications(
		SWidget* Owner, const FString& Text, const ETextJustify::Type Justification)
	{
		static const FTextBlockStyle TextStyle = MakeTextStyle();

		TSharedRef<FTestTextLayout> TextLayout = FTestTextLayout::Create(Owner);
		TextLayout->SetTextShapingMethod(ETextShapingMethod::FullShaping);
		TextLayout->SetTextFlowDirection(GetFlowDirection(Text));
		TextLayout->SetJustification(Justification);
		TextLayout->SetWrappingWidth(VisibleWidth);
		TextLayout->SetVisibleSize(FVector2f(VisibleWidth, VisibleHeight));
		TextLayout->AddLine(CreateBasicNewLineData(MakeShared<FString>(Text), &TextStyle));
		TextLayout->UpdateLayout();

		FVisualJustifications Result;
		Result.Layout = TextLayout->GetVisualJustification();
		for (const FTextLayout::FLineView& LineView : TextLayout->GetLineViews())
		{
			Result.Lines.Add(TextLayout->CalculateLineViewVisualJustification(LineView));
		}
		return Result;
	}

	/** The visual justification of a layout that has no line views yet */
	inline ETextJustify::Type GetEmptyLayoutVisualJustification(SWidget* Owner, const ETextJustify::Type Justification)
	{
		TSharedRef<FTestTextLayout> TextLayout = FTestTextLayout::Create(Owner);
		TextLayout->SetJustification(Justification);
		return TextLayout->GetVisualJustification();
	}
}

BEGIN_DEFINE_SPEC(FTextLayoutInvariantJustify, "Slate.Core.Text.TextLayout.InvariantJustify",
	EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)
	TSharedPtr<SBox> ParentWidget;

	void TestEllipsisDirection(
		const FString& What, const FString& Text, ETextJustify::Type Justification, ETextOverflowDirection Expected);
	void TestVisualJustification(
		const FString& What, const FString& Text, ETextJustify::Type Justification, ETextJustify::Type Expected);
	void TestEmptyLayoutVisualJustification(
		const FString& What, ETextJustify::Type Justification, ETextJustify::Type Expected);
END_DEFINE_SPEC(FTextLayoutInvariantJustify)

void FTextLayoutInvariantJustify::TestEllipsisDirection(
	const FString& What, const FString& Text, ETextJustify::Type Justification, ETextOverflowDirection Expected)
{
	using namespace UE::SlateCore::Tests::Private::InvariantJustify;

	const ETextOverflowDirection Actual = PaintEllipsisDirection(ParentWidget.Get(), Text, Justification);
	TestEqual(What, static_cast<int32>(Actual), static_cast<int32>(Expected));
}

void FTextLayoutInvariantJustify::TestVisualJustification(
	const FString& What, const FString& Text, ETextJustify::Type Justification, ETextJustify::Type Expected)
{
	using namespace UE::SlateCore::Tests::Private::InvariantJustify;

	const FVisualJustifications Actual = GetVisualJustifications(ParentWidget.Get(), Text, Justification);
	TestEqual(FString::Printf(TEXT("%s: the layout"), *What),
		static_cast<int32>(Actual.Layout), static_cast<int32>(Expected));
	if (!TestTrue(FString::Printf(TEXT("%s: the text wraps onto several lines"), *What), Actual.Lines.Num() > 1))
	{
		return;
	}
	for (int32 LineIndex = 0; LineIndex < Actual.Lines.Num(); ++LineIndex)
	{
		TestEqual(FString::Printf(TEXT("%s: line %d"), *What, LineIndex),
			static_cast<int32>(Actual.Lines[LineIndex]), static_cast<int32>(Expected));
	}
}

void FTextLayoutInvariantJustify::TestEmptyLayoutVisualJustification(
	const FString& What, ETextJustify::Type Justification, ETextJustify::Type Expected)
{
	using namespace UE::SlateCore::Tests::Private::InvariantJustify;

	const ETextJustify::Type Actual = GetEmptyLayoutVisualJustification(ParentWidget.Get(), Justification);
	TestEqual(What, static_cast<int32>(Actual), static_cast<int32>(Expected));
}

void FTextLayoutInvariantJustify::Define()
{
	using namespace UE::SlateCore::Tests::Private::InvariantJustify;

	BeforeEach([this]()
	{
		ParentWidget = SNew(SBox);
	});

	AfterEach([this]()
	{
		ParentWidget.Reset();
	});

	Describe("SingleLineEllipsis", [this]()
	{
		It("DrawsTheEllipsisOfInvariantLeftLikeLeft", [this]()
		{
			TestEllipsisDirection(TEXT("Left draws the ellipsis at the right end"),
				LatinText, ETextJustify::Left, ETextOverflowDirection::LeftToRight);
			TestEllipsisDirection(TEXT("InvariantLeft draws the ellipsis at the right end"),
				LatinText, ETextJustify::InvariantLeft, ETextOverflowDirection::LeftToRight);
		});

		It("DrawsTheEllipsisOfInvariantRightLikeRight", [this]()
		{
			TestEllipsisDirection(TEXT("Right draws the ellipsis at the left end"),
				LatinText, ETextJustify::Right, ETextOverflowDirection::RightToLeft);
			TestEllipsisDirection(TEXT("InvariantRight draws the ellipsis at the left end"),
				LatinText, ETextJustify::InvariantRight, ETextOverflowDirection::RightToLeft);
		});

		It("KeepsThePhysicalSideOfInvariantJustificationInRightToLeftText", [this]()
		{
			TestEllipsisDirection(TEXT("Left follows the right-to-left paragraph"),
				HebrewText, ETextJustify::Left, ETextOverflowDirection::RightToLeft);
			TestEllipsisDirection(TEXT("InvariantLeft stays on the left"),
				HebrewText, ETextJustify::InvariantLeft, ETextOverflowDirection::LeftToRight);
			TestEllipsisDirection(TEXT("InvariantRight stays on the right"),
				HebrewText, ETextJustify::InvariantRight, ETextOverflowDirection::RightToLeft);
		});
	});

	Describe("NoWrapAutoScroll", [this]()
	{
		It("ScrollsInvariantRightToTheEndOfTheLine", [this]()
		{
			const FNoWrapScroll LeftToRight =
				PaintNoWrapScroll(ParentWidget.Get(), LatinText, ETextJustify::InvariantRight);
			TestTrue(TEXT("Left-to-right text overflows"), LeftToRight.LineWidth > VisibleWidth);
			TestEqual(TEXT("Left-to-right text scrolls until its end is at the right edge"),
				LeftToRight.Scroll, LeftToRight.LineWidth - VisibleWidth, Tolerance);

			const FNoWrapScroll RightToLeft =
				PaintNoWrapScroll(ParentWidget.Get(), HebrewText, ETextJustify::InvariantRight);
			TestTrue(TEXT("Right-to-left text overflows"), RightToLeft.LineWidth > VisibleWidth);
			TestEqual(TEXT("Right-to-left text scrolls until its right end is at the right edge"),
				RightToLeft.Scroll, RightToLeft.LineWidth - VisibleWidth, Tolerance);
		});

		// Guard: InvariantLeft never auto-scrolls, whatever the text's direction.
		It("DoesNotScrollInvariantLeft", [this]()
		{
			TestEqual(TEXT("Left-to-right text"),
				PaintNoWrapScroll(ParentWidget.Get(), LatinText, ETextJustify::InvariantLeft).Scroll, 0.0f, Tolerance);
			TestEqual(TEXT("Right-to-left text"),
				PaintNoWrapScroll(ParentWidget.Get(), HebrewText, ETextJustify::InvariantLeft).Scroll, 0.0f, Tolerance);
		});
	});

	Describe("SoftWrappedLines", [this]()
	{
		It("StartsLeftToRightInvariantLeftLinesAtTheLeftEdge", [this]()
		{
			const FWrappedLayout Layout = LayOutWrapped(ParentWidget.Get(), LatinText, ETextJustify::InvariantLeft);
			if (TestTrue(TEXT("The text wraps onto several lines"), Layout.Lines.Num() > 1))
			{
				for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
				{
					TestEqual(FString::Printf(TEXT("Line %d"), LineIndex),
						Layout.Lines[LineIndex].Offset, 0.0f, Tolerance);
				}
			}
		});

		It("EndsRightToLeftInvariantRightLinesAtTheRightEdge", [this]()
		{
			// The trailing space of a wrapped right-to-left line is on its left, so the whole line ends at the edge
			const FWrappedLayout Layout = LayOutWrapped(ParentWidget.Get(), HebrewText, ETextJustify::InvariantRight);
			if (TestTrue(TEXT("The text wraps onto several lines"), Layout.Lines.Num() > 1))
			{
				for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
				{
					const FWrappedLine& Line = Layout.Lines[LineIndex];
					TestEqual(FString::Printf(TEXT("Line %d"), LineIndex),
						Line.Offset + Line.Width, Layout.AlignmentWidth, Tolerance);
				}
			}
		});

		// Guard: centering is not part of the folding, and centers what is left once trailing whitespace is dropped.
		It("CentersLinesWithoutTheirTrailingWhitespace", [this]()
		{
			const FWrappedLayout Layout = LayOutWrapped(ParentWidget.Get(), LatinText, ETextJustify::Center);
			if (TestTrue(TEXT("The text wraps onto several lines"), Layout.Lines.Num() > 1))
			{
				for (int32 LineIndex = 0; LineIndex < Layout.Lines.Num(); ++LineIndex)
				{
					const FWrappedLine& Line = Layout.Lines[LineIndex];
					TestEqual(FString::Printf(TEXT("Line %d"), LineIndex),
						Line.Offset + Line.JustificationWidth * 0.5f, Layout.AlignmentWidth * 0.5f, Tolerance);
				}
			}
		});
	});

	Describe("VisualJustification", [this]()
	{
		It("FoldsInvariantToLeftOrRight", [this]()
		{
			TestVisualJustification(TEXT("InvariantLeft, left-to-right text"),
				LatinText, ETextJustify::InvariantLeft, ETextJustify::Left);
			TestVisualJustification(TEXT("InvariantRight, left-to-right text"),
				LatinText, ETextJustify::InvariantRight, ETextJustify::Right);
			TestVisualJustification(TEXT("InvariantLeft, right-to-left text"),
				HebrewText, ETextJustify::InvariantLeft, ETextJustify::Left);
			TestVisualJustification(TEXT("InvariantRight, right-to-left text"),
				HebrewText, ETextJustify::InvariantRight, ETextJustify::Right);
			TestVisualJustification(TEXT("Left, right-to-left text"),
				HebrewText, ETextJustify::Left, ETextJustify::Right);
		});

		// A line that Justify does not stretch is placed like Left:
		// at the left edge, or at the right edge in right-to-left text.
		It("FoldsJustifyToLeftOrRight", [this]()
		{
			TestVisualJustification(TEXT("Justify, left-to-right text"),
				LatinText, ETextJustify::Justify, ETextJustify::Left);
#if UE_ENABLE_ICU
			// Without ICU, bidirectional analysis finds no right-to-left text
			TestVisualJustification(TEXT("Justify, right-to-left text"),
				HebrewText, ETextJustify::Justify, ETextJustify::Right);
#endif
		});

		It("FoldsTheJustificationOfALayoutWithoutLines", [this]()
		{
			TestEmptyLayoutVisualJustification(TEXT("InvariantLeft"), ETextJustify::InvariantLeft, ETextJustify::Left);
			TestEmptyLayoutVisualJustification(
				TEXT("InvariantRight"), ETextJustify::InvariantRight, ETextJustify::Right);
			TestEmptyLayoutVisualJustification(TEXT("Justify"), ETextJustify::Justify, ETextJustify::Left);
			TestEmptyLayoutVisualJustification(TEXT("Center"), ETextJustify::Center, ETextJustify::Center);
			TestEmptyLayoutVisualJustification(TEXT("Right"), ETextJustify::Right, ETextJustify::Right);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
