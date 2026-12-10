// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS
#include "Containers/Ticker.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AutomationTest.h"

namespace UE::Editor::DataStorage::Queries::Tests
{
	// Verifies that CreateDirectQueryCallbackBinding and CreateSubqueryCallbackBinding bind callback
	// column parameters by type rather than by position, so a callback may reference any subset of the
	// query's selected columns in any order. FTestColumnInt and FTestColumnInt2 are layout-identical,
	// so a positional misfetch reads/writes a deterministic wrong value instead of garbage.
	BEGIN_DEFINE_SPEC(QueryCallbackBindingTestFixture, "Editor.DataStorage.QueryCallbackBinding",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		ICoreProvider* TedsInterface = nullptr;

		const FName DataTableName = "TestTable_QueryCallbackBinding_Data";
		const FName TriggerTableName = "TestTable_QueryCallbackBinding_Trigger";

		static constexpr int IntValue = 11;
		static constexpr int Int2Value = 22;

		TableHandle DataTable = InvalidTableHandle;
		TableHandle TriggerTable = InvalidTableHandle;

		RowHandle DataRow = InvalidRowHandle;

		TArray<RowHandle> Rows;
		TArray<QueryHandle> RegisteredQueries;

		// Subquery (processor) test state.
		bool bSubqueryRan = false;
		int SubqueryObservedInt = 0;
		int SubqueryObservedInt2 = 0;
		int32 ProcessorTestFramesRemaining = 0;
		FTSTicker::FDelegateHandle ProcessorTestTickerHandle;

		// RegisterTable is not idempotent; FindTable first to avoid re-registering.
		template<TColumnType... ColumnTypes>
		TableHandle FindOrRegisterTable(const FName& Name)
		{
			TableHandle Handle = TedsInterface->FindTable(Name);
			if (Handle == InvalidTableHandle)
			{
				Handle = TedsInterface->RegisterTable<ColumnTypes...>(Name);
			}
			return Handle;
		}

		RowHandle AddTrackedRow(TableHandle Table)
		{
			RowHandle Row = TedsInterface->AddRow(Table);
			Rows.Add(Row);
			return Row;
		}

		QueryHandle RegisterTrackedQuery(FQueryDescription&& Query)
		{
			QueryHandle Handle = TedsInterface->RegisterQuery(MoveTemp(Query));
			if (Handle != InvalidQueryHandle)
			{
				RegisteredQueries.Add(Handle);
			}
			return Handle;
		}

	END_DEFINE_SPEC(QueryCallbackBindingTestFixture)

	void QueryCallbackBindingTestFixture::Define()
	{
		BeforeEach([this]()
		{
			TedsInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!TestTrue("TEDS interface must be available", TedsInterface != nullptr))
			{
				return;
			}

			DataTable = FindOrRegisterTable<FTestColumnInt, FTestColumnInt2>(DataTableName);
			TriggerTable = FindOrRegisterTable<FTestTagColumnA>(TriggerTableName);

			// A single row with distinct, layout-identical column values so every test can tell
			// exactly which column a callback parameter was bound to.
			DataRow = AddTrackedRow(DataTable);
			if (FTestColumnInt* IntColumn = TedsInterface->GetColumn<FTestColumnInt>(DataRow))
			{
				IntColumn->TestInt = IntValue;
			}
			if (FTestColumnInt2* Int2Column = TedsInterface->GetColumn<FTestColumnInt2>(DataRow))
			{
				Int2Column->TestInt = Int2Value;
			}

			bSubqueryRan = false;
			SubqueryObservedInt = 0;
			SubqueryObservedInt2 = 0;
			ProcessorTestFramesRemaining = 30;
		});

		AfterEach([this]()
		{
			FTSTicker::RemoveTicker(ProcessorTestTickerHandle);
			ProcessorTestTickerHandle.Reset();

			if (TedsInterface == nullptr)
			{
				return;
			}

			for (RowHandle Row : Rows)
			{
				TedsInterface->RemoveRow(Row);
			}
			Rows.Empty();
			DataRow = InvalidRowHandle;

			for (QueryHandle Handle : RegisteredQueries)
			{
				TedsInterface->UnregisterQuery(Handle);
			}
			RegisteredQueries.Empty();

			TedsInterface = nullptr;
		});

		Describe("DirectQueryBinding", [this]
		{
			It("SuffixOnlyColumn_BindsByType",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				if (TedsInterface == nullptr)
				{
					return;
				}

				// A callback that only references the second selected column must receive that
				// column, not whatever happens to be first in the selection.
				QueryHandle Handle = RegisterTrackedQuery(Select()
					.ReadOnly<FTestColumnInt>()
					.ReadOnly<FTestColumnInt2>()
					.Compile());

				int ObservedInt2 = 0;
				TedsInterface->RunQuery(Handle, CreateDirectQueryCallbackBinding(
					[&ObservedInt2](IDirectQueryContext&, RowHandle, const FTestColumnInt2& Int2Column)
					{
						ObservedInt2 = Int2Column.TestInt;
					}));

				TestEqual("Suffix-only bound column reads the second column's value", ObservedInt2, Int2Value);
			});

			It("OutOfOrderColumns_BindByType",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				if (TedsInterface == nullptr)
				{
					return;
				}

				// Callback parameters in the reverse order of the selection must still each bind
				// to the column of their own type.
				QueryHandle Handle = RegisterTrackedQuery(Select()
					.ReadOnly<FTestColumnInt>()
					.ReadOnly<FTestColumnInt2>()
					.Compile());

				int ObservedInt = 0;
				int ObservedInt2 = 0;
				TedsInterface->RunQuery(Handle, CreateDirectQueryCallbackBinding(
					[&ObservedInt, &ObservedInt2](
						IDirectQueryContext&, RowHandle, const FTestColumnInt2& Int2Column, const FTestColumnInt& IntColumn)
					{
						ObservedInt2 = Int2Column.TestInt;
						ObservedInt = IntColumn.TestInt;
					}));

				TestEqual("First (out-of-order) parameter reads the second column's value", ObservedInt2, Int2Value);
				TestEqual("Second (out-of-order) parameter reads the first column's value", ObservedInt, IntValue);
			});

			It("PrefixColumns_StillBindCorrectly",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				if (TedsInterface == nullptr)
				{
					return;
				}

				// Regression guard: bindings that are an in-order prefix of the selection (the only
				// arrangement that worked before type-based matching) must keep working.
				QueryHandle Handle = RegisterTrackedQuery(Select()
					.ReadOnly<FTestColumnInt>()
					.ReadOnly<FTestColumnInt2>()
					.Compile());

				int ObservedSingle = 0;
				TedsInterface->RunQuery(Handle, CreateDirectQueryCallbackBinding(
					[&ObservedSingle](IDirectQueryContext&, RowHandle, const FTestColumnInt& IntColumn)
					{
						ObservedSingle = IntColumn.TestInt;
					}));
				TestEqual("Single prefix-bound column reads the first column's value", ObservedSingle, IntValue);

				int ObservedInt = 0;
				int ObservedInt2 = 0;
				TedsInterface->RunQuery(Handle, CreateDirectQueryCallbackBinding(
					[&ObservedInt, &ObservedInt2](
						IDirectQueryContext&, RowHandle, const FTestColumnInt& IntColumn, const FTestColumnInt2& Int2Column)
					{
						ObservedInt = IntColumn.TestInt;
						ObservedInt2 = Int2Column.TestInt;
					}));
				TestEqual("Full in-order binding reads the first column's value", ObservedInt, IntValue);
				TestEqual("Full in-order binding reads the second column's value", ObservedInt2, Int2Value);
			});

