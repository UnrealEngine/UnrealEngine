// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "Framework/Commands/UIAction.h"
#include "TedsAlerts.h"
#include "ToolMenu.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPlaceholderQueries)


#define LOCTEXT_NAMESPACE "EntityPlaceholderQueries"

void UEntityPlaceholderQueries::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	SetupQueries_AddPlaceholderMenusIfApplicable(DataStorage);
	SetupQueries_AddSubobjectPlaceholderInfo(DataStorage);
}

void UEntityPlaceholderQueries::SetupQueries_AddPlaceholderMenusIfApplicable(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Columns;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::SceneGraphUtil;
	using namespace UE::Editor::DataStorage;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add placeholder column to entity"),
			FObserver::OnAdd<FTypedElementPropertyBagPlaceholderTypeInfoColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementPropertyBagPlaceholderTypeInfoColumn& ObjectType, const FTableRowParentColumn& ParentColumn, const FTypedElementUObjectColumn& ObjectColumn)
			{
				// Get the parent entity from the parent column
				const RowHandle ParentRow = ParentColumn.Parent;

				// Get the base type so we know if we're dealing with an entity or a component
				const UStruct* ForBaseType = ObjectType.InferredBaseType.Get();
				if (ForBaseType == nullptr)
				{
					return;
				}

				static FName AlertName("PlaceholderAlert");
				// Add alert
				if (ForBaseType->IsChildOf<verse::entity>())
				{
					Alerts::AddAlert(Context, Row, AlertName,
						LOCTEXT("PlaceholderEntityErrorColumn",
							"An error was encountered while loading this entity and a placeholder was provided instead.\n"
							"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
							"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
						FAlertColumnType::Warning);
				}
				else if (ForBaseType->IsChildOf<verse::component>())
				{
					Alerts::AddAlert(Context, Row, AlertName,
						LOCTEXT("PlaceholderComponentErrorColumn",
							"An error was encountered while loading this component and a placeholder was provided instead.\n"
							"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
							"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name."),
						FAlertColumnType::Warning);
				}

				// Add a column that will add a context menu option to delete the placeholder
				FTedsOutlinerContextMenuColumn PlaceholderSection;

				UObject* Object = ObjectColumn.Object.Get();
				if (Object == nullptr)
				{
					return;
				}

				// Entity placeholder case
				if (ForBaseType->IsChildOf<verse::entity>())
				{
					PlaceholderSection.OnCreateContextMenu = MakeShared<FTedsOutlinerContextMenuDelegate>();
					PlaceholderSection.OnCreateContextMenu->BindLambda([Row, ParentRow, Object](UToolMenu* ToolMenu, SSceneOutliner& SceneOutliner)
						{
							ICoreProvider* DataStorageInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
							if (DataStorageInterface == nullptr)
							{
								return;
							}

							FToolMenuSection& Section = ToolMenu->AddSection("PlaceholderFixup", LOCTEXT("PlaceholderFixup", "Placeholder Object Fixup"));
							Section.AddMenuEntry
							(
								"PlaceholderDeleteHandle",
								LOCTEXT("PlaceholderDelete_Title", "Delete Placeholder Object"),
								LOCTEXT("PlaceholderDelete_ToolTip", "Delete placeholder object. Data will be lost!"),
								FSlateIcon(),
								FUIAction
								(
									FExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]()
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (verse::entity* ParentAsEntity = Cast<verse::entity>(ObjectColumnValue->Object.Get()))
												{
													UE::SceneGraphAPI::DestroyEntityPlaceholder(ParentAsEntity, Object);
												}
											}
										}),

									FCanExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]() -> bool
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (UObject* ParentObject = ObjectColumnValue->Object.Get())
												{
													verse::entity* ParentAsEntity = Cast<verse::entity>(ParentObject);
													return ParentAsEntity != nullptr;
												}
											}

											return false;
										})
								)
							);
							
							Section.AddMenuEntry
							(
								"PlaceholderRedirectHandle",
								LOCTEXT("EntityPlaceholderRedirect_Title", "Redirect Placeholder Object"),
								LOCTEXT("EntityPlaceholderRedirect_ToolTip", "Redirect placeholder object to another class"),
								FSlateIcon(),
								FUIAction
								(
									FExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]()
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (verse::entity* ParentAsEntity = Cast<verse::entity>(ObjectColumnValue->Object.Get()))
												{
													
												}
											}
										}),

									FCanExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]() -> bool
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (UObject* ParentObject = ObjectColumnValue->Object.Get())
												{
													verse::entity* ParentAsEntity = Cast<verse::entity>(ParentObject);
													return ParentAsEntity != nullptr;
												}
											}

											return false;
										})
								)
							);
						});

					Context.AddColumn<FTedsOutlinerContextMenuColumn>(Row, MoveTemp(PlaceholderSection));
				}
				// Component placeholder case
				else if (ForBaseType->IsChildOf<verse::component>())
				{
					PlaceholderSection.OnCreateContextMenu = MakeShared<FTedsOutlinerContextMenuDelegate>();
					PlaceholderSection.OnCreateContextMenu->BindLambda([Row, ParentRow, Object](UToolMenu* ToolMenu, SSceneOutliner& SceneOutliner)
						{
							ICoreProvider* DataStorageInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
							if (DataStorageInterface == nullptr)
							{
								return;
							}

							FToolMenuSection& Section = ToolMenu->AddSection("PlaceholderFixup", LOCTEXT("PlaceholderFixup", "Placeholder Object Fixup"));
							Section.AddMenuEntry
							(
								"PlaceholderDeleteHandle",
								LOCTEXT("PlaceholderDelete_Title", "Delete Placeholder Object"),
								LOCTEXT("PlaceholderDelete_ToolTip", "Delete placeholder object. Data will be lost!"),
								FSlateIcon(),
								FUIAction
								(
									FExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]()
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (verse::entity* ParentAsEntity = Cast<verse::entity>(ObjectColumnValue->Object.Get()))
												{
													UE::SceneGraphAPI::DestroyComponentPlaceholder(ParentAsEntity, Object);
												}
											}
										}),

									FCanExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]() -> bool
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (UObject* ParentObject = ObjectColumnValue->Object.Get())
												{
													verse::entity* ParentAsEntity = Cast<verse::entity>(ParentObject);
													return ParentAsEntity != nullptr;
												}
											}

											return false;
										})
								)
							);

							Section.AddMenuEntry
							(
								"PlaceholderRedirectHandle",
								LOCTEXT("ComponentPlaceholderRedirect_Title", "Redirect Placeholder Object"),
								LOCTEXT("ComponentPlaceholderRedirect_ToolTip", "Redirect placeholder object to another class"),
								FSlateIcon(),
								FUIAction
								(
									FExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]()
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (verse::entity* ParentAsEntity = Cast<verse::entity>(ObjectColumnValue->Object.Get()))
												{
													
												}
											}
										}),

									FCanExecuteAction::CreateLambda([Row, ParentRow, Object, DataStorageInterface]() -> bool
										{
											if (FTypedElementUObjectColumn* ObjectColumnValue = DataStorageInterface->GetColumn<FTypedElementUObjectColumn>(ParentRow))
											{
												if (UObject* ParentObject = ObjectColumnValue->Object.Get())
												{
													verse::entity* ParentAsEntity = Cast<verse::entity>(ParentObject);
													return ParentAsEntity != nullptr;
												}
											}

											return false;
										})
								)
							);
						});

					Context.AddColumn<FTedsOutlinerContextMenuColumn>(Row, MoveTemp(PlaceholderSection));
				}								
			})
		.Where()
			.All<FTypedElementPropertyBagPlaceholderTag>()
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
					LOCTEXT("SubobjectPlaceholderDisplayName", "(Unresolved) {0}"),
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
					FAlertColumnType::Warning);
			})
		.Where()
			.None<FEntityTag, FEntityComponentTag>()
		.Compile());
}

#undef LOCTEXT_NAMESPACE
