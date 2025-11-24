// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsAlertsFactory.h"

#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsAlerts.h"
#include "Templates/UnrealTemplate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsAlertsFactory)

const FName UTedsAlertsFactory::AlertChainTableName = "Alerts chain";
const FName UTedsAlertsFactory::UnsortedAlertChainTableName = "Alerts chain (unsorted)";
const FName UTedsAlertsFactory::AlertConditionName = FName(TEXT("Alerts"));

void UTedsAlertsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	ChainTable = DataStorage.RegisterTable<FTedsAlertColumn, FTedsAlertChainTag>(AlertChainTableName);
	UnsortedChainTable = DataStorage.RegisterTable<FTedsUnsortedAlertChainTag>(ChainTable, UnsortedAlertChainTableName);
}

void UTedsAlertsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterSubQueries(DataStorage);
	RegisterSortUnsortedAlertsQuery(DataStorage);
	RegisterOnRemoveQueries(DataStorage);
	RegisterChildAlertUpdatesQueries(DataStorage);
}

UE::Editor::DataStorage::TableHandle UTedsAlertsFactory::GetAlertChainTable() const
{
	return ChainTable;
}

UE::Editor::DataStorage::TableHandle UTedsAlertsFactory::GetUnsortedAlertChainTable() const
{
	return UnsortedChainTable;
}

UE::Editor::DataStorage::QueryHandle UTedsAlertsFactory::GetSortedAlertsQuery() const
{
	return SortedAlertsQuery;
}

UE::Editor::DataStorage::QueryHandle UTedsAlertsFactory::GetUnsortedAlertsQuery() const
{
	return UnsortedAlertsQuery;
}

void UTedsAlertsFactory::RegisterAlertHierarchy(UE::Editor::DataStorage::ICoreProvider& DataStorage, const FName& InHierarchyName)
{
	using namespace UE::Editor::DataStorage::Queries;

	FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(InHierarchyName);
	
	if (DataStorage.IsValidHierarchyHandle(HierarchyHandle) && !RegisteredHierarchies.Contains(InHierarchyName))
	{
		RegisterOnAddHierarchyQueries(DataStorage, HierarchyHandle);
		RegisterOnRemoveHierarchyQueries(DataStorage, HierarchyHandle);
		RegisterParentUpdatesHierarchyQueries(DataStorage, HierarchyHandle);
		RegisterChildAlertHierarchyUpdatesQueries(DataStorage, InHierarchyName, HierarchyHandle);

		RegisteredHierarchies.Add(InHierarchyName);
	}
}

void UTedsAlertsFactory::RegisterSubQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	SortedAlertsQuery = DataStorage.RegisterQuery(
		Select()
			.ReadWrite<FTedsAlertColumn>()
		.Where()
			.None<FTedsUnsortedAlertChainTag>()
		.Compile());

	UnsortedAlertsQuery = DataStorage.RegisterQuery(
		Select()
			.ReadWrite<FTedsAlertColumn>()
		.Where()
			.All<FTedsUnsortedAlertChainTag>()
		.Compile());
	
	AlertActionQuery = DataStorage.RegisterQuery(
		Select()
			.ReadWrite<FTedsAlertActionColumn>()
		.Compile());

	AlertHierarchyQuery = DataStorage.RegisterQuery(
		Select()
			.ReadWrite<FTedsAlertHierarchyColumn>()
		.Compile());

	ChildAlertColumnReadWriteQuery = DataStorage.RegisterQuery(
		Select()
			.ReadWrite<FTedsChildAlertColumn>()
		.Compile());
}

