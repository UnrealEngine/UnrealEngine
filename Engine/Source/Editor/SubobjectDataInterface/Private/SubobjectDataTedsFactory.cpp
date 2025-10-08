// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubobjectDataTedsFactory.h"

#include "SubobjectDataAdapterBase.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace SubobjectDataTedsFactory::Private
{
	FName ReferenceDataHierarchyName = TEXT("SubobjectDataReferencedDataHierarchy");
}

void USubobjectDataTedsFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	UE::Editor::DataStorage::FHierarchyRegistrationParams Params;
	Params.Name = GetReferencedDataHierarchy();
	DataStorage.RegisterHierarchy(Params);
	Super::RegisterHierarchies(DataStorage);
}

void USubobjectDataTedsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	SubobjectDataTableHandle = DataStorage.RegisterTable<FSubobjectDataTag>(TEXT("SubobjectDataTable"));
	Super::RegisterTables(DataStorage);
}

UE::Editor::DataStorage::TableHandle USubobjectDataTedsFactory::GetSubobjectDataTableHandle() const
{
	return SubobjectDataTableHandle;
}

FName USubobjectDataTedsFactory::GetReferencedDataHierarchy()
{
	return SubobjectDataTedsFactory::Private::ReferenceDataHierarchyName;
}
