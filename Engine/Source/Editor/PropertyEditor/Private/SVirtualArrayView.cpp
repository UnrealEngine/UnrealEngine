// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SVirtualArrayView.h"

#include "DetailLayoutBuilder.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InputCoreTypes.h"
#include "Misc/StringBuilder.h"
#include "Styling/AppStyle.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "VirtualArrayView"

namespace UE::PropertyEditor::Private
{
	/** Id of the index column the view adds in front of the data source columns. */
	const FName VirtualArrayIndexColumnId("VirtualArrayRowIndex");

	/** Height of the scrollable area. Large arrays are navigated by scrolling or by jumping to an index. */
	constexpr float VirtualArrayViewHeight = 300.0f;

	/** Quotes a field only when CSV requires it. */
	FString EscapeCsvField(const FString& InField)
	{
		const bool bNeedsQuotes = InField.Contains(TEXT(",")) || InField.Contains(TEXT("\"")) || InField.Contains(TEXT("\n")) || InField.Contains(TEXT("\r"));
		if (!bNeedsQuotes)
		{
			return InField;
		}

		return FString::Printf(TEXT("\"%s\""), *InField.Replace(TEXT("\""), TEXT("\"\"")));
	}

	/** Row displaying a single element. Built only while the element is scrolled into view. */
	class SVirtualArrayTableRow : public SMultiColumnTableRow<FVirtualArrayRow>
	{
	public:
		SLATE_BEGIN_ARGS(SVirtualArrayTableRow) {}
			SLATE_ARGUMENT(FVirtualArrayRow, Row)
			SLATE_ARGUMENT(TSharedPtr<IVirtualArrayDataSource>, DataSource)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
		{
			Row = InArgs._Row;
			DataSource = InArgs._DataSource;

			FSuperRowType::FArguments RowArgs;
			RowArgs.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow"));

			SMultiColumnTableRow<FVirtualArrayRow>::Construct(RowArgs, InOwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override
		{
			if (InColumnName == VirtualArrayIndexColumnId)
			{
				return SNew(SBox)
					.VAlign(VAlign_Center)
					.Padding(FMargin(3.0f, 2.0f))
					[
						SNew(STextBlock)
						.Font(IDetailLayoutBuilder::GetDetailFontItalic())
						.Justification(ETextJustify::Right)
						.Text(FText::AsNumber(Row.Index, &FNumberFormattingOptions::DefaultNoGrouping()))
					];
			}

			return SNew(SBox)
				.VAlign(VAlign_Center)
				.Padding(FMargin(3.0f, 2.0f))
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(this, &SVirtualArrayTableRow::GetCellText, InColumnName)
				];
		}

	private:
		FText GetCellText(FName InColumnName) const
		{
			return DataSource.IsValid() ? DataSource->GetCellText(Row.Index, InColumnName) : FText::GetEmpty();
		}

		FVirtualArrayRow Row;
		TSharedPtr<IVirtualArrayDataSource> DataSource;
	};
}

void SVirtualArrayView::Construct(const FArguments& InArgs, const TSharedRef<IVirtualArrayDataSource>& InDataSource)
{
	using namespace UE::PropertyEditor::Private;

	DataSource = InDataSource;
	ColumnVisibility = InArgs._ColumnVisibility.IsValid() ? InArgs._ColumnVisibility : MakeShared<FVirtualArrayColumnVisibility>();

	SAssignNew(HeaderRow, SHeaderRow)
		.Style(&FAppStyle::Get().GetWidgetStyle<FHeaderRowStyle>("PropertyTable.HeaderRow"))
		.CanSelectGeneratedColumn(true)
		.OnHiddenColumnsListChanged(FSimpleDelegate::CreateSP(this, &SVirtualArrayView::HandleHiddenColumnsChanged));

	RebuildColumns();
	RebuildRows();

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFontItalic())
				.Text(this, &SVirtualArrayView::GetSummaryText)
				.ToolTipText(LOCTEXT("ViewTooltip", "Select rows and press Ctrl+C, or right click, to copy them as CSV."))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 8.0f, 0.0f)
			[
				SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				.OnGetMenuContent(this, &SVirtualArrayView::OpenColumnMenu)
				.ToolTipText(LOCTEXT("ColumnVisibilityTooltip", "Choose which columns are visible."))
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("ColumnVisibilityButton", "Columns..."))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("ScrollToRowLabel", "Go To"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(72.0f)
				[
					SNew(SNumericEntryBox<int32>)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.AllowSpin(false)
					.MinValue(0)
					.Value(this, &SVirtualArrayView::GetScrollToRowValue)
					.OnValueCommitted_Lambda([this](int32 InValue, ETextCommit::Type)
					{
						ScrollToRow(InValue);
					})
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(VirtualArrayViewHeight)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
				.Padding(1.0f)
				[
					SAssignNew(ListView, SListView<FVirtualArrayRow>)
					.ListItemsSource(&Rows)
					.SelectionMode(ESelectionMode::Multi)
					.OnGenerateRow(this, &SVirtualArrayView::GenerateRow)
					.OnContextMenuOpening(this, &SVirtualArrayView::OpenContextMenu)
					.OnKeyDownHandler(this, &SVirtualArrayView::HandleListKeyDown)
					.HeaderRow(HeaderRow)
				]
			]
		]
	];
}