void UTedsAlertsFactory::RegisterSortUnsortedAlertsQuery(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	constexpr int32 AlertActionQueryIndex = 1;
	constexpr int32 AlertHierarchyQueryIndex = 2;

	DataStorage.RegisterQuery(
		Select("Sort unsorted alerts", FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Update)),
			[](IQueryContext& NewAlertContext, RowHandle NewAlertRow, FTedsAlertColumn& NewAlert)
			{
				RowHandle NextRow = NewAlert.NextAlert;
				while (NewAlertContext.IsRowAssigned(NextRow))
				{
					// Walk the chain and add link at the appropriate spot. This can include the row with the active alert.
					NewAlertContext.RunSubquery(0, NextRow, CreateSubqueryCallbackBinding([NewAlertRow, &NewAlert, &NewAlertContext, &NextRow]
						(ISubqueryContext& Context, RowHandle TargetRow, FTedsAlertColumn& TargetAlert)
						{
							if (NewAlert.AlertType > TargetAlert.AlertType ||
								(NewAlert.AlertType == TargetAlert.AlertType && NewAlert.Priority >= TargetAlert.Priority))
							{
								// if the row is not the active alert, then simply link up.
								// Note that "NextAlert" at this point still contains the row that has the active alert.
								if (NewAlert.NextAlert == TargetRow)
								{
									if (TargetAlert.Message.IsEmpty())
									{
										// This is a placeholder so override it.
										AssignAlert(Context, TargetRow, TargetAlert, NewAlertContext, NewAlertRow, NewAlert, AlertActionQueryIndex, AlertHierarchyQueryIndex);
									}
									else
									{
										// The active alert needs to be replaced so swap the active alert with the new alert.
										SwapAlerts(Context, TargetRow, TargetAlert, NewAlertContext, NewAlertRow, NewAlert, AlertActionQueryIndex, AlertHierarchyQueryIndex);
									}
									// (Re)calculate child alerts.
									Context.ActivateQueries(AlertConditionName);
								}
								else
								{
									// Found a spot in the chain. To avoid having to track the previous entry, just swap the 
									// alert at that spot with the new one and chain them up.
									SwapAlerts(Context, TargetRow, TargetAlert, NewAlertContext, NewAlertRow, NewAlert, AlertActionQueryIndex, AlertHierarchyQueryIndex);
								}
								NextRow = InvalidRowHandle;
							}
							else
							{
								if (TargetAlert.NextAlert == InvalidRowHandle)
								{
									// End of the chain so append at the end.
									AppendAlert(TargetAlert, NewAlertContext, NewAlertRow, NewAlert);
									NextRow = InvalidRowHandle;
								}
								else
								{
									// Go to the next row in the chain to check that one.
									NextRow = TargetAlert.NextAlert;
								}
							}
						}));
				}
			})
		.Where()
			.Any<FTedsUnsortedAlertChainTag>()
		.DependsOn()
			.SubQuery(SortedAlertsQuery)
			.SubQuery(AlertActionQuery)
			.SubQuery(AlertHierarchyQuery)
		.Compile());
}

void UTedsAlertsFactory::RegisterOnRemoveQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorage.RegisterQuery(
		Select("Remove active alert", FObserver::OnRemove<FTedsAlertColumn>(),
			[](IQueryContext& Context, RowHandle Row, const FTedsAlertColumn& Alert)
			{
				// Delete all entries in the alert chain.
				RowHandle NextRow = Alert.NextAlert;
				while (Context.RunSubquery(0, NextRow, CreateSubqueryCallbackBinding(
					[&NextRow](ISubqueryContext& Context, RowHandle Row, FTedsAlertColumn& Alert)
					{
						NextRow = Alert.NextAlert;
						Context.RemoveRow(Row);
					})).Count > 0);


				// Remove any alerts that haven't been processed yet.
				Context.RunSubquery(1, CreateSubqueryCallbackBinding(
					[&Alert](ISubqueryContext& Context, RowHandle Row, FTedsAlertColumn& PendingAlert)
					{
						if (Alert.Name == PendingAlert.Name)
						{
							Context.RemoveRow(Row);
						}
					}));

				Context.RemoveColumns<FTedsAlertHierarchyColumn, FTedsAlertActionColumn>(Row);

				// Update any alert parents.
				Context.ActivateQueries(AlertConditionName);
			})
		.Where()
			.None<FTedsAlertChainTag>()
		.DependsOn()
			.SubQuery(SortedAlertsQuery)
			.SubQuery(UnsortedAlertsQuery)
		.Compile());
}

