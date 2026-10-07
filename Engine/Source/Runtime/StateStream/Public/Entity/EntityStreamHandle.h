// Copyright Epic Games, Inc. All Rights Reserved.
// HEADER_UNIT_SKIP - Internal to EntityStateStream.h (include that header instead; these siblings rely on its include order)
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header
// directly: it relies on the enums, debug helpers and sibling Entity headers that
// EntityStateStream.h provides in dependency order.

#include "StateStreamInterface.h"
#include "StateStreamTypeId.h"
#include "Entity/EntityComponentUtils.h"

namespace UE::StateStream
{
	/** Entity handle to know where the data are stored on a state stream */
	template<typename EntityType>
	struct TStateStreamHandle
	{
		TStateStreamHandle(IStateStream& Owner, const uint32 EntityIndex)
			: OwnerRawPtr(&Owner)
		{
			Owner.AddReference();
			SetEntityIndex(EntityIndex);
		}

		TStateStreamHandle() = default;

		/** Move-only: an entity has exactly one owning handle, so copying would let two owners race to
		 *  release the same entity. Pass by const reference to use an entity; move to transfer ownership. */
		TStateStreamHandle(const TStateStreamHandle&) = delete;
		TStateStreamHandle& operator=(const TStateStreamHandle&) = delete;

		TStateStreamHandle(TStateStreamHandle&& Other)
			: Id(Other.Id)
			, OwnerRawPtr(Other.OwnerRawPtr)
		{
			Other.OwnerRawPtr = nullptr;
			Other.Id = 0;
		}

		/** Assigning over a handle that still owns an entity is the same leak as destroying it: see ReleaseLeakedEntity */
		TStateStreamHandle& operator=(TStateStreamHandle&& Other)
		{
			if (this != &Other)
			{
				ReleaseLeakedEntity();
				ReleaseOwner();
				Id = Other.Id;
				OwnerRawPtr = Other.OwnerRawPtr;
				Other.OwnerRawPtr = nullptr;
				Other.Id = 0;
			}
			return *this;
		}

		/** Destroying a handle that still owns an entity is a leak: see ReleaseLeakedEntity */
		~TStateStreamHandle()
		{
			ReleaseLeakedEntity();
			ReleaseOwner();
		}

		/** True once the handle has been assigned an entity. Says nothing about the stream still being
		 *  alive or the entity still existing on it: see IsEntityValid for that. */
		bool IsHandleValid() const { return Id != 0; }

		/** Entity index + 1, or 0 when unassigned */
		uint32 GetHandleId() const { return Id; }

		/** Get the entity index */
		uint32 GetEntityIndex() const {return GetHandleId()-1;}

		/** Remove the entity from the stream and detach this handle, which ends its ownership */
		void ReleaseEntityData();

		/** Trigger a transient one-shot tag on this entity for the current tick, delivered exactly once
		 *  on the render side (QueryTaggedEntities / ForeachTaggedEntities / Filter::Tagged). */
		template<typename TagType>
		void TriggerTagData() const;

		/** Get the game entity data. Only in the tick that created the entity: consumers read entity data
		 *  lock-free once it is published, so per-tick data belongs in a component. */
		EntityType& ModifyEntityData() const;

		/** Get the game component data given a type */
		template<typename ComponentType>
		ComponentType& ModifyComponentData() const;

		/** Like ModifyComponentData but skips copying the previous tick's payload, for components rewritten every
		 *  tick (bone poses). The caller must assign every member: the slot may hold stale recycled data. */
		template<typename ComponentType>
		ComponentType& OverwriteComponentData() const;

		/** Preferred callable forms of the writes above: the type comes from the callable's (concrete, never
		 *  const auto&) first parameter, and an invalid handle or inaccessible stream (see GetStateStream) is a
		 *  no-op instead of a dereference. */
		template<typename FunctionType>
		void ModifyComponentData(const FunctionType& ModifyFunction) const;

		template<typename FunctionType>
		void OverwriteComponentData(const FunctionType& ModifyFunction) const;

		template<typename FunctionType>
		void ModifyEntityData(const FunctionType& ModifyFunction) const;

		/** Move a whole component value into the current tick. Rvalues only, so an lvalue is never moved
		 *  from behind the caller's back: pass MoveTemp(Value), or use ModifyComponentData to copy. */
		template<typename ComponentType>
		void SetComponentData(ComponentType&& ComponentData) const;

