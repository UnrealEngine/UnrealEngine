// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresubmitHubPicker.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float CardWidth = 370.f;
	constexpr float CardGap = 12.f;
	constexpr float MinCardWidth = 200.f;

	// sRGB, so the brushes show what is written here
	const FLinearColor CardColor = FLinearColor::FromSRGBColor(FColor(44, 49, 60));
	const FLinearColor RecommendedCardColor = FLinearColor::FromSRGBColor(FColor(38, 55, 82));
	const FLinearColor InsetColor = FLinearColor::FromSRGBColor(FColor(33, 37, 46));
	const FLinearColor AccentColor = FLinearColor::FromSRGBColor(FColor(110, 160, 225));
	const FLinearColor RankColor = FLinearColor::FromSRGBColor(FColor(150, 160, 185));
	const FLinearColor BadgeTextColor = FLinearColor::FromSRGBColor(FColor(24, 28, 36));
	const FLinearColor HeadingColor = FLinearColor::FromSRGBColor(FColor(236, 239, 244));
	const FLinearColor BodyColor = FLinearColor::FromSRGBColor(FColor(197, 204, 216));
	const FLinearColor CaptionColor = FLinearColor::FromSRGBColor(FColor(150, 159, 175));
	const FLinearColor StrongColor = FLinearColor::FromSRGBColor(FColor(134, 204, 158));
	const FLinearColor ModerateColor = FLinearColor::FromSRGBColor(FColor(236, 196, 120));
	const FLinearColor WeakColor = FLinearColor::FromSRGBColor(FColor(232, 150, 138));

	// White so each use tints it
	const FSlateRoundedBoxBrush CardBrush(FLinearColor(1.f, 1.f, 1.f, 1.f), 12.f);
	const FSlateRoundedBoxBrush InsetBrush(FLinearColor(1.f, 1.f, 1.f, 1.f), 8.f);
	const FSlateRoundedBoxBrush BadgeBrush(FLinearColor(1.f, 1.f, 1.f, 1.f), 10.f);
	const FSlateRoundedBoxBrush DotBrush(FLinearColor(1.f, 1.f, 1.f, 1.f), 4.f);

	TSharedRef<SWidget> MakeSectionTitle(const FString& InTitle)
	{
		return SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
			.ColorAndOpacity(CaptionColor)
			.Text(FText::FromString(InTitle));
	}

	// A labelled bar so the cards can be compared at a glance
	TSharedRef<SWidget> MakeMeter(const FString& InLabel, float InFraction, const FString& InValue, const FLinearColor& InColor)
	{
		const float Fraction = FMath::Clamp(InFraction, 0.f, 1.f);
		const FString& Value = InValue;

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont")).ColorAndOpacity(CaptionColor).Text(FText::FromString(InLabel))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont")).ColorAndOpacity(BodyColor).Text(FText::FromString(Value))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)
			[
				SNew(SBox).HeightOverride(6.f)
				[
					SNew(SBorder).BorderImage(&DotBrush).BorderBackgroundColor(InsetColor).Padding(0.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(FMath::Max(Fraction, KINDA_SMALL_NUMBER))
						[
							SNew(SBorder).BorderImage(&DotBrush).BorderBackgroundColor(InColor).Padding(0.f)
						]
						+ SHorizontalBox::Slot().FillWidth(FMath::Max(1.f - Fraction, KINDA_SMALL_NUMBER))
						[
							SNullWidget::NullWidget
						]
					]
				]
			];
	}

	TSharedRef<SWidget> MakeParagraph(const FString& InText, const FLinearColor& InColor)
	{
		return SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("NormalFont"))
			.ColorAndOpacity(InColor)
			.AutoWrapText(true)
			.Text(FText::FromString(InText));
	}
}