void UTedsAlertsFactory::RegisterChildAlertUpdatesQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			"Clear child alerts",
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::PreUpdate))
				.MakeActivatable(AlertConditionName),
			[](IQueryContext& Context, RowHandle Row, FTedsChildAlertColumn& ChildAlert)
			{
				ResetChildAlertCounters(ChildAlert);
			})
		.Where()
			.None<FTedsAlertChainTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			"Remove unused child alerts",
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::PostUpdate))
				.MakeActivatable(AlertConditionName),
			[](IQueryContext& Context, RowHandle Row, FTedsChildAlertColumn& ChildAlert)
			{
				for (size_t It = 0; It < static_cast<size_t>(FTedsAlertColumnType::MAX); ++It)
				{
					if (ChildAlert.Counts[It] != 0)
					{
						return;
					}
				}
				Context.RemoveColumns<FTedsChildAlertColumn, FTedsAlertHierarchyColumn>(Row);
				Context.AddColumns<FTypedElementSyncBackToWorldTag>(Row);
			})
		.Compile());
}


void UTedsAlertsFactory::RegisterOnAddHierarchyQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::FHierarchyHandle InHierarchyHandle)
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select("Register alert with parent on alert hierarchy add", FObserver::OnAdd<FTedsAlertHierarchyColumn>(),
			[InHierarchyHandle](IQueryContext& Context, RowHandle Row, const FTedsAlertHierarchyColumn& AlertHierarchyColumn)
			{
				if (AlertHierarchyColumn.HierarchyHandle == InHierarchyHandle)
				{
					Context.ActivateQueries(AlertConditionName);
				}
			})
		.Where()
			.All(DataStorage.GetChildTagType(InHierarchyHandle)) // Only need to do an update pass if there are parents.
			.None<FTedsAlertChainTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select("Register alert with parent on parent add (FHierarchyHandle)",
			FObserver(FObserver::EEvent::Add, DataStorage.GetChildTagType(InHierarchyHandle)),
			[InHierarchyHandle](IQueryContext& Context, RowHandle Row, const FTedsAlertHierarchyColumn& AlertHierarchyColumn)
			{
				if (AlertHierarchyColumn.HierarchyHandle == InHierarchyHandle)
				{
					Context.ActivateQueries(AlertConditionName);
				}
			})
		.Where()
			.Any<FTedsAlertColumn, FTedsChildAlertColumn>()
			.None<FTedsAlertChainTag>()
		.Compile());
}

void UTedsAlertsFactory::RegisterOnRemoveHierarchyQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::FHierarchyHandle InHierarchyHandle)
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select("Update alert upon parent removal", FObserver(FObserver::EEvent::Remove, DataStorage.GetChildTagType(InHierarchyHandle)),
			[InHierarchyHandle](IQueryContext& Context, RowHandle Row, const FTedsAlertHierarchyColumn& AlertHierarchyColumn)
			{
				if (AlertHierarchyColumn.HierarchyHandle == InHierarchyHandle)
				{
					Context.ActivateQueries(AlertConditionName);
				}
			})
		.Where()
			.Any<FTedsAlertColumn, FTedsChildAlertColumn>()
			.None<FTedsAlertChainTag>()
		.Compile());
}

void UTedsAlertsFactory::RegisterParentUpdatesHierarchyQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::FHierarchyHandle InHierarchyHandle)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	if (const UScriptStruct* ParentChangedColumnType = DataStorage.GetParentChangedColumnType(InHierarchyHandle))
	{
		DataStorage.RegisterQuery(
			Select(
			"Trigger alert update if alert or child alert's parent changed", 
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
			[InHierarchyHandle](IQueryContext& Context, RowHandle Row, const FTedsAlertHierarchyColumn& AlertHierarchyColumn)
			{
				if (AlertHierarchyColumn.HierarchyHandle == InHierarchyHandle)
				{
					Context.ActivateQueries(AlertConditionName);
				}
			})
		.Where()
			.All(ParentChangedColumnType)
			.Any<FTedsAlertColumn, FTedsChildAlertColumn>()
			.None<FTedsAlertChainTag>()
		.Compile());
	}
}

