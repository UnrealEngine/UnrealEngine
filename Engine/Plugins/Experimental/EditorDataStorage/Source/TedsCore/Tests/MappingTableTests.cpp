// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "GlobalLock.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "TickableEditorObject.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseEnvironment.h"
#include "TypedElementDatabaseIndexTable.h"

namespace UE::Editor::DataStorage::Tests
{
	static TableHandle RegisterMappingTableTestTable(ICoreProvider* TedsInterface)
	{
		const FName TableName("MappingTableTestTable");
		TableHandle Table = TedsInterface->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			Table = TedsInterface->RegisterTable({ FTestColumnA::StaticStruct() }, TableName);
		}
		return Table;
	}

	// The tests use the environment's mapping table, since destroying a second table would unregister the cleanup task both register by name.
	BEGIN_DEFINE_SPEC(EditorDataStorageMappingTableFixture, "Editor.DataStorage.MappingTable",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		ICoreProvider* TedsInterface = nullptr;
		FEnvironment* Environment = nullptr;
		TableHandle Table = InvalidTableHandle;
		TArray<RowHandle> CreatedRows;
		TArray<int64> MappedKeys;
		const FName Domain = FName("MappingTableTestDomain");

		struct FBatchLookupResult
		{
			TArray<RowHandle> Rows;
			int32 NextKeyCallCount = 0;
			bool bFoundDomain = false;
		};

		RowHandle CreateRow()
		{
			const RowHandle Row = TedsInterface->AddRow(Table);
			CreatedRows.Add(Row);
			return Row;
		}

		void MapKey(int64 Key, RowHandle Row)
		{
			TedsInterface->MapRow(Domain, FMapKey(Key), Row);
			MappedKeys.Add(Key);
		}

		FBatchLookupResult BatchLookup(const FName& LookupDomain, const TArray<int64>& Keys)
		{
			FBatchLookupResult Result;
			TArray<int64>::TConstIterator KeyIterator = Keys.CreateConstIterator();
			Result.bFoundDomain = Environment->GetMappingTable().BatchLookup(EGlobalLockScope::Public, LookupDomain,
				[&KeyIterator, &Result]()
				{
					++Result.NextKeyCallCount;
					TOptional<FMapKeyView> Key;
					if (KeyIterator)
					{
						Key.Emplace(*KeyIterator);
						++KeyIterator;
					}
					return Key;
				},
				[&Result](RowHandle Row)
				{
					Result.Rows.Add(Row);
				});
			return Result;
		}
	END_DEFINE_SPEC(EditorDataStorageMappingTableFixture)

	void EditorDataStorageMappingTableFixture::Define()
	{
		BeforeEach([this]()
		{
			TedsInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (TestNotNull(TEXT("Test requires a valid TEDS interface"), TedsInterface))
			{
				Environment = &static_cast<UEditorDataStorage*>(TedsInterface)->GetEnvironment();
				Table = RegisterMappingTableTestTable(TedsInterface);
			}
		});

		AfterEach([this]()
		{
			for (const int64 Key : MappedKeys)
			{
				TedsInterface->RemoveRowMapping(Domain, FMapKeyView(Key));
			}
			MappedKeys.Empty();

			for (const RowHandle Row : CreatedRows)
			{
				if (TedsInterface->IsRowAvailable(Row))
				{
					TedsInterface->RemoveRow(Row);
				}
			}
			CreatedRows.Empty();
		});

		Describe("BatchLookup", [this]()
		{
			It("reports one row per key in order, with an invalid row for an unmapped key", [this]()
			{
				const RowHandle FirstRow = CreateRow();
				const RowHandle ThirdRow = CreateRow();
				MapKey(1, FirstRow);
				MapKey(3, ThirdRow);

				const FBatchLookupResult Result = BatchLookup(Domain, { 1, 2, 3 });
				TestTrue(TEXT("The domain should be found"), Result.bFoundDomain);
				if (TestEqual(TEXT("There should be one result per key"), Result.Rows.Num(), 3))
				{
					TestTrue(TEXT("The first key should resolve to its row"), Result.Rows[0] == FirstRow);
					TestTrue(TEXT("The unmapped key should resolve to an invalid row"), Result.Rows[1] == InvalidRowHandle);
					TestTrue(TEXT("The third key should resolve to its row"), Result.Rows[2] == ThirdRow);
				}
			});

			It("returns false without calling either callback when the domain doesn't exist", [this]()
			{
				const FBatchLookupResult Result = BatchLookup(FName("MappingTableTestMissingDomain"), { 1 });
				TestFalse(TEXT("The domain should not be found"), Result.bFoundDomain);
				TestEqual(TEXT("NextKey should not be called"), Result.NextKeyCallCount, 0);
				TestEqual(TEXT("OnResult should not be called"), Result.Rows.Num(), 0);
			});

			It("doesn't call OnResult when there are no keys", [this]()
			{
				MapKey(1, CreateRow());

				const FBatchLookupResult Result = BatchLookup(Domain, {});
				TestTrue(TEXT("The domain should be found"), Result.bFoundDomain);
				TestEqual(TEXT("NextKey should be called once"), Result.NextKeyCallCount, 1);
				TestEqual(TEXT("OnResult should not be called"), Result.Rows.Num(), 0);
			});

			It("reports an invalid row for a key whose row was removed through the direct API", [this]()
			{
				const RowHandle RemovedRow = CreateRow();
				const RowHandle KeptRow = CreateRow();
				MapKey(1, RemovedRow);
				MapKey(2, KeptRow);
				TedsInterface->RemoveRow(RemovedRow);

				const FBatchLookupResult Result = BatchLookup(Domain, { 1, 2 });
				if (TestEqual(TEXT("There should be one result per key"), Result.Rows.Num(), 2))
				{
					TestTrue(TEXT("The removed row's key should resolve to an invalid row"), Result.Rows[0] == InvalidRowHandle);
					TestTrue(TEXT("The kept row's key should resolve to its row"), Result.Rows[1] == KeptRow);
				}
			});

			// Only discriminates when the table is clean before the removal, which other removals in the session usually prevent.
			It("reports an invalid row for a key whose row was removed by a processor", [this]()
			{
				using namespace Queries;

				const RowHandle RemovedRow = CreateRow();
				const RowHandle KeptRow = CreateRow();
				MapKey(1, RemovedRow);
				MapKey(2, KeptRow);

				const QueryHandle Processor = TedsInterface->RegisterQuery(
					Select(
						TEXT("Mapping table test: remove a mapped row"),
						FProcessor(EQueryTickPhase::DuringPhysics, TedsInterface->GetQueryTickGroupName(EQueryTickGroups::Update)),
						[RemovedRow](IQueryContext& Context, const RowHandle* Rows)
						{
							for (const RowHandle Row : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
							{
								if (Row == RemovedRow)
								{
									Context.RemoveRow(Row);
								}
							}
						})
					.Where()
						.All<FTestColumnA>()
					.Compile());
				FTickableEditorObject::TickObjects(-1.f);
				TedsInterface->UnregisterQuery(Processor);

				TestFalse(TEXT("The processor should have removed the row"), TedsInterface->IsRowAvailable(RemovedRow));
				const FBatchLookupResult Result = BatchLookup(Domain, { 1, 2 });
				if (TestEqual(TEXT("There should be one result per key"), Result.Rows.Num(), 2))
				{
					TestTrue(TEXT("The removed row's key should resolve to an invalid row"), Result.Rows[0] == InvalidRowHandle);
					TestTrue(TEXT("The kept row's key should resolve to its row"), Result.Rows[1] == KeptRow);
				}
			});
		});
	}
} // namespace UE::Editor::DataStorage::Tests

#endif // WITH_TESTS
