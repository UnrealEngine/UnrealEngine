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
// The Reactive tests drive the Reactive Gameplay Protection windows directly through FDownlinkBandwidthManagerTestAccessor

using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorSubsystemHarness;
using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestConfig;
using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestFixture;
using UE::DownlinkBandwidthAllocator::Tests::FDownlinkBandwidthManagerTestAccessor;
using UE::DownlinkBandwidthAllocator::Tests::FServiceResponseData;
using UE::DownlinkBandwidthAllocator::Tests::CompleteReactiveWindow;
using UE::DownlinkBandwidthAllocator::Tests::SetReactiveBandwidthUsageKbps;

namespace DLBWTests
{
	inline constexpr EAutomationTestFlags DLBWTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	constexpr int32 InvalidServiceHandle = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;

	using EProbeDirection = UE::BandwidthManager::EReactiveGameplayProtectionProbeStateDirection;

	// With the default 10 segments, 4000 Kbps lowest segment and exponent of 2, this gives ratings from 4000 to 40000 Kbps
	constexpr int32 ReactiveCapKbps = 40000;

	// Window timestamps must be positive to count towards the best window
	constexpr double ReactiveStartTime = 100.0;

	FBandwidthAllocatorTestConfig MakeReactiveConfig(bool bInGameplay = false)
	{
		FBandwidthAllocatorTestConfig Config;
		Config.DynamicConfig.EnableReactiveGameplayProtection = true;
		Config.DynamicConfig.ReactiveGameplayWindowTimeSeconds = 1.0f;
		Config.bInGameplay = bInGameplay;
		return Config;
	}

	// Builds the ratings, and sets a bandwidth usage well above the almost-zero threshold so only ping and packet loss drive the decision
	void PrepareReactiveManager(double UsageKbps = 20000.0)
	{
		FDownlinkBandwidthManagerTestAccessor::SetIncomingBandwidthCap(ReactiveCapKbps);
		SetReactiveBandwidthUsageKbps(UsageKbps);
	}

	// Completes a baseline window, sets the probe state, then completes one window that the manager compares against the baseline
	void RunReactiveDecision(EProbeDirection StartDirection, int32 StartSegment, float BaselinePing, float BaselinePacketLoss, float Ping, float PacketLoss)
	{
		double Time = ReactiveStartTime;
		CompleteReactiveWindow(Time, BaselinePing, BaselinePacketLoss);
		FDownlinkBandwidthManagerTestAccessor::SetProbeState(StartSegment, StartDirection);
		CompleteReactiveWindow(Time, Ping, PacketLoss);
	}

	int32 AsInt(EProbeDirection Direction)
	{
		return static_cast<int32>(Direction);
	}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveFirstWindowSkipsDecision, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.FirstWindowSkipsDecision", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveFirstWindowSkipsDecision::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	FDownlinkBandwidthManagerTestAccessor::SetProbeState(5, EProbeDirection::IncreasingBandwidth);

	double Time = DLBWTests::ReactiveStartTime;
	CompleteReactiveWindow(Time, 50.0f, 0.0f);

	UTEST_NOT_NULL("The first window completed", FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow());
	UTEST_EQUAL("Rating is unchanged", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 5);
	UTEST_EQUAL("Direction is unchanged", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::IncreasingBandwidth));
	UTEST_EQUAL("Limit is the current rating", static_cast<int32>(FDownlinkBandwidthManagerTestAccessor::GetReactiveLimitKbps()), FDownlinkBandwidthManagerTestAccessor::GetRatingThresholds()[5]);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingDecreasesWhenPingIsWorse, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.RatingDecreasesWhenPingIsWorse", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingDecreasesWhenPingIsWorse::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 50.0f, 0.0f, 100.0f, 0.0f);

	UTEST_EQUAL("Rating drops one segment", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 4);
	UTEST_EQUAL("Direction is decreasing", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::DecreasingBandwidth));
	UTEST_EQUAL("Limit follows the new rating", static_cast<int32>(FDownlinkBandwidthManagerTestAccessor::GetReactiveLimitKbps()), FDownlinkBandwidthManagerTestAccessor::GetRatingThresholds()[4]);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactivePacketLossWorseOverridesBetterPing, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.PacketLossWorseOverridesBetterPing", DLBWTests::DLBWTestFlags)

