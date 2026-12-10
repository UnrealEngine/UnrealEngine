// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableChunkConfigWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableChunkConfigWidget)

#define LOCTEXT_NAMESPACE "TableChunkConfigWidget"

FTableChunkConfigWidgetConstructor::FTableChunkConfigWidgetConstructor()
	: Super(FTableChunkConfigWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableChunkConfigWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Margin(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
		.Text(Binder.BindColumn<FTableChunkConfigColumn>([](const FTableChunkConfigColumn& ChunkConfig)
			{
				return FText::Format(LOCTEXT("ChunkConfig", "{0} x {1}"),
					FText::AsMemory(static_cast<uint64>(ChunkConfig.ChunkMemorySize)),
					FText::AsNumber(ChunkConfig.RowsPerChunk));
			}))
		.ToolTipText(Binder.BindColumn<FTableChunkConfigColumn>([](const FTableChunkConfigColumn& ChunkConfig)
			{
				return FText::Format(LOCTEXT("ChunkConfigTooltip", "{0} rows per {1} chunk"),
					FText::AsNumber(ChunkConfig.RowsPerChunk),
					FText::AsMemory(static_cast<uint64>(ChunkConfig.ChunkMemorySize)));
			}));
}

void FTableChunkConfigWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn::Fixed(ColumnWidth))
		.Commit();
}

#undef LOCTEXT_NAMESPACE