int32 FPresubmitHubPicker::ShowModal(const FHeader& InHeader, const TArray<FPresubmitHubPick>& InPicks, const TSharedPtr<SWindow>& InParent)
{
	int32 Chosen = INDEX_NONE;

	TSharedPtr<SWindow> Window = SNew(SWindow)
		.Title(FText::FromString(FString::Printf(TEXT("Preflight %s: Presubmit Hub suggestions"), *InHeader.Title)))
		.SizingRule(ESizingRule::Autosized)
		.AutoCenter(EAutoCenter::None)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	// Cards narrow to fit a small screen, and each scrolls on its own when its text is tall
	const FVector2f WorkArea = FSlateApplication::Get().GetPreferredWorkArea().GetSize();
	const int32 CardCount = FMath::Max(InPicks.Num(), 1);
	const float FitWidth = (static_cast<float>(WorkArea.X) - 120.f - (CardCount - 1) * CardGap) / CardCount;
	const float CardW = FMath::Clamp(FitWidth, MinCardWidth, CardWidth);
	const float CardsWidth = InPicks.Num() * CardW + FMath::Max(InPicks.Num() - 1, 0) * CardGap;
	const float MaxCardBodyHeight = FMath::Clamp(static_cast<float>(WorkArea.Y) - 400.f, 240.f, 560.f);

	// The note only holds while the hub lists SubmitTool's own pick first
	const bool bHasSubmitToolPick = !InPicks.IsEmpty() && InPicks[0].Source == TEXT("submittool-default");

	TSharedRef<SHorizontalBox> Cards = SNew(SHorizontalBox);
	for (int32 Index = 0; Index < InPicks.Num(); ++Index)
	{
		Cards->AddSlot()
			.AutoWidth()
			.Padding(Index == 0 ? 0.f : CardGap, 0.f, 0.f, 0.f)
			[
				MakeCard(InPicks[Index], Index + 1, CardW, MaxCardBodyHeight, [&Chosen, Index, &Window]()
					{
						Chosen = Index;
						Window->RequestDestroyWindow();
					})
			];
	}

	Window->SetContent(
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(18.f)
		[
			SNew(SVerticalBox)
			// Long text must not widen the window past the cards or push it off the screen
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 14.f)
			[
				SNew(SBox).MaxDesiredWidth(CardsWidth)[MakeHeader(InHeader)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 14.f)
			[
				SNew(SBox).MaxDesiredWidth(CardsWidth).Visibility(bHasSubmitToolPick ? EVisibility::Visible : EVisibility::Collapsed)
				[
					MakeRolloutNote()
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox)
				[
					Cards
				]
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.f, 14.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(SButton)
					.Text(FText::FromString(TEXT("I want a different template")))
					.ToolTipText(FText::FromString(TEXT("Opens Horde's preflight page with the default template selected, where you can change it.")))
					.OnClicked_Lambda([&Chosen, &Window]()
						{
							Chosen = OtherTemplate;
							Window->RequestDestroyWindow();
							return FReply::Handled();
						})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.Text(FText::FromString(TEXT("Cancel")))
					.OnClicked_Lambda([&Window]()
						{
							Window->RequestDestroyWindow();
							return FReply::Handled();
						})
				]
			]
		]);

	TSharedPtr<SWindow> Anchor = InParent;
	if (!Anchor.IsValid())
	{
		Anchor = FSlateApplication::Get().GetActiveTopLevelWindow();
	}

	if (Anchor.IsValid())
	{
		// Slate centres on the screen, so the window is placed over the middle of SubmitTool's own instead
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale());
		const FVector2f WindowSize = SWindow::ComputeWindowSizeForContent(Window->GetDesiredSize());
		Window->MoveWindowTo(Anchor->GetPositionInScreen() + (Anchor->GetSizeInScreen() - WindowSize) * 0.5f);
	}

	FSlateApplication::Get().AddModalWindow(Window.ToSharedRef(), Anchor);
	return Chosen;
}

TSharedRef<SWidget> FPresubmitHubPicker::MakeRolloutNote()
{
	return SNew(SBorder)
		.BorderImage(&InsetBrush)
		.BorderBackgroundColor(InsetColor)
		.Padding(FMargin(14.f, 10.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
			[
				SNew(SBox).WidthOverride(22.f).HeightOverride(22.f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Icons.Info")).ColorAndOpacity(AccentColor)
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("NormalFont"))
			.ColorAndOpacity(BodyColor)
			.AutoWrapText(true)
			.Text(FText::FromString(TEXT("Card 1 is SubmitTool's default for these files. During the initial rollout it is always listed first, even if another card shows stronger evidence.")))
			]
		];
}

TSharedRef<SWidget> FPresubmitHubPicker::MakeHeader(const FHeader& InHeader)
{
	const FString Facts = FString::Printf(TEXT("%s    %d shelved file%s"), *InHeader.Stream, InHeader.ShelvedFileCount, InHeader.ShelvedFileCount == 1 ? TEXT("") : TEXT("s"));
	int32 LineEnd = INDEX_NONE;
	const FString Description = InHeader.Description.FindChar(TEXT('\n'), LineEnd) ? InHeader.Description.Left(LineEnd) : InHeader.Description;

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16))
			.ColorAndOpacity(HeadingColor)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(FText::FromString(InHeader.Title))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.ColorAndOpacity(CaptionColor)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(FText::FromString(Facts))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.ColorAndOpacity(CaptionColor)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(FText::FromString(Description.TrimEnd()))
		];
}

TSharedRef<SWidget> FPresubmitHubPicker::MakeCard(const FPresubmitHubPick& InPick, int32 InDisplayRank, float InCardWidth, float InMaxBodyHeight, TFunction<void()> InOnLaunch)
{
	// The hub's source says whether SubmitTool's own rules chose it, so this follows its rules and not the card's position
	const bool bInRecommended = InPick.Source == TEXT("submittool-default");
	FString ConfidenceLabel;
	FSlateColor ConfidenceColor = FSlateColor::UseForeground();
	const bool bHasConfidence = DescribeConfidence(InPick, ConfidenceLabel, ConfidenceColor);

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);

	TSharedRef<SHorizontalBox> TopRow = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.BorderImage(&BadgeBrush)
			.BorderBackgroundColor(bInRecommended ? AccentColor : RankColor)
			.Padding(FMargin(9.f, 2.f))
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
				.ColorAndOpacity(BadgeTextColor)
				.Text(FText::AsNumber(InDisplayRank))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.ColorAndOpacity(bInRecommended ? AccentColor : CaptionColor)
			.Text(FText::FromString(GetSourceCaption(InPick.Source)))
		];

	Body->AddSlot().AutoHeight()[TopRow];

	Body->AddSlot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
			.ColorAndOpacity(HeadingColor)
			.AutoWrapText(true)
			.Text(FText::FromString(InPick.Name.IsEmpty() ? InPick.Template : InPick.Name))
		];

	Body->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.ColorAndOpacity(CaptionColor)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(FText::FromString(InPick.Template))
		];

	if (bHasConfidence)
	{
		Body->AddSlot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
			[
				SNew(SBorder)
				.BorderImage(&InsetBrush)
				.BorderBackgroundColor(InsetColor)
				.Padding(FMargin(12.f, 9.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).WidthOverride(8.f).HeightOverride(8.f)
						[
							SNew(SImage).Image(&DotBrush).ColorAndOpacity(ConfidenceColor)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(7.f, 0.f, 0.f, 0.f)
					[
						SNew(STextBlock).Font(FAppStyle::GetFontStyle("NormalFont")).ColorAndOpacity(ConfidenceColor).Text(FText::FromString(ConfidenceLabel))
					]
				]
			];
	}

	// The same two lines as the Presubmit Hub page: the score that ranked the pick, then the raw count
	if (InPick.Score >= 0.0)
	{
		const float Score = FMath::Clamp(static_cast<float>(InPick.Score), 0.f, 1.f);
		Body->AddSlot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
			[
				SNew(SBox)
				.ToolTipText(FText::FromString(GetScoreTooltip(InPick)))
				[
					MakeMeter(InPick.Rank == 1 ? TEXT("Agreement") : TEXT("Score"), Score, FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Score * 100.f)), AccentColor)
				]
			];
	}

	if (InPick.SimilarShelves > 0)
	{
		const float Share = static_cast<float>(InPick.RanShelves) / InPick.SimilarShelves;
		Body->AddSlot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				MakeMeter(FString::Printf(TEXT("%d of %d similar shelves"), InPick.RanShelves, InPick.SimilarShelves), Share, FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Share * 100.f)), RankColor)
			];
	}

	Body->AddSlot().AutoHeight().Padding(0.f, 14.f, 0.f, 4.f)[MakeSectionTitle(TEXT("WHY THIS PICK"))];

	if (!InPick.Reason.IsEmpty())
	{
		Body->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)[MakeParagraph(InPick.Reason, BodyColor)];
	}

	const FString EvidenceText = GetEvidenceText(InPick);
	if (!EvidenceText.IsEmpty())
	{
		Body->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)[MakeParagraph(EvidenceText, BodyColor)];
	}

	const FString ConfidenceMeaning = GetConfidenceMeaning(InPick);
	if (!ConfidenceMeaning.IsEmpty())
	{
		Body->AddSlot().AutoHeight()[MakeParagraph(ConfidenceMeaning, CaptionColor)];
	}

	if (!InPick.Changes.IsEmpty())
	{
		Body->AddSlot().AutoHeight().Padding(0.f, 14.f, 0.f, 4.f)[MakeSectionTitle(TEXT("OPTIONS THE HUB SETS"))];
	}

	for (const FString& Change : InPick.Changes)
	{
		Body->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(SBorder)
				.BorderImage(&InsetBrush)
				.BorderBackgroundColor(InsetColor)
				.Padding(FMargin(10.f, 8.f))
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(BodyColor)
					.AutoWrapText(true)
					.Text(FText::FromString(Change))
				]
			];
	}

	// The recommended pick gets the blue button the rest of SubmitTool uses for its main action
	const FName ButtonStyleName = bInRecommended ? FName("PrimaryButton") : FName("Button");

	return SNew(SBox)
		.WidthOverride(InCardWidth)
		[
			SNew(SBorder)
			.BorderImage(&CardBrush)
			.BorderBackgroundColor(bInRecommended ? RecommendedCardColor : CardColor)
			.Padding(18.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.f)
				[
					SNew(SBox).MaxDesiredHeight(InMaxBodyHeight)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()[Body]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 16.f, 0.f, 0.f)
				[
					SNew(SButton)
					.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(ButtonStyleName))
					.HAlign(HAlign_Center)
					.ContentPadding(FMargin(8.f, 5.f))
					.Text(FText::FromString(TEXT("Launch in Horde")))
					.OnClicked_Lambda([InOnLaunch]()
						{
							InOnLaunch();
							return FReply::Handled();
						})
				]
			]
		];
}