		/** The component as the producer last wrote it (open tick, else newest closed), or null. Unlike
		 *  ModifyComponentData it neither dirties the component nor claims a slot. */
		template<typename ComponentType>
		const ComponentType* ReadComponentData() const;

		/** Enqueue a query system to be executed later on, by the consumer of ConsumerType (see GetConsumerTypeId) */
		template<TFixedString PayloadName, typename ConsumerType, typename... AllArgs>
		void EnqueueQuerySystem(AllArgs&&... Args) const;

		/** Check if a component has been written on a producer tick (the open one by default). Consumer
		 *  code asks the consumer instead: it sees the consumed window, not the tick being built. */
		template<typename ComponentType, EComponentTickType TickType = EComponentTickType::Current>
		bool IsComponentDirty() const;

		/** Check if a component is valid on a producer tick (the open one by default) */
		template<typename ComponentType, EComponentTickType TickType = EComponentTickType::Current>
		bool IsComponentValid() const;
		
		/** Check if an entiy is valid */
		bool IsEntityValid() const;

		/** Get the state stream pointer: null when unassigned or when the stream's owner released it
		 *  (handles can outlive their manager at world teardown). */
		TEntityStateStream<EntityType>* GetStateStream() const;
		
	private:

		/** Private: only the stream mints entity ids, through the constructor */
		void SetEntityIndex(const uint32 EntityIndex) { Id = EntityIndex+1; }

		/** True while the stream is usable. Its memory outlives its owner, which disables handle access at world teardown. */
		bool CanAccessStream() const { return OwnerRawPtr && !OwnerRawPtr->IsHandleAccessDisabled(); }

		/** Drop this handle's reference, which frees a released stream once no handle is left */
		void ReleaseOwner()
		{
			if (OwnerRawPtr)
			{
				OwnerRawPtr->ReleaseReference();
				OwnerRawPtr = nullptr;
			}
		}

		/** Leak backstop: ensures when a live handle is dropped without ReleaseEntityData, then releases the
		 *  entity best effort. */
		void ReleaseLeakedEntity()
		{
			if (IsHandleValid() && CanAccessStream())
			{
				ensureAlwaysMsgf(false,
					TEXT("Entity handle leaked for %s (Id=%u): handle destroyed or overwritten without releasing the entity"),
					EntityType::DebugName, GetHandleId());

				// Virtual on purpose: naming TEntityStateStream in this always-instantiated function would
				// pull the stream template (and its dllimport static init) into modules not linking StateStream.
				OwnerRawPtr->GetProducerProxy().OnRemoveHandle(Id);
			}
		}

		/** Forget the stream without releasing the entity. Private: done by anyone but ReleaseEntityData,
		 *  it leaks the entity with no ensure to flag it. */
		void DetachWithoutRemoving() { ReleaseOwner(); Id = 0; }

		/** Entity index + 1, so that 0 means unassigned */
		uint32 Id = 0;

		/** Stream owning the entity, referenced so it stays in memory while this handle lives */
		IStateStream* OwnerRawPtr = nullptr;

		/** Execute a system function */
		template <typename FunctionType, typename... TupleTypes, uint32... PayloadIndices>
		static void ExecuteSystemFunction(FunctionType&& Function, const TTuple<TupleTypes...>& Tuple, TIntegerSequence<uint32, PayloadIndices...>);
		
		/** Pack variadic args into a component payload and build the system that will be executed at query time */
		template<TFixedString PayloadName, typename ConsumerType, int32 NumArgs, typename TupleType, uint32... PayloadIndices>
		void PackComponentPayload(TupleType&& ArgsTuple, TIntegerSequence<uint32, PayloadIndices...>) const;

		/** Set component data and store a system function to be executed  */
        template<TFixedString TagName, typename ConsumerType, typename ComponentType, typename FunctionType>
        void AddSystemFunction(const ComponentType& ComponentData, FunctionType&& SystemFunction) const;
	};

	template<typename EntityType>
	TEntityStateStream<EntityType>* TStateStreamHandle<EntityType>::GetStateStream() const
	{
		if (CanAccessStream())
		{
			return static_cast<TEntityStateStream<EntityType>*>(OwnerRawPtr);
		}
		return nullptr;
	}

