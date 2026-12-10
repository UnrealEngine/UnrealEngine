// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataViewer/SEntityMetaDataGrid.h"

#include "EntityNameHelpers.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "EntityMetaDataGrid"

namespace UE::EntityMetaData
{

using Editor::Viewer::EGridCellBar;
using Editor::Viewer::EGridRowKind;
using Editor::Viewer::FGridCell;
using Editor::Viewer::FGridColumn;
using Editor::Viewer::FGridRow;
using Editor::Viewer::GetClassDefaultsColor;
using Editor::Viewer::GetLevelColor;
using Editor::Viewer::MakeObjectNameText;
using Editor::Viewer::SEntityMetaDataGrid;

	const FName Editor::Viewer::SEntityMetaDataGrid::PropertyColumnId(TEXT("Property"));

	/** One row of the grid: the property column (expander and label), then one cell per model column. */
	class SEntityMetaDataGridRow : public SMultiColumnTableRow<TSharedPtr<FGridRow>>
	{
	public:
		SLATE_BEGIN_ARGS(SEntityMetaDataGridRow)
		{
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, const TSharedPtr<FGridRow>& InRow, const TArray<FGridColumn>& InColumns)
		{
			Row = InRow;
			Columns = InColumns;
			FSuperRowType::Construct(FSuperRowType::FArguments(), InOwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnId) override
		{
			if (InColumnId == SEntityMetaDataGrid::PropertyColumnId)
			{
				const bool bBold = Row->Kind == EGridRowKind::Component || Row->Kind == EGridRowKind::Entity || Row->Kind == EGridRowKind::MetaDataStruct;
				const FSlateFontInfo Font = bBold ? FAppStyle::GetFontStyle("BoldFont") : FAppStyle::GetFontStyle("NormalFont");
				const FSlateColor Color = Row->bInheritedOnly || Row->bGreyed ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
				const TSharedRef<SWidget> Label = MakeObjectNameText(Row->Label.ToString(), Row->ObjectNames, Color, Font);
				Label->SetToolTipText(Row->Tooltip);
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SExpanderArrow, SharedThis(this))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						Label
					];
			}
			const int32 CellIndex = Columns.IndexOfByPredicate([&InColumnId](const FGridColumn& Column) { return Column.Id == InColumnId; });
			if (!Row->Cells.IsValidIndex(CellIndex))
			{
				return SNullWidget::NullWidget;
			}
			const FGridCell& Cell = Row->Cells[CellIndex];
			const FSlateBrush* Brush = SEntityMetaDataGrid::GetCellBrush(Cell.State);
			// The value first, readable in full when the cell is too narrow for it, then what the cell's state means
			const FText Tooltip = Cell.Tooltip.IsEmpty() ? FText::FromString(Cell.Value) : (Cell.Value.IsEmpty() ? Cell.Tooltip : FText::Format(LOCTEXT("CellValueAndExplanation", "{0}\n\n{1}"), FText::FromString(Cell.Value), Cell.Tooltip));
			const bool bBar = Cell.Bar != EGridCellBar::None;
			const FLinearColor BarColor = Cell.Bar == EGridCellBar::Level ? GetLevelColor(Cell.SourceLevel) : GetClassDefaultsColor();
			return SNew(SHorizontalBox)
				.ToolTipText(Tooltip)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 1.0f, 4.0f, 1.0f)
				[
					// The bar of the level the value comes from (the Composed value and the cell that supplies it)
					SNew(SBox)
					.WidthOverride(3.0f)
					.Visibility(bBar ? EVisibility::Visible : EVisibility::Hidden)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.ColorAndOpacity(BarColor)
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SImage)
					.Image(Brush)
					.Visibility(Brush != nullptr ? EVisibility::Visible : EVisibility::Hidden)
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					MakeObjectNameText(Cell.Value, Cell.ObjectNames, Cell.bGreyed || Row->bGreyed ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground())
				];
		}

	private:
		TSharedPtr<FGridRow> Row;
		TArray<FGridColumn> Columns;
	};

	TSharedRef<SWidget> Editor::Viewer::MakeObjectNameText(const FString& InText, TConstArrayView<FName> InNames, const FSlateColor& InColor, const TAttribute<FSlateFontInfo>& InFont)
	{
		// Where each name's unique suffix is in InText, in order: the start and the end of each, as the Outliner splits an entity's name
		// (FVerseEntityObjectNameEditSink: the base name before SuffixIndex, the suffix from it)
		TArray<TPair<int32, int32>> Suffixes;
		int32 SearchFrom = 0;
		for (const FName Name : InNames)
		{
			if (Name.IsNone())
			{
				continue;
			}
			const FString NameString = Name.ToString();
			const int32 Start = InText.Find(NameString, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom);
			if (Start == INDEX_NONE)
			{
				continue;
			}
			// Past this name whether or not it has a unique suffix: the next name is found after it, not inside it
			SearchFrom = Start + NameString.Len();
			UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult SplitName;
			if (UE::EntityNameHelpers::ParseUniversallyUniqueObjectName(Name, &SplitName))
			{
				Suffixes.Emplace(Start + SplitName.SuffixIndex, Start + NameString.Len());
			}
		}

		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
		auto AddRun = [&Box, &InFont](const FString& Run, const FSlateColor& RunColor)
		{
			if (!Run.IsEmpty())
			{
				Box->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Run))
					.Font(InFont)
					.ColorAndOpacity(RunColor)
				];
			}
		};
		int32 Next = 0;
		for (const TPair<int32, int32>& Suffix : Suffixes)
		{
			AddRun(InText.Mid(Next, Suffix.Key - Next), InColor);
			AddRun(InText.Mid(Suffix.Key, Suffix.Value - Suffix.Key), FSlateColor::UseSubduedForeground());
			Next = Suffix.Value;
		}
		AddRun(InText.Mid(Next), InColor);
		return Box;
	}

	const FSlateBrush* Editor::Viewer::SEntityMetaDataGrid::GetCellBrush(EGridCellState InState)
	{
		switch (InState)
		{
		case EGridCellState::Written:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideHere"));
		case EGridCellState::WrittenInside:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideInside"));
		case EGridCellState::WrittenHereAndInside:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideHereInside"));
		case EGridCellState::SetWhole:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideInherited"));
		case EGridCellState::Added:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideAdded"));
		case EGridCellState::Removed:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideRemoved"));
		case EGridCellState::Alert:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideAlert"));
		case EGridCellState::Undetermined:
			return FAppStyle::GetBrush(TEXT("DetailsView.OverrideUndetermined"));
		case EGridCellState::NotTouched:
		case EGridCellState::InWholeComponent:
			break;
		}
		return nullptr;
	}

	void Editor::Viewer::SEntityMetaDataGrid::Construct(const FArguments& InArgs)
	{
		HeaderRow = SNew(SHeaderRow);
		HeaderRow->AddColumn(SHeaderRow::Column(PropertyColumnId).DefaultLabel(LOCTEXT("Property", "Property")).FillWidth(0.3f));
		ChildSlot
		[
			SAssignNew(TreeView, STreeView<FRowPtr>)
			.TreeItemsSource(&RootRows)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SEntityMetaDataGrid::OnGenerateRow)
			.OnGetChildren(this, &SEntityMetaDataGrid::OnGetChildren)
			.OnExpansionChanged(this, &SEntityMetaDataGrid::OnExpansionChanged)
			.HeaderRow(HeaderRow)
		];
	}

	void Editor::Viewer::SEntityMetaDataGrid::SetModel(const FGridModel& InModel, bool bInExpandAll)
	{
		Columns = InModel.GetColumns();
		RootRows = InModel.GetRootRows();
		bExpandAll = bInExpandAll;

		HeaderRow->ClearColumns();
		HeaderRow->AddColumn(SHeaderRow::Column(PropertyColumnId).DefaultLabel(LOCTEXT("Property", "Property")).FillWidth(0.3f));
		const float ValueWidth = 0.7f / FMath::Max(1, Columns.Num());
		for (const FGridColumn& Column : Columns)
		{
			// The column name over a bar of the level's color (grey for Class defaults, none for Composed)
			const bool bBar = Column.Kind != EGridColumnKind::Composed;
			const FLinearColor BarColor = Column.Kind == EGridColumnKind::Level ? GetLevelColor(Column.LevelIndex) : GetClassDefaultsColor();
			HeaderRow->AddColumn(SHeaderRow::Column(Column.Id)
				.DefaultLabel(Column.Label)
				.DefaultTooltip(Column.Tooltip)
				.FillWidth(ValueWidth)
				.HeaderContent()
				[
					SNew(SBox)
					.HAlign(HAlign_Left)
					.ToolTipText(Column.Tooltip)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							MakeObjectNameText(Column.Label.ToString(), { Column.ObjectName }, FSlateColor::UseForeground())
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.0f, 1.0f, 0.0f, 0.0f)
						[
							SNew(SBox)
							.HeightOverride(3.0f)
							.Visibility(bBar ? EVisibility::Visible : EVisibility::Hidden)
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush(TEXT("WhiteBrush")))
								.ColorAndOpacity(BarColor)
							]
						]
					]
				]);
		}

		// The entity and its components open, or every row: a selection shows the entity's values at once. A row collapsed by default (a
		// removed component) stays closed either way; with bInExpandAll its contents are opened when the user opens it (OnExpansionChanged)
		TreeView->ClearExpandedItems();
		RowsOpenedOnce.Reset();
		ApplyExpansion(RootRows, bInExpandAll);
		TreeView->RebuildList();
	}

	void Editor::Viewer::SEntityMetaDataGrid::ApplyExpansion(const TArray<FRowPtr>& InRows, bool bInExpandAll)
	{
		for (const FRowPtr& Row : InRows)
		{
			if (Row->Children.IsEmpty())
			{
				continue;
			}
			const bool bOpen = !Row->bCollapsedByDefault && (bInExpandAll || Row->Kind == EGridRowKind::Component || Row->Kind == EGridRowKind::Entity);
			TreeView->SetItemExpansion(Row, bOpen);
			if (bInExpandAll)
			{
				ApplyExpansion(Row->Children, bInExpandAll);
			}
		}
	}

	void Editor::Viewer::SEntityMetaDataGrid::OnExpansionChanged(FRowPtr InRow, bool bInExpanded)
	{
		// The tree view forgets the expansion of the rows under a row that was never open, so it is applied the first time the user opens that
		// row; from then on the tree view keeps what the user opened and closed inside it
		if (bInExpanded && bExpandAll && InRow.IsValid() && InRow->bCollapsedByDefault && !RowsOpenedOnce.Contains(InRow))
		{
			RowsOpenedOnce.Add(InRow);
			ApplyExpansion(InRow->Children, /*bInExpandAll*/ true);
		}
	}

	TSharedRef<ITableRow> Editor::Viewer::SEntityMetaDataGrid::OnGenerateRow(FRowPtr InRow, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		return SNew(SEntityMetaDataGridRow, InOwnerTable, InRow, Columns);
	}

	void Editor::Viewer::SEntityMetaDataGrid::OnGetChildren(FRowPtr InRow, TArray<FRowPtr>& OutChildren)
	{
		OutChildren = InRow->Children;
	}
}

#undef LOCTEXT_NAMESPACE
