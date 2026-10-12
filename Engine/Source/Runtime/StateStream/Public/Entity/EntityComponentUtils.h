// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Shared entity/component utilities (debug filters, enums, TFixedString, TComponentPayload, system interfaces).
// Every other Entity/ header includes it.

#include "StateStreamManager.h"
#include "StateStreamMath.h"
#include "StateStreamTypeId.h"
#include "UObject/NameTypes.h"

namespace UE::StateStream
{
	template<typename EntityType>
	class TEntityStateStream;

	namespace Private
	{
		template<typename EntityType>
		struct FProducerTick;

		template<typename EntityType>
		struct TConsumerProxy;

		template<typename EntityType>
		struct TProducerProxy;

		template<typename EntityType>
		struct TEntityArray;

		template<typename EntityType>
		struct TComponentInterface;

		template<typename EntityType, typename ComponentType>
		struct TComponentArray;

		/** First parameter type of a callable's operator(), so callers name the component type once.
		 *  Needs a CONCRETE parameter: a generic lambda (const auto&) fails to compile here. */
		template<typename T>
		struct TFirstArgType;

		template<typename Ret, typename Class, typename First, typename... Rest>
		struct TFirstArgType<Ret(Class::*)(First, Rest...) const>
		{
			using Type = std::decay_t<First>;
		};

		template<typename Ret, typename Class, typename First, typename... Rest>
		struct TFirstArgType<Ret(Class::*)(First, Rest...)>
		{
			using Type = std::decay_t<First>;
		};

		template<typename F>
		using TFirstArgOf = typename TFirstArgType<decltype(&std::decay_t<F>::operator())>::Type;

		/** Second parameter type of a callable's operator(). Consumer queries take the CONTEXT type from
		 *  here, which also yields the entity type (a context names it), so a caller states neither. */
		template<typename T>
		struct TSecondArgType;

		template<typename Ret, typename Class, typename First, typename Second, typename... Rest>
		struct TSecondArgType<Ret(Class::*)(First, Second, Rest...) const>
		{
			using Type = std::decay_t<Second>;
		};

		template<typename Ret, typename Class, typename First, typename Second, typename... Rest>
		struct TSecondArgType<Ret(Class::*)(First, Second, Rest...)>
		{
			using Type = std::decay_t<Second>;
		};

		template<typename F>
		using TSecondArgOf = typename TSecondArgType<decltype(&std::decay_t<F>::operator())>::Type;
	}

	/** Debug-only type filter: true unless r.StateStream.DebugEntityName narrows logging to a different
	 *  type. Compares pre-resolved FName ids (the cvar string is resolved on the game thread) so this is
	 *  safe on the render thread. Only ever reached behind a CanDebugStateStream() short-circuit. */
	template<typename EntityType>
	inline bool CanDebugType()
	{
		const uint64 FilterId = GetDebugEntityNameId();
		return FilterId == 0 || FilterId == FName(EntityType::DebugName).ToUnstableInt();
	}

	/** Debug-only entity filter: matches CanDebugType<EntityType>() and r.StateStream.DebugEntityIndex
	 *  (INDEX_NONE = all entities). */
	template<typename EntityType>
	inline bool CanDebugEntity(const uint32 EntityIndex)
	{
		if (!CanDebugType<EntityType>())
		{
			return false;
		}
		const int32 DebugIndex = GetDebugEntityIndex();
		return DebugIndex == INDEX_NONE || DebugIndex == static_cast<int32>(EntityIndex);
	}

	/** Tick slots of a stream. The producer proxy owns Current and Newest, the consumer proxy the others. */
	enum class EComponentTickType : uint8
	{
		Oldest, // consumer tick
		Current, // producer tick
		Newest, // producer tick
		Interpolated, // consumer tick
		Published, // consumer tick
		Num
	};

	namespace Private
	{
		/** Enum to pick which one of the combine method to use */
		enum class ETagCombineType : uint8
		{
			Equal,
			And,
			Or,
			Num
		};

		/** Enum to deal with the different component tag types */
		enum class EComponentTagType : uint8
		{
			Valid,
			Dirty,
			Num
		};

		/** Built-in per-entity tags (one bit per entity, transient per tick). Num is also the first dynamic
		 *  tag id: user-defined tag types get ids from GetTagTypeId starting there. */
		enum class EEntityTagType : uint8
		{
			Dirty,
			Created,
			Deleted,
			Num
		};