void UTedsAlertsFactory::RegisterChildAlertHierarchyUpdatesQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage, const FName& InHierarchyName, UE::Editor::DataStorage::FHierarchyHandle InHierarchyHandle)
{
	using namespace UE::Editor::DataStorage::Queries;
    
	DataStorage.RegisterQuery(
		Select(
			"Add missing child alerts",
			FPhaseAmble(FPhaseAmble::ELocation::Preamble, EQueryTickPhase::PostPhysics)
				.MakeActivatable(AlertConditionName),
			[InHierarchyHandle](IQueryContext& Context, RowHandle Row, const FTedsAlertHierarchyColumn& AlertHierarchyColumn)
			{
				if (AlertHierarchyColumn.HierarchyHandle == InHierarchyHandle)
				{
					RowHandle ParentRow = Context.GetParentRow(Row);
					if (Context.IsRowAssigned(ParentRow))
					{
						AddChildAlertsToHierarchy(Context, ParentRow, AlertHierarchyColumn.HierarchyHandle);
					}
				}
			})
		.AccessesHierarchy(InHierarchyName)
		.Where()
			.None<FTedsAlertChainTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			"Increment child alerts",
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Update))
				.MakeActivatable(AlertConditionName),
			[InHierarchyHandle](IQueryContext& Context, RowHandle Row, FTedsAlertColumn& Alert, const FTedsAlertHierarchyColumn& AlertHierarchyColumn)
			{
				if (AlertHierarchyColumn.HierarchyHandle == InHierarchyHandle)
				{
					IncrementParents(Context, Context.GetParentRow(Row), Alert.AlertType, 0);
				}
			})
		.AccessesHierarchy(InHierarchyName)
		.Where()
			.None<FTedsAlertChainTag>()
		.DependsOn()
			.SubQuery(ChildAlertColumnReadWriteQuery)
		.Compile());
}

void UTedsAlertsFactory::AssignAlert(
	UE::Editor::DataStorage::ISubqueryContext& TargetContext, UE::Editor::DataStorage::RowHandle TargetRow, FTedsAlertColumn& Target,
	UE::Editor::DataStorage::IQueryContext& SourceContext, UE::Editor::DataStorage::RowHandle SourceRow, FTedsAlertColumn& Source,
	int32 AlertActionQueryIndex, int32 AlertHierarchyQueryIndex)
{
	Target = MoveTemp(Source);
	Target.NextAlert = UE::Editor::DataStorage::InvalidRowHandle;

	// Assign Alert Action
	FTedsAlertActionColumn* TargetAction = GetAction(SourceContext, TargetRow, AlertActionQueryIndex);
	FTedsAlertActionColumn* SourceAction = GetAction(SourceContext, SourceRow, AlertActionQueryIndex);
	if (SourceAction)
	{
		if (TargetAction)
		{
			*TargetAction = MoveTemp(*SourceAction);
		}
		else
		{
			SourceContext.AddColumn(TargetRow, MoveTemp(*SourceAction));
		}
	}
	else
	{
		if (TargetAction)
		{
			TargetContext.RemoveColumns<FTedsAlertActionColumn>(TargetRow);
		}
	}

	// Assign Alert Hierarchy
	FTedsAlertHierarchyColumn* TargetHierarchy = GetHierarchy(SourceContext, TargetRow, AlertHierarchyQueryIndex);
	FTedsAlertHierarchyColumn* SourceHierarchy = GetHierarchy(SourceContext, SourceRow, AlertHierarchyQueryIndex);
	if (SourceHierarchy)
	{
		if (TargetHierarchy)
		{
			*TargetHierarchy = MoveTemp(*SourceHierarchy);
		}
		else
		{
			SourceContext.AddColumn(TargetRow, MoveTemp(*SourceHierarchy));
		}
	}
	else
	{
		if (TargetHierarchy)
		{
			TargetContext.RemoveColumns<FTedsAlertHierarchyColumn>(TargetRow);
		}
	}
	
	// Notify UI.
	TargetContext.AddColumns<FTypedElementSyncBackToWorldTag>(TargetRow);
	// Fully absorbed into the placeholder so the addition to the chain is no longer needed.
	SourceContext.RemoveRow(SourceRow);
}

