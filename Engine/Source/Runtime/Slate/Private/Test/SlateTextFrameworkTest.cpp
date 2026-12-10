// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Text/CharRangeList.h"
#include "Framework/Text/ILineHighlighter.h"
#include "Framework/Text/IRunRenderer.h"
#include "Framework/Text/RichTextLayoutMarshaller.h"
#include "Framework/Text/RichTextMarkupProcessing.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/SlateTextRun.h"
#include "Widgets/Layout/SBox.h"

// Tests for the text framework (Framework/Text): character range filters, the rich text marshaller, hyperlink runs and
// the run renderer / line highlight ordering of FTextLayout, in states that used to crash or misbehave.

namespace UE::Slate::Test::TextFramework
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	class FTestHyperlinkRun : public FSlateHyperlinkRun
	{
	public:
		FTestHyperlinkRun(const TSharedRef<const FString>& InText, FOnClick InNavigateDelegate)
			: FSlateHyperlinkRun(FRunInfo(TEXT("a")), InText, FHyperlinkStyle::GetDefault(), MoveTemp(InNavigateDelegate), FOnGenerateTooltip(), FOnGetTooltipText())
		{
		}

		void Navigate()
		{
			OnNavigate();
		}
	};

	class FTestRunRenderer : public IRunRenderer
	{
	};

	class FTestLineHighlighter : public ILineHighlighter
	{
	};
}

// FCharRange::InitializeFromString read past the end of the string for a trailing range separator ("a-").
// The trailing '-' is now a literal minus sign, so the filter keeps restricting input instead of ending up empty (= no restriction).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateTextCharRangeListTrailingSeparatorTest, "Slate.Text.CharRangeList.TrailingRangeSeparator", UE::Slate::Test::TextFramework::TestFlags)
bool FSlateTextCharRangeListTrailingSeparatorTest::RunTest(const FString& Parameters)
{
	{
		FCharRangeList List;
		TestTrue(TEXT("\"a-\" is accepted"), List.InitializeFromString(TEXT("a-")));
		TestFalse(TEXT("\"a-\" is not an empty (unrestricted) list"), List.IsEmpty());
		TestTrue(TEXT("'a' is in \"a-\""), List.IsCharIncluded(TEXT('a')));
		TestTrue(TEXT("'-' is in \"a-\""), List.IsCharIncluded(TEXT('-')));
		TestFalse(TEXT("'b' is not in \"a-\""), List.IsCharIncluded(TEXT('b')));
	}
	{
		FCharRangeList List;
		TestTrue(TEXT("\"ab-cx-\" is accepted"), List.InitializeFromString(TEXT("ab-cx-")));
		TestTrue(TEXT("'c' is in \"ab-cx-\""), List.IsCharIncluded(TEXT('c')));
		TestTrue(TEXT("'x' is in \"ab-cx-\""), List.IsCharIncluded(TEXT('x')));
		TestTrue(TEXT("'-' is in \"ab-cx-\""), List.IsCharIncluded(TEXT('-')));
		TestFalse(TEXT("'d' is not in \"ab-cx-\""), List.IsCharIncluded(TEXT('d')));
	}
	{
		FCharRangeList List;
		TestTrue(TEXT("\"--\" is accepted"), List.InitializeFromString(TEXT("--")));
		TestTrue(TEXT("'-' is in \"--\""), List.IsCharIncluded(TEXT('-')));
		TestFalse(TEXT("',' is not in \"--\""), List.IsCharIncluded(TEXT(',')));
	}
	{
		FCharRangeList List;
		TestTrue(TEXT("\"a-c\" is still accepted"), List.InitializeFromString(TEXT("a-c")));
		TestTrue(TEXT("'b' is in \"a-c\""), List.IsCharIncluded(TEXT('b')));
		TestFalse(TEXT("'d' is not in \"a-c\""), List.IsCharIncluded(TEXT('d')));
	}
	return true;
}

// FRichTextLayoutMarshaller dereferenced a null decorator style set for named runs, and a null writer in GetText.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateTextRichTextMarshallerNullStyleSetTest, "Slate.Text.RichTextMarshaller.NullDecoratorStyleSet", UE::Slate::Test::TextFramework::TestFlags)
bool FSlateTextRichTextMarshallerNullStyleSetTest::RunTest(const FString& Parameters)
{
	TSharedRef<SBox> Owner = SNew(SBox);
	TSharedRef<FSlateTextLayout> Layout = FSlateTextLayout::Create(&Owner.Get(), FTextBlockStyle::GetDefault());
	TSharedRef<FRichTextLayoutMarshaller> Marshaller = FRichTextLayoutMarshaller::Create(FDefaultRichTextMarkupParser::GetStaticInstance(), nullptr, TArray<TSharedRef<ITextDecorator>>(), nullptr);

	Marshaller->SetText(TEXT("plain <Bold>bold</> text"), *Layout);
	TestEqual(TEXT("One line was created"), Layout->GetLineModels().Num(), 1);

	FString Text;
	Marshaller->GetText(Text, *Layout);
	FString LayoutText;
	Layout->GetAsText(LayoutText);
	TestFalse(TEXT("Some text is returned"), Text.IsEmpty());
	TestEqual(TEXT("Without a writer, the layout's text is returned"), Text, LayoutText);
	return true;
}

