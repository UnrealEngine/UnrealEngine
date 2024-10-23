// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMassProcessorsView.h"
#include "SMassProcessor.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SMassDebugger"

namespace UE::Mass::Debug::UI::Private
{
	const FText PickProcessorLabel = FText::FromString(TEXT("Pick a processor from the list"));
	const FText MissingDebugData = FText::FromString(TEXT("Missing debug data"));
}

//----------------------------------------------------------------------//
// SMassProcessorListTableRow
//----------------------------------------------------------------------//
class SMassProcessorListTableRow : public STableRow<TSharedPtr<FMassDebuggerProcessorData>>
{
public:
	using Super = STableRow<TSharedPtr<FMassDebuggerProcessorData>>;

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, const TSharedPtr<FMassDebuggerProcessorData>& InEntryItem)
	{
		if (!InEntryItem.IsValid())
		{
			return;
		}

		Item = InEntryItem;
		
		Super::Construct(Super::FArguments(), InOwnerTableView);
		
		ChildSlot
		[
			SNew(STextBlock)
			.Text(FText::FromString(Item->Label))
			.TextStyle(FAppStyle::Get(), Item->bIsActive ? "NormalText" : "NormalText.Subdued")
		];
	}

	TSharedPtr<FMassDebuggerProcessorData> Item;
};

//----------------------------------------------------------------------//
// SMassProcessorCollectionListView
//----------------------------------------------------------------------//
 /**
  * we have multiple instances of SMassProcessorCollectionListView at one time, and we want selection
  * cleared on all of them when any of them gets cleared. This class lets us do it by overriding
  * Private_ClearSelection and notifying the main view about the fact.
  */
class SMassProcessorCollectionListView : public SListView<TSharedPtr<FMassDebuggerProcessorData>>
{
public:
	using Super = SListView<TSharedPtr<FMassDebuggerProcessorData>>;

	void Construct(const FArguments& InArgs, const TWeakPtr<SMassProcessorsView>& InWeakMainView)
	{
		WeakMainView = InWeakMainView;
		Super::Construct(InArgs);
	}

	virtual void Private_ClearSelection() override
	{
		if (TSharedPtr<SMassProcessorsView> SharedMainView = WeakMainView.Pin())
		{
			SharedMainView->OnClearSelection(*this);
		}
		SListView::Private_ClearSelection();
	}

protected:
	TWeakPtr<SMassProcessorsView> WeakMainView;
};

//----------------------------------------------------------------------//
// SMassProcessorCollectionTableRow
//----------------------------------------------------------------------//
class SMassProcessorCollectionTableRow : public STableRow<TSharedPtr<FMassDebuggerModel::FProcessorCollection>>
{
public:
	using Super = STableRow<TSharedPtr<FMassDebuggerModel::FProcessorCollection>>;
	using FItemType = TSharedPtr<FMassDebuggerProcessorData>;

	void Construct(const FArguments&, const TSharedRef<STableViewBase>& InOwnerTableView, const TSharedPtr<FMassDebuggerModel::FProcessorCollection>& InEntryItem
		, const TSharedRef<SMassProcessorsView>& MainView)
	{
		CollectionItem = InEntryItem;

		Super::Construct(Super::FArguments(), InOwnerTableView);

		TSharedPtr<SMassProcessorCollectionListView>& ProcessorsListWidget = MainView->ProcessorsListWidgets.AddDefaulted_GetRef();

		ChildSlot
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			[
				SNew(STextBlock)
				.Text(FText::FromName(CollectionItem->Label))
				.TextStyle(FAppStyle::Get(), "LargeText")
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(ProcessorsListWidget, SMassProcessorCollectionListView, MainView)
				.ListItemsSource(&CollectionItem->Container)
				.SelectionMode(ESelectionMode::Multi)
				.OnSelectionChanged(MainView->OnProcessorSelectionChanged)
				.OnGenerateRow_Lambda([](FItemType Item, const TSharedRef<STableViewBase>& OwnerTable)
					{
						return SNew(SMassProcessorListTableRow, OwnerTable, Item);
					})
			]
		];
	}

protected:
	TSharedPtr<FMassDebuggerModel::FProcessorCollection> CollectionItem;
};

