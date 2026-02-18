// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCurveTreeContent.h"

#include "CurveEditor.h"
#include "SCurveEditorSearchAndFilterRow.h"
#include "SelectionSyncUtils.h"
#include "Components/VerticalBox.h"
#include "Misc/TransportControlsHelper.h"
#include "SPopoutTabInlineContent.h"
#include "STemporarilyFocusedSpinBox.h"
#include "Sequencer.h"
#include "Filters/Widgets/Linking/SFilterBarSwitcher.h"
#include "MVVM/CurveEditorIntegrationExtension.h"
#include "Styling/AppStyle.h"
#include "Tree/SCurveEditorTree.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBorder.h"

namespace UE::Sequencer
{
class FCurveEditorIntegrationExtension;

void SCurveTreeContent::Construct(const FArguments& InArgs)
{
	check(InArgs._Sequencer && InArgs._CurveEditor && InArgs._FilterViewModel);
	
	WeakSequencer = InArgs._Sequencer;
	CurveEditor = InArgs._CurveEditor;
	
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeFilterArea(InArgs)
		]

		+SVerticalBox::Slot()
		[
			MakeTreeContent(InArgs)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeFooter(InArgs)
		]
	];
}

void SCurveTreeContent::FocusSearchBox()
{
	// TODO DP
	//FSlateApplication::Get().SetKeyboardFocus(CurveEditorSearchBox, EFocusCause::SetDirectly);
}

void SCurveTreeContent::FocusPlayTimeDisplay()
{
	PlayTimeDisplay->Setup(); 
	FSlateApplication::Get().SetKeyboardFocus(PlayTimeDisplay, EFocusCause::SetDirectly);
}

void SCurveTreeContent::SyncSelection() const
{
	if (const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin())
	{
		Sequencer::SyncSelection(
			Sequencer->GetViewModel()->GetSelection(), CurveEditor.ToSharedRef(), CurveEditorTreeView.ToSharedRef()
			);
	}
}

TSharedRef<SWidget> SCurveTreeContent::MakeFilterArea(const FArguments& InArgs)
{
	return SNew(SVerticalBox)
		
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Clipping(EWidgetClipping::ClipToBounds)
			[
				SNew(SCurveEditorSearchAndFilterRow)
				.Sequencer(InArgs._Sequencer)
				.FilterViewModel(InArgs._FilterViewModel)
				.ScrollItemIntoView(this, &SCurveTreeContent::ScrollIntoView)
				.AllItems(this, &SCurveTreeContent::GetAllItems)
				.SelectedItems(this, &SCurveTreeContent::GetSelectedItems)
			]
		]
		
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			InArgs._FilterPills.Widget
		];
}

TSharedRef<SWidget> SCurveTreeContent::MakeTreeContent(const FArguments& InArgs)
{
	const TSharedRef<SCurveEditorTree> NewCurveEditorTree = SNew(SCurveEditorTree, InArgs._CurveEditor);
	CurveEditorTreeView = NewCurveEditorTree;
	return SNew(SScrollBorder, NewCurveEditorTree)
		[
			NewCurveEditorTree
		];
}

TSharedRef<SWidget> SCurveTreeContent::MakeFooter(const FArguments& InArgs)
{
	const TSharedRef<FSequencer> Sequencer = InArgs._Sequencer.ToSharedRef();
	
	PlayTimeDisplay = Sequencer->MakePlayTimeDisplay();
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Clipping(EWidgetClipping::ClipToBounds)
		.Visibility_Static(&GetPopoutTransportControlsVisibility_CurveEditor, StaticCastWeakPtr<ISequencer>(Sequencer.ToWeakPtr()))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Fill)
			[
				MakePopoutTransportControls(Sequencer, InArgs._TabManager)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(SButton)
				.VAlign(EVerticalAlignment::VAlign_Center)
				.ButtonStyle(FAppStyle::Get(), "NoBorder")
				.ContentPadding(FMargin(1, 0))
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Right)
					.Padding(FMargin(3.f, 0.f, 0.f, 0.f))
					[
						SNew(SBorder)
						.BorderImage(nullptr)
						[
							PlayTimeDisplay.ToSharedRef()
						]
					]
				]
			]
		];
}

void SCurveTreeContent::ScrollIntoView(const TWeakViewModelPtr<IOutlinerExtension>& WeakViewModel)
{
	// TODO UE-364009: Change this to use the new class that FCurveEditorIntegrationExtension is extracted to (and inject it to SCurveTreeContent)
	const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
	FCurveEditorIntegrationExtension* CurveEditorIntegration = Sequencer 
		? Sequencer->GetViewModel()->GetRootModel()->CastDynamic<FCurveEditorIntegrationExtension>() : nullptr;
	if (!CurveEditorIntegration)
	{
		return;
	}
	
	const FCurveEditorTreeItemID Id = CurveEditorIntegration->FindIdByViewModel(WeakViewModel);
	if (Id.IsValid())
	{
		CurveEditorTreeView->RequestScrollIntoView(Id);
	}
}

TSet<TWeakViewModelPtr<IOutlinerExtension>> SCurveTreeContent::GetAllItems() const
{
	// TODO UE-364009: Change this to use the new class that FCurveEditorIntegrationExtension is extracted to (and inject it to SCurveTreeContent)
	const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
	FCurveEditorIntegrationExtension* CurveEditorIntegration = Sequencer 
		? Sequencer->GetViewModel()->GetRootModel()->CastDynamic<FCurveEditorIntegrationExtension>() : nullptr;
	if (!CurveEditorIntegration)
	{
		return {};
	}
	
	TSet<TWeakViewModelPtr<IOutlinerExtension>> AllItems;
	for (const TPair<FCurveEditorTreeItemID, FCurveEditorTreeItem>& Item : CurveEditor->GetTree()->GetAllItems())
	{
		const TSharedPtr<FViewModel> ViewModel = CurveEditorIntegration->FindViewModelById(Item.Key).Pin();
		const TViewModelPtr<IOutlinerExtension> OutlinerNode = ViewModel ? CastViewModel<IOutlinerExtension>(ViewModel.ToSharedRef()) : nullptr;
		if (OutlinerNode)
		{
			AllItems.Add(OutlinerNode);
		}
	}
	return AllItems;
}

TSet<TWeakViewModelPtr<IOutlinerExtension>> SCurveTreeContent::GetSelectedItems() const
{
	// TODO UE-364009: Change this to use the new class that FCurveEditorIntegrationExtension is extracted to (and inject it to SCurveTreeContent)
	const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
	FCurveEditorIntegrationExtension* CurveEditorIntegration = Sequencer 
		? Sequencer->GetViewModel()->GetRootModel()->CastDynamic<FCurveEditorIntegrationExtension>() : nullptr;
	if (!CurveEditorIntegration)
	{
		return {};
	}
	
	TSet<TWeakViewModelPtr<IOutlinerExtension>> Selected;
	for (const FCurveEditorTreeItemID& Item : CurveEditorTreeView->GetSelectedItems())
	{
		const TSharedPtr<FViewModel> ViewModel = CurveEditorIntegration->FindViewModelById(Item).Pin();
		const TViewModelPtr<IOutlinerExtension> OutlinerNode = ViewModel ? CastViewModel<IOutlinerExtension>(ViewModel.ToSharedRef()) : nullptr;
		if (OutlinerNode)
		{
			Selected.Add(OutlinerNode);
		}
	}
	return Selected;
	
}
} // namespace UE::Sequencer
