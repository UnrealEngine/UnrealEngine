// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "EntityStateStream.h"
#include "StateStreamDefinitions.h"
#include "StateStreamLane.h"
#include "StateStreamTypeId.h"
#include "Templates/SharedPointer.h"

#define UE_API STATESTREAM_API

namespace UE::StateStream
{
	/** Drives one lane's ticks. One producer per lane and one lane per stream keep every stream single-writer,
	 *  so a producer can run on any thread without locks. A declared stream is created when a consumer first
	 *  subscribes to it, so the producer writes only what something reads: until then GetStateStream is null. */
	class FStateStreamProducer
	{
	public:
		/** Claims ProducerLane's lane, which must be unclaimed. ProducerLane is passed by value only to name it,
		 *  since a constructor cannot take explicit template arguments. */
		template<typename ProducerLane>
		FStateStreamProducer(TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> InManager, ProducerLane)
			: FStateStreamProducer(MoveTemp(InManager), GetProducerTypeId<ProducerLane>())
		{
		}

		/** Releases the lane; its streams stay with the manager. The lane must NOT be mid-tick: closing a
		 *  tick needs a time only the owner knows, so the owner force-closes it before letting the producer go. */
		UE_API ~FStateStreamProducer();

		FStateStreamProducer(const FStateStreamProducer&) = delete;
		FStateStreamProducer& operator=(const FStateStreamProducer&) = delete;

		/** Open a tick on this lane's streams */
		UE_API void BeginProducerTick();

		/** Close this lane's tick at Time. Every lane must use the same clock (world time): a consumer
		 *  interpolates all its lanes at a single position. CloseMode changes nothing (see ETickCloseMode). */
		UE_API void EndProducerTick(StateStreamTime Time, ETickCloseMode CloseMode = ETickCloseMode::AllowFuse);

		/** True between BeginProducerTick and EndProducerTick. A single frame may open and close several ticks. */
		bool IsInTick() const { return bIsInTick; }

		/** Lane this producer drives. */
		uint32 GetLaneId() const { return LaneId; }

		/** The entity stream for EntityType, or null while no consumer reads it. Asserts if it belongs to another
		 *  lane, since writing through it would break the single-writer guarantee. */
		template<typename EntityType>
		TEntityStateStream<EntityType>* GetStateStream() const;

		/** Create an entity inside a tick, unless OutHandle already holds one. SourceTypeId and Mobility pick the id
		 *  partition (source 0 = none, see GetSourceTypeId and EEntityMobility). Released by TStateStreamHandle::ReleaseEntityData, which needs
		 *  no producer: removal must still work at teardown and for handles from another world's stream.
		 *  From closed (AutoRTFM) code the entity is minted at once and an abort removes it, see TStateStreamHandle. */
		template<typename EntityType>
		void CreateEntityData(TStateStreamHandle<EntityType>& OutHandle, EntityType&& EntityData, int32 SourceTypeId = 0,
			EEntityMobility Mobility = EEntityMobility::Static);

	private:
		/** See the typed constructor, which keeps setup code from passing a raw lane id. */
		UE_API FStateStreamProducer(TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> InManager, uint32 InLaneId);

		/** Manager owning the lane table and the state streams; must outlive every producer. */
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> Manager;

		/** Lane claimed by this producer, from GetProducerTypeId<ProducerType>(). */
		uint32 LaneId;

		/** See IsInTick */
		bool bIsInTick = false;
	};

	template<typename EntityType>
	TEntityStateStream<EntityType>* FStateStreamProducer::GetStateStream() const
	{
		TEntityStateStream<EntityType>* StateStream = static_cast<TEntityStateStream<EntityType>*>(
			Manager->GetStreamPointer(TEntityStateStream<EntityType>::Id));

		checkf(!StateStream || StateStream->GetLaneId() == LaneId,
			TEXT("%s belongs to lane %u, but was reached through the producer for lane %u"),
			EntityType::DebugName, StateStream->GetLaneId(), LaneId);

		return StateStream;
	}

	template<typename EntityType>
	void FStateStreamProducer::CreateEntityData(TStateStreamHandle<EntityType>& OutHandle, EntityType&& EntityData, int32 SourceTypeId,
		EEntityMobility Mobility)
	{
		if (OutHandle.IsHandleValid())
		{
			return;
		}

		if (AutoRTFM::IsClosed())
		{
			// The stream's locks and atomics are not transactional: the entity is minted in the open, the handle is
			// written in the closed so that an abort rolls it back, and the abort removes the entity again. The stream
			// takes a copy made in the open: an abort frees what the closed data allocated, which a moved value would share.
			TEntityStateStream<EntityType>* StateStream = nullptr;
			uint32 EntityIndex = 0;
			AutoRTFM::Open([&]()
			{
				StateStream = GetStateStream<EntityType>();
				if (StateStream)
				{
					TStateStreamHandle<EntityType> NewHandle = StateStream->TypedProducerProxy().AddEntityData(EntityType(EntityData), SourceTypeId, Mobility);
					EntityIndex = NewHandle.GetEntityIndex();
					NewHandle.DetachKeepingReference();
				}
			});

			if (StateStream)
			{
				OutHandle.AdoptOpenEntity(*StateStream, EntityIndex);
				AutoRTFM::OnAbort([StateStream, EntityIndex]()
				{
					StateStream->TypedProducerProxy().RemoveEntityData(EntityIndex);
					StateStream->ReleaseReference();
				});
			}
			return;
		}

		if (TEntityStateStream<EntityType>* StateStream = GetStateStream<EntityType>())
		{
			OutHandle = StateStream->TypedProducerProxy().AddEntityData(MoveTemp(EntityData), SourceTypeId, Mobility);
		}
	}
}

#undef UE_API
