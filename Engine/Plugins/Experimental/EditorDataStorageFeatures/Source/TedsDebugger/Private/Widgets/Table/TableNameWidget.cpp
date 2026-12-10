// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableNameWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Table/TableTypeWidget.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableNameWidget)

#define LOCTEXT_NAMESPACE "TableNameWidget"

FTableNameWidgetConstructor::FTableNameWidgetConstructor()
	: Super(FTableNameWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableNameWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Debug;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.DesiredSizeOverride(FVector2D(TableTypeIconSize, TableTypeIconSize))
			.ColorAndOpacity(FSlateColor::UseForeground())
			.Image(Binder.BindDataCached(&FTableTypeColumn::Type,
				[](const EEditorDataStorageTableType& Type) -> const FSlateBrush*
				{
					return GetTableTypeIcon(Type);
				}))
			.ToolTipText(Binder.BindDataCached(&FTableTypeColumn::Type,
				[](const EEditorDataStorageTableType& Type) -> FText
				{
					return GetTableTypeText(Type);
				}))
		]
		+SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.Padding(IconToNameSpacing, 0.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(Binder.BindText(&FTypedElementLabelColumn::Label))
			.ToolTipText(Binder.BindText(&FTypedElementLabelColumn::Label))
		];
}

void FTableNameWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn{ .ColumnSizeMode = EColumnSizeMode::Fill, .Width = ColumnFill })
		.Commit();
}

FTableNameHeaderWidgetConstructor::FTableNameHeaderWidgetConstructor()
	: Super(FTableNameHeaderWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableNameHeaderWidgetConstructor::CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	// No tooltip, so the column keeps the one describing both of its columns and listing what it can be sorted by.
	return SNew(STextBlock)
		.Text(LOCTEXT("TableNameHeader", "Table"));
}

#undef LOCTEXT_NAMESPACE
