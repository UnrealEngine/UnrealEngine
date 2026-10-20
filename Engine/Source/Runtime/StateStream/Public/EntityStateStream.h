// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StateStreamInterface.h"
#include "StateStreamMath.h"
#include "StateStreamCreator.h"
#include "StateStreamDebugRenderer.h"
#include "Containers/StaticArray.h"
#include "Containers/StableSparseArray.h"
#include "Containers/ChunkedBitArray.h"
#include "Containers/PublishOncePtr.h"
#include "HAL/PlatformTLS.h"
#include "StateStreamManager.h"
#include "StateStreamTypeId.h"
#include "Templates/SharedPointer.h"

#include <tuple>

namespace UE::StateStream
{
	template<typename EntityType>
	class TEntityStateStream;
}

// The entity state stream building blocks, split by class. Each compiles on its own; this header
// is still the one to include.
#include "Entity/EntityComponentUtils.h"
#include "Entity/EntityComponentAccessor.h"
#include "Entity/EntityStreamHandle.h"
#include "Entity/EntityDataArray.h"
#include "Entity/ComponentDataArray.h"
#include "Entity/EntityProducerProxy.h"
#include "Entity/EntityConsumerProxy.h"
#include "Entity/ComponentConsumerIterator.h"
#include "Entity/ComponentQueryFilter.h"

namespace UE::StateStream
{
	/** Main scene entity state stream */
	template<typename EntityType>
	class TEntityStateStream : public IStateStream
	{
	public:

		/** Hard cap on component types per entity stream. The component and system arrays are presized to
		 *  it and never reallocate, which keeps the ModifyComponentArray fast path lock-free. */
		static constexpr int32 MaxComponentTypes = 256;

		/** Retained ticks at which the lane stops closing ticks and fuses later writes into the open one, which
		 *  bounds memory while the consumer stops advancing (normally single digits). */
		static constexpr int32 MaxRetainedTicks = 256;

		TEntityStateStream() = default;
		TEntityStateStream(const TEntityStateStream&) = delete;
		
		/** TypeId used to register the state stream. Dynamically initialized with no order guarantee against
		 *  other globals, so static initializers must call GetStaticStreamId instead. */
		static inline const uint32 Id = GetEntityTypeId<EntityType>();

		/** Same value as Id, safe to call from a static initializer */
		static uint32 GetStaticStreamId()
		{
			return GetEntityTypeId<EntityType>();
		}

		//~ Begin IStateStream interface (used by StateStreamManager)
		
		/** Get the debug name */
		virtual const TCHAR* GetDebugName() const override
		{
			return EntityType::DebugName;
		}
		
		/** Get the stream id */
		virtual uint32 GetStreamId() override
		{
			return Id;
		}

		/** Producer-side proxy, driven by the lane's producer */
		virtual IProducerProxy& GetProducerProxy() override
		{
			return ProducerProxy;
		}

		/** Consumer-side proxy of a consumer type, driven by the consumer of that type */
		virtual IConsumerProxy& GetConsumerProxy(uint32 ConsumerTypeId) override
		{
			return TypedConsumerProxy(ConsumerTypeId);
		}

		virtual void RetireConsumerProxy(uint32 ConsumerTypeId) override
		{
			check(ConsumerTypeId < Private::MaxConsumerTypes);
			if (Private::TConsumerProxy<EntityType>* Proxy = ConsumerProxies[ConsumerTypeId].Get())
			{
				Proxy->Retire();
			}
		}

		virtual int32 GetSlowestConsumerTypeId() const override
		{
			int32 SlowestConsumerTypeId = INDEX_NONE;
			uint32 OldestRetainedTickIndex = MAX_uint32;
			for (uint32 ConsumerTypeId = 0; ConsumerTypeId < Private::MaxConsumerTypes; ++ConsumerTypeId)
			{
				if (const Private::TConsumerProxy<EntityType>* Proxy = ConsumerProxies[ConsumerTypeId].Get())
				{
					if (Proxy->GetOldestRetainedTickIndex() < OldestRetainedTickIndex)
					{
						OldestRetainedTickIndex = Proxy->GetOldestRetainedTickIndex();
						SlowestConsumerTypeId = static_cast<int32>(ConsumerTypeId);
					}
				}
			}
			return SlowestConsumerTypeId;
		}
		//~ End IStateStream interface
		
