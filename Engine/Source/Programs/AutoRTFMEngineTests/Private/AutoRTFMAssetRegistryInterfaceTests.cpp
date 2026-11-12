// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AssetRegistryInterface.h"

TEST_CASE_NAMED(FAutoRTFMAssetRegistryInterfaceFilteringTests, "AutoRTFM.AssetRegistryInterface.Filtering", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	CHECK(!UE::AssetRegistry::FFiltering::ShouldSkipAsset(FTopLevelAssetPath(), 0));
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
