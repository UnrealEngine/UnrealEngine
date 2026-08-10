// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/AssetTooltip/AssetTooltipWidget.h"

#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TedsAssetDataColumns.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SRowToolTip.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetTooltipWidget)

#define LOCTEXT_NAMESPACE "AssetTooltipWidget"

namespace AssetTooltipWidget::Private
{
	using namespace UE::Editor::DataStorage;

	// Columns pinned to the tooltip header, in the order they must appear.
	TArray<TWeakObjectPtr<const UScriptStruct>> GetHeaderColumns(ICoreProvider& DataStorage)
	{
		TArray<TWeakObjectPtr<const UScriptStruct>> HeaderColumns;
		HeaderColumns.Add(TWeakObjectPtr(FAssetNameColumn::StaticStruct()));
		HeaderColumns.Add(TWeakObjectPtr(FAssetClassColumn::StaticStruct()));

		if (const UScriptStruct* NativeParentClassColumn =
			DataStorage.FindDynamicColumnType<FItemStringAttributeColumn_Experimental>("NativeParentClass"))
		{
			HeaderColumns.Add(TWeakObjectPtr(NativeParentClassColumn));
		}
		return HeaderColumns;
	}

	// Columns that never produce a tooltip cell.
	TConstArrayView<TWeakObjectPtr<const UScriptStruct>> GetExcludedColumns()
	{
		static const TArray<TWeakObjectPtr<const UScriptStruct>> ExcludedColumns(
		{
			TWeakObjectPtr(FSlateColorColumn::StaticStruct())
		});
		return ExcludedColumns;
	}

	struct FPendingCellWidget
	{
		IUiProvider::FWidgetConstructorPtr Constructor;
		TArray<TWeakObjectPtr<const UScriptStruct>> MatchedColumns;
	};

	/**
	 * Finds the widget constructors matching Columns under the given purpose, without constructing widgets yet.
	 * Matched columns are consumed from Columns.
	 */
	TArray<FPendingCellWidget> CollectCellWidgets(IUiProvider& DataStorageUi, RowHandle PurposeRow,
		TArray<TWeakObjectPtr<const UScriptStruct>>& Columns, const FMetaDataView& Arguments)
	{
		TArray<FPendingCellWidget> PendingWidgets;
		auto CollectConstructor = [&PendingWidgets](IUiProvider::FWidgetConstructorPtr Constructor,
			TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumns)
		{
			FPendingCellWidget& Pending = PendingWidgets.AddDefaulted_GetRef();
			Pending.Constructor = MoveTemp(Constructor);
			Pending.MatchedColumns.Append(MatchedColumns.GetData(), MatchedColumns.Num());
			return true;
		};

		DataStorageUi.CreateWidgetConstructors(PurposeRow, IUiProvider::EMatchApproach::LongestMatch, Columns,
			Arguments, CollectConstructor);
		return PendingWidgets;
	}

	// Lowest position of any matched column in ColumnOrder, so cells sort by their column's declared order.
	int32 GetCellSortKey(const FPendingCellWidget& Cell, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnOrder)
	{
		int32 SortKey = MAX_int32;
		for (const TWeakObjectPtr<const UScriptStruct>& Column : Cell.MatchedColumns)
		{
			const int32 Index = ColumnOrder.IndexOfByKey(Column);
			if (Index != INDEX_NONE)
			{
				SortKey = FMath::Min(SortKey, Index);
			}
		}
		return SortKey;
	}

	TSharedPtr<SWidget> ConstructCellWidget(ICoreProvider& DataStorage, IUiProvider& DataStorageUi,
		RowHandle TargetRow, const FPendingCellWidget& Cell, const FMetaDataView& Arguments)
	{
		const RowHandle WidgetRow = DataStorage.AddRow(DataStorageUi.GetWidgetTable());
		if (!DataStorage.IsRowAvailable(WidgetRow))
		{
			return nullptr;
		}

		DataStorage.AddColumn(WidgetRow, FTypedElementRowReferenceColumn{ .Row = TargetRow });
		return DataStorageUi.ConstructWidget(WidgetRow, *Cell.Constructor, Arguments);
	}
} // namespace AssetTooltipWidget::Private

void UAssetTooltipWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FAssetTooltipWidgetConstructor>(
		DataStorageUi.FindPurpose(SRowToolTip::RowToolTipPurposeID),
		TColumn<FAssetNameColumn>() && TColumn<FAssetClassColumn>());
}

FAssetTooltipWidgetConstructor::FAssetTooltipWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetTooltipWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace AssetTooltipWidget::Private;

	const RowHandle CellPurposeRow = DataStorageUi->FindPurpose(
		IUiProvider::FPurposeInfo("General", "Cell", "Tooltip").GeneratePurposeID());

	// Partition the target row's columns: header columns are pinned to the top of the tooltip,
	// excluded columns never render, and everything else forms the body.
	const TArray<TWeakObjectPtr<const UScriptStruct>> HeaderColumnOrderArray = GetHeaderColumns(*DataStorage);
	const TConstArrayView<TWeakObjectPtr<const UScriptStruct>> HeaderColumnOrder = HeaderColumnOrderArray;
	TArray<TWeakObjectPtr<const UScriptStruct>> HeaderColumns;
	TArray<TWeakObjectPtr<const UScriptStruct>> BodyColumns;
	DataStorage->ListColumns(TargetRow,
		[&HeaderColumns, &BodyColumns, HeaderColumnOrder](const UScriptStruct& ColumnType)
		{
			const TWeakObjectPtr<const UScriptStruct> Column(&ColumnType);
			if (HeaderColumnOrder.Contains(Column))
			{
				HeaderColumns.Add(Column);
			}
			else if (!GetExcludedColumns().Contains(Column))
			{
				BodyColumns.Add(Column);
			}
		});

	// The matcher is free to process columns in any order, so sort header cells back into declared order.
	TArray<FPendingCellWidget> HeaderCells = CollectCellWidgets(*DataStorageUi, CellPurposeRow, HeaderColumns, Arguments);
	HeaderCells.StableSort([HeaderColumnOrder](const FPendingCellWidget& Lhs, const FPendingCellWidget& Rhs)
		{
			return GetCellSortKey(Lhs, HeaderColumnOrder) < GetCellSortKey(Rhs, HeaderColumnOrder);
		});
	TArray<FPendingCellWidget> BodyCells = CollectCellWidgets(*DataStorageUi, CellPurposeRow, BodyColumns, Arguments);

	TArray<TSharedRef<SWidget>> HeaderWidgets;
	for (const FPendingCellWidget& HeaderCell : HeaderCells)
	{
		if (TSharedPtr<SWidget> CellWidget = ConstructCellWidget(*DataStorage, *DataStorageUi, TargetRow, HeaderCell, Arguments))
		{
			HeaderWidgets.Add(CellWidget.ToSharedRef());
		}
	}

	TArray<TSharedRef<SWidget>> BodyWidgets;
	for (const FPendingCellWidget& BodyCell : BodyCells)
	{
		if (TSharedPtr<SWidget> CellWidget = ConstructCellWidget(*DataStorage, *DataStorageUi, TargetRow, BodyCell, Arguments))
		{
			BodyWidgets.Add(CellWidget.ToSharedRef());
		}
	}

	const TSharedRef<SVerticalBox> HeaderRows = SNew(SVerticalBox);
	for (const TSharedRef<SWidget>& HeaderWidget : HeaderWidgets)
	{
		HeaderRows->AddSlot()
			.AutoHeight()
			.VAlign(VAlign_Center)
			.Padding(0.f)
			[
				HeaderWidget
			];
	}

	const bool bHasHeader = !HeaderWidgets.IsEmpty();
	const bool bHasBody = !BodyWidgets.IsEmpty();

	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
	if (bHasHeader)
	{
		Content->AddSlot()
			.AutoHeight()
			.Padding(0.f)
			[
				HeaderRows
			];
	}

	if (bHasBody)
	{
		Content->AddSlot()
			.Padding(FMargin(0.f, 0.0f, 0.0f, 6.f))
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.f)
				.ColorAndOpacity(COLOR("#484848FF"))
				.SeparatorImage(FAppStyle::Get().GetBrush("WhiteBrush"))
			];
	}

	for (const TSharedRef<SWidget>& BodyWidget : BodyWidgets)
	{
		Content->AddSlot()
			.AutoHeight()
			.Padding(0.f)
			[
				BodyWidget
			];
	}

	return Content;
}

#undef LOCTEXT_NAMESPACE
