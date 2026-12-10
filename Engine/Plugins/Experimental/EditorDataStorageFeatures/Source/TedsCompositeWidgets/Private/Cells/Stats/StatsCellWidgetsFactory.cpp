// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cells/Stats/StatsCellWidgetsFactory.h"

#include "Cells/Stats/StatCountWidget.h"
#include "Cells/Stats/StatMemoryWidget.h"
#include "Cells/Stats/StatNameWidget.h"
#include "Cells/Stats/StatPercentageWidget.h"
#include "Cells/Stats/StatValueWidget.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsAlertColumns.h"
#include "TedsAlerts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StatsCellWidgetsFactory)

#define LOCTEXT_NAMESPACE "StatsCellWidgets"

namespace UE::Editor::DataStorage::Private
{
	static const FName MissingStatGroupAlertName("MissingStatGroup");
} // namespace UE::Editor::DataStorage::Private

void UStatsCellWidgetsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// A statistic added below a group that doesn't exist yet waits with an unresolved parent until the group is added.
	const UScriptStruct* UnresolvedParentColumn = DataStorage.GetUnresolvedParentColumnType(DataStorage.GetStatHierarchy());
	if (UnresolvedParentColumn)
	{
		DataStorage.RegisterQuery(
			Select(TEXT("Alert statistic missing its group"),
				FObserver(FObserver::EEvent::Add, UnresolvedParentColumn),
				[](IQueryContext& Context, RowHandle Row)
				{
					Alerts::AddAlert(Context, Row, UE::Editor::DataStorage::Private::MissingStatGroupAlertName,
						LOCTEXT("MissingStatGroup", "The statistics group this statistic was added to doesn't exist."),
						Columns::FAlertColumnType::Warning);
				})
			.Where()
				.All<FStatNameColumn>()
			.Compile());

		DataStorage.RegisterQuery(
			Select(TEXT("Clear alert of statistic that found its group"),
				FObserver(FObserver::EEvent::Remove, UnresolvedParentColumn),
				[](IQueryContext& Context, RowHandle Row)
				{
					Alerts::RemoveAlert(Context, Row, UE::Editor::DataStorage::Private::MissingStatGroupAlertName);
				})
			.Where()
				.All<FStatNameColumn>()
			.Compile());
	}
}

void UStatsCellWidgetsFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	DataStorageUi.RegisterWidgetPurpose(FStatValueWidgetConstructor::GetPurposeID(), FStatValueWidgetConstructor::GetPurposeInfo());
}

void UStatsCellWidgetsFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// Matched on the name alone, as the description is optional.
	DataStorageUi.RegisterWidgetFactory<FStatNameWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FStatNameColumn>());

	DataStorageUi.RegisterWidgetFactory<FStatCountWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FStatCountColumn>());

	DataStorageUi.RegisterWidgetFactory<FStatPercentageWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FStatPercentageColumn>());

	DataStorageUi.RegisterWidgetFactory<FStatMemoryWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FStatMemoryColumn>());

	// Registered without columns, as it picks its own once it can see the row it's presenting.
	DataStorageUi.RegisterWidgetFactory<FStatValueWidgetConstructor>(
		DataStorageUi.FindPurpose(FStatValueWidgetConstructor::GetPurposeID()));
}

#undef LOCTEXT_NAMESPACE
