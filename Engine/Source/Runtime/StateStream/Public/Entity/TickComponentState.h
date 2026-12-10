// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.
// The values one tick holds of one component, and the lookups of a value across the retained ticks.

#include "Containers/ValueDataArray.h"
#include "Containers/ValuePageArray.h"
#include "Containers/ValuePageSnapshot.h"
#include "Entity/EntityTickUpdates.h"

namespace UE::StateStream::Private
{
	/** One component's values in one tick: the pages it touched, in page order, each as of the tick (see TValuePageSnapshot):
	 *  every page it wrote, and every page holding values the tick carried. A page's values are a view of the tick's write
	 *  values (the views the writers wrote in place) or close values (the pages whose values grew), over a base the tick
	 *  shares with the other snapshots listing it. Filled by the producer as the tick closes, immutable once published, let go of by
	 *  one thread: the producer's, or that of the last consumer holding it. */
	template<typename ComponentType>
	struct TTickComponentState final : public FTickBaseState
	{
		using FValuePageSnapshot = TValuePageSnapshot<ComponentType>;

		/** A page the tick touched: the entities it wrote (none for a page only carried), those given their first value, and the
		 *  page as of the tick. Zero-constructible. */
		struct FTickValuePage
		{
			int32 PageIndex = 0;
			uint64 WrittenMask = 0;
			uint64 AddedMask = 0;
			FValuePageSnapshot TickSnapshot;
		};

		//~ Begin FTickBaseState interface
		virtual void ResetForReuse() override;
		virtual uint64 GetAllocatedSize() const override;
		virtual uint64 GetValueSize() const override;
		virtual void OrEntityBits(FChunkedBitArray& Bits) const override;
		virtual bool IsEmpty() const override;
		//~ End FTickBaseState interface

		/** The tick's value of an entity, null when it wrote none */
		const ComponentType* FindEntityValue(const int32 EntityIndex) const;

		/** The pages touched; their values, the write values: laid out at open, before any page is listed, written in place, and
		 *  let go of as the tick retires (see TProducerComponentState::RetireTickValues) */
		TValuePageArray<FTickValuePage, ComponentType> TickPages;

		/** The values of the pages that grew (a spawn): emptied as the tick is pooled */
		TValueDataArray<ComponentType> CloseData;

		/** A join tick's entities holding a value of the component as of its close, null on another tick. A page's base may
		 *  still hold the value of an entity deleted since, whose index a new entity took: the joiner shows only these. */
		TUniquePtr<FChunkedBitArray> JoinValueBits;
	};

	/** A retained tick's values of a component, null when it holds none */
	template<typename ComponentType>
	const TTickComponentState<ComponentType>* FindTickState(const FRetainedTickRing& Ticks, const uint32 TickIndex, const uint32 ComponentTypeId);

	/** The value of an entity in the newest of the retained ticks after OlderTickIndex up to NewestTickIndex that wrote it, null
	 *  when none did */
	template<typename ComponentType>
	const ComponentType* FindNewestValue(const FRetainedTickRing& Ticks, const uint32 ComponentTypeId, const uint32 NewestTickIndex,
		const uint32 OlderTickIndex, const int32 EntityIndex);

	//~ TTickComponentState

	template<typename ComponentType>
	void TTickComponentState<ComponentType>::ResetForReuse()
	{
		// The references on the pages' bases let go of
		TickPages.ResetListedPages(true /*bTrimSlack*/);
		CloseData.EmptyArrayValues();
		JoinValueBits.Reset();
		NumValues = 0;
		NumAddedValues = 0;
	}

	template<typename ComponentType>
	uint64 TTickComponentState<ComponentType>::GetAllocatedSize() const
	{
		return sizeof(*this) + TickPages.GetAllocatedSize() + CloseData.GetAllocatedSize() + (JoinValueBits ? JoinValueBits->GetAllocatedSize() : 0);
	}

	template<typename ComponentType>
	uint64 TTickComponentState<ComponentType>::GetValueSize() const
	{
		return TickPages.GetPageValues().GetAllocatedSize() + CloseData.GetAllocatedSize();
	}

	template<typename ComponentType>
	bool TTickComponentState<ComponentType>::IsEmpty() const
	{
		return TickPages.PageEntries.IsEmpty();
	}

	template<typename ComponentType>
	void TTickComponentState<ComponentType>::OrEntityBits(FChunkedBitArray& Bits) const
	{
		for (const FTickValuePage& TickPage : TickPages.PageEntries)
		{
			if (TickPage.WrittenMask != 0 && TickPage.PageIndex < Bits.GetNumWords())
			{
				Bits.OrWordSingleWriter(TickPage.PageIndex, TickPage.WrittenMask);
			}
		}
	}

	template<typename ComponentType>
	const ComponentType* TTickComponentState<ComponentType>::FindEntityValue(const int32 EntityIndex) const
	{
		const FTickValuePage* const TickPage = TickPages.FindListedPage(EntityIndex >> ValuePageShift);
		const int32 LocalEntity = EntityIndex & (ValuePageSize - 1);
		return TickPage && (TickPage->WrittenMask & (1ull << LocalEntity)) ? TickPage->TickSnapshot.FindEntityValue(LocalEntity) : nullptr;
	}

	//~ Lookups

	template<typename ComponentType>
	const TTickComponentState<ComponentType>* FindTickState(const FRetainedTickRing& Ticks, const uint32 TickIndex, const uint32 ComponentTypeId)
	{
		return static_cast<const TTickComponentState<ComponentType>*>(Ticks.GetTickUpdates(TickIndex).FindComponentValues(ComponentTypeId));
	}

	template<typename ComponentType>
	const ComponentType* FindNewestValue(const FRetainedTickRing& Ticks, const uint32 ComponentTypeId, const uint32 NewestTickIndex,
		const uint32 OlderTickIndex, const int32 EntityIndex)
	{
		for (uint32 TickIndex = NewestTickIndex; TickIndex > OlderTickIndex; --TickIndex)
		{
			const TTickComponentState<ComponentType>* const TickValues = FindTickState<ComponentType>(Ticks, TickIndex, ComponentTypeId);
			if (const ComponentType* const Value = TickValues ? TickValues->FindEntityValue(EntityIndex) : nullptr)
			{
				return Value;
			}
		}
		return nullptr;
	}
}
