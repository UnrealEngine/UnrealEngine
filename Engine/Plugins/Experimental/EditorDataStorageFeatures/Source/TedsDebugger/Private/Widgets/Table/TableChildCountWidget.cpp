// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableChildCountWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableChildCountWidget)

#define LOCTEXT_NAMESPACE "TableChildCountWidget"

FTableChildCountWidgetConstructor::FTableChildCountWidgetConstructor()
	: Super(FTableChildCountWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableChildCountWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Text(Binder.BindColumn<FTableChildCountColumn>([](const FTableChildCountColumn& ChildCount)
			{
				return FText::Format(
					LOCTEXT("ChildCount", "{0} {0}|plural(one=variant,other=variants), {1} {1}|plural(one=derivative,other=derivatives)"),
					ChildCount.VariantCount, ChildCount.DerivativeCount);
			}));
}

void FTableChildCountWidgetConstructor::SetFactoryColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& FactoryRowScope) const
{
	DataStorage.ChangeColumns(FactoryRowScope)
		.AddData(FHeaderWidgetSizeColumn::Fixed(ColumnWidth))
		.Commit();
}

#undef LOCTEXT_NAMESPACE
