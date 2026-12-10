// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.
// The producer's state of one component: per value page its newest snapshot (a shared base and a view of the newest tick's
// values), and the view the open tick writes in place.

#include "Async/Mutex.h"
#include "Async/ParallelFor.h"
#include "Async/UniqueLock.h"
#include "Containers/ArrayView.h"
#include "Containers/ChunkedBitArray.h"
#include "Entity/WriterTickData.h"
#include "Containers/ValueDataArray.h"
#include "Containers/ValuePageArray.h"
#include "Containers/ValuePageSnapshot.h"
#include "Containers/ValuePageView.h"
#include "Entity/EntityComponentUtils.h"
#include "Entity/EntityDataStore.h"
#include "Entity/TickComponentState.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/UniquePtr.h"
#include <atomic>

namespace UE::StateStream::Private
{
	template<typename EntityType>
	struct TConsumerBaseState;

	template<typename EntityType, typename ComponentType>
	struct TConsumerComponentState;

	/** The producer's state of one component, type-erased (see TProducerComponentState). It also makes the consumers' states of
	 *  the component, as only the typed state knows the component type. */
	template<typename EntityType>
	struct TProducerBaseState
	{
		explicit TProducerBaseState(const int32 InByteSize);
		virtual ~TProducerBaseState() = default;

		/** The tick opens: the views it writes in place laid out, one per page holding values. Producer thread. */
		virtual void OpenTickValues(FProducerTickUpdates& TickUpdates) = 0;

		/** The open tick closes: the entities the writer threads wrote (TickWriters, one per thread) and the pages holding values
		 *  go to the tick, each page as of it, in page order; the entities given a first value are checked against
		 *  CloseContext. ClosingPages: the close's array of pages, kept for its capacity. Producer thread, once the tick's
		 *  writers are done. */
		virtual void CloseTickValues(FProducerTickUpdates& TickUpdates, TConstArrayView<FWriterTickData*> TickWriters, const FTickCloseContext& CloseContext,
			TArray<FIndexedBitWord>& ClosingPages) = 0;

		/** Whether a page holds values its base does not: every close visits it, written or not, until they are in its base */
		virtual bool HasReservedPages() const = 0;

		/** Whether an entity holds a value in a closed tick (StoredBits): a join tick closes the component */
		bool HasStoredValues() const
		{
			return !StoredBits.IsEmpty();
		}

		/** A tick retires: its write values let go of. Producer thread. */
		virtual void RetireTickValues(FTickBaseState& RetiredState) = 0;

		/** The tick deleting entities retires: every consumer dropped them, so they hold no value anymore, and a value page left
		 *  with none lets go of its values. Producer thread. */
		virtual void RemoveDeletedValues(const FPow2ChunkedArray<int32>& DeletedEntities) = 0;

		/** A consumer's state of this component, reading the ticks of RetainedTicks */
		virtual TUniquePtr<TConsumerBaseState<EntityType>> MakeConsumerState(const FRetainedTickRing& RetainedTicks) const = 0;

		/** A human-readable name of the component type, for debug output */
		virtual const TCHAR* GetDebugName() const = 0;

		/** Bytes of the bases of the component's newest values. The ticks' values are the ticks' (FTickBaseState::GetAllocatedSize);
		 *  a base a newer one replaced lives on until the ticks and consumers holding it let go, uncounted. */
		virtual int64 GetMemorySize() const = 0;

		/** Bytes of the state's tables and bits: its values' bases are GetMemorySize */
		virtual uint64 GetAllocatedSize() const;

		/** The tick deleting the entities closes: their newest values take no more writes. Producer thread, the writers done. */
		void ForgetDeletedValues(const FPow2ChunkedArray<int32>& DeletedEntities);

		/** Bytes of a value, which checks the type of a typed lookup */
		const int32 ByteSize = 0;

		/** The entities holding a newest value of the component: set as the tick of their first write closes, cleared when the
		 *  tick deleting them closes. Producer side. */
		FChunkedBitArray ValueBits;

		/** The entities holding a value of the component in a closed tick: set as the tick of their first value closes, cleared
		 *  when the tick deleting them retires. The values a page keeps: a consumer taking a deletion in shows the deleted
		 *  entity once more. Producer thread. */
		FChunkedBitArray StoredBits;
	};

	/** Producer state of one component. Per value page, its newest snapshot (see TValuePageSnapshot): a view of the newest
	 *  tick's values over a base shared with the ticks and consumers. The open tick's writers write the entities of those
	 *  values in place, in a view of the tick's write values laid out at open; any other entity (a first value, a page's new
	 *  entities, one woken from the base) goes to the writer thread's values (see TWriterPageValues), found by any thread through
	 *  its page's pointers, or in a page that held no value to its place in a spawned base. Each writer thread marks the
	 *  entities it wrote: a thread's modify starts from the tick's earlier writes of its own, so an entity's modifies in a tick
	 *  are one thread's, its sets any thread's (development builds report a modify and another thread's write).
	 *  The close visits every page written or holding values: the values not written now are carried into the new view
	 *  (copied, not dirty), a page whose values grew takes a view of the tick's close values, the writers' values are placed
	 *  (a page that held no value, a spawn, makes its base of them),
	 *  and the base is rebuilt once the values carried since the last rebuild reach the size of the base a rebuild makes. The
	 *  tick lists each page visited with its new snapshot: a page holding values is listed by every tick until they are in its
	 *  base, so no snapshot outlives the tick whose values it points into. */
	template<typename EntityType, typename ComponentType>
	struct TProducerComponentState : public TProducerBaseState<EntityType>
	{
		using Super = TProducerBaseState<EntityType>;
		using Super::ValueBits;
		using Super::StoredBits;
		using FTickComponentState = TTickComponentState<ComponentType>;
		using FTickValuePage = typename FTickComponentState::FTickValuePage;
		using FValuePageSnapshot = TValuePageSnapshot<ComponentType>;
		using FValuePageView = TValuePageView<ComponentType>;
		using FWriterValues = TWriterPageValues<ComponentType>;

		/** Unique id of the component type, indexing the tables of component types */
		static inline const uint32 TypeId = GetComponentTypeId<EntityType, ComponentType>();

		TProducerComponentState();

		//~ Begin TProducerBaseState interface
		virtual void OpenTickValues(FProducerTickUpdates& TickUpdates) override;
		virtual void CloseTickValues(FProducerTickUpdates& TickUpdates, TConstArrayView<FWriterTickData*> TickWriters, const FTickCloseContext& CloseContext,
			TArray<FIndexedBitWord>& ClosingPages) override;
		virtual bool HasReservedPages() const override;
		virtual void RetireTickValues(FTickBaseState& RetiredState) override;
		virtual void RemoveDeletedValues(const FPow2ChunkedArray<int32>& DeletedEntities) override;
		virtual TUniquePtr<TConsumerBaseState<EntityType>> MakeConsumerState(const FRetainedTickRing& RetainedTicks) const override;
		virtual const TCHAR* GetDebugName() const override;
		virtual int64 GetMemorySize() const override;

		virtual uint64 GetAllocatedSize() const override;
		//~ End TProducerBaseState interface

		//~ Writes, to the entity's newest value. A returned reference stays valid until the thread's next write of the component.

		/** Write the whole value */
		void SetComponentData(const int32 EntityIndex, ComponentType&& ComponentData, const FComponentWriteContext& WriteContext);

		/** The value to change, starting from the entity's previous one */
		ComponentType& ModifyComponentData(const int32 EntityIndex, const FComponentWriteContext& WriteContext);

		/** Like ModifyComponentData for FULL overwrites: a value that needs construction is default-constructed by the
		 *  thread's first write of it in the tick, rather than starting from the previous one. The caller must assign
		 *  every member it reads back. */
		ComponentType& OverwriteComponentData(const int32 EntityIndex, const FComponentWriteContext& WriteContext);

		/** Writes of NumWrites entities in one go: WriteFunction(WriteIndex, ComponentType& Value) for the entity
		 *  GetEntityIndex(WriteIndex) returns, skipped when it returns INDEX_NONE. The value starts from the previous one
		 *  when bInitFromPrevious. The writer's data is looked up once for the batch. */
		template<bool bInitFromPrevious, typename EntityIndexFunctionType, typename WriteFunctionType>
		void WriteProducerComponents(const FComponentWriteContext& WriteContext, const int32 NumWrites, const EntityIndexFunctionType& GetEntityIndex,
			const WriteFunctionType& WriteFunction);

		//~ Reads. Producer thread.

		/** The entity's newest value, the open tick's writes included: valid while ValueBits holds it, or WrittenBy, the data of
		 *  the writer thread that wrote it in the open tick. With no tick open, the value as of the newest closed tick, of an
		 *  entity StoredBits holds. */
		const ComponentType& GetLatestValue(const int32 EntityIndex, const FWriterTickData* WrittenBy) const;

		/** Pages whose newest values hold a base: for tests */
		int32 NumLatestBases() const;

	private:
		/** The entities' life ticks, looked up a bucket at a time */
		using FLifeTicksCursor = FLifeTickArray::FLastBucketCursor;

		/** Per value page, its last snapshot and the counts of the rebuild rule */
		struct FProducerValuePage
		{
			/** The page as of the newest closed tick */
			FValuePageSnapshot LastSnapshot;

			/** The values carried, and the base's values superseded, tick after tick since the last base rebuild */
			int32 CarriedCopies = 0;

			/** The entities the last close carried: a carry counts toward the rebuild from an entity's second tick unwritten */
			uint64 LastCarried = 0;

			/** The page's base holds a value of an entity whose deleting tick retired, of a type that holds references or memory:
			 *  the next close rebuilds the base without it, rather than keep it alive while the page's other entities stay quiet */
			bool bDropsValues = false;
		};

		/** A page's overflow values of the open tick: the entities its reserved view has no slot for (a page's new entities, one
		 *  woken from the base), shared by its writers, made by the tick's first overflow write of the page. A page that held no
		 *  value (a spawn) writes every entity at its place in a base, which the close makes the page's. Another page points to
		 *  each value, its first writer's (see TWriterPageValues), from a block of pointers at the entities' ranks among the
		 *  overflow ones. Kept from tick to tick, emptied by the close. */
		struct alignas(PLATFORM_CACHE_LINE_SIZE) FPageOverflowValues
		{
			FPageOverflowValues() = default;

			/** Grown as a new, empty page's: nothing is copied */
			FPageOverflowValues(const FPageOverflowValues&)
			{
			}
			FPageOverflowValues& operator=(const FPageOverflowValues&) = delete;

