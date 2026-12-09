// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compatibility/TypedElementUObjectWorldQueries.h"

#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TypedElementUObjectWorldQueries)

void UObjectWorldDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterAddWorldColumn(DataStorage);
	RegisterUpdateOrRemoveWorldColumn(DataStorage);
	RegisterPIEWorldSyncQueries(DataStorage);
}

void UObjectWorldDataStorageFactory::RegisterAddWorldColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Add world column to UObject"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				// Not all objects, in particular actors, are always correctly cleaned up, resulting in dangling
				// pointers in TEDS.
				if (UObject* ObjectInstance = Object.Object.Get())
				{
					if (UWorld* World = ObjectInstance->GetWorld())
					{
						FBuilderScope Scope = Context.CreateStagedBuilderScope(Row);
						Context.ChangeColumns(Scope).AddData(FTypedElementWorldColumn{ .World = World }).Commit();
					}
				}
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
			.None<FTypedElementWorldColumn, FTypedElementClassDefaultObjectTag>()
		.Compile());
}

void UObjectWorldDataStorageFactory::RegisterUpdateOrRemoveWorldColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync UObject's world to column"),
			FProcessor(EQueryTickPhase::DuringPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object, FTypedElementWorldColumn& World)
			{
				// Not all objects, in particular actors, are always correctly cleaned up, resulting in dangling
				// pointers in TEDS.
				if (UObject* ObjectInstance = Object.Object.Get())
				{
					if (UWorld* UObjectWorld = ObjectInstance->GetWorld())
					{
						World.World = UObjectWorld;
						return;
					}
				}
				FBuilderScope Scope = Context.CreateStagedBuilderScope(Row);
				Context.ChangeColumns(Scope).Remove<FTypedElementWorldColumn>().Commit();
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
		.Compile());
}

void UObjectWorldDataStorageFactory::RegisterPIEWorldSyncQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Add PIE Object Tag"),
			FProcessor(EQueryTickPhase::DuringPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::PostUpdate))
				.SetExecutionMode(EExecutionMode::ThreadedChunks),
			[](IQueryContext& Context, const RowHandle* Rows, const FTypedElementWorldColumn* WorldColumns)
			{
				const FTypedElementWorldColumn* WorldColumn = WorldColumns;
				for (RowHandle Row : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					const UWorld* World = WorldColumn->World.Get();
					if (World && World->IsPlayInEditor())
					{
						FBuilderScope Scope = Context.CreateStagedBuilderScope(Row);
						Context.ChangeColumns(Scope).AddZeroed<FPieObjectTag>().Commit();
					}
					++WorldColumn;
				}
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
			.None<FPieObjectTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Remove PIE Object Tag"),
			FProcessor(EQueryTickPhase::DuringPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::PostUpdate))
				.SetExecutionMode(EExecutionMode::ThreadedChunks),
			[](IQueryContext& Context, const RowHandle* Rows, const FTypedElementWorldColumn* WorldColumns)
			{
				const FTypedElementWorldColumn* WorldColumn = WorldColumns;
				for (RowHandle Row : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					const UWorld* World = WorldColumn->World.Get();
					if (World && !World->IsPlayInEditor())
					{
						FBuilderScope Scope = Context.CreateStagedBuilderScope(Row);
						Context.ChangeColumns(Scope).Remove<FPieObjectTag>().Commit();
					}
					++WorldColumn;
				}
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag, FPieObjectTag>()
		.Compile());
}