//----------------------------------------------------------------------//
// SMassProcessorsView
//----------------------------------------------------------------------//
void SMassProcessorsView::Construct(const FArguments& InArgs, const TSharedRef<FMassDebuggerModel>& InDebuggerModel)
{
	Initialize(InDebuggerModel);

	ProcessorsBox = SNew(SVerticalBox);
	for (TSharedPtr<FMassDebuggerProcessorData>& ProcessorData : DebuggerModel->SelectedProcessors)
	{
		ProcessorsBox->AddSlot()
		[
			SNew(SMassProcessor, ProcessorData)
		];
	}

	OnProcessorSelectionChanged = FOnProcessorSelectionChanged::CreateSP(this, &SMassProcessorsView::ProcessorListSelectionChanged);
	
	ChildSlot
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			 
			+ SSplitter::Slot()
			.Value(.35f)
			.MinSize(260.0f)
			[
				SNew(SScrollBox)
				.Orientation(Orient_Vertical)
				+ SScrollBox::Slot()
				[
					SAssignNew(ProcessorCollectionsListWidget, SListView<TSharedPtr<FMassDebuggerModel::FProcessorCollection>>)
					.ListItemsSource(&DebuggerModel->CachedProcessorCollections)
					.SelectionMode(ESelectionMode::None)
					.OnGenerateRow_Lambda([SharedThis = StaticCastSharedRef<SMassProcessorsView>(AsShared())]
						(TSharedPtr<FMassDebuggerModel::FProcessorCollection> Item, const TSharedRef<STableViewBase>& OwnerTable)
						{
							return SNew(SMassProcessorCollectionTableRow, OwnerTable, Item, SharedThis);
						})
				]
			]
			
			+ SSplitter::Slot()
			.Value(.7f)
			[
				SNew(SScrollBox)
				.Orientation(Orient_Vertical)
				+SScrollBox::Slot()
				[
					ProcessorsBox.ToSharedRef()
				]
			]
		];

	PopulateProcessorList();
}


void SMassProcessorsView::ProcessorListSelectionChanged(TSharedPtr<FMassDebuggerProcessorData> SelectedItem, ESelectInfo::Type SelectInfo)
{
	if (SelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	
	check(DebuggerModel);

	TArray<TSharedPtr<FMassDebuggerProcessorData>> CurrentlySelectedProcessors;
	for (const auto& Widget : ProcessorsListWidgets)
	{
		TArray<TSharedPtr<FMassDebuggerProcessorData>> LocalSelectedProcessors;
		Widget->GetSelectedItems(LocalSelectedProcessors);
		CurrentlySelectedProcessors.Append(MoveTemp(LocalSelectedProcessors));
	}
	DebuggerModel->SelectProcessors(CurrentlySelectedProcessors, SelectInfo);
}

void SMassProcessorsView::OnClearSelection(const SMassProcessorCollectionListView& TransientSource)
{
	if (bClearingSelection)
	{
		return;
	}

	TGuardValue<bool> GuardValue(bClearingSelection, true);
	
	for (const auto& Widget : ProcessorsListWidgets)
	{
		if (Widget.Get() != &TransientSource)
		{
			Widget->ClearSelection();
		}
	}
}

void SMassProcessorsView::OnProcessorsSelected(TConstArrayView<TSharedPtr<FMassDebuggerProcessorData>> SelectedProcessors, ESelectInfo::Type SelectInfo)
{
	using namespace UE::Mass::Debug::UI::Private;
	using namespace UE::Mass::Debug;
	
	if (!DebuggerModel)
	{
		return;
	}

	if (SelectInfo == ESelectInfo::Direct)
	{
		for (const auto& Widget : ProcessorsListWidgets)
		{
			Widget->ClearSelection();
		}
	}
	ProcessorsBox->ClearChildren();

	if (SelectedProcessors.Num())
	{		
		if (SelectInfo == ESelectInfo::Direct)
		{
			for (const auto& Widget : ProcessorsListWidgets)
			{
				Widget->SetItemSelection(SelectedProcessors, /*bSelected=*/true, ESelectInfo::OnMouseClick);
			}
		}

		for (TSharedPtr<FMassDebuggerProcessorData>& ProcessorData : DebuggerModel->SelectedProcessors)
		{
			ProcessorsBox->AddSlot()
				.AutoHeight()
				[
					SNew(SMassProcessor, ProcessorData)
				];
		}
	}

	ProcessorCollectionsListWidget->RequestListRefresh();
}

void SMassProcessorsView::OnArchetypesSelected(TConstArrayView<TSharedPtr<FMassDebuggerArchetypeData>> SelectedArchetypes, ESelectInfo::Type SelectInfo)
{
	OnProcessorsSelected(DebuggerModel->SelectedProcessors, ESelectInfo::Direct);
}

void SMassProcessorsView::OnRefresh()
{
	PopulateProcessorList();
}

void SMassProcessorsView::PopulateProcessorList()
{
	check(DebuggerModel.IsValid());
	DebuggerModel->ClearProcessorSelection();

	ProcessorCollectionsListWidget->RequestListRefresh();

	if (ProcessorsBox)
	{
		ProcessorsBox->ClearChildren();
		for (TSharedPtr<FMassDebuggerProcessorData>& ProcessorData : DebuggerModel->SelectedProcessors)
		{
			ProcessorsBox->AddSlot()
				.AutoHeight()
				[
					SNew(SMassProcessor, ProcessorData)
				];
		}
	}
}

#undef LOCTEXT_NAMESPACE

