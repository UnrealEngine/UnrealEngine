// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cells/Activity/ActivityCellWidgetsFactory.h"

#include "Cells/Activity/ActivityWidget.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActivityCellWidgetsFactory)

void UActivityCellWidgetsFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	DataStorageUi.RegisterWidgetPurpose(FActivityWidgetConstructor::GetPurposeID(), FActivityWidgetConstructor::GetPurposeInfo());
}

void UActivityCellWidgetsFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FActivityWidgetConstructor>(
		DataStorageUi.FindPurpose(FActivityWidgetConstructor::GetPurposeID()), TColumn<FTypedElementLabelColumn>());
}