			/** A spawned page's base, holding a reference, null before the page's first write */
			std::atomic<TValuePageData<ComponentType>*> SpawnedBase = nullptr;

			/** Per entity of PointerMask, at its rank in it: its value, null before its first write. Null before the page's first
			 *  write. */
			std::atomic<ComponentType**> ValuePointers = nullptr;

			/** The overflow entities, as the pointers' maker saw them: set once made, read by the close */
			uint64 PointerMask = 0;
		};

		/** What a logged close did with a page (see GetLogPageCloses) */
		enum class EPageCloseKind : uint8
		{
			/** Its values as they were, nothing carried */
			Kept,
			/** Its unwritten live values copied into the new tick values */
			Carried,
			/** Its base rebuilt from its newest values */
			Rebuilt,
			/** A page that held no value made its base of its writes (a spawn) */
			Spawned,
			/** Its base let go of: every value it held has a newer one, or is gone */
			Released,
		};

		/** A logged close's page: what it did, the values it carried, the base a rebuild would make, the copies counted since the
		 *  last rebuild */
		struct FPageCloseLog
		{
			EPageCloseKind CloseKind = EPageCloseKind::Kept;
			uint8 NumCarried = 0;
			uint8 NumKept = 0;
			int32 CarriedCopies = 0;
		};

		/** What a page's close does, decided from the state before it */
		struct FPageCloseDecision
		{
			/** The page held no value: its values, all in its writers' values of the page, make its base */
			bool bBuildBase = false;

			/** Every entity of the base the page holds has a newer value: the base let go of */
			bool bReleaseBase = false;

			/** The entities of the new values: written, and carried */
			uint64 ValuesMask = 0;

			/** The entities of the newest values the close copies into the new ones: live and not written */
			uint64 CarriedMask = 0;

			/** The entities of a rebuilt base: live, held and not written */
			uint64 KeptMask = 0;

			/** The carries counted toward the rebuild */
			uint64 CountedMask = 0;

			/** The copies counted toward the rebuild: the carries counted, and the base's values superseded by the new values */
			int32 CountedCopies = 0;

			bool bRebuildBase = false;

			/** The close values the new values take: none when the reserved view holds them */
			int32 CloseCount = 0;
		};

		/** The page a thread writes, looked up once for its writes in a row in it */
		struct FWritePageCursor
		{
			int32 PageIndex = INDEX_NONE;

			/** The page's reserved view (see ProducerPages). Null for a page past the covered ones: no value reached it yet, its
			 *  writes go to the writers' values. */
			const FValueOffsetView* ReservedView = nullptr;

			const std::atomic<uint64>* ValueWord = nullptr;

			/** The reserved view's entities and values, once a write takes the page (see TakeWritePage) */
			uint64 ReservedMask = 0;
			ComponentType* ViewValues = nullptr;
		};

		/** One write of the entity on its own: its page looked up, then the write */
		template<bool bInitFromPrevious>
		FORCEINLINE ComponentType& WriteSingleValue(const int32 EntityIndex, const FComponentWriteContext& WriteContext);

		/** The cursor takes a covered page, the reserved view not read yet: a look-ahead fetches it. Any thread. */
		FORCEINLINE bool FindCoveredPage(const int32 PageIndex, FWritePageCursor& PageCursor);

		/** The cursor's reserved view read, for the writes of the page */
		FORCEINLINE void TakeWritePage(FWritePageCursor& PageCursor) const;

		/** The cursor takes the entity's page, covered or not, and the thread's bits cover it. False when the index names no
		 *  entity, the write to drop. */
		FORCEINLINE bool FindWritePage(const int32 EntityIndex, FWriterTickData& WriterData, const FComponentWriteContext& WriteContext, FWritePageCursor& PageCursor);

		/** One write of the entity's newest value in the cursor's page: in place in the reserved view, else in the writer's values. Marked in
		 *  the writer's bits by the thread's first write of it in the tick, a repeated write finding the same value.
		 *  bPrefetchView: the thread's first write of the page prefetches its view for write; a scattered batch prefetches each
		 *  value instead. */
		template<bool bInitFromPrevious>
		FORCEINLINE ComponentType& WriteTickValue(const int32 EntityIndex, FWriterTickData& WriterData, const FWritePageCursor& PageCursor, const bool bPrefetchView);

		/** WriteTickValue of an entity with no slot in the reserved view: at its place in its page's spawned base, or a value of
		 *  the writer's found through the page's pointers (see FPageOverflowValues). Its first write in the tick: a modify starts
		 *  from the newest value, an overwrite of a value that needs construction from the default, and so does a first value (the
		 *  place may hold another value). Out of line, so the write loops keep their registers for the in-place writes. */
		template<bool bInitFromPrevious>
		FORCENOINLINE ComponentType& WriteOverflowValue(const int32 EntityIndex, FWriterTickData& WriterData, const FWritePageCursor& PageCursor, uint64& WrittenWord);

		/** The view's lines asked for ownership on a thread's first write of the page: it reuses a retired tick's memory, which
		 *  other cores may still hold (the consumers' workers read it), and short views are scattered, which the hardware
		 *  prefetcher does not follow. A long view its first lines only: written in order, the hardware prefetcher streams the
		 *  rest (the whole view measured slower). Scattered batches prefetch each value instead (see WriteProducerComponents). */
		static FORCENOINLINE void PrefetchReservedView(const FWritePageCursor& PageCursor);

		/** A modify's first write of the entity in the tick by this thread, starting from the newest closed tick's value: marked
		 *  in development builds, for CheckModifiedValues. A write found through a page's pointers needs none: any thread finds
		 *  the earlier passes' value there. */
		template<bool bInitFromPrevious>
		static FORCEINLINE void MarkModifiedValue(FWriterTickData& WriterData, const int32 EntityIndex);

#if DO_CHECK
		/** TakeSetWords of the writers' bits, reporting an entity a thread modified and another wrote in the closing tick: the
		 *  modify started from the values of the tick's earlier writes of its own thread only, or the newest closed tick's */
		void CheckModifiedValues(TConstArrayView<FWriterTickData*> TickWriters, TArray<FIndexedBitWord>& ClosingPages, int32& NumSharedPages);
#endif

		/** Of the page's entities given a first value in the closing tick (FirstValues), those it accepts: not an index naming
		 *  no entity anymore, nor an entity deleted by an earlier tick and about to go, whose value would never be read */
		uint64 AcceptFirstValues(const int32 PageIndex, const uint64 FirstValues, const FTickCloseContext& CloseContext, FLifeTicksCursor& LifeCursor) const;

		/** The pages cover NumPages, and so do the bits: a page past them took writes to the writers' values only */
		void CoverProducerPages(const int32 NumPages);

		/** Function(int32 PageIndex, uint64 WrittenMask, uint64 AddedMask) for the pages of a word of pages the close visits, in page
		 *  order: written, or holding values. Once the close's word tables are filled (see CloseTickValues). */
		template<typename FunctionType>
		FORCEINLINE void ForEachClosedPage(const int32 PageWord, const TConstArrayView<FIndexedBitWord> ClosingPages, const FunctionType& Function) const;

		/** What the page's close does, from the state before it */
		FORCEINLINE FPageCloseDecision DecidePageClose(const int32 PageIndex, const uint64 WrittenMask) const;

		/** A page the tick wrote, or holding values: its new snapshot, which the tick shares in TickPage. ClosePlaces: its close
		 *  values, when the decision takes some. The writers' values of the page are placed in them. */
		void CloseValuePage(const int32 PageIndex, const uint64 WrittenMask, const uint64 AddedMask, const FPageCloseDecision& PageDecision,
			ComponentType* ClosePlaces, FTickValuePage& TickPage);

		/** A page that held no value: its spawned base, or a base of the values' size made of the values its pointers find (see
		 *  FPageCloseDecision) */
		void BuildWrittenBase(const int32 PageIndex, const uint64 WrittenMask, FTickValuePage& TickPage);

		/** The page's overflow values for a write, covered first. Any writer thread. */
		FORCEINLINE FPageOverflowValues& FindOverflowPage(const int32 PageIndex);

		/** OverflowPages covers the page: to the end of its bucket, so pages written in order take the lock once per bucket */
		FORCENOINLINE FPageOverflowValues& CoverOverflowPage(const int32 PageIndex);

		/** The base of a page that held no value made, unless another thread made it first */
		FORCENOINLINE TValuePageData<ComponentType>* PublishSpawnedBase(FPageOverflowValues& OverflowPage);

		/** The page's pointer block made, zeroed, from the writer's memory, unless another thread made it first */
		FORCENOINLINE ComponentType** PublishValuePointers(FPageOverflowValues& OverflowPage, FWriterValues& WriterValues, const uint64 PointerMask);

		/** PointedMask's values, through the page's pointer block, copied to ToView */
		void CopyPointedValues(const int32 PageIndex, const FValuePageView& ToView, const uint64 PointedMask) const;

		/** The page's overflow values emptied: the close took them */
		void ResetOverflowPage(const int32 PageIndex);

		/** The close left no value (every entity's deleting tick retired, every page listed empty once): the component's
		 *  memory let go of, as a component never written. Producer thread, no writer. */
		void ReleaseEmptyState();

		/** The pages retiring deletions left with no value, emptied: at open or close, so a tick's writers see a page's views as
		 *  the open laid them out (see RemoveDeletedValues) */
		void EmptyPendingPages();

		/** A join close: every page holding a stored value marked, so the close lists it (see FProducerTickUpdates::bIsJoinTick) */
		void MarkStoredPages();

		/** The page's new base: KeptMask's values of its last snapshot. The base it replaces lives on in the older ticks listing it. */
		void RebuildPageBase(FProducerValuePage& ProducerPage, const uint64 KeptMask);

		/** A logged close's lines: per component and, at level 2, per page listed (see GetLogPageCloses) */
		void LogPageCloses(const FTickComponentState& TickState, const FTickCloseContext& CloseContext) const;

		/** Where a single write that must be dropped goes (an index naming no entity): the writer's value nobody reads (see
		 *  TWriterPageValues::TakeDroppedValue) */
		static FORCENOINLINE ComponentType& GetDiscardTarget(FWriterTickData& WriterData);

		/** The writer thread's data of the component, listed in the thread's written types on its first write of it in the tick */
		FWriterTickData& FindWriterData(const FComponentWriteContext& WriteContext);

		/** The tick's state of the component, made on its first use */
		FTickComponentState& GetTickState(FProducerTickUpdates& TickUpdates);

