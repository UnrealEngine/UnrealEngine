// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableChunkCountWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableChunkCountWidget)

#define LOCTEXT_NAMESPACE "TableChunkCountWidget"

FTableChunkCountWidgetConstructor::FTableChunkCountWidgetConstructor()
	: Super(FTableChunkCountWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableChunkCountWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Margin(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
		.Text(Binder.BindColumn<FTableChunkCountColumn>([](const FTableChunkCountColumn& ChunkCount)
			{
				return FText::Format(LOCTEXT("ChunkCount", "{0} ({1})"),
					FText::AsNumber(ChunkCount.ChunkCount), FText::AsNumber(ChunkCount.PeakChunkCount));
			}))
		.ToolTipText(Binder.BindColumn<FTableChunkCountColumn>([](const FTableChunkCountColumn& ChunkCount)
			{
				return FText::Format(
					LOCTEXT("ChunkCountTooltip",
						"Currently {0} {0}|plural(one=chunk,other=chunks), {1} of which hold memory, peak was {2} "
						"{2}|plural(one=chunk,other=chunks)."),
					ChunkCount.ChunkCount, ChunkCount.AllocatedChunkCount, ChunkCount.PeakChunkCount);
			}));
}

void FTableChunkCountWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn::Fixed(ColumnWidth))
		.Commit();
}

#undef LOCTEXT_NAMESPACE
