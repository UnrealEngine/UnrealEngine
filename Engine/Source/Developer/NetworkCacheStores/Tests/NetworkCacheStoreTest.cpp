// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "DerivedDataCache.h"
#include "DerivedDataCacheStoreTest.h"
#include "DerivedDataPrivate.h"
#include "Logging/StructuredLog.h"
#include "TestHarness.h"

namespace UE::DerivedData
{

TEST_CASE("DerivedData::NetworkCacheStores", "[DerivedData]")
{
	using namespace CacheStoreTest;

	SECTION("Zen")
	{
		FStringView Config = TEXTVIEW("(Local=(Type=Zen,Namespace=Test,Sandbox=Test,Flush=true))");
		TUniquePtr<ICache> Cache(CreateCache(Config));
		CHECKED_IF(Cache)
		{
			TestCacheValues(*Cache);
			// TODO: Zen needs to be fixed to work with no flags passed to these functions.
			TestCacheRecords(*Cache, ETestCacheRecordsFlags::SkipPutMissingData);
			TestPartialCacheRecords(*Cache, ETestPartialCacheRecordsFlags::SkipMetaDiff);
			TestCacheDeterminism(*Cache);
		}
	}

	SECTION("Zen Namespaced RPC Endpoint")
	{
		FStringView Config = TEXTVIEW("(Local=(Type=Zen,Namespace=Test,Sandbox=Test,Flush=true,NamespacedRpcEndpoint=true))");
		TUniquePtr<ICache> Cache(CreateCache(Config));
		CHECKED_IF(Cache)
		{
			TestCacheValues(*Cache);
			TestCacheRecords(*Cache, ETestCacheRecordsFlags::SkipPutMissingData);
			TestPartialCacheRecords(*Cache, ETestPartialCacheRecordsFlags::SkipMetaDiff);
			TestCacheDeterminism(*Cache);
		}
	}

	SECTION("Cloud")
	{
		FStringView Config = TEXTVIEW("(Cloud)");
		if (TUniquePtr<ICache> Cache{CreateCache(Config)})
		{
			TestCacheValues(*Cache, ETestCacheValuesFlags::SkipPutMissingData);
			TestCacheRecords(*Cache, ETestCacheRecordsFlags::SkipPutMissingData);
			// Skip the overwrite tests because they are not reliable due to the replication delay for the refs.
			TestCacheDeterminism(*Cache, ETestCacheDeterminismFlags::SkipOverwrite);
		}
		else
		{
			UE_LOGFMT(LogDerivedDataCache, Display, "Skipping test of Cloud cache store because it could not be created.");
		}
	}
}

// Disabled by default because the determinism tests are not reliable due to the replication delay for the refs.
// Everything here is tested by the preceding test case except for the overwrites in the determinism test.
TEST_CASE("DerivedData::CacheStore::Cloud", "[.][DerivedData]")
{
	using namespace CacheStoreTest;

	FStringView Config = TEXTVIEW("(Cloud)");
	if (TUniquePtr<ICache> Cache{CreateCache(Config)})
	{
		TestCacheValues(*Cache, ETestCacheValuesFlags::SkipPutMissingData);
		TestCacheRecords(*Cache, ETestCacheRecordsFlags::SkipPutMissingData);
		TestCacheDeterminism(*Cache, ETestCacheDeterminismFlags::UniqueByComputerName);
	}
	else
	{
		SKIP("Cloud cache store could not be created.");
	}
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
