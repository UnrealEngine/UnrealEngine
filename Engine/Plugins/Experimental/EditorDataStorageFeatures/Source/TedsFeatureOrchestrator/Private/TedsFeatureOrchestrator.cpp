// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureOrchestrator.h"

#include "BaseSignal.h"
#include "TedsFeatureOrchestratorColumns.h"
#include "TedsFeatureOrchestratorFactory.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

namespace Private
{
	/** Factories registered before TEDS had set up the factory table. */
	TArray<TSharedPtr<IFeatureFactory>> PendingFactories;

	RowHandle AddFactoryRow(ICoreProvider& DataStorage, TableHandle FeatureFactoryTable, const TSharedPtr<IFeatureFactory>& Factory)
	{
		const RowHandle NewRow = DataStorage.AddRow(FeatureFactoryTable);

		DataStorage.AddColumn(NewRow, FFeatureFactoryColumn
		{
			.Factory = Factory
		});

		return NewRow;
	}

	/**
	 * Takes a factory's feature away from an open orchestrator, as the factory is going. The relation row goes with the
	 * factory's row, so this is the last chance the factory has to undo what it did there.
	 */
	void ShutDownFeatureInstance(ICoreProvider& DataStorage, RowHandle RelationRow, RowHandle OrchestratorRow)
	{
		FFeatureInstanceColumn* Instance = DataStorage.GetColumn<FFeatureInstanceColumn>(RelationRow);
		const FFeatureContextColumn* ContextColumn = DataStorage.GetColumn<FFeatureContextColumn>(OrchestratorRow);
		const TSharedPtr<IFeatureContext> Context = ContextColumn ? ContextColumn->FeatureContext.Pin() : nullptr;
		if (!Instance || !Instance->Factory || !Context)
		{
			return;
		}

		// Read and cleared before calling the factory, which can change TEDS and so move the column.
		const TSharedPtr<IFeatureFactory> Factory = Instance->Factory;
		const bool bWasAvailable = Instance->bCurrentlyAvailable;
		const bool bWasContextuallyRelevant = Instance->bCurrentlyContextuallyRelevant;
		Instance->bCurrentlyAvailable = false;
		Instance->bCurrentlyContextuallyRelevant = false;

		// Signals read by the factory must not become dependencies of whatever is computing.
		Signals::FUntrackScope Untracked;

		if (bWasContextuallyRelevant)
		{
			Factory->HideContextually(*Context);
		}
		if (bWasAvailable)
		{
			Factory->RemoveAvailability(*Context);
		}
	}
}

RowHandle RegisterFeatureFactory(const TSharedPtr<IFeatureFactory>& Factory)
{
	if (!Factory)
	{
		return InvalidRowHandle;
	}

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const TableHandle FeatureFactoryTable = DataStorage ? DataStorage->FindTable(FeatureFactoryTableName) : InvalidTableHandle;
	if (FeatureFactoryTable == InvalidTableHandle)
	{
		// TEDS sets up its tables once all modules have loaded, so factories registered on module startup wait for it.
		Private::PendingFactories.AddUnique(Factory);
		return InvalidRowHandle;
	}

	return Private::AddFactoryRow(*DataStorage, FeatureFactoryTable, Factory);
}

void UnregisterFeatureFactory(const TSharedPtr<IFeatureFactory>& Factory)
{
	if (!Factory)
	{
		return;
	}

	Private::PendingFactories.Remove(Factory);

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const UTedsFeatureOrchestratorFactory* OrchestratorFactory = DataStorage ? DataStorage->FindFactory<UTedsFeatureOrchestratorFactory>() : nullptr;
	if (!OrchestratorFactory || OrchestratorFactory->GetAllFeaturesQuery() == InvalidQueryHandle)
	{
		// If data storage is gone, factories are already gone.
		return;
	}

	// Gather first so rows aren't removed while the query is iterating.
	TArray<RowHandle> FactoryRows;
	DataStorage->RunQuery(OrchestratorFactory->GetAllFeaturesQuery(), Queries::CreateDirectQueryCallbackBinding(
		[&FactoryRows, &Factory](RowHandle FactoryRow, const FFeatureFactoryColumn& FactoryColumn)
		{
			if (FactoryColumn.Factory == Factory)
			{
				FactoryRows.Add(FactoryRow);
			}
		}));

	// The open orchestrators lose the feature first, while the relation rows that say which ones use it are still there.
	const RelationTypeHandle UsingFeatureRelation = DataStorage->FindRelationType(UsingFeatureRelationName);
	for (const RowHandle FactoryRow : FactoryRows)
	{
		if (UsingFeatureRelation != InvalidRelationTypeHandle)
		{
			// Gathered first, as the factories' calls can change the relations.
			TArray<TTuple<RowHandle, RowHandle>> Relations;
			DataStorage->ForEachRelationByObject(UsingFeatureRelation, FactoryRow, [&Relations](RowHandle RelationRow, RowHandle OrchestratorRow)
			{
				Relations.Emplace(RelationRow, OrchestratorRow);
			});

			for (const TTuple<RowHandle, RowHandle>& Relation : Relations)
			{
				Private::ShutDownFeatureInstance(*DataStorage, Relation.Key, Relation.Value);
			}
		}

		DataStorage->RemoveRow(FactoryRow);
	}
}

void RegisterPendingFeatureFactories(ICoreProvider& DataStorage)
{
	const TableHandle FeatureFactoryTable = DataStorage.FindTable(FeatureFactoryTableName);
	if (FeatureFactoryTable == InvalidTableHandle)
	{
		return;
	}

	for (const TSharedPtr<IFeatureFactory>& Factory : Private::PendingFactories)
	{
		Private::AddFactoryRow(DataStorage, FeatureFactoryTable, Factory);
	}
	Private::PendingFactories.Reset();
}

}
