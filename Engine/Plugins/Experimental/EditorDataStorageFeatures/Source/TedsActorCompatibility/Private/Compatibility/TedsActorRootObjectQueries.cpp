// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compatibility/TedsActorRootObjectQueries.h"

#include "ActorFolders/ActorFolderColumns.h"
#include "Compatibility/TedsActorCompatibilityConfig.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "GameFramework/Actor.h"
#include "TedsActorTableNames.h"

void UActorRootObjectDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterActorAddRootObjectColumn(DataStorage);
	RegisterActorRootObjectToColumnQuery(DataStorage);
}

void UActorRootObjectDataStorageFactory::RegisterActorAddRootObjectColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Actor Root Object to New Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(&ResolveActorSyncExecutionMode),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				if (const AActor* Actor = Cast<AActor>(Object.Object); Actor != nullptr)
				{
					Context.AddColumn(Row, FRootObjectColumn{ .RootObject = Actor->GetFolderRootObject() });
				}
			})
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
			.None<FRootObjectColumn>()
		.Compile()
	);
}

void UActorRootObjectDataStorageFactory::RegisterActorRootObjectToColumnQuery(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Actor Root Object to Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(&ResolveActorSyncExecutionMode),
			[](IQueryContext&, RowHandle, const FTypedElementUObjectColumn& Object, FRootObjectColumn& RootObjectColumn)
			{
				if (const AActor* Actor = Cast<AActor>(Object.Object); Actor != nullptr)
				{
					RootObjectColumn.RootObject = Actor->GetFolderRootObject();
				}
			})
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
		.Compile()
	);
}
