// Copyright Epic Games, Inc. All Rights Reserved.

#include "TEDSTypedElementEntityBridge.h"

#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementList.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsTypedElementBridge/TedsTypedElementBridgeCapabilities.h"
#include "Elements/Columns/TypedElementHandleColumn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TEDSTypedElementEntityBridge)

void UTypedElementEntityBridgeDataStorageFactory::PreRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	Super::PreRegister(DataStorage);
	BridgeEnableDelegateHandle = UE::Editor::DataStorage::Compatibility::OnTypedElementBridgeEnabled().AddUObject(this, &UTypedElementEntityBridgeDataStorageFactory::HandleBridgeEnabled);
}

void UTypedElementEntityBridgeDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	Super::RegisterQueries(DataStorage);
	if (UE::Editor::DataStorage::Compatibility::IsTypedElementBridgeEnabled())
	{
		RegisterQuery_PopulateTypedElementHandles(DataStorage);
	}

	using namespace UE::Editor::DataStorage::Queries;
	GetAllEntitiesQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FTypedElementUObjectColumn>()
			.Where().All<FEntityTag>()
		.Compile());

	GetAllComponentsQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FTypedElementUObjectColumn>()
			.Where().All<FEntityComponentTag>()
		.Compile());
}

void UTypedElementEntityBridgeDataStorageFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;
	for (QueryHandle Handle : QueryHandles)
	{
		DataStorage.UnregisterQuery(Handle);
	}
	QueryHandles.Empty();
	
	{
		QueryHandle Handle = DataStorage.RegisterQuery(
			Select()
				.ReadOnly<FTypedElementUObjectColumn>()
				.Where().All<FEntityTag, FTedsTypedElementColumn>()
			.Compile());

		DataStorage.RunQuery(Handle, CreateDirectQueryCallbackBinding(
			[](IDirectQueryContext& Context, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (UObject* Object = ObjectColumn.Object.Get(true /*bEvenIfPendingKill*/))
					{
						UE::EntityTypedElementSupport::DestroyTypedElementHandleForEntity(static_cast<verse::entity*>(Object));
					}
				}));

		DataStorage.UnregisterQuery(Handle);
	}

	{
		QueryHandle Handle = DataStorage.RegisterQuery(
			Select()
				.ReadOnly<FTypedElementUObjectColumn>()
				.Where().All<FEntityComponentTag, FTedsTypedElementColumn>()
			.Compile());

		DataStorage.RunQuery(Handle, CreateDirectQueryCallbackBinding(
			[](IDirectQueryContext& Context, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (UObject* Object = ObjectColumn.Object.Get(true /*bEvenIfPendingKill*/))
					{
						UE::EntityTypedElementSupport::DestroyTypedElementHandleForComponent(static_cast<verse::component*>(Object));
					}
				}));

		DataStorage.UnregisterQuery(Handle);
	}

	
	UE::Editor::DataStorage::Compatibility::OnTypedElementBridgeEnabled().Remove(BridgeEnableDelegateHandle);
	BridgeEnableDelegateHandle.Reset();
	Super::PreShutdown(DataStorage);
}

void UTypedElementEntityBridgeDataStorageFactory::RegisterQuery_PopulateTypedElementHandles(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	{
		QueryHandle Handle = DataStorage.RegisterQuery(
		Select(TEXT("Populate verse::entity TypedElementHandles"),
			FObserver::OnAdd<FEntityTag>(),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (UObject* Object = ObjectColumn.Object.Get())
				{
					const bool bAllowCreate = true;
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(static_cast<verse::entity*>(Object), bAllowCreate);
					Context.AddColumn(Row, Compatibility::FTypedElementColumn
					{
						.Handle = MoveTemp(Handle)
					});
				}
			})
		.Compile());
		QueryHandles.Add(Handle);
	}

	{
		QueryHandle Handle = DataStorage.RegisterQuery(
		Select(TEXT("Populate verse::component TypedElementHandles"),
			FObserver::OnAdd<FEntityComponentTag>(),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (UObject* Object = ObjectColumn.Object.Get())
				{
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::CreateTypedElementHandle(static_cast<verse::component*>(Object));
					Context.AddColumn(Row, Compatibility::FTypedElementColumn
					{
						.Handle = Handle
					});
				}
			})
		.Compile());
		QueryHandles.Add(Handle);
	}
}

