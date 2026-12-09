// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformTime.h"
#include "Misc/Timespan.h"
#include "TedsQueryStackExecutor.h"
#include "TedsQueryStackInterfaces.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "Templates/SharedPointer.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::DataStorage::Testing
{
	/** Owns one scenario's rows and removes them on exit. Its filter keeps every other row it added. */
	class FRowFilterNodeFixture
	{
	public:
		explicit FRowFilterNodeFixture(ICoreProvider& InStorage)
			: Storage(InStorage)
			, KeptRows(MakeShared<TSet<RowHandle>>())
			, FilterCallCount(MakeShared<int32>(0))
			, Filter(MakeFilter(KeptRows, FilterCallCount))
		{
			// Tables cannot be unregistered, so repeated runs reuse the one from the first run.
			Table = Storage.FindTable(TableName);
			if (Table == InvalidTableHandle)
			{
				Table = Storage.RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
			}
		}

		~FRowFilterNodeFixture()
		{
			for (RowHandle Row : Rows)
			{
				if (Storage.IsRowAvailable(Row))
				{
					Storage.RemoveRow(Row);
				}
			}
		}

		TArray<RowHandle> AddRows(int32 Count)
		{
			TArray<RowHandle> AddedRows;
			AddedRows.Reserve(Count);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const RowHandle Row = Storage.AddRow(Table);
				Rows.Add(Row);
				AddedRows.Add(Row);
				if (Index % 2 == 0)
				{
					KeptRows->Add(Row);
				}
			}
			return AddedRows;
		}

		static TSharedRef<QueryStack::FRowArrayNode> MakeSource(TConstArrayView<RowHandle> SourceRows)
		{
			return MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray(FRowHandleArrayView(SourceRows, FRowHandleArrayView::EFlags::IsUnique)));
		}

		static void SetSourceRows(QueryStack::FRowArrayNode& Source, TConstArrayView<RowHandle> SourceRows)
		{
			Source.GetMutableRows() = FRowHandleArray(FRowHandleArrayView(SourceRows, FRowHandleArrayView::EFlags::IsUnique));
			Source.MarkDirty();
		}

		TSharedRef<QueryStack::FRowFilterNode> MakeNode(const TSharedRef<QueryStack::FRowArrayNode>& Source, FTimespan MaxFrameDuration) const
		{
			TSharedRef<QueryStack::FRowFilterNode> Node = MakeShared<QueryStack::FRowFilterNode>(&Storage, Source, Filter);
			if (!MaxFrameDuration.IsZero())
			{
				Node->SetMaxFrameDuration(MaxFrameDuration);
			}
			return Node;
		}

		/** The rows a single call over the whole parent keeps, which is what the node produced before it could spread its work. */
		FRowHandleArray FilterInOneCall(FRowHandleArrayView ParentRows)
		{
			FRowHandleArray Result;
			Storage.FilterRowsBy(Result, ParentRows, ICoreProvider::EFilterOptions::Default, Filter);
			return Result;
		}

		/** Changes what the filter answers for a row from now on. */
		void SetKept(RowHandle Row, bool bKept)
		{
			if (bKept)
			{
				KeptRows->Add(Row);
			}
			else
			{
				KeptRows->Remove(Row);
			}
		}

		/** How many rows the filter has been called on since this was last called. */
		int32 TakeFilterCallCount()
		{
			const int32 Count = *FilterCallCount;
			*FilterCallCount = 0;
			return Count;
		}

	private:
		static Queries::TConstQueryFunction<bool> MakeFilter(TSharedRef<const TSet<RowHandle>> InKeptRows, TSharedRef<int32> InFilterCallCount)
		{
			return Queries::BuildConstQueryFunction<bool>(
				[InKeptRows, InFilterCallCount](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
				{
					++(*InFilterCallCount);
					return InKeptRows->Contains(Context.GetCurrentRow());
				});
		}

		static inline const FName TableName = "RowFilterNodeTest";

		ICoreProvider& Storage;
		TableHandle Table = InvalidTableHandle;
		TArray<RowHandle> Rows;
		TSharedRef<TSet<RowHandle>> KeptRows;
		TSharedRef<int32> FilterCallCount;
		Queries::TConstQueryFunction<bool> Filter;
	};

	/**
	 * Runs one full update. The node then measures its step against its own frame duration, so with a duration of one tick
	 * every update stops after a single slice and how far a pass gets doesn't depend on the machine running the test.
	 */
	void StepNode(const TSharedRef<QueryStack::FRowFilterNode>& Node)
	{
		QueryStack::FExplicitUpdateExecutor("RowFilterNodeTestStepExecutor", Node).Update();
	}

	/** Updates until a pass has published all of its rows. */
	void UpdateUntilFiltered(const TSharedRef<QueryStack::FRowFilterNode>& Node)
	{
		QueryStack::FExplicitCooperativeExecutor Executor("RowFilterNodeTestExecutor", Node);
		const QueryStack::INode::RevisionId StartRevision = Node->GetRevision();
		const uint64 StartCycles = FPlatformTime::Cycles64();
		// A first pass that waits for the next update isn't under way yet, so the revision is what tells it apart from a finished one.
		do
		{
			Executor.Update(FTimespan::FromMilliseconds(10));
		} while ((Node->IsFiltering() || Node->GetRevision() == StartRevision)
			&& FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles) < 5.0);

		CHECK_MESSAGE(TEXT("Filtering didn't complete in time."), !Node->IsFiltering() && Node->GetRevision() != StartRevision);
	}

	bool AreSameRows(TConstArrayView<RowHandle> Actual, TConstArrayView<RowHandle> Expected)
	{
		if (Actual.Num() != Expected.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Actual.Num(); ++Index)
		{
			if (Actual[Index] != Expected[Index])
			{
				return false;
			}
		}
		return true;
	}

	bool IsStartOf(TConstArrayView<RowHandle> Actual, TConstArrayView<RowHandle> Expected)
	{
		return Actual.Num() <= Expected.Num() && AreSameRows(Actual, Expected.Left(Actual.Num()));
	}
} // namespace UE::Editor::DataStorage::Testing

