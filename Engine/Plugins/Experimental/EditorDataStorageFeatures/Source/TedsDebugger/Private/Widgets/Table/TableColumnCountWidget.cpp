// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableColumnCountWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableColumnCountWidget)

FTableColumnCountWidgetConstructor::FTableColumnCountWidgetConstructor()
	: Super(FTableColumnCountWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableColumnCountWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Margin(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
		.Text(Binder.BindDataCached(&FTableColumnCountColumn::ColumnCount,
			[](const int32& ColumnCount)
			{
				return FText::AsNumber(ColumnCount);
			}));
}

void FTableColumnCountWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn::Fixed(ColumnWidth))
		.Commit();
}
