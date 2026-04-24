// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compatibility/TedsActorWorldPartitionPinnedQueries.h"

#include "Columns/TedsActorWorldPartitionColumns.h"
#include "DataStorage/Queries/Types.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "TedsActorTableNames.h"
#include "GameFramework/Actor.h"
#include "WorldPartition/LoaderAdapter/LoaderAdapterPinnedActors.h"
#include "WorldPartition/WorldPartition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsActorWorldPartitionPinnedQueries)

void UActorWorldPartitionPinnedDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterActorAddWorldPartitionPinnedColumn(DataStorage);
	RegisterActorWorldPartitionPinnedToColumnQuery(DataStorage);
	RegisterWorldPartitionPinnedColumnToActorQuery(DataStorage);
}

void UActorWorldPartitionPinnedDataStorageFactory::RegisterActorAddWorldPartitionPinnedColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Actor World Partition Pinned Object to New Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)).SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object, const FTypedElementWorldColumn& WorldColumn)
			{
				if (AActor* Actor = Cast<AActor>(Object.Object))
				{
					if (FLoaderAdapterPinnedActors::SupportsPinning(Actor))
					{
						bool bIsPinned = false;
						if (const UWorld* World = WorldColumn.World.Get())
						{
							if (const UWorldPartition* WorldPartition = World->GetWorldPartition())
							{
								bIsPinned = WorldPartition->IsActorPinned(Actor->GetActorGuid());
							}
						}
						Context.AddColumn(Row, FWorldPartitionPinnedColumn{ .bIsPinned = bIsPinned });
					}
				}
			})
		.From(StandardActorTableName)
		.Where()
			.All<FTypedElementSyncFromWorldTag, FLevelColumn>()
			.None<FWorldPartitionPinnedColumn>()
		.Compile()
	);
}

void UActorWorldPartitionPinnedDataStorageFactory::RegisterActorWorldPartitionPinnedToColumnQuery(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Actor World Partition Pinned Object to Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)).SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext&, RowHandle, const FTypedElementUObjectColumn& Object, FWorldPartitionPinnedColumn& PinnedColumn, const FTypedElementWorldColumn& WorldColumn)
			{
				if (const AActor* Actor = Cast<AActor>(Object.Object))
				{
					if (const UWorld* World = WorldColumn.World.Get())
					{
						if (const UWorldPartition* WorldPartition = World->GetWorldPartition())
						{
							PinnedColumn.bIsPinned = WorldPartition->IsActorPinned(Actor->GetActorGuid());
						}
					}
				}
			})
		.From(StandardActorTableName)
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
		.Compile()
	);
}

void UActorWorldPartitionPinnedDataStorageFactory::RegisterWorldPartitionPinnedColumnToActorQuery(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	struct FSetActorPinnedCommand
	{
		void operator()()
		{
			TStrongObjectPtr<AActor> PinnedActor = Actor.Pin();
			if (PinnedActor)
			{
				if (UWorld* World = PinnedActor->GetWorld())
				{
					if (UWorldPartition* WorldPartition = World->GetWorldPartition())
					{
						const TArray<FGuid> ActorGuids{ PinnedActor->GetActorGuid() };
						if (bIsPinned)
						{
							WorldPartition->PinActors(ActorGuids);
						}
						else
						{
							WorldPartition->UnpinActors(ActorGuids);
						}
					}
				}
			}
		}
		TWeakObjectPtr<AActor> Actor;
		bool bIsPinned;
	};

	DataStorage.RegisterQuery(
		Select(
			TEXT("Actor World Partition Pinned Column to Object"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal)).SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, const FWorldPartitionPinnedColumn& PinnedColumn)
			{
				if (AActor* Actor = Cast<AActor>(Object.Object))
				{
					Context.PushCommand(FSetActorPinnedCommand
					{
						.Actor = Actor,
						.bIsPinned = PinnedColumn.bIsPinned
					});
				}
			})
		.From(StandardActorTableName)
		.Where()
			.All<FTypedElementSyncBackToWorldTag>()
		.Compile()
	);
}
