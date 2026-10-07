// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateStreamTypeId.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Misc/AssertionMacros.h"
#include "StateStreamLane.h"

namespace UE::StateStream::Private
{
	struct FTypeIdRegistry
	{
		/** Guards every table below: type ids are built from static initializers on any thread */
		UE::FMutex RegistryLock;

		/** Ids handed out under one key. Keyed on the full 64-bit hashes: a combined hash could collide and
		 *  silently give a type another type's id. */
		struct FKeyIds
		{
			int32 NextId = 0;
			TMap<uint64, int32> ValueIds;
		};

		TMap<uint64, FKeyIds> KeyIds;

#if DO_CHECK
		/** Producer thread validator per lane id */
		FThreadValidator LaneProducerThreadValidators[MaxLanes] = {};

		/** Consumer thread validator per consumer type id */
		FThreadValidator ConsumerThreadValidators[MaxConsumerTypes] = {};
#endif
	};

	static FTypeIdRegistry& GetTypeIdRegistry()
	{
		static FTypeIdRegistry Registry;
		return Registry;
	}

	int32 BuildTypeId(uint64 KeyHash, uint64 ValueHash)
	{
		FTypeIdRegistry& Registry = GetTypeIdRegistry();

		UE::TUniqueLock Lock(Registry.RegistryLock);

		FTypeIdRegistry::FKeyIds& KeyIds = Registry.KeyIds.FindOrAdd(KeyHash);
		if (const int32* Existing = KeyIds.ValueIds.Find(ValueHash))
		{
			return *Existing;
		}

		const int32 AssignedId = KeyIds.NextId++;
		KeyIds.ValueIds.Add(ValueHash, AssignedId);
		return AssignedId;
	}

	uint32 RegisterProducerType(int32 LaneId, FThreadValidator ProducerThreadValidator)
	{
		checkf(LaneId >= 0 && static_cast<uint32>(LaneId) < MaxLanes, TEXT("Lane id %d exceeds MaxLanes (%u)"), LaneId, MaxLanes);

#if DO_CHECK
		FTypeIdRegistry& Registry = GetTypeIdRegistry();
		UE::TUniqueLock Lock(Registry.RegistryLock);
		Registry.LaneProducerThreadValidators[LaneId] = ProducerThreadValidator;
#endif
		return static_cast<uint32>(LaneId);
	}

	FThreadValidator GetProducerThreadValidator(uint32 LaneId)
	{
#if DO_CHECK
		if (LaneId < MaxLanes)
		{
			FTypeIdRegistry& Registry = GetTypeIdRegistry();
			UE::TUniqueLock Lock(Registry.RegistryLock);
			return Registry.LaneProducerThreadValidators[LaneId];
		}
#endif
		return nullptr;
	}

	uint32 RegisterConsumerType(int32 ConsumerTypeId, FThreadValidator ConsumerThreadValidator)
	{
		checkf(ConsumerTypeId >= 0 && static_cast<uint32>(ConsumerTypeId) < MaxConsumerTypes, TEXT("Consumer type id %d exceeds MaxConsumerTypes (%u) - raise the cap in StateStreamLane.h"), ConsumerTypeId, MaxConsumerTypes);

#if DO_CHECK
		FTypeIdRegistry& Registry = GetTypeIdRegistry();
		UE::TUniqueLock Lock(Registry.RegistryLock);
		Registry.ConsumerThreadValidators[ConsumerTypeId] = ConsumerThreadValidator;
#endif
		return static_cast<uint32>(ConsumerTypeId);
	}

	FThreadValidator GetConsumerThreadValidator(uint32 ConsumerTypeId)
	{
#if DO_CHECK
		if (ConsumerTypeId < MaxConsumerTypes)
		{
			FTypeIdRegistry& Registry = GetTypeIdRegistry();
			UE::TUniqueLock Lock(Registry.RegistryLock);
			return Registry.ConsumerThreadValidators[ConsumerTypeId];
		}
#endif
		return nullptr;
	}
}
