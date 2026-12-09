// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Placeholders/EntityPlaceholderQueries.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Columns/TedsOutlinerColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Framework/Commands/UIAction.h"
#include "TedsAlerts.h"
#include "ToolMenu.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPlaceholderQueries)


#define LOCTEXT_NAMESPACE "EntityPlaceholderQueries"

void UEntityPlaceholderQueries::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	SetupQueries_AddEntityComponentPlaceholderInfo(DataStorage);
	SetupQueries_AddSubobjectPlaceholderInfo(DataStorage);
	SetupQueries_RemovePlaceholderAlert(DataStorage);
}

void UEntityPlaceholderQueries::SetupQueries_AddEntityComponentPlaceholderInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Columns;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::SceneGraphUtil;
	using namespace UE::Editor::DataStorage;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add entity or component placeholder info"),
			FObserver::OnAdd<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				UObject* Object = ObjectColumn.Object.Get();
				if (Object == nullptr)
				{
					return;
				}

				static FName AlertName("PlaceholderAlert");
				constexpr uint8 DefaultAlertPriority = 127;
				// Add alert
				if (Object->IsA<verse::entity>())
				{
					Alerts::AddAlert(Context, Row, AlertName,
						LOCTEXT("PlaceholderEntityErrorColumn",
							"An error was encountered while loading this entity and a placeholder was provided instead.\n"
							"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
							"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
						FAlertColumnType::Error, DefaultAlertPriority, {}, UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
				}
				else if (Object->IsA<verse::component>())
				{
					Alerts::AddAlert(Context, Row, AlertName,
						LOCTEXT("PlaceholderComponentErrorColumn",
							"An error was encountered while loading this component and a placeholder was provided instead.\n"
							"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
							"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
						FAlertColumnType::Error);
				}								
			})
		.Where()
			.Any<FEntityTag, FEntityComponentTag>()
		.Compile());
}

void UEntityPlaceholderQueries::SetupQueries_AddSubobjectPlaceholderInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Columns;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add subobject placeholder info"),
			FObserver::OnAdd<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				const UObject* ObjectPtr = Object.Object.Get();
				const UClass* PlaceholderClass = ObjectPtr ? ObjectPtr->GetClass() : nullptr;

				FString NewLabelString = FText::Format(
					LOCTEXT("SubobjectPlaceholderDisplayName", "(Missing Class) {0}"),
					FText::FromString(GetNameSafe(PlaceholderClass)))
					.ToString();

				const uint64 LabelHash = CityHash64(
					reinterpret_cast<const char*>(*NewLabelString),
					NewLabelString.Len() * sizeof(**NewLabelString));

				Context.AddColumn(Row, FTypedElementLabelColumn{ .Label = MoveTemp(NewLabelString) });
				Context.AddColumn(Row, FTypedElementLabelHashColumn{ .LabelHash = LabelHash });

				static FName AlertName("PlaceholderAlert");
				Alerts::AddAlert(Context, Row, AlertName,
					LOCTEXT("SubobjectPlaceholderErrorColumn",
						"An error was encountered while loading this subobject and a placeholder was provided instead.\n"
						"This is likely due to a Verse compilation error or a renamed Verse class.\n"
						"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
					FAlertColumnType::Error);
			})
		.Where()
			.None<FEntityTag, FEntityComponentTag>()
		.Compile());
}

void UEntityPlaceholderQueries::SetupQueries_RemovePlaceholderAlert(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Remove placeholder alert when placeholder is removed"),
			FObserver::OnRemove<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				static const FName AlertName("PlaceholderAlert");
				Alerts::RemoveAlert(Context, Row, AlertName);
			})
		.Compile());
}

#undef LOCTEXT_NAMESPACE
