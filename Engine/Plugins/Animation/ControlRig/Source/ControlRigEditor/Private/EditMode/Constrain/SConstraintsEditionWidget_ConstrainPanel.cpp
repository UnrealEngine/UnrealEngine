// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintsEditionWidget_ConstrainPanel.h"

#include "EditMode/ControlRigEditMode.h"
#include "EditMode/SComponentPickerPopup.h"
#include "EditMode/Models/RigSelectionViewModel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSpacer.h"

#define LOCTEXT_NAMESPACE "SExpandableConstraintsEditionWidget"

namespace UE::ControlRigEditor
{
void SConstraintsEditionWidget_ConstrainPanel::Construct(
	const FArguments& InArgs, FControlRigEditMode& InEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel
	)
{
	OwningEditMode = &InEditMode;
	SelectionViewModel = InSelectionViewModel;

	InSelectionViewModel->OnControlSelected().AddSP(this, &SConstraintsEditionWidget_ConstrainPanel::OnControlSelected);
	
	ChildSlot
	[
		SNew(SExpandableArea)
		.InitiallyCollapsed(InArgs._InitiallyCollapsed)
		.AreaTitle(LOCTEXT("ConstraintsWidget", "Constraints"))
		.AreaTitleFont(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
		.BorderBackgroundColor(FLinearColor(.6f, .6f, .6f))
		.HeaderContent()
		[
			SNew(SHorizontalBox)

			// "Constraints" label
			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ConstraintsWidget", "Constraints"))
				.Font(FCoreStyle::Get().GetFontStyle("ExpandableArea.TitleFont"))
			]

			// Spacer
			+SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSpacer)
			]
			
			// "Selected" button
			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(0.f, 2.f, 8.f, 2.f)
			[
				// Combo Button to swap what constraints we show  
				CreateSelectionComboButton()
			]
			
			// "Plus" icon
			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(0.f, 2.f, 8.f, 2.f)
			[
				CreatePlusButton()
			]
		]
		.BodyContent() [ SAssignNew(ConstraintsEditionWidget, SConstraintsEditionWidget) ]
		.OnAreaExpansionChanged_Lambda( [this](bool bIsExpanded){ ConstraintsEditionWidget->RefreshConstraintList(); })
	];

	// LevelSequence is the most sensible default. It should be set back to this even if the user had the panel open earlier, closed it, and reopend it.
	ConstraintsEditionWidget->SetShowConstraints(FBaseConstraintListWidget::EShowConstraints::ShowLevelSequence);
}

SConstraintsEditionWidget_ConstrainPanel::~SConstraintsEditionWidget_ConstrainPanel()
{
	SelectionViewModel->OnControlSelected().RemoveAll(this);
}

TSharedRef<SWidget> SConstraintsEditionWidget_ConstrainPanel::CreateSelectionComboButton()
{
	return SNew(SComboButton)
		.OnGetMenuContent_Lambda([this]()
		{
			FMenuBuilder MenuBuilder(true, nullptr);
				
			MenuBuilder.BeginSection("Constraints");
			for (int32 Index = 0; Index < 4; ++Index)
			{
				const FBaseConstraintListWidget::EShowConstraints Constraints = static_cast<FBaseConstraintListWidget::EShowConstraints>(Index);
				FUIAction ItemAction(FExecuteAction::CreateSP(this, &SConstraintsEditionWidget_ConstrainPanel::OnSelectShowConstraints, Index));
				const TAttribute<FText> Text = ConstraintsEditionWidget->GetShowConstraintsText(Constraints);
				const TAttribute<FText> Tooltip = ConstraintsEditionWidget->GetShowConstraintsTooltip(Constraints);
				MenuBuilder.AddMenuEntry(Text, Tooltip, FSlateIcon(), ItemAction);
			}
			MenuBuilder.EndSection();

			return MenuBuilder.MakeWidget();
		})
		.ButtonContent()
		[
			SNew(SHorizontalBox)

			+SHorizontalBox::Slot()
			[
				SNew(STextBlock)
				.Text_Lambda([this](){ return GetShowConstraintsName(); })
				.ToolTipText_Lambda([this]() { return GetShowConstraintsTooltip(); })
			]
		];
}

