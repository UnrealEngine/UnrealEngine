// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SEditorSysConfigAssistantFeatureCard.h"

#include "DataStorage/Features.h"
#include "EditorSysConfigAssistantStyle.h"
#include "HAL/PlatformProcess.h"
#include "IDocumentation.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SEditorSysConfigAssistantFeatureCard"

void SEditorSysConfigAssistantFeatureCard::Construct(const FArguments& InArgs)
{
	SetCanTick(false);

	FeatureRow = InArgs._FeatureRow;
	OnFix = InArgs._OnFix;
	OnRefresh = InArgs._OnRefresh;
	OnIgnore = InArgs._OnIgnore;
	OnRestore = InArgs._OnRestore;

	const FEditorSysConfigAssistantStyle& Style = FEditorSysConfigAssistantStyle::Get();

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(Style.GetBrush("SysConfig.Card.TitleBackground"))
			.Padding(FMargin(16.f, 10.f))
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.ToolTipText(this, &SEditorSysConfigAssistantFeatureCard::GetDisplayName)
					.Text(this, &SEditorSysConfigAssistantFeatureCard::GetDisplayName)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.f, 0.f, 0.f, 0.f)
				[
					MakeTitleIconButton(
						Style.GetBrush("SysConfig.Icons.Fix"),
						FSlateColor::UseForeground(),
						LOCTEXT("FixTooltip", "Apply changes to address this issue."),
						TAttribute<EVisibility>(this, &SEditorSysConfigAssistantFeatureCard::GetFixVisibility),
						FOnClicked::CreateSP(this, &SEditorSysConfigAssistantFeatureCard::HandleFixClicked))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.f, 0.f, 0.f, 0.f)
				[
					SNew(SOverlay)

					+ SOverlay::Slot()
					[
						MakeTitleIconButton(
							Style.GetBrush("SysConfig.Icons.Refresh"),
							FSlateColor::UseForeground(),
							LOCTEXT("RefreshTooltip", "Re-run this check."),
							TAttribute<EVisibility>(this, &SEditorSysConfigAssistantFeatureCard::GetRefreshButtonVisibility),
							FOnClicked::CreateSP(this, &SEditorSysConfigAssistantFeatureCard::HandleRefreshClicked))
					]

					// Spinner takes the refresh button's place while the check runs.
					+ SOverlay::Slot()
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SCircularThrobber)
						.Radius(8.f)
						.ColorAndOpacity(FStyleColors::Foreground)
						.Visibility(this, &SEditorSysConfigAssistantFeatureCard::GetThrobberVisibility)
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.f, 0.f, 0.f, 0.f)
				[
					// The icon button is HitTestInvisible as we just want it to look like the other ones.
					// A tooltip on it never fires, so the SBox carries it instead.
					SNew(SBox)
					.Visibility(EVisibility::Visible)
					.ToolTipText(this, &SEditorSysConfigAssistantFeatureCard::GetStatusDescription)
					[
						MakeTitleIconButton(
							TAttribute<const FSlateBrush*>(this, &SEditorSysConfigAssistantFeatureCard::GetTitleStatusBrush),
							TAttribute<FSlateColor>(this, &SEditorSysConfigAssistantFeatureCard::GetTitleIconColor),
							FText::GetEmpty(),
							EVisibility::HitTestInvisible,
							FOnClicked())
					]
				]
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			// The divider is the window background color, so the bands look split by a gap.
			SNew(SSeparator)
			.SeparatorImage(FAppStyle::Get().GetBrush("Brushes.Background"))
			.Orientation(Orient_Horizontal)
			.Thickness(1.f)
		]

		// FillHeight so the content band stretches to the tallest card in the row, keeping all cards the same height.
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SBorder)
			.BorderImage(Style.GetBrush("SysConfig.Card.ContentBackground"))
			.Padding(FMargin(16.f, 16.f))
			[
				SNew(SVerticalBox)

				// SRichTextBlock so the main description can carry feature markup such as a hyperlink; the status line below is plain text.
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SRichTextBlock)
					.AutoWrapText(true)
					.LineHeightPercentage(1.1f)
					.TextStyle(&Style.GetWidgetStyle<FTextBlockStyle>("SysConfig.Text.Description"))
					.DecoratorStyleSet(&FAppStyle::Get())
					.Text(this, &SEditorSysConfigAssistantFeatureCard::GetDisplayDescription)
					+ SRichTextBlock::HyperlinkDecorator(TEXT("browser"), FSlateHyperlinkRun::FOnClick::CreateStatic(&SEditorSysConfigAssistantFeatureCard::HandleHyperlinkClicked))
					+ SRichTextBlock::HyperlinkDecorator(TEXT("doc"), FSlateHyperlinkRun::FOnClick::CreateStatic(&SEditorSysConfigAssistantFeatureCard::HandleDocumentationLinkClicked))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 16.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					.Visibility(this, &SEditorSysConfigAssistantFeatureCard::GetStatusElementsVisibility)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 2.f, 0.f)
					[
						SNew(SBox)
						.WidthOverride(12.f)
						.HeightOverride(12.f)
						[
							SNew(SImage)
							.Image(this, &SEditorSysConfigAssistantFeatureCard::GetMonochromeStatusBrush)
							.ColorAndOpacity(FStyleColors::Foreground)
						]
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
						.ColorAndOpacity(FStyleColors::Foreground)
						.Text(this, &SEditorSysConfigAssistantFeatureCard::GetDisplayValue)
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Visibility(this, &SEditorSysConfigAssistantFeatureCard::GetStatusElementsVisibility)
					.TextStyle(&Style.GetWidgetStyle<FTextBlockStyle>("SysConfig.Text.Status"))
					.AutoWrapText(true)
					.LineHeightPercentage(1.1f)
					.Text(this, &SEditorSysConfigAssistantFeatureCard::GetStatusDescription)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 16.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					.Visibility(this, &SEditorSysConfigAssistantFeatureCard::GetIgnoreRestoreRowVisibility)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 16.f, 0.f)
					[
						SNew(SHyperlink)
						.Text(LOCTEXT("IgnoreLink", "Ignore"))
						.Style(&Style.GetWidgetStyle<FHyperlinkStyle>("SysConfig.Hyperlink"))
						.ToolTipText(LOCTEXT("IgnoreTooltip", "Ignore this issue on this machine."))
						.Visibility(this, &SEditorSysConfigAssistantFeatureCard::GetIgnoreVisibility)
						.OnNavigate(this, &SEditorSysConfigAssistantFeatureCard::HandleIgnoreNavigate)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SHyperlink)
						.Text(LOCTEXT("RestoreLink", "Restore"))
						.ToolTipText(LOCTEXT("RestoreTooltip", "Stop ignoring this issue so the card is checked again."))
						.Visibility(this, &SEditorSysConfigAssistantFeatureCard::GetRestoreVisibility)
						.OnNavigate(this, &SEditorSysConfigAssistantFeatureCard::HandleRestoreNavigate)
					]
				]
			]
		]
	];
}

