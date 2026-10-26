// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkinnedAssetCommon.h"
#include "Misc/AutomationTest.h"
#include "SkinningCacheEligibility.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRasterLODTest,
	"System.Renderer.SkinningCache.Eligibility.RasterLOD",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRasterLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const bool bIncluded = true;
	const bool bExcluded = false;
	const ESkinCacheUsage Usages[] = { ESkinCacheUsage::Auto, ESkinCacheUsage::Disabled, ESkinCacheUsage::Enabled };

	for (const ESkinCacheUsage AssetUsage : Usages)
	{
		for (const bool bIsIncludedByDefault : { bIncluded, bExcluded })
		{
			TestTrue(TEXT("Component Enabled wins over the asset and the default"), IsRasterCacheLOD(ESkinCacheUsage::Enabled, AssetUsage, bIsIncludedByDefault));
			TestFalse(TEXT("Component Disabled wins over the asset and the default"), IsRasterCacheLOD(ESkinCacheUsage::Disabled, AssetUsage, bIsIncludedByDefault));
		}
	}

	for (const bool bIsIncludedByDefault : { bIncluded, bExcluded })
	{
		TestTrue(TEXT("Component Auto: asset Enabled wins over the default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Enabled, bIsIncludedByDefault));
		TestFalse(TEXT("Component Auto: asset Disabled wins over the default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Disabled, bIsIncludedByDefault));
	}

	TestTrue(TEXT("Both Auto: inclusive default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Auto, bIncluded));
	TestFalse(TEXT("Both Auto: exclusive default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Auto, bExcluded));

	return true;
}

#endif