void SVirtualArrayView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Cells read their values while painting, so only structural changes have to be detected. Both checks are
	// constant time, which keeps following changes made from anywhere cheap regardless of the element count.
	if (DataSource->GetColumnsVersion() != CachedColumnsVersion)
	{
		RebuildColumns();
		ListView->RebuildList();
	}

	if (DataSource->GetNumRows() != CachedNumRows)
	{
		RebuildRows();
		ListView->RequestListRefresh();
	}
}

void SVirtualArrayView::RebuildColumns()
{
	using namespace UE::PropertyEditor::Private;

	CachedColumnsVersion = DataSource->GetColumnsVersion();

	Columns.Reset();
	Columns.Add({ VirtualArrayIndexColumnId, LOCTEXT("IndexColumn", "Index") });
	DataSource->GetColumns(Columns);

	// Default visibility only applies the first time a column shows up, so it never overrides a choice the user made.
	for (const FVirtualArrayColumn& Column : Columns)
	{
		bool bIsAlreadyKnown = false;
		ColumnVisibility->KnownColumnIds.Add(Column.Id, &bIsAlreadyKnown);

		if (!bIsAlreadyKnown && !Column.bVisibleByDefault)
		{
			ColumnVisibility->HiddenColumnIds.AddUnique(Column.Id);
		}
	}

	TGuardValue<bool> RebuildingColumnsGuard(bIsRebuildingColumns, true);
	HeaderRow->ClearColumns();

	for (const FVirtualArrayColumn& Column : Columns)
	{
		SHeaderRow::FColumn::FArguments ColumnArgs = SHeaderRow::Column(Column.Id)
			.DefaultLabel(Column.Label)
			.HAlignCell(HAlign_Fill)
			.VAlignCell(VAlign_Center);

		// The index column identifies the row rather than carrying data, so it keeps a fixed width sized from the
		// largest index. Every other column shares the remaining width so the table spans the whole panel.
		if (Column.Id == VirtualArrayIndexColumnId)
		{
			ColumnArgs.HAlignHeader(HAlign_Right);
			ColumnArgs.FixedWidth(GetIndexColumnWidth());
		}
		else
		{
			ColumnArgs.FillWidth(1.0f);
		}

		HeaderRow->AddColumn(ColumnArgs);

		if (Column.Id != VirtualArrayIndexColumnId && ColumnVisibility->HiddenColumnIds.Contains(Column.Id))
		{
			HeaderRow->SetShowGeneratedColumn(Column.Id, false);
		}
	}
}

void SVirtualArrayView::RebuildRows()
{
	using namespace UE::PropertyEditor::Private;

	CachedNumRows = DataSource->GetNumRows();

	// Rows are plain indices, so only the entries past the previous count need to be written.
	const int32 PreviousNumRows = Rows.Num();
	Rows.SetNum(CachedNumRows);

	for (int32 RowIndex = PreviousNumRows; RowIndex < CachedNumRows; ++RowIndex)
	{
		Rows[RowIndex].Index = RowIndex;
	}

	HeaderRow->SetColumnWidth(VirtualArrayIndexColumnId, GetIndexColumnWidth());
}

