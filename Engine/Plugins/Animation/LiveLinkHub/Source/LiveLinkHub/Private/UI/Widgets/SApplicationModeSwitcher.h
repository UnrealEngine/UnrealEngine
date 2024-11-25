// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "LiveLinkHub.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"


class SApplicationModeSwitcher : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SApplicationModeSwitcher)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ChildSlot
		[
			SNew(SComboButton)
			.ContentPadding(FMargin(2.0f, 3.0f, 2.0f, 3.0f))
			.OnGetMenuContent(this, &SApplicationModeSwitcher::GetModeSwitcherContent)
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SAssignNew(ActiveModeImage, SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
				+ SHorizontalBox::Slot()
				.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
				.AutoWidth()
				[
					SAssignNew(ActiveModeDisplayName, STextBlock)
				]
			]
		];

		if (TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get())
		{
			LiveLinkHub->OnApplicationModeChanged().AddSP(this, &SApplicationModeSwitcher::OnAppModeChanged);

			if (TOptional<FLiveLinkHubAppModeInfo> AppModeInfo = LiveLinkHub->GetModeInfo(LiveLinkHub->GetCurrentMode()))
			{
				ActiveModeImage->SetImage(AppModeInfo->Icon.GetIcon());
				ActiveModeDisplayName->SetText(AppModeInfo->DisplayName);
			}
		}
	}

	virtual ~SApplicationModeSwitcher()
	{
		if (TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get())
		{
			LiveLinkHub->OnApplicationModeChanged().RemoveAll(this);
		}
	}

private:
	TSharedRef<SWidget> GetModeSwitcherContent()
	{
		FMenuBuilder MenuBuilder(true, NULL);
		if (TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get())
		{
			TArray<FName> Modes = LiveLinkHub->GetApplicationModes();
			FName CurrentModeName = LiveLinkHub->GetCurrentMode();

			for (FName Mode : Modes)
			{
				if (Mode != CurrentModeName)
				{
					if (TOptional<FLiveLinkHubAppModeInfo> AppModeInfo = LiveLinkHub->GetModeInfo(Mode))
					{
						// Tooltip text, Icon, localized name
						MenuBuilder.AddMenuEntry(AppModeInfo->DisplayName, AppModeInfo->DisplayName, AppModeInfo->Icon, FExecuteAction::CreateRaw(this, &SApplicationModeSwitcher::SetActiveMode, Mode));
					}
				}
			}
		}

		return MenuBuilder.MakeWidget();
	}

	void SetActiveMode(FName ModeName)
	{
		if (TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get())
		{
			LiveLinkHub->SetCurrentMode(ModeName);
		}
	}

	void OnAppModeChanged(FName NewModeName) const
	{
		if (TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get())
		{
			if (TOptional<FLiveLinkHubAppModeInfo> AppModeInfo = LiveLinkHub->GetModeInfo(NewModeName))
			{
				ActiveModeImage->SetImage(AppModeInfo->Icon.GetIcon());
				ActiveModeDisplayName->SetText(AppModeInfo->DisplayName);
			}
		}
	}

private:

	TSharedPtr<SImage> ActiveModeImage;
	TSharedPtr<STextBlock> ActiveModeDisplayName;
};

