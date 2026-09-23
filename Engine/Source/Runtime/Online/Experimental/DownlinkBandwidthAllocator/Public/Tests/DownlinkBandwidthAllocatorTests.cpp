// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "DownlinkBandwidthManager.h"
#include "Engine/GameInstance.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tests/DownlinkBandwidthAllocatorTestUtils.h"

// Automation tests for the downlink bandwidth allocator, Engine side.
//
// Uses FBandwidthAllocatorSubsystemHarness to create/destroy the Subsystem, and 
// FBandwidthAllocatorTestFixture to interface with the DownlinkBandwidthManager
// Currently contains only 2 tests to demonstrate how we can test both the Subsystem and the Manager

using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorSubsystemHarness;
using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestFixture;
using UE::DownlinkBandwidthAllocator::Tests::FServiceResponseData;

namespace DLBWTests
{
	inline constexpr EAutomationTestFlags DLBWTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	constexpr int32 InvalidServiceHandle = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWSubsystemCreatedOnGameInstance, "System.Engine.Online.DownlinkBandwidthAllocator.Subsystem.CreatedOnGameInstance", DLBWTests::DLBWTestFlags)

bool FDLBWSubsystemCreatedOnGameInstance::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorSubsystemHarness Harness(*this);

	UTEST_NOT_NULL("Harness built a game instance", Harness.GetGameInstance());

	UDownlinkBandwidthAllocatorSubsystem* Subsystem = Harness.GetSubsystem();
	UTEST_NOT_NULL("Harness built the allocator subsystem", Subsystem);

	UTEST_TRUE("Subsystem belongs to the game instance collection's base type", Subsystem->IsA(UGameInstanceSubsystem::StaticClass()));
	UTEST_EQUAL("Subsystem is outered to the harness game instance", Subsystem->GetGameInstance(), Harness.GetGameInstance());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWRegisteredServiceReceivesAllocation, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.RegisteredServiceReceivesAllocation", DLBWTests::DLBWTestFlags)

bool FDLBWRegisteredServiceReceivesAllocation::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	UE::BandwidthManager::FManagedServiceConfigurableData ServiceConfig;
	ServiceConfig.InGameplayPriority = UE::BandwidthManager::EBandwidthPriority::HighPriority;
	ServiceConfig.IdleGameplayPriority = UE::BandwidthManager::EBandwidthPriority::HighPriority;

	const UE::BandwidthManager::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.ReceivesAllocation"), ServiceConfig, true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	const int32 AllocationKbps = Fixture.GetServiceAllocationKbps(Handle);
	UTEST_TRUE("Active service received a positive allocation", AllocationKbps > 0);

	const FServiceResponseData* ResponseData = Fixture.GetServiceResponseData(Handle);
	UTEST_NOT_NULL("Service has response data", ResponseData);

	// After the Tick we should have performed an update
	UTEST_TRUE("Allocator notified the service", ResponseData->UpdateCount >= 1);
	// Check that the ResponseData passed via RegisterMonitoredService matches what the BandwidthAllocator distributed
	UTEST_EQUAL("Reported value matches the allocator state", ResponseData->LastAllocationKbps, AllocationKbps);

	return true;
}

#endif // WITH_AUTOMATION_TESTS
