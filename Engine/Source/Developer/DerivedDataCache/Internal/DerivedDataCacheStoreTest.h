// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

#define UE_API DERIVEDDATACACHE_API

namespace UE::DerivedData { class ICache; }

namespace UE::DerivedData::CacheStoreTest
{

enum class ETestCacheValuesFlags : uint32
{
	None = 0,
	SkipPutMissingData = 1 << 0,
};

ENUM_CLASS_FLAGS(ETestCacheValuesFlags);

enum class ETestCacheRecordsFlags : uint32
{
	None = 0,
	SkipPutMissingData = 1 << 0,
};

ENUM_CLASS_FLAGS(ETestCacheRecordsFlags);

enum class ETestPartialCacheRecordsFlags : uint32
{
	None = 0,
	SkipMetaDiff = 1 << 0,
};

ENUM_CLASS_FLAGS(ETestPartialCacheRecordsFlags);

enum class ETestCacheDeterminismFlags : uint32
{
	None = 0,
	SkipOverwrite = 1 << 0,
	UniqueByComputerName = 1 << 1,
};

ENUM_CLASS_FLAGS(ETestCacheDeterminismFlags);

UE_API void TestCacheValues(ICache& Cache, ETestCacheValuesFlags Flags = ETestCacheValuesFlags::None, uint32 ValueCount = 4 * 1024 * 1024);
UE_API void TestCacheRecords(ICache& Cache, ETestCacheRecordsFlags Flags = ETestCacheRecordsFlags::None);
UE_API void TestPartialCacheRecords(ICache& Cache, ETestPartialCacheRecordsFlags Flags = ETestPartialCacheRecordsFlags::None);
UE_API void TestCacheDeterminism(ICache& Cache, ETestCacheDeterminismFlags Flags = ETestCacheDeterminismFlags::None);

} // UE::DerivedData::CacheStoreTest

#undef UE_API

#endif // WITH_LOW_LEVEL_TESTS