const FEditorSysConfigFeatureDataColumn* SEditorSysConfigAssistantFeatureCard::GetFeatureData() const
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (DataStorage && DataStorage->IsRowAvailable(FeatureRow))
	{
		return DataStorage->GetColumn<FEditorSysConfigFeatureDataColumn>(FeatureRow);
	}
	return nullptr;
}

EEditorSysConfigStatus SEditorSysConfigAssistantFeatureCard::GetDisplayedStatus() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	return Data ? Data->Status : EEditorSysConfigStatus::Pending;
}

const FSlateBrush* SEditorSysConfigAssistantFeatureCard::GetTitleStatusBrush() const
{
	if (IsRefreshInProgress())
	{
		return FEditorSysConfigAssistantStyle::Get().GetBrush("SysConfig.Icons.Pending");
	}

	if (IsIgnored())
	{
		return FAppStyle::Get().GetBrush("Icons.Info");
	}

	switch (GetDisplayedStatus())
	{
	case EEditorSysConfigStatus::Pass:
		return FAppStyle::Get().GetBrush("Icons.SuccessWithColor");
	case EEditorSysConfigStatus::Info:
		return FEditorSysConfigAssistantStyle::Get().GetBrush("SysConfig.Icons.Info");
	case EEditorSysConfigStatus::Warning:
		return FAppStyle::Get().GetBrush("Icons.WarningWithColor");
	case EEditorSysConfigStatus::Fail:
		return FAppStyle::Get().GetBrush("Icons.ErrorWithColor");
	case EEditorSysConfigStatus::Pending:
	default:
		return FEditorSysConfigAssistantStyle::Get().GetBrush("SysConfig.Icons.Pending");
	}
}

FSlateColor SEditorSysConfigAssistantFeatureCard::GetTitleIconColor() const
{
	return (IsRefreshInProgress() || IsIgnored()) ? FSlateColor(FStyleColors::Foreground) : FSlateColor(FLinearColor::White);
}

const FSlateBrush* SEditorSysConfigAssistantFeatureCard::GetMonochromeStatusBrush() const
{
	switch (GetDisplayedStatus())
	{
	case EEditorSysConfigStatus::Pass:
		return FAppStyle::Get().GetBrush("Icons.Success");
	case EEditorSysConfigStatus::Warning:
		return FAppStyle::Get().GetBrush("Icons.Warning");
	case EEditorSysConfigStatus::Fail:
		return FAppStyle::Get().GetBrush("Icons.Error");
	case EEditorSysConfigStatus::Info:
	case EEditorSysConfigStatus::Pending:
	default:
		return FAppStyle::Get().GetBrush("Icons.Info");
	}
}

bool SEditorSysConfigAssistantFeatureCard::IsCheckRunning() const
{
	return GetDisplayedStatus() == EEditorSysConfigStatus::Pending;
}

