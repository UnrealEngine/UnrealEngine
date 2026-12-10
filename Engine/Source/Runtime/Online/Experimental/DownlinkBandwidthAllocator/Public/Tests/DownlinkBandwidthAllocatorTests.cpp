// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && UE_USE_DOWNLINK_BANDWIDTH_TOOLS

#include "DownlinkBandwidthAllocatorConfig.h"
#include "DownlinkBandwidthAllocatorInterface.h"
#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "Engine/Engine.h"
#include "Misc/App.h"
#include "Tests/DownlinkBandwidthAllocatorTestUtils.h"

// Automation tests for the downlink bandwidth allocator, Engine side.
//
// FBandwidthAllocatorTestFixture creates a standalone allocator for each test, so the live allocator is left alone.
// The Reactive tests drive the Reactive Gameplay Protection windows directly through FDownlinkBandwidthAllocatorTestAccessor

using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestConfig;
using UE::DownlinkBandwidthAllocator::Tests::FBandwidthAllocatorTestFixture;
using UE::DownlinkBandwidthAllocator::Tests::FDownlinkBandwidthAllocatorTestAccessor;
using UE::DownlinkBandwidthAllocator::Tests::FServiceResponseData;
using UE::DownlinkBandwidthAllocator::Tests::CompleteReactiveWindow;
using UE::DownlinkBandwidthAllocator::Tests::SetReactiveBandwidthUsageKbps;

namespace DLBWTests
{
	inline constexpr EAutomationTestFlags DLBWTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	constexpr int32 InvalidServiceHandle = UE::BandwidthAllocatorInterface::InvalidServiceHandle;

	using EProbeDirection = UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection;

	// With the default 10 segments, 4000 Kbps lowest segment and exponent of 2, this gives ratings from 4000 to 40000 Kbps
	constexpr int32 ReactiveCapKbps = 40000;

	// Window timestamps must be positive to count towards the best window
	constexpr double ReactiveStartTime = 100.0;

	// Preset in BaseEngine.ini with CapOverrideKbps=1000, BandwidthProportionToUse=0.25, BandwidthProportionToUseNonGameplay=0.9 and ReactiveGameplayNumRatingSegments=7.
	// It also throttles DLBWTest.ThrottledService to 64 Kbps and raises both priorities of DLBWTest.PromotedService to High.
	const TCHAR* const UnitTestPresetName = TEXT("UnitTestConfig");
	const TCHAR* const PresetThrottledServiceName = TEXT("DLBWTest.ThrottledService");
	const TCHAR* const PresetPromotedServiceName = TEXT("DLBWTest.PromotedService");
	constexpr int32 PresetServiceThrottleKbps = 64;

	FBandwidthAllocatorTestConfig MakeReactiveConfig(bool bInGameplay = false)
	{
		FBandwidthAllocatorTestConfig Config;
		Config.DynamicConfig.EnableReactiveGameplayProtection = true;
		Config.DynamicConfig.ReactiveGameplayWindowTimeSeconds = 1.0f;
		Config.bInGameplay = bInGameplay;
		return Config;
	}

	// Builds the ratings, and sets a bandwidth usage well above the almost-zero threshold so only ping and packet loss drive the decision
	void PrepareReactiveAllocator(double UsageKbps = 20000.0)
	{
		FDownlinkBandwidthAllocatorTestAccessor::SetIncomingBandwidthCap(ReactiveCapKbps);
		SetReactiveBandwidthUsageKbps(UsageKbps);
	}

	// Completes a baseline window, sets the probe state, then completes one window that the allocator compares against the baseline
	void RunReactiveDecision(EProbeDirection StartDirection, int32 StartSegment, float BaselinePing, float BaselinePacketLoss, float Ping, float PacketLoss)
	{
		double Time = ReactiveStartTime;
		CompleteReactiveWindow(Time, BaselinePing, BaselinePacketLoss);
		FDownlinkBandwidthAllocatorTestAccessor::SetProbeState(StartSegment, StartDirection);
		CompleteReactiveWindow(Time, Ping, PacketLoss);
	}

	int32 AsInt(EProbeDirection Direction)
	{
		return static_cast<int32>(Direction);
	}

	// Uses the same priority for both gameplay states so the result does not depend on the allocator's current state
	UE::BandwidthAllocatorInterface::FBandwidthServiceConfig MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority Priority, int32 ThrottleLimitKbps = 0, int32 GuaranteedKbps = 0)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceConfig ServiceConfig;
		ServiceConfig.InGameplayPriority = Priority;
		ServiceConfig.IdleGameplayPriority = Priority;
		ServiceConfig.BandwidthThrottleLimitInKbps = ThrottleLimitKbps;
		ServiceConfig.GuaranteedBandwidthInKbps = GuaranteedKbps;
		return ServiceConfig;
	}

	constexpr int32 DistributionCapKbps = 40000;

	// A service signup with High priority in both gameplay states
	UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData MakeSignup(const TCHAR* ServiceName)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData Signup;
		Signup.ServiceName = ServiceName;
		Signup.bActiveConnection = true;
		Signup.Config.InGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;
		Signup.Config.IdleGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;
		return Signup;
	}

	// A whole proportion with both gameplay protections off keeps the budget at exactly the cap, so the expected shares are exact
	FBandwidthAllocatorTestConfig MakeDistributionConfig(float PriorityWeightFactor)
	{
		FBandwidthAllocatorTestConfig Config;
		Config.CapOverrideKbps = DistributionCapKbps;
		Config.DynamicConfig.BandwidthProportionToUse = 1.0f;
		Config.DynamicConfig.BandwidthProportionToUseNonGameplay = 1.0f;
		Config.DynamicConfig.PriorityWeightFactor = PriorityWeightFactor;
		Config.DynamicConfig.EnableAdditionalGameplayProtection = false;
		Config.DynamicConfig.EnableReactiveGameplayProtection = false;
		return Config;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWSubsystemCreatedOnEngine, "System.Engine.Online.DownlinkBandwidthAllocator.Subsystem.CreatedOnEngine", DLBWTests::DLBWTestFlags)

bool FDLBWSubsystemCreatedOnEngine::RunTest(const FString& Parameters)
{
	UTEST_NOT_NULL("An engine exists", GEngine);

	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		AddInfo(TEXT("This process cannot render, so the allocator subsystem is not created."));
		return true;
	}

	UDownlinkBandwidthAllocatorSubsystem* Subsystem = GEngine->GetEngineSubsystem<UDownlinkBandwidthAllocatorSubsystem>();
	UTEST_NOT_NULL("The engine created the allocator subsystem", Subsystem);
	UTEST_TRUE("The allocator is registered as the modular feature", IDownlinkBandwidthAllocatorInterface::GetInterface() == Subsystem);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWRegisteredServiceReceivesAllocation, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.RegisteredServiceReceivesAllocation", DLBWTests::DLBWTestFlags)

bool FDLBWRegisteredServiceReceivesAllocation::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	UE::BandwidthAllocatorInterface::FBandwidthServiceConfig ServiceConfig;
	ServiceConfig.InGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;
	ServiceConfig.IdleGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.ReceivesAllocation"), ServiceConfig, true);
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
	UTEST_TRUE("Allocator reported that it is enforcing", ResponseData->bLastIsEnforcing);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveFirstWindowSkipsDecision, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.FirstWindowSkipsDecision", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveFirstWindowSkipsDecision::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	FDownlinkBandwidthAllocatorTestAccessor::SetProbeState(5, EProbeDirection::IncreasingBandwidth);

	double Time = DLBWTests::ReactiveStartTime;
	CompleteReactiveWindow(Time, 50.0f, 0.0f);

	UTEST_NOT_NULL("The first window completed", FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow());
	UTEST_EQUAL("Rating is unchanged", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 5);
	UTEST_EQUAL("Direction is unchanged", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::IncreasingBandwidth));
	UTEST_EQUAL("Limit is the current rating", static_cast<int32>(FDownlinkBandwidthAllocatorTestAccessor::GetReactiveLimitKbps()), FDownlinkBandwidthAllocatorTestAccessor::GetRatingThresholds()[5]);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingDecreasesWhenPingIsWorse, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.RatingDecreasesWhenPingIsWorse", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingDecreasesWhenPingIsWorse::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 50.0f, 0.0f, 100.0f, 0.0f);

	UTEST_EQUAL("Rating drops one segment", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 4);
	UTEST_EQUAL("Direction is decreasing", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::DecreasingBandwidth));
	UTEST_EQUAL("Limit follows the new rating", static_cast<int32>(FDownlinkBandwidthAllocatorTestAccessor::GetReactiveLimitKbps()), FDownlinkBandwidthAllocatorTestAccessor::GetRatingThresholds()[4]);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactivePacketLossWorseOverridesBetterPing, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.PacketLossWorseOverridesBetterPing", DLBWTests::DLBWTestFlags)

bool FDLBWReactivePacketLossWorseOverridesBetterPing::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 100.0f, 0.0f, 50.0f, 0.2f);

	UTEST_EQUAL("Rating drops one segment", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 4);
	UTEST_EQUAL("Direction is decreasing", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::DecreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingKeepsDecreasingWhilstPingIsBetter, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.RatingKeepsDecreasingWhilstPingIsBetter", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingKeepsDecreasingWhilstPingIsBetter::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	DLBWTests::RunReactiveDecision(EProbeDirection::DecreasingBandwidth, 5, 100.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating drops one segment", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 4);
	UTEST_EQUAL("Direction is decreasing", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::DecreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingIncreasesIfHoldingAndPingIsBetter, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.RatingIncreasesIfHoldingAndPingIsBetter", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingIncreasesIfHoldingAndPingIsBetter::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 100.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating rises one segment", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 6);
	UTEST_EQUAL("Direction is increasing", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::IncreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingHoldsIfPreviouslyDecreasingAndPingIsEqual, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.RatingHoldsIfPreviouslyDecreasingAndPingIsEqual", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingHoldsIfPreviouslyDecreasingAndPingIsEqual::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	DLBWTests::RunReactiveDecision(EProbeDirection::DecreasingBandwidth, 5, 50.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating is unchanged", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 5);
	UTEST_EQUAL("Direction is holding", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveRatingIncreasesIfPreviouslyHoldingAndPingIsEqual, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.RatingIncreasesIfPreviouslyHoldingAndPingIsEqual", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveRatingIncreasesIfPreviouslyHoldingAndPingIsEqual::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	DLBWTests::RunReactiveDecision(EProbeDirection::HoldingBandwidth, 5, 50.0f, 0.0f, 50.0f, 0.0f);

	UTEST_EQUAL("Rating rises one segment", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 6);
	UTEST_EQUAL("Direction is increasing", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::IncreasingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveUsageAlmostZeroHolds, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.UsageAlmostZeroHolds", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveUsageAlmostZeroHolds::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());

	// Below half of the lowest rating, which counts as almost zero
	DLBWTests::PrepareReactiveAllocator(500.0);

	DLBWTests::RunReactiveDecision(EProbeDirection::DecreasingBandwidth, 5, 50.0f, 0.0f, 100.0f, 0.0f);

	UTEST_EQUAL("Rating is unchanged even though ping is worse", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 5);
	UTEST_EQUAL("Direction is holding", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveClampsAtLowestAndHighestRating, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.ClampsAtLowestAndHighestRating", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveClampsAtLowestAndHighestRating::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig());
	DLBWTests::PrepareReactiveAllocator();

	const int32 HighestRating = FDownlinkBandwidthAllocatorTestAccessor::GetRatingThresholds().Num() - 1;

	double Time = DLBWTests::ReactiveStartTime;
	CompleteReactiveWindow(Time, 100.0f, 0.0f);

	FDownlinkBandwidthAllocatorTestAccessor::SetProbeState(0, EProbeDirection::DecreasingBandwidth);
	CompleteReactiveWindow(Time, 150.0f, 0.0f);

	UTEST_EQUAL("Rating stays at the lowest rating", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), 0);
	UTEST_EQUAL("Direction is holding at the lowest rating", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	// Lower than every window so far, so the quality is better
	FDownlinkBandwidthAllocatorTestAccessor::SetProbeState(HighestRating, EProbeDirection::HoldingBandwidth);
	CompleteReactiveWindow(Time, 30.0f, 0.0f);

	UTEST_EQUAL("Rating stays at the highest rating", FDownlinkBandwidthAllocatorTestAccessor::GetRatingSegment(), HighestRating);
	UTEST_EQUAL("Direction is holding at the highest rating", DLBWTests::AsInt(FDownlinkBandwidthAllocatorTestAccessor::GetProbeDirection()), DLBWTests::AsInt(EProbeDirection::HoldingBandwidth));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveDynamicConfigOverridesCVars, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.DynamicConfigOverridesCVars", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveDynamicConfigOverridesCVars::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestConfig Config;
	Config.DynamicConfig.EnableReactiveGameplayProtection = true;
	Config.DynamicConfig.ReactiveGameplayNumRatingSegments = 5;

	FBandwidthAllocatorTestFixture Fixture(*this, Config);
	Fixture.SetCVar(TEXT("net.DLBW.ReactiveGameplayNumRatingSegments"), TEXT("8"));
	Fixture.SetCVar(TEXT("net.DLBW.ReactiveGameplayWindowCount"), TEXT("3"));

	FDownlinkBandwidthAllocatorTestAccessor::UpdateDefinedConfigFromCVars();
	FDownlinkBandwidthAllocatorTestAccessor::UpdateDefinedConfigFromDynamicConfig();

	const FBandwidthAllocatorDefinedConfig& DefinedConfig = FDownlinkBandwidthAllocatorTestAccessor::GetDefinedConfig();
	UTEST_TRUE("Dynamic config enables the feature", DefinedConfig.EnableReactiveGameplayProtection);
	UTEST_EQUAL("Dynamic config overrides the segment count", DefinedConfig.ReactiveGameplayNumRatingSegments, 5);
	UTEST_EQUAL("Unset dynamic values keep the console variable", DefinedConfig.ReactiveGameplayWindowCount, 3);
	UTEST_EQUAL("Ratings are rebuilt from the dynamic segment count", FDownlinkBandwidthAllocatorTestAccessor::GetRatingThresholds().Num(), 5);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWReactiveTelemetryReportsRatingStats, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Reactive.TelemetryReportsRatingStats", DLBWTests::DLBWTestFlags)

bool FDLBWReactiveTelemetryReportsRatingStats::RunTest(const FString& Parameters)
{
	using DLBWTests::EProbeDirection;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeReactiveConfig(true));
	DLBWTests::PrepareReactiveAllocator(3000.0);

	const TArray<int32>& Thresholds = FDownlinkBandwidthAllocatorTestAccessor::GetRatingThresholds();
	FDownlinkBandwidthAllocatorTestAccessor::SetProbeState(2, EProbeDirection::DecreasingBandwidth);

	// Each window has worse ping than the last, so the rating steps down from 2 and then holds at 0.
	// The first window has no target rating, so telemetry counts the four windows after it, with targets 2, 1, 0 and 0.
	double Time = DLBWTests::ReactiveStartTime;
	CompleteReactiveWindow(Time, 50.0f, 0.0f);

	// Every window except the low usage one has worse quality and decides to step down, including the last one, which is already at rating 0
	TArray<float> CountedPingDiffs;
	TArray<float> WorseQualityPings;
	CompleteReactiveWindow(Time, 70.0f, 0.0f);
	CountedPingDiffs.Add(FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPingDiff);
	WorseQualityPings.Add(FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPing);
	CompleteReactiveWindow(Time, 90.0f, 0.0f);
	CountedPingDiffs.Add(FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPingDiff);
	WorseQualityPings.Add(FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPing);

	// Below 10% of the 4000 Kbps target, so this window counts as low usage and its ping diff is excluded.
	// It is also below the almost-zero threshold, so the decision holds instead of stepping down.
	SetReactiveBandwidthUsageKbps(100.0);
	CompleteReactiveWindow(Time, 110.0f, 0.0f);
	const float ExcludedPingDiff = FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPingDiff;
	const float LowUsagePing = FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPing;

	SetReactiveBandwidthUsageKbps(3000.0);
	CompleteReactiveWindow(Time, 130.0f, 0.0f);
	CountedPingDiffs.Add(FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPingDiff);
	WorseQualityPings.Add(FDownlinkBandwidthAllocatorTestAccessor::GetPreviousWindow()->AvgPing);

	const FBandwidthAllocatorTelemetry Telemetry = FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot();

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWInactiveServiceGetsMinimumBandwidth, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.InactiveServiceGetsMinimumBandwidth", DLBWTests::DLBWTestFlags)

bool FDLBWInactiveServiceGetsMinimumBandwidth::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.InactiveMinimum"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();
	UTEST_TRUE("Active service received a positive allocation", Fixture.GetServiceAllocationKbps(Handle) > 0);

	// Redistributes on its own when the flag changes, so no Tick is needed.
	FDownlinkBandwidthAllocatorTestAccessor::SetActivationForService(Handle, false);

	UTEST_EQUAL("Inactive service is held at the enforcement minimum", Fixture.GetServiceAllocationKbps(Handle), static_cast<int32>(UE::BandwidthAllocatorInterface::MinimumEnforcementBandwidthKbps));

	const FServiceResponseData* ResponseData = Fixture.GetServiceResponseData(Handle);
	UTEST_NOT_NULL("Service has response data", ResponseData);
	UTEST_EQUAL("Allocator reported the minimum to the service", ResponseData->LastAllocationKbps, static_cast<int32>(UE::BandwidthAllocatorInterface::MinimumEnforcementBandwidthKbps));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWEnforcementDisableSendsOneReleaseCallback, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Enforcement.DisableSendsOneReleaseCallback", DLBWTests::DLBWTestFlags)

bool FDLBWEnforcementDisableSendsOneReleaseCallback::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.EnforcementRelease"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	const FServiceResponseData* ResponseData = Fixture.GetServiceResponseData(Handle);
	UTEST_NOT_NULL("Service has response data", ResponseData);
	UTEST_TRUE("Enforced allocation reached the service", ResponseData->bLastIsEnforcing);
	const int32 EnforcedUpdateCount = ResponseData->UpdateCount;

	Fixture.SetCVar(TEXT("net.DLBW.Enforcement"), TEXT("0"));
	FDownlinkBandwidthAllocatorTestAccessor::UpdateDefinedConfigFromCVars();
	Fixture.Tick();

	UTEST_EQUAL("Disabling enforcement sent one callback", ResponseData->UpdateCount, EnforcedUpdateCount + 1);
	UTEST_FALSE("The callback reported that enforcement is off", ResponseData->bLastIsEnforcing);
	UTEST_EQUAL("The callback carried the current allocation", ResponseData->LastAllocationKbps, Fixture.GetServiceAllocationKbps(Handle));

	Fixture.Tick();

	UTEST_EQUAL("Later passes stay silent while enforcement is off", ResponseData->UpdateCount, EnforcedUpdateCount + 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWEnforcementReenableForcesCallback, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Enforcement.ReenableForcesCallback", DLBWTests::DLBWTestFlags)

bool FDLBWEnforcementReenableForcesCallback::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.EnforcementReenable"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	Fixture.SetCVar(TEXT("net.DLBW.Enforcement"), TEXT("0"));
	FDownlinkBandwidthAllocatorTestAccessor::UpdateDefinedConfigFromCVars();
	Fixture.Tick();

	const FServiceResponseData* ResponseData = Fixture.GetServiceResponseData(Handle);
	UTEST_NOT_NULL("Service has response data", ResponseData);
	UTEST_FALSE("The service saw enforcement turn off", ResponseData->bLastIsEnforcing);
	const int32 DisabledUpdateCount = ResponseData->UpdateCount;

	// The budget is unchanged, so only the enforcement change can trigger this callback
	Fixture.SetCVar(TEXT("net.DLBW.Enforcement"), TEXT("1"));
	FDownlinkBandwidthAllocatorTestAccessor::UpdateDefinedConfigFromCVars();
	Fixture.Tick();

	UTEST_EQUAL("Re-enabling enforcement sent one callback", ResponseData->UpdateCount, DisabledUpdateCount + 1);
	UTEST_TRUE("The callback reported that enforcement is on", ResponseData->bLastIsEnforcing);
	UTEST_EQUAL("The callback carried the current allocation", ResponseData->LastAllocationKbps, Fixture.GetServiceAllocationKbps(Handle));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWEnforcementNoCallbacksWhileDisabled, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Enforcement.NoCallbacksWhileDisabled", DLBWTests::DLBWTestFlags)

bool FDLBWEnforcementNoCallbacksWhileDisabled::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	Fixture.SetCVar(TEXT("net.DLBW.Enforcement"), TEXT("0"));
	FDownlinkBandwidthAllocatorTestAccessor::UpdateDefinedConfigFromCVars();

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.EnforcementNeverOn"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();
	Fixture.Tick();

	UTEST_TRUE("The allocator still computed an allocation", Fixture.GetServiceAllocationKbps(Handle) > 0);

	const FServiceResponseData* ResponseData = Fixture.GetServiceResponseData(Handle);
	UTEST_NOT_NULL("Service has response data", ResponseData);
	UTEST_EQUAL("No callbacks while enforcement was never on", ResponseData->UpdateCount, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWHighPriorityBucketGetsLargestShare, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.HighPriorityBucketGetsLargestShare", DLBWTests::DLBWTestFlags)

bool FDLBWHighPriorityBucketGetsLargestShare::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	constexpr int32 CapKbps = 40000;

	// Each service converts its share of the bucket from bytes to Kbps with an integer divide, so the distributed total falls up to one Kbps short for every registered service.
	constexpr int32 RoundingSlackKbpsPerService = 1;

	FBandwidthAllocatorTestConfig Config;
	Config.CapOverrideKbps = CapKbps;

	// The expected totals are exact figures, so the cap must not be scaled and the priority weight factor must not shift under a retune.
	Config.DynamicConfig.BandwidthProportionToUse = 1.0f;
	Config.DynamicConfig.BandwidthProportionToUseNonGameplay = 1.0f;
	Config.DynamicConfig.PriorityWeightFactor = 0.7f;
	Config.DynamicConfig.EnableAdditionalGameplayProtection = false;
	Config.DynamicConfig.EnableReactiveGameplayProtection = false;

	FBandwidthAllocatorTestFixture Fixture(*this, Config);

	const UE::BandwidthAllocatorInterface::FServiceHandleID FirstHigh = Fixture.RegisterService(TEXT("DLBWTest.Weighting.FirstHigh"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID FirstMedium = Fixture.RegisterService(TEXT("DLBWTest.Weighting.FirstMedium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID FirstLow = Fixture.RegisterService(TEXT("DLBWTest.Weighting.FirstLow"), DLBWTests::MakeServiceConfig(EBandwidthPriority::LowPriority), true);

	UTEST_NOT_EQUAL("Registered the first high priority service", FirstHigh, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the first medium priority service", FirstMedium, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the first low priority service", FirstLow, DLBWTests::InvalidServiceHandle);
	UTEST_EQUAL("These three are the only registered services", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 3);

	Fixture.Tick();

	const int32 SoleHighKbps = Fixture.GetServiceAllocationKbps(FirstHigh);
	const int32 SoleMediumKbps = Fixture.GetServiceAllocationKbps(FirstMedium);
	const int32 SoleLowKbps = Fixture.GetServiceAllocationKbps(FirstLow);
	const int32 SoleTotalKbps = SoleHighKbps + SoleMediumKbps + SoleLowKbps;

	AddInfo(FString::Printf(TEXT("One service per bucket: high %d, medium %d, low %d, total %d of %d Kbps"), SoleHighKbps, SoleMediumKbps, SoleLowKbps, SoleTotalKbps, CapKbps));

	UTEST_TRUE("Every bucket received bandwidth", SoleLowKbps > 0);
	UTEST_TRUE("High outranks medium", SoleHighKbps > SoleMediumKbps);
	UTEST_TRUE("Medium outranks low", SoleMediumKbps > SoleLowKbps);

	UTEST_EQUAL("High takes 70% of the cap", SoleHighKbps, 28000);
	UTEST_EQUAL("Medium takes 70% of the remainder", SoleMediumKbps, 8400);
	UTEST_EQUAL("Low takes what is left", SoleLowKbps, 3600);

	constexpr int32 SoleSlackKbps = 3 * RoundingSlackKbpsPerService;
	UTEST_TRUE("Three services between them take the whole cap", SoleTotalKbps >= CapKbps - SoleSlackKbps && SoleTotalKbps <= CapKbps);

	const UE::BandwidthAllocatorInterface::FServiceHandleID SecondHigh = Fixture.RegisterService(TEXT("DLBWTest.Weighting.SecondHigh"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID SecondMedium = Fixture.RegisterService(TEXT("DLBWTest.Weighting.SecondMedium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID SecondLow = Fixture.RegisterService(TEXT("DLBWTest.Weighting.SecondLow"), DLBWTests::MakeServiceConfig(EBandwidthPriority::LowPriority), true);

	UTEST_NOT_EQUAL("Registered the second high priority service", SecondHigh, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the second medium priority service", SecondMedium, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the second low priority service", SecondLow, DLBWTests::InvalidServiceHandle);
	UTEST_EQUAL("All six services are registered", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 6);

	Fixture.Tick();

	const int32 FirstHighKbps = Fixture.GetServiceAllocationKbps(FirstHigh);
	const int32 SecondHighKbps = Fixture.GetServiceAllocationKbps(SecondHigh);
	const int32 FirstMediumKbps = Fixture.GetServiceAllocationKbps(FirstMedium);
	const int32 SecondMediumKbps = Fixture.GetServiceAllocationKbps(SecondMedium);
	const int32 FirstLowKbps = Fixture.GetServiceAllocationKbps(FirstLow);
	const int32 SecondLowKbps = Fixture.GetServiceAllocationKbps(SecondLow);

	const int32 PairedHighKbps = FirstHighKbps + SecondHighKbps;
	const int32 PairedMediumKbps = FirstMediumKbps + SecondMediumKbps;
	const int32 PairedLowKbps = FirstLowKbps + SecondLowKbps;
	const int32 PairedTotalKbps = PairedHighKbps + PairedMediumKbps + PairedLowKbps;

	AddInfo(FString::Printf(TEXT("Two services per bucket: high %d + %d, medium %d + %d, low %d + %d, total %d of %d Kbps"), FirstHighKbps, SecondHighKbps, FirstMediumKbps, SecondMediumKbps, FirstLowKbps, SecondLowKbps, PairedTotalKbps, CapKbps));

	UTEST_EQUAL("The two high priority services split their bucket evenly", FirstHighKbps, SecondHighKbps);
	UTEST_EQUAL("The two medium priority services split their bucket evenly", FirstMediumKbps, SecondMediumKbps);
	UTEST_EQUAL("The two low priority services split their bucket evenly", FirstLowKbps, SecondLowKbps);

	UTEST_EQUAL("Each high priority service takes half the high share", FirstHighKbps, 14000);
	UTEST_EQUAL("Each medium priority service takes half the medium share", FirstMediumKbps, 4200);
	UTEST_EQUAL("Each low priority service takes half the low share", FirstLowKbps, 1800);

	constexpr int32 BucketSlackKbps = 2 * RoundingSlackKbpsPerService;
	UTEST_TRUE("The high priority bucket is unchanged by the extra services", FMath::Abs(PairedHighKbps - SoleHighKbps) <= BucketSlackKbps);
	UTEST_TRUE("The medium priority bucket is unchanged by the extra services", FMath::Abs(PairedMediumKbps - SoleMediumKbps) <= BucketSlackKbps);
	UTEST_TRUE("The low priority bucket is unchanged by the extra services", FMath::Abs(PairedLowKbps - SoleLowKbps) <= BucketSlackKbps);

	UTEST_TRUE("High still outranks medium", PairedHighKbps > PairedMediumKbps);
	UTEST_TRUE("Medium still outranks low", PairedMediumKbps > PairedLowKbps);

	constexpr int32 PairedSlackKbps = 6 * RoundingSlackKbpsPerService;
	UTEST_TRUE("Six services between them take the same whole cap", PairedTotalKbps >= CapKbps - PairedSlackKbps && PairedTotalKbps <= CapKbps);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionWeightFactorSetsBucketShare, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.WeightFactorSetsBucketShare", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionWeightFactorSetsBucketShare::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.6f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID High = Fixture.RegisterService(TEXT("DLBWTest.Factor.High"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Medium = Fixture.RegisterService(TEXT("DLBWTest.Factor.Medium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Low = Fixture.RegisterService(TEXT("DLBWTest.Factor.Low"), DLBWTests::MakeServiceConfig(EBandwidthPriority::LowPriority), true);
	UTEST_NOT_EQUAL("Registered the high priority service", High, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the medium priority service", Medium, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the low priority service", Low, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("High takes 60% of the cap", Fixture.GetServiceAllocationKbps(High), 24000);
	UTEST_EQUAL("Medium takes 60% of the remainder", Fixture.GetServiceAllocationKbps(Medium), 9600);
	UTEST_EQUAL("Low takes what is left", Fixture.GetServiceAllocationKbps(Low), 6400);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionSingleBucketTakesWholeBudget, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.SingleBucketTakesWholeBudget", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionSingleBucketTakesWholeBudget::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.6f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID First = Fixture.RegisterService(TEXT("DLBWTest.SingleBucket.First"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Second = Fixture.RegisterService(TEXT("DLBWTest.SingleBucket.Second"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the first service", First, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the second service", Second, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("The first service takes half the cap", Fixture.GetServiceAllocationKbps(First), 20000);
	UTEST_EQUAL("The second service takes half the cap", Fixture.GetServiceAllocationKbps(Second), 20000);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionUnusedShareTricklesDown, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.UnusedShareTricklesDown", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionUnusedShareTricklesDown::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID High = Fixture.RegisterService(TEXT("DLBWTest.Trickle.High"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority, 5000), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Medium = Fixture.RegisterService(TEXT("DLBWTest.Trickle.Medium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	UTEST_NOT_EQUAL("Registered the high priority service", High, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the medium priority service", Medium, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("High sits at its throttle limit", Fixture.GetServiceAllocationKbps(High), 5000);
	UTEST_EQUAL("Medium takes its own share plus the unused 23000 from High", Fixture.GetServiceAllocationKbps(Medium), 35000);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionGuaranteedMinimumOversubscribes, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.GuaranteedMinimumOversubscribes", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionGuaranteedMinimumOversubscribes::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID High = Fixture.RegisterService(TEXT("DLBWTest.Guaranteed.High"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority, 0, 30000), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Medium = Fixture.RegisterService(TEXT("DLBWTest.Guaranteed.Medium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	UTEST_NOT_EQUAL("Registered the high priority service", High, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the medium priority service", Medium, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("High gets its guaranteed minimum over its 28000 share", Fixture.GetServiceAllocationKbps(High), 30000);
	UTEST_EQUAL("Medium gets only its own share", Fixture.GetServiceAllocationKbps(Medium), 12000);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionReportedUsageReducesTrickle, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.ReportedUsageReducesTrickle", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionReportedUsageReducesTrickle::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID High = Fixture.RegisterService(TEXT("DLBWTest.Usage.High"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority, 5000), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Medium = Fixture.RegisterService(TEXT("DLBWTest.Usage.Medium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	UTEST_NOT_EQUAL("Registered the high priority service", High, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the medium priority service", Medium, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();
	UTEST_EQUAL("Before usage is reported, Medium takes the unused High share", Fixture.GetServiceAllocationKbps(Medium), 35000);

	// Reporting usage does not redistribute on its own, so a Tick is needed.
	FDownlinkBandwidthAllocatorTestAccessor::UpdateServiceUtilizationBandwidth(High, 15000);
	Fixture.Tick();

	UTEST_EQUAL("High stays at its throttle limit", Fixture.GetServiceAllocationKbps(High), 5000);
	UTEST_EQUAL("Only the 13000 High did not use passes down to Medium", Fixture.GetServiceAllocationKbps(Medium), 25000);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionThrottleBelowGuaranteedUsesGuaranteed, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.ThrottleBelowGuaranteedUsesGuaranteed", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionThrottleBelowGuaranteedUsesGuaranteed::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.ThrottleBelowGuaranteed"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority, 1000, 3000), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("The guaranteed minimum wins over the lower throttle limit", Fixture.GetServiceAllocationKbps(Handle), 3000);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDistributionInactiveServiceLeavesItsBucket, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.Distribution.InactiveServiceLeavesItsBucket", DLBWTests::DLBWTestFlags)

bool FDLBWDistributionInactiveServiceLeavesItsBucket::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));

	const UE::BandwidthAllocatorInterface::FServiceHandleID High = Fixture.RegisterService(TEXT("DLBWTest.InactiveBucket.High"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), false);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Medium = Fixture.RegisterService(TEXT("DLBWTest.InactiveBucket.Medium"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	UTEST_NOT_EQUAL("Registered the inactive high priority service", High, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the medium priority service", Medium, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("The inactive service is held at the enforcement minimum", Fixture.GetServiceAllocationKbps(High), static_cast<int32>(UE::BandwidthAllocatorInterface::MinimumEnforcementBandwidthKbps));
	UTEST_EQUAL("Medium is the only bucket, so it takes the whole cap", Fixture.GetServiceAllocationKbps(Medium), DLBWTests::DistributionCapKbps);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWThrottleLimitClampsAllocation, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ThrottleLimitClampsAllocation", DLBWTests::DLBWTestFlags)

bool FDLBWThrottleLimitClampsAllocation::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	// Far below the share a sole service gets from the default cap, so the throttle is what binds.
	constexpr int32 ThrottleLimitKbps = 64;

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.Throttled"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority, ThrottleLimitKbps), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);
	UTEST_EQUAL("This is the only registered service", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 1);

	Fixture.Tick();

	UTEST_EQUAL("Allocation sits at the throttle limit", Fixture.GetServiceAllocationKbps(Handle), ThrottleLimitKbps);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWDynamicConfigAppliesEveryField, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.DynamicConfigAppliesEveryField", DLBWTests::DLBWTestFlags)

bool FDLBWDynamicConfigAppliesEveryField::RunTest(const FString& Parameters)
{
	// Every value differs from the CVar default, so a field that failed to copy cannot pass on a coincidental match.
	FBandwidthAllocatorTestConfig Config;
	Config.DynamicConfig.EnableEnforceBandwidth = false;
	Config.DynamicConfig.BandwidthProportionToUse = 0.375f;
	Config.DynamicConfig.BandwidthProportionToUseNonGameplay = 0.8125f;
	Config.DynamicConfig.RolloutPercentage = 42;
	Config.DynamicConfig.PriorityWeightFactor = 0.625f;
	Config.DynamicConfig.EnableAdditionalGameplayProtection = false;
	Config.DynamicConfig.GameplayQualityPaddingLossLower = 0.11f;
	Config.DynamicConfig.GameplayQualityPaddingLossUpper = 0.22f;
	Config.DynamicConfig.GameplayQualityPaddingLatencyLower = 0.33f;
	Config.DynamicConfig.GameplayQualityPaddingLatencyUpper = 0.44f;
	Config.DynamicConfig.GameplayQualityPaddingLatencyShiftMS = 55.0f;
	Config.DynamicConfig.GameplayQualityScoringDelta = 0.66f;
	Config.DynamicConfig.GameplayProtectionRecoveryTimeInSeconds = 7.5f;
	Config.DynamicConfig.GameplayQualityPaddingStepExp = 8.25f;
	Config.DynamicConfig.EnableReactiveGameplayProtection = false;
	Config.DynamicConfig.ReactiveGameplayWindowCount = 4;
	Config.DynamicConfig.ReactiveGameplayWindowTimeSeconds = 2.5f;
	Config.DynamicConfig.ReactiveGameplayNumRatingSegments = 7;
	Config.DynamicConfig.ReactiveGameplayLowestRatingSegmentKbps = 2500;
	Config.DynamicConfig.ReactiveGameplayThresholdRatingExponent = 1.5f;
	Config.DynamicConfig.ReactiveGameplayPingDiffMinimumMs = 12.5f;
	Config.DynamicConfig.ReactiveGameplayPingDiffProportion = 0.125f;
	Config.DynamicConfig.ReactiveGameplayPacketLossThreshold = 0.0625f;

	FBandwidthAllocatorTestFixture Fixture(*this, Config);

	const FBandwidthAllocatorDefinedConfig& Defined = FDownlinkBandwidthAllocatorTestAccessor::GetDefinedConfig();

	UTEST_FALSE("Enforcement applied", Defined.EnableEnforceBandwidth);
	UTEST_EQUAL("Bandwidth proportion applied", Defined.BandwidthProportionToUse, 0.375f);
	UTEST_EQUAL("Non-gameplay bandwidth proportion applied", Defined.BandwidthProportionToUseNonGameplay, 0.8125f);
	UTEST_EQUAL("Rollout percentage applied", Defined.RolloutPercentage, 42);
	UTEST_EQUAL("Priority weight factor applied", Defined.PriorityWeightFactor, 0.625f);
	UTEST_FALSE("Additional gameplay protection applied", Defined.EnableAdditionalGameplayProtection);
	UTEST_EQUAL("Packet loss lower threshold applied", Defined.GameplayQualityPaddingLossLower, 0.11f);
	UTEST_EQUAL("Packet loss upper threshold applied", Defined.GameplayQualityPaddingLossUpper, 0.22f);
	UTEST_EQUAL("Latency lower threshold applied", Defined.GameplayQualityPaddingLatencyLower, 0.33f);
	UTEST_EQUAL("Latency upper threshold applied", Defined.GameplayQualityPaddingLatencyUpper, 0.44f);
	UTEST_EQUAL("Latency shift applied", Defined.GameplayQualityPaddingLatencyShiftMS, 55.0f);
	UTEST_EQUAL("Scoring delta applied", Defined.GameplayQualityScoringDelta, 0.66f);
	UTEST_EQUAL("Protection recovery time applied", Defined.GameplayProtectionRecoveryTimeInSeconds, 7.5f);
	UTEST_EQUAL("Padding step exponent applied", Defined.GameplayQualityPaddingStepExp, 8.25f);
	UTEST_FALSE("Reactive protection applied", Defined.EnableReactiveGameplayProtection);
	UTEST_EQUAL("Reactive window count applied", Defined.ReactiveGameplayWindowCount, 4);
	UTEST_EQUAL("Reactive window time applied", Defined.ReactiveGameplayWindowTimeSeconds, 2.5f);
	UTEST_EQUAL("Reactive rating segment count applied", Defined.ReactiveGameplayNumRatingSegments, 7);
	UTEST_EQUAL("Reactive lowest rating segment applied", Defined.ReactiveGameplayLowestRatingSegmentKbps, 2500);
	UTEST_EQUAL("Reactive rating exponent applied", Defined.ReactiveGameplayThresholdRatingExponent, 1.5f);
	UTEST_EQUAL("Reactive ping diff minimum applied", Defined.ReactiveGameplayPingDiffMinimumMs, 12.5f);
	UTEST_EQUAL("Reactive ping diff proportion applied", Defined.ReactiveGameplayPingDiffProportion, 0.125f);
	UTEST_EQUAL("Reactive packet loss threshold applied", Defined.ReactiveGameplayPacketLossThreshold, 0.0625f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWGameplayReserveReducesTheBudget, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.GameplayReserveReducesTheBudget", DLBWTests::DLBWTestFlags)

bool FDLBWGameplayReserveReducesTheBudget::RunTest(const FString& Parameters)
{
	constexpr int32 CapKbps = 10000;
	constexpr int32 ReserveKbps = 4000;

	FBandwidthAllocatorTestConfig IdleConfig;
	IdleConfig.CapOverrideKbps = CapKbps;
	IdleConfig.GameplayReserveKbps = ReserveKbps;

	// A whole proportion keeps the expected figures exact, and either protection would otherwise add a time-dependent reduction of its own.
	IdleConfig.DynamicConfig.BandwidthProportionToUse = 1.0f;
	IdleConfig.DynamicConfig.BandwidthProportionToUseNonGameplay = 1.0f;
	IdleConfig.DynamicConfig.EnableAdditionalGameplayProtection = false;
	IdleConfig.DynamicConfig.EnableReactiveGameplayProtection = false;

	int32 IdleAllocationKbps = INDEX_NONE;
	{
		FBandwidthAllocatorTestFixture Fixture(*this, IdleConfig);

		const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.Reserve.Idle"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
		UTEST_NOT_EQUAL("Registered the idle service", Handle, DLBWTests::InvalidServiceHandle);

		Fixture.Tick();
		IdleAllocationKbps = Fixture.GetServiceAllocationKbps(Handle);
	}

	FBandwidthAllocatorTestConfig GameplayConfig = IdleConfig;
	GameplayConfig.bInGameplay = true;

	FBandwidthAllocatorTestFixture Fixture(*this, GameplayConfig);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.Reserve.InGameplay"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the gameplay service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();
	const int32 GameplayAllocationKbps = Fixture.GetServiceAllocationKbps(Handle);

	AddInfo(FString::Printf(TEXT("Sole service received %d Kbps idle and %d Kbps in gameplay"), IdleAllocationKbps, GameplayAllocationKbps));

	UTEST_EQUAL("Idle takes the whole cap", IdleAllocationKbps, CapKbps);
	UTEST_EQUAL("Gameplay holds the reserve back", GameplayAllocationKbps, CapKbps - ReserveKbps);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWGameplayPaddingRampsWithLatency, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.GameplayPaddingRampsWithLatency", DLBWTests::DLBWTestFlags)

bool FDLBWGameplayPaddingRampsWithLatency::RunTest(const FString& Parameters)
{
	constexpr int32 CapKbps = 40000;
	constexpr int32 ReserveKbps = 4000;

	// A baseline of 85 ms plus the 15 ms shift puts the scoring range on 100 ms, so the thresholds land on 125 ms and 150 ms.
	// The upper threshold is 0.5 rather than the shipping 0.45 because 0.5 is exact in binary.
	constexpr float BaselinePingMS = 85.0f;
	constexpr float LatencyShiftMS = 15.0f;
	constexpr float LatencyLower = 0.25f;
	constexpr float LatencyUpper = 0.5f;
	constexpr float PaddingStepExp = 4.0f;

	struct FLatencyCase
	{
		const TCHAR* Name;
		float AveragePingVarianceMS;
	};

	const FLatencyCase Cases[] = {
		{ TEXT("BelowLower"), 110.0f },
		{ TEXT("AtLower"), 125.0f },
		{ TEXT("Between"), 137.5f },
		{ TEXT("AtUpper"), 150.0f },
		{ TEXT("AboveUpper"), 200.0f } };

	for (const FLatencyCase& Case : Cases)
	{
		FBandwidthAllocatorTestConfig Config;
		Config.CapOverrideKbps = CapKbps;
		Config.GameplayReserveKbps = ReserveKbps;
		Config.bInGameplay = true;

		// Reactive protection replaces the adaptive padding this test measures.
		Config.DynamicConfig.EnableReactiveGameplayProtection = false;
		Config.DynamicConfig.EnableAdditionalGameplayProtection = true;
		Config.DynamicConfig.BandwidthProportionToUse = 1.0f;
		Config.DynamicConfig.GameplayQualityPaddingLatencyLower = LatencyLower;
		Config.DynamicConfig.GameplayQualityPaddingLatencyUpper = LatencyUpper;
		Config.DynamicConfig.GameplayQualityPaddingLatencyShiftMS = LatencyShiftMS;
		Config.DynamicConfig.GameplayQualityPaddingStepExp = PaddingStepExp;

		// A fresh fixture per case leaves the previous score at zero, which opens the scoring delta gate and keeps an earlier case's recovery ramp out of this one.
		FBandwidthAllocatorTestFixture Fixture(*this, Config);

		const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(FString::Printf(TEXT("DLBWTest.Padding.%s"), Case.Name), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
		TestNotEqual(FString::Printf(TEXT("Registered the %s service"), Case.Name), Handle, DLBWTests::InvalidServiceHandle);

		FDownlinkBandwidthAllocatorTestAccessor::RecordGameplayBandwidthProtectionScoring(0.0f, BaselinePingMS, Case.AveragePingVarianceMS);
		Fixture.Tick();

		const FBandwidthAllocatorTelemetry Telemetry = FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot();

		AddInfo(FString::Printf(TEXT("%s: variance %.1f ms scored %.4f, padding %d Kbps, service received %d Kbps"), Case.Name, Case.AveragePingVarianceMS, Telemetry.AverageGameplayNetworkingScorePercentage, Telemetry.AdditionalGameplayBandwidthPaddingKbps, Fixture.GetServiceAllocationKbps(Handle)));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWTelemetryCountersReset, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.TelemetryCountersReset", DLBWTests::DLBWTestFlags)

bool FDLBWTelemetryCountersReset::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Handle = Fixture.RegisterService(TEXT("DLBWTest.Telemetry"), DLBWTests::MakeServiceConfig(UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the service", Handle, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();
	UTEST_TRUE("Ticking recorded a decision", FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot().DecisionCount > 0);

	FDownlinkBandwidthAllocatorTestAccessor::ResetTelemetryCounters();

	const FBandwidthAllocatorTelemetry AfterReset = FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot();
	UTEST_EQUAL("Reset cleared the decision count", AfterReset.DecisionCount, 0);
	UTEST_EQUAL("Reset cleared the reallocation count", AfterReset.ReallocationCount, 0);
	UTEST_EQUAL("Reset cleared the error count", AfterReset.AllocatorErrors, 0);

	Fixture.Tick();
	UTEST_EQUAL("One tick records one decision", FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot().DecisionCount, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWConfigPresetLoadsFromIni, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ConfigPreset.LoadsFromIni", DLBWTests::DLBWTestFlags)

bool FDLBWConfigPresetLoadsFromIni::RunTest(const FString& Parameters)
{
	const FName PresetName(DLBWTests::UnitTestPresetName);
	const FBandwidthAllocatorConfigPreset* Preset = GetDefault<UDownlinkBandwidthAllocatorConfig>()->ConfigPresets.FindByPredicate(
		[PresetName](const FBandwidthAllocatorConfigPreset& Candidate)
		{
			return Candidate.Name == PresetName;
		});
	UTEST_NOT_NULL("The ini defines UnitTestConfig", Preset);

	UTEST_EQUAL("CapOverrideKbps", Preset->CapOverrideKbps.Get(0), 1000);
	UTEST_EQUAL_TOLERANCE("BandwidthProportionToUse", Preset->Overrides.BandwidthProportionToUse.Get(0.0f), 0.25f, 0.0001f);
	UTEST_EQUAL_TOLERANCE("BandwidthProportionToUseNonGameplay", Preset->Overrides.BandwidthProportionToUseNonGameplay.Get(0.0f), 0.9f, 0.0001f);
	UTEST_EQUAL("ReactiveGameplayNumRatingSegments", Preset->Overrides.ReactiveGameplayNumRatingSegments.Get(0), 7);
	UTEST_FALSE("Omitted EnableEnforceBandwidth stays unset", Preset->Overrides.EnableEnforceBandwidth.IsSet());
	UTEST_FALSE("Omitted ReactiveGameplayWindowCount stays unset", Preset->Overrides.ReactiveGameplayWindowCount.IsSet());

	UTEST_EQUAL("Two services have overrides", Preset->ServiceOverrides.Num(), 2);

	const FBandwidthAllocatorServiceOverride* Throttled = Preset->ServiceOverrides.FindByPredicate(
		[](const FBandwidthAllocatorServiceOverride& Candidate) { return Candidate.ServiceName == DLBWTests::PresetThrottledServiceName; });
	UTEST_NOT_NULL("Throttled service override exists", Throttled);
	UTEST_EQUAL("Throttled service throttle", Throttled->BandwidthThrottleLimitInKbps.Get(0), DLBWTests::PresetServiceThrottleKbps);
	UTEST_FALSE("Throttled service guaranteed stays unset", Throttled->GuaranteedBandwidthInKbps.IsSet());
	UTEST_FALSE("Throttled service gameplay priority stays unset", Throttled->InGameplayPriority.IsSet());
	UTEST_FALSE("Throttled service idle priority stays unset", Throttled->IdleGameplayPriority.IsSet());

	const FBandwidthAllocatorServiceOverride* Promoted = Preset->ServiceOverrides.FindByPredicate(
		[](const FBandwidthAllocatorServiceOverride& Candidate) { return Candidate.ServiceName == DLBWTests::PresetPromotedServiceName; });
	UTEST_NOT_NULL("Promoted service override exists", Promoted);
	UTEST_TRUE("Promoted service gameplay priority is High", Promoted->InGameplayPriority == UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority);
	UTEST_TRUE("Promoted service idle priority is High", Promoted->IdleGameplayPriority == UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority);
	UTEST_FALSE("Promoted service throttle stays unset", Promoted->BandwidthThrottleLimitInKbps.IsSet());
	UTEST_FALSE("Promoted service guaranteed stays unset", Promoted->GuaranteedBandwidthInKbps.IsSet());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWConfigPresetOverridesDynamicConfig, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ConfigPreset.OverridesDynamicConfig", DLBWTests::DLBWTestFlags)

bool FDLBWConfigPresetOverridesDynamicConfig::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestConfig Config;
	Config.DynamicConfig.ReactiveGameplayNumRatingSegments = 5;
	Config.DynamicConfig.ReactiveGameplayWindowCount = 4;
	Config.ConfigPresetName = FString(DLBWTests::UnitTestPresetName);

	FBandwidthAllocatorTestFixture Fixture(*this, Config);

	const FBandwidthAllocatorDefinedConfig& DefinedConfig = FDownlinkBandwidthAllocatorTestAccessor::GetDefinedConfig();
	UTEST_EQUAL("Preset overrides the dynamic config", DefinedConfig.ReactiveGameplayNumRatingSegments, 7);
	UTEST_EQUAL("Fields the preset does not set keep the dynamic config value", DefinedConfig.ReactiveGameplayWindowCount, 4);
	UTEST_EQUAL("Ratings are rebuilt from the preset segment count", FDownlinkBandwidthAllocatorTestAccessor::GetRatingThresholds().Num(), 7);

	Fixture.Tick();
	UTEST_EQUAL("Preset still wins after the Tick rebuild", DefinedConfig.ReactiveGameplayNumRatingSegments, 7);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWConfigPresetCapOverridesCVar, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ConfigPreset.CapOverridesCVar", DLBWTests::DLBWTestFlags)

bool FDLBWConfigPresetCapOverridesCVar::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestConfig Config;
	Config.CapOverrideKbps = 8000;
	Config.ConfigPresetName = FString(DLBWTests::UnitTestPresetName);
	Config.bInGameplay = true;

	FBandwidthAllocatorTestFixture Fixture(*this, Config);
	Fixture.Tick();

	UTEST_EQUAL("Preset cap wins over net.DLBW.CapOverrideKbps and is scaled by the preset proportion", FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot().EffectiveBandwidthKbps, 250);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWConfigPresetNonGameplayProportionFollowsGameplayState, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ConfigPreset.NonGameplayProportionFollowsGameplayState", DLBWTests::DLBWTestFlags)

bool FDLBWConfigPresetNonGameplayProportionFollowsGameplayState::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState;

	FBandwidthAllocatorTestConfig Config;
	Config.ConfigPresetName = FString(DLBWTests::UnitTestPresetName);
	Config.bInGameplay = false;

	FBandwidthAllocatorTestFixture Fixture(*this, Config);
	Fixture.Tick();
	UTEST_EQUAL("Idle scales the preset cap by the non-gameplay proportion", FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot().EffectiveBandwidthKbps, 900);

	FDownlinkBandwidthAllocatorTestAccessor::SetDistributionGameplayState(EBandwidthDistributionPriorityState::InGameplay);
	Fixture.Tick();
	UTEST_EQUAL("Gameplay scales the preset cap by the gameplay proportion", FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot().EffectiveBandwidthKbps, 250);

	FDownlinkBandwidthAllocatorTestAccessor::SetDistributionGameplayState(EBandwidthDistributionPriorityState::IdleGameplay);
	Fixture.Tick();
	UTEST_EQUAL("Returning to idle restores the non-gameplay proportion", FDownlinkBandwidthAllocatorTestAccessor::GetTelemetrySnapshot().EffectiveBandwidthKbps, 900);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWConfigPresetServiceThrottleOverrideAppliesByName, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ConfigPreset.ServiceThrottleOverrideAppliesByName", DLBWTests::DLBWTestFlags)

bool FDLBWConfigPresetServiceThrottleOverrideAppliesByName::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestConfig Config;
	Config.ConfigPresetName = FString(DLBWTests::UnitTestPresetName);

	FBandwidthAllocatorTestFixture Fixture(*this, Config);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Throttled = Fixture.RegisterService(DLBWTests::PresetThrottledServiceName, DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Unthrottled = Fixture.RegisterService(TEXT("DLBWTest.UnthrottledService"), DLBWTests::MakeServiceConfig(EBandwidthPriority::HighPriority), true);
	UTEST_NOT_EQUAL("Registered the throttled service", Throttled, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the unthrottled service", Unthrottled, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_EQUAL("The preset throttles the named service", Fixture.GetServiceAllocationKbps(Throttled), DLBWTests::PresetServiceThrottleKbps);
	UTEST_TRUE("The other service is not throttled", Fixture.GetServiceAllocationKbps(Unthrottled) > DLBWTests::PresetServiceThrottleKbps);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWConfigPresetServicePriorityOverrideAppliesByName, "System.Engine.Online.DownlinkBandwidthAllocator.Allocator.ConfigPreset.ServicePriorityOverrideAppliesByName", DLBWTests::DLBWTestFlags)

bool FDLBWConfigPresetServicePriorityOverrideAppliesByName::RunTest(const FString& Parameters)
{
	using UE::BandwidthAllocatorInterface::EBandwidthPriority;

	FBandwidthAllocatorTestConfig Config;
	Config.ConfigPresetName = FString(DLBWTests::UnitTestPresetName);

	FBandwidthAllocatorTestFixture Fixture(*this, Config);

	const UE::BandwidthAllocatorInterface::FServiceHandleID Promoted = Fixture.RegisterService(DLBWTests::PresetPromotedServiceName, DLBWTests::MakeServiceConfig(EBandwidthPriority::LowPriority), true);
	const UE::BandwidthAllocatorInterface::FServiceHandleID Medium = Fixture.RegisterService(TEXT("DLBWTest.MediumService"), DLBWTests::MakeServiceConfig(EBandwidthPriority::MediumPriority), true);
	UTEST_NOT_EQUAL("Registered the promoted service", Promoted, DLBWTests::InvalidServiceHandle);
	UTEST_NOT_EQUAL("Registered the medium service", Medium, DLBWTests::InvalidServiceHandle);

	Fixture.Tick();

	UTEST_TRUE("The preset raises the Low service above the Medium service", Fixture.GetServiceAllocationKbps(Promoted) > Fixture.GetServiceAllocationKbps(Medium));

	// Clearing the preset also changes the cap, so only the order is checked
	Fixture.SetCVar(TEXT("net.DLBW.ConfigPreset"), FString());
	Fixture.Tick();

	UTEST_TRUE("Without the preset the registered Low priority applies again", Fixture.GetServiceAllocationKbps(Promoted) < Fixture.GetServiceAllocationKbps(Medium));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWInterfaceSignupWhileInactiveIsQueued, "System.Engine.Online.DownlinkBandwidthAllocator.Interface.SignupWhileInactiveIsQueued", DLBWTests::DLBWTestFlags)

bool FDLBWInterfaceSignupWhileInactiveIsQueued::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));
	IDownlinkBandwidthAllocatorInterface* Interface = Fixture.GetAllocator();
	const FString ServiceName = TEXT("DLBWTest.QueuedService");

	Interface->InitiateAllocatorSignup(DLBWTests::MakeSignup(*ServiceName));
	UTEST_EQUAL("The signup waits while the allocator is inactive", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 0);
	UTEST_EQUAL("One signup is pending", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingSignups(), 1);
	UTEST_FALSE("An inactive allocator reports the service as unregistered", Interface->IsServiceCurrentlyRegistered(ServiceName));

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);
	UTEST_EQUAL("Ready registers the queued signup", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 1);
	UTEST_EQUAL("Nothing is left pending", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingSignups(), 0);
	UTEST_TRUE("The ready allocator reports the service as registered", Interface->IsServiceCurrentlyRegistered(ServiceName));

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(false);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWInterfaceCallbackBeforeSignupIsDelivered, "System.Engine.Online.DownlinkBandwidthAllocator.Interface.CallbackBeforeSignupIsDelivered", DLBWTests::DLBWTestFlags)

bool FDLBWInterfaceCallbackBeforeSignupIsDelivered::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));
	IDownlinkBandwidthAllocatorInterface* Interface = Fixture.GetAllocator();
	const FString ServiceName = TEXT("DLBWTest.LateSignup");

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);
	Fixture.Tick();

	TSharedRef<FServiceResponseData> Response = MakeShared<FServiceResponseData>();
	Interface->SetServiceCallback(ServiceName, FBandwidthAllocatorTestFixture::MakeResponseCallback(Response));
	UTEST_EQUAL("The callback waits for its service", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingServiceCallbacks(), 1);
	UTEST_EQUAL("Nothing is delivered before the signup", Response->UpdateCount, 0);

	Interface->InitiateAllocatorSignup(DLBWTests::MakeSignup(*ServiceName));
	UTEST_EQUAL("The signup consumed the waiting callback", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingServiceCallbacks(), 0);
	UTEST_TRUE("The callback received an allocation", Response->UpdateCount > 0);
	UTEST_TRUE("The allocation is positive", Response->LastAllocationKbps > 0);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(false);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWInterfaceReadyListenerFiresOnceWhenAlreadyReady, "System.Engine.Online.DownlinkBandwidthAllocator.Interface.ReadyListenerFiresOnceWhenAlreadyReady", DLBWTests::DLBWTestFlags)

bool FDLBWInterfaceReadyListenerFiresOnceWhenAlreadyReady::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);
	IDownlinkBandwidthAllocatorInterface* Interface = Fixture.GetAllocator();

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);

	int32 ReadyCount = 0;
	int32 NotReadyCount = 0;
	const FDelegateHandle Handle = Interface->IsBandwidthAllocatorReady([&ReadyCount, &NotReadyCount](const bool bIsReady)
		{
			++(bIsReady ? ReadyCount : NotReadyCount);
		});
	UTEST_EQUAL("Binding after ready fires once", ReadyCount, 1);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);
	UTEST_EQUAL("A repeated ready broadcast does not fire again", ReadyCount, 1);
	UTEST_EQUAL("No not-ready notification", NotReadyCount, 0);

	Interface->UnBindFromAllocatorIsReady(Handle);
	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(false);
	UTEST_EQUAL("An unbound listener is not notified", NotReadyCount, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWInterfaceReadyListenerRefiresAfterReactivation, "System.Engine.Online.DownlinkBandwidthAllocator.Interface.ReadyListenerRefiresAfterReactivation", DLBWTests::DLBWTestFlags)

bool FDLBWInterfaceReadyListenerRefiresAfterReactivation::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this);
	IDownlinkBandwidthAllocatorInterface* Interface = Fixture.GetAllocator();

	int32 ReadyCount = 0;
	int32 NotReadyCount = 0;
	const FDelegateHandle Handle = Interface->IsBandwidthAllocatorReady([&ReadyCount, &NotReadyCount](const bool bIsReady)
		{
			++(bIsReady ? ReadyCount : NotReadyCount);
		});
	UTEST_EQUAL("Binding while inactive does not fire", ReadyCount + NotReadyCount, 0);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);
	UTEST_EQUAL("The first activation fires ready", ReadyCount, 1);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(false);
	UTEST_EQUAL("Deactivation fires not-ready", NotReadyCount, 1);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);
	UTEST_EQUAL("The second activation fires ready again", ReadyCount, 2);

	Interface->UnBindFromAllocatorIsReady(Handle);
	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(false);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDLBWInterfaceUnregisterRemovesPendingAndTracked, "System.Engine.Online.DownlinkBandwidthAllocator.Interface.UnregisterRemovesPendingAndTracked", DLBWTests::DLBWTestFlags)

bool FDLBWInterfaceUnregisterRemovesPendingAndTracked::RunTest(const FString& Parameters)
{
	FBandwidthAllocatorTestFixture Fixture(*this, DLBWTests::MakeDistributionConfig(0.7f));
	IDownlinkBandwidthAllocatorInterface* Interface = Fixture.GetAllocator();
	const FString QueuedName = TEXT("DLBWTest.QueuedThenUnregistered");
	const FString TrackedName = TEXT("DLBWTest.TrackedThenUnregistered");

	TSharedRef<FServiceResponseData> Response = MakeShared<FServiceResponseData>();
	Interface->SetServiceCallback(QueuedName, FBandwidthAllocatorTestFixture::MakeResponseCallback(Response));
	Interface->InitiateAllocatorSignup(DLBWTests::MakeSignup(*QueuedName));
	UTEST_EQUAL("The signup is pending", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingSignups(), 1);
	UTEST_EQUAL("The callback is pending", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingServiceCallbacks(), 1);

	Interface->UnregisterFromBandwidthAllocator(QueuedName);
	UTEST_EQUAL("Unregister drops the pending signup", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingSignups(), 0);
	UTEST_EQUAL("Unregister drops the pending callback", FDownlinkBandwidthAllocatorTestAccessor::GetNumPendingServiceCallbacks(), 0);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(true);
	UTEST_EQUAL("Nothing registers once ready", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 0);

	Interface->InitiateAllocatorSignup(DLBWTests::MakeSignup(*TrackedName));
	UTEST_EQUAL("The ready allocator registers the signup", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 1);

	Interface->UnregisterFromBandwidthAllocator(TrackedName);
	UTEST_EQUAL("Unregister removes the tracked service", FDownlinkBandwidthAllocatorTestAccessor::GetNumRegisteredServices(), 0);
	UTEST_EQUAL("The service handle is gone", FDownlinkBandwidthAllocatorTestAccessor::GetServiceHandleByName(TrackedName), UE::BandwidthAllocatorInterface::InvalidServiceHandle);

	FDownlinkBandwidthAllocatorTestAccessor::SetInterfaceReady(false);

	return true;
}

#endif // WITH_AUTOMATION_TESTS && UE_USE_DOWNLINK_BANDWIDTH_TOOLS
