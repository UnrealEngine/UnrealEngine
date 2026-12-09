// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/SProvenanceLineage.h"

#include "Internationalization/Internationalization.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"
#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"
#include "ProvenanceLineage/Widgets/SLineageManifest.h"
#include "ProvenanceLineage/Widgets/Utils/SSectionHeader.h"
#include "ProvenanceStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI
{
void SProvenanceLineage::Construct(
	const FArguments& InArgs,
	const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
	const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel,
	int32 InRootManifestIndex
	)
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const TSharedRef<const TArray<FLineageManifestItem>> Manifests = MakeShared<TArray<FLineageManifestItem>>(InViewModel->BuildLineage(InRootManifestIndex));

	ChildSlot
	[
		SNew(SBorder)
		.Padding(0.0f)
		.BorderImage(Style.GetBrush("ProvenanceLineage.Background"))
		[
			SNew(SScrollBox)

			+ SScrollBox::Slot()
			.Padding(Style.GetMargin("ProvenanceLineage.HeaderPadding"))
			[
				MakeHeader(*Manifests, InArgs._IsIngredient)
			]

			+ SScrollBox::Slot()
			[
				MakeManifestList(Manifests, InViewModel, InNavigationViewModel)
			]
		]
	];
}

TSharedRef<SWidget> SProvenanceLineage::MakeHeader(TConstArrayView<FLineageManifestItem> InManifests, bool bInIsIngredient) const
{
	// The newest manifest comes first, and it is the one the lineage is of.
	const bool bHasTitle = !InManifests.IsEmpty() && InManifests[0].Title.IsSet();
	const FText Title = bHasTitle
		? FText::Format(LOCTEXT("LineageOfTitle", "Lineage of {0}"), *InManifests[0].Title)
		: LOCTEXT("LineageTitle", "Lineage");

	const FText Subtitle = bInIsIngredient
		? FText::Format(
			LOCTEXT("IngredientLineageSubtitle", "{0} {0}|plural(one=manifest,other=manifests) make up this ingredient's lineage"),
			InManifests.Num())
		: FText::Format(
			LOCTEXT("LineageSubtitle", "{0} {0}|plural(one=manifest,other=manifests) make up this asset's lineage"),
			InManifests.Num());

	return SNew(SSectionHeader)
		.Title(Title)
		.Subtitle(Subtitle)
		.TitleFont(FProvenanceStyle::Get().GetFontStyle("ProvenanceLineage.HeaderFont"));
}

TSharedRef<SWidget> SProvenanceLineage::MakeManifestList(
	const TSharedRef<const TArray<FLineageManifestItem>>& InManifests,
	const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
	const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
	) const
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const TArray<FLineageManifestItem>& Manifests = *InManifests;
	if (Manifests.IsEmpty())
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("NoProvenance", "No provenance recorded."))
			.ColorAndOpacity(Style.GetSlateColor("SubduedText.Color"));
	}

	const TSharedRef<SVerticalBox> ManifestList = SNew(SVerticalBox);
	for (int32 Position = 0; Position < Manifests.Num(); ++Position)
	{
		ManifestList->AddSlot()
		.AutoHeight()
		.Padding(Style.GetMargin("ProvenanceLineage.ManifestPadding"))
		[
			SNew(SLineageManifest, Manifests[Position], InViewModel, InNavigationViewModel)
			.InitiallyExpanded(Position == 0)
			.Lineage(InManifests)
		];
	}

	return ManifestList;
}
}

#undef LOCTEXT_NAMESPACE