FString FPresubmitHubPicker::GetSourceCaption(const FString& InSource)
{
	if (InSource == TEXT("submittool-default"))
	{
		return TEXT("DEFAULT - SUBMITTOOL RULESET");
	}

	if (InSource == TEXT("knowledgebase"))
	{
		return TEXT("KNOWLEDGEBASE");
	}

	if (InSource == TEXT("team-rule"))
	{
		return TEXT("TEAM RULE");
	}

	return InSource.ToUpper();
}

FString FPresubmitHubPicker::GetEvidenceText(const FPresubmitHubPick& InPick)
{
	FString Text;
	if (InPick.MatchedFileCount > 0)
	{
		Text = FString::Printf(TEXT("SubmitTool's rule matched %d of the shelved files."), InPick.MatchedFileCount);
	}

	// Signals read "ext:.cpp", "path:Engine/Source" or "extpath:.cpp@Engine/Source"
	FString Kind;
	FString Value;
	if (InPick.Signal.Split(TEXT(":"), &Kind, &Value))
	{
		FString Pattern;
		if (Kind == TEXT("ext"))
		{
			Pattern = FString::Printf(TEXT("%s files"), *Value);
		}
		else if (Kind == TEXT("path"))
		{
			Pattern = FString::Printf(TEXT("files under %s"), *Value);
		}
		else if (Kind == TEXT("extpath"))
		{
			FString Extension;
			FString Path;
			Pattern = Value.Split(TEXT("@"), &Extension, &Path) ? FString::Printf(TEXT("%s files under %s"), *Extension, *Path) : Value;
		}

		if (!Pattern.IsEmpty())
		{
			if (!Text.IsEmpty())
			{
				Text += TEXT(" ");
			}

			Text += FString::Printf(TEXT("Strongest signal: %s"), *Pattern);
			Text += InPick.Lift > 0.0 ? FString::Printf(TEXT(", which fail %.1fx as often as the template's average."), InPick.Lift) : TEXT(".");
		}
	}

	return Text;
}

