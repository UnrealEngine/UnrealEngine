// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableMemoryWidget.h"

#include "Brushes/SlateColorBrush.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableMemoryWidget)

#define LOCTEXT_NAMESPACE "TableMemoryWidget"

FTableMemoryWidgetConstructor::FTableMemoryWidgetConstructor()
	: Super(FTableMemoryWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableMemoryWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	// A standing measurement, so a solid fill rather than the default bar's scrolling progress pattern.
	FProgressBarStyle BarStyle = FAppStyle::Get().GetWidgetStyle<FProgressBarStyle>("ProgressBar");
	BarStyle.SetFillImage(FSlateColorBrush(FStyleColors::Primary));
	BarStyle.SetEnableFillAnimation(false);

	// Hit testable as a whole, since neither the bar nor the overlay is by default and the tooltip would only show over the text.
	return SNew(SOverlay)
		.Visibility(EVisibility::Visible)
		.ToolTipText(Binder.BindColumn<FTableMemoryColumn>(
			[](const FTableMemoryColumn& Memory)
			{
				if (Memory.ChunkMemoryTotal > 0)
				{
					return FText::Format(
						LOCTEXT("MemoryTooltip",
							"Holding {0} in total: {1} of rows, {2} of chunk space no row uses yet and {3} of bookkeeping.\n"
							"{4} of the chunk memory holds rows. The lower that gets, the further the chunk size overshoots "
							"what this table needs."),
						FText::AsMemory(static_cast<uint64>(Memory.TotalSize)),
						FText::AsMemory(static_cast<uint64>(Memory.ChunkMemoryTotal - Memory.WastedSize)),
						FText::AsMemory(static_cast<uint64>(Memory.WastedSize)),
						FText::AsMemory(static_cast<uint64>(Memory.OverheadSize)),
						FText::AsPercent(Memory.Occupancy));
				}
				else
				{
					return FText::Format(
						LOCTEXT("EmptyMemoryTooltip",
							"Holding {0}, all of it bookkeeping, since no chunk is allocated.\n"
							"Most of it is room for the most rows this table has held at once, kept so it can refill without growing "
							"again. Empty tables give that room back once together they keep more than "
							"TEDS.Feature.TableMemoryReclaim.BudgetMiB, leaving only a small amount that depends on the table's columns."),
						FText::AsMemory(static_cast<uint64>(Memory.TotalSize)));
				}
			}))
		+SOverlay::Slot()
		.VAlign(VAlign_Fill)
		[
			SNew(SProgressBar)
			.Style(&BarStyle)
			.Percent(Binder.BindDataCached(&FTableMemoryColumn::Occupancy,
				[](const float& Occupancy)
				{
					return TOptional<float>(Occupancy);
				}))
			// Hidden without chunk memory, since an unset percentage would draw the marquee animation instead of nothing.
			.Visibility(Binder.BindDataCached(&FTableMemoryColumn::ChunkMemoryTotal,
				[](const int64& ChunkMemoryTotal)
				{
					return ChunkMemoryTotal > 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
				}))
		]
		+SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Binder.BindDataCached(&FTableMemoryColumn::TotalSize,
				[](const int64& TotalSize)
				{
					return FText::AsMemory(static_cast<uint64>(TotalSize));
				}))
		];
}

#undef LOCTEXT_NAMESPACE