			It("SuffixOnlyMutableColumn_WritesToCorrectColumn",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				if (TedsInterface == nullptr)
				{
					return;
				}

				// The corruption case: a mutable binding to the second selected column must write to
				// that column and leave the first column untouched.
				QueryHandle Handle = RegisterTrackedQuery(Select()
					.ReadOnly<FTestColumnInt>()
					.ReadWrite<FTestColumnInt2>()
					.Compile());

				TedsInterface->RunQuery(Handle, CreateDirectQueryCallbackBinding(
					[](IDirectQueryContext&, RowHandle, FTestColumnInt2& Int2Column)
					{
						Int2Column.TestInt = 99;
					}));

				const FTestColumnInt* IntColumn = TedsInterface->GetColumn<FTestColumnInt>(DataRow);
				const FTestColumnInt2* Int2Column = TedsInterface->GetColumn<FTestColumnInt2>(DataRow);
				if (TestNotNull("Expected FTestColumnInt to be present on the row", IntColumn) &&
					TestNotNull("Expected FTestColumnInt2 to be present on the row", Int2Column))
				{
					TestEqual("The bound column received the write", Int2Column->TestInt, 99);
					TestEqual("The unbound first column is untouched", IntColumn->TestInt, IntValue);
				}
			});
		});

		Describe("SubqueryBinding", [this]
		{
			LatentIt("OutOfOrderColumns_BindByType", EAsyncExecution::TaskGraphMainTick,
				[this](const FDoneDelegate Done)
			{
				if (TedsInterface == nullptr)
				{
					Done.Execute();
					return;
				}

				// A subquery callback bound out of order must receive each column by type. Runs
				// through a processor because RunSubquery is only available inside query callbacks.
				QueryHandle Subquery = RegisterTrackedQuery(Select()
					.ReadOnly<FTestColumnInt>()
					.ReadOnly<FTestColumnInt2>()
					.Compile());

				RegisterTrackedQuery(
					Select(
						TEXT("QueryCallbackBinding out-of-order subquery"),
						FProcessor(EQueryTickPhase::PrePhysics, TedsInterface->GetQueryTickGroupName(EQueryTickGroups::Update))
							.SetExecutionMode(EExecutionMode::GameThread),
						[this](IQueryContext& Context, RowHandle)
						{
							if (!bSubqueryRan)
							{
								Context.RunSubquery(0, DataRow, CreateSubqueryCallbackBinding(
									[this](ISubqueryContext&, RowHandle, const FTestColumnInt2& Int2Column, const FTestColumnInt& IntColumn)
									{
										SubqueryObservedInt2 = Int2Column.TestInt;
										SubqueryObservedInt = IntColumn.TestInt;
										bSubqueryRan = true;
									}));
							}
						})
					.Where()
						.All<FTestTagColumnA>()
					.DependsOn()
						.SubQuery(Subquery)
					.Compile());

				AddTrackedRow(TriggerTable);

				// A freshly registered processor takes an unspecified number of frames to start
				// running; tick until it has, with a frame budget so a processor that never runs
				// becomes a failure rather than a hang.
				ProcessorTestTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([this, Done](float)
					{
						--ProcessorTestFramesRemaining;
						if (!bSubqueryRan && ProcessorTestFramesRemaining > 0)
						{
							return true;
						}

						TestTrue("Subquery callback ran", bSubqueryRan);
						TestEqual("First (out-of-order) parameter reads the second column's value",
							SubqueryObservedInt2, Int2Value);
						TestEqual("Second (out-of-order) parameter reads the first column's value",
							SubqueryObservedInt, IntValue);
						Done.Execute();
						return false;
					}),
					0.0f);
			});
		});
	}
} // namespace UE::Editor::DataStorage::Queries::Tests

#endif // WITH_TESTS
