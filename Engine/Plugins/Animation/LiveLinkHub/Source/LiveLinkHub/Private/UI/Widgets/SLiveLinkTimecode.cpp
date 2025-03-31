// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLiveLinkTimecode.h"

#include "EditorFontGlyphs.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Internationalization/Text.h"
#include "ISettingsModule.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/ToolBarStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/STimecode.h"
 
#include "LiveLinkHubModule.h"
#include "Session/LiveLinkHubSessionManager.h"

#define LOCTEXT_NAMESPACE "LiveLinkHub"

FSlateColor SLiveLinkTimecode::GetStatusColor() const
{
	const ULiveLinkHubTimeAndSyncSettings* TimeAndSyncSettinsgs = GetDefault<ULiveLinkHubTimeAndSyncSettings>();
	const bool bTimecodeSourceEnabled = TimeAndSyncSettinsgs->bUseLiveLinkHubAsTimecodeSource;
	const bool bCustomTimeStepEnabled = TimeAndSyncSettinsgs->bUseLiveLinkHubAsCustomTimeStepSource;

	if (bCustomTimeStepEnabled)
	{
		// Get synchronization state? 
		if (!TimeAndSyncSettinsgs->IsCustomTimeStepValid())
		{
			return FSlateColor(FColor::Red);
		}
	}

	if (bTimecodeSourceEnabled)
	{
		return TimeAndSyncSettinsgs->IsTimecodeProviderValid() ? FSlateColor(FColor::Green) : FSlateColor(FColor::Red);
	}
	else
	{
		return FSlateColor(FLinearColor::Gray);
	}
}

FText SLiveLinkTimecode::GetTimecodeTooltip() const
{
	const ULiveLinkHubTimeAndSyncSettings* TimeAndSyncSettinsgs = GetDefault<ULiveLinkHubTimeAndSyncSettings>();
	const bool bTimecodeSourceEnabled = TimeAndSyncSettinsgs->bUseLiveLinkHubAsTimecodeSource;
	const bool bCustomTimeStepEnabled = TimeAndSyncSettinsgs->bUseLiveLinkHubAsCustomTimeStepSource;

	if (bCustomTimeStepEnabled)
	{
		if (!TimeAndSyncSettinsgs->IsCustomTimeStepValid())
		{
			return LOCTEXT("LiveLinkTimeCode_CustomTimeStepError", "Connected clients will not be synchronized unless you select both a framerate and a subject for the Custom Time Step.");
		}
	}

	if (bTimecodeSourceEnabled && !bCustomTimeStepEnabled)
	{
		return LOCTEXT("LiveLinkTimeCode_TimecodeConnected", "Sending Timecode data to connected editors.");
	}
	else if (!bTimecodeSourceEnabled && bCustomTimeStepEnabled)
	{
		return LOCTEXT("LiveLinkTimeCode_CustomTimeStepConnected", "Sending CustomTimestep data to connected editors.");
	}
	else if (bTimecodeSourceEnabled && bCustomTimeStepEnabled)
	{
		return LOCTEXT("LiveLinkTimeCode_TimecodeAndCustomTimeStepConnected", "Sending Timecode and CustomTimeStep data to connected editors.");
	}

	return LOCTEXT("LiveLinkTimeCode_NotConnected", "No Timecode or CustomTimeStep data shared with connected editors.");
}

void SLiveLinkTimecode::Construct(const FArguments& InArgs)
{
	const FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
	const ISlateStyle* StyleSet = FSlateStyleRegistry::FindSlateStyle("LiveLinkStyle");
	check(StyleSet);

	ChildSlot
	[
		SNew(SHorizontalBox)
		.ToolTipText(this, &SLiveLinkTimecode::GetTimecodeTooltip)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(5, 0, 3, 0)
		[
			SNew(STextBlock)
				.Font(FAppStyle::Get().GetFontStyle("FontAwesome.8"))
				.ColorAndOpacity(this, &SLiveLinkTimecode::GetStatusColor)
				.Text(FEditorFontGlyphs::Circle)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.MinWidth(75)
		.Padding(FMargin(2, 0))
		[
			SNew(STimecode)
			.DisplayLabel(false)
			.TimecodeFont(FCoreStyle::Get().GetFontStyle(TEXT("NormalText")))
			.LabelColor(this, &SLiveLinkTimecode::GetStatusColor)
			.TimecodeColor(this, &SLiveLinkTimecode::GetStatusColor)
			.Timecode(MakeAttributeLambda([]
			{
				return FApp::GetTimecode();
			}))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0, 3, 0, 2))
		[
			SNew(STextBlock)
			.Font(FCoreStyle::Get().GetFontStyle(TEXT("SmallText")))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(MakeAttributeLambda([] {return FApp::GetTimecodeFrameRate().ToPrettyText();}))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ContentPadding(0.0)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FToolBarStyle>("SlimToolbar").ButtonStyle)
			.OnClicked(this, &SLiveLinkTimecode::OnClickOpenSettings)
			.ToolTipText(LOCTEXT("TimeAndSyncToolTip", "Open Time and Sync settings"))
			[
				SNew(SImage)
				.Image(StyleSet->GetBrush("LiveLinkHub.EllipsisIcon"))
			]
		]
	];
}

FReply SLiveLinkTimecode::OnClickOpenSettings() const
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->ShowViewer("Project", "Application", "Timing & Sync");
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