bool SEditorSysConfigAssistantFeatureCard::IsRefreshInProgress() const
{
	return RefreshHoldTimerHandle.IsValid() || IsCheckRunning();
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetRefreshButtonVisibility() const
{
	// Hidden, not Collapsed, so the button keeps its footprint under the spinner and the title row does not shrink.
	return IsRefreshInProgress() ? EVisibility::Hidden : EVisibility::Visible;
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetThrobberVisibility() const
{
	return IsRefreshInProgress() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetStatusElementsVisibility() const
{
	return IsRefreshInProgress() ? EVisibility::Hidden : EVisibility::Visible;
}

FText SEditorSysConfigAssistantFeatureCard::GetDisplayName() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	return Data ? Data->DisplayName : FText::GetEmpty();
}

FText SEditorSysConfigAssistantFeatureCard::GetDisplayDescription() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	return Data ? Data->DisplayDescription : FText::GetEmpty();
}

FText SEditorSysConfigAssistantFeatureCard::GetDisplayValue() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	return Data ? Data->DisplayValue : FText::GetEmpty();
}

FText SEditorSysConfigAssistantFeatureCard::GetStatusDescription() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	return Data ? Data->StatusDescription : FText::GetEmpty();
}

bool SEditorSysConfigAssistantFeatureCard::IsIgnored() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	return Data && Data->bIsIgnored;
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetFixVisibility() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	if (!Data || Data->bIsIgnored || IsRefreshInProgress())
	{
		return EVisibility::Collapsed;
	}

	const bool bHasRemediation = Data->RemediationFlags != EEditorSysConfigFeatureRemediationFlags::NoAutomatedRemediation;
	return (bHasRemediation && Data->bIsCurrentStatusFixable) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetIgnoreRestoreRowVisibility() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	if (!Data || !Data->bSupportsIgnoring)
	{
		return EVisibility::Collapsed;
	}

	// Collapsed rather than left empty, because a visible row still pays its slot padding and would leave a gap.
	const bool bHasLink = GetIgnoreVisibility() == EVisibility::Visible || GetRestoreVisibility() == EVisibility::Visible;
	return bHasLink ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetIgnoreVisibility() const
{
	const FEditorSysConfigFeatureDataColumn* Data = GetFeatureData();
	if (!Data || Data->bIsIgnored || IsRefreshInProgress())
	{
		return EVisibility::Collapsed;
	}

	const bool bHasActiveIssue = Data->Status == EEditorSysConfigStatus::Fail || Data->Status == EEditorSysConfigStatus::Warning;
	return bHasActiveIssue ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SEditorSysConfigAssistantFeatureCard::GetRestoreVisibility() const
{
	return IsIgnored() ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedRef<SWidget> SEditorSysConfigAssistantFeatureCard::MakeTitleIconButton(const TAttribute<const FSlateBrush*>& Icon, const TAttribute<FSlateColor>& IconColor, const TAttribute<FText>& ToolTip, const TAttribute<EVisibility>& InVisibility, FOnClicked OnClicked)
{
	return SNew(SButton)
		.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.ContentPadding(FMargin(0.f))
		.ToolTipText(ToolTip)
		.Visibility(InVisibility)
		.OnClicked(OnClicked)
		[
			SNew(SBox)
			.WidthOverride(16.f)
			.HeightOverride(16.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(Icon)
				.ColorAndOpacity(IconColor)
			]
		];
}

FReply SEditorSysConfigAssistantFeatureCard::HandleFixClicked()
{
	OnFix.ExecuteIfBound();
	return FReply::Handled();
}

FReply SEditorSysConfigAssistantFeatureCard::HandleRefreshClicked()
{
	// If nothing is bound to OnRefresh, no check will run, so the spinner stays down.
	if (!OnRefresh.IsBound())
	{
		return FReply::Handled();
	}

	if (!RefreshHoldTimerHandle.IsValid())
	{
		RefreshHoldTimerHandle = RegisterActiveTimer(MinRefreshSpinnerSeconds,
			FWidgetActiveTimerDelegate::CreateSP(this, &SEditorSysConfigAssistantFeatureCard::EndRefreshHold));
	}

	OnRefresh.Execute();

	return FReply::Handled();
}

EActiveTimerReturnType SEditorSysConfigAssistantFeatureCard::EndRefreshHold(double InCurrentTime, float InDeltaTime)
{
	RefreshHoldTimerHandle.Reset();
	return EActiveTimerReturnType::Stop;
}

void SEditorSysConfigAssistantFeatureCard::HandleIgnoreNavigate()
{
	OnIgnore.ExecuteIfBound();
}

void SEditorSysConfigAssistantFeatureCard::HandleRestoreNavigate()
{
	OnRestore.ExecuteIfBound();
}

void SEditorSysConfigAssistantFeatureCard::HandleHyperlinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata)
{
	const FString* URL = Metadata.Find(TEXT("href"));
	if (URL)
	{
		FPlatformProcess::LaunchURL(**URL, nullptr, nullptr);
	}
}

void SEditorSysConfigAssistantFeatureCard::HandleDocumentationLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata)
{
	const FString* Link = Metadata.Find(TEXT("href"));
	if (Link)
	{
		// Goes through IDocumentation, not LaunchURL, so that a configured redirect can send the link elsewhere.
		IDocumentation::Get()->Open(*Link, FDocumentationSourceInfo(TEXT("sysconfig_card")));
	}
}

#undef LOCTEXT_NAMESPACE