		/** Per value page up to the last one written: its snapshot and counts, and its reserved view (PageViews: the entities the
		 *  open tick reserves a slot for, written in place, LastSnapshot's tick values' or after a spawn its base's), apart from
		 *  the snapshots, so the views stay in the cache of shuffled writers, and the close's snapshot writes leave the lines the
		 *  writers' cores read alone. Its values: the open tick's write values, handed to the tick by its close. Marked: the pages
		 *  holding values, which every close visits and every open lays a view out for. Grown by the close only, while no writer
		 *  runs. */
		TValuePageArray<FProducerValuePage, ComponentType, EPageIndexing::Direct> ProducerPages;

		/** The pages marked in ProducerPages, as of the last close */
		int32 NumReservedPages = 0;

		/** What an entity with no value reads */
		const ComponentType DefaultValue{};

		/** The close's tables, kept for their capacity: per word of pages the pages written, its first page in ClosingPages and its
		 *  first close value; per page in ClosingPages, the entities given their first value */
		TArray<uint64> WordWrittenPages;
		TArray<int32> WordClosingPages;
		TArray<int32> WordCloseValues;
		TArray<uint64> ClosingAdded;

		/** Per page, its overflow values. Covered by the writes, emptied by the close. */
		FPow2ChunkedArray<FPageOverflowValues> OverflowPages;

		/** Serializes the growth of OverflowPages, read and written lock-free otherwise */
		UE::FMutex OverflowLock;

		/** A page's first overflow write of the open tick was published: the close keeps OverflowPages, else lets go of them
		 *  (they hold nothing between ticks) */
		std::atomic<bool> bWroteOverflow = false;

		/** A logged close's pages, by slot of its tick pages (LoggedPages the first): written by each page's close, on workers */
		TArray<FPageCloseLog> PageCloseLogs;
		const FTickValuePage* LoggedPages = nullptr;

		/** Pages retiring deletions left with no value, to empty at the next open or close */
		TArray<int32> PendingPages;

		/** A kept type's (CKeepsValueMemory) write values from the last tick retired, released, for the next open to lay its views
		 *  out in: an overwrite in place gets a value's memory back. Empty for any other type. */
		TValueDataArray<ComponentType> RecycledValues;
	};

	//~ TProducerBaseState

	template<typename EntityType>
	TProducerBaseState<EntityType>::TProducerBaseState(const int32 InByteSize)
		: ByteSize(InByteSize)
	{
	}

	template<typename EntityType>
	void TProducerBaseState<EntityType>::ForgetDeletedValues(const FPow2ChunkedArray<int32>& DeletedEntities)
	{
		FChunkedBitArray::FBatchedBitClearer ClearedValueBits(ValueBits);
		DeletedEntities.ForEachElement([&ClearedValueBits](const int32 EntityIndex)
		{
			ClearedValueBits.ClearWordBit(EntityIndex);
		});
	}

	template<typename EntityType>
	uint64 TProducerBaseState<EntityType>::GetAllocatedSize() const
	{
		return ValueBits.GetAllocatedSize() + StoredBits.GetAllocatedSize();
	}

	//~ TProducerComponentState: the tick steps

	template<typename EntityType, typename ComponentType>
	TProducerComponentState<EntityType, ComponentType>::TProducerComponentState()
		: Super(sizeof(ComponentType))
	{
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::OpenTickValues(FProducerTickUpdates& TickUpdates)
	{
		EmptyPendingPages();
		if (NumReservedPages == 0)
		{
			return;
		}
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::OpenTickValues);
		// A new array each tick: one kept from a retired tick for the next open measured no faster (the open trims it, the
		// writes fault the new one's pages in), and it is the tick's largest. But a kept type's (CKeepsValueMemory): its values
		// come back with their memory, released, so an overwrite in place reuses it (see RetireTickValues).
		const int32 NumReservedValues = ProducerPages.LayOutPageViews();
		TValueDataArray<ComponentType>& WriteValues = ProducerPages.GetPageValues();
		if constexpr (CKeepsValueMemory<ComponentType>)
		{
			if (RecycledValues.GetValueCapacity() > 0)
			{
				WriteValues = MoveTemp(RecycledValues);
			}
		}
		WriteValues.ResetArrayValues(false /*bTrimSlack*/);
		WriteValues.ReserveArrayValues(NumReservedValues);
		WriteValues.TakeValueRange(NumReservedValues);
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::CloseTickValues(FProducerTickUpdates& TickUpdates, const TConstArrayView<FWriterTickData*> TickWriters,
		const FTickCloseContext& CloseContext, TArray<FIndexedBitWord>& ClosingPages)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::CloseTickValues);
		// Producer thread, the writers done. A word of entity bits is a value page.
		EmptyPendingPages();
		int32 NumSharedPages = 0;
#if DO_CHECK
		CheckModifiedValues(TickWriters, ClosingPages, NumSharedPages);
#else
		TArray<FWriterPageMask*, TInlineAllocator<16>> WrittenBits;
		for (FWriterTickData* const TickWriter : TickWriters)
		{
			WrittenBits.Add(&TickWriter->WrittenBits);
		}
		FWriterPageMask::TakeSetWords(WrittenBits, ClosingPages, &NumSharedPages);
#endif
		if (CloseContext.bListsAllPages)
		{
			MarkStoredPages();
		}
		if (ClosingPages.IsEmpty() && NumReservedPages == 0)
		{
			return;
		}
		FTickComponentState& TickState = GetTickState(TickUpdates);
		if (!ClosingPages.IsEmpty() && ClosingPages.Last().WordIndex >= ProducerPages.PageEntries.Num())
		{
			CoverProducerPages(ClosingPages.Last().WordIndex + 1);
		}

		// Per page written: the entities given a first value join ValueBits, and StoredBits as the tick holds their value, a write
		// the page does not accept dropped. And per word of pages: the pages written (a write left), the first of them in
		// ClosingPages, and the close values of the pages that wrote an overflow entity: only those take some. The values to copy
		// decide whether the close goes to workers: the reserved values but those written in place (the carries, at most), and
		// those of the writers' values.
		const int32 NumPageWords = ProducerPages.NumCoveredWords();
		WordWrittenPages.Reset();
		WordWrittenPages.SetNumZeroed(NumPageWords);
		WordClosingPages.SetNumUninitialized(NumPageWords, EAllowShrinking::No);
		WordCloseValues.Reset();
		WordCloseValues.SetNumZeroed(NumPageWords);
		ClosingAdded.SetNumUninitialized(ClosingPages.Num(), EAllowShrinking::No);
		FLifeTicksCursor LifeCursor(CloseContext.LifeTicks);
		int32 NumClosedPages = NumReservedPages;
		int64 NumCopiedValues = ProducerPages.GetPageValues().NumTakenValues();
		int32 NextWord = 0;
		for (int32 ClosingIndex = 0; ClosingIndex < ClosingPages.Num(); ++ClosingIndex)
		{
			const int32 PageIndex = ClosingPages[ClosingIndex].WordIndex;
			const int32 PageWord = PageIndex >> WordShift;
			for (; NextWord <= PageWord; ++NextWord)
			{
				WordClosingPages[NextWord] = ClosingIndex;
			}
			uint64& WrittenMask = ClosingPages[ClosingIndex].WordBits;
			uint64 Accepted = 0;
			if (const uint64 FirstValues = WrittenMask & ~ValueBits.GetWordBits(PageIndex))
			{
				Accepted = AcceptFirstValues(PageIndex, FirstValues, CloseContext, LifeCursor);
				WrittenMask &= ~(FirstValues & ~Accepted);
				if (Accepted)
				{
					ValueBits.SetWordBits(PageIndex, Accepted);
					StoredBits.SetWordBits(PageIndex, Accepted);
					TickState.NumAddedValues += static_cast<int32>(FMath::CountBits64(Accepted));
				}
			}
			ClosingAdded[ClosingIndex] = Accepted;
			if (WrittenMask == 0)
			{
				// Its every write dropped
				ResetOverflowPage(PageIndex);
				continue;
			}
			const uint64 PageBit = 1ull << (PageIndex & (WordBits - 1));
			const uint64 ReservedMask = ProducerPages.PageViews[PageIndex].ViewMask;
			WordWrittenPages[PageWord] |= PageBit;
			NumClosedPages += (ProducerPages.GetWordPages(PageWord) & PageBit) ? 0 : 1;
			if (WrittenMask & ~ReservedMask)
			{
				const FPageCloseDecision PageDecision = DecidePageClose(PageIndex, WrittenMask);
				WordCloseValues[PageWord] += PageDecision.CloseCount;
				NumCopiedValues += static_cast<int64>(FMath::CountBits64(WrittenMask & ~ReservedMask));
			}
			NumCopiedValues -= static_cast<int64>(FMath::CountBits64(WrittenMask & ReservedMask));
		}
		for (; NextWord < NumPageWords; ++NextWord)
		{
			WordClosingPages[NextWord] = ClosingPages.Num();
		}
		if (CloseContext.bListsAllPages)
		{
			// The tick's deletions are forgotten after the close: their entities are live as of the join tick
			TickState.JoinValueBits = MakeUnique<FChunkedBitArray>();
			TickState.JoinValueBits->CopyFrom(ValueBits);
		}

		// The pages listed, and the close values of each word placed, in page order
		TValuePageArray<FTickValuePage, ComponentType>& TickPages = TickState.TickPages;
		TickPages.CoverListedPages(ProducerPages.PageEntries.Num());
		int32 NumCloseValues = 0;
		for (int32 PageWord = 0; PageWord < NumPageWords; ++PageWord)
		{
			TickPages.SetWordPages(PageWord, WordWrittenPages[PageWord] | ProducerPages.GetWordPages(PageWord));
			const int32 NumWordValues = WordCloseValues[PageWord];
			WordCloseValues[PageWord] = NumCloseValues;
			NumCloseValues += NumWordValues;
		}
		TickPages.CountListedPages();
		PageCloseLogs.Reset();
		if (CloseContext.LogPageCloses > 0)
		{
			PageCloseLogs.SetNumZeroed(TickPages.PageEntries.Num());
			LoggedPages = TickPages.PageEntries.GetData();
		}
		TickState.CloseData.ReserveArrayValues(NumCloseValues);
		ComponentType* const CloseData = NumCloseValues ? TickState.CloseData.TakeValueRange(NumCloseValues) : nullptr;

