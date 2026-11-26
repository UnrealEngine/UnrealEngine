// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/Widgets/SProvenanceLineage.h"

#include "Internationalization/Internationalization.h"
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
void SProvenanceLineage::Construct(const FArguments& InArgs, const TSharedRef<FProvenanceLineageViewModel>& InViewModel)
{
	ViewModel = InViewModel;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const FText Subtitle = FText::Format(
		LOCTEXT("LineageSubtitle", "{0} {0}|plural(one=manifest,other=manifests) make up this asset's lineage"), ViewModel->GetManifests().Num()
		);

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
				SNew(SSectionHeader)
				.Title(LOCTEXT("LineageTitle", "Lineage"))
				.Subtitle(Subtitle)
				.TitleFont(Style.GetFontStyle("ProvenanceLineage.HeaderFont"))
			]

			+ SScrollBox::Slot()
			[
				MakeManifestList()
			]
		]
	];
}

TSharedRef<SWidget> SProvenanceLineage::MakeManifestList() const
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const int32 NumManifests = ViewModel->GetManifests().Num();
	if (NumManifests == 0)
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("NoProvenance", "No provenance recorded."))
			.ColorAndOpacity(Style.GetSlateColor("SubduedText.Color"));
	}

	const TSharedRef<SVerticalBox> ManifestList = SNew(SVerticalBox);
	for (int32 ManifestIndex = 0; ManifestIndex < NumManifests; ++ManifestIndex)
	{
		ManifestList->AddSlot()
		.AutoHeight()
		.Padding(Style.GetMargin("ProvenanceLineage.ManifestPadding"))
		[
			SNew(SLineageManifest, ViewModel.ToSharedRef(), ManifestIndex)
		];
	}

	return ManifestList;
}
}

#undef LOCTEXT_NAMESPACE
