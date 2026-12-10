// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Chaos/Adapters/CacheAdapter.h"
#include "Chaos/ChaosCache.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableComponentCacheAdapter.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// UE::Chaos::Deformable::FDeformableComponentCacheAdapter identity and playback gating

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentCacheAdapterGuidTest, "ChaosDeformable.Cache.ComponentAdapter.GuidIsValidAndStable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentCacheAdapterGuidTest::RunTest(const FString& Parameters)
{
	UE::Chaos::Deformable::FDeformableComponentCacheAdapter Adapter;

	// Regression: the guid was parsed inside checkSlow, which compiles out without DO_GUARD_SLOW and left non-Debug builds with a zero guid
	const FGuid Guid = Adapter.GetGuid();
	TestTrue(TEXT("Guid is valid"), Guid.IsValid());
	FGuid Expected;
	UTEST_TRUE(TEXT("Expected guid parses"), FGuid::Parse(TEXT("D1F0A5C8B49B4A38B79FE2C66E1D5B71"), Expected));
	TestTrue(TEXT("Guid matches"), Guid == Expected);
	TestTrue(TEXT("Guid is stable"), Adapter.GetGuid() == Guid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentCacheAdapterClassTest, "ChaosDeformable.Cache.ComponentAdapter.SupportsDeformableComponentClass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentCacheAdapterClassTest::RunTest(const FString& Parameters)
{
	UE::Chaos::Deformable::FDeformableComponentCacheAdapter Adapter;

	TestTrue(TEXT("Desired class"), Adapter.GetDesiredClass() == UDeformableComponent::StaticClass());
	TestTrue(TEXT("Deformable component supported directly"), Adapter.SupportsComponentClass(UDeformableComponent::StaticClass()) == Chaos::FComponentCacheAdapter::SupportType::Direct);
	TestTrue(TEXT("Static mesh component unsupported"), Adapter.SupportsComponentClass(UStaticMeshComponent::StaticClass()) == Chaos::FComponentCacheAdapter::SupportType::None);
	TestEqual(TEXT("Priority"), (int32)Adapter.GetPriority(), (int32)Chaos::FComponentCacheAdapter::EngineAdapterPriorityBegin);
	TestTrue(TEXT("Supports restart simulation"), Adapter.SupportsRestartSimulation());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentCacheAdapterPlaybackTest, "ChaosDeformable.Cache.ComponentAdapter.ValidForPlaybackGating",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentCacheAdapterPlaybackTest::RunTest(const FString& Parameters)
{
	UE::Chaos::Deformable::FDeformableComponentCacheAdapter Adapter;
	const TStrongObjectPtr<UDeformableComponent> Component(NewObject<UDeformableComponent>(GetTransientPackage()));
	const TStrongObjectPtr<UStaticMeshComponent> OtherComponent(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	const TStrongObjectPtr<UChaosCache> Cache(NewObject<UChaosCache>(GetTransientPackage()));

	TestFalse(TEXT("Other component class"), Adapter.ValidForPlayback(OtherComponent.Get(), Cache.Get()));
	TestFalse(TEXT("Null component"), Adapter.ValidForPlayback(nullptr, Cache.Get()));
#if !(USE_USD_SDK && DO_USD_CACHING)
	TestFalse(TEXT("Cache without channel curves"), Adapter.ValidForPlayback(Component.Get(), Cache.Get()));
	Cache->ChannelCurveToParticle.Add(0);
	TestTrue(TEXT("Cache with a channel curve"), Adapter.ValidForPlayback(Component.Get(), Cache.Get()));
#endif
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
