// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
