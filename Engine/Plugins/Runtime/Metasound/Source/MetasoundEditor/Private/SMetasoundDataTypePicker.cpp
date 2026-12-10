// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMetasoundDataTypePicker.h"

#include "Algo/AllOf.h"
#include "Algo/Sort.h"
#include "MetaSoundGraphPanelPinFactory.h"
#include "Styling/AppStyle.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "MetasoundEditor"

namespace Metasound::Editor
{
	void SMetaSoundDataTypePicker::Construct(const FArguments& InArgs)
	{
		AllDataTypes = InArgs._DataTypes;
		SelectedDataType = InArgs._SelectedDataType;
		OnDataTypePicked = InArgs._OnDataTypePicked;

		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(180.0f)
			.MaxDesiredHeight(320.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f)
				[
					SAssignNew(SearchBox, SSearchBox)
					.HintText(LOCTEXT("DataTypePickerSearchHint", "Search types"))
					.OnTextChanged(this, &SMetaSoundDataTypePicker::OnFilterTextChanged)
					.OnTextCommitted(this, &SMetaSoundDataTypePicker::OnFilterTextCommitted)
					.OnKeyDownHandler(this, &SMetaSoundDataTypePicker::OnFilterKeyDown)
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SAssignNew(ListView, SListView<FItem>)
					.ListItemsSource(&Items)
					.SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SMetaSoundDataTypePicker::MakeRow)
					.OnSelectionChanged(this, &SMetaSoundDataTypePicker::OnSelectionChanged)
				]
			]
		];

		RefreshItems();
	}

	TSharedPtr<SWidget> SMetaSoundDataTypePicker::GetWidgetToFocus() const
	{
		return SearchBox;
	}

	TArray<FName> SMetaSoundDataTypePicker::FilterDataTypes(TConstArrayView<FName> InDataTypes, const FString& InFilter)
	{
		TArray<FString> Words;
		InFilter.ParseIntoArrayWS(Words);

		TArray<FName> Result;
		for (const FName& DataType : InDataTypes)
		{
			const FString Name = DataType.ToString();
			if (Algo::AllOf(Words, [&Name](const FString& Word) { return Name.Contains(Word, ESearchCase::IgnoreCase); }))
			{
				Result.AddUnique(DataType);
			}
		}
		Algo::Sort(Result, FNameLexicalLess());
		return Result;
	}

	TSharedRef<SWidget> SMetaSoundDataTypePicker::MakeDataTypeDot(TAttribute<FName> InDataTypeName)
	{
		return SNew(SImage)
			.Image(FAppStyle::GetBrush("Icons.FilledCircle"))
			.ColorAndOpacity_Lambda([InDataTypeName]()
			{
				const TSharedRef<FMetaSoundGraphPanelPinFactory> PinFactory = FMetaSoundGraphPanelPinFactory::GetChecked();
				const FEdGraphPinType* PinType = PinFactory->FindPinType(InDataTypeName.Get());
				return FSlateColor(PinType ? PinFactory->GetPinColor(*PinType) : FLinearColor::White);
			})
			.DesiredSizeOverride(FVector2D(8.0f, 8.0f));
	}

	void SMetaSoundDataTypePicker::RefreshItems()
	{
		Items.Reset();
		const FName Selected = SelectedDataType.Get();
		FItem SelectedItem;
		for (const FName& DataType : FilterDataTypes(AllDataTypes, FilterText.ToString()))
		{
			FItem& Item = Items.Add_GetRef(MakeShared<FName>(DataType));
			if (DataType == Selected)
			{
				SelectedItem = Item;
			}
		}

		ListView->RequestListRefresh();

		// Keep a selection while filtering so Enter always has a target: the current type if it is visible, else the first match.
		const FItem Target = SelectedItem.IsValid() ? SelectedItem : (Items.IsEmpty() ? FItem() : Items[0]);
		if (Target.IsValid())
		{
			ListView->SetSelection(Target, ESelectInfo::Direct);
			ListView->RequestScrollIntoView(Target);
		}
		else
		{
			ListView->ClearSelection();
		}
	}

	void SMetaSoundDataTypePicker::Pick(const FItem& InItem)
	{
		if (InItem.IsValid())
		{
			OnDataTypePicked.ExecuteIfBound(*InItem);
		}
	}

	TSharedRef<ITableRow> SMetaSoundDataTypePicker::MakeRow(FItem InItem, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		const FName DataType = *InItem;
		const bool bIsCurrent = DataType == SelectedDataType.Get();
		return SNew(STableRow<FItem>, InOwnerTable)
			.Padding(FMargin(6.0f, 2.0f))
			.AddMetaData<FTagMetaData>(FTagMetaData(FName(*FString::Printf(TEXT("MetaSoundDataTypePicker.%s"), *DataType.ToString()))))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					MakeDataTypeDot(DataType)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromName(DataType))
					.HighlightText_Lambda([this]() { return FilterText; })
					.Font(bIsCurrent ? FAppStyle::GetFontStyle("BoldFont") : FAppStyle::GetFontStyle("NormalFont"))
				]
			];
	}

	void SMetaSoundDataTypePicker::OnFilterTextChanged(const FText& InText)
	{
		FilterText = InText;
		RefreshItems();
	}

	void SMetaSoundDataTypePicker::OnFilterTextCommitted(const FText& InText, ETextCommit::Type InCommitType)
	{
		if (InCommitType == ETextCommit::OnEnter)
		{
			const TArray<FItem> Selected = ListView->GetSelectedItems();
			Pick(Selected.IsEmpty() ? FItem() : Selected[0]);
		}
	}

	FReply SMetaSoundDataTypePicker::OnFilterKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
	{
		const FKey Key = InKeyEvent.GetKey();
		if ((Key == EKeys::Up || Key == EKeys::Down) && !Items.IsEmpty())
		{
			const TArray<FItem> Selected = ListView->GetSelectedItems();
			const int32 Current = Selected.IsEmpty() ? INDEX_NONE : Items.IndexOfByKey(Selected[0]);
			const int32 Next = FMath::Clamp(Current + (Key == EKeys::Up ? -1 : 1), 0, Items.Num() - 1);
			ListView->SetSelection(Items[Next], ESelectInfo::OnNavigation);
			ListView->RequestScrollIntoView(Items[Next]);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	void SMetaSoundDataTypePicker::OnSelectionChanged(FItem InItem, ESelectInfo::Type InSelectInfo)
	{
		// Filtering and arrow keys move the selection. Only a click picks.
		if (InSelectInfo == ESelectInfo::OnMouseClick)
		{
			Pick(InItem);
		}
	}
} // namespace Metasound::Editor

#undef LOCTEXT_NAMESPACE
