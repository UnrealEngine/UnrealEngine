// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/SLineageManifest.h"

#include "Containers/Array.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "ProvenanceLineage/ViewModels/LineageActionsSummary.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"
#include "ProvenanceLineage/Widgets/SLineageAction.h"
#include "ProvenanceLineage/Widgets/Utils/ProvenanceCopyMenu.h"
#include "ProvenanceLineage/Widgets/Utils/SRelativeTime.h"
#include "ProvenanceLineage/Widgets/Utils/SSectionHeader.h"
#include "ProvenanceStyle.h"
#include "SWarningOrErrorBox.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/Layout/SBorder.h"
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
	ManifestActionsSummary = MakeManifestActionsSummary(InManifest);
	Lineage = InArgs._Lineage;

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

TSharedRef<SWidget> SLineageManifest::MakeHeader(const FLineageManifestItem& Manifest)
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const FText Label = Manifest.Title.IsSet()
		? FText::Format(LOCTEXT("ManifestWithTitle", "{0} \u00B7 {1}"), Manifest.Name, *Manifest.Title)
		: Manifest.Name;

	// Lines the time up with the action times, which sit inside the action border's padding.
	const FMargin TimePadding = Style.GetMargin("ProvenanceLineage.Manifest.TimePadding");
	const FMargin ActionBorderPadding = Style.GetMargin("ProvenanceLineage.Action.BorderPadding");
	const FMargin AlignedTimePadding(TimePadding.Left, 0.0f, ActionBorderPadding.Right, 0.0f);

	return SNew(SBorder)
		.BorderImage(FStyleDefaults::GetNoBrush())
		.Padding(0.0f)
		.OnMouseButtonUp(this, &SLineageManifest::OnHeaderMouseButtonUp)
		[
			SNew(SHorizontalBox)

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
			]
		];
}

FReply SLineageManifest::OnHeaderMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
	{
		return FReply::Unhandled();
	}

	TArray<FCopyMenuEntry, TInlineAllocator<2>> Entries;
	Entries.Add({
		LOCTEXT("CopyManifestActions", "Copy Actions from Manifest"),
		LOCTEXT(
			"CopyManifestActionsTooltip",
			"Copy the actions of this manifest to the clipboard as one line of text, oldest first. "
			"Each action shows its prompt or description and its ingredients."
			),
		ManifestActionsSummary
	});

	if (Lineage.IsValid())
	{
		Entries.Add({
			LOCTEXT("CopyLineageActions", "Copy Actions from all Manifests"),
			LOCTEXT(
				"CopyLineageActionsTooltip",
				"Copy the actions of every manifest in this lineage to the clipboard, one line per manifest, oldest manifest first."
				),
			MakeLineageActionsSummary(*Lineage)
		});
	}

	OpenCopyMenu(AsShared(), InMouseEvent, Entries);
	return FReply::Handled();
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