		// A word of pages at a time, each writing its own tick pages and close views. On workers once it pays: enough values
		// move, or enough pages hold several writers' marks, whose lines other cores have (shuffled writers).
		const bool bParallelClose = NumClosedPages >= WordBits && FTaskGraphInterface::IsRunning() && FApp::ShouldUseThreadingForPerformance()
			&& (static_cast<uint64>(FMath::Max<int64>(NumCopiedValues, 0)) * sizeof(ComponentType) >= ParallelCloseBytes || NumSharedPages >= ParallelSharedPages);
		std::atomic<int32> NumWrittenValues{0};
		std::atomic<int32> NumNextPages{0};
		const auto CloseWordPages = [this, &TickPages, &ClosingPages, CloseData, &NumWrittenValues, &NumNextPages](const int32 PageWord)
		{
			ComponentType* ClosePlaces = CloseData + WordCloseValues[PageWord];
			FTickValuePage* TickPage = TickPages.FindFirstWordPage(PageWord);
			uint64 NextPages = 0;
			int32 NumWordWritten = 0;
			ForEachClosedPage(PageWord, ClosingPages, [this, &ClosePlaces, &TickPage, &NextPages, &NumWordWritten](const int32 PageIndex,
				const uint64 WrittenMask, const uint64 AddedMask)
			{
				const FPageCloseDecision PageDecision = DecidePageClose(PageIndex, WrittenMask);
				CloseValuePage(PageIndex, WrittenMask, AddedMask, PageDecision, ClosePlaces, *TickPage++);
				if (WrittenMask)
				{
					ResetOverflowPage(PageIndex);
				}
				ClosePlaces += PageDecision.CloseCount;
				NextPages |= ProducerPages.PageViews[PageIndex].ViewMask ? 1ull << (PageIndex & (WordBits - 1)) : 0;
				NumWordWritten += static_cast<int32>(FMath::CountBits64(WrittenMask));
			});
			ProducerPages.SetWordPages(PageWord, NextPages);
			NumWrittenValues.fetch_add(NumWordWritten, std::memory_order_relaxed);
			NumNextPages.fetch_add(static_cast<int32>(FMath::CountBits64(NextPages)), std::memory_order_relaxed);
		};
		if (bParallelClose)
		{
			ParallelFor(NumPageWords, CloseWordPages);
		}
		else
		{
			for (int32 PageWord = 0; PageWord < NumPageWords; ++PageWord)
			{
				CloseWordPages(PageWord);
			}
		}
		TickState.NumValues += NumWrittenValues.load(std::memory_order_relaxed);
		NumReservedPages = NumNextPages.load(std::memory_order_relaxed);
		if (CloseContext.LogPageCloses > 0)
		{
			LogPageCloses(TickState, CloseContext);
		}

		// The writers' values placed with their pages
		for (FWriterTickData* const TickWriter : TickWriters)
		{
			static_cast<FWriterValues&>(*TickWriter->WriterValues).ResetPageValues();
		}

		// The write values to the tick, its snapshots pointing into them: they retire with it
		if (ProducerPages.GetPageValues().GetValueCapacity() > 0)
		{
			TickState.TickPages.GetPageValues() = MoveTemp(ProducerPages.GetPageValues());
			ProducerPages.GetPageValues().ResetArrayValues(false /*bTrimSlack*/);
		}
		if (NumReservedPages == 0 && PendingPages.IsEmpty() && !this->HasStoredValues())
		{
			ReleaseEmptyState();
		}
		else if (!bWroteOverflow.exchange(false, std::memory_order_relaxed) && OverflowPages.Num() > 0)
		{
			OverflowPages.Reset();
		}
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::ReleaseEmptyState()
	{
		// The pages hold no snapshot anymore (each base is the ticks' listing it), the overflow pages no published base
		ProducerPages.EmptyArrayPages();
		RecycledValues.EmptyArrayValues();
		ValueBits.EmptyAllBits();
		StoredBits.EmptyAllBits();
		WordWrittenPages.Empty();
		WordClosingPages.Empty();
		WordCloseValues.Empty();
		ClosingAdded.Empty();
		OverflowPages.Reset();
		bWroteOverflow.store(false, std::memory_order_relaxed);
		PageCloseLogs.Empty();
		PendingPages.Empty();
	}

