// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintsEdition.h"

#include "ControlRigEditorStyle.h"
#include "Creation/SConstraintCreationForm.h"
#include "Editor/Constraints/ViewModels/ConstraintsViewModels.h"
#include "Editor/Constraints/Views/List/SConstraintList.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SWidgetSwitcher.h"

#define LOCTEXT_NAMESPACE "SConstraintsEdition"

static TAutoConsoleVariable<bool> CVarUseSplitter(TEXT("ControlRig.Constraints.UseSplitterView"), true, TEXT(""));

namespace UE::ControlRigEditor
{
void SConstraintsEdition::Construct(const FArguments& InArgs, const FConstraintsViewModels& InViewModels)
{
	SAssignNew(ListArea, SExpandableArea)
	.AreaTitle(LOCTEXT("ActiveConstraints", "Active Constraints"))
	.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryTop"))
	.BodyContent()
	[
		SNew(SBox)
		.Padding(4.f)
		[
			SNew(SConstraintList, InViewModels.ListViewModel, InViewModels.DetailsViewModel)
			.OnRequestShow(this, &SConstraintsEdition::OnRequestShowListArea)
		]
	];
	
	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Vertical)

		+SSplitter::Slot()
		.Value(0.6)
		[
			SNew(SConstraintCreationForm, InViewModels.CreationViewModel, InViewModels.AutoModeViewModel, InViewModels.ActorPickingViewModel, InViewModels.DetailsViewModel)
		]

		+SSplitter::Slot()
		.Value(0.4)
		.SizeRule_Lambda([this](){ return ListArea->IsExpanded() ? SSplitter::ESizeRule::FractionOfParent : SSplitter::ESizeRule::SizeToContent; })
		[
			ListArea.ToSharedRef()
		]
	];
}

void SConstraintsEdition::OnRequestShowListArea() const
{
	if (!ListArea->IsExpanded())
	{
		ListArea->SetExpanded(true);
	}
}
}

#undef LOCTEXT_NAMESPACE