void UTedsAlertsFactory::SwapAlerts(
	UE::Editor::DataStorage::ISubqueryContext& OriginalContext, UE::Editor::DataStorage::RowHandle OriginalRow, FTedsAlertColumn& Original,
	UE::Editor::DataStorage::IQueryContext& NewContext, UE::Editor::DataStorage::RowHandle NewRow, FTedsAlertColumn& New,
	int32 AlertActionQueryIndex, int32 AlertHierarchyQueryIndex)
{
	Swap(Original, New);
	
	// Swap the alert action columns if they exist.
	{
		FTedsAlertActionColumn* OriginalAction = GetAction(NewContext, OriginalRow, AlertActionQueryIndex);
		FTedsAlertActionColumn* NewAction = GetAction(NewContext, NewRow, AlertActionQueryIndex);
		if (NewAction)
		{
			if (OriginalAction)
			{
				Swap(*OriginalAction, *NewAction);
			}
			else
			{
				OriginalContext.AddColumn(OriginalRow, MoveTemp(*NewAction));
				NewContext.RemoveColumns<FTedsAlertActionColumn>(NewRow);
			}
		}
		else
		{
			if (OriginalAction)
			{
				NewContext.AddColumn(NewRow, MoveTemp(*OriginalAction));
				OriginalContext.RemoveColumns<FTedsAlertActionColumn>(OriginalRow);
			}
		}
	}

	// Swap the alert hierarchy columns if they exist.
	{
		FTedsAlertHierarchyColumn* OriginalHierarchy = GetHierarchy(NewContext, OriginalRow, AlertHierarchyQueryIndex);
		FTedsAlertHierarchyColumn* NewHierarchy = GetHierarchy(NewContext, NewRow, AlertHierarchyQueryIndex);
		if (NewHierarchy)
		{
			if (OriginalHierarchy)
			{
				Swap(*OriginalHierarchy, *NewHierarchy);
			}
			else
			{
				OriginalContext.AddColumn(OriginalRow, MoveTemp(*NewHierarchy));
				NewContext.RemoveColumns<FTedsAlertHierarchyColumn>(NewRow);
			}
		}
		else
		{
			if (OriginalHierarchy)
			{
				NewContext.AddColumn(NewRow, MoveTemp(*OriginalHierarchy));
				OriginalContext.RemoveColumns<FTedsAlertHierarchyColumn>(OriginalRow);
			}
		}
	}

	Original.NextAlert = NewRow;
	// Notify UI. Most of the time this is not needed as only the active alert should be used in the UI,
	// but the TEDS Debugger might be showing the other alerts, so make sure they're updated to prevent
	// present invalid data or worse in the case of a action which can cause a crash.
	OriginalContext.AddColumns<FTypedElementSyncBackToWorldTag>(OriginalRow);
	NewContext.AddColumns<FTypedElementSyncBackToWorldTag>(NewRow);
	NewContext.RemoveColumns<FTedsUnsortedAlertChainTag>(NewRow);
}

void UTedsAlertsFactory::AppendAlert(
	FTedsAlertColumn& LastAlert,
	UE::Editor::DataStorage::IQueryContext& AdditionalAlertContext,
	UE::Editor::DataStorage::RowHandle AdditionalAlertRow,
	FTedsAlertColumn& AdditionalAlert)
{
	AdditionalAlert.NextAlert = UE::Editor::DataStorage::InvalidRowHandle;
	LastAlert.NextAlert = AdditionalAlertRow;
	AdditionalAlertContext.RemoveColumns<FTedsUnsortedAlertChainTag>(AdditionalAlertRow);
}

