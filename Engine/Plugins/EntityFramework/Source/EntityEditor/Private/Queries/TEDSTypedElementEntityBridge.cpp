// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TEDSTypedElementEntityBridge.h"

#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementList.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/World.h"
#include "LevelEntity.h"
#include "TedsTypedElementBridge/TedsTypedElementBridgeCapabilities.h"
#include "Elements/Columns/TypedElementHandleColumn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TEDSTypedElementEntityBridge)

namespace TypedElementEntityBridgeLocals
{
	/**
	 * The world's Editor_World row is not a typed element of its own. Forwarding the level_entity
	 * handle onto the world row makes selecting the world root in TEDS outliners select the
	 * level entity. Internal only for now, gated by LevelEntity.ShowLevelEntityInOutliner.
	 */
	bool ShouldForwardEntityHandleToWorldRow(const verse::entity* Entity)
	{
		if (!UE::LevelEntityStatics::bShowLevelEntityInOutliner)
		{
			return false;
		}

		if (!Entity || !Entity->IsA<verse::level_entity>())
		{
			return false;
		}

		const UWorld* World = Entity->GetWorld();
		return World && Entity->GetLevel() == World->PersistentLevel;
	}
}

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

	if (UE::LevelEntityStatics::bShowLevelEntityInOutliner)
	{
		// Release the level_entity handles forwarded onto world rows (see ShouldForwardEntityHandleToWorldRow)
		// before the source handles are destroyed below, so no element is destroyed while still referenced.
		QueryHandle Handle = DataStorage.RegisterQuery(
			Select()
				.ReadOnly<Compatibility::FTypedElementColumn>()
			.From(TEXT("Editor_World"))
			.Compile());

		TArray<RowHandle> WorldRows;
		DataStorage.RunQuery(Handle, CreateDirectQueryCallbackBinding(
			[&WorldRows](IDirectQueryContext& Context)
			{
				WorldRows.Append(Context.GetRowHandles());
			}));
		DataStorage.BatchAddRemoveColumns(WorldRows, {}, { Compatibility::FTypedElementColumn::StaticStruct() });

		DataStorage.UnregisterQuery(Handle);
	}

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
					verse::entity* Entity = static_cast<verse::entity*>(Object);
					const bool bAllowCreate = true;
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, bAllowCreate);

					if (TypedElementEntityBridgeLocals::ShouldForwardEntityHandleToWorldRow(Entity))
					{
						const RowHandle WorldRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Entity->GetWorld()));
						if (Context.IsRowAvailable(WorldRow))
						{
							Context.AddColumn(WorldRow, Compatibility::FTypedElementColumn
							{
								.Handle = Handle
							});
						}
					}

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

						if (TypedElementEntityBridgeLocals::ShouldForwardEntityHandleToWorldRow(Entity))
						{
							if (const ICompatibilityProvider* CompatibilityProvider = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
							{
								const RowHandle WorldRow = CompatibilityProvider->FindRowWithCompatibleObject(Entity->GetWorld());
								if (DataStorage->IsRowAvailable(WorldRow))
								{
									DataStorage->AddColumn(WorldRow, Compatibility::FTypedElementColumn
									{
										.Handle = Handle
									});
								}
							}
						}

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