bool FDLBWReactivePacketLossWorseOverridesBetterPing::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 100.0f, 0.0f, 50.0f, 0.2f);

	UTEST_EQUAL("Rating drops one segment", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 4);
	UTEST_EQUAL("Direction is decreasing", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::DecreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingKeepsDecreasingWhilstPingIsBetter, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.RatingKeepsDecreasingWhilstPingIsBetter", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingKeepsDecreasingWhilstPingIsBetter::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	DLBWTests::RunReactiveDecision(EProbeDirection::DecreasingBandwidth, 5, 100.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating drops one segment", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 4);
	UTEST_EQUAL("Direction is decreasing", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::DecreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingIncreasesIfHoldingAndPingIsBetter, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.RatingIncreasesIfHoldingAndPingIsBetter", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingIncreasesIfHoldingAndPingIsBetter::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 100.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating rises one segment", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 6);
	UTEST_EQUAL("Direction is increasing", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::IncreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingHoldsIfPreviouslyDecreasingAndPingIsEqual, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.RatingHoldsIfPreviouslyDecreasingAndPingIsEqual", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingHoldsIfPreviouslyDecreasingAndPingIsEqual::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	DLBWTests::RunReactiveDecision(EProbeDirection::DecreasingBandwidth, 5, 50.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating is unchanged", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 5);
	UTEST_EQUAL("Direction is holding", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingIncreasesIfPreviouslyHoldingAndPingIsEqual, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.RatingIncreasesIfPreviouslyHoldingAndPingIsEqual", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingIncreasesIfPreviouslyHoldingAndPingIsEqual::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 50.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating rises one segment", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 6);
	UTEST_EQUAL("Direction is increasing", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::IncreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveUsageAlmostZeroHolds, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.UsageAlmostZeroHolds", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveUsageAlmostZeroHolds::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());

	// Below half of the lowest rating, which counts as almost zero
	DLBWTests::PrepareReactiveManager(500.0);

	DLBWTests::RunReactiveDecision(EProbeDirection::DecreasingBandwidth, 5, 50.0f, 0.0f, 100.0f, 0.0f);

	UTEST_EQUAL("Rating is unchanged even though ping is worse", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 5);
	UTEST_EQUAL("Direction is holding", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveClampsAtLowestAndHighestRating, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.ClampsAtLowestAndHighestRating", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveClampsAtLowestAndHighestRating::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveManager();

	const int32 HighestRating = FDownlinkBandwidthManagerTestAccessor::GetRatingThresholds().Num() - 1;

	double Time = DLBWTests::ReactiveStartTime;
	CompleteReactiveWindow(Time, 100.0f, 0.0f);

	FDownlinkBandwidthManagerTestAccessor::SetProbeState(0, EProbeDirection::DecreasingBandwidth);
	CompleteReactiveWindow(Time, 150.0f, 0.0f);

	UTEST_EQUAL("Rating stays at the lowest rating", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), 0);
	UTEST_EQUAL("Direction is holding at the lowest rating", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	// Lower than every window so far, so the quality is better
	FDownlinkBandwidthManagerTestAccessor::SetProbeState(HighestRating, EProbeDirection::HoldingBandwidth);
	CompleteReactiveWindow(Time, 30.0f, 0.0f);

	UTEST_EQUAL("Rating stays at the highest rating", FDownlinkBandwidthManagerTestAccessor::GetRatingSegment(), HighestRating);
	UTEST_EQUAL("Direction is holding at the highest rating", DLBWTests::AsInt(FDownlinkBandwidthManagerTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveDynamicConfigOverridesCVars, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.DynamicConfigOverridesCVars", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveDynamicConfigOverridesCVars::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestConfig Config;
	Config.DynamicConfig.EnableReactiveGameplayProtection = true;
	Config.DynamicConfig.ReactiveGameplayNumRatingSegments = 5;

	FBandwidthAllocatorTestFixture Fixture(*this, Config);
	Fixture.SetCVar(TEXT("net.DLBW.ReactiveGameplayNumRatingSegments"), TEXT("8"));
	Fixture.SetCVar(TEXT("net.DLBW.ReactiveGameplayWindowCount"), TEXT("3"));

	FDownlinkBandwidthManagerTestAccessor::UpdateDefinedConfigFromCVars();
	FDownlinkBandwidthManagerTestAccessor::UpdateDefinedConfigFromDynamicConfig();

	const FBandwidthAllocatorDefinedConfig& DefinedConfig = FDownlinkBandwidthManagerTestAccessor::GetDefinedConfig();
	UTEST_TRUE("Dynamic config enables the feature", DefinedConfig.EnableReactiveGameplayProtection);
	UTEST_EQUAL("Dynamic config overrides the segment count", DefinedConfig.ReactiveGameplayNumRatingSegments, 5);
	UTEST_EQUAL("Unset dynamic values keep the console variable", DefinedConfig.ReactiveGameplayWindowCount, 3);
	UTEST_EQUAL("Ratings are rebuilt from the dynamic segment count", FDownlinkBandwidthManagerTestAccessor::GetRatingThresholds().Num(), 5);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveTelemetryReportsRatingStats, "System.Engine.Online.DownlinkBandwidthAllocator.Manager.Reactive.TelemetryReportsRatingStats", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveTelemetryReportsRatingStats::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig(true));
	DLBWTests::PrepareReactiveManager(3000.0);

	const TArray<int32>& Thresholds = FDownlinkBandwidthManagerTestAccessor::GetRatingThresholds();
	FDownlinkBandwidthManagerTestAccessor::SetProbeState(2, EProbeDirection::DecreasingBandwidth);

	// Each window has worse ping than the last, so the rating steps down from 2 and then holds at 0.
	// The first window has no target rating, so telemetry counts the four windows after it, with targets 2, 1, 0 and 0.
	double Time = DLBWTests::ReactiveStartTime;
	CompleteReactiveWindow(Time, 50.0f, 0.0f);

	// Every window except the low usage one has worse quality and decides to step down, including the last one, which is already at rating 0
	TArray<float> CountedPingDiffs;
	TArray<float> WorseQualityPings;
	CompleteReactiveWindow(Time, 70.0f, 0.0f);
	CountedPingDiffs.Add(FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPingDiff);
	WorseQualityPings.Add(FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPing);
	CompleteReactiveWindow(Time, 90.0f, 0.0f);
	CountedPingDiffs.Add(FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPingDiff);
	WorseQualityPings.Add(FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPing);

	// Below 10% of the 4000 Kbps target, so this window counts as low usage and its ping diff is excluded.
	// It is also below the almost-zero threshold, so the decision holds instead of stepping down.
	SetReactiveBandwidthUsageKbps(100.0);
	CompleteReactiveWindow(Time, 110.0f, 0.0f);
	const float ExcludedPingDiff = FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPingDiff;
	const float LowUsagePing = FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPing;

	SetReactiveBandwidthUsageKbps(3000.0);
	CompleteReactiveWindow(Time, 130.0f, 0.0f);
	CountedPingDiffs.Add(FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPingDiff);
	WorseQualityPings.Add(FDownlinkBandwidthManagerTestAccessor::GetPreviousWindow()->AvgPing);

	const FBandwidthAllocatorTelemetry Telemetry = FDownlinkBandwidthManagerTestAccessor::GetTelemetrySnapshot();

	const double TargetKbpsSum = static_cast<double>(Thresholds[2]) + Thresholds[1] + Thresholds[0] + Thresholds[0];
	const float ExpectedPingDiff = (CountedPingDiffs[0] + CountedPingDiffs[1] + CountedPingDiffs[2]) / 3.0f;
	const float ExpectedWorseQualityPing = (WorseQualityPings[0] + WorseQualityPings[1] + WorseQualityPings[2]) / 3.0f;

	UTEST_TRUE("Telemetry reports the feature as enabled", Telemetry.bIsReactiveGameplayProtectionEnabled);
	UTEST_EQUAL("Four windows had a target rating", Telemetry.ReactiveWindowCount, 4);
	UTEST_EQUAL("Average target bandwidth", Telemetry.ReactiveAverageTargetBandwidthKbps, static_cast<int32>(TargetKbpsSum / 4.0));
	UTEST_EQUAL_TOLERANCE("Average target as a percentage of the cap", Telemetry.ReactiveAverageTargetCapPercentage, static_cast<float>(TargetKbpsSum / 4.0 / DLBWTests::ReactiveCapKbps * 100.0), 0.01f);
	UTEST_EQUAL_TOLERANCE("Half the windows were at the lowest rating", Telemetry.ReactivePercentageTimeAtMinRating, 50.0f, 0.01f);
	UTEST_EQUAL_TOLERANCE("No window was at the highest rating", Telemetry.ReactivePercentageTimeAtMaxRating, 0.0f, 0.01f);
	UTEST_EQUAL("The lowest rating had the most windows", Telemetry.ReactiveMostCommonRating, 0);
	UTEST_EQUAL_TOLERANCE("Ping diff averages only the windows with enough bandwidth usage", Telemetry.ReactiveAveragePingDiffMs, ExpectedPingDiff, 0.01f);
	UTEST_FALSE("The excluded window would have changed the average", FMath::IsNearlyEqual((CountedPingDiffs[0] + CountedPingDiffs[1] + CountedPingDiffs[2] + ExcludedPingDiff) / 4.0f, ExpectedPingDiff, 0.01f));

	UTEST_EQUAL("One window had low bandwidth usage", Telemetry.ReactiveLowUsageWindowCount, 1);
	UTEST_EQUAL_TOLERANCE("Low usage ping is the low usage window's ping", Telemetry.ReactiveAveragePingLowUsageMs, LowUsagePing, 0.01f);
	UTEST_EQUAL("Three windows decided to step down for worse quality", Telemetry.ReactiveWorseQualityWindowCount, 3);
	UTEST_EQUAL_TOLERANCE("Worse quality ping averages those windows", Telemetry.ReactiveAveragePingWorseQualityMs, ExpectedWorseQualityPing, 0.01f);
	UTEST_EQUAL_TOLERANCE("Ping improvement is worse quality ping minus low usage ping", Telemetry.ReactivePingImprovementUnderLowBandwidthMs, ExpectedWorseQualityPing - LowUsagePing, 0.01f);

	return true;
}

#endif // WITH_AUTOMATION_TESTS
