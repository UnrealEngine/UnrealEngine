// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/EntitySpreadsheetCellWidgets.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Columns/TedsSpreadsheetColumns.h"
#include "DataStorage/Queries/Conditions.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "TedsSpreadsheetCellWidget.h"
#include "Widgets/OutlinerCDOTextWidget.h"
#include "Widgets/OutlinerEntityTextWidget.h"
#include "Widgets/OutlinerUnsavedWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntitySpreadsheetCellWidgets)

void UEntitySpreadsheetCellWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle SpreadsheetCellPurpose = DataStorageUi.FindPurpose(UTedsSpreadsheetCellWidgetFactory::GetSpreadsheetCellPurposeID());

	DataStorageUi.RegisterWidgetFactory<FSpreadsheetEntityTextWidgetConstructor>(SpreadsheetCellPurpose,
		TColumn<FTypedElementLabelColumn>() && TColumn<FEntityTag>());

	DataStorageUi.RegisterWidgetFactory<FOutlinerUnsavedWidgetConstructor>(SpreadsheetCellPurpose,
		TColumn<FTedsPrimaryPackageObjectTag>());
}

FSpreadsheetEntityTextWidgetConstructor::FSpreadsheetEntityTextWidgetConstructor()
	: FOutlinerEntityTextWidgetConstructor(FSpreadsheetEntityTextWidgetConstructor::StaticStruct())
	, FOutlinerCDOTextWidgetConstructor(FSpreadsheetEntityTextWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FSpreadsheetEntityTextWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage->HasColumns<FTypedElementClassDefaultObjectTag>(TargetRow))
	{
		return FOutlinerCDOTextWidgetConstructor::CreateWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
	}
	if (DataStorage->HasColumns<FSpreadsheetCellReadOnlyTag>(WidgetRow))
	{
		return FOutlinerEntityTextWidgetConstructor::CreateNonEditableWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
	}
	return FOutlinerEntityTextWidgetConstructor::CreateWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
}
