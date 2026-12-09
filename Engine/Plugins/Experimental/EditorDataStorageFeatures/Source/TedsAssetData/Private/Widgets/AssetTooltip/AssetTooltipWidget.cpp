// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/AssetTooltip/AssetTooltipWidget.h"

#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/SlateWidgetRun.h"
#include "Framework/Text/TextDecorators.h"
#include "SDocumentationToolTip.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Styling/StyleDefaults.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataModule.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SRowToolTip.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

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

	TConstArrayView<TWeakObjectPtr<const UScriptStruct>> GetLeadingBodyColumns()
	{
		static const TArray<TWeakObjectPtr<const UScriptStruct>> LeadingBodyColumns(
		{
			TWeakObjectPtr(FVirtualPathColumn_Experimental::StaticStruct())
		});
		return LeadingBodyColumns;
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
		TSharedPtr<SWidget> CellWidget = DataStorageUi.ConstructWidget(WidgetRow, *Cell.Constructor, Arguments);

		// ConstructWidget returns the container, so an empty cell only shows as null content on the widget row.
		const FTypedElementSlateWidgetReferenceColumn* WidgetReference = DataStorage.GetColumn<FTypedElementSlateWidgetReferenceColumn>(WidgetRow);
		if (!CellWidget || (WidgetReference && WidgetReference->Widget.Pin() == SNullWidget::NullWidget))
		{
			DataStorage.RemoveRow(WidgetRow);
			return nullptr;
		}
		return CellWidget;
	}

	FSlateWidgetRun::FWidgetRunInfo CreateExpandPromptKeybindWidget(const FTextRunInfo& InRunInfo, const ISlateStyle* InStyle)
	{
		TSharedRef<SWidget> CtrlAltWidget = SNew(SBox)
			.Padding(5.f, 0.f)
			[
				SNew(SBorder)
				.VAlign(VAlign_Center)
				.BorderImage(FAppStyle::GetBrush("AssetThumbnail.ToolTip.CommandBorder"))
				[
					SNew(STextBlock)
					.TextStyle(&FAppStyle::GetWidgetStyle<FTextBlockStyle>("AssetThumbnail.Tooltip.MoreInfoText"))
#if PLATFORM_MAC
					.Text(LOCTEXT("ExpandPromptCommandOption", " Command + Option "))
#else
					.Text(LOCTEXT("ExpandPromptCtrlAlt", " Ctrl + Alt "))
#endif
				]
			];
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const int16 Baseline = FontMeasure->GetBaseline(FStyleDefaults::GetFontInfo());

		return FSlateWidgetRun::FWidgetRunInfo(CtrlAltWidget, Baseline - 2);
	}

	// Content-Browser-style "Hold Ctrl + Alt for more" prompt; 
	// Mirrors AssetThumbnails::GetDefaultToolTip.
	TSharedRef<SWidget> CreateExpandPrompt()
	{
		return SNew(SRichTextBlock)
			.TextStyle(&FAppStyle::GetWidgetStyle<FTextBlockStyle>("AssetThumbnail.Tooltip.MoreInfoText"))
			.Justification(ETextJustify::Center)
			.Text(LOCTEXT("ExpandPrompt", "Hold<WrappedCommand/>for more"))
			+ SRichTextBlock::WidgetDecorator(TEXT("WrappedCommand"), FWidgetDecorator::FCreateWidget::CreateStatic(&CreateExpandPromptKeybindWidget));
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

	// Partition the target row's columns: header columns are pinned to the top of the tooltip, excluded columns never render,
	// tag columns are skipped unless metadata storage is on since the metadata section built from the asset data covers them,
	// and everything else forms the body.
	const TArray<TWeakObjectPtr<const UScriptStruct>> HeaderColumnOrderArray = GetHeaderColumns(*DataStorage);
	const TConstArrayView<TWeakObjectPtr<const UScriptStruct>> HeaderColumnOrder = HeaderColumnOrderArray;
	const bool bSkipTagColumns = !UE::Editor::AssetData::FTedsAssetDataModule::GetChecked().IsAssetDataMetadataStorageEnabled();
	TArray<TWeakObjectPtr<const UScriptStruct>> HeaderColumns;
	TArray<TWeakObjectPtr<const UScriptStruct>> BodyColumns;
	DataStorage->ListColumns(TargetRow,
		[&HeaderColumns, &BodyColumns, HeaderColumnOrder, bSkipTagColumns](const UScriptStruct& ColumnType)
		{
			const TWeakObjectPtr<const UScriptStruct> Column(&ColumnType);
			if (HeaderColumnOrder.Contains(Column))
			{
				HeaderColumns.Add(Column);
			}
			else if (!GetExcludedColumns().Contains(Column)
				&& !(bSkipTagColumns && ColumnType.IsChildOf(FItemAttributeBaseColumn_Experimental::StaticStruct())))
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
	BodyCells.StableSort([](const FPendingCellWidget& Lhs, const FPendingCellWidget& Rhs)
		{
			return GetCellSortKey(Lhs, GetLeadingBodyColumns()) < GetCellSortKey(Rhs, GetLeadingBodyColumns());
		});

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

	TSharedRef<SVerticalBox> SummaryContent = SNew(SVerticalBox);
	if (bHasHeader)
	{
		SummaryContent->AddSlot()
			.AutoHeight()
			.Padding(0.f)
			[
				HeaderRows
			];
	}

	if (!bHasBody)
	{
		return SummaryContent;
	}

	// The separator closes the summary, sitting above the Ctrl+Alt prompt and the extended section.
	SummaryContent->AddSlot()
		.Padding(FMargin(0.f, 0.0f, 0.0f, 6.f))
		.AutoHeight()
		[
			SNew(SSeparator)
			.Orientation(Orient_Horizontal)
			.Thickness(1.f)
			.ColorAndOpacity(COLOR("#484848FF"))
			.SeparatorImage(FAppStyle::Get().GetBrush("WhiteBrush"))
		];

	TSharedRef<SVerticalBox> ExtendedContent = SNew(SVerticalBox);
	for (const TSharedRef<SWidget>& BodyWidget : BodyWidgets)
	{
		ExtendedContent->AddSlot()
			.AutoHeight()
			.Padding(0.f)
			[
				BodyWidget
			];
	}

	// The collapse tag lives on the owning table viewer's widget row; standalone tooltips have no viewer row and stay expanded.
	const RowHandle TableViewerRowHandle = TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow);
	FAttributeBinder TableViewerBinder(TableViewerRowHandle, DataStorage);
	const TAttribute<bool> AlwaysExpandToolTip = TableViewerBinder.BindColumnsPresence<FCollapsedRowToolTipsTag>(
		[](bool bCollapsed)
		{
			return !bCollapsed;
		});

	return SNew(SDocumentationToolTip)
		.OverridePromptContent(
			SNew(SBox)
			.Padding(FMargin(0.f, 2.f, 0.f, 0.f))
			[
				CreateExpandPrompt()
			])
		.OverrideExtendedToolTipContent(
			SNew(SBox)
			.Padding(FMargin(9.f, -9.f, 10.f, 6.f))
			[
				ExtendedContent
			])
		.AlwaysExpandTooltip(AlwaysExpandToolTip)
		[
			SummaryContent
		];
}

#undef LOCTEXT_NAMESPACE
