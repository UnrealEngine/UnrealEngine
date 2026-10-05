// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_LOW_LEVEL_TESTS

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataValue.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "TestCacheStore.h"

namespace UE::DerivedData
{

ICacheEx* CreateCache();
ICacheEx* CreateCacheStoreHierarchy();

struct FCacheToTest
{
	const ANSICHAR* Name;
	ICacheEx* (*Create)();
};

inline constexpr FCacheToTest GCachesToTest[] =
{
	//{"Cache", &CreateCache},
	{"Hierarchy", &CreateCacheStoreHierarchy},
};

[[nodiscard]] inline FValue CreateTestValue(uint32 Value)
{
	return FValue::Compress(FSharedBuffer::MakeView(MakeMemoryView<uint32>({Value})));
}

/** Creates a value of consecutive uint32 values that start at FirstValue, which lets a chunk be checked by its offset. */
[[nodiscard]] inline FValue CreateIndexValue(uint32 FirstValue, uint32 ValueCount)
{
	FUniqueBuffer Buffer = FUniqueBuffer::Alloc(ValueCount * sizeof(uint32));
	uint32* Values = static_cast<uint32*>(Buffer.GetData());
	for (uint32 ValueIndex = 0; ValueIndex < ValueCount; ++ValueIndex)
	{
		Values[ValueIndex] = FirstValue + ValueIndex;
	}
	return FValue::Compress(Buffer.MoveToShared());
}

/** Returns whether the data is consecutive uint32 values that start at FirstValue. */
[[nodiscard]] inline bool IsIndexData(const FSharedBuffer& Data, uint32 FirstValue)
{
	const uint32* Values = static_cast<const uint32*>(Data.GetData());
	for (uint64 ValueIndex = 0, ValueCount = Data.GetSize() / sizeof(uint32); ValueIndex < ValueCount; ++ValueIndex)
	{
		if (Values[ValueIndex] != FirstValue + uint32(ValueIndex))
		{
			return false;
		}
	}
	return true;
}

/**
 * Returns the requests that the store received with an op that matches the predicate and that access
 * the type of data, or data of any type for None.
 */
template <typename PredicateType>
[[nodiscard]] inline TArray<FTestCacheStoreRequest> GetRequests(
	const ITestCacheStore& Store,
	const ECacheStoreRequestType Type,
	PredicateType&& Predicate)
{
	TArray<FTestCacheStoreRequest> Requests;
	for (const FTestCacheStoreRequest& Request : Store.GetStartedRequests())
	{
		if (Predicate(Request.Op) && (Type == ECacheStoreRequestType::None || Type == Request.Type))
		{
			Requests.Add(Request);
		}
	}
	return Requests;
}

/**
 * Returns the query-class requests that the store received, which are the requests that FCache started
 * with Query, Recover, or RecoverOrQuery, and the gets from the hierarchy.
 */
[[nodiscard]] inline TArray<FTestCacheStoreRequest> GetQueryRequests(
	const ITestCacheStore& Store,
	const ECacheStoreRequestType Type = ECacheStoreRequestType::None)
{
	return GetRequests(Store, Type, [](ECacheStoreOp Op) { return IsQueryOp(Op); });
}

/**
 * Returns the store-class requests that the store received, which are the requests that FCache started
 * with Store or Replicate, and the puts from the hierarchy.
 */
[[nodiscard]] inline TArray<FTestCacheStoreRequest> GetStoreRequests(
	const ITestCacheStore& Store,
	const ECacheStoreRequestType Type = ECacheStoreRequestType::None)
{
	return GetRequests(Store, Type, [](ECacheStoreOp Op) { return IsStoreOp(Op); });
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
