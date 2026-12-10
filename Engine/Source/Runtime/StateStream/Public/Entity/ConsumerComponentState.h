// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.
// A consumer's state of one component: per value page, its snapshot as of the lerp start (the newest tick applied), and this
// frame's blend of the ticks after it.

#include "Containers/ArrayView.h"
#include "Containers/ChunkedBitArray.h"
#include "Containers/ValuePageView.h"
#include "Containers/ValuePageArray.h"
#include "Containers/ValuePageSnapshot.h"
#include "Entity/EntityTickUpdates.h"
#include "Entity/ProducerComponentState.h"
#include "Entity/TickComponentState.h"
#include "Math/Interval.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "StateStreamMath.h"

namespace UE::StateStream::Private
{
	/** What a consumer frame replays of each component */
	struct FConsumerReplayFrame
	{
		/** The ticks this frame applies, shown as written. Min: the one after the last frame's Max, which the consumer's
		 *  oldest retained tick stays on. Max: the lerp start tick, or the interpolated tick when the frame lands on it.
		 *  Empty (Min > Max) when the frame applies no new tick. */
		TInterval<uint32> AppliedRange{0, 0};

		/** The interpolated tick: the ticks after AppliedRange.Max up to it blend from the values as of that one */
		uint32 InterpolatedIndex = 0;

		/** How far the blend goes from the lerp start toward the interpolated tick */
		FStateStreamInterpolateContext InterpolateContext;

		/** Bound of the entity indices the ticks name */
		int32 NumEntities = 0;

		/** Entities whose deletion this frame takes in: their final visit shows their value at the lerp start rather than
		 *  a blend. Null when none. */
		const FChunkedBitArray* DeletedEntities = nullptr;

		/** The consumer's live entities, while deleted ones wait to be dropped: those are past their final visit and show
		 *  no component, so the frame leaves out every entity not in it. Null when no deletion waits. */
		const FChunkedBitArray* LiveEntities = nullptr;

		/** Whether the blends' lists let go of what they hold far beyond their use: once every IdleTrimCycles frames, so they
		 *  keep the capacity the busiest frame of the period needed */
		bool bTrimSlack = false;

		/** The join tick a joining consumer starts from (see FProducerTickUpdates::bIsJoinTick), 0 on another frame: applying
		 *  it, every value of the live entities JoinedEntities name is valid, and shown as written */
		uint32 JoinTickIndex = 0;
		const FChunkedBitArray* JoinedEntities = nullptr;
	};

	/** A consumer's state of one component, type-erased: TConsumerComponentState. Consumer thread. */
	template<typename EntityType>
	struct TConsumerBaseState
	{
		virtual ~TConsumerBaseState() = default;

		/** Starts a frame, before the frame's ticks are stored: the components created after the last frame's lerp start
		 *  lose their Valid bit */
		virtual void StartConsumerFrame() = 0;

		/** Apply and blend the frame's ticks. Sets ValidBits, and this frame's DirtyBits. */
		virtual void ReplayConsumerFrame(const FConsumerReplayFrame& Frame) = 0;

		/** Everything let go of, as made: the consumer proxy no longer holds back the producer's ticks this state points
		 *  into (see TEntityConsumerProxy::DropProxy) */
		virtual void ResetConsumerState() = 0;

		/** Number of values the consumer holds itself: its blend's. Its start values are the ticks'. */
		virtual int32 NumStoredValues() const = 0;

		/** Bytes of the state's tables and blend values: its start values are the ticks' */
		virtual uint64 GetAllocatedSize() const = 0;

		/** Clear ValidBits and DirtyBits of the dropped entities, a word of them at a time. A value page left with no valid entity
		 *  lets go of its values. */
		void RemoveDroppedEntities(TConstArrayView<FIndexedBitWord> DroppedWords);

		/** The deleted entities of a word of entity bits had their final visit: they show the component no more */
		void HideDeletedEntities(const int32 WordIndex, const uint64 DeletedBits);

		/** The entities the consumer shows the component of this frame: they had it as of the lerp start, or got it after and
		 *  show it as written. Written by the consumer thread, read by the queries after. */
		FORCEINLINE const FChunkedBitArray& GetValidBits() const
		{
			return ValidBits;
		}

		/** The entities whose shown value changed this frame */
		FORCEINLINE const FChunkedBitArray& GetDirtyBits() const
		{
			return DirtyBits;
		}

		/** GetAllocatedSize as of the last frame the stat was shown (see TEntityConsumerProxy::RefreshDebugData). Any thread. */
		mutable std::atomic<uint64> StatSize = 0;

