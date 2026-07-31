// Copyright Epic Games, Inc. All Rights Reserved.

#include "SBakeConstraintsView.h"

#include "DetailsViewArgs.h"
#include "Editor/Constraints/ViewModels/List/ConstraintListItem.h"
#include "ISequencer.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SConstraintRelationship.h"
#include "SPrimaryButton.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SBakeConstraintsView"

namespace UE::ControlRigEditor
{
void SBakeConstraintsView::Construct(const FArguments& InArgs, const TSharedRef<FBakeConstraintsViewModel>& InViewModel)
{
	ViewModel = InViewModel;
	ViewModel->OnListChanged().AddSP(this, &SBakeConstraintsView::OnItemsToBakeChanged);

	OnRequestClose = InArgs._OnRequestClose;

	ChildSlot
	[
		SNew(SBorder)
		.Visibility(EVisibility::Visible)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				CreateConstraintListView()
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				CreateBakeSettingsView()
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 8.f)
			[
				CreateButtonRow()
			]
		]
	];
}

TSharedRef<SWidget> SBakeConstraintsView::CreateConstraintListView()
{
	return SAssignNew(ListView, SListView<TSharedPtr<FConstraintListItem>>)
		.SelectionMode(ESelectionMode::None)
		.ListItemsSource(&ViewModel->GetListItems())
		.OnGenerateRow(this, &SBakeConstraintsView::OnGenerateRow);
}

TSharedRef<ITableRow> SBakeConstraintsView::OnGenerateRow(TSharedPtr<FConstraintListItem> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	UTickableConstraint* Constraint = InItem.IsValid() ? InItem->Constraint.Get() : nullptr;
	return SNew(STableRow<TSharedPtr<FConstraintListItem>>, OwnerTable)
		.Padding(2.f)
		[
			SNew(SConstraintRelationship)
			.Constraint(Constraint)
			.IsActive_Lambda([InItem]() { return InItem.IsValid() && InItem->IsActive(); })
		];
}

void SBakeConstraintsView::OnItemsToBakeChanged()
{
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<SWidget> SBakeConstraintsView::CreateBakeSettingsView()
{
	FStructureDetailsViewArgs StructureViewArgs;
	StructureViewArgs.bShowObjects = true;
	StructureViewArgs.bShowAssets = true;
	StructureViewArgs.bShowClasses = true;
	StructureViewArgs.bShowInterfaces = true;

	FDetailsViewArgs ViewArgs;
	ViewArgs.bAllowSearch = false;
	ViewArgs.bHideSelectionTip = false;
	ViewArgs.bShowObjectLabel = false;

	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	DetailsView = PropertyEditor.CreateStructureDetailView(ViewArgs, StructureViewArgs, TSharedPtr<FStructOnScope>());

	// The bake settings store frames as FrameNumber; show them using the sequencer's frame/timecode display.
	if (const TSharedPtr<ISequencer> Sequencer = ViewModel->GetSequencer().Pin())
	{
		DetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout("FrameNumber",
			FOnGetPropertyTypeCustomizationInstance::CreateSP(Sequencer.ToSharedRef(), &ISequencer::MakeFrameNumberDetailsCustomization));
	}

	DetailsView->SetStructureData(ViewModel->GetBakeSettings());

	return DetailsView->GetWidget().ToSharedRef();
}

TSharedRef<SWidget> SBakeConstraintsView::CreateButtonRow()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNew(SSpacer)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(SPrimaryButton)
			.Text(LOCTEXT("BakeAndDelete", "Bake & Delete"))
			.ToolTipText(LOCTEXT("BakeAndDelete_Tooltip", "Bake the constraints into keys, then delete them."))
			.IsEnabled_Lambda([this]() { return ViewModel->CanBake(); })
			.OnClicked(this, &SBakeConstraintsView::OnBakeAndDeleteClicked)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
			.Text(LOCTEXT("Bake", "Bake"))
			.IsEnabled_Lambda([this]() { return ViewModel->CanBake(); })
			.OnClicked(this, &SBakeConstraintsView::OnBakeClicked)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(8.f, 0.f, 16.f, 0.f)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
			.Text(LOCTEXT("Cancel", "Cancel"))
			.OnClicked(this, &SBakeConstraintsView::OnCancelClicked)
		];
}

FReply SBakeConstraintsView::OnBakeClicked()
{
	ViewModel->BakeSelected();
	OnRequestClose.ExecuteIfBound();
	return FReply::Handled();
}

FReply SBakeConstraintsView::OnBakeAndDeleteClicked()
{
	ViewModel->BakeAndDelete();
	OnRequestClose.ExecuteIfBound();
	return FReply::Handled();
}

FReply SBakeConstraintsView::OnCancelClicked()
{
	OnRequestClose.ExecuteIfBound();
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE
