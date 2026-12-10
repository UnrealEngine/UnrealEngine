// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreTypes.h"

namespace UE::StateStream
{
	/** True when the calling thread may write the streams of a lane (see GetProducerTypeId), or read them as a
	 *  consumer type (see GetConsumerTypeId) */
	using FThreadValidator = bool (*)();

	class FStateStreamProducer;
	class IStateStream;
}

namespace UE::StateStream::Private
{
	/** Build a dense type id from a key/value hash: ids count up from 0 per KeyHash */
	STATESTREAM_API int32 BuildTypeId(uint64 KeyHash, uint64 ValueHash);

	/** Record the producer thread validator and the type name (a GetTypeName string) of a newly created lane id, and return the id */
	STATESTREAM_API uint32 RegisterProducerType(int32 LaneId, FThreadValidator ProducerThreadValidator, const char* TypeName);

	/** The type name of a lane's producer type (a GetTypeName string), null for a lane not created */
	STATESTREAM_API const char* GetProducerTypeName(uint32 LaneId);

	/** Producer thread validator of a lane, or null when its producer type declares none */
	STATESTREAM_API FThreadValidator GetProducerThreadValidator(uint32 LaneId);

#if DO_CHECK
	/** True when the calling thread holds an FProducerWriteScope on Producer, which lets it write its lane's streams. By producer, not
	 *  lane id: each manager (world) has its own producer on a lane. */
	STATESTREAM_API bool IsInWriteScope(const FStateStreamProducer* Producer);

	/** True when the calling thread holds an FProducerWriteScope on the producer of the lane StateStream is bound to */
	STATESTREAM_API bool IsInStreamWriteScope(const IStateStream& StateStream);
#endif

	/** Check a newly created consumer type id fits the presized consumer proxies, record its consumer thread validator
	 *  (only kept with DO_CHECK) and its type name (a GetTypeName string), and return it */
	STATESTREAM_API uint32 RegisterConsumerType(int32 ConsumerTypeId, FThreadValidator ConsumerThreadValidator, const char* TypeName);

	/** The type name of a consumer type (a GetTypeName string), null for a type not created */
	STATESTREAM_API const char* GetConsumerTypeName(uint32 ConsumerTypeId);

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

/** Source type id of a producer that is not a UObject (a Mass helper, a FastGeo component, a decal primitive). A UObject producer
 *  takes its class's, from GetClassTypeId(GetClass()), so a Blueprint subclass and its native parent share one. */
template<typename SourceType>
FORCEINLINE int32 GetSourceTypeId()
{
	static_assert(!requires { SourceType::StaticClass(); }, "A UObject producer takes its class's source type id: GetClassTypeId(GetClass())");

	// +1: source id 0 is reserved for "no source / default partition" (entities created without one)
	static const int32 Id = 1 +
		UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::SourceOffset),
			UE::StateStream::Private::GetTypeHash<SourceType>());

	return Id;
}

/** Source type id of a source only known at runtime (a UClass, say), from a hash of its name: the same hash always gives the
 *  same id. Ids are shared with GetSourceTypeId, so the hash must not collide with another source's. Takes the registry lock:
 *  cache the result on hot paths. */
FORCEINLINE int32 GetHashedSourceTypeId(const uint64 SourceHash)
{
	// +1: source id 0 is reserved for "no source / default partition", as in GetSourceTypeId
	return 1 + UE::StateStream::Private::BuildTypeId(static_cast<int32>(UE::StateStream::Private::EKeyOffset::SourceOffset), SourceHash);
}

/** How often an entity's components change, picked when it is created with its source type: a source's static and dynamic
 *  entities get their ids apart, so the value pages of the dynamic ones hold no static one, and a page of static ones stays one
 *  block shared by the producer, the ticks and the consumers. An entity keeps its ids when it changes behaviour. */
enum class EEntityMobility : uint8
{
	/** Written seldom after its creation, if ever */
	Static,

	/** Written most ticks */
	Dynamic,
};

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
		UE::StateStream::Private::GetProducerTypeThreadValidator<ProducerType>(),
		UE::StateStream::Private::GetTypeName<ProducerType>());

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
		UE::StateStream::Private::GetConsumerTypeThreadValidator<ConsumerType>(),
		UE::StateStream::Private::GetTypeName<ConsumerType>());

	return Id;
}

}