TSharedRef<SWidget> SConstraintsEditionWidget_ConstrainPanel::CreatePlusButton()
{
	return SNew(SButton)
		.ContentPadding(0.0f)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.IsEnabled_Lambda([this]()
		{
			const ULevel* CurrentLevel = OwningEditMode->GetWorld()->GetCurrentLevel();
			const TArray<AActor*> SelectedActors = ObjectPtrDecay(CurrentLevel->Actors).FilterByPredicate([](const AActor* Actor)
			{
				return Actor && Actor->IsSelected();
			});
			return !SelectedActors.IsEmpty();
		})
		.OnClicked(this, &SConstraintsEditionWidget_ConstrainPanel::HandleAddConstraintClicked)
		.Cursor(EMouseCursor::Default)
		.ToolTipText(LOCTEXT("AddConstraint", "Add Constraint"))
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush(TEXT("Icons.PlusCircle")))
		];
}

void SConstraintsEditionWidget_ConstrainPanel::OnSelectShowConstraints(int32 Index)
{
	if (ConstraintsEditionWidget.IsValid())
	{
		const SConstraintsEditionWidget::EShowConstraints ShowConstraint = static_cast<SConstraintsEditionWidget::EShowConstraints>(Index);
		ConstraintsEditionWidget->SetShowConstraints(ShowConstraint);
	}
}

FReply SConstraintsEditionWidget_ConstrainPanel::HandleAddConstraintClicked()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	const auto AddConstraintWidget = [&](ETransformConstraintType InConstraintType)
	{
		const TSharedRef<SConstraintMenuEntry> Entry =
			SNew(SConstraintMenuEntry, InConstraintType)
			.OnConstraintCreated_Lambda([this]()
			{
				ConstraintsEditionWidget->RefreshConstraintList();
				ConstraintsEditionWidget->ResetParent();
			})
			.OnGetParent_Lambda([this]()
			{
				const FConstrainable InvalidParent;
				return ConstraintsEditionWidget ? ConstraintsEditionWidget->GetParent() : InvalidParent;
			});
		MenuBuilder.AddWidget(Entry, FText::GetEmpty(), true);
	};
	
	MenuBuilder.BeginSection("CreateConstraint", LOCTEXT("CreateConstraintHeader", "Create New..."));
	{
		AddConstraintWidget(ETransformConstraintType::Translation);
		AddConstraintWidget(ETransformConstraintType::Rotation);
		AddConstraintWidget(ETransformConstraintType::Scale);
		AddConstraintWidget(ETransformConstraintType::Parent);
		AddConstraintWidget(ETransformConstraintType::LookAt);
	}
	MenuBuilder.EndSection();
	
	FSlateApplication::Get().PushMenu(
		AsShared(),
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
		);
	
	return FReply::Handled();
}

FText SConstraintsEditionWidget_ConstrainPanel::GetShowConstraintsName() const
{
	return ConstraintsEditionWidget.IsValid()
		? ConstraintsEditionWidget->GetShowConstraintsText(FBaseConstraintListWidget::ShowConstraints)
		: FText::GetEmpty();
}

FText SConstraintsEditionWidget_ConstrainPanel::GetShowConstraintsTooltip() const
{
	return ConstraintsEditionWidget.IsValid()
		? ConstraintsEditionWidget->GetShowConstraintsTooltip(FBaseConstraintListWidget::ShowConstraints)
		: FText::GetEmpty();
}

void SConstraintsEditionWidget_ConstrainPanel::OnControlSelected(UControlRig* Subject, FRigControlElement* RigControlElement, bool bIsSelected) const
{
	if (Subject && Subject->GetHierarchy())
	{
		ConstraintsEditionWidget->InvalidateConstraintList();
	}
}
}

#undef LOCTEXT_NAMESPACE