	private : 
		
		friend struct TStateStreamHandle<EntityType>;
		friend struct Private::TProducerProxy<EntityType>;
		friend struct Private::TConsumerProxy<EntityType>;
		
		friend class FStateStreamProducer;
		friend class FStateStreamConsumer;

		/** Non-virtual producer proxy for the hot write path, checked against the threads its lane allows */
		Private::TProducerProxy<EntityType>& TypedProducerProxy()
		{
			ProducerProxy.CheckProducerThread();
			return ProducerProxy;
		}

		/** Non-virtual consumer proxy for the hot read path, created on first use: normally by the type's lane
		 *  reservation or claim (on the producer or consumer thread), else by its consumer. */
		Private::TConsumerProxy<EntityType>& TypedConsumerProxy(uint32 ConsumerTypeId)
		{
			check(ConsumerTypeId < Private::MaxConsumerTypes);
			Private::TPublishOncePtr<Private::TConsumerProxy<EntityType>>& ConsumerProxy = ConsumerProxies[ConsumerTypeId];
			if (Private::TConsumerProxy<EntityType>* Proxy = ConsumerProxy.Get())
			{
				return *Proxy;
			}
			return *ConsumerProxy.PublishOrGet(MakeUnique<Private::TConsumerProxy<EntityType>>(*this, ConsumerTypeId));
		}

		/** Oldest tick any consumer proxy still retains: the producer reclaims every tick below it. 0 while no
		 *  proxy exists or one has not collected yet, so nothing is reclaimed before a consumer has read the
		 *  chain. Retired proxies report MAX_uint32, so with only those left nothing is held back. Producer thread. */
		uint32 GetOldestRetainedTickIndex() const
		{
			uint32 OldestRetainedTickIndex = MAX_uint32;
			bool bHasConsumerProxy = false;
			for (const Private::TPublishOncePtr<Private::TConsumerProxy<EntityType>>& ConsumerProxy : ConsumerProxies)
			{
				if (const Private::TConsumerProxy<EntityType>* Proxy = ConsumerProxy.Get())
				{
					bHasConsumerProxy = true;
					OldestRetainedTickIndex = FMath::Min(OldestRetainedTickIndex, Proxy->GetOldestRetainedTickIndex());
				}
			}
			return bHasConsumerProxy ? OldestRetainedTickIndex : 0;
		}

		/** Producer proxy that will be used on the producer side */
		Private::TProducerProxy<EntityType> ProducerProxy{*this};

		/** One consumer proxy per consumer type, each interpolating for its own consumer */
		Private::TPublishOncePtr<Private::TConsumerProxy<EntityType>> ConsumerProxies[Private::MaxConsumerTypes];
	};
}

// Declares the producer the stream belongs to: only that producer's lane instantiates and ticks it.
// ProducerType is any empty struct (e.g. FGameProducerType in Engine).
#define REGISTER_ENTITY_STATE_STREAM(StreamName, EntityType, ProducerType) \
using F##StreamName##StateStream = UE::StateStream::TEntityStateStream<EntityType>; \
STATESTREAM_CREATOR_INSTANCE(F##StreamName##StateStream, ProducerType) \

#define DECLARE_COMPONENT_INTERPOLATED_MEMBERS(...) \
auto GetInterpolatedMembers() { return std::tie(__VA_ARGS__); } \
auto GetInterpolatedMembers() const { return std::tie(__VA_ARGS__); } \

#define DECLARE_ENTITY_REGISTERED_NAME(EntityName) \
static inline constexpr const TCHAR* DebugName = TEXT(#EntityName); \

#define DECLARE_STATE_STREAM_HANDLE(EntityType) \
public:\
using StateStreamHandleType = UE::StateStream::TStateStreamHandle<EntityType>;\
StateStreamHandleType& GetStateStreamHandle() { return StateStreamHandle; }\
const StateStreamHandleType& GetStateStreamHandle() const { return StateStreamHandle; }\
bool HasStateStreamHandle() const { return StateStreamHandle.IsHandleValid(); }\
protected:\
StateStreamHandleType StateStreamHandle;
