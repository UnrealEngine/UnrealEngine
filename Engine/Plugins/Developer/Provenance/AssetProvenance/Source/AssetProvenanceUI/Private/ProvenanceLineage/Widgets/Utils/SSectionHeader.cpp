// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/Widgets/Utils/SSectionHeader.h"

#include "ProvenanceStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::AssetProvenanceUI
{
void SSectionHeader::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(InArgs._Title)
			.Font(InArgs._TitleFont)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(InArgs._Subtitle)
			.ToolTipText(InArgs._SubtitleToolTip)
			.ColorAndOpacity(FProvenanceStyle::Get().GetSlateColor("SubduedText.Color"))
		]
	];
}
}
