// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/Async.h"
#include "Engine/CollisionProfile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodyInstance.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::CollisionProfileConcurrencyTests
{
	constexpr int32 NumReaderThreads = 4;
	constexpr double TestDurationSeconds = 5.0;

	struct FExpectedProfile
	{
		FName Name;
		ECollisionChannel ObjectType;
		ECollisionEnabled::Type CollisionEnabled;
		FCollisionResponseContainer ResponseToChannels;
		FName ObjectTypeChannelName;
		EObjectTypeQuery ObjectTypeQuery;
	};

	bool IsProfileConsistent(const UCollisionProfile& CollisionProfile, const FExpectedProfile& Expected, FBodyInstance& BodyInstance)
	{
		FCollisionResponseTemplate Template;
		if (!CollisionProfile.GetProfileTemplate(Expected.Name, Template)
			|| Template.Name != Expected.Name
			|| Template.ObjectType != Expected.ObjectType
			|| Template.CollisionEnabled != Expected.CollisionEnabled
			|| Template.ResponseToChannels != Expected.ResponseToChannels)
		{
			return false;
		}

		if (!CollisionProfile.ReadConfig(Expected.Name, BodyInstance)
			|| BodyInstance.GetObjectType() != Expected.ObjectType
			|| BodyInstance.GetCollisionEnabled(false) != Expected.CollisionEnabled
			|| BodyInstance.GetResponseToChannels() != Expected.ResponseToChannels)
		{
			return false;
		}

		FName ChannelName = Expected.ObjectTypeChannelName;
		return CollisionProfile.ReturnChannelNameFromContainerIndex(Expected.ObjectType) == Expected.ObjectTypeChannelName
			&& CollisionProfile.ReturnContainerIndexFromChannelName(ChannelName) == static_cast<int32>(Expected.ObjectType)
			&& CollisionProfile.ConvertToObjectType(Expected.ObjectType) == Expected.ObjectTypeQuery;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCollisionProfileConcurrentReloadTest, "System.Engine.Collision.CollisionProfile.ConcurrentReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::StressFilter)

bool FCollisionProfileConcurrentReloadTest::RunTest(const FString& Parameters)
{
	// Looks up profiles on reader threads, as FBodyInstance does during async loading, while the game thread reloads
	// the collision profile CDO's config, as GameFeaturePlugin activation does through ReloadObjectsFromModifiedConfigSections.
	// The reload re-imports the globalconfig arrays in place, so unprotected readers can observe them empty, partially
	// built or mid-reallocation. Expects every lookup to see consistent data.
	using namespace UE::CollisionProfileConcurrencyTests;
	// Without multithreading, Async runs each reader inline on this thread and the reader loop never ends.
	if (!FPlatformProcess::SupportsMultithreading())
	{
		AddInfo(TEXT("Skipped: requires multithreading"));
		return true;
	}
	UCollisionProfile* CollisionProfile = UCollisionProfile::Get();
	TArray<FExpectedProfile> ExpectedProfiles;
	for (int32 ProfileIndex = 0; ProfileIndex < CollisionProfile->GetNumOfProfiles(); ++ProfileIndex)
	{
		const FCollisionResponseTemplate* Template = CollisionProfile->GetProfileByIndex(ProfileIndex);
		ExpectedProfiles.Add({ Template->Name, Template->ObjectType, Template->CollisionEnabled, Template->ResponseToChannels,
			CollisionProfile->ReturnChannelNameFromContainerIndex(Template->ObjectType), CollisionProfile->ConvertToObjectType(Template->ObjectType) });
	}
	if (!TestTrue(TEXT("Collision profiles are configured"), ExpectedProfiles.Num() > 0))
	{
		return false;
	}
	std::atomic<bool> bStopReaders = false;
	std::atomic<int64> NumLookups = 0;
	std::atomic<int64> NumInconsistentLookups = 0;
	TArray<TFuture<void>> Readers;
	for (int32 ReaderIndex = 0; ReaderIndex < NumReaderThreads; ++ReaderIndex)
	{
		Readers.Add(Async(EAsyncExecution::Thread,
			[CollisionProfile, &ExpectedProfiles, &bStopReaders, &NumLookups, &NumInconsistentLookups]()
			{
				FBodyInstance BodyInstance;
				while (!bStopReaders.load(std::memory_order_relaxed))
				{
					for (const FExpectedProfile& Expected : ExpectedProfiles)
					{
						if (!IsProfileConsistent(*CollisionProfile, Expected, BodyInstance))
						{
							NumInconsistentLookups.fetch_add(1, std::memory_order_relaxed);
						}
						NumLookups.fetch_add(1, std::memory_order_relaxed);
					}
				}
			}));
	}

	// Same flags ReloadObjectsFromModifiedConfigSections uses; ReloadConfig would additionally fire editor change events.
	int32 NumReloads = 0;
	const double EndTime = FPlatformTime::Seconds() + TestDurationSeconds;
	while (FPlatformTime::Seconds() < EndTime)
	{
		CollisionProfile->LoadConfig(nullptr, nullptr, UE::LCPF_ReloadingConfigData | UE::LCPF_ReadParentSections);
		++NumReloads;
	}
	bStopReaders = true;
	for (TFuture<void>& Reader : Readers)
	{
		Reader.Wait();
	}

	AddInfo(FString::Printf(TEXT("%d reloads, %lld lookups, %lld inconsistent"), NumReloads, NumLookups.load(), NumInconsistentLookups.load()));

	TestTrue(TEXT("Reader threads performed lookups during the reloads"), NumLookups.load() > 0);
	TestEqual(TEXT("Lookups with missing or wrong data during concurrent reload"), NumInconsistentLookups.load(), int64(0));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
