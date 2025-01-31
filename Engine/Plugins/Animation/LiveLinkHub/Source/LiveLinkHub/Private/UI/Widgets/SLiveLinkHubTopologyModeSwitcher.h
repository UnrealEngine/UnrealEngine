// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "Widgets/SCompoundWidget.h"

#include "LiveLinkHub.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubTopologyModeSwitcher"

class SLiveLinkHubTopologyModeSwitcher : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLiveLinkHubTopologyModeSwitcher)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get();

		const bool bReadOnly = !LiveLinkHub->CanSetTopologyMode();

		const ELiveLinkTopologyMode Mode = LiveLinkHub->GetTopologyMode();

		FText ModeTooltip = GetModeTooltip(Mode);

		if (bReadOnly)
		{
			ModeTooltip = FText::Format(LOCTEXT("ReadOnlyToolTip", "{0}\nNote: Since the mode was set by a command line, it cannot be changed at runtime."), ModeTooltip);
		}

		ChildSlot
		[
			SAssignNew(ModeButton, SButton)
			.ContentPadding(FMargin(0.0f, 2.0f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsEnabled(!bReadOnly)
			.ToolTipText(ModeTooltip)
			.OnClicked(this, &SLiveLinkHubTopologyModeSwitcher::OnModeClicked)
			[
				SAssignNew(ButtonContent, STextBlock)
				.Text(GetModeLabel(Mode))
			]
		];

		LiveLinkHub->OnTopologyModeChanged().AddSP(this, &SLiveLinkHubTopologyModeSwitcher::OnModeChanged);
	}

	virtual ~SLiveLinkHubTopologyModeSwitcher()
	{
		if (TSharedPtr<FLiveLinkHub> LiveLinkHub = FLiveLinkHub::Get())
		{
			LiveLinkHub->OnTopologyModeChanged().RemoveAll(this);
		}
	}

private:
	/** Handles toggling the topology mode. */
	FReply OnModeClicked()
	{
		FLiveLinkHub::Get()->ToggleTopologyMode();
		return FReply::Handled();
	}

	/** Handles updating the button's text and tooltip when the topology mode changed. */
	void OnModeChanged(ELiveLinkTopologyMode Mode)
	{
		UEnum* Enum = StaticEnum<ELiveLinkTopologyMode>();

		ELiveLinkTopologyMode OtherMode = ELiveLinkTopologyMode::Spoke;
		if (Mode == ELiveLinkTopologyMode::Spoke)
		{
			OtherMode = ELiveLinkTopologyMode::Hub;
		}
		
		ButtonContent->SetText(GetModeLabel(Mode));
		ModeButton->SetToolTipText(FText::Format(LOCTEXT("ButtonContentToolTip", "{0}\nClick to change to {1} mode"), GetModeTooltip(Mode), UEnum::GetDisplayValueAsText(OtherMode)));
	}

	/** Returns the label for the mode button. */
	static FText GetModeLabel(ELiveLinkTopologyMode InMode)
	{
		return FText::Format(LOCTEXT("ModeLabel", "Mode: {0}"), UEnum::GetDisplayValueAsText(InMode));
	}

	/** Returns the tooltip for a mode. */
	static FText GetModeTooltip(ELiveLinkTopologyMode InMode)
	{
		UEnum* Enum = StaticEnum<ELiveLinkTopologyMode>();
		const int32 ModeEnumIndex = Enum->GetIndexByValue(static_cast<int64>(InMode));
		return Enum->GetToolTipTextByIndex(ModeEnumIndex);
	}

private:
	/** Button that's responsible for switching the topology mode of the app. */
	TSharedPtr<SButton> ModeButton;
	/** Text indicating the current mode. */
	TSharedPtr<STextBlock> ButtonContent;
};

#undef LOCTEXT_NAMESPACE