		/** Dense per-EntityType id for a user-defined tag type (any empty struct), assigned in first-use
		 *  order after the built-in EEntityTagType ids. */
		template<typename EntityType, typename TagType>
		FORCEINLINE int32 GetTagTypeId()
		{
			static const int32 Id = static_cast<int32>(EEntityTagType::Num) +
				BuildTypeId(static_cast<int32>(EKeyOffset::EntityTagOffset) + GetTypeHash<EntityType>(), GetTypeHash<TagType>());
			return Id;
		}
	}

	/** Helper to pass string literals as template parameters */
	template <uint32 N>
	struct TFixedString 
	{
		constexpr TFixedString(const char (&InStringChars)[N]) 
		{
			for (uint32 CharIndex = 0; CharIndex < N; ++CharIndex)
			{
				StringChars[CharIndex] = InStringChars[CharIndex];
			}
		}
		/** String chars to be used */
		char StringChars[N];
	};

	/** TComponentPayload gather various components and a unique name to be pass to state stream. Keyed by the
	 *  consumer type too, so the same name used for two consumer types makes two components with their own system. */
	template<TFixedString PayloadName, typename ConsumerType, typename... ComponentTypes>
	struct TComponentPayload
	{
		TComponentPayload() = default;
		explicit TComponentPayload(ComponentTypes... Args) : ComponentData(MoveTemp(Args)...) {}

		/** We can now retrieve the payload name at runtime for debugging! */
		static const char* GetDebugName() { return PayloadName.StringChars; }

		/** Helper function to unpack the tuple using an integer sequence */
		template<uint32... PayloadIndices>
		void InterpolateConsumerData(const FStateStreamInterpolateContext& Context,
			const TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& From,
			const TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& To, TIntegerSequence<uint32, PayloadIndices...>);

		/** Tuple of component data */
		TTuple<ComponentTypes...> ComponentData;
	};

	template<TFixedString PayloadName, typename ConsumerType, typename... ComponentTypes>
	template<uint32... PayloadIndices>
	void TComponentPayload<PayloadName,ConsumerType,ComponentTypes...>::InterpolateConsumerData(const FStateStreamInterpolateContext& Context,
		const TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& From, const TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& To,
												TIntegerSequence<uint32, PayloadIndices...>)
	{
		// C++17 Fold Expression: This magically expands to call StateStreamInterpolate 
		// for Get<0>, then Get<1>, then Get<2>, etc.
		(StateStreamInterpolate(Context, ComponentData.template Get<PayloadIndices>(), 
			From.ComponentData. template Get<PayloadIndices>(), To.ComponentData.template Get<PayloadIndices>()), ...);
	}
 
    /** * The global StateStreamInterpolate overload for our new variadic payload. 
     * It generates the index sequence and passes it to the helper.
     */
	template<TFixedString PayloadName, typename ConsumerType, typename... ComponentTypes>
	FORCEINLINE void StateStreamInterpolate(
		const FStateStreamInterpolateContext& Context,
		TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& Out,
		const TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& From,
		const TComponentPayload<PayloadName, ConsumerType, ComponentTypes...>& To)
    {
    	Out.InterpolateConsumerData(Context, From, To, TMakeIntegerSequence<uint32, sizeof...(ComponentTypes)>{} );
    }

	/** Base class for the system that will be executed per entity */
	template<typename EntityType>
	struct TSystemInterface
	{
		explicit TSystemInterface(uint32 InConsumerTypeId) : ConsumerTypeId(InConsumerTypeId) {}
		virtual ~TSystemInterface() = default;

		/** Execute the system function against one consumer's proxy */
		virtual void ExecuteSystemFunction(Private::TConsumerProxy<EntityType>& ConsumerProxy) {}

		/** Consumer type whose proxies run this system */
		const uint32 ConsumerTypeId;
	};

	/** Concrete query class for the system that will be executed per entity */
	template<typename EntityType, typename ComponentType, typename SystemType>
	struct TStateStreamSystem : TSystemInterface<EntityType>
	{
		using Super  = TSystemInterface<EntityType>;

		TStateStreamSystem(uint32 InConsumerTypeId, SystemType InputFunction)
		:	Super(InConsumerTypeId)
		,	SystemFunction(MoveTemp(InputFunction))
		{}
		/** Execute the system function against one consumer's proxy */
		virtual void ExecuteSystemFunction(Private::TConsumerProxy<EntityType>& ConsumerProxy) override;
		
	private :
		
		/** System function that will be executed */
		SystemType SystemFunction;
	};
	
	template<typename EntityType, typename ComponentType, typename SystemType>
	void TStateStreamSystem<EntityType,ComponentType,SystemType>::ExecuteSystemFunction(Private::TConsumerProxy<EntityType>& ConsumerProxy)
	{
		ConsumerProxy.template QueryComponents<ComponentType,SystemType>(SystemFunction);
	}
}
