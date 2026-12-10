// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableDrainCountWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableDrainCountWidget)

#define LOCTEXT_NAMESPACE "TableDrainCountWidget"

FTableDrainCountWidgetConstructor::FTableDrainCountWidgetConstructor()
	: Super(FTableDrainCountWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableDrainCountWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Margin(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
		.Text(Binder.BindDataCached(&FTableDrainCountColumn::DrainCount,
			[](const int32& DrainCount)
			{
				return FText::AsNumber(DrainCount);
			}))
		.ToolTipText(Binder.BindDataCached(&FTableDrainCountColumn::DrainCount,
			[](const int32& DrainCount)
			{
				return FText::Format(
					LOCTEXT("DrainCountTooltip",
						"Emptied {0} {0}|plural(one=time,other=times) since the table was created. A drain is every row leaving the "
						"table at once.\n"
						"A high count means rows keep cycling through this table, often from being moved between its variants."),
					DrainCount);
			}));
}

void FTableDrainCountWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn::Fixed(ColumnWidth))
		.Commit();
}

#undef LOCTEXT_NAMESPACE
