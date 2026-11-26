// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/Widgets/SLineageIngredient.h"

#include "Internationalization/Internationalization.h"
#include "ProvenanceLineage/ViewModels/LineageIngredientItem.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"
#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"
#include "ProvenanceLineage/Widgets/Utils/SIngredientThumbnail.h"
#include "ProvenanceStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI
{
void SLineageIngredient::Construct(
	const FArguments& InArgs,
	const FLineageIngredientItem& InIngredient,
	const TSharedRef<FProvenanceLineageViewModel>& InLineageViewModel,
	const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
	)
{
	NavigationViewModel = InNavigationViewModel;
	ManifestIndex = InIngredient.ManifestIndex;
	Title = InIngredient.Title;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("ProvenanceLineage.Ingredient.Border"))
		.Padding(Style.GetMargin("ProvenanceLineage.Ingredient.BorderPadding"))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Top)
			.Padding(Style.GetMargin("ProvenanceLineage.Action.ColumnPadding"))
			[
				SNew(SIngredientThumbnail, InLineageViewModel->GetThumbnail(ManifestIndex))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(InIngredient.Title)
					.ToolTipText(InIngredient.Title)
					.Font(Style.GetFontStyle("ProvenanceLineage.Action.TitleFont"))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(InIngredient.Relationship)
					.ToolTipText(InIngredient.RelationshipTooltip)
					.ColorAndOpacity(Style.GetSlateColor("SubduedText.Color"))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Visibility(InIngredient.Relationship.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(InIngredient.Description)
					.ToolTipText(InIngredient.Description)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Visibility(InIngredient.Description.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(Style.GetMargin("ProvenanceLineage.Ingredient.ButtonPadding"))
			[
				SNew(SButton)
				.Text(LOCTEXT("ViewProvenance", "View provenance"))
				.IsEnabled(this, &SLineageIngredient::CanViewProvenance)
				.ToolTipText(this, &SLineageIngredient::GetViewProvenanceTooltip)
				.OnClicked(this, &SLineageIngredient::OnViewProvenanceClicked)
			]
		]
	];
}

bool SLineageIngredient::CanViewProvenance() const
{
	return NavigationViewModel->CanNavigateInto(ManifestIndex);
}

FText SLineageIngredient::GetViewProvenanceTooltip() const
{
	FText Reason;
	return NavigationViewModel->CanNavigateInto(ManifestIndex, &Reason)
		? LOCTEXT("ViewProvenanceTooltip", "Shows the provenance this ingredient carries of its own.")
		: Reason;
}

FReply SLineageIngredient::OnViewProvenanceClicked()
{
	NavigationViewModel->NavigateInto(ManifestIndex, Title);
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE
