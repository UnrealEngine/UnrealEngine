// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		/** Producer thread validator per lane id, kept in every build: FStreamWriteScope asks it whether to open a scope */
		FThreadValidator LaneProducerThreadValidators[MaxLanes] = {};

#if DO_CHECK
		/** Consumer thread validator per consumer type id */
		FThreadValidator ConsumerThreadValidators[MaxConsumerTypes] = {};
#endif

		/** Producer type name per lane id, for debug output */
		const char* ProducerTypeNames[MaxLanes] = {};

		/** Consumer type name per consumer type id, for debug output */
		const char* ConsumerTypeNames[MaxConsumerTypes] = {};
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

	uint32 RegisterProducerType(int32 LaneId, FThreadValidator ProducerThreadValidator, const char* TypeName)
	{
		checkf(LaneId >= 0 && static_cast<uint32>(LaneId) < MaxLanes, TEXT("Lane id %d exceeds MaxLanes (%u)"), LaneId, MaxLanes);

		FTypeIdRegistry& Registry = GetTypeIdRegistry();
		UE::TUniqueLock Lock(Registry.RegistryLock);
		Registry.LaneProducerThreadValidators[LaneId] = ProducerThreadValidator;
		Registry.ProducerTypeNames[LaneId] = TypeName;
		return static_cast<uint32>(LaneId);
	}

	const char* GetProducerTypeName(uint32 LaneId)
	{
		if (LaneId >= MaxLanes)
		{
			return nullptr;
		}
		FTypeIdRegistry& Registry = GetTypeIdRegistry();
		UE::TUniqueLock Lock(Registry.RegistryLock);
		return Registry.ProducerTypeNames[LaneId];
	}

	FThreadValidator GetProducerThreadValidator(uint32 LaneId)
	{
		if (LaneId < MaxLanes)
		{
			FTypeIdRegistry& Registry = GetTypeIdRegistry();
			UE::TUniqueLock Lock(Registry.RegistryLock);
			return Registry.LaneProducerThreadValidators[LaneId];
		}
		return nullptr;
	}

	uint32 RegisterConsumerType(int32 ConsumerTypeId, FThreadValidator ConsumerThreadValidator, const char* TypeName)
	{
		checkf(ConsumerTypeId >= 0 && static_cast<uint32>(ConsumerTypeId) < MaxConsumerTypes, TEXT("Consumer type id %d exceeds MaxConsumerTypes (%u) - raise the cap in StateStreamLane.h"), ConsumerTypeId, MaxConsumerTypes);

		FTypeIdRegistry& Registry = GetTypeIdRegistry();
		UE::TUniqueLock Lock(Registry.RegistryLock);
#if DO_CHECK
		Registry.ConsumerThreadValidators[ConsumerTypeId] = ConsumerThreadValidator;
#endif
		Registry.ConsumerTypeNames[ConsumerTypeId] = TypeName;
		return static_cast<uint32>(ConsumerTypeId);
	}

	const char* GetConsumerTypeName(uint32 ConsumerTypeId)
	{
		if (ConsumerTypeId >= MaxConsumerTypes)
		{
			return nullptr;
		}
		FTypeIdRegistry& Registry = GetTypeIdRegistry();
		UE::TUniqueLock Lock(Registry.RegistryLock);
		return Registry.ConsumerTypeNames[ConsumerTypeId];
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
