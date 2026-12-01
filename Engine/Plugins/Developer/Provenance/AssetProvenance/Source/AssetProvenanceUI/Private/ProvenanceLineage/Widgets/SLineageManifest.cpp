// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/Widgets/SLineageManifest.h"

#include "Internationalization/Internationalization.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"
#include "ProvenanceLineage/Widgets/SLineageAction.h"
#include "ProvenanceLineage/Widgets/Utils/SRelativeTime.h"
#include "ProvenanceLineage/Widgets/Utils/SSectionHeader.h"
#include "ProvenanceStyle.h"
#include "SWarningOrErrorBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI
{
void SLineageManifest::Construct(
	const FArguments& InArgs,
	const FLineageManifestItem& InManifest,
	const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
	const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
	)
{
	ViewModel = InViewModel;
	NavigationViewModel = InNavigationViewModel;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();

	ChildSlot
	[
		SNew(SExpandableArea)
		.InitiallyCollapsed(!InArgs._InitiallyExpanded)
		.HeaderPadding(Style.GetMargin("ProvenanceLineage.Manifest.HeaderPadding"))
		.Padding(Style.GetMargin("ProvenanceLineage.Manifest.BodyPadding"))
		.HeaderContent()
		[
			MakeHeader(InManifest)
		]
		.BodyContent()
		[
			MakeBody(InManifest)
		]
	];
}

TSharedRef<SWidget> SLineageManifest::MakeHeader(const FLineageManifestItem& Manifest) const
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const FText Label = Manifest.Title.IsSet()
		? FText::Format(LOCTEXT("ManifestWithTitle", "{0} \u00B7 {1}"), Manifest.Name, *Manifest.Title)
		: Manifest.Name;

	// Lines the time up with the action times, which sit inside the action border's padding.
	const FMargin TimePadding = Style.GetMargin("ProvenanceLineage.Manifest.TimePadding");
	const FMargin ActionBorderPadding = Style.GetMargin("ProvenanceLineage.Action.BorderPadding");
	const FMargin AlignedTimePadding(TimePadding.Left, 0.0f, ActionBorderPadding.Right, 0.0f);

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNew(STextBlock)
			.Text(Label)
			.ToolTipText(Label)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(AlignedTimePadding)
		[
			SNew(SBox)
			.WidthOverride(Style.GetFloat("ProvenanceLineage.TimeWidth"))
			.HAlign(HAlign_Left)
			[
				SNew(SRelativeTime)
				.TimeUtc(Manifest.TimeUtc)
			]
		];
}

TSharedRef<SWidget> SLineageManifest::MakeBody(const FLineageManifestItem& Manifest) const
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const TConstArrayView<FLineageActionItem> Actions = Manifest.Actions;
	const FText ActionCount = FText::Format(LOCTEXT("ActionsSubtitle", "{0} {0}|plural(one=action,other=actions) contained"), Actions.Num());
	const FText Subtitle = Manifest.AllActionsIncluded.IsEmpty()
		? ActionCount
		: FText::Format(LOCTEXT("ActionsSubtitleWithAllIncluded", "{0} \u00B7 {1}"), ActionCount, Manifest.AllActionsIncluded);

	const TSharedRef<SVerticalBox> ActionList = SNew(SVerticalBox);
	if (Manifest.bIsUnsigned)
	{
		ActionList->AddSlot()
		.AutoHeight()
		.Padding(Style.GetMargin("ProvenanceLineage.Manifest.ActionPadding"))
		[
			SNew(SWarningOrErrorBox)
			.MessageStyle(EMessageStyle::Warning)
			.Message(LOCTEXT(
				"UnsignedChangesWarning",
				"Unsigned changes: this manifest is not signed yet."
				))
		];
	}

	ActionList->AddSlot()
	.AutoHeight()
	.Padding(Style.GetMargin("ProvenanceLineage.Manifest.ActionPadding"))
	[
		SNew(SSectionHeader)
		.Title(LOCTEXT("ActionsTitle", "Actions"))
		.Subtitle(Subtitle)
		.SubtitleToolTip(Manifest.AllActionsIncludedTooltip)
		.TitleFont(Style.GetFontStyle("ProvenanceLineage.Manifest.ActionsHeaderFont"))
	];

	if (Actions.IsEmpty())
	{
		ActionList->AddSlot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoRecordedActions", "No recorded actions."))
			.ColorAndOpacity(Style.GetSlateColor("SubduedText.Color"))
		];
	}

	for (const FLineageActionItem& Action : Actions)
	{
		ActionList->AddSlot()
		.AutoHeight()
		.Padding(Style.GetMargin("ProvenanceLineage.Manifest.ActionPadding"))
		[
			SNew(SLineageAction, Action, ViewModel.ToSharedRef(), NavigationViewModel.ToSharedRef())
		];
	}

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(Style.GetMargin("ProvenanceLineage.Manifest.GuidePadding"))
		[
			SNew(SSeparator)
			.Orientation(Orient_Vertical)
			.SeparatorImage(Style.GetBrush("ProvenanceLineage.Manifest.Guide"))
			.Thickness(Style.GetFloat("ProvenanceLineage.Manifest.GuideThickness"))
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(Style.GetMargin("ProvenanceLineage.Manifest.ActionListPadding"))
		[
			ActionList
		];
}
}

#undef LOCTEXT_NAMESPACE