TEST_CASE_NAMED(TEDS_QueryStack_RowFilterNode_Tests, "Editor::DataStorage::QueryStack::FRowFilterNode", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::QueryStack;
	using namespace UE::Editor::DataStorage::Testing;

	// Several slices' worth, so a pass driven one slice per update spans several updates.
	constexpr int32 RowCount = 200;
	const FTimespan OneTick = FTimespan(1);
	// Long enough that a pass finishes before it would publish part of its rows.
	const FTimespan NeverPublish = FTimespan::FromHours(1.0);

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("A zero frame duration filters within the update that sees the parent change")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(RowCount);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Rows);
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, FTimespan::Zero());
			const FRowHandleArray Expected = Fixture.FilterInOneCall(Source->GetRows());
			REQUIRE(Expected.Num() == RowCount / 2);

			StepNode(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));
			CHECK_EQUALS(TEXT("Revision"), Node->GetRevision(), 1);
			CHECK_MESSAGE(TEXT("No pass should be left under way."), !Node->IsFiltering());

			const TArray<RowHandle> ChangedRows(Rows.GetData() + RowCount / 2, RowCount / 2);
			FRowFilterNodeFixture::SetSourceRows(*Source, ChangedRows);
			const FRowHandleArray ChangedExpected = Fixture.FilterInOneCall(Source->GetRows());

			StepNode(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the changed parent."), AreSameRows(Node->GetRows(), ChangedExpected.GetRows()));
			CHECK_EQUALS(TEXT("Revision after the parent changed"), Node->GetRevision(), 2);
		}

		SECTION("The first spread-out pass waits for the next update")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);

			StepNode(Node);
			CHECK_EQUALS(TEXT("Revision after the first update"), Node->GetRevision(), INode::UninitializedRevisionId);
			CHECK_MESSAGE(TEXT("Nothing should be published by the first update."), Node->GetRows().IsEmpty());
			CHECK_MESSAGE(TEXT("The first update shouldn't start the pass."), !Node->IsFiltering());

			StepNode(Node);
			CHECK_MESSAGE(TEXT("The second update should start the pass."), Node->IsFiltering());
		}

		SECTION("A spread-out pass ends with the same rows as a single update")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);
			const FRowHandleArray Expected = Fixture.FilterInOneCall(Source->GetRows());

			StepNode(Node);
			int32 FilteringUpdateCount = 0;
			do
			{
				StepNode(Node);
				++FilteringUpdateCount;
				if (Node->IsFiltering())
				{
					CHECK_MESSAGE(TEXT("Rows were published before the pass completed."), Node->GetRows().IsEmpty());
				}
			} while (Node->IsFiltering() && FilteringUpdateCount <= RowCount);

			CHECK_MESSAGE(TEXT("The pass should have been spread over several updates."), FilteringUpdateCount > 1);
			CHECK_MESSAGE(TEXT("The pass should have completed."), !Node->IsFiltering());
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));
			CHECK_EQUALS(TEXT("Revision"), Node->GetRevision(), 1);
		}

		SECTION("The rows found so far are published while a pass is under way")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(OneTick);
			const FRowHandleArray Expected = Fixture.FilterInOneCall(Source->GetRows());

			StepNode(Node);
			StepNode(Node);
			REQUIRE(Node->IsFiltering());
			CHECK_EQUALS(TEXT("Revision after the first slice"), Node->GetRevision(), 1);
			CHECK_MESSAGE(TEXT("The first slice's rows should have been published."), !Node->GetRows().IsEmpty());
			CHECK_MESSAGE(TEXT("The published rows should be the start of the full result."), IsStartOf(Node->GetRows(), Expected.GetRows()));

			UpdateUntilFiltered(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));
		}

		SECTION("A parent change in the middle of a pass restarts it on the new rows")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(RowCount);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Rows);
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);

			StepNode(Node);
			StepNode(Node);
			REQUIRE(Node->IsFiltering());

			// Reversed and without the rows the pass already went through, so carrying on with the earlier rows can't produce this.
			TArray<RowHandle> ChangedRows;
			for (int32 Index = RowCount - 1; Index >= RowCount / 2; --Index)
			{
				ChangedRows.Add(Rows[Index]);
			}
			FRowFilterNodeFixture::SetSourceRows(*Source, ChangedRows);
			const FRowHandleArray ChangedExpected = Fixture.FilterInOneCall(Source->GetRows());

			StepNode(Node);
			CHECK_MESSAGE(TEXT("The restarted pass should be under way in the update that sees the change."), Node->IsFiltering());

			UpdateUntilFiltered(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the changed parent."), AreSameRows(Node->GetRows(), ChangedExpected.GetRows()));
		}

		SECTION("Later passes start in the update that sees the parent change")
		{
			// Fewer rows than a slice holds, so a pass that starts completes in the same update.
			constexpr int32 SmallRowCount = 20;
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(SmallRowCount);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Rows);
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			UpdateUntilFiltered(Node);

			const TArray<RowHandle> ChangedRows(Rows.GetData(), SmallRowCount / 2);
			FRowFilterNodeFixture::SetSourceRows(*Source, ChangedRows);
			const FRowHandleArray ChangedExpected = Fixture.FilterInOneCall(Source->GetRows());

			StepNode(Node);
			CHECK_MESSAGE(TEXT("The pass should have completed."), !Node->IsFiltering());
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the changed parent."), AreSameRows(Node->GetRows(), ChangedExpected.GetRows()));
		}

		SECTION("Rows of an earlier pass that no longer exist are dropped when a new pass starts")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(RowCount);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Rows);
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);
			UpdateUntilFiltered(Node);
			const int32 CompletedRowCount = Node->GetRows().Num();
			const INode::RevisionId CompletedRevision = Node->GetRevision();

			// Both are rows the filter keeps, so the completed pass published them.
			const RowHandle RemovedRows[] = { Rows[0], Rows[2] };
			REQUIRE(Node->GetRows().Contains(RemovedRows[0]));
			REQUIRE(Node->GetRows().Contains(RemovedRows[1]));
			for (RowHandle Row : RemovedRows)
			{
				Storage->RemoveRow(Row);
			}
			const TArray<RowHandle> RemainingRows(Rows.GetData() + 3, RowCount - 3);
			FRowFilterNodeFixture::SetSourceRows(*Source, RemainingRows);

			StepNode(Node);
			REQUIRE(Node->IsFiltering());
			CHECK_MESSAGE(TEXT("Dropping rows should bump the revision."), Node->GetRevision() > CompletedRevision);
			CHECK_EQUALS(TEXT("Rows left from the earlier pass"), Node->GetRows().Num(), CompletedRowCount - 2);
			CHECK_MESSAGE(TEXT("The first removed row is still published."), !Node->GetRows().Contains(RemovedRows[0]));
			CHECK_MESSAGE(TEXT("The second removed row is still published."), !Node->GetRows().Contains(RemovedRows[1]));

			UpdateUntilFiltered(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the changed parent."),
				AreSameRows(Node->GetRows(), Fixture.FilterInOneCall(Source->GetRows()).GetRows()));
		}

		SECTION("Changing the frame duration in the middle of a pass restarts the filtering")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);
			const FRowHandleArray Expected = Fixture.FilterInOneCall(Source->GetRows());

			StepNode(Node);
			StepNode(Node);
			REQUIRE(Node->IsFiltering());

			Node->SetMaxFrameDuration(FTimespan::Zero());
			CHECK_MESSAGE(TEXT("Switching to a single update should drop the pass under way."), !Node->IsFiltering());
			StepNode(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));

			Node->SetMaxFrameDuration(OneTick);
			StepNode(Node);
			REQUIRE(Node->IsFiltering());
			CHECK_MESSAGE(TEXT("The earlier rows should stay published while the new pass runs."), AreSameRows(Node->GetRows(), Expected.GetRows()));

			Node->SetMaxFrameDuration(FTimespan(2));
			CHECK_MESSAGE(TEXT("A new frame duration should drop the pass under way."), !Node->IsFiltering());
			UpdateUntilFiltered(Node);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));
		}

		SECTION("No progress is reported when the filtering happens within a single update")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, FTimespan::Zero());

			CHECK_MESSAGE(TEXT("No progress should be reported before the update."), !Node->GetFilterProgress().IsSet());
			StepNode(Node);
			CHECK_MESSAGE(TEXT("No progress should be reported after the update."), !Node->GetFilterProgress().IsSet());
		}

		SECTION("The progress of a spread-out pass grows from zero and is unset once the pass completes")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);

			CHECK_EQUALS(TEXT("Progress before the first update"), Node->GetFilterProgress().Get(-1.0f), 0.0f);
			StepNode(Node);
			CHECK_EQUALS(TEXT("Progress while the first pass waits"), Node->GetFilterProgress().Get(-1.0f), 0.0f);

			float PreviousProgress = 0.0f;
			int32 FilteringUpdateCount = 0;
			do
			{
				StepNode(Node);
				++FilteringUpdateCount;
				if (Node->IsFiltering())
				{
					const float Progress = Node->GetFilterProgress().Get(-1.0f);
					CHECK_MESSAGE(TEXT("Progress should grow with every update."), Progress > PreviousProgress);
					CHECK_MESSAGE(TEXT("Progress should stay below one while the pass is under way."), Progress < 1.0f);
					PreviousProgress = Progress;
				}
			} while (Node->IsFiltering() && FilteringUpdateCount <= RowCount);

			CHECK_MESSAGE(TEXT("The pass should have completed."), !Node->IsFiltering());
			CHECK_MESSAGE(TEXT("No progress should be reported once the pass completed."), !Node->GetFilterProgress().IsSet());

			Node->ForceRefresh();
			CHECK_EQUALS(TEXT("Progress after a refresh request"), Node->GetFilterProgress().Get(-1.0f), 0.0f);
		}

		SECTION("A refresh during a spread-out pass resets the progress to zero")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Fixture.AddRows(RowCount));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);

			StepNode(Node);
			StepNode(Node);
			StepNode(Node);
			CHECK_MESSAGE(TEXT("The pass should still be under way."), Node->IsFiltering());
			CHECK_MESSAGE(TEXT("The pass should have made progress."), Node->GetFilterProgress().Get(-1.0f) > 0.0f);

			Node->ForceRefresh();
			CHECK_EQUALS(TEXT("Progress after a refresh during the pass"), Node->GetFilterProgress().Get(-1.0f), 0.0f);
		}

		SECTION("An incremental node only filters the rows that are new to the parent")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(RowCount);
			const TArray<RowHandle> SecondHalf(Rows.GetData() + RowCount / 2, RowCount / 2);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(SecondHalf);
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, FTimespan::Zero());
			Node->SetIncremental(true);

			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered by the first update"), Fixture.TakeFilterCallCount(), RowCount / 2);

			// The new rows come before the earlier ones, so the result has to follow the parent's order rather than the order of filtering.
			FRowFilterNodeFixture::SetSourceRows(*Source, Rows);
			const FRowHandleArray Expected = Fixture.FilterInOneCall(Source->GetRows());
			Fixture.TakeFilterCallCount();

			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered after rows were added"), Fixture.TakeFilterCallCount(), RowCount / 2);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));

			// Rows that leave the parent are filtered again when they come back.
			FRowFilterNodeFixture::SetSourceRows(*Source, SecondHalf);
			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered after rows were removed"), Fixture.TakeFilterCallCount(), 0);
			FRowFilterNodeFixture::SetSourceRows(*Source, Rows);
			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered after removed rows came back"), Fixture.TakeFilterCallCount(), RowCount / 2);
		}

		SECTION("An incremental node keeps a row's result until the row or the node is refreshed")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(RowCount);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(Rows);
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, FTimespan::Zero());
			Node->SetIncremental(true);
			StepNode(Node);
			Fixture.TakeFilterCallCount();

			// The filter keeps the rows at even indices, so this changes its answer for one row either way.
			const RowHandle NoLongerKept = Rows[0];
			const RowHandle NowKept = Rows[1];
			Fixture.SetKept(NoLongerKept, false);
			Fixture.SetKept(NowKept, true);

			FRowFilterNodeFixture::SetSourceRows(*Source, Rows);
			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered after the parent changed"), Fixture.TakeFilterCallCount(), 0);
			CHECK_MESSAGE(TEXT("The row that passed should keep its result."), Node->GetRows().Contains(NoLongerKept));
			CHECK_MESSAGE(TEXT("The row that failed should keep its result."), !Node->GetRows().Contains(NowKept));

			const INode::RevisionId RevisionBeforeRefresh = Node->GetRevision();
			Node->RefreshRows(FRowHandleArrayView({ NoLongerKept }, FRowHandleArrayView::EFlags::IsUnique));
			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered after refreshing one"), Fixture.TakeFilterCallCount(), 1);
			CHECK_MESSAGE(TEXT("Refreshing a row should filter it without a parent change."), Node->GetRevision() > RevisionBeforeRefresh);
			CHECK_MESSAGE(TEXT("The refreshed row should have been filtered again."), !Node->GetRows().Contains(NoLongerKept));
			CHECK_MESSAGE(TEXT("The row that wasn't refreshed should keep its result."), !Node->GetRows().Contains(NowKept));

			Node->ForceRefresh();
			StepNode(Node);
			CHECK_EQUALS(TEXT("Rows filtered after refreshing the node"), Fixture.TakeFilterCallCount(), RowCount);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."),
				AreSameRows(Node->GetRows(), Fixture.FilterInOneCall(Source->GetRows()).GetRows()));
		}

		SECTION("An incremental node that spreads its filtering only filters the rows that are new to the parent")
		{
			FRowFilterNodeFixture Fixture(*Storage);
			const TArray<RowHandle> Rows = Fixture.AddRows(RowCount);
			TSharedRef<FRowArrayNode> Source = FRowFilterNodeFixture::MakeSource(TArray<RowHandle>(Rows.GetData() + RowCount / 2, RowCount / 2));
			TSharedRef<FRowFilterNode> Node = Fixture.MakeNode(Source, OneTick);
			Node->SetPublishInterval(NeverPublish);
			Node->SetIncremental(true);
			UpdateUntilFiltered(Node);
			CHECK_EQUALS(TEXT("Rows filtered by the first pass"), Fixture.TakeFilterCallCount(), RowCount / 2);

			FRowFilterNodeFixture::SetSourceRows(*Source, Rows);
			const FRowHandleArray Expected = Fixture.FilterInOneCall(Source->GetRows());
			Fixture.TakeFilterCallCount();

			UpdateUntilFiltered(Node);
			CHECK_EQUALS(TEXT("Rows filtered after rows were added"), Fixture.TakeFilterCallCount(), RowCount / 2);
			CHECK_MESSAGE(TEXT("The rows differ from a single call over the parent."), AreSameRows(Node->GetRows(), Expected.GetRows()));
		}
	}
}

#endif // #if WITH_TESTS