	protected:
		/** A value page no entity shows anymore lets go of its values */
		virtual void ReleaseValuePage(const int32 PageIndex) = 0;

		/** See GetValidBits. Grown with the state's pages. */
		FChunkedBitArray ValidBits;

		/** See GetDirtyBits */
		FChunkedBitArray DirtyBits;
	};

	/** A consumer's state of one component. Per value page: its snapshot as of the lerp start, the newest applied tick's, which
	 *  points into the tick's values and base (nothing copied). And this frame's blend over it: per page blended, the blended
	 *  entities' values, each lerped from the start snapshot toward the newest target tick's, in a view of the frame's values.
	 *  A shown value is the blend's, else the start snapshot's. */
	template<typename EntityType, typename ComponentType>
	struct TConsumerComponentState final : public TConsumerBaseState<EntityType>
	{
		using Super = TConsumerBaseState<EntityType>;
		using Super::ValidBits;
		using Super::DirtyBits;
		using FTickComponentState = TTickComponentState<ComponentType>;
		using FTickValuePage = typename FTickComponentState::FTickValuePage;
		using FProducerComponentState = TProducerComponentState<EntityType, ComponentType>;
		using FValuePageSnapshot = TValuePageSnapshot<ComponentType>;
		using FValuePageView = TValuePageView<ComponentType>;

		explicit TConsumerComponentState(const FRetainedTickRing& InRetainedTicks);

		//~ Begin TConsumerBaseState interface
		virtual void StartConsumerFrame() override;
		virtual void ReplayConsumerFrame(const FConsumerReplayFrame& Frame) override;
		virtual void ResetConsumerState() override;
		virtual int32 NumStoredValues() const override;
		virtual uint64 GetAllocatedSize() const override;
		//~ End TConsumerBaseState interface

		/** Of a snapping type (CSnapsValues), the target snapshot's views a blended page shows its newest writes from */
		struct FShownTarget
		{
			FValuePageView TickValues;
			FValuePageView BaseView;

			/** The entities showing the target snapshot's value; the others show their start's */
			uint64 TargetMask = 0;
		};

		/** Any other type blends into the frame's values: no target to show from */
		struct FNoShownTarget
		{
		};

		/** The views a page shows its values from, looked up once: an entity shows the blend's value (a snapping type's: the
		 *  target snapshot's), else the start snapshot's values', else its base's. Copies, so a loop over the page holds them
		 *  in registers. */
		struct FPageShownValue
		{
			FValuePageView BlendView;
			FValuePageView StartView;
			FValuePageView BaseView;

			/** See FShownTarget: empty for a type that blends */
			UE_NO_UNIQUE_ADDRESS std::conditional_t<CSnapsValues<ComponentType>, FShownTarget, FNoShownTarget> ShownTarget;

			/** The values of the one view every entity of the page shows its value from, at their slot (a whole blend, whole start
			 *  values, or a whole base alone), so a loop reads them with no check. Null when none. */
			const ComponentType* AllValues = nullptr;

			/** The value an entity of the page holding the component shows */
			FORCEINLINE const ComponentType& GetShownValue(const int32 LocalEntity, const ComponentType& MissingValue) const;
		};

		/** The value an entity shows: the blend's, else the start values', else the base's, else MissingValue */
		static FORCEINLINE const ComponentType& ResolveShownValue(const FValuePageView& BlendView, const FValuePageView& StartView, const FValuePageView& BaseView,
			const int32 LocalEntity, const ComponentType& MissingValue);

		/** The page's views the consumer shows, empty for a page past the start pages. Lock-free: the state only changes during
		 *  the consumer frame's interpolation. */
		FORCEINLINE FPageShownValue FindShownPage(const int32 PageIndex) const;

		/** The value the consumer shows for an entity holding the component. Lock-free, as FindShownPage. */
		const ComponentType& GetShownValue(const int32 EntityIndex) const;

		/** A blending entity shows its newest write this frame, as written, instead of the blend toward it. No change for an entity not
		 *  blending this frame, or for a snapping type (CSnapsValues), which shows its newest write already. Consumer thread, after the
		 *  frame's replay. */
		void SnapBlendValue(const int32 EntityIndex);

		/** Function(int32 EntityIndex, const ComponentType& Value) for the entities of Bits in a page (a word of entity bits), in
		 *  entity order, with the value the consumer shows: the page's views are looked up once. Lock-free, as FindShownPage. */
		template<typename FunctionType>
		FORCEINLINE void QueryPageValues(const int32 PageIndex, uint64 Bits, const FunctionType& Function) const;