void UTypedElementEntityBridgeDataStorageFactory::HandleBridgeEnabled(bool bEnabled)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	
	if (bEnabled)
	{
		using namespace UE::Editor::DataStorage::Queries;
		
		// Populate verse::entity rows
		{
			FRowHandleArray CollatedRowHandles;
			TArray<TWeakObjectPtr<UObject>> CollatedObjects;
		
			DataStorage->RunQuery(GetAllEntitiesQuery, CreateDirectQueryCallbackBinding(
				[&CollatedRowHandles, &CollatedObjects](IDirectQueryContext& Context, const FTypedElementUObjectColumn* UObjects)
			{
				TConstArrayView<RowHandle> RowHandles = Context.GetRowHandles();

				CollatedRowHandles.Append(RowHandles);

				TConstArrayView<const FTypedElementUObjectColumn> UObjectsView(UObjects, Context.GetRowCount());

				CollatedObjects.Reserve(CollatedObjects.Num() + UObjectsView.Num());
				for (const FTypedElementUObjectColumn& UObject : UObjectsView)
				{
					CollatedObjects.Add(UObject.Object);
				}
			}));

			for (int32 Index = 0, End = CollatedRowHandles.Num(); Index < End; ++Index)
			{
				if (const UObject* Object = CollatedObjects[Index].Get())
				{
					if (const verse::entity* Entity = Cast<const verse::entity>(Object))
					{
						const bool bAllowCreate = true;
						FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, bAllowCreate);
						DataStorage->AddColumn(CollatedRowHandles.GetRows()[Index], Compatibility::FTypedElementColumn
						{
							.Handle = Handle
						});
					}
				
				}
			}
		}
		// Populate verse::component rows
		{
			FRowHandleArray CollatedRowHandles;
			TArray<TWeakObjectPtr<UObject>> CollatedObjects;
		
			DataStorage->RunQuery(GetAllComponentsQuery, CreateDirectQueryCallbackBinding(
				[&CollatedRowHandles, &CollatedObjects](IDirectQueryContext& Context, const FTypedElementUObjectColumn* UObjects)
			{
				TConstArrayView<RowHandle> RowHandles = Context.GetRowHandles();

				CollatedRowHandles.Append(RowHandles);

				TConstArrayView<const FTypedElementUObjectColumn> UObjectsView(UObjects, Context.GetRowCount());

				CollatedObjects.Reserve(CollatedObjects.Num() + UObjectsView.Num());
				for (const FTypedElementUObjectColumn& UObject : UObjectsView)
				{
					CollatedObjects.Add(UObject.Object);
				}
			}));

			for (int32 Index = 0, End = CollatedRowHandles.Num(); Index < End; ++Index)
			{
				if (const UObject* Object = CollatedObjects[Index].Get())
				{
					if (const verse::component* Component = Cast<const verse::component>(Object))
					{
						FTypedElementHandle Handle = UE::EntityTypedElementSupport::CreateTypedElementHandle(Component);
						DataStorage->AddColumn(CollatedRowHandles.GetRows()[Index], Compatibility::FTypedElementColumn
						{
							.Handle = Handle
						});
					}
				
				}
			}
		}

		RegisterQuery_PopulateTypedElementHandles(*DataStorage);
	}
	else
	{
		for (QueryHandle Handle : QueryHandles)
		{
			DataStorage->UnregisterQuery(Handle);
		}
		QueryHandles.Empty();
	}
}