FTedsAlertActionColumn* UTedsAlertsFactory::GetAction(UE::Editor::DataStorage::IQueryContext& Context,
	UE::Editor::DataStorage::RowHandle Row, int32 ChildAlertQueryIndex)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	FTedsAlertActionColumn* Result = nullptr;
	Context.RunSubquery(ChildAlertQueryIndex, Row, CreateSubqueryCallbackBinding(
		[&Result](ISubqueryContext& Context, FTedsAlertActionColumn& Action)
		{
			Result = &Action;
		}));
	return Result;
}

FTedsAlertHierarchyColumn* UTedsAlertsFactory::GetHierarchy(UE::Editor::DataStorage::IQueryContext& Context, UE::Editor::DataStorage::RowHandle Row,
	int32 ChildAlertQueryIndex)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	FTedsAlertHierarchyColumn* Result = nullptr;
	Context.RunSubquery(ChildAlertQueryIndex, Row, CreateSubqueryCallbackBinding(
		[&Result](ISubqueryContext& Context, FTedsAlertHierarchyColumn& HierarchyColumn)
		{
			Result = &HierarchyColumn;
		}));
	return Result;
}

void UTedsAlertsFactory::AddChildAlertsToHierarchy(
	UE::Editor::DataStorage::IQueryContext& Context, UE::Editor::DataStorage::RowHandle Parent, UE::Editor::DataStorage::FHierarchyHandle HierarchyHandle)
{
	using namespace UE::Editor::DataStorage;

	bool bHasParent = true;
	do
	{
		RowHandle NextParent = Parent;
		bHasParent = MoveToNextParent(NextParent, Context);

		// Check if a child alert column exists and add one if not.
		if (!Context.HasColumn<FTedsChildAlertColumn>(Parent))
		{
			FTedsChildAlertColumn ChildAlert;
			ResetChildAlertCounters(ChildAlert);
			Context.AddColumn(Parent, MoveTemp(ChildAlert));

			// Child Alerts also need the hierarchy column to make sure they can walk up the parent chain
			Context.AddColumn(Parent, FTedsAlertHierarchyColumn{.HierarchyHandle = HierarchyHandle});
		}
		Parent = NextParent;
	} while (bHasParent);
}

void UTedsAlertsFactory::IncrementParents(
	UE::Editor::DataStorage::IQueryContext& Context, UE::Editor::DataStorage::RowHandle Row, FTedsAlertColumnType AlertType,
	int32 ChildAlertQueryIndex)
{
	using namespace UE::Editor::DataStorage::Queries;

	while (Context.IsRowAvailable(Row))
	{
		FQueryResult Result = Context.RunSubquery(ChildAlertQueryIndex, Row, CreateSubqueryCallbackBinding(
			[&ParentRow = Row, AlertType](
				ISubqueryContext& Context, RowHandle Row, FTedsChildAlertColumn& ChildAlert)
			{
				ChildAlert.Counts[static_cast<size_t>(AlertType)]++;
				Context.AddColumns<FTypedElementSyncBackToWorldTag>(Row);
				ParentRow = Context.GetParentRow(ParentRow);
			}));
		checkf(Result.Count > 0, TEXT("Expected to be able to setup the child alert, but it was missing on the parent column."));
	}
}

bool UTedsAlertsFactory::MoveToNextParent(
	UE::Editor::DataStorage::RowHandle& Parent, UE::Editor::DataStorage::IQueryContext& Context)
{
	using namespace UE::Editor::DataStorage::Queries;
	Parent = Context.GetParentRow(Parent);
	return Context.IsRowAvailable(Parent);
}

void UTedsAlertsFactory::ResetChildAlertCounters(FTedsChildAlertColumn& ChildAlert)
{
	for (size_t It = 0; It < static_cast<size_t>(FTedsAlertColumnType::MAX); ++It)
	{
		ChildAlert.Counts[It] = 0;
	}
}