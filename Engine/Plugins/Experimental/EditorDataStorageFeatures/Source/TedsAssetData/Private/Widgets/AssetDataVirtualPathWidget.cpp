// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/AssetDataVirtualPathWidget.h"

#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Internationalization/Text.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "UObject/ObjectMacros.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

void UAssetDataVirtualPathWidgetFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
														IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FAssetDataVirtualPathWidgetConstructor>(TEXT("General.Cell"), TColumn<FVirtualPathColumn_Experimental>());
}

FAssetDataVirtualPathWidgetConstructor::FAssetDataVirtualPathWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FAssetDataVirtualPathWidgetConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage,
	IEditorDataStorageUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);
	static const FMargin ColumnItemPadding(5, 0, 5, 0);

	const FVirtualPathColumn_Experimental* VirtualPathColumn = DataStorage->GetColumn<FVirtualPathColumn_Experimental>(TargetRow);
	TAttribute<FText> VirtualPathView = FText::GetEmpty();

	if (VirtualPathColumn)
	{
		const FString VirtualPathString = TedsAssetDataHelper::RemoveSlashFromStart(VirtualPathColumn->VirtualPath.ToString());
		VirtualPathView = FText::FromString(VirtualPathString);
	}

	return SNew(SBox)
			.Padding(ColumnItemPadding)
			[
				SNew(STextBlock)
				.Text(VirtualPathView)
			];
}