// FSlateHyperlinkRun::OnNavigate executed its navigate delegate without checking that it is bound.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateTextHyperlinkRunUnboundNavigateTest, "Slate.Text.HyperlinkRun.UnboundNavigateDelegate", UE::Slate::Test::TextFramework::TestFlags)
bool FSlateTextHyperlinkRunUnboundNavigateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::TextFramework;

	const TSharedRef<const FString> Text = MakeShared<const FString>(TEXT("link"));

	TSharedRef<FTestHyperlinkRun> Unbound = MakeShared<FTestHyperlinkRun>(Text, FSlateHyperlinkRun::FOnClick());
	Unbound->Navigate();

	int32 NumNavigations = 0;
	TSharedRef<FTestHyperlinkRun> Bound = MakeShared<FTestHyperlinkRun>(Text, FSlateHyperlinkRun::FOnClick::CreateLambda([&NumNavigations](const FSlateHyperlinkRun::FMetadata&) { ++NumNavigations; }));
	Bound->Navigate();
	TestEqual(TEXT("A bound delegate is still executed"), NumNavigations, 1);
	return true;
}

// FTextLayout::AddRunRenderer / AddLineHighlight inserted out-of-order entries one slot too early,
// breaking the ordering that the layout relies on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateTextTextLayoutRunRendererAndHighlightOrderTest, "Slate.Text.TextLayout.RunRendererAndHighlightOrder", UE::Slate::Test::TextFramework::TestFlags)
bool FSlateTextTextLayoutRunRendererAndHighlightOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::TextFramework;

	TSharedRef<SBox> Owner = SNew(SBox);
	TSharedRef<FSlateTextLayout> Layout = FSlateTextLayout::Create(&Owner.Get(), FTextBlockStyle::GetDefault());

	const TSharedRef<FString> Text = MakeShared<FString>(TEXT("0123456789abcdefghij"));
	TArray<TSharedRef<IRun>> Runs;
	Runs.Add(FSlateTextRun::Create(FRunInfo(), Text, FTextBlockStyle::GetDefault()));
	Layout->AddLine(FTextLayout::FNewLineData(Text, MoveTemp(Runs)));

	const TSharedRef<FTestRunRenderer> Renderer = MakeShared<FTestRunRenderer>();
	Layout->AddRunRenderer(FTextRunRenderer(0, FTextRange(0, 3), Renderer));
	Layout->AddRunRenderer(FTextRunRenderer(0, FTextRange(10, 15), Renderer));
	Layout->AddRunRenderer(FTextRunRenderer(0, FTextRange(5, 8), Renderer));

	const TSharedRef<FTestLineHighlighter> Highlighter = MakeShared<FTestLineHighlighter>();
	Layout->AddLineHighlight(FTextLineHighlight(0, FTextRange(0, 1), 1, Highlighter));
	Layout->AddLineHighlight(FTextLineHighlight(0, FTextRange(0, 1), 3, Highlighter));
	Layout->AddLineHighlight(FTextLineHighlight(0, FTextRange(0, 1), 2, Highlighter));

	const FTextLayout::FLineModel& LineModel = Layout->GetLineModels()[0];

	bool bRenderersSorted = LineModel.RunRenderers.Num() == 3;
	for (int32 Index = 1; bRenderersSorted && Index < LineModel.RunRenderers.Num(); ++Index)
	{
		bRenderersSorted = LineModel.RunRenderers[Index - 1].Range.EndIndex <= LineModel.RunRenderers[Index].Range.BeginIndex;
	}
	TestTrue(TEXT("Run renderers are ordered by range"), bRenderersSorted);

	bool bHighlightsSorted = LineModel.LineHighlights.Num() == 3;
	for (int32 Index = 1; bHighlightsSorted && Index < LineModel.LineHighlights.Num(); ++Index)
	{
		bHighlightsSorted = LineModel.LineHighlights[Index - 1].ZOrder <= LineModel.LineHighlights[Index].ZOrder;
	}
	TestTrue(TEXT("Line highlights are ordered by z-order"), bHighlightsSorted);

	if (bRenderersSorted)
	{
		// Laying out an out-of-order renderer list fails a check in CreateLineViewBlocks, so only do it when ordered.
		Layout->UpdateIfNeeded();
		TestTrue(TEXT("The line was laid out"), Layout->GetLineViews().Num() > 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
