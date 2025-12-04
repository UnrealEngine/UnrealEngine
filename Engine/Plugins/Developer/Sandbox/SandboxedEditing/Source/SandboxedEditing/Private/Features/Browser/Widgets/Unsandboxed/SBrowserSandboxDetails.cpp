// Copyright Epic Games, Inc. All Rights Reserved.

#include "SBrowserSandboxDetails.h"

#include "Features/Browser/Widgets/Shared/SSandboxDescription.h"
#include "Internationalization/Text.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SBrowserSandboxDetails"

namespace UE::SandboxedEditing
{
namespace SandboxDetails
{
static TSharedRef<SWidget> MakeMessageWidget(TAttribute<FText> InMessageAttr)
{
	return SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Clipping(EWidgetClipping::ClipToBounds)
		[
			SNew(STextBlock)
			.Text(InMessageAttr)
			.Justification(ETextJustify::Center)
		];
}
}
void SBrowserSandboxDetails::Construct(const FArguments& InArgs, const TSharedRef<FSandboxMetaDataViewModel>& InMetaDataViewModel)
{
	NumSelectedAttr = InArgs._NumSelected;
	ChildSlot
	[
		SNew(SExpandableArea)
		.BodyBorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
		.HeaderContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Details.Label", "Details"))
			.ToolTipText(LOCTEXT("Details.ToolTip", "Shows more info about the selected sandbox"))
		]
		.BodyContent() [ MakeWidgetSwitcherContent(InArgs, InMetaDataViewModel) ]
	];
}

TSharedRef<SWidget> SBrowserSandboxDetails::MakeWidgetSwitcherContent(
	const FArguments& InArgs, const TSharedRef<FSandboxMetaDataViewModel>& InMetaDataViewModel
	)
{
	return SNew(SBox)
		.MinDesiredHeight(120)
		[
			SNew(SWidgetSwitcher)
			.WidgetIndex(this, &SBrowserSandboxDetails::GetWidgetIndex)

			+SWidgetSwitcher::Slot()
			[
				SNew(SSandboxDescription, InMetaDataViewModel)
				.SandboxPath(InArgs._SandboxPath)
			]
			
			+SWidgetSwitcher::Slot()
			[
				SandboxDetails::MakeMessageWidget(LOCTEXT("NoneSelected", "Select a sandbox to view details."))
			]

			+SWidgetSwitcher::Slot()
			[
				SandboxDetails::MakeMessageWidget(LOCTEXT("TooManySelected", "Select only one sandbox to view details."))
			]
		];
}

int32 SBrowserSandboxDetails::GetWidgetIndex() const
{
	constexpr int32 MainContent = 0;
	constexpr int32 NoneSelected = 1;
	constexpr int32 TooManySelected = 2;
	
	const bool bIsSet = NumSelectedAttr.IsSet() || NumSelectedAttr.IsBound();
	if (!bIsSet)
	{
		return MainContent;
	}
	
	const int32 NumSelected = NumSelectedAttr.Get();
	if (NumSelected == 1)
	{
		return MainContent;
	}
	
	if (NumSelected == 0)
	{
		return NoneSelected;
	}
	return TooManySelected;
}
}

#undef LOCTEXT_NAMESPACE