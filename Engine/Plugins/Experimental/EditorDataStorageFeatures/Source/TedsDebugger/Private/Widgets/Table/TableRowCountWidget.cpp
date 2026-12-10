// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableRowCountWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableRowCountWidget)

#define LOCTEXT_NAMESPACE "TableRowCountWidget"

FTableRowCountWidgetConstructor::FTableRowCountWidgetConstructor()
	: Super(FTableRowCountWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableRowCountWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Margin(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
		.Text(Binder.BindColumn<FTableRowCountColumn>([](const FTableRowCountColumn& RowCount)
			{
				return FText::Format(LOCTEXT("RowCount", "{0} ({1})"),
					FText::AsNumber(RowCount.RowCount), FText::AsNumber(RowCount.PeakRowCount));
			}))
		.ToolTipText(Binder.BindColumn<FTableRowCountColumn>([](const FTableRowCountColumn& RowCount)
			{
				return FText::Format(
					LOCTEXT("RowCountTooltip",
						"Currently {0} {0}|plural(one=row,other=rows) in use, peak was {1} {1}|plural(one=row,other=rows)."),
					RowCount.RowCount, RowCount.PeakRowCount);
			}));
}

void FTableRowCountWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn::Fixed(ColumnWidth))
		.Commit();
}

#undef LOCTEXT_NAMESPACE