float SVirtualArrayView::GetIndexColumnWidth() const
{
	const int32 NumRows = DataSource->GetNumRows();

	int32 NumDigits = 1;
	for (int32 RemainingIndices = FMath::Max(NumRows - 1, 0); RemainingIndices >= 10; RemainingIndices /= 10)
	{
		++NumDigits;
	}

	constexpr float DigitWidth = 8.0f;
	constexpr float CellPadding = 12.0f;
	constexpr float MinIndexColumnWidth = 40.0f;

	return FMath::Max((NumDigits * DigitWidth) + CellPadding, MinIndexColumnWidth);
}

TSharedRef<ITableRow> SVirtualArrayView::GenerateRow(FVirtualArrayRow InRow, const TSharedRef<STableViewBase>& InOwnerTable)
{
	using namespace UE::PropertyEditor::Private;

	return SNew(SVirtualArrayTableRow, InOwnerTable)
		.Row(InRow)
		.DataSource(DataSource);
}

void SVirtualArrayView::HandleHiddenColumnsChanged()
{
	if (bIsRebuildingColumns)
	{
		return;
	}

	// The header only knows the current columns, so keep the choices made for columns that are gone for now, such as
	// custom data floats that come back once the float count grows again.
	ColumnVisibility->HiddenColumnIds.RemoveAll([this](FName HiddenColumnId)
	{
		return Columns.ContainsByPredicate([HiddenColumnId](const FVirtualArrayColumn& Column)
		{
			return Column.Id == HiddenColumnId;
		});
	});

	ColumnVisibility->HiddenColumnIds.Append(HeaderRow->GetHiddenColumnIds());
}

TSharedRef<SWidget> SVirtualArrayView::OpenColumnMenu()
{
	using namespace UE::PropertyEditor::Private;

	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/false, nullptr);
	MenuBuilder.BeginSection("VirtualArrayColumnVisibility", LOCTEXT("ColumnVisibilitySection", "Visible Columns"));

	for (const FVirtualArrayColumn& Column : Columns)
	{
		if (Column.Id == VirtualArrayIndexColumnId)
		{
			continue;
		}

		MenuBuilder.AddMenuEntry(
			Column.Label,
			FText::Format(LOCTEXT("ColumnVisibilityEntryTooltip", "Show or hide {0}."), Column.Label),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SVirtualArrayView::ToggleColumnVisibility, Column.Id),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SVirtualArrayView::IsColumnVisible, Column.Id)),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);
	}

	MenuBuilder.EndSection();
	return MenuBuilder.MakeWidget();
}

void SVirtualArrayView::ToggleColumnVisibility(FName InColumnId)
{
	HeaderRow->SetShowGeneratedColumn(InColumnId, !HeaderRow->ShouldGeneratedColumn(InColumnId));
}

bool SVirtualArrayView::IsColumnVisible(FName InColumnId) const
{
	return HeaderRow->ShouldGeneratedColumn(InColumnId);
}

TSharedPtr<SWidget> SVirtualArrayView::OpenContextMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/true, nullptr);

	MenuBuilder.BeginSection("VirtualArrayActions", LOCTEXT("ActionsSection", "Elements"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyRows", "Copy"),
			LOCTEXT("CopyRowsTooltip", "Copy the selected elements as CSV."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
			FUIAction(
				FExecuteAction::CreateSP(this, &SVirtualArrayView::CopySelectedRows, false),
				FCanExecuteAction::CreateSP(this, &SVirtualArrayView::HasSelectedRows)));

		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyRowsWithHeader", "Copy With Header"),
			LOCTEXT("CopyRowsWithHeaderTooltip", "Copy the selected elements as CSV, preceded by the column names."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SVirtualArrayView::CopySelectedRows, true),
				FCanExecuteAction::CreateSP(this, &SVirtualArrayView::HasSelectedRows)));

		MenuBuilder.AddMenuEntry(
			LOCTEXT("SelectAllRows", "Select All"),
			LOCTEXT("SelectAllRowsTooltip", "Select every element in the list."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVirtualArrayView::SelectAllRows)));
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

