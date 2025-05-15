// Copyright Epic Games, Inc. All Rights Reserved.

#include "TypedElementUObjectNameQueries.h"

#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Common/TypedElementQueryTypes.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

void UObjectNameDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterUObjectAddNameColumn(DataStorage);
}

void UObjectNameDataStorageFactory::RegisterUObjectAddNameColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync UObject Name to column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](const FTypedElementUObjectColumn& Object, FNameColumn& Name)
			{
				if (UObject* ObjectInstance = Object.Object.Get())
				{
					Name.Name = ObjectInstance->GetFName();
				}
			}
		)
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
		.Compile());
}