	template<typename EntityType, typename ComponentType>
	bool TProducerComponentState<EntityType, ComponentType>::HasReservedPages() const
	{
		return NumReservedPages > 0;
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::RetireTickValues(FTickBaseState& RetiredState)
	{
		// No snapshot points into the tick's values anymore: every page holding values was listed by a later tick. Its write
		// values let go of now rather than kept by the pooled tick: one array per pooled tick would hold the world's values
		// several times over.
		TValueDataArray<ComponentType>& RetiredValues = static_cast<FTickComponentState&>(RetiredState).TickPages.GetPageValues();
		if constexpr (CKeepsValueMemory<ComponentType>)
		{
			// A kept type's come back for the next open instead: released (CReleasesKeptValues), their memory kept but far beyond
			// this tick's use. One array: a second tick retiring before that open lets go of its values. Not once the state is empty
			// (ReleaseEmptyState): no open would take them back.
			if (RecycledValues.GetValueCapacity() == 0 && HasReservedPages())
			{
				RetiredValues.ResetArrayValues(true /*bTrimSlack*/);
				RecycledValues = MoveTemp(RetiredValues);
				return;
			}
		}
		RetiredValues.EmptyArrayValues();
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::RemoveDeletedValues(const FPow2ChunkedArray<int32>& DeletedEntities)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::RemoveDeletedValues);
		// Producer thread, between the ticks. The entities hold no value anymore. A page with no newest value left is queued; it lets
		// go of its values once none of its entities holds a stored value either (EmptyPendingPages): checked as the page
		// changes from one entity to the next. The next close visits it: the tick lists it once more, empty, so no consumer's
		// page outlives the tick it points into, and keeps its base until it retires, after the ticks listing it.
		const int32 NumStoredEntities = StoredBits.Num();
		FChunkedBitArray::FBatchedBitClearer ClearedStoredBits(StoredBits);
		int32 CheckedPage = INDEX_NONE;
		DeletedEntities.ForEachElement([this, &ClearedStoredBits, NumStoredEntities, &CheckedPage](const int32 EntityIndex)
		{
			if (EntityIndex >= NumStoredEntities)
			{
				return;
			}
			ClearedStoredBits.ClearWordBit(EntityIndex);
			const int32 PageIndex = EntityIndex >> ValuePageShift;
			if (PageIndex != CheckedPage && PageIndex < ProducerPages.PageEntries.Num())
			{
				CheckedPage = PageIndex;
				if (ValueBits.GetWordBits(PageIndex) == 0 || !std::is_trivially_destructible_v<ComponentType>)
				{
					PendingPages.Add(PageIndex);
				}
			}
		});
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::MarkStoredPages()
	{
		// A page only in its base (no reserved view) is listed by no other close: here, with its snapshot as is. The close marks
		// the pages afresh as it ends.
		for (int32 PageIndex = 0; PageIndex < ProducerPages.PageEntries.Num(); ++PageIndex)
		{
			const uint64 PageBit = 1ull << (PageIndex & (WordBits - 1));
			if (StoredBits.GetWordBits(PageIndex) != 0 && !(ProducerPages.GetWordPages(PageIndex >> WordShift) & PageBit))
			{
				ProducerPages.MarkListedPage(PageIndex);
				++NumReservedPages;
			}
		}
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::EmptyPendingPages()
	{
		for (const int32 PageIndex : PendingPages)
		{
			FProducerValuePage& ProducerPage = ProducerPages.PageEntries[PageIndex];
			const uint64 PageBit = 1ull << (PageIndex & (WordBits - 1));

			// A page keeping values rebuilds its base without the retired ones, when they hold references or memory: the next close
			// visits it. Its values are a live entity's newest, and a deleted entity's until its deletion retires (StoredBits): a consumer
			// still to take that deletion in shows the value from the ticks after it, so the page lets go only once no entity holds one.
			if (StoredBits.GetWordBits(PageIndex) != 0)
			{
				if constexpr (!std::is_trivially_destructible_v<ComponentType>)
				{
					ProducerPage.bDropsValues = true;
					NumReservedPages += (ProducerPages.GetWordPages(PageIndex >> WordShift) & PageBit) ? 0 : 1;
					ProducerPages.MarkListedPage(PageIndex);
				}
				continue;
			}
			ProducerPage.LastSnapshot.BaseView = FValuePageView();
			ProducerPage.LastSnapshot.TickValues = FValuePageView();
			ProducerPage.CarriedCopies = 0;
			ProducerPage.LastCarried = 0;
			ProducerPages.PageViews[PageIndex].ViewMask = 0;
			NumReservedPages += (ProducerPages.GetWordPages(PageIndex >> WordShift) & PageBit) ? 0 : 1;
			ProducerPages.MarkListedPage(PageIndex);
		}
		PendingPages.Reset();
	}

	template<typename EntityType, typename ComponentType>
	TUniquePtr<TConsumerBaseState<EntityType>> TProducerComponentState<EntityType, ComponentType>::MakeConsumerState(const FRetainedTickRing& RetainedTicks) const
	{
		return MakeUnique<TConsumerComponentState<EntityType, ComponentType>>(RetainedTicks);
	}

	template<typename EntityType, typename ComponentType>
	const TCHAR* TProducerComponentState<EntityType, ComponentType>::GetDebugName() const
	{
		return Private::GetDebugName<ComponentType>();
	}

	template<typename EntityType, typename ComponentType>
	int64 TProducerComponentState<EntityType, ComponentType>::GetMemorySize() const
	{
		int64 BaseBytes = 0;
		for (const FProducerValuePage& ProducerPage : ProducerPages.PageEntries)
		{
			if (const TValuePageData<ComponentType>* const PageBase = ProducerPage.LastSnapshot.PageBase.GetReference())
			{
				BaseBytes += static_cast<int64>(sizeof(*PageBase) + PageBase->BaseValues.GetAllocatedSize());
			}
		}
		return BaseBytes;
	}

	template<typename EntityType, typename ComponentType>
	uint64 TProducerComponentState<EntityType, ComponentType>::GetAllocatedSize() const
	{
		return sizeof(*this) + Super::GetAllocatedSize() + ProducerPages.GetAllocatedSize()
			+ WordWrittenPages.GetAllocatedSize() + WordClosingPages.GetAllocatedSize() + WordCloseValues.GetAllocatedSize()
			+ ClosingAdded.GetAllocatedSize() + OverflowPages.GetAllocatedSize()
			+ PendingPages.GetAllocatedSize() + RecycledValues.GetAllocatedSize();
	}

	template<typename EntityType, typename ComponentType>
	int32 TProducerComponentState<EntityType, ComponentType>::NumLatestBases() const
	{
		int32 NumBases = 0;
		for (const FProducerValuePage& ProducerPage : ProducerPages.PageEntries)
		{
			NumBases += ProducerPage.LastSnapshot.PageBase ? 1 : 0;
		}
		return NumBases;
	}

	template<typename EntityType, typename ComponentType>
	typename TProducerComponentState<EntityType, ComponentType>::FTickComponentState& TProducerComponentState<EntityType, ComponentType>::GetTickState(
		FProducerTickUpdates& TickUpdates)
	{
		if (TickUpdates.TickComponents.Num() <= static_cast<int32>(TypeId))
		{
			TickUpdates.TickComponents.SetNum(static_cast<int32>(TypeId) + 1);
		}
		TUniquePtr<FTickBaseState>& TickState = TickUpdates.TickComponents[TypeId];
		if (!TickState)
		{
			TickState = MakeUnique<FTickComponentState>();
		}
		return static_cast<FTickComponentState&>(*TickState);
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::CoverProducerPages(const int32 NumPages)
	{
		ProducerPages.CoverListedPages(NumPages);
		ValueBits.PadToNum(NumPages << ValuePageShift);
		StoredBits.PadToNum(NumPages << ValuePageShift);
	}

	template<typename EntityType, typename ComponentType>
	template<typename FunctionType>
	FORCEINLINE void TProducerComponentState<EntityType, ComponentType>::ForEachClosedPage(const int32 PageWord, const TConstArrayView<FIndexedBitWord> ClosingPages,
		const FunctionType& Function) const
	{
		const uint64 WrittenPages = WordWrittenPages[PageWord];
		int32 ClosingIndex = WordClosingPages[PageWord];
		for (uint64 Pages = WrittenPages | ProducerPages.GetWordPages(PageWord); Pages; Pages &= Pages - 1)
		{
			const int32 LocalPage = static_cast<int32>(FMath::CountTrailingZeros64(Pages));
			const int32 PageIndex = (PageWord << WordShift) + LocalPage;
			uint64 WrittenMask = 0;
			uint64 AddedMask = 0;
			if (WrittenPages & (1ull << LocalPage))
			{
				// The page's entry: past those whose every write was dropped
				while (ClosingPages[ClosingIndex].WordIndex != PageIndex)
				{
					++ClosingIndex;
				}
				WrittenMask = ClosingPages[ClosingIndex].WordBits;
				AddedMask = ClosingAdded[ClosingIndex];
			}
			Function(PageIndex, WrittenMask, AddedMask);
		}
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE typename TProducerComponentState<EntityType, ComponentType>::FPageCloseDecision TProducerComponentState<EntityType, ComponentType>::DecidePageClose(
		const int32 PageIndex, const uint64 WrittenMask) const
	{
		// The newest values' live entities not written now are carried into the new values, a copy each, until the copies
		// carried since the last rebuild reach the size of the base a rebuild would make: then it is made, with them. A page
		// that wrote nothing carries all its values, or folds them into its base. An entity paused for one tick (written the
		// tick before) doesn't count while the page writes more than it carries: rotating or every-other-tick writes would
		// rebuild every tick, dropping the paused entities from the next tick's slots, then write them apart when they come back. A
		// page gone mostly quiet (after a spawn) counts at once: one rebuild.
		const FProducerValuePage& ProducerPage = ProducerPages.PageEntries[PageIndex];
		const FValuePageSnapshot& Last = ProducerPage.LastSnapshot;
		const uint64 ReservedMask = ProducerPages.PageViews[PageIndex].ViewMask;
		FPageCloseDecision PageDecision;
		if (WrittenMask && ReservedMask == 0 && Last.BaseView.ViewMask == 0)
		{
			PageDecision.bBuildBase = true;
			return PageDecision;
		}
		const uint64 LiveMask = StoredBits.GetWordBits(PageIndex);
		PageDecision.CarriedMask = Last.TickValues.ViewMask & LiveMask & ~WrittenMask;
		PageDecision.KeptMask = Last.GetHeldMask() & LiveMask & ~WrittenMask;
		PageDecision.CountedMask = FMath::CountBits64(PageDecision.CarriedMask) > FMath::CountBits64(WrittenMask) ? PageDecision.CarriedMask
			: PageDecision.CarriedMask & ProducerPage.LastCarried;

		// A base value superseded by a newer one counts too, its memory held for nothing: the base a spawn left keeps the
		// entities written every tick since. From an entity's second tick written in a row (the last tick's values but those
		// it carried), as the pause rule: rotating writes would rebuild every tick.
		const uint64 SupersededMask = Last.BaseView.ViewMask & LiveMask & WrittenMask & Last.TickValues.ViewMask & ~ProducerPage.LastCarried;
		PageDecision.CountedCopies = static_cast<int32>(FMath::CountBits64(PageDecision.CountedMask) + FMath::CountBits64(SupersededMask));
		PageDecision.bRebuildBase = ProducerPage.bDropsValues || (PageDecision.CountedCopies > 0
			&& ProducerPage.CarriedCopies + PageDecision.CountedCopies >= static_cast<int32>(FMath::CountBits64(PageDecision.KeptMask)));
		PageDecision.ValuesMask = PageDecision.bRebuildBase ? WrittenMask : WrittenMask | PageDecision.CarriedMask;
		PageDecision.bReleaseBase = !PageDecision.bRebuildBase && Last.PageBase && (Last.BaseView.ViewMask & LiveMask & ~PageDecision.ValuesMask) == 0;
		if (PageDecision.ValuesMask & ~ReservedMask)
		{
			PageDecision.CloseCount = static_cast<int32>(FMath::CountBits64(PageDecision.ValuesMask));
		}
		return PageDecision;
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::CloseValuePage(const int32 PageIndex, const uint64 WrittenMask, const uint64 AddedMask,
		const FPageCloseDecision& PageDecision, ComponentType* const ClosePlaces, FTickValuePage& TickPage)
	{
		TickPage.WrittenMask = WrittenMask;
		TickPage.AddedMask = AddedMask;
		if (PageDecision.bBuildBase)
		{
			BuildWrittenBase(PageIndex, WrittenMask, TickPage);
			return;
		}
		FValueOffsetView& ReservedView = ProducerPages.PageViews[PageIndex];
		const FValuePageView Reserved = ProducerPages.GetValueView(ReservedView);
		FProducerValuePage& ProducerPage = ProducerPages.PageEntries[PageIndex];
		FValuePageSnapshot& Last = ProducerPage.LastSnapshot;
		const uint64 ValuesMask = PageDecision.ValuesMask;
		ProducerPage.CarriedCopies = PageDecision.bRebuildBase ? 0 : ProducerPage.CarriedCopies + PageDecision.CountedCopies;
		ProducerPage.bDropsValues = false;
		ProducerPage.LastCarried = PageDecision.bRebuildBase ? 0 : PageDecision.CarriedMask;

		// The new values: the reserved view as is when it holds the same entities; when it holds them all, the written ones
		// moved down in it to their new slots (in entity order a value only moves down); else the close view, the writers'
		// values placed in it. The carried values copied in.
		FValuePageView NewValues;
		if (ValuesMask == Reserved.ViewMask)
		{
			NewValues = Reserved;
		}
		else if (PageDecision.CloseCount == 0)
		{
			NewValues = FValuePageView{ValuesMask ? Reserved.ViewValues : nullptr, ValuesMask};
			int32 Slot = 0;
			for (uint64 Bits = ValuesMask; Bits; Bits &= Bits - 1, ++Slot)
			{
				const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
				const int32 FromSlot = GetMaskRank(Reserved.ViewMask, LocalEntity);
				if ((WrittenMask & (1ull << LocalEntity)) && FromSlot != Slot)
				{
					Reserved.ViewValues[Slot] = Reserved.ViewValues[FromSlot];
				}
			}
		}
		else
		{
			NewValues = FValuePageView{ClosePlaces, ValuesMask};
			CopyViewValues(Reserved, NewValues, WrittenMask & Reserved.ViewMask);
			if (const uint64 OverflowMask = WrittenMask & ~Reserved.ViewMask)
			{
				CopyPointedValues(PageIndex, NewValues, OverflowMask);
			}
		}
		CopyViewValues(Last.TickValues, NewValues, ValuesMask & ~WrittenMask);

		if (PageDecision.bRebuildBase)
		{
			RebuildPageBase(ProducerPage, PageDecision.KeptMask);
		}
		else if (PageDecision.bReleaseBase)
		{
			// A page left with no value (see RemoveDeletedValues), or whose values all have a newer value: the older ticks
			// listing the base keep it
			Last.PageBase = nullptr;
			Last.BaseView = FValuePageView();
		}
		Last.TickValues = NewValues;
		if (ReservedView.ViewMask != ValuesMask)
		{
			ReservedView.ViewMask = ValuesMask;
		}
		if (!PageCloseLogs.IsEmpty())
		{
			FPageCloseLog& CloseLog = PageCloseLogs[static_cast<int32>(&TickPage - LoggedPages)];
			const int32 NumCarried = PageDecision.bRebuildBase ? 0 : static_cast<int32>(FMath::CountBits64(PageDecision.CarriedMask));
			CloseLog.CloseKind = PageDecision.bRebuildBase ? EPageCloseKind::Rebuilt : PageDecision.bReleaseBase ? EPageCloseKind::Released
				: NumCarried ? EPageCloseKind::Carried : EPageCloseKind::Kept;
			CloseLog.NumCarried = static_cast<uint8>(NumCarried);
			CloseLog.NumKept = static_cast<uint8>(FMath::CountBits64(PageDecision.KeptMask));
			CloseLog.CarriedCopies = ProducerPage.CarriedCopies;
		}

		TickPage.TickSnapshot = Last;
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::BuildWrittenBase(const int32 PageIndex, const uint64 WrittenMask, FTickValuePage& TickPage)
	{
		// The page's base, its next tick writing the entities in place: its spawned base, the values moved to their ranks and its
		// places shrunk to them (a page filled in order from its first entity: neither); else (a page that held values at the
		// open) a base of the values' size of the values its pointers find. A page left with no value (see RemoveDeletedValues)
		// kept its base until this tick, the last to list it, retires.
		FPageOverflowValues& OverflowPage = OverflowPages[static_cast<uint32>(PageIndex)];
		const int32 NumValues = static_cast<int32>(FMath::CountBits64(WrittenMask));
		TRefCountPtr<TValuePageData<ComponentType>> NewBase;
		if (TValuePageData<ComponentType>* const SpawnedBase = OverflowPage.SpawnedBase.load(std::memory_order_relaxed))
		{
			NewBase = SpawnedBase;
			TArray<ComponentType>& BaseValues = NewBase->BaseValues;
			int32 Rank = 0;
			for (uint64 Bits = (WrittenMask & (WrittenMask + 1)) ? WrittenMask : 0; Bits; Bits &= Bits - 1, ++Rank)
			{
				const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
				if (Rank != LocalEntity)
				{
					BaseValues[Rank] = MoveTemp(BaseValues[LocalEntity]);
				}
			}
			if (NumValues < ValuePageSize)
			{
				BaseValues.SetNum(NumValues, EAllowShrinking::No);
				BaseValues.Shrink();
			}
		}
		else
		{
			NewBase = new TValuePageData<ComponentType>(NumValues);
			const uint64 PointedMask = OverflowPage.ValuePointers.load(std::memory_order_relaxed) ? WrittenMask & OverflowPage.PointerMask : 0;
			CopyPointedValues(PageIndex, FValuePageView{NewBase->BaseValues.GetData(), WrittenMask}, PointedMask);
		}
		const FValuePageView BaseView{NewBase->BaseValues.GetData(), WrittenMask};
		FProducerValuePage& ProducerPage = ProducerPages.PageEntries[PageIndex];
		FValuePageSnapshot& Last = ProducerPage.LastSnapshot;
		Last.PageBase = MoveTemp(NewBase);
		Last.BaseView = BaseView;
		Last.TickValues = FValuePageView();
		ProducerPage.CarriedCopies = 0;
		ProducerPage.LastCarried = 0;
		FValueOffsetView& ReservedView = ProducerPages.PageViews[PageIndex];
		if (ReservedView.ViewMask != WrittenMask)
		{
			ReservedView.ViewMask = WrittenMask;
		}
		TickPage.TickSnapshot = Last;
		if (!PageCloseLogs.IsEmpty())
		{
			PageCloseLogs[static_cast<int32>(&TickPage - LoggedPages)].CloseKind = EPageCloseKind::Spawned;
		}
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::LogPageCloses(const FTickComponentState& TickState, const FTickCloseContext& CloseContext) const
	{
		static const TCHAR* const KindNames[] = {TEXT("kept"), TEXT("carried"), TEXT("rebuilt"), TEXT("spawned"), TEXT("released")};
		int32 NumWrittenPages = 0;
		int32 NumWritten = 0;
		int32 NumCarried = 0;
		int32 NumKinds[UE_ARRAY_COUNT(KindNames)] = {};
		int32 WrittenPerPage[5] = {};
		const TArray<FTickValuePage>& TickPages = TickState.TickPages.PageEntries;
		for (int32 Slot = 0; Slot < TickPages.Num(); ++Slot)
		{
			const FTickValuePage& TickPage = TickPages[Slot];
			const FPageCloseLog& CloseLog = PageCloseLogs[Slot];
			const int32 PageWritten = static_cast<int32>(FMath::CountBits64(TickPage.WrittenMask));
			NumWrittenPages += PageWritten ? 1 : 0;
			NumWritten += PageWritten;
			NumCarried += CloseLog.NumCarried;
			++NumKinds[static_cast<int32>(CloseLog.CloseKind)];
			if (PageWritten)
			{
				++WrittenPerPage[PageWritten == 1 ? 0 : PageWritten < 8 ? 1 : PageWritten < 32 ? 2 : PageWritten < 64 ? 3 : 4];
			}
			if (CloseContext.LogPageCloses >= 2)
			{
				const int32 Partition = CloseContext.FindPartition ? CloseContext.FindPartition(TickPage.PageIndex << ValuePageShift) : INDEX_NONE;
				UE_LOGF(LogStateStream, Log, "[%ls][Tick=%u][Page=%d][Source=%d][%ls]-Written=%d Added=%d TickValues=%d Base=%d | %ls Carried=%d CarriedCopies=%d/%d",
					GetDebugName(), CloseContext.TickIndex, TickPage.PageIndex, Partition == INDEX_NONE ? -1 : GetPartitionSourceType(Partition),
					Partition == INDEX_NONE ? TEXT("?") : (Partition & 1) ? TEXT("Dynamic") : TEXT("Static"), PageWritten,
					static_cast<int32>(FMath::CountBits64(TickPage.AddedMask)), static_cast<int32>(FMath::CountBits64(TickPage.TickSnapshot.TickValues.ViewMask)),
					static_cast<int32>(FMath::CountBits64(TickPage.TickSnapshot.BaseView.ViewMask)), KindNames[static_cast<int32>(CloseLog.CloseKind)],
					CloseLog.NumCarried, CloseLog.CarriedCopies, CloseLog.NumKept);
			}
		}
		UE_LOGF(LogStateStream, Log, "[%ls][Tick=%u]-Pages=%d Written pages=%d Entities written=%d | Written per page 1=%d 2-7=%d 8-31=%d 32-63=%d 64=%d | Kept=%d Carried=%d (%d values) Rebuilt=%d Spawned=%d Released=%d",
			GetDebugName(), CloseContext.TickIndex, TickPages.Num(), NumWrittenPages, NumWritten, WrittenPerPage[0], WrittenPerPage[1], WrittenPerPage[2],
			WrittenPerPage[3], WrittenPerPage[4], NumKinds[0], NumKinds[1], NumCarried, NumKinds[2], NumKinds[3], NumKinds[4]);
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::RebuildPageBase(FProducerValuePage& ProducerPage, const uint64 KeptMask)
	{
		FValuePageSnapshot& Last = ProducerPage.LastSnapshot;
		TRefCountPtr<TValuePageData<ComponentType>> NewBase = KeptMask ? new TValuePageData<ComponentType>(static_cast<int32>(FMath::CountBits64(KeptMask))) : nullptr;
		const FValuePageView NewView{KeptMask ? NewBase->BaseValues.GetData() : nullptr, KeptMask};
		CopyViewValues(Last.TickValues, NewView, KeptMask & Last.TickValues.ViewMask);
		CopyViewValues(Last.BaseView, NewView, KeptMask & ~Last.TickValues.ViewMask);
		Last.PageBase = MoveTemp(NewBase);
		Last.BaseView = NewView;
	}

	//~ TProducerComponentState: writes

	template<typename EntityType, typename ComponentType>
	FORCEINLINE typename TProducerComponentState<EntityType, ComponentType>::FPageOverflowValues& TProducerComponentState<EntityType, ComponentType>::FindOverflowPage(
		const int32 PageIndex)
	{
		FPageOverflowValues* const OverflowPage = OverflowPages.GetPtr(static_cast<uint32>(PageIndex));
		return OverflowPage ? *OverflowPage : CoverOverflowPage(PageIndex);
	}

	template<typename EntityType, typename ComponentType>
	typename TProducerComponentState<EntityType, ComponentType>::FPageOverflowValues& TProducerComponentState<EntityType, ComponentType>::CoverOverflowPage(const int32 PageIndex)
	{
		UE::TUniqueLock Lock(OverflowLock);
		const uint32 BucketIndex = OverflowPages.GetBucketIndex(static_cast<uint32>(PageIndex));
		OverflowPages.GrowToNumConstructed(OverflowPages.GetBucketStart(BucketIndex) + OverflowPages.GetBucketSize(BucketIndex), FPageOverflowValues());
		return OverflowPages[static_cast<uint32>(PageIndex)];
	}

	template<typename EntityType, typename ComponentType>
	TValuePageData<ComponentType>* TProducerComponentState<EntityType, ComponentType>::PublishSpawnedBase(FPageOverflowValues& OverflowPage)
	{
		// The page's reference, released by ResetOverflowPage; a base another thread published first let go
		TValuePageData<ComponentType>* const SpawnedBase = new TValuePageData<ComponentType>(ValuePageSize);
		TValuePageData<ComponentType>* Published = nullptr;
		if (OverflowPage.SpawnedBase.compare_exchange_strong(Published, SpawnedBase, std::memory_order_acq_rel))
		{
			SpawnedBase->AddRef();
			bWroteOverflow.store(true, std::memory_order_relaxed);
			return SpawnedBase;
		}
		delete SpawnedBase;
		return Published;
	}

	template<typename EntityType, typename ComponentType>
	ComponentType** TProducerComponentState<EntityType, ComponentType>::PublishValuePointers(FPageOverflowValues& OverflowPage, FWriterValues& WriterValues, const uint64 PointerMask)
	{
		// A block another thread published first: this one stays unused in the writer's chunk until the close
		const int32 NumPointers = static_cast<int32>(FMath::CountBits64(PointerMask));
		ComponentType** const Pointers = WriterValues.TakePointerBlock(NumPointers);
		FMemory::Memzero(Pointers, NumPointers * sizeof(ComponentType*));
		ComponentType** Published = nullptr;
		if (OverflowPage.ValuePointers.compare_exchange_strong(Published, Pointers, std::memory_order_acq_rel))
		{
			OverflowPage.PointerMask = PointerMask;
			bWroteOverflow.store(true, std::memory_order_relaxed);
			return Pointers;
		}
		return Published;
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::CopyPointedValues(const int32 PageIndex, const FValuePageView& ToView, const uint64 PointedMask) const
	{
		const FPageOverflowValues& OverflowPage = OverflowPages[static_cast<uint32>(PageIndex)];
		ComponentType* const* const Pointers = OverflowPage.ValuePointers.load(std::memory_order_relaxed);
		for (uint64 Bits = PointedMask; Bits; Bits &= Bits - 1)
		{
			const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
			ToView.GetWritableValue(LocalEntity) = *Pointers[GetMaskRank(OverflowPage.PointerMask, LocalEntity)];
		}
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::ResetOverflowPage(const int32 PageIndex)
	{
		if (FPageOverflowValues* const OverflowPage = OverflowPages.GetPtr(static_cast<uint32>(PageIndex)))
		{
			OverflowPage->ValuePointers.store(nullptr, std::memory_order_relaxed);
			if (TValuePageData<ComponentType>* const SpawnedBase = OverflowPage->SpawnedBase.exchange(nullptr, std::memory_order_relaxed))
			{
				SpawnedBase->Release();
			}
		}
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::SetComponentData(const int32 EntityIndex, ComponentType&& ComponentData, const FComponentWriteContext& WriteContext)
	{
		WriteSingleValue<false /*bInitFromPrevious*/>(EntityIndex, WriteContext) = MoveTemp(ComponentData);
	}

	template<typename EntityType, typename ComponentType>
	ComponentType& TProducerComponentState<EntityType, ComponentType>::ModifyComponentData(const int32 EntityIndex, const FComponentWriteContext& WriteContext)
	{
		return WriteSingleValue<true /*bInitFromPrevious*/>(EntityIndex, WriteContext);
	}

	template<typename EntityType, typename ComponentType>
	ComponentType& TProducerComponentState<EntityType, ComponentType>::OverwriteComponentData(const int32 EntityIndex, const FComponentWriteContext& WriteContext)
	{
		return WriteSingleValue<false /*bInitFromPrevious*/>(EntityIndex, WriteContext);
	}

	template<typename EntityType, typename ComponentType>
	template<bool bInitFromPrevious, typename EntityIndexFunctionType, typename WriteFunctionType>
	void TProducerComponentState<EntityType, ComponentType>::WriteProducerComponents(const FComponentWriteContext& WriteContext, const int32 NumWrites,
		const EntityIndexFunctionType& GetEntityIndex, const WriteFunctionType& WriteFunction)
	{
		FWriterTickData& WriterData = FindWriterData(WriteContext);

		// A scattered batch misses the cache on each write's page, bits and value. Each write is then fetched ahead in two steps,
		// so the misses overlap instead of following one another: 2 * PrefetchDistance writes ahead its page and bits,
		// PrefetchDistance writes ahead its value, found from its page then in the cache, which the write takes. Writes in order
		// are left to the hardware prefetcher, which the look-ahead only slows down: told apart by the batch's first writes, each
		// in the page of the one before or the next.
		constexpr int32 PrefetchDistance = WritePrefetchDistance;
		constexpr int32 AheadMask = 2 * PrefetchDistance - 1;
		int32 AheadEntities[2 * PrefetchDistance];
		FWritePageCursor AheadPages[2 * PrefetchDistance];
		int32 FetchedPage = INDEX_NONE;
		const auto FetchWritePage = [this, &WriterData, &AheadEntities, &FetchedPage](const int32 WriteIndex)
		{
			const int32 EntityIndex = AheadEntities[WriteIndex & AheadMask];
			const int32 PageIndex = EntityIndex >> ValuePageShift;
			if (EntityIndex == INDEX_NONE || PageIndex == FetchedPage)
			{
				return;
			}
			FetchedPage = PageIndex;
			FWritePageCursor FetchedCursor;
			if (FindCoveredPage(PageIndex, FetchedCursor))
			{
				FPlatformMisc::Prefetch(FetchedCursor.ValueWord);
				FPlatformMisc::Prefetch(FetchedCursor.ReservedView);
			}
			WriterData.WrittenBits.PrefetchBitWord(PageIndex);
		};
		const auto FetchWriteValue = [this, &AheadEntities, &AheadPages](const int32 WriteIndex)
		{
			// A page not covered yet is found again by the write
			const int32 EntityIndex = AheadEntities[WriteIndex & AheadMask];
			FWritePageCursor& AheadPage = AheadPages[WriteIndex & AheadMask];
			if (EntityIndex == INDEX_NONE || !FindCoveredPage(EntityIndex >> ValuePageShift, AheadPage))
			{
				AheadPage.PageIndex = INDEX_NONE;
				return;
			}
			// For write: the slot reuses a retired tick's values, which the consumers' workers read, so a read prefetch would bring
			// it shared, and the write wait for its ownership still
			TakeWritePage(AheadPage);
			const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
			if (AheadPage.ReservedMask & (1ull << LocalEntity))
			{
				const ComponentType* const Value = AheadPage.ViewValues + GetMaskRank(AheadPage.ReservedMask, LocalEntity);
				PrefetchWriteRange(Value, 1);
				PrefetchWriteRange(reinterpret_cast<const uint8*>(Value + 1) - 1, 1);
			}
		};
		int32 NumScattered = 0;
		for (int32 WriteIndex = 0; WriteIndex < FMath::Min(NumWrites, 2 * PrefetchDistance); ++WriteIndex)
		{
			AheadEntities[WriteIndex] = GetEntityIndex(WriteIndex);
			const int32 Step = WriteIndex > 0 ? AheadEntities[WriteIndex] - AheadEntities[WriteIndex - 1] : 0;
			NumScattered += Step < 0 || Step > ValuePageSize ? 1 : 0;
		}
		const bool bScattered = NumScattered > PrefetchDistance / 4;
		for (int32 WriteIndex = 0; bScattered && WriteIndex < FMath::Min(NumWrites, 2 * PrefetchDistance); ++WriteIndex)
		{
			FetchWritePage(WriteIndex);
		}
		for (int32 WriteIndex = 0; bScattered && WriteIndex < FMath::Min(NumWrites, PrefetchDistance); ++WriteIndex)
		{
			FetchWriteValue(WriteIndex);
		}

		FWritePageCursor PageCursor;
		for (int32 WriteIndex = 0; WriteIndex < NumWrites; ++WriteIndex)
		{
			const int32 EntityIndex = AheadEntities[WriteIndex & AheadMask];
			if (WriteIndex + 2 * PrefetchDistance < NumWrites)
			{
				AheadEntities[WriteIndex & AheadMask] = GetEntityIndex(WriteIndex + 2 * PrefetchDistance);
				if (bScattered)
				{
					FetchWritePage(WriteIndex + 2 * PrefetchDistance);
				}
			}
			if (bScattered && WriteIndex + PrefetchDistance < NumWrites)
			{
				FetchWriteValue(WriteIndex + PrefetchDistance);
			}
			if (EntityIndex == INDEX_NONE)
			{
				continue;
			}
			const int32 PageIndex = EntityIndex >> ValuePageShift;
			if (PageIndex != PageCursor.PageIndex)
			{
				if (bScattered && AheadPages[WriteIndex & AheadMask].PageIndex == PageIndex)
				{
					PageCursor = AheadPages[WriteIndex & AheadMask];
					WriterData.WrittenBits.CoverBitWord(PageIndex);
				}
				else if (!FindWritePage(EntityIndex, WriterData, WriteContext, PageCursor))
				{
					// A value nobody reads, destroyed as the write returns
					ComponentType DroppedValue{};
					WriteFunction(WriteIndex, DroppedValue);
					continue;
				}
			}
			WriteFunction(WriteIndex, WriteTickValue<bInitFromPrevious>(EntityIndex, WriterData, PageCursor, !bScattered));
		}
	}

	template<typename EntityType, typename ComponentType>
	template<bool bInitFromPrevious>
	FORCEINLINE ComponentType& TProducerComponentState<EntityType, ComponentType>::WriteSingleValue(const int32 EntityIndex, const FComponentWriteContext& WriteContext)
	{
		FWriterTickData& WriterData = FindWriterData(WriteContext);
		FWritePageCursor PageCursor;
		return FindWritePage(EntityIndex, WriterData, WriteContext, PageCursor) ? WriteTickValue<bInitFromPrevious>(EntityIndex, WriterData, PageCursor, true /*bPrefetchView*/)
			: GetDiscardTarget(WriterData);
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE bool TProducerComponentState<EntityType, ComponentType>::FindCoveredPage(const int32 PageIndex, FWritePageCursor& PageCursor)
	{
		PageCursor.ReservedView = ProducerPages.FindPageView(PageIndex);
		if (!PageCursor.ReservedView)
		{
			return false;
		}
		PageCursor.PageIndex = PageIndex;
		PageCursor.ValueWord = ValueBits.FindWord(PageIndex);
		return true;
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE bool TProducerComponentState<EntityType, ComponentType>::FindWritePage(const int32 EntityIndex, FWriterTickData& WriterData,
		const FComponentWriteContext& WriteContext, FWritePageCursor& PageCursor)
	{
		const int32 PageIndex = EntityIndex >> ValuePageShift;
		if (UNLIKELY(!FindCoveredPage(PageIndex, PageCursor)))
		{
			// No value reached the page yet: its writes go to the writers' values, the close covering it
			if (!WriteContext.ValidEntities.IsSet(EntityIndex))
			{
				return false;
			}
			PageCursor = FWritePageCursor{PageIndex, nullptr, nullptr};
		}
		TakeWritePage(PageCursor);
		WriterData.WrittenBits.CoverBitWord(PageIndex);
		return true;
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE void TProducerComponentState<EntityType, ComponentType>::TakeWritePage(FWritePageCursor& PageCursor) const
	{
		PageCursor.ReservedMask = PageCursor.ReservedView ? PageCursor.ReservedView->ViewMask : 0;
		PageCursor.ViewValues = PageCursor.ReservedMask ? ProducerPages.GetPageValues().GetArrayData() + PageCursor.ReservedView->FirstValue : nullptr;
	}

	template<typename EntityType, typename ComponentType>
	template<bool bInitFromPrevious>
	FORCEINLINE ComponentType& TProducerComponentState<EntityType, ComponentType>::WriteTickValue(const int32 EntityIndex, FWriterTickData& WriterData,
		const FWritePageCursor& PageCursor, const bool bPrefetchView)
	{
		uint64& WrittenWord = WriterData.WrittenBits.GetCoveredWord(EntityIndex);
		const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
		const uint64 EntityBit = 1ull << LocalEntity;
		const uint64 ReservedMask = PageCursor.ReservedMask;
		if (ReservedMask & EntityBit)
		{
			ComponentType& Value = PageCursor.ViewValues[GetMaskRank(ReservedMask, LocalEntity)];
			if (WrittenWord & EntityBit)
			{
				return Value;
			}
			if (bPrefetchView && WrittenWord == 0)
			{
				PrefetchReservedView(PageCursor);
			}
			WriterData.WrittenBits.SetCoveredBit(WrittenWord, EntityIndex);
			MarkModifiedValue<bInitFromPrevious>(WriterData, EntityIndex);

			// A reserved entity has a value, in the newest snapshot's values, unless an earlier tick deleted it: the close drops
			// its write, or, once its retirement freed the index (the page still reserves it until the next close), the index
			// is a new entity's, starting from the default as any first value
			if constexpr (bInitFromPrevious)
			{
				const bool bHasValue = PageCursor.ValueWord && (PageCursor.ValueWord->load(std::memory_order_relaxed) & EntityBit);
				const ComponentType* const Previous = bHasValue ? ProducerPages.PageEntries.GetData()[PageCursor.PageIndex].LastSnapshot.FindEntityValue(LocalEntity) : nullptr;
				Value = Previous ? *Previous : ComponentType();
			}
			else if constexpr (!std::is_trivially_copyable_v<ComponentType> && !CKeepsValueMemory<ComponentType>)
			{
				Value = ComponentType();
			}
			return Value;
		}
		return WriteOverflowValue<bInitFromPrevious>(EntityIndex, WriterData, PageCursor, WrittenWord);
	}

	template<typename EntityType, typename ComponentType>
	template<bool bInitFromPrevious>
	ComponentType& TProducerComponentState<EntityType, ComponentType>::WriteOverflowValue(const int32 EntityIndex, FWriterTickData& WriterData,
		const FWritePageCursor& PageCursor, uint64& WrittenWord)
	{
		FWriterValues& WriterValues = static_cast<FWriterValues&>(*WriterData.WriterValues);
		const int32 PageIndex = EntityIndex >> ValuePageShift;
		const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
		const uint64 EntityBit = 1ull << LocalEntity;
		// A page that holds no value (a spawn): every entity at its place in a base the close makes the page's. Another page:
		// the entity's value is its first writer's, found by any thread through the page's pointers, made by the tick's first
		// overflow write of the page.
		FPageOverflowValues& OverflowPage = FindOverflowPage(PageIndex);
		const uint64 PointerMask = ~PageCursor.ReservedMask;
		ComponentType* ValuePlace;
		if (!PageCursor.ReservedView || (PageCursor.ReservedMask == 0 && ProducerPages.PageEntries.GetData()[PageIndex].LastSnapshot.BaseView.ViewMask == 0))
		{
			TValuePageData<ComponentType>* SpawnedBase = OverflowPage.SpawnedBase.load(std::memory_order_acquire);
			if (UNLIKELY(!SpawnedBase))
			{
				SpawnedBase = PublishSpawnedBase(OverflowPage);
			}
			ValuePlace = SpawnedBase->BaseValues.GetData() + LocalEntity;
			if (WrittenWord & EntityBit)
			{
				return *ValuePlace;
			}
			WriterData.WrittenBits.SetCoveredBit(WrittenWord, EntityIndex);
			MarkModifiedValue<bInitFromPrevious>(WriterData, EntityIndex);
		}
		else
		{
			ComponentType** ValuePointers = OverflowPage.ValuePointers.load(std::memory_order_acquire);
			if (UNLIKELY(!ValuePointers))
			{
				ValuePointers = PublishValuePointers(OverflowPage, WriterValues, PointerMask);
			}
			ComponentType*& ValuePointer = ValuePointers[GetMaskRank(PointerMask, LocalEntity)];
			if (!(WrittenWord & EntityBit))
			{
				WriterData.WrittenBits.SetCoveredBit(WrittenWord, EntityIndex);
			}
			if (ValuePointer)
			{
				// This thread's repeated write, or another thread's in an earlier pass of the tick
				return *ValuePointer;
			}
			ValuePlace = WriterValues.TakeOverflowValues(1);
			ValuePointer = ValuePlace;
		}
		ComponentType& Value = *ValuePlace;

		// A modify starts from the newest value, the default for a first value (the close finds those, and checks them). An
		// overwrite of a value that needs construction starts from the default, not what the place held before; of a trivially
		// copyable one, or of a type keeping its values' memory (CKeepsValueMemory), as the place holds it: the caller assigns it
		// whole.
		if constexpr (bInitFromPrevious)
		{
			const bool bHasValue = PageCursor.ReservedView && PageCursor.ValueWord && (PageCursor.ValueWord->load(std::memory_order_relaxed) & EntityBit);
			const ComponentType* const Previous = bHasValue ? ProducerPages.PageEntries.GetData()[PageIndex].LastSnapshot.FindEntityValue(LocalEntity) : nullptr;
			Value = Previous ? *Previous : ComponentType();
		}
		else if constexpr (!std::is_trivially_copyable_v<ComponentType> && !CKeepsValueMemory<ComponentType>)
		{
			Value = ComponentType();
		}
		return Value;
	}

	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::PrefetchReservedView(const FWritePageCursor& PageCursor)
	{
		const SIZE_T ViewBytes = FMath::CountBits64(PageCursor.ReservedMask) * sizeof(ComponentType);
		PrefetchWriteRange(PageCursor.ViewValues, ViewBytes <= PrefetchedViewBytes ? ViewBytes : SIZE_T(PrefetchedViewLines) * PLATFORM_CACHE_LINE_SIZE);
	}

	template<typename EntityType, typename ComponentType>
	template<bool bInitFromPrevious>
	FORCEINLINE void TProducerComponentState<EntityType, ComponentType>::MarkModifiedValue(FWriterTickData& WriterData, const int32 EntityIndex)
	{
#if DO_CHECK
		if constexpr (bInitFromPrevious)
		{
			WriterData.ModifiedBits.CoverBitWord(EntityIndex >> ValuePageShift);
			WriterData.ModifiedBits.SetCoveredBit(WriterData.ModifiedBits.GetCoveredWord(EntityIndex), EntityIndex);
		}
#endif
	}

#if DO_CHECK
	template<typename EntityType, typename ComponentType>
	void TProducerComponentState<EntityType, ComponentType>::CheckModifiedValues(const TConstArrayView<FWriterTickData*> TickWriters,
		TArray<FIndexedBitWord>& ClosingPages, int32& NumSharedPages)
	{
		TArray<FWriterPageMask*, TInlineAllocator<16>> WrittenBits;
		TArray<FWriterPageMask*, TInlineAllocator<16>> ModifiedBits;
		for (FWriterTickData* const TickWriter : TickWriters)
		{
			WrittenBits.Add(&TickWriter->WrittenBits);
			ModifiedBits.Add(&TickWriter->ModifiedBits);
		}
		TArray<uint64> SharedBits;
		FWriterPageMask::TakeSetWords(WrittenBits, ClosingPages, &NumSharedPages, &SharedBits);
		TArray<FIndexedBitWord> ModifiedPages;
		FWriterPageMask::TakeSetWords(ModifiedBits, ModifiedPages);
		int32 ModifiedIndex = 0;
		for (int32 ClosingIndex = 0; ClosingIndex < ClosingPages.Num() && ModifiedIndex < ModifiedPages.Num(); ++ClosingIndex)
		{
			const int32 PageIndex = ClosingPages[ClosingIndex].WordIndex;
			for (; ModifiedIndex < ModifiedPages.Num() && ModifiedPages[ModifiedIndex].WordIndex < PageIndex; ++ModifiedIndex)
			{
			}
			const uint64 MixedMask = ModifiedIndex < ModifiedPages.Num() && ModifiedPages[ModifiedIndex].WordIndex == PageIndex
				? SharedBits[ClosingIndex] & ModifiedPages[ModifiedIndex].WordBits : 0;
			ensureMsgf(MixedMask == 0, TEXT("%s of entity %d modified by a thread and written by another in one tick: the modify started from its own thread's values only"),
				GetDebugName(), (PageIndex << ValuePageShift) + static_cast<int32>(FMath::CountTrailingZeros64(MixedMask | (1ull << 63))));
		}
	}
#endif

	template<typename EntityType, typename ComponentType>
	uint64 TProducerComponentState<EntityType, ComponentType>::AcceptFirstValues(const int32 PageIndex, const uint64 FirstValues, const FTickCloseContext& CloseContext,
		FLifeTicksCursor& LifeCursor) const
	{
		// A live entity's life ticks are covered since its creation. One deleted by an earlier tick is reported.
		uint64 Accepted = FirstValues & CloseContext.ValidEntities.GetWordBits(PageIndex);
		for (uint64 Bits = CloseContext.bHasRetainedDeletions ? Accepted : 0; Bits; Bits &= Bits - 1)
		{
			const int32 EntityIndex = (PageIndex << ValuePageShift) + static_cast<int32>(FMath::CountTrailingZeros64(Bits));
			const uint32 DeletionTick = LifeCursor[static_cast<uint32>(EntityIndex)].DeletionTick;
			if (!ensureMsgf(DeletionTick == 0 || DeletionTick == CloseContext.TickIndex, TEXT("%s written on entity %d deleted by tick %u: the write is dropped"),
				GetDebugName(), EntityIndex, DeletionTick))
			{
				Accepted &= ~(1ull << (EntityIndex & (ValuePageSize - 1)));
			}
		}
		return Accepted;
	}

	template<typename EntityType, typename ComponentType>
	ComponentType& TProducerComponentState<EntityType, ComponentType>::GetDiscardTarget(FWriterTickData& WriterData)
	{
		return static_cast<FWriterValues&>(*WriterData.WriterValues).TakeDroppedValue();
	}

	template<typename EntityType, typename ComponentType>
	FWriterTickData& TProducerComponentState<EntityType, ComponentType>::FindWriterData(const FComponentWriteContext& WriteContext)
	{
		FWriterTickData* WriterData = WriteContext.ThreadWriter.ComponentData.Find(TypeId);
		if (UNLIKELY(!WriterData))
		{
			WriterData = WriteContext.ThreadWriter.ComponentData.PublishOrGet(TypeId, MakeUnique<FWriterTickData>(MakeUnique<FWriterValues>()));
		}
		if (!WriterData->bIsListed)
		{
			WriterData->bIsListed = true;
			WriterData->WrittenBits.ClearTakenWords();
#if DO_CHECK
			WriterData->ModifiedBits.ClearTakenWords();
#endif
			WriteContext.ThreadWriter.WrittenTypes[TypeId >> WordShift] |= 1ull << (TypeId & (WordBits - 1));
		}
		return *WriterData;
	}

	//~ TProducerComponentState: reads

	template<typename EntityType, typename ComponentType>
	const ComponentType& TProducerComponentState<EntityType, ComponentType>::GetLatestValue(const int32 EntityIndex, const FWriterTickData* const WrittenBy) const
	{
		// The open tick's write (in place, else in the writer's values), else the newest snapshot's
		const int32 PageIndex = EntityIndex >> ValuePageShift;
		const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
		if (WrittenBy)
		{
			const FValueOffsetView* const ReservedView = ProducerPages.FindPageView(PageIndex);
			const uint64 ReservedMask = ReservedView ? ReservedView->ViewMask : 0;
			if (ReservedMask & (1ull << LocalEntity))
			{
				return ProducerPages.GetPageValues().GetArrayData()[ReservedView->FirstValue + GetMaskRank(ReservedMask, LocalEntity)];
			}
			const FPageOverflowValues& OverflowPage = OverflowPages[static_cast<uint32>(PageIndex)];
			if (const TValuePageData<ComponentType>* const SpawnedBase = OverflowPage.SpawnedBase.load(std::memory_order_acquire))
			{
				return SpawnedBase->BaseValues[LocalEntity];
			}
			// The pointers' mask as their writers made it (see WriteOverflowValue): PointerMask is stored after they are published
			return *OverflowPage.ValuePointers.load(std::memory_order_acquire)[GetMaskRank(~ReservedMask, LocalEntity)];
		}
		return PageIndex < ProducerPages.PageEntries.Num() ? ProducerPages.PageEntries[PageIndex].LastSnapshot.GetEntityValue(LocalEntity, DefaultValue) : DefaultValue;
	}
}
