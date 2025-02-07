// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Widgets/SCustomizableObjectMacroLibraryList.h"

#include "Misc/MessageDialog.h"
#include "MuCOE/CustomizableObjectGraph.h"
#include "PropertyCustomizationHelpers.h"
#include "SPositiveActionButton.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Views/STreeView.h"


#define LOCTEXT_NAMESPACE "SCustomizableObjectMacroLibraryList"

/** Row on the tree representing the bone structure of the mu::FMesh. It represents the UI side of the BoneDefinition */
class SMacroLibraryTreeRow : public STableRow<TSharedPtr<FMacroTreeEntry>>
{
public:
	DECLARE_DELEGATE_OneParam(FOnRemoveMacroButtonClickedDelegate, UCustomizableObjectMacro*)

	SLATE_BEGIN_ARGS(SMacroLibraryTreeRow) {}
		SLATE_ARGUMENT(FOnRemoveMacroButtonClickedDelegate, OnRemoveMacro)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& InOwnerTableView, const TSharedPtr<FMacroTreeEntry>& InRowItem)
	{
		RowItem = InRowItem;
		OnRemoveMacro = Args._OnRemoveMacro;

		FText MacroName = RowItem->Macro.IsValid() ? FText::FromName(RowItem->Macro->Name) : FText::FromString("#Error# - Null Macro");

		this->ChildSlot
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.Padding(5.0f, 5.0f, 5.0f, 5.0f)
				.AutoWidth()
				[
					SNew(SImage).Image(FAppStyle::GetBrush(TEXT("GraphEditor.Macro_16x")))
				]

				+ SHorizontalBox::Slot()
				.Padding(5.0f, 5.0f, 0.0f, 5.0f)
				.AutoWidth()
				[
					SNew(STextBlock).Text(MacroName)
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SSpacer)
				]

				+ SHorizontalBox::Slot()
				.HAlign(EHorizontalAlignment::HAlign_Right)
				.AutoWidth()
				[
					PropertyCustomizationHelpers::MakeClearButton(
						FSimpleDelegate::CreateSP(this, &SMacroLibraryTreeRow::RemoveMacro), LOCTEXT("RemoveMacroTooltip", "Remove Macro."))
				]
			];

		STableRow< TSharedPtr<FMacroTreeEntry> >::ConstructInternal(
			STableRow::FArguments()
			.Style(FAppStyle::Get(), "TableView.Row")
			.ShowSelection(true)
			, InOwnerTableView);
	}

	void RemoveMacro()
	{
		if (RowItem && RowItem->Macro.IsValid())
		{
			FText Msg = LOCTEXT("RemoveMacroTextWindow", "Are you sure you want to remove the Macro?");

			if (FMessageDialog::Open(EAppMsgType::OkCancel, Msg) == EAppReturnType::Ok)
			{
				OnRemoveMacro.ExecuteIfBound(RowItem->Macro.Get());
			}
		}
	}

private:

	TSharedPtr<FMacroTreeEntry> RowItem;
	FOnRemoveMacroButtonClickedDelegate OnRemoveMacro;
};

void SCustomizableObjectMacroLibraryList::Construct(const FArguments& InArgs)
{
	MacroLibrary = InArgs._MacroLibrary;
	OnAddMacroButtonClicked = InArgs._OnAddMacroButtonClicked;
	OnSelectMacro = InArgs._OnSelectMacro;
	OnRemoveMacro = InArgs._OnRemoveMacro;

	GenerateRowView();

	SAssignNew(ListView, SListView<TSharedPtr<FMacroTreeEntry>>)
		.SelectionMode(ESelectionMode::Single)
		.ListItemsSource(&ListViewSource)
		.OnGenerateRow_Lambda([this](TSharedPtr<FMacroTreeEntry> InItem, const TSharedRef<STableViewBase>& InOwnerTable) -> TSharedRef<ITableRow>
		{
			TSharedRef<SMacroLibraryTreeRow> Row = SNew(SMacroLibraryTreeRow, InOwnerTable, InItem)
			.OnRemoveMacro(SMacroLibraryTreeRow::FOnRemoveMacroButtonClickedDelegate::CreateSP(this, &SCustomizableObjectMacroLibraryList::OnRemoveCurrentMacro));

			return Row;
		})
		.OnSelectionChanged_Lambda([this](TSharedPtr<FMacroTreeEntry> InItem, ESelectInfo::Type)
		{
			if (InItem.IsValid() && InItem->Macro.IsValid())
			{
				OnSelectMacro.ExecuteIfBound(InItem->Macro.Get());
			}
		});

		this->ChildSlot
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SPositiveActionButton)
				.OnClicked_Lambda([this]() 
				{
					if (OnAddMacroButtonClicked.IsBound())
					{
						OnAddMacroButtonClicked.Execute();
						GenerateRowView();
						ListView->RequestListRefresh();
						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				ListView.ToSharedRef()
			]
		];
}


void SCustomizableObjectMacroLibraryList::GenerateRowView()
{
	ListViewSource.Empty();

	for (UCustomizableObjectMacro* Macro : MacroLibrary->Macros)
	{
		TSharedPtr<FMacroTreeEntry> NewGraphDefinition = MakeShareable(new FMacroTreeEntry());
		NewGraphDefinition->Macro = Macro;

		ListViewSource.Add(NewGraphDefinition);
	}
	
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SCustomizableObjectMacroLibraryList::OnRemoveCurrentMacro(UCustomizableObjectMacro* MacroToDelete)
{
	if (MacroToDelete)
	{
		OnRemoveMacro.ExecuteIfBound(MacroToDelete);
		GenerateRowView();
	}
}

#undef LOCTEXT_NAMESPACE
