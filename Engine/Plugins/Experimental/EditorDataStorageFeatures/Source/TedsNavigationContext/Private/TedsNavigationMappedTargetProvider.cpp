// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsNavigationMappedTargetProvider.h"

#include "DataStorage/MapKey.h"
#include "TedsNavigationContext.h"
#include "TedsNavigationContextColumns.h"

namespace UE::Editor::DataStorage::NavigationContext
{

FMappedPathTargetProvider::FMappedPathTargetProvider(const UScriptStruct* InPathColumn, FRegisterQueries InRegisterQueries)
	: PathColumn(InPathColumn)
	, RegisterQueries(MoveTemp(InRegisterQueries))
{
	check(PathColumn);

	if (AreEditorDataStorageFeaturesEnabled())
	{
		RegisterWithDataStorage();
	}
	else
	{
		FeaturesEnabledHandle = OnEditorDataStorageFeaturesEnabled().AddRaw(this, &FMappedPathTargetProvider::RegisterWithDataStorage);
	}
}

FMappedPathTargetProvider::~FMappedPathTargetProvider()
{
	if (FeaturesEnabledHandle.IsValid())
	{
		OnEditorDataStorageFeaturesEnabled().Remove(FeaturesEnabledHandle);
	}

	// The data storage may already have been torn down, taking the queries with it.
	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		for (const QueryHandle Query : Queries)
		{
			DataStorage->UnregisterQuery(Query);
		}
	}
}

void FMappedPathTargetProvider::RegisterWithDataStorage()
{
	if (FeaturesEnabledHandle.IsValid())
	{
		OnEditorDataStorageFeaturesEnabled().Remove(FeaturesEnabledHandle);
		FeaturesEnabledHandle.Reset();
	}

	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		RegisterQueries(*DataStorage, Queries);
	}
}

RowHandle FMappedPathTargetProvider::ResolvePath(const FPathInfo& Info)
{
	// This handler does not handle non-indexed paths
	return InvalidRowHandle;
}

}
