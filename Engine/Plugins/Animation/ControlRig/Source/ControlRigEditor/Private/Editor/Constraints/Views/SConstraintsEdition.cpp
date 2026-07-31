// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintsEdition.h"

#include "ControlRigEditorStyle.h"
#include "Creation/SConstraintCreationForm.h"
#include "Editor/Constraints/Data/EConstraintsDisplayMode.h"
#include "Editor/Constraints/ViewModels/ConstraintsDisplayModeViewModel.h"
#include "Editor/Constraints/ViewModels/ConstraintsViewModels.h"
#include "Editor/Constraints/Views/List/SConstraintList.h"
#include "Editor/Constraints/Views/SConstraintDisplayModeButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SConstraintsEdition"

namespace UE::ControlRigEditor
{
void SConstraintsEdition::Construct(const FArguments& InArgs, const FConstraintsViewModels& InViewModels)
{
	DisplayModeViewModel = InViewModels.DisplayModeViewModel;
	ChildSlot
	[
		SNew(SScrollBox)

		+SScrollBox::Slot()
		[
			SNew(SVerticalBox)

			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(3.f)
			[
				MakeTabArea()
			]

			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator).Orientation(Orient_Horizontal)
			]

			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SConstraintCreationForm, InViewModels.CreationViewModel, InViewModels.AutoModeViewModel, InViewModels.ActorPickingViewModel)
				.Visibility_Lambda([this]{ return DisplayModeViewModel->ShouldShowCreateConstraints() ? EVisibility::Visible : EVisibility::Collapsed; })
			]

			+SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SExpandableArea)
				.Visibility_Lambda([this]{ return DisplayModeViewModel->ShouldShowViewConstraints() ? EVisibility::Visible : EVisibility::Collapsed; })
				.AreaTitle(LOCTEXT("ActiveConstraints", "Active Constraints"))
				.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryTop"))
				.BodyContent()
				[
					SNew(SBox)
					.Padding(4.f)
					[
						SNew(SConstraintList, InViewModels.ListViewModel)
					]
				]
			]
		]
	];
}

TSharedRef<SWidget> SConstraintsEdition::MakeTabArea()
{
	const TSharedRef<SHorizontalBox> TabArea = SNew(SHorizontalBox);
	
	for (int32 TabIndex = 0; TabIndex < static_cast<int32>(EConstraintsDisplayMode::Count); ++TabIndex)
	{
		TabArea->AddSlot()
		.AutoWidth()
		.Padding(6.f)
		[
			SNew(SConstraintDisplayModeButton, DisplayModeViewModel.ToSharedRef())
			.DisplayedMode(static_cast<EConstraintsDisplayMode>(TabIndex))
		];
	}
	
	return TabArea;
}
}

#undef LOCTEXT_NAMESPACE
