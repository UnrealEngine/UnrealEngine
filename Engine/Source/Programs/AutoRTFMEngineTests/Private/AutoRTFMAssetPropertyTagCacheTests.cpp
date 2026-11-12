// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AssetPropertyTagCache.h"
#include "AutoRTFM/Testing.h"

TEST_CASE_NAMED(FAutoRTFMAssetPropertyTagCacheTests, "AutoRTFM.AssetPropertyTagCache", "[EngineFilter][ClientContext][ServerContext][CommandletContext][SupportsAutoRTFM]")
{
	AutoRTFM::Testing::Commit([]
	{
		CHECK(FAssetPropertyTagCache::Get().FindCacheForClass(FTopLevelAssetPath{}) == nullptr);
	});
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
