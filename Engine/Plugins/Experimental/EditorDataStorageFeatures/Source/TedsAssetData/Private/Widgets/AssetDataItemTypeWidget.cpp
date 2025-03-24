// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/AssetDataItemTypeWidget.h"

#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Internationalization/Text.h"
#include "TedsAssetDataColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "UObject/ObjectMacros.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FAssetDataItemTypeWidgetConstructor"

void UAssetDataItemTypeWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetDataItemTypeWidgetConstructor>(DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FAssetClassColumn>() || TColumn<FFolderTag>());
}

FAssetDataItemTypeWidgetConstructor::FAssetDataItemTypeWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetDataItemTypeWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

	static const FMargin ColumnItemPadding(5, 0, 5, 0);

	bool bIsFolder = DataStorage->HasColumns<FFolderTag>(TargetRow);
	TAttribute<FText> ItemTypeAttribute;
	if (bIsFolder)
	{
		ItemTypeAttribute = LOCTEXT("AssetClassFolder", "Folder");
	}
	else
	{
		ItemTypeAttribute = Binder.BindData(&FAssetClassColumn::ClassPath, [](FTopLevelAssetPath InClassPath)
			{
				const FName AssetClass = InClassPath.GetAssetName();
				if (!AssetClass.IsNone())
				{
					return FText::FromName(InClassPath.GetAssetName());
				}
				return LOCTEXT("AssetClass_Invalid", "Invalid or not found");
			});
	}
	return SNew(SBox)
			.Padding(ColumnItemPadding)
			[
				SNew(STextBlock)
				.Text(ItemTypeAttribute)
			];
}

#undef LOCTEXT_NAMESPACE
