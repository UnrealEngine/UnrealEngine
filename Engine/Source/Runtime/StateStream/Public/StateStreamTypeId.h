// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreTypes.h"

namespace UE::StateStream
{
	/** True when the calling thread may write the streams of a lane (see GetProducerTypeId), or read them as a
	 *  consumer type (see GetConsumerTypeId) */
	using FThreadValidator = bool (*)();
}

namespace UE::StateStream::Private
{
	/** Build a dense type id from a key/value hash: ids count up from 0 per KeyHash */
	STATESTREAM_API int32 BuildTypeId(uint64 KeyHash, uint64 ValueHash);

	/** Record the producer thread validator of a newly created lane id, and return the id. Only kept with DO_CHECK. */
	STATESTREAM_API uint32 RegisterProducerType(int32 LaneId, FThreadValidator ProducerThreadValidator);

	/** Producer thread validator of a lane, or null when its producer type declares none */
	STATESTREAM_API FThreadValidator GetProducerThreadValidator(uint32 LaneId);

	/** Check a newly created consumer type id fits the presized consumer proxies, record its consumer thread
	 *  validator, and return it. The validator is only kept with DO_CHECK. */
	STATESTREAM_API uint32 RegisterConsumerType(int32 ConsumerTypeId, FThreadValidator ConsumerThreadValidator);

	/** Consumer thread validator of a consumer type, or null when it declares none */
	STATESTREAM_API FThreadValidator GetConsumerThreadValidator(uint32 ConsumerTypeId);

	template<typename ProducerType>
	constexpr FThreadValidator GetProducerTypeThreadValidator()
	{
		if constexpr (requires { ProducerType::IsProducerThread(); })
		{
			return &ProducerType::IsProducerThread;
		}
		else
		{
			return nullptr;
		}
	}

	template<typename ConsumerType>
	constexpr FThreadValidator GetConsumerTypeThreadValidator()
	{
		if constexpr (requires { ConsumerType::IsConsumerThread(); })
		{
			return &ConsumerType::IsConsumerThread;
		}
		else
		{
			return nullptr;
		}
	}

	/** 1. Compile-time FNV-1a 64-bit string hashing */
	constexpr uint64 HashStringFNV1a(const char* Str, uint64 Hash = 14695981039346656037ull)
	{
		return (*Str == '\0') ? Hash : HashStringFNV1a(Str + 1, (Hash ^ static_cast<uint64>(*Str)) * 1099511628211ull);
	}
	
	/** 2. Extract the string name of the type at compile-time */
	template <typename T>
	constexpr const char* GetTypeName()
	{
#if defined(_MSC_VER)
		return __FUNCSIG__;
#else 
		return __PRETTY_FUNCTION__;
#endif
	}

	/** 3. Generate a DLL-safe 64-bit integer from the type's spelling. Two types spelled the same hash the same
	 *  (e.g. same-named types in anonymous namespaces of different TUs) and share a type id, so entity,
	 *  component, tag, source, producer and consumer types need unique qualified names. */
	template <typename T>
	constexpr uint64 GetTypeHash()
	{
		return HashStringFNV1a(GetTypeName<T>());
	}
	
	/** Key offset to register the values */
	enum class EKeyOffset : uint8
	{
		EntityOffset = 0,
		SourceOffset = 1,
		ComponentOffset = 2,
		EntityTagOffset = 3,
		ProducerOffset = 4,
		ConsumerOffset = 5
	};
}

namespace UE::StateStream
{

template<typename EntityType, typename ComponentType>
FORCEINLINE int32 GetComponentTypeId()
{
	static const int32 Id =
		UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::ComponentOffset)+
			UE::StateStream::Private::GetTypeHash<EntityType>(),UE::StateStream::Private::GetTypeHash<ComponentType>());

	return Id;
}

template<typename EntityType>
FORCEINLINE int32 GetEntityTypeId()
{
	static const int32 Id =
		UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::EntityOffset),
			UE::StateStream::Private::GetTypeHash<EntityType>());

	return Id;
}

template<typename SourceType>
FORCEINLINE int32 GetSourceTypeId()
{
	// +1: source id 0 is reserved for "no source / default partition" (entities created without one)
	static const int32 Id = 1 +
		UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::SourceOffset),
			UE::StateStream::Private::GetTypeHash<SourceType>());

	return Id;
}

/** Dense id of the lane a producer type drives (ProducerType is any empty struct, e.g. FGameProducerType in
 *  Engine). Indexes the manager's presized lane table, so it must stay below MaxLanes. A producer type may
 *  declare static bool IsProducerThread() to say which threads may write its streams; without one, only the
 *  thread that opened the current tick may. */
template<typename ProducerType>
FORCEINLINE uint32 GetProducerTypeId()
{
	static const uint32 Id = UE::StateStream::Private::RegisterProducerType(
		UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::ProducerOffset),
			UE::StateStream::Private::GetTypeHash<ProducerType>()),
		UE::StateStream::Private::GetProducerTypeThreadValidator<ProducerType>());

	return Id;
}

/** Dense id of a consumer type (ConsumerType is any empty struct, e.g. FRenderConsumerType in Engine), and the
 *  consumer proxy slot its consumer reads on every stream. At most one consumer per type per manager. A consumer
 *  type may declare static bool IsConsumerThread() to say which threads may read through its consumer; without
 *  one, only the thread that opened the current consumer frame may read during it. */
template<typename ConsumerType>
FORCEINLINE uint32 GetConsumerTypeId()
{
	static const uint32 Id = UE::StateStream::Private::RegisterConsumerType(
		UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::ConsumerOffset),
			UE::StateStream::Private::GetTypeHash<ConsumerType>()),
		UE::StateStream::Private::GetConsumerTypeThreadValidator<ConsumerType>());

	return Id;
}

}