FString FPresubmitHubPicker::GetScoreTooltip(const FPresubmitHubPick& InPick)
{
	const int32 Percent = FMath::RoundToInt(static_cast<float>(InPick.Score) * 100.f);
	const int32 BasePercent = FMath::RoundToInt(static_cast<float>(InPick.BaseRate) * 100.f);
	if (InPick.Rank == 1)
	{
		return FString::Printf(TEXT("Agreement: engineers ran %s on %d%% (smoothed) of shelves with %s, %.2fx its usual %d%%. Shown for comparison; SubmitTool's rules choose #1, not this score."),
			InPick.Name.IsEmpty() ? *InPick.Template : *InPick.Name, Percent, *InPick.Signal, InPick.Lift, BasePercent);
	}

	return FString::Printf(TEXT("Score: smoothed rate on shelves with %s (%d of %d), %.2fx the template's usual rate; this is what ranked it #%d."),
		*InPick.Signal, InPick.RanShelves, InPick.SimilarShelves, InPick.Lift, InPick.Rank);
}

FString FPresubmitHubPicker::GetConfidenceMeaning(const FPresubmitHubPick& InPick)
{
	if (InPick.Source == TEXT("submittool-default"))
	{
		return TEXT("Agreement shows how well past runs back SubmitTool's pick. SubmitTool's rules choose it, not this score.");
	}

	return FString();
}

bool FPresubmitHubPicker::DescribeConfidence(const FPresubmitHubPick& InPick, FString& OutLabel, FSlateColor& OutColor)
{
	const auto Strength = [&OutLabel, &OutColor](const FString& InLevel, const TCHAR* InSuffix)
	{
		if (InLevel == TEXT("strong"))
		{
			OutLabel = FString::Printf(TEXT("Strong %s"), InSuffix);
			OutColor = StrongColor;
		}
		else if (InLevel == TEXT("moderate"))
		{
			OutLabel = FString::Printf(TEXT("Moderate %s"), InSuffix);
			OutColor = ModerateColor;
		}
		else if (InLevel == TEXT("weak"))
		{
			OutLabel = FString::Printf(TEXT("Weak %s"), InSuffix);
			OutColor = WeakColor;
		}
		else
		{
			return false;
		}

		return true;
	};

	// Without the hub's detail only its overall strong/moderate/weak is known
	if (!InPick.bHasDetail)
	{
		return Strength(InPick.Confidence, TEXT("evidence"));
	}

	// Labels follow the Presubmit Hub page: the first pick shows agreement, the rest show evidence
	if (InPick.Rank == 1)
	{
		if (InPick.AgreementLevel == TEXT("disagree"))
		{
			OutLabel = TEXT("Counts disagree");
			OutColor = WeakColor;
			return true;
		}

		if (InPick.AgreementLevel == TEXT("moderate"))
		{
			OutLabel = TEXT("Agreement");
			OutColor = ModerateColor;
			return true;
		}

		if (Strength(InPick.AgreementLevel, TEXT("agreement")))
		{
			return true;
		}

		OutLabel = TEXT("Rule-based - no data");
		OutColor = CaptionColor;
		return true;
	}

	if (!InPick.bCounted)
	{
		OutLabel = TEXT("Below the bar - team rule");
		OutColor = CaptionColor;
		return true;
	}

	if (Strength(InPick.EvidenceStrength, TEXT("evidence")))
	{
		return true;
	}

	OutLabel = TEXT("No evidence");
	OutColor = CaptionColor;
	return true;
}