FReply SVirtualArrayView::HandleListKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.IsControlDown() && InKeyEvent.GetKey() == EKeys::C)
	{
		CopySelectedRows(/*bInIncludeHeader*/false);
		return FReply::Handled();
	}

	if (InKeyEvent.IsControlDown() && InKeyEvent.GetKey() == EKeys::A)
	{
		SelectAllRows();
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

void SVirtualArrayView::ScrollToRow(int32 InRowIndex)
{
	ScrollToRowIndex = FMath::Clamp(InRowIndex, 0, FMath::Max(CachedNumRows - 1, 0));

	if (Rows.IsValidIndex(ScrollToRowIndex))
	{
		ListView->RequestScrollIntoView(Rows[ScrollToRowIndex]);
	}
}

void SVirtualArrayView::SelectAllRows()
{
	ListView->SetItemSelection(Rows, true, ESelectInfo::Direct);
}

bool SVirtualArrayView::HasSelectedRows() const
{
	return ListView->GetNumItemsSelected() > 0;
}

void SVirtualArrayView::CopySelectedRows(bool bInIncludeHeader) const
{
	const FString ClipboardText = BuildClipboardText(bInIncludeHeader);
	if (!ClipboardText.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*ClipboardText);
	}
}

FString SVirtualArrayView::GetCellCopyText(int32 InRowIndex, FName InColumnId) const
{
	using namespace UE::PropertyEditor::Private;

	if (InColumnId == VirtualArrayIndexColumnId)
	{
		return FString::FromInt(InRowIndex);
	}

	return DataSource->GetCellCopyText(InRowIndex, InColumnId);
}

FString SVirtualArrayView::BuildClipboardText(bool bInIncludeHeader) const
{
	using namespace UE::PropertyEditor::Private;

	TArray<FVirtualArrayRow> SelectedRows = ListView->GetSelectedItems();

	// Selections can outlive elements removed elsewhere since the rows were last refreshed.
	SelectedRows.RemoveAll([this](const FVirtualArrayRow& SelectedRow)
	{
		return SelectedRow.Index >= CachedNumRows;
	});

	if (SelectedRows.IsEmpty())
	{
		return FString();
	}

	// Selection order follows how the rows were clicked, but copied data is far more useful in element order.
	SelectedRows.Sort([](const FVirtualArrayRow& Lhs, const FVirtualArrayRow& Rhs)
	{
		return Lhs.Index < Rhs.Index;
	});

	TStringBuilder<1024> ClipboardText;

	if (bInIncludeHeader)
	{
		for (int32 ColumnIndex = 0; ColumnIndex < Columns.Num(); ++ColumnIndex)
		{
			if (ColumnIndex > 0)
			{
				ClipboardText.Append(TEXT(","));
			}

			ClipboardText.Append(EscapeCsvField(Columns[ColumnIndex].Label.ToString()));
		}

		ClipboardText.Append(LINE_TERMINATOR);
	}

	for (const FVirtualArrayRow& SelectedRow : SelectedRows)
	{
		for (int32 ColumnIndex = 0; ColumnIndex < Columns.Num(); ++ColumnIndex)
		{
			if (ColumnIndex > 0)
			{
				ClipboardText.Append(TEXT(","));
			}

			ClipboardText.Append(EscapeCsvField(GetCellCopyText(SelectedRow.Index, Columns[ColumnIndex].Id)));
		}

		ClipboardText.Append(LINE_TERMINATOR);
	}

	return FString(ClipboardText);
}

FText SVirtualArrayView::GetSummaryText() const
{
	return FText::Format(LOCTEXT("SummaryFmt", "{0} {0}|plural(one=element,other=elements)"), FText::AsNumber(CachedNumRows));
}

TOptional<int32> SVirtualArrayView::GetScrollToRowValue() const
{
	return ScrollToRowIndex;
}

#undef LOCTEXT_NAMESPACE