	protected:
		//~ Begin TConsumerBaseState interface
		virtual void ReleaseValuePage(const int32 PageIndex) override;
		//~ End TConsumerBaseState interface

	private:
		/** A page blended this frame: the entities blended, the newest target tick's view of it (the tick is retained for the
		 *  frame), and the blended values */
		struct FBlendValuePage
		{
			int32 PageIndex = 0;
			uint64 BlendMask = 0;
			const FValuePageSnapshot* TargetSnapshot = nullptr;
			FValuePageView BlendView;

			/** Of a snapping type (CSnapsValues), which has no blend values: the blended entities showing TargetSnapshot's value */
			uint64 TargetMask = 0;
		};

		/** Grow the per-page tables to NumEntities */
		void GrowToEntities(const int32 NumEntities);

		/** Whether a tick of the frame, applied or blended toward, lists a page of the component */
		bool HasFramePages(const FConsumerReplayFrame& Frame) const;

		/** No entity shows the component: its pages, values and bits let go of, as a component never consumed */
		void EmptyConsumerState();

		/** Apply the ticks of the frame's AppliedRange: their snapshots become the start pages, they show as written */
		void ApplyFrameTicks(const FConsumerReplayFrame& Frame);

		/** The components the last frame showed as written (CreatedBits), created after its lerp start, are applied now:
		 *  showing the same write again is no change, unless a tick applied this frame after the last interpolated one wrote it
		 *  again. The blend after shows them anew. */
		void ClearRepeatedDirty(const FConsumerReplayFrame& Frame);

		/** Blend the ticks after AppliedRange.Max up to the interpolated one over the start pages: each entity from its start
		 *  value toward its newest write, the write itself for a component created after the lerp start, the start for a deleted
		 *  entity's final visit */
		void BlendFrameTicks(const FConsumerReplayFrame& Frame);

		/** One blended page of BlendFrameTicks, on its own */
		void BlendValuePage(const FConsumerReplayFrame& Frame, const int32 BlendSlot, const bool bCreatesComponents);

		/** Per value page, its snapshot as of the lerp start: the newest applied tick's, a pointer into the tick's values and a
		 *  reference on its base */
		TArray<FValuePageSnapshot> StartSnapshots;

		/** The consumer's retained ticks */
		const FRetainedTickRing& RetainedTicks;

		/** The pages this frame blends, in page order, and their values */
		TValuePageArray<FBlendValuePage, ComponentType> BlendPages;

		/** What an entity with no value shows */
		const ComponentType DefaultValue{};

		/** The entities a frame shows a component created after its lerp start, as written: their Valid bit is cleared at the
		 *  next frame start (as of the lerp start they have no component), the bits kept until its replay's ClearRepeatedDirty */
		FChunkedBitArray CreatedBits;

		/** The interpolated tick of the last frame: the writes up to it were shown already */
		uint32 ShownTick = 0;
	};

	//~ TConsumerBaseState

	template<typename EntityType>
	void TConsumerBaseState<EntityType>::RemoveDroppedEntities(const TConstArrayView<FIndexedBitWord> DroppedWords)
	{
		for (const FIndexedBitWord& Dropped : DroppedWords)
		{
			if (Dropped.WordIndex >= ValidBits.GetNumWords())
			{
				continue;
			}
			ValidBits.ClearWordBitsSingleWriter(Dropped.WordIndex, Dropped.WordBits);
			DirtyBits.ClearWordBitsSingleWriter(Dropped.WordIndex, Dropped.WordBits);
			if (ValidBits.GetWordBits(Dropped.WordIndex) == 0)
			{
				// A word of entity bits is a value page
				ReleaseValuePage(Dropped.WordIndex);
			}
		}
	}

	template<typename EntityType>
	void TConsumerBaseState<EntityType>::HideDeletedEntities(const int32 WordIndex, const uint64 DeletedBits)
	{
		if (WordIndex < ValidBits.GetNumWords())
		{
			ValidBits.ClearWordBitsSingleWriter(WordIndex, DeletedBits);
		}
	}

	//~ TConsumerComponentState

