// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/NumericLimits.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Misc/Timespan.h"
#include "Tasks/Task.h"
#include "TedsQueryStackInterfaces.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

class FTextFilterExpressionEvaluator;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace TedsContentBrowser::Private
{
	/** The text of a row which a search text tests, copied on the game thread so that a worker thread can test it */
	struct FRowSearchText
	{
		FString Name;

		// Empty while the search text tests no path
		FString Path;

		// The text of each column which the search text names, such as "Type" in "Type=class", by the name of the column. Two
		// columns with one name give two entries
		TArray<TPair<FName, FString>> ColumnTexts;
	};

	/** A search text in the syntax of the search of SAssetView, which tests the copied text of a row on any thread */
	class FRowTextSearch final
	{
	public:
		/** Compile SearchText. A word with no key also tests the path of a row if bInSearchesPaths is true, as in SAssetView */
		FRowTextSearch(const FString& InSearchText, bool bInSearchesPaths);

		/** Returns true if RowText matches the search text. Safe on any thread */
		bool Matches(const FRowSearchText& RowText) const;

		/** Returns true if a word with no key tests the path of a row */
		bool SearchesPaths() const;

		/** Returns true if the search text can test the column named Key, such as "Type" in "Type=class" */
		bool CanTestColumn(FName Key) const;

	private:
		TSharedRef<const FTextFilterExpressionEvaluator> Evaluator;

		FString SearchText;

		bool bSearchesPaths = false;
	};

	/**
	 * Keeps the rows of its parent which pass a search, over several updates, as SAssetView filters its items
	 * (FAssetViewItemCollection). Each update reads the text of the next rows on the game thread within its allotted time, and tests
	 * the copies with the search text on worker threads. The rows show as their results come, in the order of the parent. A row keeps
	 * its result while it stays in the parent, until RetestRows
	 */
	class FRowSearchNode final : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		/**
		 * Search the rows of InParent with InTextSearch, on the text which InReadRowText reads for it, and with InRowTest on the game
		 * thread, such as the badges of the search box. InTextSearch and InRowTest can be null, not both. Each new revision of InParent
		 * walks all its rows, so InParent needs a new revision only when its rows change, as FChangedRowsNode gives
		 */
		FRowSearchNode(
			TSharedPtr<IRowNode> InParent,
			const UE::Editor::DataStorage::ICoreProvider& InStorage,
			TSharedPtr<const FRowTextSearch> InTextSearch,
			TFunction<FRowSearchText(UE::Editor::DataStorage::RowHandle Row)> InReadRowText,
			TFunction<bool(UE::Editor::DataStorage::RowHandle Row)> InRowTest);

		/**
		 * Tests again each row of ChangedItems, or each row of the parent when ChangedItems is empty, which has a result or a pending
		 * test. A row keeps its last result until its new result comes
		 */
		void RetestRows(TConstArrayView<UE::Editor::DataStorage::RowHandle> ChangedItems);

		/** Returns true while a row of the parent waits for its result */
		bool IsSearching() const;

		/** Returns the fraction of the rows of the parent with a result */
		float GetProgress() const;

		// IRowNode
		virtual RevisionId GetRevision() const override;
		virtual void VisitParents(ParentListCallback Callback) override;
		virtual UE::Editor::DataStorage::FRowHandleArrayView GetRows() const override;
		virtual UE::Editor::DataStorage::FRowHandleArray& GetMutableRows() override;
		// ~IRowNode

	protected:
		// IRowNode
		virtual void Update(FTimespan AllottedTime) override;
		// ~IRowNode

	private:
		/** The rows of one task of the text test, the id of the test of each row, and the task, which returns the result of each row */
		struct FTextTestBatch
		{
			TArray<UE::Editor::DataStorage::RowHandle> TestedRows;
			TArray<uint32> TestIds;
			UE::Tasks::TTask<TBitArray<>> Task;
		};

		/** Queue each row of the parent with no result or a result to test again, in the order of the parent, and drop the results of the other rows */
		void QueueParentRows();

		/** Add Row to the end of QueuedRows unless it is there */
		void QueueRow(UE::Editor::DataStorage::RowHandle Row);

		/** Test the queued rows until EndSeconds, and start a task for the text test of the rows which pass RowTest. Returns the number of rows which show or hide */
		int32 TestQueuedRows(double EndSeconds);

		/** Take the results of the finished tasks, except a result which a later test of its row replaces. Returns the number of rows which show or hide */
		int32 MergeFinishedBatches();

		/** Keep the result of Row. Returns true if the row shows or hides because of it */
		bool SetResult(UE::Editor::DataStorage::RowHandle Row, bool bPasses);

		/** Set Rows to the rows of the parent which passed, in their order */
		void PublishRows();

		// The time of an update with no allotted time, as FRowSortNode
		static constexpr double MaxUpdateSeconds = 0.002;

		// The fewest rows which one worker thread tests
		static constexpr int32 MinRowsPerThread = 256;

		TSharedPtr<IRowNode> Parent;

		const UE::Editor::DataStorage::ICoreProvider& Storage;

		TSharedPtr<const FRowTextSearch> TextSearch;

		TFunction<FRowSearchText(UE::Editor::DataStorage::RowHandle Row)> ReadRowText;

		TFunction<bool(UE::Editor::DataStorage::RowHandle Row)> RowTest;

		// The result of each tested row of the parent: true for a row which passes
		TMap<UE::Editor::DataStorage::RowHandle, bool> Results;

		// The rows with a result which RetestRows asked to test again
		TSet<UE::Editor::DataStorage::RowHandle> RowsToRetest;

		// The rows which wait for their test, in the order of the parent, then the rows of RetestRows. The rows before NextQueuedRow are tested
		TArray<UE::Editor::DataStorage::RowHandle> QueuedRows;
		TSet<UE::Editor::DataStorage::RowHandle> QueuedRowSet;
		int32 NextQueuedRow = 0;

		// The id of the last test of each row which waits for the result of a task of Batches
		TMap<UE::Editor::DataStorage::RowHandle, uint32> PendingTestIds;

		// The id of the last test which a task started
		uint32 LastTestId = 0;

		// The tasks of the text test, in the order of their start
		TArray<FTextTestBatch> Batches;

		UE::Editor::DataStorage::FRowHandleArray Rows;

		// The rows which showed or hid since the last PublishRows
		int32 UnpublishedChangeCount = 0;

		RevisionId ParentRevision = TNumericLimits<RevisionId>::Max();

		RevisionId Revision = UninitializedRevisionId;
	};
} // namespace TedsContentBrowser::Private
