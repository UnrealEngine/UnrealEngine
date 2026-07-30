// Copyright Epic Games, Inc. All Rights Reserved.

#include "Insights/Widgets/SPanelHelpButton.h"

#include "Framework/Docking/SDockingTabStack.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Internationalization.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "InsightsPanelHelp"

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// SPanelHelpButton
////////////////////////////////////////////////////////////////////////////////////////////////////

void SPanelHelpButton::Construct(const FArguments& InArgs)
{
	OnGetContent = InArgs._OnGetContent;

	// When constrained to a fixed square, use the icon-only button style (minimal padding) so the
	// icon keeps its full natural size; the default style's wide label padding would not fit.
	const bool bFixedSize = InArgs._FixedSize.IsSet();

	TSharedRef<SWidget> ButtonWidget =
		SNew(SComboButton)
		.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
		.ButtonStyle(bFixedSize ? &FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton") : nullptr)
		.HasDownArrow(false)
		.ContentPadding(bFixedSize ? FMargin(0.0f) : FMargin(1.0f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.ToolTipText(LOCTEXT("HelpButtonToolTip", "Explain this panel: what it shows, why it is useful and how to use it."))
		.OnGetMenuContent(this, &SPanelHelpButton::MakeHelpPopover)
		.ButtonContent()
		[
			// The scale box keeps the icon's aspect ratio if the button gets constrained below the icon size.
			SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFit)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Help"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];

	if (InArgs._FixedSize.IsSet())
	{
		ButtonWidget =
			SNew(SBox)
			.WidthOverride(InArgs._FixedSize.GetValue())
			.HeightOverride(InArgs._FixedSize.GetValue())
			[
				ButtonWidget
			];
	}

	if (InArgs._BackgroundBrush != nullptr)
	{
		ButtonWidget =
			SNew(SBorder)
			.BorderImage(InArgs._BackgroundBrush)
			.Padding(0.0f)
			[
				ButtonWidget
			];
	}

	ChildSlot
	[
		ButtonWidget
	];

	if (!OnGetContent.IsBound())
	{
		SetVisibility(EVisibility::Collapsed);
	}
	else if (InArgs._bVisibleOnlyWhenTabWellHidden)
	{
		SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SPanelHelpButton::GetAutoVisibility));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SPanelHelpButton::GetAutoVisibility() const
{
	if (TSharedPtr<SDockTab> Tab = ParentTabWeak.Pin())
	{
		TSharedPtr<SDockingTabStack> TabStack = Tab->GetParentDockTabStack();
		if (TabStack.IsValid() && TabStack->IsTabWellHidden())
		{
			return EVisibility::Visible;
		}
	}
	// The tab well is visible (or unknown), so the tab-header help button is the visible one.
	return EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SPanelHelpButton::MakeHelpPopover()
{
	if (!OnGetContent.IsBound())
	{
		return SNullWidget::NullWidget;
	}
	const FPanelHelpContent Content = OnGetContent.Execute();

	TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox);

	ScrollBox->AddSlot()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(Content.Title)
			.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
		];

	auto AddSectionHeader = [&ScrollBox](const FText& InText)
		{
			ScrollBox->AddSlot()
				.Padding(0.0f, 8.0f, 0.0f, 2.0f)
				[
					SNew(STextBlock)
					.Text(InText)
					.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
					.ColorAndOpacity(FStyleColors::AccentBlue)
					.TransformPolicy(ETextTransformPolicy::ToUpper)
				];
		};

	auto AddParagraphs = [&ScrollBox](const TArray<FText>& InLines)
		{
			for (const FText& Line : InLines)
			{
				ScrollBox->AddSlot()
					.Padding(0.0f, 2.0f)
					[
						SNew(STextBlock)
						.Text(Line)
						.AutoWrapText(true)
					];
			}
		};

	AddSectionHeader(LOCTEXT("SectionWhat", "What this shows"));
	AddParagraphs(Content.WhatLines);

	AddSectionHeader(LOCTEXT("SectionWhy", "Why it's useful"));
	AddParagraphs(Content.WhyLines);

	if (!Content.Interactions.IsEmpty())
	{
		AddSectionHeader(LOCTEXT("SectionHow", "How to use it"));

		TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.0f);
		for (int32 Index = 0; Index < Content.Interactions.Num(); ++Index)
		{
			const FPanelHelpInteraction& Interaction = Content.Interactions[Index];
			Grid->AddSlot(0, Index)
				.Padding(0.0f, 2.0f, 8.0f, 2.0f)
				.VAlign(VAlign_Top)
				[
					SNew(STextBlock)
					.Text(Interaction.Input)
					.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
				];
			Grid->AddSlot(1, Index)
				.Padding(0.0f, 2.0f)
				.VAlign(VAlign_Top)
				[
					SNew(STextBlock)
					.Text(Interaction.Effect)
					.AutoWrapText(true)
				];
		}
		ScrollBox->AddSlot()
			.Padding(0.0f, 2.0f)
			[
				Grid
			];
	}

	if (!Content.WorkflowSteps.IsEmpty())
	{
		AddSectionHeader(LOCTEXT("SectionWorkflow", "A typical workflow"));

		for (int32 Index = 0; Index < Content.WorkflowSteps.Num(); ++Index)
		{
			ScrollBox->AddSlot()
				.Padding(0.0f, 2.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					.VAlign(VAlign_Top)
					[
						SNew(STextBlock)
						.Text(FText::Format(LOCTEXT("WorkflowStepNumberFormat", "{0}."), FText::AsNumber(Index + 1)))
						.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(STextBlock)
						.Text(Content.WorkflowSteps[Index])
						.AutoWrapText(true)
					]
				];
		}
	}

	if (!Content.DocsUrl.IsEmpty())
	{
		static const FTextBlockStyle BlueLinkTextStyle =
			FTextBlockStyle(FAppStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink").TextStyle)
			.SetColorAndOpacity(FStyleColors::AccentBlue);

		const FString DocsUrl = Content.DocsUrl;
		ScrollBox->AddSlot()
			.Padding(0.0f, 10.0f, 0.0f, 2.0f)
			[
				SNew(SHyperlink)
				.Text(LOCTEXT("LearnMoreLink", "Learn more in the documentation..."))
				.TextStyle(&BlueLinkTextStyle)
				.ToolTipText(FText::FromString(DocsUrl))
				.OnNavigate_Lambda([DocsUrl]() { FPlatformProcess::LaunchURL(*DocsUrl, nullptr, nullptr); })
			];
	}

	return SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Menu.Background"))
		.Padding(12.0f)
		[
			SNew(SBox)
			.MaxDesiredWidth(400.0f)
			.MaxDesiredHeight(600.0f)
			[
				ScrollBox
			]
		];
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef LOCTEXT_NAMESPACE