	template<typename EntityType, typename ComponentType>
	TConsumerComponentState<EntityType, ComponentType>::TConsumerComponentState(const FRetainedTickRing& InRetainedTicks)
		: RetainedTicks(InRetainedTicks)
	{
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::StartConsumerFrame()
	{
		// The last frame's created components did not exist as of the lerp start
		CreatedBits.ForEachSetWord([this](const int32 WordIndex, const uint64 Bits)
		{
			ValidBits.ClearWordBitsSingleWriter(WordIndex, Bits);
		});
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::ReplayConsumerFrame(const FConsumerReplayFrame& Frame)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::ReplayComponent);
		// A component no entity shows and no tick of the frame lists holds nothing, until a tick lists one of its pages
		if (ValidBits.IsEmpty() && CreatedBits.IsEmpty() && !HasFramePages(Frame))
		{
			if (!StartSnapshots.IsEmpty())
			{
				EmptyConsumerState();
			}
			ShownTick = Frame.InterpolatedIndex;
			return;
		}
		GrowToEntities(Frame.NumEntities);
		DirtyBits.ClearAllBits();

		// The last frame's blend ends: its values stay constructed for the next frames
		BlendPages.ResetListedPages(Frame.bTrimSlack);
		ApplyFrameTicks(Frame);
		ClearRepeatedDirty(Frame);
		if (Frame.InterpolatedIndex > Frame.AppliedRange.Max)
		{
			BlendFrameTicks(Frame);
		}
		ShownTick = Frame.InterpolatedIndex;
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::ResetConsumerState()
	{
		// A dropped proxy may wait long for its next consumer: its memory goes too, kept values included
		EmptyConsumerState();
		ShownTick = 0;
	}

	template<typename EntityType, typename ComponentType>
	bool TConsumerComponentState<EntityType, ComponentType>::HasFramePages(const FConsumerReplayFrame& Frame) const
	{
		for (uint32 TickIndex = Frame.AppliedRange.Min; TickIndex <= FMath::Max(Frame.AppliedRange.Max, Frame.InterpolatedIndex); ++TickIndex)
		{
			const FTickComponentState* const TickValues = FindTickState<ComponentType>(RetainedTicks, TickIndex, FProducerComponentState::TypeId);
			if (TickValues && !TickValues->TickPages.PageEntries.IsEmpty())
			{
				return true;
			}
		}
		return false;
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::EmptyConsumerState()
	{
		StartSnapshots.Empty();
		BlendPages.EmptyArrayPages();
		ValidBits.EmptyAllBits();
		DirtyBits.EmptyAllBits();
		CreatedBits.EmptyAllBits();
	}

	template<typename EntityType, typename ComponentType>
	int32 TConsumerComponentState<EntityType, ComponentType>::NumStoredValues() const
	{
		return BlendPages.GetPageValues().NumTakenValues();
	}

	template<typename EntityType, typename ComponentType>
	uint64 TConsumerComponentState<EntityType, ComponentType>::GetAllocatedSize() const
	{
		return sizeof(*this) + StartSnapshots.GetAllocatedSize() + BlendPages.GetAllocatedSize() + ValidBits.GetAllocatedSize() + DirtyBits.GetAllocatedSize()
			+ CreatedBits.GetAllocatedSize();
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE const ComponentType& TConsumerComponentState<EntityType, ComponentType>::FPageShownValue::GetShownValue(const int32 LocalEntity,
		const ComponentType& MissingValue) const
	{
		if (AllValues)
		{
			return AllValues[LocalEntity];
		}
		if constexpr (CSnapsValues<ComponentType>)
		{
			if ((ShownTarget.TargetMask >> LocalEntity) & 1)
			{
				return ResolveShownValue(ShownTarget.TickValues, ShownTarget.BaseView, FValuePageView(), LocalEntity, MissingValue);
			}
		}
		return ResolveShownValue(BlendView, StartView, BaseView, LocalEntity, MissingValue);
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE const ComponentType& TConsumerComponentState<EntityType, ComponentType>::ResolveShownValue(const FValuePageView& BlendView, const FValuePageView& StartView,
		const FValuePageView& BaseView, const int32 LocalEntity, const ComponentType& MissingValue)
	{
		const uint64 EntityBit = 1ull << LocalEntity;
		return (BlendView.ViewMask & EntityBit) ? BlendView.GetWritableValue(LocalEntity)
			: (StartView.ViewMask & EntityBit) ? StartView.GetWritableValue(LocalEntity)
			: (BaseView.ViewMask & EntityBit) ? BaseView.GetWritableValue(LocalEntity) : MissingValue;
	}

	template<typename EntityType, typename ComponentType>
	FORCEINLINE typename TConsumerComponentState<EntityType, ComponentType>::FPageShownValue TConsumerComponentState<EntityType, ComponentType>::FindShownPage(
		const int32 PageIndex) const
	{
		FPageShownValue Shown;
		if (PageIndex >= StartSnapshots.Num())
		{
			return Shown;
		}
		const FValuePageSnapshot& Start = StartSnapshots[PageIndex];
		const FBlendValuePage* const BlendPage = BlendPages.FindListedPage(PageIndex);
		Shown.StartView = Start.TickValues;
		Shown.BaseView = Start.BaseView;
		if constexpr (CSnapsValues<ComponentType>)
		{
			if (BlendPage)
			{
				Shown.ShownTarget.TickValues = BlendPage->TargetSnapshot->TickValues;
				Shown.ShownTarget.BaseView = BlendPage->TargetSnapshot->BaseView;
				Shown.ShownTarget.TargetMask = BlendPage->TargetMask;

				// Every entity of the page shows its target's value.
				if (BlendPage->TargetMask == AllPageEntities)
				{
					Shown.AllValues = BlendPage->TargetSnapshot->FindWholeValues();
				}
			}
			// No entity of the page shows a target's value (none, or no blend page): they all show the start's.
			if (Shown.ShownTarget.TargetMask == 0)
			{
				Shown.AllValues = Start.FindWholeValues();
			}
		}
		else
		{
			if (BlendPage)
			{
				Shown.BlendView = BlendPage->BlendView;
			}
			Shown.AllValues = Shown.BlendView.ViewMask == AllPageEntities ? Shown.BlendView.ViewValues
				: Shown.BlendView.ViewMask == 0 ? Start.FindWholeValues() : nullptr;
		}
		return Shown;
	}

	template<typename EntityType, typename ComponentType>
	const ComponentType& TConsumerComponentState<EntityType, ComponentType>::GetShownValue(const int32 EntityIndex) const
	{
		const int32 PageIndex = EntityIndex >> ValuePageShift;
		if (PageIndex >= StartSnapshots.Num())
		{
			return DefaultValue;
		}
		const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
		if (const FBlendValuePage* const BlendPage = BlendPages.FindListedPage(PageIndex))
		{
			if constexpr (CSnapsValues<ComponentType>)
			{
				if ((BlendPage->TargetMask >> LocalEntity) & 1)
				{
					return *BlendPage->TargetSnapshot->FindEntityValue(LocalEntity);
				}
			}
			else if (const ComponentType* const Blended = BlendPage->BlendView.FindEntityValue(LocalEntity))
			{
				return *Blended;
			}
		}
		return StartSnapshots[PageIndex].GetEntityValue(LocalEntity, DefaultValue);
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::SnapBlendValue(const int32 EntityIndex)
	{
		if constexpr (!CSnapsValues<ComponentType>)
		{
			const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
			const FBlendValuePage* const BlendPage = BlendPages.FindListedPage(EntityIndex >> ValuePageShift);
			if (BlendPage && ((BlendPage->BlendMask >> LocalEntity) & 1))
			{
				// The blend values are the consumer's own, unlike the start and target values, which are the ticks'. An entity dead
				// since its start has no target value, and keeps its blend.
				if (const ComponentType* const Written = BlendPage->TargetSnapshot->FindEntityValue(LocalEntity))
				{
					BlendPage->BlendView.GetWritableValue(LocalEntity) = *Written;
				}
			}
		}
	}

	template<typename EntityType, typename ComponentType>
	template<typename FunctionType>
	FORCEINLINE void TConsumerComponentState<EntityType, ComponentType>::QueryPageValues(const int32 PageIndex, uint64 Bits, const FunctionType& Function) const
	{
		const int32 PageFirstEntity = PageIndex << ValuePageShift;
		const FPageShownValue Shown = FindShownPage(PageIndex);

		// Walking the page whole, the next page's base values are asked for as this page's are read, when the next page reads
		// some: a base is an allocation of its own, and the hardware prefetcher does not cross the gap between two (the ticks' and
		// the blend's values are arrays it streams)
		const ComponentType* NextBase = nullptr;
		int32 NumNextBase = 0;
		if (Bits == AllPageEntities && PageIndex + 1 < StartSnapshots.Num())
		{
			const FValuePageSnapshot& Next = StartSnapshots.GetData()[PageIndex + 1];
			if (Next.BaseView.ViewMask & ~Next.TickValues.ViewMask)
			{
				NextBase = Next.BaseView.ViewValues;
				NumNextBase = static_cast<int32>(FMath::CountBits64(Next.BaseView.ViewMask));
			}
		}
		if (Shown.AllValues)
		{
			// Every entity at its slot of one view: a page blended whole, written whole, or in a whole base
			for (; Bits; Bits &= Bits - 1)
			{
				const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
				if (NextBase)
				{
					FPlatformMisc::Prefetch(NextBase + ((LocalEntity * NumNextBase) >> ValuePageShift));
				}
				Function(PageFirstEntity + LocalEntity, Shown.AllValues[LocalEntity]);
			}
			return;
		}
		for (; Bits; Bits &= Bits - 1)
		{
			const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
			if (NextBase)
			{
				FPlatformMisc::Prefetch(NextBase + ((LocalEntity * NumNextBase) >> ValuePageShift));
			}
			Function(PageFirstEntity + LocalEntity, Shown.GetShownValue(LocalEntity, DefaultValue));
		}
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::ReleaseValuePage(const int32 PageIndex)
	{
		if (PageIndex < StartSnapshots.Num())
		{
			StartSnapshots[PageIndex] = FValuePageSnapshot();
		}
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::GrowToEntities(const int32 NumEntities)
	{
		const int32 NumPages = (NumEntities + ValuePageSize - 1) >> ValuePageShift;
		if (StartSnapshots.Num() < NumPages)
		{
			StartSnapshots.SetNum(NumPages);
			BlendPages.CoverListedPages(NumPages);
			// The bits in whole pages too, which the replay writes a word at a time
			ValidBits.PadToNum(NumPages << ValuePageShift);
			DirtyBits.PadToNum(NumPages << ValuePageShift);
			CreatedBits.PadToNum(NumPages << ValuePageShift);
		}
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::ApplyFrameTicks(const FConsumerReplayFrame& Frame)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::ApplyFrameTicks);
		for (uint32 TickIndex = Frame.AppliedRange.Min; TickIndex <= Frame.AppliedRange.Max; ++TickIndex)
		{
			const FTickComponentState* const TickValues = FindTickState<ComponentType>(RetainedTicks, TickIndex, FProducerComponentState::TypeId);
			if (!TickValues)
			{
				continue;
			}

			// A snapping type's write up to the last frame's interpolated tick was shown by its blend already, at the value it shows
			// now: no change. A newer write of the entity in the frame marks it.
			const bool bShownWrites = CSnapsValues<ComponentType> && TickIndex <= ShownTick;
			for (const FTickValuePage& TickPage : TickValues->TickPages.PageEntries)
			{
				// Every value of the page as of the tick: nothing copied
				StartSnapshots[TickPage.PageIndex] = TickPage.TickSnapshot;
				const uint64 LiveMask = Frame.LiveEntities ? Frame.LiveEntities->GetWordBits(TickPage.PageIndex) : AllPageEntities;
				if (const uint64 AppliedMask = bShownWrites ? 0 : TickPage.WrittenMask & LiveMask)
				{
					DirtyBits.OrWordSingleWriter(TickPage.PageIndex, AppliedMask);
				}

				// Only a value's first write changes whether the entity has the component
				if (const uint64 AddedMask = TickPage.AddedMask & LiveMask)
				{
					ValidBits.OrWordSingleWriter(TickPage.PageIndex, AddedMask);
				}

				// The join tick a consumer starts from lists every page holding values: they are all valid, and new to it
				if (TickIndex == Frame.JoinTickIndex)
				{
					const uint64 ValueMask = TickValues->JoinValueBits ? TickValues->JoinValueBits->GetWordBits(TickPage.PageIndex) : 0;
					if (const uint64 JoinedMask = TickPage.TickSnapshot.GetHeldMask() & ValueMask & LiveMask & Frame.JoinedEntities->GetWordBits(TickPage.PageIndex))
					{
						ValidBits.OrWordSingleWriter(TickPage.PageIndex, JoinedMask);
						DirtyBits.OrWordSingleWriter(TickPage.PageIndex, JoinedMask);
					}
				}
			}
		}
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::ClearRepeatedDirty(const FConsumerReplayFrame& Frame)
	{
		const uint32 OlderTickIndex = FMath::Max(Frame.AppliedRange.Min, ShownTick + 1) - 1;
		CreatedBits.ForEachSetWord([this, &Frame, OlderTickIndex](const int32 PageIndex, const uint64 Bits)
		{
			// A word of entity bits is a value page: its ticks walked once for all its entities (a consumer catching up after a
			// stall applies many), newest first, until each was found written
			uint64 Unwritten = Bits;
			for (uint32 TickIndex = Frame.AppliedRange.Max; Unwritten && TickIndex > OlderTickIndex; --TickIndex)
			{
				const TTickComponentState<ComponentType>* const TickValues = FindTickState<ComponentType>(RetainedTicks, TickIndex, FProducerComponentState::TypeId);
				if (const FTickValuePage* const TickPage = TickValues ? TickValues->TickPages.FindListedPage(PageIndex) : nullptr)
				{
					Unwritten &= ~(TickPage->WrittenMask & TickPage->TickSnapshot.GetHeldMask());
				}
			}
			if (Unwritten)
			{
				DirtyBits.ClearWordBitsSingleWriter(PageIndex, Unwritten);
			}
		});
		CreatedBits.ClearAllBits();
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::BlendFrameTicks(const FConsumerReplayFrame& Frame)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::BlendFrameTicks);
		// The ticks after the lerp start holding the component, newest first
		TArray<const FTickComponentState*, TInlineAllocator<8>> TargetTicks;
		TArray<uint32, TInlineAllocator<8>> TargetTickIndices;
		bool bCreatesComponents = false;
		for (uint32 TickIndex = Frame.InterpolatedIndex; TickIndex > Frame.AppliedRange.Max; --TickIndex)
		{
			if (const FTickComponentState* const TickValues = FindTickState<ComponentType>(RetainedTicks, TickIndex, FProducerComponentState::TypeId))
			{
				TargetTicks.Add(TickValues);
				TargetTickIndices.Add(TickIndex);
				bCreatesComponents |= TickValues->NumAddedValues > 0;
			}
		}

		// Per page, newest tick first: its target snapshot is the newest tick's listing it, each entity blends toward its newest
		// write, and is dirty. One with no Valid bit as of the lerp start got its component after it: it shows its newest write,
		// with no blend, which is no change when the last frame showed it already. A snapping type shows its newest write too:
		// no change either when the last frame showed it, but for a deleted entity's final visit, which shows its start.
		const auto BlendTickPage = [this, &Frame, bCreatesComponents](FBlendValuePage& BlendPage, const FTickValuePage& TickPage, const uint64 LiveMask, const bool bShownTick)
		{
			BlendPage.TargetSnapshot = BlendPage.TargetSnapshot ? BlendPage.TargetSnapshot : &TickPage.TickSnapshot;
			const uint64 NewlyBlended = TickPage.WrittenMask & LiveMask & ~BlendPage.BlendMask;
			if (NewlyBlended == 0)
			{
				return;
			}
			BlendPage.BlendMask |= NewlyBlended;
			uint64 ChangedMask = NewlyBlended;
			if constexpr (CSnapsValues<ComponentType>)
			{
				if (bShownTick)
				{
					ChangedMask &= Frame.DeletedEntities ? Frame.DeletedEntities->GetWordBits(TickPage.PageIndex) : 0;
				}
			}
			DirtyBits.OrWordSingleWriter(TickPage.PageIndex, ChangedMask);
			if (const uint64 Created = bCreatesComponents ? NewlyBlended & ~ValidBits.GetWordBits(TickPage.PageIndex) : 0)
			{
				CreatedBits.OrWordSingleWriter(TickPage.PageIndex, Created);
				if (bShownTick)
				{
					DirtyBits.ClearWordBitsSingleWriter(TickPage.PageIndex, Created);
				}
			}
		};
		// The pages a target tick wrote a live entity of, then each filled (marking, counting and filling measured faster than
		// adding the pages of a single target tick, which are in page order already)
		for (const FTickComponentState* const TickValues : TargetTicks)
		{
			for (const FTickValuePage& TickPage : TickValues->TickPages.PageEntries)
			{
				const uint64 LiveMask = Frame.LiveEntities ? Frame.LiveEntities->GetWordBits(TickPage.PageIndex) : AllPageEntities;
				if (TickPage.WrittenMask & LiveMask)
				{
					BlendPages.MarkListedPage(TickPage.PageIndex);
				}
			}
		}
		BlendPages.CountListedPages();
		for (int32 TargetIndex = 0; TargetIndex < TargetTicks.Num(); ++TargetIndex)
		{
			const bool bShownTick = TargetTickIndices[TargetIndex] <= ShownTick;
			for (const FTickValuePage& TickPage : TargetTicks[TargetIndex]->TickPages.PageEntries)
			{
				if (FBlendValuePage* const BlendPage = BlendPages.FindListedPage(TickPage.PageIndex))
				{
					const uint64 LiveMask = Frame.LiveEntities ? Frame.LiveEntities->GetWordBits(TickPage.PageIndex) : AllPageEntities;
					BlendTickPage(*BlendPage, TickPage, LiveMask, bShownTick);
				}
			}
		}
		if constexpr (CSnapsValues<ComponentType>)
		{
			// A snapping type's value between ticks is its newest write's, as BlendValuePage's snap gives: shown from the target
			// snapshot, no value copied. A component created after the lerp start shows its write; an entity deleted since, or
			// with no target value, its start.
			for (FBlendValuePage& BlendPage : BlendPages.PageEntries)
			{
				const uint64 DeletedMask = Frame.DeletedEntities ? Frame.DeletedEntities->GetWordBits(BlendPage.PageIndex) : 0;
				const uint64 CreatedMask = bCreatesComponents ? ~ValidBits.GetWordBits(BlendPage.PageIndex) : 0;
				BlendPage.TargetMask = BlendPage.BlendMask & BlendPage.TargetSnapshot->GetHeldMask() & (~DeletedMask | CreatedMask);
			}
		}
		else
		{
			// Each blended page: the blended entities' values only, a view of the frame's values
			int32 NumBlendValues = 0;
			for (const FBlendValuePage& BlendPage : BlendPages.PageEntries)
			{
				NumBlendValues += static_cast<int32>(FMath::CountBits64(BlendPage.BlendMask));
			}
			TValueDataArray<ComponentType>& BlendValues = BlendPages.GetPageValues();
			BlendValues.ReserveArrayValues(NumBlendValues);
			for (FBlendValuePage& BlendPage : BlendPages.PageEntries)
			{
				BlendPage.BlendView = BlendValues.TakeValueView(BlendPage.BlendMask);
			}

			// The pages side by side on workers, given enough values to share out
			ParallelForWork(BlendPages.PageEntries.Num(), NumBlendValues, [this, &Frame, bCreatesComponents](const int32 BlendSlot)
			{
				BlendValuePage(Frame, BlendSlot, bCreatesComponents);
			});
		}

		// The components created after the lerp start are Valid this frame, once blended from the lerp start's
		CreatedBits.ForEachSetWord([this](const int32 WordIndex, const uint64 Bits)
		{
			ValidBits.OrWordSingleWriter(WordIndex, Bits);
		});
	}

	template<typename EntityType, typename ComponentType>
	void TConsumerComponentState<EntityType, ComponentType>::BlendValuePage(const FConsumerReplayFrame& Frame, const int32 BlendSlot, const bool bCreatesComponents)
	{
		const FBlendValuePage& BlendPage = BlendPages.PageEntries[BlendSlot];
		const int32 PageIndex = BlendPage.PageIndex;
		const FValuePageView& BlendView = BlendPage.BlendView;
		const FValuePageSnapshot& Start = StartSnapshots[PageIndex];
		const FValuePageSnapshot& Target = *BlendPage.TargetSnapshot;
		const uint64 ValidMask = ValidBits.GetWordBits(PageIndex);
		const uint64 DeletedMask = Frame.DeletedEntities ? Frame.DeletedEntities->GetWordBits(PageIndex) : 0;
		if (BlendPage.BlendMask == AllPageEntities && DeletedMask == 0 && (!bCreatesComponents || ValidMask == AllPageEntities))
		{
			const ComponentType* const StartView = Start.FindWholeValues();
			const ComponentType* const TargetValues = Target.FindWholeValues();
			if (StartView && TargetValues)
			{
				// The whole page, view to view
				for (int32 LocalEntity = 0; LocalEntity < ValuePageSize; ++LocalEntity)
				{
					StateStreamInterpolate(Frame.InterpolateContext, BlendView.ViewValues[LocalEntity], StartView[LocalEntity], TargetValues[LocalEntity]);
				}
				return;
			}
		}
		for (uint64 Bits = BlendPage.BlendMask; Bits; Bits &= Bits - 1)
		{
			const int32 LocalEntity = static_cast<int32>(FMath::CountTrailingZeros64(Bits));
			const uint64 EntityBit = 1ull << LocalEntity;
			const ComponentType& StartValue = Start.GetEntityValue(LocalEntity, DefaultValue);

			// An entity dead since has no target value: it keeps its start value
			const ComponentType* const Written = Target.FindEntityValue(LocalEntity);
			const ComponentType& TargetValue = Written ? *Written : StartValue;
			ComponentType& Value = BlendView.GetWritableValue(LocalEntity);
			if (bCreatesComponents && (ValidMask & EntityBit) == 0)
			{
				Value = TargetValue;
			}
			else if (DeletedMask & EntityBit)
			{
				Value = StartValue;
			}
			else
			{
				StateStreamInterpolate(Frame.InterpolateContext, Value, StartValue, TargetValue);
			}
		}
	}
}
