// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsNavigationContextController.h"
#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Templates/SharedPointer.h"
#include "TedsNavigationTargetProvider.h"

#define UE_API TEDSNAVIGATIONCONTEXT_API

namespace UE::Editor::DataStorage::NavigationContext
{

/**
 * Resolves paths through NavigationTargetMappingDomain, for target rows that carry a specific path column.
 * The queries that keep the mapping up to date are handed in on construction and are registered for as long as
 * the provider lives, starting once the data storage is available.
 * @see MakeMappedPathTargetProvider for the usual way to create one.
 */
class FMappedPathTargetProvider : public ITargetProvider
{
public:
	/** Registers the queries that map and unmap targets, adding their handles so they can be unregistered later. */
	using FRegisterQueries = TFunction<void(ICoreProvider& DataStorage, TArray<QueryHandle>& OutQueries)>;

	UE_API FMappedPathTargetProvider(const UScriptStruct* InPathColumn, FRegisterQueries InRegisterQueries);
	UE_API virtual ~FMappedPathTargetProvider() override;

	UE_API virtual RowHandle ResolvePath(const FPathInfo& Info) override;

private:
	void RegisterWithDataStorage();

	const UScriptStruct* PathColumn = nullptr;
	FRegisterQueries RegisterQueries;
	TArray<QueryHandle> Queries;
	FDelegateHandle FeaturesEnabledHandle;
};

/**
 * Creates a target provider for rows with a ColumnType column, keyed by the path GetPath extracts from that column.
 * Rows are mapped into NavigationTargetMappingDomain when the column is added (or already exists when the provider
 * starts up) and their mapping is dropped when the column is removed. Rows with an empty path are ignored.
 *
 * @param Name Describes the kind of path, for query names.
 * @param GetPath Callable with the signature FString(const ColumnType&).
 */
template<typename ColumnType, typename GetPathType>
TSharedRef<ITargetProvider> MakeMappedPathTargetProvider(const FString& Name, GetPathType GetPath)
{
	return MakeShared<FMappedPathTargetProvider>(ColumnType::StaticStruct(),
		[Name, GetPath](ICoreProvider& DataStorage, TArray<QueryHandle>& OutQueries)
		{
			using namespace UE::Editor::DataStorage::Queries;

			OutQueries.Add(DataStorage.RegisterQuery(
				Select(
					FName(FString::Printf(TEXT("%s paths automatically key themselves based on their path"), *Name)),
					FObserver::OnAdd<ColumnType>(),
					[GetPath](IQueryContext& Context, RowHandle Row, const ColumnType& Column)
					{
						FString Path = GetPath(Column);
						if (!Path.IsEmpty())
						{
							Context.PushCommand([Row, Path = MoveTemp(Path)]()
							{
								if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
								{
									IncorporateTarget(Storage, Row, GetPathInfo(Path));
								}
							});
						}
					}
				)
				.Compile()
			));

			OutQueries.Add(DataStorage.RegisterQuery(
				Select(
					FName(FString::Printf(TEXT("%s paths automatically drop their path mappings"), *Name)),
					FObserver::OnRemove<ColumnType>(),
					[GetPath](IQueryContext& Context, RowHandle Row, const ColumnType& Column)
					{
						FString Path = GetPath(Column);
						if (!Path.IsEmpty())
						{
							Context.PushCommand([Row, Path = MoveTemp(Path)]()
							{
								if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
								{
									DropTarget(Storage, Row);
								}
							});
						}
					}
				)
				.Compile()
			));

			// The observers only see columns added from here on, so pick up any targets that already exist.
			TArray<TPair<RowHandle, FString>> ExistingTargets;
			const QueryHandle ExistingTargetsQuery = DataStorage.RegisterQuery(
				Select()
					.ReadOnly<ColumnType>()
				.Compile());
			DataStorage.RunQuery(ExistingTargetsQuery, CreateDirectQueryCallbackBinding(
				[&ExistingTargets, &GetPath](const IDirectQueryContext&, RowHandle Row, const ColumnType& Column)
				{
					FString Path = GetPath(Column);
					if (!Path.IsEmpty())
					{
						ExistingTargets.Emplace(Row, MoveTemp(Path));
					}
				}));
			DataStorage.UnregisterQuery(ExistingTargetsQuery);

			for (const TPair<RowHandle, FString>& Target : ExistingTargets)
			{
				IncorporateTarget(&DataStorage, Target.Key, GetPathInfo(Target.Value));
			}
		});
}

}

#undef UE_API
