// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableWidgetFactory.h"

#include "Elements/Columns/TableColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Widgets/Table/TableChildCountWidget.h"
#include "Widgets/Table/TableChunkConfigWidget.h"
#include "Widgets/Table/TableChunkCountWidget.h"
#include "Widgets/Table/TableColumnCountWidget.h"
#include "Widgets/Table/TableDrainCountWidget.h"
#include "Widgets/Table/TableMemoryWidget.h"
#include "Widgets/Table/TableNameWidget.h"
#include "Widgets/Table/TableRowCountWidget.h"
#include "Widgets/Table/TableTypeWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableWidgetFactory)

void UTableWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle GeneralPurpose = DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID());
	const RowHandle HeaderPurpose =
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("General", "Header", NAME_None).GeneratePurposeID());

	// Matching both columns makes this win over the type only widget below, which still serves viewers without the name.
	DataStorageUi.RegisterWidgetFactory<FTableNameWidgetConstructor>(
		GeneralPurpose, TColumn<FTypedElementLabelColumn>() && TColumn<FTableTypeColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableNameHeaderWidgetConstructor>(
		HeaderPurpose, TColumn<FTypedElementLabelColumn>() && TColumn<FTableTypeColumn>());

	DataStorageUi.RegisterWidgetFactory<FTableTypeWidgetConstructor>(GeneralPurpose, TColumn<FTableTypeColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableTypeHeaderWidgetConstructor>(HeaderPurpose, TColumn<FTableTypeColumn>());

	DataStorageUi.RegisterWidgetFactory<FTableChunkConfigWidgetConstructor>(GeneralPurpose, TColumn<FTableChunkConfigColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableChildCountWidgetConstructor>(GeneralPurpose, TColumn<FTableChildCountColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableColumnCountWidgetConstructor>(GeneralPurpose, TColumn<FTableColumnCountColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableRowCountWidgetConstructor>(GeneralPurpose, TColumn<FTableRowCountColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableChunkCountWidgetConstructor>(GeneralPurpose, TColumn<FTableChunkCountColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableDrainCountWidgetConstructor>(GeneralPurpose, TColumn<FTableDrainCountColumn>());
	DataStorageUi.RegisterWidgetFactory<FTableMemoryWidgetConstructor>(GeneralPurpose, TColumn<FTableMemoryColumn>());
}