	template<typename EntityType>
	bool TStateStreamHandle<EntityType>::IsEntityValid() const
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			return StateStream->TypedProducerProxy().IsEntityValid(*this);
		}
		return false;
	}

	template<typename EntityType>
	void TStateStreamHandle<EntityType>::ReleaseEntityData()
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			StateStream->TypedProducerProxy().RemoveEntityData(*this);
		}
		// Detach even when the stream died first: the release attempt ends this handle's ownership.
		DetachWithoutRemoving();
	}

	template<typename EntityType>
	template<typename TagType>
	void TStateStreamHandle<EntityType>::TriggerTagData() const
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			StateStream->TypedProducerProxy().template TriggerTagData<TagType>(*this);
		}
	}
	
	template<typename EntityType>
	template<typename ComponentType, EComponentTickType TickType>
	bool TStateStreamHandle<EntityType>::IsComponentDirty() const
	{
		// The consumer-side ticks are advanced and retired on the consumer thread
		static_assert(TickType == EComponentTickType::Current || TickType == EComponentTickType::Newest,
			"IsComponentDirty reads a producer tick: Current or Newest");

		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			if (const Private::FProducerTick<EntityType>* Tick = StateStream->TypedProducerProxy().template GetProducerTick<TickType>().GetReference())
			{
				// Lock-free: atomic mask reads on bucket-stable storage, safe against concurrent growth.
				return	StateStream->TypedProducerProxy().template HasComponentTag<ComponentType, Private::EComponentTagType::Valid>(*this, Tick->EntityAccessor) &&
						StateStream->TypedProducerProxy().template HasComponentTag<ComponentType, Private::EComponentTagType::Dirty>(*this, Tick->EntityAccessor);
			}
		}
		return false;
	}

	template<typename EntityType>
	template<typename ComponentType, EComponentTickType TickType>
	bool TStateStreamHandle<EntityType>::IsComponentValid() const
	{
		static_assert(TickType == EComponentTickType::Current || TickType == EComponentTickType::Newest,
			"IsComponentValid reads a producer tick: Current or Newest");

		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			if (const Private::FProducerTick<EntityType>* Tick = StateStream->TypedProducerProxy().template GetProducerTick<TickType>().GetReference())
			{
				// Lock-free: atomic mask read on bucket-stable storage, safe against concurrent growth.
				return StateStream->TypedProducerProxy().template HasComponentTag<ComponentType, Private::EComponentTagType::Valid>(*this, Tick->EntityAccessor);
			}
		}
		return false;
	}
	
	template<typename EntityType>
	EntityType& TStateStreamHandle<EntityType>::ModifyEntityData() const
	{
		TEntityStateStream<EntityType>* StateStream = GetStateStream();
		check(StateStream);
		return StateStream->TypedProducerProxy().ModifyEntityData(*this);
	}
	
	template<typename EntityType>
	template<typename ComponentType>
	ComponentType& TStateStreamHandle<EntityType>::ModifyComponentData() const
	{
		TEntityStateStream<EntityType>* StateStream = GetStateStream();
		check(StateStream);
		return StateStream->TypedProducerProxy().template ModifyComponentData<ComponentType>(*this);
	}

	template<typename EntityType>
	template<typename ComponentType>
	ComponentType& TStateStreamHandle<EntityType>::OverwriteComponentData() const
	{
		TEntityStateStream<EntityType>* StateStream = GetStateStream();
		check(StateStream);
		return StateStream->TypedProducerProxy().template OverwriteComponentData<ComponentType>(*this);
	}

	template<typename EntityType>
	template<typename FunctionType>
	void TStateStreamHandle<EntityType>::ModifyComponentData(const FunctionType& ModifyFunction) const
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			ModifyFunction(StateStream->TypedProducerProxy().template ModifyComponentData<Private::TFirstArgOf<FunctionType>>(*this));
		}
	}

	template<typename EntityType>
	template<typename FunctionType>
	void TStateStreamHandle<EntityType>::OverwriteComponentData(const FunctionType& ModifyFunction) const
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			ModifyFunction(StateStream->TypedProducerProxy().template OverwriteComponentData<Private::TFirstArgOf<FunctionType>>(*this));
		}
	}

	template<typename EntityType>
	template<typename FunctionType>
	void TStateStreamHandle<EntityType>::ModifyEntityData(const FunctionType& ModifyFunction) const
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			ModifyFunction(StateStream->TypedProducerProxy().ModifyEntityData(*this));
		}
	}

	template<typename EntityType>
	template<typename ComponentType>
	void TStateStreamHandle<EntityType>::SetComponentData(ComponentType&& ComponentData) const
	{
		static_assert(!std::is_lvalue_reference_v<ComponentType>,
			"SetComponentData moves from its argument: pass MoveTemp(Value), or use ModifyComponentData to copy");

		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			StateStream->TypedProducerProxy().template SetComponentData<ComponentType>(*this, MoveTemp(ComponentData));
		}
	}

	template<typename EntityType>
	template<typename ComponentType>
	const ComponentType* TStateStreamHandle<EntityType>::ReadComponentData() const
	{
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			return StateStream->TypedProducerProxy().template ReadComponentData<ComponentType>(*this);
		}
		return nullptr;
	}

	template<typename EntityType>
	template<TFixedString TagName, typename ConsumerType, typename ComponentType, typename FunctionType>
	void TStateStreamHandle<EntityType>::AddSystemFunction(const ComponentType& ComponentData, FunctionType&& SystemFunction) const
	{
		// No stream means no consumer reads it, so the query has nobody to run for.
		if (TEntityStateStream<EntityType>* StateStream = GetStateStream())
		{
			StateStream->TypedProducerProxy().template ModifyComponentData<ComponentType>(*this) = ComponentData;
			StateStream->TypedProducerProxy().template AddSystemFunction<ComponentType,FunctionType>(GetConsumerTypeId<ConsumerType>(), Forward<FunctionType>(SystemFunction));
		}
	}
	
	template<typename EntityType>
	template <typename FunctionType, typename... TupleTypes, uint32... PayloadIndices>
	void TStateStreamHandle<EntityType>::ExecuteSystemFunction(FunctionType&& Function, const TTuple<TupleTypes...>& Tuple, TIntegerSequence<uint32, PayloadIndices...>)
	{
		Function(Tuple.template Get<PayloadIndices>()...);
	}
	
	template<typename EntityType>
	template<TFixedString PayloadName, typename ConsumerType, int32 NumArgs, typename TupleType, uint32... PayloadIndices>
	void TStateStreamHandle<EntityType>::PackComponentPayload(TupleType&& ArgsTuple, TIntegerSequence<uint32, PayloadIndices...>) const
    {
    	// 1. Extract the very last argument (This is the Lambda)
    	auto&& InLambda = ArgsTuple.template Get<NumArgs - 1>();

    	// 2. Deduce the Payload type using the remaining indices
    	using FPayloadType = TComponentPayload<PayloadName, ConsumerType, std::decay_t<decltype(ArgsTuple.template Get<PayloadIndices>())>...>;

    	// 3. Construct the Payload, perfectly forwarding the data arguments
    	FPayloadType PayloadData(Forward<decltype(ArgsTuple.template Get<PayloadIndices>())>(ArgsTuple.template Get<PayloadIndices>())...);

    	// 4. Create the unpacking wrapper lambda
    	auto UnpackingLambda = [UserLambda = Forward<decltype(InLambda)>(InLambda)](const EntityType& EntityData, const FPayloadType& ComponentPayload, const int32 /*EntityIndex*/)
    	{
    		ExecuteSystemFunction([&](const auto&... UnpackedArgs)
    		{
    			UserLambda(EntityData, UnpackedArgs...);
    		}, ComponentPayload.ComponentData, TIntegerSequence<uint32, PayloadIndices...>{});
    	};
    	// 5. Enqueue the render function
    	AddSystemFunction<PayloadName, ConsumerType, FPayloadType>(PayloadData, MoveTemp(UnpackingLambda));
    }

	template<typename EntityType>
	template<TFixedString PayloadName, typename ConsumerType, typename... AllArgs>
	void TStateStreamHandle<EntityType>::EnqueueQuerySystem(AllArgs&&... Args) const
	{
		constexpr int32 NumArgs = sizeof...(AllArgs);
		static_assert(NumArgs > 0, "UpdateGenericPayload requires at least a lambda argument.");

		// Pack everything into a tuple, then pass an integer sequence representing all arguments EXCEPT the last one.
		PackComponentPayload<PayloadName, ConsumerType, NumArgs>(ForwardAsTuple(Forward<AllArgs>(Args)...), TMakeIntegerSequence<uint32, NumArgs - 1>{});
	}
}
