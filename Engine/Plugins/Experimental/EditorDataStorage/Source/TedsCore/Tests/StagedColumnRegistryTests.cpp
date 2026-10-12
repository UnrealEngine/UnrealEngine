// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "Async/Async.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/ColumnOperationBuilder.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "HAL/Thread.h"
#include "Misc/AutomationTest.h"
#include "Queries/QueryContextCapabilities/ColumnOperations.h"
#include "Queries/StagedColumnRegistry.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseEnvironment.h"
#include "TypedElementDatabaseScratchBuffer.h"

namespace UE::Editor::DataStorage::Tests
{
	static TableHandle RegisterStagedColumnRegistryTestTable(ICoreProvider* TedsInterface)
	{
		const FName TableName = TEXT("StagedColumnRegistryTestTable");
		TableHandle Table = TedsInterface->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			Table = TedsInterface->RegisterTable({ FTestColumnA::StaticStruct(), FTestTagColumnA::StaticStruct() }, TableName);
		}
		return Table;
	}

	static void StageTag(Queries::FStagedColumnRegistry& Registry, FScratchBuffer& Scratch, RowHandle Row, const UScriptStruct* Tag)
	{
		Queries::FColumnOperationState Ops;
		Ops.ZeroInitColumns.Add(Tag);
		Ops.OperationFlags = Queries::EColumnOperationFlags::HasZeroInit;
		Registry.Stage(Scratch, Row, Ops);
	}

	static void StageRemove(Queries::FStagedColumnRegistry& Registry, FScratchBuffer& Scratch, RowHandle Row, const UScriptStruct* Column)
	{
		Queries::FColumnOperationState Ops;
		Ops.RemoveColumns.Add(Column);
		Ops.OperationFlags = Queries::EColumnOperationFlags::HasRemoves;
		Registry.Stage(Scratch, Row, Ops);
	}

	static void StageInt(Queries::FStagedColumnRegistry& Registry, FScratchBuffer& Scratch, RowHandle Row, int32 Value)
	{
		FTestColumnInt Column{ .TestInt = Value };
		Queries::FColumnOperationState Ops;
		Ops.DataColumns.Add(FColumnCreationInfo
			{
				.ColumnType = FTestColumnInt::StaticStruct(),
				.ColumnData = &Column,
				.CopyConstructor = [](const UScriptStruct&, void* Destination, void* Source)
				{
					new(Destination) FTestColumnInt(*static_cast<const FTestColumnInt*>(Source));
				}
			});
		Ops.OperationFlags = Queries::EColumnOperationFlags::HasData;
		Queries::SecureDataColumnsToScratch(Scratch, Ops.DataColumns);
		Registry.Stage(Scratch, Row, Ops);
	}

	struct FScopedRadixSortThreshold
	{
		explicit FScopedRadixSortThreshold(const int32 Threshold)
			: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.StagedColumnRegistry.RadixSortThreshold")))
		{
			checkf(CVar, TEXT("TEDS.Feature.StagedColumnRegistry.RadixSortThreshold was not found."));
			Previous = CVar->GetInt();
			CVar->SetWithCurrentPriority(Threshold);
		}

		~FScopedRadixSortThreshold()
		{
			CVar->SetWithCurrentPriority(Previous);
		}

		IConsoleVariable* CVar = nullptr;
		int32 Previous = 0;
	};

	// Each test builds its own registry and scratch buffer and flushes them into the live storage, so the registry's lifetime and
	// thread handling can be checked without going through the environment's own registry.
	BEGIN_DEFINE_SPEC(EditorDataStorageStagedColumnRegistryFixture, "Editor.DataStorage.StagedColumnRegistry",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		ICoreProvider* TedsInterface = nullptr;
		FEnvironment* Environment = nullptr;
		TableHandle Table = InvalidTableHandle;
		TArray<RowHandle> CreatedRows;

		RowHandle CreateRow()
		{
			RowHandle Row = TedsInterface->AddRow(Table);
			CreatedRows.Add(Row);
			return Row;
		}

		void Flush(Queries::FStagedColumnRegistry& Registry, FScratchBuffer& Scratch)
		{
			Registry.FlushAll(Environment->GetMassEntityManager(), Environment->GetDirectDeferredCommands(), Scratch);
		}

		// Stages two values for one row on the game thread with FillerRecords records for another row in between, then checks the
		// second value wins.
		void TestLastValueWins(const int32 FillerRecords, const int32 RadixSortThreshold, const TCHAR* Label)
		{
			FScopedRadixSortThreshold ThresholdScope(RadixSortThreshold);
			FScratchBuffer Scratch;
			Queries::FStagedColumnRegistry Registry;
			const RowHandle Row = CreateRow();
			const RowHandle FillerRow = CreateRow();

			StageInt(Registry, Scratch, Row, 1);
			for (int32 Index = 0; Index < FillerRecords; ++Index)
			{
				StageTag(Registry, Scratch, FillerRow, FTestTagColumnC::StaticStruct());
			}
			StageInt(Registry, Scratch, Row, 99);
			Flush(Registry, Scratch);

			const FTestColumnInt* Column = TedsInterface->GetColumn<FTestColumnInt>(Row);
			if (TestNotNull(FString::Printf(TEXT("%s: the row should have the column"), Label), Column))
			{
				TestEqual(FString::Printf(TEXT("%s: the last staged value should win"), Label), Column->TestInt, 99);
			}
		}
	END_DEFINE_SPEC(EditorDataStorageStagedColumnRegistryFixture)

	void EditorDataStorageStagedColumnRegistryFixture::Define()
	{
		BeforeEach([this]()
		{
			TedsInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (TestNotNull(TEXT("Test requires a valid TEDS interface"), TedsInterface))
			{
				Environment = &static_cast<UEditorDataStorage*>(TedsInterface)->GetEnvironment();
				Table = RegisterStagedColumnRegistryTestTable(TedsInterface);
			}
		});

		AfterEach([this]()
		{
			for (RowHandle Row : CreatedRows)
			{
				TedsInterface->RemoveRow(Row);
			}
			CreatedRows.Empty();
		});

		It("applies records staged by a thread that exited before the flush", [this]()
		{
			FScratchBuffer Scratch;
			Queries::FStagedColumnRegistry Registry;
			const RowHandle Row = CreateRow();

			FThread StagingThread(TEXT("StagedColumnRegistryTest"), [&Registry, &Scratch, Row]()
				{
					StageTag(Registry, Scratch, Row, FTestTagColumnC::StaticStruct());
				});
			StagingThread.Join();

			Flush(Registry, Scratch);

			TestTrue(TEXT("The exited thread's staged tag should be applied"), TedsInterface->HasColumns<FTestTagColumnC>(Row));
		});

		It("keeps the records of two registries staged from the same thread apart", [this]()
		{
			FScratchBuffer Scratch;
			Queries::FStagedColumnRegistry First;
			Queries::FStagedColumnRegistry Second;
			const RowHandle Row = CreateRow();

			StageTag(First, Scratch, Row, FTestTagColumnC::StaticStruct());
			StageTag(Second, Scratch, Row, FTestTagColumnD::StaticStruct());

			Flush(First, Scratch);
			TestTrue(TEXT("Flushing the first registry should apply its tag"), TedsInterface->HasColumns<FTestTagColumnC>(Row));
			TestFalse(TEXT("Flushing the first registry should not apply the second's tag"),
				TedsInterface->HasColumns<FTestTagColumnD>(Row));
			TestFalse(TEXT("The second registry should still hold its record"), Second.IsEmpty());

			Flush(Second, Scratch);
			TestTrue(TEXT("Flushing the second registry should apply its tag"), TedsInterface->HasColumns<FTestTagColumnD>(Row));
		});

		It("can be destroyed with records still staged from several threads", [this]()
		{
			FScratchBuffer Scratch;
			const RowHandle Row = CreateRow();
			Queries::FStagedColumnRegistry Registry;
			StageTag(Registry, Scratch, Row, FTestTagColumnC::StaticStruct());
			Async(EAsyncExecution::Thread, [&Registry, &Scratch, Row]()
				{
					StageTag(Registry, Scratch, Row, FTestTagColumnD::StaticStruct());
				}).Wait();

			TestFalse(TEXT("The registry should hold records when it's destroyed"), Registry.IsEmpty());
		});

		It("reports whether anything is staged", [this]()
		{
			FScratchBuffer Scratch;
			Queries::FStagedColumnRegistry Registry;
			const RowHandle Row = CreateRow();
			TestTrue(TEXT("A new registry should be empty"), Registry.IsEmpty());

			StageTag(Registry, Scratch, Row, FTestTagColumnC::StaticStruct());
			TestFalse(TEXT("The registry should not be empty after staging on the game thread"), Registry.IsEmpty());
			Flush(Registry, Scratch);
			TestTrue(TEXT("The registry should be empty after the first flush"), Registry.IsEmpty());

			Async(EAsyncExecution::Thread, [&Registry, &Scratch, Row]()
				{
					StageTag(Registry, Scratch, Row, FTestTagColumnD::StaticStruct());
				}).Wait();
			TestFalse(TEXT("The registry should not be empty after staging on another thread"), Registry.IsEmpty());
			Flush(Registry, Scratch);
			TestTrue(TEXT("The registry should be empty after the second flush"), Registry.IsEmpty());
		});

		It("applies records staged into the block kept from the previous flush and after the blocks are released", [this]()
		{
			FScratchBuffer Scratch;
			Queries::FStagedColumnRegistry Registry;
			const RowHandle Row = CreateRow();

			StageTag(Registry, Scratch, Row, FTestTagColumnC::StaticStruct());
			Flush(Registry, Scratch);
			TestTrue(TEXT("The first flush should apply its tag"), TedsInterface->HasColumns<FTestTagColumnC>(Row));

			StageTag(Registry, Scratch, Row, FTestTagColumnD::StaticStruct());
			Flush(Registry, Scratch);
			TestTrue(TEXT("A record staged into the kept block should be applied"), TedsInterface->HasColumns<FTestTagColumnD>(Row));

			Registry.ReleaseBlocks();
			// Three rotations recycle the memory the released block came from.
			for (int32 Rotation = 0; Rotation < 3; ++Rotation)
			{
				Scratch.BatchDelete();
			}
			StageRemove(Registry, Scratch, Row, FTestTagColumnC::StaticStruct());
			Flush(Registry, Scratch);
			TestFalse(TEXT("A record staged after the blocks were released should be applied"),
				TedsInterface->HasColumns<FTestTagColumnC>(Row));
		});

		It("keeps the last value staged on one thread when both records share a record block", [this]()
		{
			TestLastValueWins(0, 1, TEXT("radix sort"));
			TestLastValueWins(0, 1000, TEXT("stable sort"));
		});

		It("keeps the last value staged on one thread when the two records straddle a record block", [this]()
		{
			// More records than one block holds, so the two values land in different blocks.
			TestLastValueWins(300, 1, TEXT("radix sort"));
			TestLastValueWins(300, 1000, TEXT("stable sort"));
		});
	}
} // namespace UE::Editor::DataStorage::Tests

#endif // WITH_TESTS
