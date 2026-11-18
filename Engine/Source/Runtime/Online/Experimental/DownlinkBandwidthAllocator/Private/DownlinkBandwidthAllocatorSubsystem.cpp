// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "DownlinkBandwidthAllocatorConfig.h"
#include "BandwidthDebugDelegates.h"
#include "BandwidthMeasurementToolFeature.h"
#include "Containers/StringView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "GameDelegates.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Math/Color.h"
#include "Math/NumericLimits.h"
#include "Math/Vector2D.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CsvProfilerConfig.h"
#include "Templates/SharedPointer.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#if CSV_PROFILER_STATS
#include "ProfilingDebugging/CsvProfiler.h"
#endif

#include <random>

#include UE_INLINE_GENERATED_CPP_BY_NAME(DownlinkBandwidthAllocatorSubsystem)

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthAllocator);
DEFINE_LOG_CATEGORY(LogDownlinkBandwidthAllocatorReactiveGameplay);

#if CSV_PROFILER_STATS
CSV_DEFINE_CATEGORY(BandwidthAllocator, true);
#endif

namespace DLBW
{
	//Can be set in CVar update lambdas in order to refresh the config at the next opportunity on the game thread
	static std::atomic<bool> bDefinedConfigNeedsUpdating = false;

	static bool GEnableDynamicConfig = true;
	static FAutoConsoleVariableRef CVarEnableDynamicConfig(
		TEXT("net.DLBW.EnableDynamicConfig"),
		GEnableDynamicConfig,
		TEXT("If true, Bandwidth Allocator will use the DynamicConfig as an override on top of the CVars. Dynamic Configs can be provided by Game code at any time."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static FString GConfigPresetName;
	static FAutoConsoleVariableRef CVarDLBWConfigPreset(
		TEXT("net.DLBW.ConfigPreset"),
		GConfigPresetName,
		TEXT("Name of a ConfigPresets entry in [/Script/DownlinkBandwidthAllocator.DownlinkBandwidthAllocatorConfig]. The preset applies after the CVars and the DynamicConfig, so it overrides both. Empty means no preset."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	/// Console Variables to determine Allocator behavior
	int32 GDefaultBandwidthToAllocate = 4000; // 4 Mbps as low bandwidth fallback if Measurement Tool is off or Cellular Downloads are disabled
	static FAutoConsoleVariableRef CVarDLBWDefaultBandwidthToAllocate(
		TEXT("net.DLBW.DefaultBandwidth"),
		GDefaultBandwidthToAllocate,
		TEXT("Default value to use for bandwidth cap distribution in Kbps. Set as low bandwidth fallback if no bandwidth measurement was done."),
		ECVF_Default);

	static float GBandwidthPriorityWeightFactor = 0.7f; 
	static FAutoConsoleVariableRef CVarDLBWBandwidthPriorityWeightFactor(
		TEXT("net.DLBW.PriorityWeightFactor"),
		GBandwidthPriorityWeightFactor,
		TEXT("When distributing bandwidth to each PriorityBucket, take this proportion of the remaining bandwidth (e.g 0.7, then 0.3 * 0.7, and 0.09 for 3 buckets)"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
			{
			   bDefinedConfigNeedsUpdating = true;
			}),
		ECVF_Default);

	static TAutoConsoleVariable<float> CVarDLBWDistributionPolling(
		TEXT("net.DLBW.DistributionPolling"),
		1.0f,
		TEXT("Delay Time, per frame cycle to poll for changes needed in distribution. Defaults to 1.0 second."),
		ECVF_Default);

	static float GBandwidthProportionToUse = 0.5f; 
	static FAutoConsoleVariableRef CVarDLBWBandwidthPercentToUse(
		TEXT("net.DLBW.BandwidthProportion"),
		GBandwidthProportionToUse,
		TEXT("0 - 1 value used to control the amount of bandwidth the allocator will utilize. Applied on both Measured Bandwidth and Overrides."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GBandwidthProportionToUseNonGameplay = 0.9f;
	static FAutoConsoleVariableRef CVarDLBWBandwidthProportionNonGameplay(
		TEXT("net.DLBW.BandwidthProportionNonGameplay"),
		GBandwidthProportionToUseNonGameplay,
		TEXT("0 - 1 value used in place of net.DLBW.BandwidthProportion while not in gameplay (IdleGameplay). A negative value uses net.DLBW.BandwidthProportion."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static int32 GRolloutPercentage = 100;
	static FAutoConsoleVariableRef CVarDLBWRolloutPercentage(
		TEXT("net.DLBW.RolloutChance"),
		GRolloutPercentage,
		TEXT("A value from 0-100 that will be a percentage chance for the user to use values from the Bandwidth Allocator. This is rolled per launch! For more guaranteed testing, enable the individual services for DLBW directly."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static bool GEnforceDistributionAllocation = true;
	static FAutoConsoleVariableRef CVarDLBWEnforcement(
		TEXT("net.DLBW.Enforcement"),
		GEnforceDistributionAllocation,
		TEXT("A true/false value used to denote whether we are in the rollout phase for applying the distributor's calculated allocations to subscribed systems."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static bool GEnableLogPrinting = false;
	static FAutoConsoleVariableRef CVarDLBWEnableLogPrinting(
		TEXT("net.DLBW.PrintLog"),
		GEnableLogPrinting,
		TEXT("Enables Debug Information to print to the log."),
		ECVF_Default);

	static int32 GBandwidthOverrideAmountKbps = 0;
	static FAutoConsoleVariableRef CVarDLBWBandwidthOverride(
		TEXT("net.DLBW.CapOverrideKbps"),
		GBandwidthOverrideAmountKbps,
		TEXT("For testing purposes, when set != 0, this replaces the value from the Bandwidth Measurement Tool, simulating the overall speed of a clients connection. Will be affected by BandwidthPercentage just like MeasurementTool results would be."),
		ECVF_Default);

	static bool GEnableBandwidthChangeLogPrinting = false;
	static FAutoConsoleVariableRef CVarDLBWEnableBandwidthChange(
		TEXT("net.DLBW.LogCapChanges"),
		GEnableBandwidthChangeLogPrinting,
		TEXT("Enables a log print when the bandwidth cap changes."),
		ECVF_Default);

	static bool GDisableGameplayReserveBudget = false;
	static FAutoConsoleVariableRef CVarDLBWDisableGameplayReserveBudget(
		TEXT("net.DLBW.DisableGameplayReserveBudget"),
		GDisableGameplayReserveBudget,
		TEXT("If true, bandwidth provided to services will NOT be reduced during gameplay. Only for debug purposes so that we can directly specify the bandwidth used by services, in LIVE we would always want to use the Reserve budget."),
		ECVF_Default);

	// Soft Packet Loss Threshold Percentage to trigger ramping for padding
	static float GGameplayQualityPacketLossSoftThreshold = 0.015f;
	static FAutoConsoleVariableRef CVarDLBWGameplayQualityPacketLossSoftThreshold(
		TEXT("net.DLBW.GameplayPacketLossSoftThreshold"),
		GGameplayQualityPacketLossSoftThreshold,
		TEXT("A 0-1 value to trigger additional padding for Gameplay networking bandwidth protection. This value is a proportion of packet loss to be compared against an internal score, and should Score >= Threshold then the padding will be applied and service bandwidth reduced."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	// Hard Packet Loss Threshold Percentage to trigger ramping for padding
	static float GGameplayQualityPacketLossHardThreshold = 0.05f;
	static FAutoConsoleVariableRef CVarDLBWGameplayQualityPacketLossHardThreshold(
		TEXT("net.DLBW.GameplayPacketLossHardThreshold"),
		GGameplayQualityPacketLossHardThreshold,
		TEXT("A 0-1 threshold compared against an internal scoring of packet loss, should Score >= Threshold then service bandwidth is hard zero'd and recovered once the score reduces."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	// Soft Ping Variance Threshold to trigger ramping for padding. 
	static float GGameplayQualityPingVarianceSoftThreshold = 0.25f;
	static FAutoConsoleVariableRef CVarDLBWGameplayQualityPingVarianceSoftThreshold(
		TEXT("net.DLBW.GameplayProtectionLatencySoftThreshold"),
		GGameplayQualityPingVarianceSoftThreshold,
		TEXT("A 0-1 value to trigger additional padding for Gameplay networking bandwidth protection. This value is a proportion of latency to be compared against an internal score, and should Score >= Threshold then the padding will be applied and service bandwidth reduced."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	// Hard Ping Variance Threshold Percentage to trigger ramping for padding. 
	static float GGameplayQualityPingVarianceHardThreshold = 0.45f;
	static FAutoConsoleVariableRef CVarDLBWGameplayQualityPingVarianceHardThreshold(
		TEXT("net.DLBW.GameplayProtectionLatencyHardThreshold"),
		GGameplayQualityPingVarianceHardThreshold,
		TEXT("A 0-1 threshold compared against an internal scoring of latency, should Score >= Threshold then service bandwidth is hard zero'd and recovered once the score reduces."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	// Ping Variance Shift value, used to assist when BaselinePing is 0ms. 
	static float GGameplayQualityPingVarianceEvaluationShiftMS = 15.0f;
	static FAutoConsoleVariableRef CVarDLBWGameplayQualityPingVarianceEvaluationShiftMS(
		TEXT("net.DLBW.GameplayProtectionLatencyEvaluationShiftMS"),
		GGameplayQualityPingVarianceEvaluationShiftMS,
		TEXT("The additional time in milliseconds that will be added to BaselinePing measurements to prevent the use of a 0 measurement."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
			{
				bDefinedConfigNeedsUpdating = true;
			}),
		ECVF_Default);

	// Time in seconds to recover from gameplay protection padding
	static float GGameplayProtectionRecoveryTimeInSeconds = 0.5f;
	static FAutoConsoleVariableRef CVarDLBWGameplayProtectionRecoveryTimeInSeconds(
		TEXT("net.DLBW.GameplayProtectionRecoveryTime"),
		GGameplayProtectionRecoveryTimeInSeconds,
		TEXT("The time in seconds that it will take for protective padding to reduce to 0 when quality scoring is considered safe."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	// Exponent to determine how aggressive the ramping for padding will be
	static float GGameplayQualityPaddingStepExp = 4.0f;
	static FAutoConsoleVariableRef CVarDLBWGameplayProtectionStepExponent(
		TEXT("net.DLBW.GameplayProtectionExponent"),
		GGameplayQualityPaddingStepExp,
		TEXT("Lerp exponent used to calculate how aggressive we want to step for the gameplay protective padding."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static bool GEnableAdditionalGameplayProtection = true;
	static FAutoConsoleVariableRef CVarDLBWEnableAdditionalGameplayProtection(
		TEXT("net.DLBW.EnableAdditionalGameplayProtection"),
		GEnableAdditionalGameplayProtection,
		TEXT("Toggle value to enable/disable additional padding calculations for gameplay networking protection. Defaults to: Enabled"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GSimulateGameplayProtectionPacketLossProportion = 0.0f;
	static FAutoConsoleVariableRef CVarDLBWSimulateGameplayProtectionPacketLossProportion(
		TEXT("net.DLBW.SimulatedPacketLoss"),
		GSimulateGameplayProtectionPacketLossProportion,
		TEXT("A 0-1 percentage. When this value is not 0, then game traffic scoring collection is halted and the simulated value is fed in its place."), 
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GSimulateGameplayProtectionPingVarianceAvg = 0.0f;
	static FAutoConsoleVariableRef CVarDLBWSimulateGameplayProtectionPingVarianceAvg(
		TEXT("net.DLBW.SimulatedPingVarianceAvg"),
		GSimulateGameplayProtectionPingVarianceAvg,
		TEXT("An estimate of ping variance in milliseconds. When this value and net.DLBW.SimulatedBaselinePing are not 0, then game traffic scoring collection is halted and the simulated value is fed in its place."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GSimulateGameplayProtectionBaselinePing = 0.0f;
	static FAutoConsoleVariableRef CVarDLBWSimulateGameplayProtectionPingVarianceBaseline(
		TEXT("net.DLBW.SimulatedBaselinePing"),
		GSimulateGameplayProtectionBaselinePing,
		TEXT("An estimate of the baseline ping in milliseconds. When this value and net.DLBW.SimulatedPingVarianceAvg are not 0, then game traffic scoring collection is halted and the simulated value is fed in its place."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GProtectionSimulationVarianceProportion = 0.0f;
	static FAutoConsoleVariableRef CVarDLBWGProtectionSimulationVarianceProportion(
		TEXT("net.DLBW.SimulatedVariance"),
		GProtectionSimulationVarianceProportion,
		TEXT("A 0-1 percentage. This value is used as a +/- variance when simulating packet loss and ping variance."),
		ECVF_Default);

	static float GGameplayQualityScoringDelta = 0.05f;
	static FAutoConsoleVariableRef CVarDLBWGameplayQualityScoringDelta(
		TEXT("net.DLBW.QualityScoringDelta"),
		GGameplayQualityScoringDelta,
		TEXT("A 0-1 value used to determine if enough of a change has occurred with gameplay scoring to apply a padding change."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static bool GEnableReactiveGameplayProtection = true;
	static FAutoConsoleVariableRef CVarDLBWEnableReactiveGameplayProtection(
		TEXT("net.DLBW.EnableReactiveGameplayProtection"),
		GEnableReactiveGameplayProtection,
		TEXT("If true, use the Reactive protection algorithm instead of the Adaptive Gameplay approach."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static int32 GReactiveGameplayWindowCount = 6;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayWindowCount(
		TEXT("net.DLBW.ReactiveGameplayWindowCount"),
		GReactiveGameplayWindowCount,
		TEXT("Number of reactive gameplay windows to measure bandwidth over. The total time covered by these windows is this value multiplied by GReactiveGameplayWindowTimeSeconds. Must be 2 or more."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GReactiveGameplayWindowTimeSeconds = 5.0f;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayWindowTimeSeconds(
		TEXT("net.DLBW.ReactiveGameplayWindowTimeSeconds"),
		GReactiveGameplayWindowTimeSeconds,
		TEXT("Number of seconds in between reactive gameplay windows. A lower value means a faster adjustment of Target Bandwidth, but makes for less accurate ping averages"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static int32 GReactiveGameplayNumRatingSegments = 10;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayNumRatingSegments(
		TEXT("net.DLBW.ReactiveGameplayNumRatingSegments"),
		GReactiveGameplayNumRatingSegments,
		TEXT("Number of reactive gameplay rating segments that define the different target bandwidth values that it moves up and down between. Must be 2 or more."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);	

	static int32 GReactiveGameplayLowestRatingSegmentKbps = 4000;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayLowestRatingSegmentKbps(
		TEXT("net.DLBW.ReactiveGameplayLowestRatingSegmentKbps"),
		GReactiveGameplayLowestRatingSegmentKbps,
		TEXT("The bottom most rating bucket will start at this value in Kbps. The reactive system will not try to throttle lower than this value"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GReactiveGameplayThresholdRatingExponent = 2.0f;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayThresholdRatingExponent(
		TEXT("net.DLBW.ReactiveGameplayThresholdRatingExponent"),
		GReactiveGameplayThresholdRatingExponent,
		TEXT("When calculating the bucket ratings (amount of bandwidth per bucket) what exponent is used to divide up the buckets. Higher values give more buckets to the low end bandwidth."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GReactiveGameplayPingDiffMinimumMs = 5.0f;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayPingDiffMinimumMs(
		TEXT("net.DLBW.ReactiveGameplayPingDiffMinimumMs"),
		GReactiveGameplayPingDiffMinimumMs,
		TEXT("When calculating whether a window has better/worse ping than before, the diff needs to be at least this much in Milliseconds."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GReactiveGameplayPingDiffProportion = 0.05f;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayPingDiffProportion(
		TEXT("net.DLBW.ReactiveGameplayPingDiffProportion"),
		GReactiveGameplayPingDiffProportion,
		TEXT("When calculating whether a window has better/worse ping than before, the diff needs to be at least this much, as a proportion of the AvgPing (e.g 0.05 would be at least 5% of the current ping)"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static float GReactiveGameplayPacketLossThreshold = 0.05f;
	static FAutoConsoleVariableRef CVarDLBWReactiveGameplayPacketLossThreshold(
		TEXT("net.DLBW.ReactiveGameplayPacketLossThreshold"),
		GReactiveGameplayPacketLossThreshold,
		TEXT("When calculating whether a window has better/worse PacketLoss than before, the diff needs to be at least this much in PacketLossPercent"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	// Command to print logging information
	FAutoConsoleCommand FDLBWShowBandwidthTelemetry(
		TEXT("net.DLBW.PrintTelemetry"),
		TEXT("Prints a snapshot of the allocator data for logging purposes."),
		FConsoleCommandDelegate::CreateLambda([]()
			{
				UDownlinkBandwidthAllocatorSubsystem* Allocator = GEngine ? GEngine->GetEngineSubsystem<UDownlinkBandwidthAllocatorSubsystem>() : nullptr;
				if (Allocator)
				{
					Allocator->LogAllocatorState(true);
				}
			}),
		ECVF_Cheat);

	// a temporary cvar to assist with testing until the final conversion for the system has occured
	static bool GAddTestConfigurationForIAX = false;
	static FAutoConsoleVariableRef CVarAddTestConfigurationForIAX(
		TEXT("net.BA.AddTestingIAXService"),
		GAddTestConfigurationForIAX,
		TEXT("If true, Bandwidth Allocator will add a hard-coded testing configuration for IAX to unblock testing."),
		ECVF_Default);
}

/// Non-Member Functions
FString UE::BandwidthAllocatorInterface::LexToString(EBandwidthPriority Value)
{
	switch (Value)
	{
	case EBandwidthPriority::HighPriority:
		return TEXT("HighPriority");
	case EBandwidthPriority::MediumPriority:
		return TEXT("MediumPriority");
	case EBandwidthPriority::LowPriority:
		return TEXT("LowPriority");
	default:
		return TEXT("WhenAvailable");
	}
}

FString UE::BandwidthAllocatorInterface::LexToString(EReactiveGameplayProtectionProbeStateDirection Value)
{
	switch (Value)
	{
	case UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth:
		return TEXT("Decreasing");
	case UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection::IncreasingBandwidth:
		return TEXT("Increasing");
	default:
		return TEXT("Holding");
	}
}

namespace DLBWServiceConfig
{
	UE::BandwidthAllocatorInterface::EBandwidthPriority StringToLex(const FString& EnumString)
	{
		if (EnumString.Contains(TEXT("High")))
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;
		}
		else if (EnumString.Contains(TEXT("Medium")))
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::MediumPriority;
		}
		else if (EnumString.Contains(TEXT("Low")))
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::LowPriority;
		}
		else
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::WhenAvailable;
		}
	};

	UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData ConvertConfigServiceDataToAllocatorServiceData(const FBandwidthServiceInitialConfigData& ConfigData)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData ServiceData;
		ServiceData.ServiceName = ConfigData.ServiceName;
		ServiceData.bActiveConnection = ConfigData.bActiveConnection;
		ServiceData.BandwidthThrottleLimitInKbps = ConfigData.BandwidthThrottleLimitInKbps;
		ServiceData.GuaranteedBandwidthInKbps = ConfigData.GuaranteedBandwidthInKbps;
		ServiceData.IdleGameplayPriority = StringToLex(ConfigData.IdlePriorityString);
		ServiceData.InGameplayPriority = StringToLex(ConfigData.GameplayPriorityString);
		return ServiceData;
	}
}

void UDownlinkBandwidthServiceConfig::PostReloadConfig(class FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	// While inactive the signups are queued, and activation signs the configured services up again anyway
	if (UDownlinkBandwidthAllocatorSubsystem* Allocator = GEngine ? GEngine->GetEngineSubsystem<UDownlinkBandwidthAllocatorSubsystem>() : nullptr)
	{
		Allocator->SignUpConfiguredServices();
	}
}

UDownlinkBandwidthAllocatorSubsystem* UDownlinkBandwidthAllocatorSubsystem::Get(const UWorld* World)
{
	if (!GEngine || !World || World->GetNetMode() == NM_DedicatedServer)
	{
		return nullptr;
	}

	return GEngine->GetEngineSubsystem<UDownlinkBandwidthAllocatorSubsystem>();
}

bool UDownlinkBandwidthAllocatorSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}

	// Only create an instance if there is no game-side override implementation
	TArray<UClass*> ChildClasses;
	GetDerivedClasses(GetClass(), ChildClasses, false);
	if (ChildClasses.Num() > 0)
	{
		return false;
	}

	return Super::ShouldCreateSubsystem(Outer);
}

void UDownlinkBandwidthAllocatorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	check(IsInGameThread());

	IModularFeatures::Get().RegisterModularFeature(GetModularFeatureName(), this);

	if (GIsEditor)
	{
		#if WITH_EDITOR
			PIEStartedHandle = FWorldDelegates::OnPIEStarted.AddUObject(this, &UDownlinkBandwidthAllocatorSubsystem::HandlePIEStarted);
			EndPlayMapHandle = FGameDelegates::Get().GetEndPlayMapDelegate().AddUObject(this, &UDownlinkBandwidthAllocatorSubsystem::HandleEndPlayMap);
		#endif // WITH_EDITOR
	}
	else
	{
		ActivateAllocator();
	}
}

#if WITH_EDITOR
void UDownlinkBandwidthAllocatorSubsystem::HandlePIEStarted(UGameInstance* GameInstance)
{
	// the DS and later PIE clients should not trigger additional activations
	if (!GameInstance || GameInstance->IsDedicatedServerInstance() || bAllocatorActive)
	{
		return;
	}

	ActivateAllocator();
}

void UDownlinkBandwidthAllocatorSubsystem::HandleEndPlayMap()
{
	if (!bAllocatorActive)
	{
		return;
	}

	UE_LOGF(LogDownlinkBandwidthAllocator, Log, "PIE session ended, tearing down allocator");
	DeactivateAllocator();
}
#endif // WITH_EDITOR

void UDownlinkBandwidthAllocatorSubsystem::Deinitialize()
{
	if (bAllocatorActive)
	{
		DeactivateAllocator();
	}

	if (GIsEditor)
	{
		#if WITH_EDITOR
			FWorldDelegates::OnPIEStarted.Remove(PIEStartedHandle);
			FGameDelegates::Get().GetEndPlayMapDelegate().Remove(EndPlayMapHandle);
		#endif // WITH_EDITOR
	}

	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);

	Super::Deinitialize();
}

void UDownlinkBandwidthAllocatorSubsystem::ActivateAllocator()
{
	check(IsInGameThread());

	if (bAllocatorActive)
	{
		return;
	}
	bAllocatorActive = true;

	StartAllocation();

	// Queued behind any signups that arrived while inactive, so the configured values win for a service that appears in both
	SignUpConfiguredServices();
	SetInterfaceReady(true);

	OnAllocatorInitialized();

	// make sure any pre-existing game instance are passed through
	const TIndirectArray<FWorldContext>& WorldContextsList = GEngine->GetWorldContexts();
	for (const FWorldContext& WorldContext : WorldContextsList)
	{
		if (WorldContext.WorldType == EWorldType::Game || WorldContext.WorldType == EWorldType::PIE)
		{
			HandleGameInstanceStarted(WorldContext.OwningGameInstance);
		}
	}

	GameInstanceStartHandle = FWorldDelegates::OnStartGameInstance.AddUObject(this, &UDownlinkBandwidthAllocatorSubsystem::HandleGameInstanceStarted);
}

void UDownlinkBandwidthAllocatorSubsystem::HandleGameInstanceStarted(UGameInstance* GameInstance)
{
	if (!GameInstance || GameInstance->IsDedicatedServerInstance())
	{
		return;
	}

	OnClientGameInstanceStarted(GameInstance);
}

void UDownlinkBandwidthAllocatorSubsystem::DeactivateAllocator()
{
	FWorldDelegates::OnStartGameInstance.Remove(GameInstanceStartHandle);
	GameInstanceStartHandle.Reset();

	OnAllocatorDeinitialized();

	SetInterfaceReady(false);

	StopAllocation();

	bAllocatorActive = false;
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfig, bool bAlsoUpdateDefinedConfig /*= false*/)
{
	SetDynamicConfig(DynamicConfig);
	if (bAlsoUpdateDefinedConfig)
	{
		UpdateDefinedConfigFromDynamicConfig();
	}
}

bool UDownlinkBandwidthAllocatorSubsystem::IsBandwidthMeasurementInProgress() const
{
	if (IBandwidthMeasurementToolFeature* MeasurementTool = GetMeasurementToolFeature())
	{
		return MeasurementTool->IsBandwidthBeingMeasured();
	}
	return false;
}

double UDownlinkBandwidthAllocatorSubsystem::GetLastCompletedBandwidthMeasurementTimeSec() const
{
	// Reports no measurement while inactive, so services do not sign up between PIE sessions
	return bAllocatorReady ? GetLastMeasurementTimeSec() : 0.0;
}

void UDownlinkBandwidthAllocatorSubsystem::RequestBandwidthMeasurement()
{
	if (IBandwidthMeasurementToolFeature* MeasurementTool = GetMeasurementToolFeature())
	{
		MeasurementTool->BeginMeasurement();
	}
	else
	{
		UE_LOGF(LogDownlinkBandwidthAllocator, Verbose, "RequestMeasurement ignored, no bandwidth measurement tool is registered.");
	}
}

void UDownlinkBandwidthAllocatorSubsystem::RecordGameplayBandwidthProtectionScoring(const UE::BandwidthAllocatorInterface::FGameplayBandwidthProtectionScoring& NewGameplayBandwidthScoring)
{
	const float PacketLossSimVariationRange = DLBW::GProtectionSimulationVarianceProportion;
	const float PingVarianceSimVariationRange = DLBW::GSimulateGameplayProtectionPingVarianceAvg * DLBW::GProtectionSimulationVarianceProportion;

	UE::BandwidthAllocatorInterface::FGameplayBandwidthProtectionScoring SimulationScore = NewGameplayBandwidthScoring;
	const float CalculatedPacketLossSimValue = FMath::RandRange(-1.0f * PacketLossSimVariationRange, PacketLossSimVariationRange) + DLBW::GSimulateGameplayProtectionPacketLossProportion;
	SimulationScore.PacketLossProportion = FMath::Clamp(CalculatedPacketLossSimValue, 0.0f, 1.0f);
	const float CalculatedPingVarianceSimValue = FMath::RandRange(-1.0f * PingVarianceSimVariationRange, PingVarianceSimVariationRange) + DLBW::GSimulateGameplayProtectionPingVarianceAvg;
	SimulationScore.AveragePingVarianceMS = FMath::Max(CalculatedPingVarianceSimValue, 0.0f);
	SimulationScore.BaselinePingMS = FMath::Max(DLBW::GSimulateGameplayProtectionBaselinePing, 0.0f);

	const bool bIsSimulatingLatency = DLBW::GSimulateGameplayProtectionPingVarianceAvg > 0.0f && DLBW::GSimulateGameplayProtectionBaselinePing > 0.0f;
	const bool bShouldUseSimulationValue = DLBW::GSimulateGameplayProtectionPacketLossProportion > 0.0f || bIsSimulatingLatency;

	CurrentGameplayNetworkingScore = (bShouldUseSimulationValue) ? SimulationScore : NewGameplayBandwidthScoring;

	CalculateReactiveGameplayBandwidth(NewGameplayBandwidthScoring.LocalExactPing, NewGameplayBandwidthScoring.PacketLossProportion, FPlatformTime::Seconds());
}

void UDownlinkBandwidthAllocatorSubsystem::SetDistributionGameplayState(UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState State)
{
	UE::TScopeLock Lock(Mutex);

	if (CurrentGameplayPriorityState != State)
	{
		bForceServiceBandwidthCallback = true;// Require an update so that services can act on changing gameplay state
		CurrentGameplayPriorityState = State;
		bGameplayStateChangedSinceCapUpdate = true;
		SortTrackedServicesByPriority();
		OnAllocatorStateChange.Broadcast(CurrentGameplayPriorityState);

		CalculatePriorityBucketsAndDistributeBandwidth();
	}
}

FBandwidthAllocatorTelemetry UDownlinkBandwidthAllocatorSubsystem::GetTelemetrySnapshot() const
{
	FBandwidthAllocatorTelemetry Telemetry;

	// Copy DLBW-local data under the lock
	{
		UE::TScopeLock Lock(Mutex);

		Telemetry.EffectiveBandwidthKbps = CapKbps;
		Telemetry.NumRegisteredSystems = TrackedServices.Num();
		Telemetry.DecisionCount = TelemetryDecisionCount;
		Telemetry.ReallocationCount = TelemetryReallocationCount;
		Telemetry.AllocatorErrors = TelemetryAllocatorErrors;
		Telemetry.bInGameplay = (CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay);

		// These are averaged over every in-gameplay tick since the last ResetTelemetryCounters, rather than sampled at flush time.
		if (TelemetryGameplaySampleCount > 0)
		{
			const double InvSampleCount = 1.0 / static_cast<double>(TelemetryGameplaySampleCount);
			Telemetry.AverageGameplayNetworkingScorePercentage = static_cast<float>(TelemetryGameplayScoreSum * InvSampleCount * 100.0);
			Telemetry.PercentageTimeActivePadding = static_cast<float>(TelemetryGameplayPaddingActiveCount * InvSampleCount * 100.0);
		}

		// The padding average uses its own denominator, since ticks with no padding applied are excluded from the sum.
		if (TelemetryGameplayPaddingActiveCount > 0)
		{
			Telemetry.AdditionalGameplayBandwidthPaddingKbps = static_cast<int32>(TelemetryGameplayPaddingKbpsSum / static_cast<double>(TelemetryGameplayPaddingActiveCount));
		}

		// The delta uses its own denominator, since ticks where the score did not move are excluded from the sum.
		if (TelemetryGameplayScoreDeltaSampleCount > 0)
		{
			const double InvDeltaSampleCount = 1.0 / static_cast<double>(TelemetryGameplayScoreDeltaSampleCount);
			Telemetry.AverageGameplayNetworkingScoreDeltaPercentage = static_cast<float>(TelemetryGameplayScoreDeltaSum * InvDeltaSampleCount * 100.0);
		}

		// Windows have a fixed length, so the proportion of windows is the proportion of gameplay time
		Telemetry.ReactiveWindowCount = TelemetryReactiveWindowCount;
		if (TelemetryReactiveWindowCount > 0)
		{
			const double InvWindowCount = 1.0 / static_cast<double>(TelemetryReactiveWindowCount);
			Telemetry.ReactiveAverageTargetBandwidthKbps = static_cast<int32>(TelemetryReactiveTargetKbpsSum * InvWindowCount);
			Telemetry.ReactivePercentageTimeAtMaxRating = static_cast<float>(TelemetryReactiveMaxRatingCount * InvWindowCount * 100.0);
			Telemetry.ReactivePercentageTimeAtMinRating = static_cast<float>(TelemetryReactiveMinRatingCount * InvWindowCount * 100.0);

			// Ties go to the lowest rating
			int32 MostCommonRatingCount = 0;
			for (int32 Rating = 0; Rating < TelemetryReactiveRatingWindowCounts.Num(); ++Rating)
			{
				if (TelemetryReactiveRatingWindowCounts[Rating] > MostCommonRatingCount)
				{
					MostCommonRatingCount = TelemetryReactiveRatingWindowCounts[Rating];
					Telemetry.ReactiveMostCommonRating = Rating;
				}
			}
		}

		if (TelemetryReactiveTargetCapPercentSampleCount > 0)
		{
			Telemetry.ReactiveAverageTargetCapPercentage = static_cast<float>(TelemetryReactiveTargetCapPercentSum / static_cast<double>(TelemetryReactiveTargetCapPercentSampleCount));
		}

		if (TelemetryReactivePingDiffSampleCount > 0)
		{
			Telemetry.ReactiveAveragePingDiffMs = static_cast<float>(TelemetryReactivePingDiffSum / static_cast<double>(TelemetryReactivePingDiffSampleCount));
		}

		Telemetry.ReactiveLowUsageWindowCount = TelemetryReactiveLowUsageWindowCount;
		if (TelemetryReactiveLowUsageWindowCount > 0)
		{
			Telemetry.ReactiveAveragePingLowUsageMs = static_cast<float>(TelemetryReactiveLowUsagePingSum / static_cast<double>(TelemetryReactiveLowUsageWindowCount));
		}

		Telemetry.ReactiveWorseQualityWindowCount = TelemetryReactiveWorseQualityWindowCount;
		if (TelemetryReactiveWorseQualityWindowCount > 0)
		{
			Telemetry.ReactiveAveragePingWorseQualityMs = static_cast<float>(TelemetryReactiveWorseQualityPingSum / static_cast<double>(TelemetryReactiveWorseQualityWindowCount));
		}

		if (TelemetryReactiveLowUsageWindowCount > 0 && TelemetryReactiveWorseQualityWindowCount > 0)
		{
			Telemetry.ReactivePingImprovementUnderLowBandwidthMs = Telemetry.ReactiveAveragePingWorseQualityMs - Telemetry.ReactiveAveragePingLowUsageMs;
		}

		//Do a copy so that it can be used outside of the Mutex Lock
		Telemetry.AverageUsagePerService = TelemetryAverageUsagePerService;
	}
	
	Telemetry.bEnforcing = HasValueEnforcementPassed();
	Telemetry.RolloutPercentage = DefinedConfig.RolloutPercentage;
	Telemetry.BandwidthPercentage = DefinedConfig.BandwidthProportionToUse;
	Telemetry.MinGameplayReserveKbps = MinReservedGameplayBandwidthKbps;
	
	Telemetry.bIsGameplayProtectionEnabled = DefinedConfig.EnableAdditionalGameplayProtection;
	Telemetry.PacketLossSoftPercentage = DefinedConfig.GameplayQualityPaddingLossLower * 100.0f;
	Telemetry.PacketLossHardPercentage = DefinedConfig.GameplayQualityPaddingLossUpper * 100.0f;
	Telemetry.PingVarianceSoftPercentage = DefinedConfig.GameplayQualityPaddingLatencyLower * 100.0f;
	Telemetry.PingVarianceHardPercentage = DefinedConfig.GameplayQualityPaddingLatencyUpper * 100.0f;

	Telemetry.GameplayNetworkingScoreDeltaPercentage = DefinedConfig.GameplayQualityScoringDelta * 100.0f;

	Telemetry.bIsReactiveGameplayProtectionEnabled = DefinedConfig.EnableReactiveGameplayProtection;

	IBandwidthMeasurementToolFeature* MeasurementTool = GetMeasurementToolFeature();
	if (LastMeasurementTimeSec > 0.0 && MeasurementTool)
	{
		const FBandwidthSnapshotData& MeasurementData = MeasurementTool->GetTelemetryData();

		Telemetry.bMeasurementSuccess = (MeasurementData.RecentMeasurementInBps > 0);
		Telemetry.MeasurementResult = Telemetry.bMeasurementSuccess ? TEXT("Success") : TEXT("Failed");
		Telemetry.MeasuredBandwidthKbps = static_cast<int32>(MeasurementData.RecentMeasurementInBps / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);
		Telemetry.MeasurementDurationSec = static_cast<float>(MeasurementData.RecentMeasurementTime);
		Telemetry.MeasurementRequestCount = static_cast<int32>(MeasurementData.FinishRequestCount);
		Telemetry.MeasurementCompletedCount = static_cast<int32>(MeasurementData.CompleteRequestCount);
		Telemetry.MeasurementHistoryCount = static_cast<int32>(MeasurementData.RecentMeasurementCount);
		Telemetry.MeasurementAverageKbps = static_cast<int32>(MeasurementData.RecentAverageInBps / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);

		if (const TOptional<IBandwidthMeasurementToolFeature::FMeasurementQualityStats> QualityStats = MeasurementTool->ComputeMeasurementQuality())
		{
			Telemetry.MeasurementVariancePercent = QualityStats->VariancePercent;
			Telemetry.MeasurementMinKbps = static_cast<int32>(QualityStats->MinBps / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);
			Telemetry.MeasurementMaxKbps = static_cast<int32>(QualityStats->MaxBps / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);
		}
	}

	return Telemetry;
}

void UDownlinkBandwidthAllocatorSubsystem::ResetTelemetryCounters()
{
	UE::TScopeLock Lock(Mutex);

	TelemetryDecisionCount = 0;
	TelemetryReallocationCount = 0;
	TelemetryAllocatorErrors = 0;

	TelemetryGameplayScoreSum = 0.0;
	TelemetryGameplayScoreDeltaSum = 0.0;
	TelemetryGameplayPaddingKbpsSum = 0.0;
	TelemetryGameplaySampleCount = 0;
	TelemetryGameplayPaddingActiveCount = 0;
	TelemetryGameplayScoreDeltaSampleCount = 0;

	ResetReactiveTelemetryCounters();

	// Also reset service usage tracking
	TelemetryAverageUsagePerService.Empty();
}

TArray<FBandwidthServiceSnapshot> UDownlinkBandwidthAllocatorSubsystem::GetServiceSnapshots() const
{
	UE::TScopeLock Lock(Mutex);

	TArray<FBandwidthServiceSnapshot> Snapshots;
	Snapshots.Reserve(TrackedServices.Num());

	for (const TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		FBandwidthServiceSnapshot& Snapshot = Snapshots.AddDefaulted_GetRef();
		Snapshot.ServiceID = ServicePair.Key;
		Snapshot.ServiceName = ServicePair.Value.ServiceName;
		Snapshot.AllotedBandwidthKbps = ServicePair.Value.AllotedBandwidthKbps;
		Snapshot.BandwidthUtilizationKbps = ServicePair.Value.BandwidthUtilizedByServiceKbps;
	}

	return Snapshots;
}

void UDownlinkBandwidthAllocatorSubsystem::ResetInternalState()
{
	{
		UE::TScopeLock Lock(Mutex);

		// Collected first because unregistering redistributes, which rebuilds TrackedServices.
		TArray<UE::BandwidthAllocatorInterface::FServiceHandleID> ServicesToUnregister;
		TrackedServices.GetKeys(ServicesToUnregister);

		for (UE::BandwidthAllocatorInterface::FServiceHandleID ServiceID : ServicesToUnregister)
		{
			UnregisterMonitoredService(ServiceID);
		}

		PriorityBucketMapping.Empty();
		NextServiceId = UE::BandwidthAllocatorInterface::InvalidServiceHandle;

		CapKbps = 0;
		ReservedGameplayBandwidthKbps = UE::BandwidthAllocatorInterface::DefaultReservedGameplayBandwidthKbps;
		MinReservedGameplayBandwidthKbps = UE::BandwidthAllocatorInterface::DefaultMinReservedGameplayBandwidthKbps;

		ResetGameplayProtectionState();
		CurrentBandwidthUsageKbps = 0.0;

		CurrentGameplayPriorityState = UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay;

		TelemetryDecisionCount = 0;
		TelemetryReallocationCount = 0;
		TelemetryAllocatorErrors = 0;
		TelemetryGameplayScoreSum = 0.0;
		TelemetryGameplayScoreDeltaSum = 0.0;
		TelemetryGameplayPaddingKbpsSum = 0.0;
		TelemetryGameplaySampleCount = 0;
		TelemetryGameplayPaddingActiveCount = 0;
		TelemetryGameplayScoreDeltaSampleCount = 0;
		ResetReactiveTelemetryCounters();

		bCanPriorityBucketBandwidthCapErrorLog = true;
		bForceServiceBandwidthCallback = true;

		CachedDynamicConfig = FBandwidthAllocatorDynamicConfig{};

		PendingSignups.Reset();
		PendingServiceCallbacks.Reset();

#if CSV_PROFILER_STATS
		CsvPreviousDecisionCount = 0;
		CsvPreviousReallocationCount = 0;
		CsvPreviousAllocatorErrors = 0;
		bCSVMetadataSet = false;
#endif
	}

	{
		UE::TScopeLock BandwidthLock(BandwidthChangedMutex);
		LastMeasurementTimeSec = 0.0;
		LastBandwidthMeasurementBps = 0;
		bAvailableBandwidthChanged = true;
	}

	UpdateDefinedConfigFromCVars();
}

int32 UDownlinkBandwidthAllocatorSubsystem::GetNumRegisteredServices() const
{
	UE::TScopeLock Lock(Mutex);
	return TrackedServices.Num();
}

void UDownlinkBandwidthAllocatorSubsystem::SetReservedGameplayBandwidthCap()
{
	// collect first active local player
	// This is performed on Tick specifically to cover the edge case with multiple clients in PIE
	APlayerController* FirstLocalPC = nullptr;
	const TIndirectArray<FWorldContext>& WorldContextsList = GEngine->GetWorldContexts();
	for (const FWorldContext& WorldContext : WorldContextsList)
	{
		if (WorldContext.WorldType != EWorldType::Game && WorldContext.WorldType != EWorldType::PIE)
		{
			continue;
		}

		// GameInstance shouldn't be a problem but a sanitization check for the needed DS check after
		// PIE can have a nullptr for World though, so that is needed
		if (!WorldContext.OwningGameInstance || !WorldContext.World())
		{
			continue;
		}

		if (WorldContext.OwningGameInstance->IsDedicatedServerInstance())
		{
			continue;
		}

		if (ULocalPlayer* LocalClient = WorldContext.World()->GetFirstLocalPlayerFromController())
		{
			if (APlayerController* LocalPC = LocalClient->GetPlayerController(WorldContext.World()))
			{
				FirstLocalPC = LocalPC;
				break;
			}
		}
	}

	if (FirstLocalPC)
	{
		const int32 CurrentMaxRate = FirstLocalPC->GetMaxInternetClientRateInKbps();
		if (CurrentMaxRate != ReservedGameplayBandwidthKbps)
		{
			SetGameplayBandwidthCap(CurrentMaxRate);
		}
	}
}

void UDownlinkBandwidthAllocatorSubsystem::Tick()
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_DownlinkBandwidthAllocator_Tick);

	//If CVars have changed, then we need to update the config
	bool ExpectedValue = true;
	if (std::atomic_compare_exchange_strong(&DLBW::bDefinedConfigNeedsUpdating, &ExpectedValue, false))
	{
		UE_LOGF(LogDownlinkBandwidthAllocator, Log, "UDownlinkBandwidthAllocatorSubsystem::DefinedConfigNeedsUpdating");
		UpdateDefinedConfigFromCVars();
		if (DLBW::GEnableDynamicConfig)
		{
			UpdateDefinedConfigFromDynamicConfig();
		}
	}

#if CSV_PROFILER_STATS
	if (bAvailableBandwidthChanged || !bCSVMetadataSet)
	{
		UpdateCsvMetadata();
	}
#endif

	// This should be the only place where we look up the specific bandwidth value we want to use
	{
		UE::TScopeLock Lock(BandwidthChangedMutex);
		const bool bGameplayStateChanged = bGameplayStateChangedSinceCapUpdate.exchange(false);
		if (bAvailableBandwidthChanged || bGameplayStateChanged)
		{
			// Apply bandwidth overrides in priority order if set:
			// Preset CapOverrideKbps > GBandwidthOverrideAmountKbps > LastBandwidthMeasurementBps > GDefaultBandwidthToAllocate
			int32 AvailableBandwidthKbps = DLBW::GDefaultBandwidthToAllocate;
			const int32 CapOverrideKbps = GetCapOverrideKbps();
			if (CapOverrideKbps > 0)
			{
				AvailableBandwidthKbps = CapOverrideKbps;
			}
			else if (LastBandwidthMeasurementBps > 0)
			{
				AvailableBandwidthKbps = static_cast<int32>(LastBandwidthMeasurementBps / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);
			}

			// Always apply Percentage scaling to total bandwidth use, so we're simulating the size of client bandwidth correctly
			const float ScaledAvailableBandwidthKbps = static_cast<float>(AvailableBandwidthKbps) * GetActiveBandwidthProportion();
			AvailableBandwidthKbps = static_cast<int32>(ScaledAvailableBandwidthKbps);
			SetIncomingBandwidthCap(AvailableBandwidthKbps);
			bAvailableBandwidthChanged = false;
		}
	}

	// Called as a background poll to see if redistribution is needed
	CalculatePriorityBucketsAndDistributeBandwidth();

	// One sample per poll interval, whatever number of times CalculatePriorityBucketsAndDistributeBandwidth ran this tick
	AccumulateGameplayProtectionTelemetry();

	AccumulateServiceUsageTelemetry();

#if CSV_PROFILER_STATS
	UpdateCsvStats();
#endif

	LogAllocatorState(DLBW::GEnableLogPrinting);
}

void UDownlinkBandwidthAllocatorSubsystem::StartAllocation()
{
	ApplyAllocatorConfig();

	UpdateDefinedConfigFromCVars();

	{
		UE::TScopeLock Lock(Mutex);
		ResetGameplayProtectionState();
	}

	// The reactive limit is cleared, so the next Tick must recalculate the available bandwidth
	// This block can not go inside ResetGameplayProtectionState due to lock conflicts
	{
		UE::TScopeLock BandwidthLock(BandwidthChangedMutex);
		bAvailableBandwidthChanged = true;
	}

	std::random_device Device;
	std::mt19937 Generator(Device());
	std::uniform_real_distribution<float> Distribution(0.0f, 100.0f);

	// A value in the range [0..100), EG. inclusive of 0, exclusive of 100.
	RolloutPercentage = Distribution(Generator);

	// Set an initial value
	SetIncomingBandwidthCap(DLBW::GDefaultBandwidthToAllocate);

	// Bind to ModularFeatures to access the BandwidthMeasurementTool
	ModularFeatureRegisteredHandle = IModularFeatures::Get().OnModularFeatureRegistered().AddUObject(
		this, &UDownlinkBandwidthAllocatorSubsystem::HandleModularFeatureRegistered);

	//If modular feature is already available, then call the registration on it now
	if (IModularFeature* MeasurementToolFeature = GetMeasurementToolFeature())
	{
		HandleModularFeatureRegistered(IBandwidthMeasurementToolFeature::GetModuleFeatureName(), MeasurementToolFeature);
	}

	// Due to this Initialize call happening before CVar overrides are applied, callbacks for CVars can
	//happen in an order-dependent way, so instead of updating values in lambdas, we flag bAvailableBandwidthChanged and update the bandwidth in a single place inside Tick()
	DLBW::CVarDLBWBandwidthOverride->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda(
		[this](IConsoleVariable* ConsoleVariable)
		{
			UE::TScopeLock Lock(BandwidthChangedMutex);
			bAvailableBandwidthChanged = true;
		}));

	DLBW::CVarDLBWDefaultBandwidthToAllocate->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda(
		[this](IConsoleVariable* ConsoleVariable) 
		{
			UE::TScopeLock Lock(BandwidthChangedMutex);
			bAvailableBandwidthChanged = true;
		}));

	// return true for reschedule
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float InDeltaSeconds)->bool
		{
			// let's us evaluate distribution on time cycle needs should anything change
			PollAllocator();
			return true;
		}), DLBW::CVarDLBWDistributionPolling.GetValueOnAnyThread());
}

void UDownlinkBandwidthAllocatorSubsystem::StopAllocation()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	TickHandle.Reset();

	{
		UE::TScopeLock Lock(Mutex);
		PriorityBucketMapping.Empty();
	}

	if (ModularFeatureRegisteredHandle.IsValid())
	{
		IModularFeatures::FScopedLockModularFeatureList ModularFeatureLock;
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(ModularFeatureRegisteredHandle);
		ModularFeatureRegisteredHandle.Reset();
	}

	DLBW::CVarDLBWBandwidthOverride->ClearOnChangedCallback();
	DLBW::CVarDLBWDefaultBandwidthToAllocate->ClearOnChangedCallback();

	// The tool belongs to a game instance that is going away, and a later activation binds the next one
	UE::TScopeLock BandwidthLock(BandwidthChangedMutex);
	BoundMeasurementTool = nullptr;
}

void UDownlinkBandwidthAllocatorSubsystem::PollAllocator()
{
	// This needs to be set before tick so gameplay allocations correctly reserve for replication
	SetReservedGameplayBandwidthCap();

	Tick();
}

void UDownlinkBandwidthAllocatorSubsystem::SetInterfaceReady(bool bIsReady)
{
	if (bIsReady)
	{
		UE::TScopeLock Lock(Mutex);
		bAllocatorReady = true;

		TArray<UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData> Signups = MoveTemp(PendingSignups);
		PendingSignups.Reset();
		for (UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& Signup : Signups)
		{
			ApplyServiceSignup(MoveTemp(Signup));
		}
	}
	else
	{
		bAllocatorReady = false;
	}

	OnAllocatorReadyCheck.Broadcast(bIsReady);
}

void UDownlinkBandwidthAllocatorSubsystem::ApplyServiceSignup(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData&& ServiceData)
{
	UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData BandwidthConfig;
	BandwidthConfig.BandwidthThrottleLimitInKbps = ServiceData.BandwidthThrottleLimitInKbps;
	BandwidthConfig.GuaranteedBandwidthInKbps = ServiceData.GuaranteedBandwidthInKbps;
	BandwidthConfig.InGameplayPriority = ServiceData.InGameplayPriority;
	BandwidthConfig.IdleGameplayPriority = ServiceData.IdleGameplayPriority;

	UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback Callback = MoveTemp(ServiceData.OnBandwidthUpdate);
	if (Callback.IsSet())
	{
		PendingServiceCallbacks.Remove(ServiceData.ServiceName);
	}
	else
	{
		PendingServiceCallbacks.RemoveAndCopyValue(ServiceData.ServiceName, Callback);
	}

	// Re-signup of a known service (e.g. config hotfix) refreshes its config rather than being ignored
	UE::BandwidthAllocatorInterface::FServiceHandleID ServiceID = GetServiceHandleByName(ServiceData.ServiceName);
	if (ServiceID != UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		UpdateServiceConfig(ServiceID, BandwidthConfig);
	}
	else
	{
		ServiceID = RegisterMonitoredService(ServiceData.ServiceName, BandwidthConfig, ServiceData.bActiveConnection);
	}

	if (Callback.IsSet())
	{
		UpdateServiceAllocationCallback(ServiceID, MoveTemp(Callback));
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ApplyAllocatorConfig()
{
	SetGameplayBandwidthCapMinimum(GetDefault<UDownlinkBandwidthAllocatorConfig>()->MinimumGameplayReservedBandwidthInKbps);
	MarkConfigPresetsChanged();
}

void UDownlinkBandwidthAllocatorSubsystem::MarkConfigPresetsChanged()
{
	DLBW::bDefinedConfigNeedsUpdating = true;
}

void UDownlinkBandwidthAllocatorSubsystem::SignUpConfiguredServices()
{
	if (DLBW::GAddTestConfigurationForIAX)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData TestConfig;
		TestConfig.ServiceName = TEXT("HttpDispatcher");
		TestConfig.bActiveConnection = true;
		TestConfig.BandwidthThrottleLimitInKbps = 0;
		TestConfig.GuaranteedBandwidthInKbps = 0;
		TestConfig.InGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::LowPriority;
		TestConfig.IdleGameplayPriority = UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;

		InitiateAllocatorSignup(MoveTemp(TestConfig));
	}

	for (const FBandwidthServiceInitialConfigData& ConfigData : GetDefault<UDownlinkBandwidthServiceConfig>()->ConfiguredServices)
	{
		InitiateAllocatorSignup(DLBWServiceConfig::ConvertConfigServiceDataToAllocatorServiceData(ConfigData));
	}
}

void UDownlinkBandwidthAllocatorSubsystem::InitiateAllocatorSignup(UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData&& ServiceData)
{
	UE::TScopeLock Lock(Mutex);

	if (bAllocatorReady)
	{
		ApplyServiceSignup(MoveTemp(ServiceData));
		return;
	}

	UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData* ExistingServiceData = PendingSignups.FindByPredicate(
		[&ServiceData](const UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& Candidate)
		{
			return Candidate.ServiceName == ServiceData.ServiceName;
		});
	if (ExistingServiceData == nullptr)
	{
		PendingSignups.Add(MoveTemp(ServiceData));
		return;
	}

	// Keep the most recent signup per service, without losing a callback that only the earlier one carried
	if (!ServiceData.OnBandwidthUpdate.IsSet())
	{
		ServiceData.OnBandwidthUpdate = MoveTemp(ExistingServiceData->OnBandwidthUpdate);
	}
	*ExistingServiceData = MoveTemp(ServiceData);
}

void UDownlinkBandwidthAllocatorSubsystem::SetServiceCallback(const FString& ServiceName, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback)
{
	UE::TScopeLock Lock(Mutex);

	const UE::BandwidthAllocatorInterface::FServiceHandleID ServiceID = bAllocatorReady ? GetServiceHandleByName(ServiceName) : UE::BandwidthAllocatorInterface::InvalidServiceHandle;
	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		// A queued signup would otherwise apply its own, older callback over this one
		if (UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData* PendingSignup = PendingSignups.FindByPredicate(
			[&ServiceName](const UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& Candidate)
			{
				return Candidate.ServiceName == ServiceName;
			}))
		{
			PendingSignup->OnBandwidthUpdate = MoveTemp(AllocationCallback);
			PendingServiceCallbacks.Remove(ServiceName);
			return;
		}

		PendingServiceCallbacks.Add(ServiceName, MoveTemp(AllocationCallback));
		return;
	}

	UpdateServiceAllocationCallback(ServiceID, MoveTemp(AllocationCallback));
}

void UDownlinkBandwidthAllocatorSubsystem::ChangeServiceActiveState(const FString& ServiceName, bool bEnableServiceAllocation)
{
	if (bAllocatorReady)
	{
		SetActivationForService(GetServiceHandleByName(ServiceName), bEnableServiceAllocation);
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ChangeServiceBandwidthThrottleLimit(const FString& ServiceName, int32 NewThrottleLimitInKbps)
{
	if (bAllocatorReady)
	{
		UpdateServiceBandwidthThrottleLimit(GetServiceHandleByName(ServiceName), NewThrottleLimitInKbps);
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ChangeServiceGuaranteedBandwidth(const FString& ServiceName, int32 NewGuaranteedBandwidthInKbps)
{
	if (bAllocatorReady)
	{
		UpdateServiceGuaranteedAvailableBandwidth(GetServiceHandleByName(ServiceName), NewGuaranteedBandwidthInKbps);
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ChangeServiceInGameplayPriority(const FString& ServiceName, UE::BandwidthAllocatorInterface::EBandwidthPriority NewInGameplayAllocationPriority)
{
	if (bAllocatorReady)
	{
		ChangeServicePriority(GetServiceHandleByName(ServiceName), NewInGameplayAllocationPriority, UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay);
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ChangeServiceIdleGameplayPriority(const FString& ServiceName, UE::BandwidthAllocatorInterface::EBandwidthPriority NewIdleGameplayAllocationPriority)
{
	if (bAllocatorReady)
	{
		ChangeServicePriority(GetServiceHandleByName(ServiceName), NewIdleGameplayAllocationPriority, UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay);
	}
}

FDelegateHandle UDownlinkBandwidthAllocatorSubsystem::ListenToAllocatorStateChange(UE::BandwidthAllocatorInterface::FOnPriorityStateChange&& Callback)
{
	if (!Callback.IsSet())
	{
		return FDelegateHandle();
	}

	return OnAllocatorStateChange.AddLambda([ExternalCallback = MoveTemp(Callback)](UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState NewPriorityState) mutable
		{
			ExternalCallback(NewPriorityState);
		});
}

void UDownlinkBandwidthAllocatorSubsystem::UnBindFromAllocatorStateChange(FDelegateHandle Handle)
{
	OnAllocatorStateChange.Remove(Handle);
}

void UDownlinkBandwidthAllocatorSubsystem::UnregisterFromBandwidthAllocator(const FString& ServiceName)
{
	UE::TScopeLock Lock(Mutex);

	PendingServiceCallbacks.Remove(ServiceName);
	PendingSignups.RemoveAll([&ServiceName](const UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData& Candidate)
		{
			return Candidate.ServiceName == ServiceName;
		});

	UE::BandwidthAllocatorInterface::FServiceHandleID ServiceID = GetServiceHandleByName(ServiceName);
	if (bAllocatorReady)
	{
		UnregisterMonitoredService(ServiceID);
	}
	else if (TrackedServices.Remove(ServiceID) != 0)
	{
		// No redistribution while inactive, so the remaining services keep their last allocation until the next activation
		RecalculateCurrentBandwidthUsage();
	}
}

FDelegateHandle UDownlinkBandwidthAllocatorSubsystem::IsBandwidthAllocatorReady(TFunction<void(const bool)> Callback)
{
	if (!Callback.IsSet())
	{
		return FDelegateHandle();
	}

	// Shared between the bound listener and the immediate path below so only one of them fires for a given ready transition
	struct FReadyListenerState
	{
		TFunction<void(const bool)> Callback;
		std::atomic<bool> bFiredReady = false;
	};

	TSharedRef<FReadyListenerState> State = MakeShared<FReadyListenerState>();
	State->Callback = MoveTemp(Callback);

	// Bind first so a Notify that lands after our flag check below is guaranteed to see this listener
	FDelegateHandle ServiceHandle = OnAllocatorReadyCheck.AddLambda([State](const bool bReadyState)
		{
			if (bReadyState)
			{
				if (!State->bFiredReady.exchange(true))
				{
					State->Callback(true);
				}
			}
			else
			{
				// Allow a later ready transition to fire again
				State->bFiredReady.store(false);
				State->Callback(false);
			}
		});

	// In the event the allocator was already ready before we bound, fire now unless the broadcast beat us to it
	if (bAllocatorReady.load() && !State->bFiredReady.exchange(true))
	{
		State->Callback(true);
	}

	return ServiceHandle;
}

void UDownlinkBandwidthAllocatorSubsystem::UnBindFromAllocatorIsReady(FDelegateHandle Handle)
{
	OnAllocatorReadyCheck.Remove(Handle);
}

void UDownlinkBandwidthAllocatorSubsystem::ReportBandwidthUtilizationKbps(const FString& ServiceName, int32 BandwidthUsedKbps)
{
	if (bAllocatorReady)
	{
		UpdateServiceUtilizationBandwidth(GetServiceHandleByName(ServiceName), BandwidthUsedKbps);
	}
}

void UDownlinkBandwidthAllocatorSubsystem::TrackAllocatorErrors()
{
	if (bAllocatorReady)
	{
		UE::TScopeLock Lock(Mutex);
		TrackAllocationErrors();
	}
}

bool UDownlinkBandwidthAllocatorSubsystem::IsUsingGameplayPrioritization() const
{
	return bAllocatorReady && CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay;
}
bool UDownlinkBandwidthAllocatorSubsystem::IsEnforcingAllocations() const
{
	return HasValueEnforcementPassed();
}

bool UDownlinkBandwidthAllocatorSubsystem::IsServiceCurrentlyRegistered(const FString& ServiceName) const
{
	return bAllocatorReady && GetServiceHandleByName(ServiceName) != UE::BandwidthAllocatorInterface::InvalidServiceHandle;
}

bool UDownlinkBandwidthAllocatorSubsystem::HasLocalUserPassedRolloutCheck() const
{
	return static_cast<float>(GetDefinedConfig().RolloutPercentage) >= RolloutPercentage;
}

bool UDownlinkBandwidthAllocatorSubsystem::HasValueEnforcementPassed() const
{
	return IsEnforcementEnabled() && HasLocalUserPassedRolloutCheck();
}

void UDownlinkBandwidthAllocatorSubsystem::BroadcastCVarSubscription()
{
	CVarSubscriptionDelegate.Broadcast();
}

void UDownlinkBandwidthAllocatorSubsystem::HandleModularFeatureRegistered(const FName& Type, IModularFeature* Feature)
{
	if (Type != IBandwidthMeasurementToolFeature::GetModuleFeatureName())
	{
		return;
	}

	IBandwidthMeasurementToolFeature* MeasurementTool = static_cast<IBandwidthMeasurementToolFeature*>(Feature);

	// The registration event and the direct check in StartAllocation can both report the same tool
	UE::TScopeLock BandwidthLock(BandwidthChangedMutex);
	if (MeasurementTool == BoundMeasurementTool)
	{
		return;
	}
	BoundMeasurementTool = MeasurementTool;

	MeasurementTool->RegisterForCompletedMeasurement(
		[WeakThis = TWeakObjectPtr<UDownlinkBandwidthAllocatorSubsystem>(this)](uint64 MeasurementInBps)
		{
			if (UDownlinkBandwidthAllocatorSubsystem* ThisPtr = WeakThis.Get())
			{
				UE::TScopeLock Lock(ThisPtr->BandwidthChangedMutex);
				ThisPtr->bAvailableBandwidthChanged = true;
				ThisPtr->LastBandwidthMeasurementBps = MeasurementInBps;
				ThisPtr->LastMeasurementTimeSec = FPlatformTime::Seconds();
			}
		});
}

bool UDownlinkBandwidthAllocatorSubsystem::IsEnforcementEnabled() const
{
	return DefinedConfig.EnableEnforceBandwidth;
}

const FBandwidthAllocatorDefinedConfig& UDownlinkBandwidthAllocatorSubsystem::GetDefinedConfig() const
{
	return DefinedConfig;
}

FDelegateHandle UDownlinkBandwidthAllocatorSubsystem::BindToCVarSubscription(TFunction<void()> CallBack)
{
	return CVarSubscriptionDelegate.AddLambda(CallBack);
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateDefinedConfigFromCVars()
{
	check(IsInGameThread());

	DefinedConfig.EnableEnforceBandwidth = DLBW::GEnforceDistributionAllocation;
	DefinedConfig.BandwidthProportionToUse = DLBW::GBandwidthProportionToUse;
	DefinedConfig.BandwidthProportionToUseNonGameplay = DLBW::GBandwidthProportionToUseNonGameplay;
	DefinedConfig.RolloutPercentage = FMath::Clamp(DLBW::GRolloutPercentage, 0, 100);
	DefinedConfig.PriorityWeightFactor = FMath::Clamp(DLBW::GBandwidthPriorityWeightFactor, 0.0f, 1.0f);
	DefinedConfig.EnableAdditionalGameplayProtection = DLBW::GEnableAdditionalGameplayProtection;
	DefinedConfig.GameplayQualityPaddingLossLower = DLBW::GGameplayQualityPacketLossSoftThreshold;
	DefinedConfig.GameplayQualityPaddingLossUpper = DLBW::GGameplayQualityPacketLossHardThreshold;
	DefinedConfig.GameplayQualityPaddingLatencyLower = DLBW::GGameplayQualityPingVarianceSoftThreshold;
	DefinedConfig.GameplayQualityPaddingLatencyUpper = DLBW::GGameplayQualityPingVarianceHardThreshold;
	DefinedConfig.GameplayQualityPaddingLatencyShiftMS = DLBW::GGameplayQualityPingVarianceEvaluationShiftMS;
	DefinedConfig.GameplayQualityScoringDelta = DLBW::GGameplayQualityScoringDelta;
	DefinedConfig.GameplayProtectionRecoveryTimeInSeconds = DLBW::GGameplayProtectionRecoveryTimeInSeconds;
	DefinedConfig.GameplayQualityPaddingStepExp = DLBW::GGameplayQualityPaddingStepExp;
	DefinedConfig.EnableReactiveGameplayProtection = DLBW::GEnableReactiveGameplayProtection;
	DefinedConfig.ReactiveGameplayWindowCount = DLBW::GReactiveGameplayWindowCount;
	DefinedConfig.ReactiveGameplayWindowTimeSeconds = DLBW::GReactiveGameplayWindowTimeSeconds;
	DefinedConfig.ReactiveGameplayNumRatingSegments = DLBW::GReactiveGameplayNumRatingSegments;
	DefinedConfig.ReactiveGameplayLowestRatingSegmentKbps = DLBW::GReactiveGameplayLowestRatingSegmentKbps;
	DefinedConfig.ReactiveGameplayThresholdRatingExponent = DLBW::GReactiveGameplayThresholdRatingExponent;
	DefinedConfig.ReactiveGameplayPingDiffMinimumMs = DLBW::GReactiveGameplayPingDiffMinimumMs;
	DefinedConfig.ReactiveGameplayPingDiffProportion = DLBW::GReactiveGameplayPingDiffProportion;
	DefinedConfig.ReactiveGameplayPacketLossThreshold = DLBW::GReactiveGameplayPacketLossThreshold;

	UpdateDefinedConfigFromConfigPreset();

	UpdateReactiveRatingThresholds();

	//Update bandwidth as proportions may have changed
	{
		UE::TScopeLock Lock(BandwidthChangedMutex);
		bAvailableBandwidthChanged = true;
	}

	BroadcastCVarSubscription();
}

void UDownlinkBandwidthAllocatorSubsystem::SetDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfigStruct)
{
	check(IsInGameThread());
	CachedDynamicConfig = DynamicConfigStruct;
}

void UDownlinkBandwidthAllocatorSubsystem::ApplyOverridesToDefinedConfig(const FBandwidthAllocatorDynamicConfig& Overrides)
{
#define UE_DLBW_APPLY_CONFIG_OVERRIDE(Type, Name) \
	if (Overrides.Name.IsSet()) \
	{ \
		DefinedConfig.Name = Overrides.Name.GetValue(); \
	}
	UE_DLBW_CONFIG_FIELDS(UE_DLBW_APPLY_CONFIG_OVERRIDE)
#undef UE_DLBW_APPLY_CONFIG_OVERRIDE

	DefinedConfig.RolloutPercentage = FMath::Clamp(DefinedConfig.RolloutPercentage, 0, 100);
	DefinedConfig.PriorityWeightFactor = FMath::Clamp(DefinedConfig.PriorityWeightFactor, 0.0f, 1.0f);
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateDefinedConfigFromDynamicConfig()
{
	check(IsInGameThread());
	if (!DLBW::GEnableDynamicConfig)
	{
		UE_LOGF(LogDownlinkBandwidthAllocator, Log, "UDownlinkBandwidthAllocatorSubsystem::UpdateDefinedConfigFromDynamicConfig: Config not updated because GEnableDynamicConfig is false");
		return;
	}

	ApplyOverridesToDefinedConfig(CachedDynamicConfig);
	UpdateDefinedConfigFromConfigPreset();

	UpdateReactiveRatingThresholds();

	//Update bandwidth as proportions may have changed
	{
		UE::TScopeLock Lock(BandwidthChangedMutex);
		bAvailableBandwidthChanged = true;
	}
	
	BroadcastCVarSubscription();
}

const FBandwidthAllocatorConfigPreset* UDownlinkBandwidthAllocatorSubsystem::FindSelectedConfigPreset() const
{
	if (DLBW::GConfigPresetName.IsEmpty())
	{
		return nullptr;
	}

	const FName PresetName(*DLBW::GConfigPresetName);
	return GetDefault<UDownlinkBandwidthAllocatorConfig>()->ConfigPresets.FindByPredicate(
		[PresetName](const FBandwidthAllocatorConfigPreset& Candidate)
		{
			return Candidate.Name == PresetName;
		});
}

int32 UDownlinkBandwidthAllocatorSubsystem::GetCapOverrideKbps() const
{
	const FBandwidthAllocatorConfigPreset* Preset = FindSelectedConfigPreset();
	if (Preset != nullptr && Preset->CapOverrideKbps.Get(0) > 0)
	{
		return Preset->CapOverrideKbps.GetValue();
	}
	return DLBW::GBandwidthOverrideAmountKbps;
}

float UDownlinkBandwidthAllocatorSubsystem::GetActiveBandwidthProportion() const
{
	UE::TScopeLock Lock(Mutex);

	const bool bUseNonGameplayProportion = CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay
		&& DefinedConfig.BandwidthProportionToUseNonGameplay >= 0.0f;
	const float Proportion = bUseNonGameplayProportion ? DefinedConfig.BandwidthProportionToUseNonGameplay : DefinedConfig.BandwidthProportionToUse;
	return FMath::Clamp(Proportion, 0.0f, 1.0f);
}

bool UDownlinkBandwidthAllocatorSubsystem::IsGameplayReserveBudgetDisabled() const
{
	const FBandwidthAllocatorConfigPreset* Preset = FindSelectedConfigPreset();
	if (Preset != nullptr && Preset->DisableGameplayReserveBudget.IsSet())
	{
		return Preset->DisableGameplayReserveBudget.GetValue();
	}
	return DLBW::GDisableGameplayReserveBudget;
}

UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData UDownlinkBandwidthAllocatorSubsystem::GetConfigurableDataFromServiceOrOverride(const FManagedService& Service) const
{
	UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData ReturnConfig = Service.ConfigData;

	const FBandwidthAllocatorConfigPreset* Preset = FindSelectedConfigPreset();
	if (Preset == nullptr)
	{
		return ReturnConfig;
	}

	const FBandwidthAllocatorServiceOverride* Override = Preset->ServiceOverrides.FindByPredicate(
		[&Service](const FBandwidthAllocatorServiceOverride& Candidate)
		{
			return Candidate.ServiceName.Equals(Service.ServiceName, ESearchCase::CaseSensitive);
		});
	if (Override == nullptr)
	{
		return ReturnConfig;
	}

	ReturnConfig.BandwidthThrottleLimitInKbps = Override->BandwidthThrottleLimitInKbps.Get(ReturnConfig.BandwidthThrottleLimitInKbps);
	ReturnConfig.GuaranteedBandwidthInKbps = Override->GuaranteedBandwidthInKbps.Get(ReturnConfig.GuaranteedBandwidthInKbps);
	ReturnConfig.InGameplayPriority = Override->InGameplayPriority.Get(ReturnConfig.InGameplayPriority);
	ReturnConfig.IdleGameplayPriority = Override->IdleGameplayPriority.Get(ReturnConfig.IdleGameplayPriority);
	return ReturnConfig;
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateDefinedConfigFromConfigPreset()
{
	// The preset's service priority overrides can change the bucket order
	{
		UE::TScopeLock Lock(Mutex);
		SortTrackedServicesByPriority();
	}

	const FBandwidthAllocatorConfigPreset* Preset = FindSelectedConfigPreset();
	if (Preset == nullptr)
	{
		if (!DLBW::GConfigPresetName.IsEmpty())
		{
			UE_LOGF(LogDownlinkBandwidthAllocator, Warning, "UDownlinkBandwidthAllocatorSubsystem::UpdateDefinedConfigFromConfigPreset: No config preset named '%ls'", *DLBW::GConfigPresetName);
		}
		return;
	}

	ApplyOverridesToDefinedConfig(Preset->Overrides);
}

void UDownlinkBandwidthAllocatorSubsystem::ResetGameplayProtectionState()
{
	GameplayBandwidthQualityPaddingKbps = 0;
	GameplayPaddingReductionStartTime = 0.0f;
	CurrentGameplayNetworkingScore = UE::BandwidthAllocatorInterface::FGameplayBandwidthProtectionScoring{};
	PreviousGameplayPerformanceProportion = 0.0f;
	CurrentGameplayPerformanceProportion = 0.0f;
	CurrentGameplayScoringDelta = 0.0f;

	ResetReactiveState();

	UE_LOGF(LogDownlinkBandwidthAllocator, Verbose, "Reset gameplay protection state");
}

IBandwidthMeasurementToolFeature* UDownlinkBandwidthAllocatorSubsystem::GetMeasurementToolFeature() const
{
	const FName FeatureName = IBandwidthMeasurementToolFeature::GetModuleFeatureName();

	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.GetModularFeatureImplementationCount(FeatureName) == 0)
	{
		return nullptr;
	}

	return static_cast<IBandwidthMeasurementToolFeature*>(ModularFeatures.GetModularFeatureImplementation(FeatureName, 0));
}

void UDownlinkBandwidthAllocatorSubsystem::CalculateReactiveGameplayBandwidth(float CurrentPing, float CurrentPacketLoss, double CurrentTime)
{
	using namespace UE::BandwidthAllocatorInterface;

	// The Reactive Gameplay Algorithm calculates Delay Windows similar to the LEDBAT algorithm, except that we use Ping and Packet Loss
	// as our Network Quality Metrics. Each Window measures the network quality metrics for a set period (e.g 5 seconds), and then quality
	// is assessed against the 'best' Window seen in the ReactiveBandwidthWindowList. Then if quality is regressed in comparison to this 'best'
	// measured quality, bandwidth allocation to services is reduced down to the next BandwidthRatingSegment, and quality is remeasured.
	// If quality is holding steady, the algorithm will attempt to raise the BandwidthRatingSegment so that it doesn't get stuck at a low Rating
	// even if network quality improves.

	// If there are no windows yet, set up a new one and wait until the next frame to count up average ping etc
	if (ReactiveBandwidthWindowList.Num() == 0)
	{
		FReactiveBandwidthWindowMeasurement NewWindow;
		NewWindow.StartTimestamp = CurrentTime;
		NewWindow.AvgPing = CurrentPing;
		NewWindow.BaselinePing = CurrentPing;
		NewWindow.AvgPacketLoss = CurrentPacketLoss;
		NewWindow.AvgBandwidthUsageKbps = static_cast<float>(CurrentBandwidthUsageKbps);
		NewWindow.SampleCount = 1;
		ReactiveBandwidthWindowList.Add(NewWindow);
		CurrentWindowIndex = 0;

		return;
	}

	if (!ensure(BandwidthRatingThresholdKbpsList.Num() > 0))
	{
		return;
	}

	// Push latest data into the newest Window in the list
	CurrentWindowIndex = CurrentWindowIndex % ReactiveBandwidthWindowList.Num();
	FReactiveBandwidthWindowMeasurement& CurrentWindow = ReactiveBandwidthWindowList[CurrentWindowIndex];
	CurrentWindow.SampleCount++;
	CurrentWindow.AvgPing = ((CurrentWindow.AvgPing * static_cast<float>(CurrentWindow.SampleCount - 1)) + CurrentPing) / static_cast<float>(CurrentWindow.SampleCount);
	CurrentWindow.AvgPacketLoss = ((CurrentWindow.AvgPacketLoss * static_cast<float>(CurrentWindow.SampleCount - 1)) + CurrentPacketLoss) / static_cast<float>(CurrentWindow.SampleCount);
	CurrentWindow.BaselinePing = FMath::Min(CurrentWindow.BaselinePing, CurrentPing);
	CurrentWindow.AvgBandwidthUsageKbps = static_cast<float>(((CurrentWindow.AvgBandwidthUsageKbps * static_cast<float>(CurrentWindow.SampleCount - 1)) + CurrentBandwidthUsageKbps) / static_cast<double>(CurrentWindow.SampleCount));

	// After the required time has passed, process the current window and move onto the next one
	const float TimeBetweenWindowsSeconds = DefinedConfig.ReactiveGameplayWindowTimeSeconds;
	if (CurrentTime > CurrentWindow.StartTimestamp + TimeBetweenWindowsSeconds)
	{
		//Calculate 'ActualBandwidthRating' by matching the average bandwidth usage against the calculated threshold for each Rating
		if (BandwidthRatingThresholdKbpsList.Num() > 0)
		{
			CurrentWindow.ActualBandwidthRating = 0;
			for (int32 i = 0; i < BandwidthRatingThresholdKbpsList.Num(); i++)
			{
				if (CurrentWindow.AvgBandwidthUsageKbps > static_cast<float>(BandwidthRatingThresholdKbpsList[i]))
				{
					CurrentWindow.ActualBandwidthRating = i;
				}
			}
		}

		// We've finished capturing this Window, so assess it and start a new one
		UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, Verbose, "Completed Window at [%i] CurrentTime: %f, AvgPing: %f, BaselinePing: %f, AvgBandwidthUsage: %f, BandwidthRating: %i, TargetBandwidthRating: %i", CurrentWindowIndex, CurrentTime, CurrentWindow.AvgPing, CurrentWindow.BaselinePing, CurrentWindow.AvgBandwidthUsageKbps, CurrentWindow.ActualBandwidthRating, CurrentWindow.TargetBandwidthRating);

		// Assess whether this window was better or worse than the last one in terms of latency
		EReactiveGameplayProtectionProbeStateDirection NewWindowProbeStateDirection = EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
		int32 NewTargetBandwidthRating = CurrentWindowProbeStateBandwidthRatingSegment;
		bool bPingDiffEvaluated = false;
		bool bDecreasedForWorseQuality = false;
		if (PrevWindowIndex >= 0 && PrevWindowIndex != CurrentWindowIndex && ensure(ReactiveBandwidthWindowList.Num() > 0))
		{
			// Find best average ping from the set of windows we have
			BestAvgPing = TNumericLimits<float>::Max();
			BestAvgPacketLoss = TNumericLimits<float>::Max();
			if (ReactiveBandwidthWindowList.Num() >  1)
			{
				for (int32 i = 0; i < ReactiveBandwidthWindowList.Num(); i++)
				{
					FReactiveBandwidthWindowMeasurement& Window = ReactiveBandwidthWindowList[i];
					if (i != CurrentWindowIndex && Window.StartTimestamp > 0.0f)
					{
						BestAvgPing = FMath::Min(BestAvgPing, Window.AvgPing);
						BestAvgPacketLoss = FMath::Min(BestAvgPacketLoss, Window.AvgPacketLoss);
					}
				}
			}
			
			UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, Verbose, "BestAvgPing %.2f", BestAvgPing);
			
			const ENetworkQualityDifference NetworkQualityChange = CalculateNetworkQualityChange(CurrentWindow, BestAvgPing, BestAvgPacketLoss);
			bPingDiffEvaluated = true;
			CurrentWindowProbeStateBandwidthRatingSegment = FMath::Clamp(CurrentWindowProbeStateBandwidthRatingSegment, 0, BandwidthRatingThresholdKbpsList.Num() - 1);
			const bool bWasBandwidthUsageSignificantlyLowerThanBudget = CurrentWindow.AvgBandwidthUsageKbps < BandwidthRatingThresholdKbpsList[CurrentWindowProbeStateBandwidthRatingSegment] * 0.6;
			const bool bWasBandwidthUsageAlmostZero = CurrentWindow.AvgBandwidthUsageKbps < static_cast<float>(DefinedConfig.ReactiveGameplayLowestRatingSegmentKbps / 2);
			const int32 PrevWindowProbeStateBandwidthRating = CurrentWindowProbeStateBandwidthRatingSegment;

			if (bWasBandwidthUsageAlmostZero)
			{
				//Keep existing bandwidth amount whilst the services are using little bandwidth
				NewWindowProbeStateDirection = EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
				UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: BandwidthUsageAlmostZero %ls", *LexToString(NewWindowProbeStateDirection));
			}
			else if (bWasBandwidthUsageSignificantlyLowerThanBudget && NetworkQualityChange == QualityIsWorse)
			{
				// Decrease bandwidth to get closer to matching actual usage
				bDecreasedForWorseQuality = true;
				CurrentWindowProbeStateBandwidthRatingSegment = FMath::Clamp(CurrentWindowProbeStateBandwidthRatingSegment - 1, 0, BandwidthRatingThresholdKbpsList.Num() - 1);
				NewWindowProbeStateDirection = CurrentWindowProbeStateBandwidthRatingSegment < PrevWindowProbeStateBandwidthRating ? EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth : EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
				UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: LowerThanBudget %ls", *LexToString(NewWindowProbeStateDirection));
			}
			else // Bandwidth Usage similar to budget
			{
				if (NetworkQualityChange == QualityIsWorse) //Ping is worse than before
				{
					//Keep decreasing bandwidth
					bDecreasedForWorseQuality = true;
					CurrentWindowProbeStateBandwidthRatingSegment = FMath::Clamp(CurrentWindowProbeStateBandwidthRatingSegment - 1, 0, BandwidthRatingThresholdKbpsList.Num() - 1);
					NewWindowProbeStateDirection = CurrentWindowProbeStateBandwidthRatingSegment < PrevWindowProbeStateBandwidthRating ? EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth : EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
					UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: PingIsWorse %ls", *LexToString(NewWindowProbeStateDirection));
				}
				else if (NetworkQualityChange == QualityIsBetter) //Ping is better than before
				{
					if (CurrentWindowProbeStateDirection == EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth)
					{
						//Keep decreasing bandwidth amount for a Period as there may be further latency improvements with less bandwidth
						CurrentWindowProbeStateBandwidthRatingSegment = FMath::Clamp(CurrentWindowProbeStateBandwidthRatingSegment - 1, 0, BandwidthRatingThresholdKbpsList.Num() - 1);
						NewWindowProbeStateDirection = CurrentWindowProbeStateBandwidthRatingSegment < PrevWindowProbeStateBandwidthRating ? EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth : EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
						UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: PingIsBetterAndDecreasing %ls", *LexToString(NewWindowProbeStateDirection));
					}
					else
					{
						//If we were increasing or holding bandwidth, but Ping is better, then raise the BandwidthToUse
						CurrentWindowProbeStateBandwidthRatingSegment = FMath::Clamp(CurrentWindowProbeStateBandwidthRatingSegment + 1, 0, BandwidthRatingThresholdKbpsList.Num() - 1);
						NewWindowProbeStateDirection = CurrentWindowProbeStateBandwidthRatingSegment > PrevWindowProbeStateBandwidthRating ? EReactiveGameplayProtectionProbeStateDirection::IncreasingBandwidth : EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
						UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: PingIsBetterAndIncreasingOrHolding %ls", *LexToString(NewWindowProbeStateDirection));
					}
				}
				else //Ping is roughly equal to before
				{
					if (CurrentWindowProbeStateDirection == EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth)
					{
						//Keep existing bandwidth amount for a Period to confirm latency is stable
						NewWindowProbeStateDirection = EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
						UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: PingIsEqualAndDecreasing %ls", *LexToString(NewWindowProbeStateDirection));
					}
					else
					{
						//If we were increasing or holding bandwidth, we can try raising the BandwidthToUse
						CurrentWindowProbeStateBandwidthRatingSegment = FMath::Clamp(CurrentWindowProbeStateBandwidthRatingSegment + 1, 0, BandwidthRatingThresholdKbpsList.Num() - 1);
						NewWindowProbeStateDirection = CurrentWindowProbeStateBandwidthRatingSegment > PrevWindowProbeStateBandwidthRating ? EReactiveGameplayProtectionProbeStateDirection::IncreasingBandwidth : EReactiveGameplayProtectionProbeStateDirection::HoldingBandwidth;
						UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: PingIsEqualAndIncreasingOrHolding %ls", *LexToString(NewWindowProbeStateDirection));
					}
				}
			}
			
			NewTargetBandwidthRating = CurrentWindowProbeStateBandwidthRatingSegment;
			CurrentWindowProbeStateDirection = NewWindowProbeStateDirection;
			UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "DECISION: NewTargetBandwidthRating: %i CurrentWindowProbeStateDirection: %ls", NewTargetBandwidthRating, *LexToString(CurrentWindowProbeStateDirection));
		}

		// Must run before the window list grows, since growing it can invalidate CurrentWindow
		AccumulateReactiveProtectionTelemetry(CurrentWindow, bPingDiffEvaluated, bDecreasedForWorseQuality);

		// Add a new Window up to the max
		int32 MaxWindowCount = FMath::Max(2, DefinedConfig.ReactiveGameplayWindowCount);
		if (ReactiveBandwidthWindowList.Num() < MaxWindowCount)
		{
			ReactiveBandwidthWindowList.Add(FReactiveBandwidthWindowMeasurement());
		}
		// Increment current window index, but overwrite oldest if we're at the max
		PrevWindowIndex = CurrentWindowIndex;
		CurrentWindowIndex = (CurrentWindowIndex + 1) % MaxWindowCount;

		FReactiveBandwidthWindowMeasurement& NewWindow = ReactiveBandwidthWindowList[CurrentWindowIndex];
		NewWindow.StartTimestamp = CurrentTime;
		NewWindow.AvgPing = CurrentPing;
		NewWindow.BaselinePing = CurrentPing;
		NewWindow.AvgPacketLoss = CurrentPacketLoss;
		NewWindow.AvgBandwidthUsageKbps = static_cast<float>(CurrentBandwidthUsageKbps);
		NewWindow.TargetBandwidthRating = NewTargetBandwidthRating;
		NewWindow.SampleCount = 1;

		if (ensure(BandwidthRatingThresholdKbpsList.IsValidIndex(NewTargetBandwidthRating)))
		{
			// During Gameplay, this will be used to work out the safe budget proportion allocated to services
			ReactiveProtectionBandwidthLimitKbps = BandwidthRatingThresholdKbpsList[NewTargetBandwidthRating];
		}

		UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, Verbose, "New Window added at [%i] CurrentTime: %f, CurrentPing: %f, BaselinePing: %f, AvgBandwidthUsage: %f", CurrentWindowIndex, CurrentTime, CurrentPing, CurrentPing, CurrentBandwidthUsageKbps);
	}
}

UE::BandwidthAllocatorInterface::ENetworkQualityDifference UDownlinkBandwidthAllocatorSubsystem::CalculateNetworkQualityChange(UE::BandwidthAllocatorInterface::FReactiveBandwidthWindowMeasurement& CurrentWindow, float InBestAvgPing, float InBestAvgPacketLoss)
{
	using namespace UE::BandwidthAllocatorInterface;

	const float AvgPingDiffAgainstBest = CurrentWindow.AvgPing - InBestAvgPing;
	const float AvgPacketLossAgainstBest = CurrentWindow.AvgPacketLoss - InBestAvgPacketLoss;
	const float PingDiffThreshold = FMath::Max(FMath::Max((DefinedConfig.ReactiveGameplayPingDiffMinimumMs), (CurrentWindow.AvgPing * DefinedConfig.ReactiveGameplayPingDiffProportion)), 0);//At least 5ms or 5% - whichever is a bigger improvement
	const float PacketLossDiffThreshold = DefinedConfig.ReactiveGameplayPacketLossThreshold;

	CurrentWindow.AvgPingDiff = AvgPingDiffAgainstBest;
	CurrentWindow.AvgPacketLossDiff = AvgPacketLossAgainstBest;
	
	// Packet Loss takes precedent if it's worsened, no amount of latency improvement will result in better network quality
	if (AvgPacketLossAgainstBest > PacketLossDiffThreshold)
	{
		return ENetworkQualityDifference::QualityIsWorse;
	}

	if (AvgPingDiffAgainstBest > PingDiffThreshold)
	{
		return ENetworkQualityDifference::QualityIsWorse;
	}

	if (AvgPingDiffAgainstBest < -PingDiffThreshold)
	{
		return ENetworkQualityDifference::QualityIsBetter;
	}

	return ENetworkQualityDifference::QualityIsEqual;
}

void UDownlinkBandwidthAllocatorSubsystem::ResetReactiveState()
{
	ReactiveBandwidthWindowList.Reset();
	CurrentWindowIndex = 0;
	PrevWindowIndex = -1;
	CurrentWindowProbeStateDirection = UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth;
	CurrentWindowProbeStateBandwidthRatingSegment = FMath::Max(0, DefinedConfig.ReactiveGameplayNumRatingSegments - 1);
	ReactiveProtectionBandwidthLimitKbps = 0.0;
	BestAvgPing = 0.0f;
	BestAvgPacketLoss = 0.0f;
}

void UDownlinkBandwidthAllocatorSubsystem::AccumulateReactiveProtectionTelemetry(const UE::BandwidthAllocatorInterface::FReactiveBandwidthWindowMeasurement& CompletedWindow, bool bPingDiffEvaluated, bool bDecreasedForWorseQuality)
{
	UE::TScopeLock Lock(Mutex);

	if (CurrentGameplayPriorityState != UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay || !DefinedConfig.EnableReactiveGameplayProtection)
	{
		return;
	}

	// The first window after a reset has no target, and no reactive limit applied during it
	const int32 Rating = CompletedWindow.TargetBandwidthRating;
	if (!BandwidthRatingThresholdKbpsList.IsValidIndex(Rating))
	{
		return;
	}

	const int32 TargetKbps = BandwidthRatingThresholdKbpsList[Rating];

	++TelemetryReactiveWindowCount;
	TelemetryReactiveTargetKbpsSum += TargetKbps;

	if (CapKbps > 0)
	{
		TelemetryReactiveTargetCapPercentSum += static_cast<double>(TargetKbps) / static_cast<double>(CapKbps) * 100.0;
		++TelemetryReactiveTargetCapPercentSampleCount;
	}

	if (Rating == BandwidthRatingThresholdKbpsList.Num() - 1)
	{
		++TelemetryReactiveMaxRatingCount;
	}
	if (Rating == 0)
	{
		++TelemetryReactiveMinRatingCount;
	}

	if (TelemetryReactiveRatingWindowCounts.Num() <= Rating)
	{
		TelemetryReactiveRatingWindowCounts.SetNumZeroed(Rating + 1);
	}
	++TelemetryReactiveRatingWindowCounts[Rating];

	const bool bLowBandwidthUsage = CompletedWindow.AvgBandwidthUsageKbps <= TargetKbps * 0.1;
	if (bLowBandwidthUsage)
	{
		TelemetryReactiveLowUsagePingSum += CompletedWindow.AvgPing;
		++TelemetryReactiveLowUsageWindowCount;
	}
	else if (bPingDiffEvaluated)
	{
		TelemetryReactivePingDiffSum += CompletedWindow.AvgPingDiff;
		++TelemetryReactivePingDiffSampleCount;
	}

	if (bDecreasedForWorseQuality)
	{
		TelemetryReactiveWorseQualityPingSum += CompletedWindow.AvgPing;
		++TelemetryReactiveWorseQualityWindowCount;
	}
}

void UDownlinkBandwidthAllocatorSubsystem::SetIncomingBandwidthCap(int32 InKbps)
{
	UE::TScopeLock Lock(Mutex);

	if (CapKbps != InKbps)
	{
		if (DLBW::GEnableBandwidthChangeLogPrinting)
		{
			UE_LOGF(LogDownlinkBandwidthAllocator, Log, "Bandwidth Cap has changed from %i Kbps to %i Kbps", CapKbps, InKbps);
		}

		CapKbps = InKbps;

		// a change to the cap value means we need to perform a full re-distribution
		CalculatePriorityBucketsAndDistributeBandwidth();

		UpdateReactiveRatingThresholds();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateReactiveRatingThresholds()
{
	// Calculate BandwidthRatings based on existing Cap
	const int32 NumRatingSegments = FMath::Max(2, DefinedConfig.ReactiveGameplayNumRatingSegments);
	BandwidthRatingThresholdKbpsList.Init(0, NumRatingSegments);
	const int32 BottomRatingSegmentKbps = FMath::Min(DefinedConfig.ReactiveGameplayLowestRatingSegmentKbps, FMath::Max(CapKbps, 0));
	const int32 CapKbpsMinusMinimum = FMath::Max(CapKbps - BottomRatingSegmentKbps, 0);
	for (int32 i = 0; i < NumRatingSegments; i++)
	{
		float Factor = static_cast<float>(i) / static_cast<float>(NumRatingSegments-1);
		BandwidthRatingThresholdKbpsList[i] = BottomRatingSegmentKbps + static_cast<int32>(static_cast<float>(CapKbpsMinusMinimum) * FMath::Pow(Factor, DefinedConfig.ReactiveGameplayThresholdRatingExponent));
		UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, Log, "BandwidthRating[%i] = %i", i, BandwidthRatingThresholdKbpsList[i]);
	}

	CurrentWindowProbeStateBandwidthRatingSegment = FMath::Min(CurrentWindowProbeStateBandwidthRatingSegment, NumRatingSegments - 1);

	// Zero means no window has completed yet, so there is no limit to refresh
	if (ReactiveProtectionBandwidthLimitKbps > 0.0)
	{
		ReactiveProtectionBandwidthLimitKbps = BandwidthRatingThresholdKbpsList[CurrentWindowProbeStateBandwidthRatingSegment];
	}
}

UE::BandwidthAllocatorInterface::FServiceHandleID UDownlinkBandwidthAllocatorSubsystem::GetServiceHandleByName(const FString& ServiceName) const
{
	UE::TScopeLock Lock(Mutex);

	for (const TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		if (ServicePair.Value.ServiceName.Compare(ServiceName) == 0)
		{
			return ServicePair.Key;
		}
	}

	return UE::BandwidthAllocatorInterface::InvalidServiceHandle;
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateServiceGuaranteedAvailableBandwidth(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, int32 NewCap)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->ConfigData.GuaranteedBandwidthInKbps != NewCap)
		{
			Service->ConfigData.GuaranteedBandwidthInKbps = NewCap;
			CalculatePriorityBucketsAndDistributeBandwidth();
		}
	}
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateServiceBandwidthThrottleLimit(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, int32 NewThrottle)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->ConfigData.BandwidthThrottleLimitInKbps != NewThrottle)
		{
			Service->ConfigData.BandwidthThrottleLimitInKbps = NewThrottle;
			CalculatePriorityBucketsAndDistributeBandwidth();
		}
	}
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateServiceUtilizationBandwidth(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, int32 NewUtilizationAmountKbps)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (NewUtilizationAmountKbps >= 0)
		{
			Service->BandwidthUtilizedByServiceKbps = NewUtilizationAmountKbps;
			RecalculateCurrentBandwidthUsage();
		}
	}
}

// TODO: include the actual gameplay bandwidth in the usage, as well as the services
void UDownlinkBandwidthAllocatorSubsystem::RecalculateCurrentBandwidthUsage()
{
	int64 TotalUtilizationKbps = 0;
	for (const TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		TotalUtilizationKbps += ServicePair.Value.BandwidthUtilizedByServiceKbps;
	}

	CurrentBandwidthUsageKbps = static_cast<double>(TotalUtilizationKbps);
}

UE::BandwidthAllocatorInterface::FServiceHandleID UDownlinkBandwidthAllocatorSubsystem::RegisterMonitoredService(
	const FString& ServiceName,
	UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData& ServiceConfigData,
	bool StartActive /* = false*/,
	UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& Callback /* = nullptr*/)
{
	UE::TScopeLock Lock(Mutex);

	UE::BandwidthAllocatorInterface::FServiceHandleID CheckForExistingService = GetServiceHandleByName(ServiceName);
	if (CheckForExistingService != UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return CheckForExistingService;
	}

	NextServiceId++;
	FManagedService& NewService = TrackedServices.Emplace(NextServiceId, FManagedService(MoveTemp(Callback)));
	NewService.ServiceName = ServiceName;
	NewService.ConfigData = ServiceConfigData;
	NewService.bActiveConnection = StartActive;

	SortTrackedServicesByPriority();

	if (StartActive)
	{
		CalculatePriorityBucketsAndDistributeBandwidth();
	}

	return NextServiceId;
}

void UDownlinkBandwidthAllocatorSubsystem::UnregisterMonitoredService(UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	// Only regenerate if we actually remove a service
	if (TrackedServices.Remove(ServiceID) != 0)
	{
		ServiceID = UE::BandwidthAllocatorInterface::InvalidServiceHandle;
		CalculatePriorityBucketsAndDistributeBandwidth();
		RecalculateCurrentBandwidthUsage();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateServiceConfig(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, const UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData& NewConfigData)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		const UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData& OldConfig = Service->ConfigData;
		const bool bPriorityChanged = OldConfig.InGameplayPriority != NewConfigData.InGameplayPriority
			|| OldConfig.IdleGameplayPriority != NewConfigData.IdleGameplayPriority;
		const bool bBandwidthChanged = OldConfig.GuaranteedBandwidthInKbps != NewConfigData.GuaranteedBandwidthInKbps
			|| OldConfig.BandwidthThrottleLimitInKbps != NewConfigData.BandwidthThrottleLimitInKbps;

		if (!bPriorityChanged && !bBandwidthChanged)
		{
			return;
		}

		UE_LOGF(LogDownlinkBandwidthAllocator, Log, "Service %ls config updated: InGameplay %u->%u, Idle %u->%u, Guaranteed %i->%i Kbps, Throttle %i->%i Kbps",
			*Service->ServiceName,
			(uint8)OldConfig.InGameplayPriority, (uint8)NewConfigData.InGameplayPriority,
			(uint8)OldConfig.IdleGameplayPriority, (uint8)NewConfigData.IdleGameplayPriority,
			OldConfig.GuaranteedBandwidthInKbps, NewConfigData.GuaranteedBandwidthInKbps,
			OldConfig.BandwidthThrottleLimitInKbps, NewConfigData.BandwidthThrottleLimitInKbps);

		Service->ConfigData = NewConfigData;

		if (bPriorityChanged)
		{
			SortTrackedServicesByPriority();
		}

		// Service may be invalidated by the sort above, don't touch it past this point
		CalculatePriorityBucketsAndDistributeBandwidth();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::SortTrackedServicesByPriority()
{
	TrackedServices.ValueStableSort([&](const FManagedService& ServiceA, const FManagedService& ServiceB)
		{
			uint8 ValueA = GetPriorityValueForService(ServiceA);
			uint8 ValueB = GetPriorityValueForService(ServiceB);
			// Sorts in ascending priority, so lower numerical (higher listed) services can be allotted to first
			return ValueA < ValueB;
		});
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateServiceAllocationCallback(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback&& AllocationCallback)
{
	UE::TScopeLock Lock(Mutex);

	if (!TrackedServices.Contains(ServiceID) || ServiceID <= UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	TrackedServices[ServiceID].OnBandwidthUpdate = MoveTemp(AllocationCallback);

	if (TrackedServices[ServiceID].bActiveConnection && TrackedServices[ServiceID].AllotedBandwidthKbps > 0)
	{
		TrackedServices[ServiceID].OnBandwidthUpdate(MoveTemp(TrackedServices[ServiceID].AllotedBandwidthKbps));
	}
}

void UDownlinkBandwidthAllocatorSubsystem::UnbindToCVarSubscription(FDelegateHandle& Handle)
{ 
	if (Handle.IsValid())
	{
		CVarSubscriptionDelegate.Remove(Handle);
		Handle.Reset();
	}
}

void UDownlinkBandwidthAllocatorSubsystem::SetActivationForService(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, bool ActiveState)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->bActiveConnection != ActiveState)
		{
			Service->bActiveConnection = ActiveState;
			CalculatePriorityBucketsAndDistributeBandwidth();
		}
	}
}

void UDownlinkBandwidthAllocatorSubsystem::ChangeServicePriority(const UE::BandwidthAllocatorInterface::FServiceHandleID& ServiceID, UE::BandwidthAllocatorInterface::EBandwidthPriority NewPriority, UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState PriorityState)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		bool DidPriorityChange = false;
		switch (PriorityState) 
		{
		case UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay:
			DidPriorityChange = Service->ConfigData.IdleGameplayPriority != NewPriority;
			Service->ConfigData.IdleGameplayPriority = NewPriority;
			break;
		case UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay:
			DidPriorityChange = Service->ConfigData.InGameplayPriority != NewPriority;
			Service->ConfigData.InGameplayPriority = NewPriority;
			break;
		default:
			DidPriorityChange = Service->ConfigData.InGameplayPriority != NewPriority
				|| Service->ConfigData.IdleGameplayPriority != NewPriority;
			Service->ConfigData.IdleGameplayPriority = NewPriority;
			Service->ConfigData.InGameplayPriority = NewPriority;
			break;
		}

		if (DidPriorityChange)
		{
			CalculatePriorityBucketsAndDistributeBandwidth();
		}
	}
}

float UDownlinkBandwidthAllocatorSubsystem::GetGameplayProtectionScoringDifference() const
{
	return FMath::Abs(PreviousGameplayPerformanceProportion - CurrentGameplayPerformanceProportion);
}

float UDownlinkBandwidthAllocatorSubsystem::ScorePacketLossAccordingToThresholds() const
{
	const FVector2f PercentageRange{ 0.0f, 1.0f };
	const FVector2f ThresholdRange{ DefinedConfig.GameplayQualityPaddingLossLower, DefinedConfig.GameplayQualityPaddingLossUpper };

	return FMath::GetMappedRangeValueClamped(ThresholdRange, PercentageRange, CurrentGameplayNetworkingScore.PacketLossProportion);
}

float UDownlinkBandwidthAllocatorSubsystem::ScoreLatencyAccordingToThresholds() const
{
	const float AdjustedBaselineMS = (CurrentGameplayNetworkingScore.BaselinePingMS + FMath::Max(DefinedConfig.GameplayQualityPaddingLatencyShiftMS, 1.0f));
	const float LowestBaselineInMS = AdjustedBaselineMS + (AdjustedBaselineMS * DefinedConfig.GameplayQualityPaddingLatencyLower);
	const float UpperBaselineInMS = AdjustedBaselineMS + (AdjustedBaselineMS * DefinedConfig.GameplayQualityPaddingLatencyUpper);
	const FVector2f ThresholdRange{ LowestBaselineInMS, UpperBaselineInMS };
	const FVector2f PercentageRange{ 0.0f, 1.0f };

	return FMath::GetMappedRangeValueClamped(ThresholdRange, PercentageRange, CurrentGameplayNetworkingScore.AveragePingVarianceMS);
}

float UDownlinkBandwidthAllocatorSubsystem::CalculateGameplayDegradationScore() const
{
	const float PacketLossScore = ScorePacketLossAccordingToThresholds();
	const float LatencyScore = ScoreLatencyAccordingToThresholds();

	return FMath::Max(LatencyScore, PacketLossScore);
}

void UDownlinkBandwidthAllocatorSubsystem::EvaluateGameplayNetworkingPerformance()
{
	int32 AvailableBandwidthKbps = FMath::Abs(CapKbps);
	int32 ReservedGameplayBandwidthInKbpsToUse = (!IsGameplayReserveBudgetDisabled()) ? ReservedGameplayBandwidthKbps : 0;

	if (CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay && DefinedConfig.EnableAdditionalGameplayProtection)
	{
		CurrentGameplayPerformanceProportion = CalculateGameplayDegradationScore();
		const float ScoringDeltaThresholdClamped = FMath::Clamp(DefinedConfig.GameplayQualityScoringDelta, 0.0f, 1.0f);
		CurrentGameplayScoringDelta = GetGameplayProtectionScoringDifference();
		const bool bScoringDeltaWasMet = ScoringDeltaThresholdClamped <= CurrentGameplayScoringDelta;
		const bool bCurrentScoreHasReachedAThreshold = FMath::IsNearlyEqual(CurrentGameplayPerformanceProportion, 0.0f) || FMath::IsNearlyEqual(CurrentGameplayPerformanceProportion, 1.0f);

		if (bScoringDeltaWasMet || bCurrentScoreHasReachedAThreshold)
		{
			// We are in gameplay and should apply the gameplay padding values
			int32 NetDriverReducedAvailableBandwidth = AvailableBandwidthKbps - ReservedGameplayBandwidthInKbpsToUse;

			// Determines if additional reduction is needed:
			// CalculateGameplayDegradationPercentageScore can only return a score 
			// from 0-1 to represent the percentage range in the performance scoring.
			// This means we will denote the following:
			// 0% - There is no padding needed, so we are either at 0 or ramping to 0 padding
			// 0.1-99% - We have surpassed a lower threshold and will begin ramping padding according to that percentage
			// 100% - This means we have reached a hard threshold and padding should be maximized
			if (CurrentGameplayPerformanceProportion > 0.0f && CurrentGameplayPerformanceProportion < 1.0f)
			{
				// Value needs a reset since we are reducing again
				if (GameplayPaddingReductionStartTime != 0.0f)
				{
					GameplayPaddingReductionStartTime = 0.0f;
				}

				const float ClampedPaddingExponent = FMath::Max(0.0f, DefinedConfig.GameplayQualityPaddingStepExp);
				GameplayBandwidthQualityPaddingKbps = NetDriverReducedAvailableBandwidth - static_cast<int32>(FMath::InterpEaseOut<float>(static_cast<float>(NetDriverReducedAvailableBandwidth), 0.0f, CurrentGameplayPerformanceProportion, ClampedPaddingExponent));
			}
			else if (FMath::IsNearlyEqual(CurrentGameplayPerformanceProportion, 1.0f))
			{
				// Value needs a reset since we are reducing again
				if (GameplayPaddingReductionStartTime != 0.0f)
				{
					GameplayPaddingReductionStartTime = 0.0f;
				}

				// Hard sets padding to all available bandwidth
				GameplayBandwidthQualityPaddingKbps = NetDriverReducedAvailableBandwidth;
			}
			else if (GameplayBandwidthQualityPaddingKbps != 0)
			{
				if (GameplayPaddingReductionStartTime == 0.0f)
				{
					GameplayPaddingReductionStartTime = static_cast<float>(FPlatformTime::Seconds());
				}

				float CurrentTime = static_cast<float>(FPlatformTime::Seconds());

				const float ClampedPaddingExponent = FMath::Max(0.0f, DefinedConfig.GameplayQualityPaddingStepExp);
				float AlphaBlendFromRampTime = (CurrentTime - GameplayPaddingReductionStartTime) / DefinedConfig.GameplayProtectionRecoveryTimeInSeconds;
				AlphaBlendFromRampTime = FMath::Clamp(AlphaBlendFromRampTime, 0.0f, 1.0f);
				GameplayBandwidthQualityPaddingKbps =
					static_cast<int32>(FMath::InterpEaseOut<float>(static_cast<float>(GameplayBandwidthQualityPaddingKbps), 0.0f, AlphaBlendFromRampTime, ClampedPaddingExponent));
			}

			GameplayBandwidthQualityPaddingKbps = FMath::Clamp(GameplayBandwidthQualityPaddingKbps, 0, NetDriverReducedAvailableBandwidth);

			PreviousGameplayPerformanceProportion = CurrentGameplayPerformanceProportion;
		}
	}
	else
	{
		// CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay
		// or DLBW::GEnableAdditionalGameplayProtection == false
		GameplayBandwidthQualityPaddingKbps = 0;
		PreviousGameplayPerformanceProportion = 0;
		CurrentGameplayPerformanceProportion = 0;
		CurrentGameplayScoringDelta = 0.0f;
	}
}

void UDownlinkBandwidthAllocatorSubsystem::AccumulateGameplayProtectionTelemetry()
{
	UE::TScopeLock Lock(Mutex);

	if (CurrentGameplayPriorityState != UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay
		|| !DefinedConfig.EnableAdditionalGameplayProtection)
	{
		return;
	}

	// Accumulate the telemetry averages
	TelemetryGameplayScoreSum += CurrentGameplayPerformanceProportion;
	++TelemetryGameplaySampleCount;

	// We only want to average the padding over the ticks where padding was actually applied
	if (GameplayBandwidthQualityPaddingKbps > 0)
	{
		TelemetryGameplayPaddingKbpsSum += GameplayBandwidthQualityPaddingKbps;
		++TelemetryGameplayPaddingActiveCount;
	}

	// We only want to measure the rate of change when the score is changing (it'll be zero for most ticks)
	if (!FMath::IsNearlyZero(CurrentGameplayScoringDelta))
	{
		TelemetryGameplayScoreDeltaSum += CurrentGameplayScoringDelta;
		++TelemetryGameplayScoreDeltaSampleCount;
	}
}

void UDownlinkBandwidthAllocatorSubsystem::AccumulateServiceUsageTelemetry()
{
	UE::TScopeLock Lock(Mutex);

	for (TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		UE::BandwidthAllocatorInterface::FServiceHandleID HandleId = ServicePair.Key;
		FManagedService& ServiceRef = ServicePair.Value;
		if (ServiceRef.bActiveConnection)
		{
			if (FBandwidthServiceAverageUsage* ServiceAverageUsagePtr = TelemetryAverageUsagePerService.Find(HandleId))
			{
				ServiceAverageUsagePtr->SampleCount++;
				ServiceAverageUsagePtr->AllocatedBandwidthKbpsSum += ServiceRef.AllotedBandwidthKbps;
				ServiceAverageUsagePtr->BandwidthUtilizationKbpsSum += ServiceRef.BandwidthUtilizedByServiceKbps;
			}
			else
			{
				FBandwidthServiceAverageUsage NewAverageUsage;
				NewAverageUsage.ServiceName = ServiceRef.ServiceName;
				NewAverageUsage.SampleCount = 1;
				NewAverageUsage.AllocatedBandwidthKbpsSum = ServiceRef.AllotedBandwidthKbps;
				NewAverageUsage.BandwidthUtilizationKbpsSum = ServiceRef.BandwidthUtilizedByServiceKbps;
				TelemetryAverageUsagePerService.Add(HandleId, MoveTemp(NewAverageUsage));
			}
		}
	}
}

int32 UDownlinkBandwidthAllocatorSubsystem::GetCurrentMaxAvailableBandwidthInBytes()
{
	EvaluateGameplayNetworkingPerformance();

	int32 AvailableBandwidthKbps = FMath::Abs(CapKbps);
	int32 ReservedGameplayBandwidthInKbpsToUse = (!IsGameplayReserveBudgetDisabled()) ? ReservedGameplayBandwidthKbps : 0;

	int32 ReductionToUse = 0;
	if (CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay)
	{
		const int32 CalculatedReductionBandwidth = ReservedGameplayBandwidthInKbpsToUse + GameplayBandwidthQualityPaddingKbps;
		ReductionToUse = (CalculatedReductionBandwidth <= 0) ? MinReservedGameplayBandwidthKbps : CalculatedReductionBandwidth;
	}

	AvailableBandwidthKbps = CapKbps - ReductionToUse;

	if (DefinedConfig.EnableReactiveGameplayProtection && ReactiveProtectionBandwidthLimitKbps > 0 && CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay)
	{
		AvailableBandwidthKbps = static_cast<int32>(FMath::Max(static_cast<double>(MinReservedGameplayBandwidthKbps), ReactiveProtectionBandwidthLimitKbps - ReservedGameplayBandwidthInKbpsToUse));
		UE_LOGF(LogDownlinkBandwidthAllocatorReactiveGameplay, VeryVerbose, "Setting AvailableBandwidthKbps: %i", AvailableBandwidthKbps);
	}

	// Overflow and negative value protection for byte conversion
	constexpr int32 IntMax = TNumericLimits<int32>::Max(); 
	const int32 AbsoluteMinimumToReturn = UE::BandwidthAllocatorInterface::MinimumEnforcementBandwidthKbps * UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue;
	const int32 ReturnVal = (AvailableBandwidthKbps > IntMax / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue) ? IntMax : AvailableBandwidthKbps * UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue;
	return FMath::Clamp(ReturnVal, AbsoluteMinimumToReturn, IntMax);
}

#if CSV_PROFILER_STATS
void UDownlinkBandwidthAllocatorSubsystem::UpdateCsvStats()
{
	if (!FCsvProfiler::Get()->IsCapturing())
	{
		return;
	}

	const FBandwidthAllocatorTelemetry Snapshot = GetTelemetrySnapshot();

	const int32 DeltaDecisions = Snapshot.DecisionCount - CsvPreviousDecisionCount;
	const int32 DeltaReallocations = Snapshot.ReallocationCount - CsvPreviousReallocationCount;
	const int32 DeltaErrors = Snapshot.AllocatorErrors - CsvPreviousAllocatorErrors;
	CsvPreviousDecisionCount = Snapshot.DecisionCount;
	CsvPreviousReallocationCount = Snapshot.ReallocationCount;
	CsvPreviousAllocatorErrors = Snapshot.AllocatorErrors;

	// Allocator state
	CSV_CUSTOM_STAT(BandwidthAllocator, EffectiveBandwidthKbps, Snapshot.EffectiveBandwidthKbps, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, NumRegisteredSystems, Snapshot.NumRegisteredSystems, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, Enabled, Snapshot.NumRegisteredSystems > 0 ? 1 : 0, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, Enforcing, Snapshot.bEnforcing ? 1 : 0, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, InGameplay, Snapshot.bInGameplay ? 1 : 0, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, BandwidthPercentage, Snapshot.BandwidthPercentage, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, RolloutPercentage, Snapshot.RolloutPercentage, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, MinGameplayReserveKbps, Snapshot.MinGameplayReserveKbps, ECsvCustomStatOp::Set);

	// Per-tick deltas
	CSV_CUSTOM_STAT(BandwidthAllocator, DecisionsPerTick, DeltaDecisions, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, ReallocationsPerTick, DeltaReallocations, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, ErrorsPerTick, DeltaErrors, ECsvCustomStatOp::Set);

	// Measurement data
	CSV_CUSTOM_STAT(BandwidthAllocator, MeasuredBandwidthKbps, Snapshot.MeasuredBandwidthKbps, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, MeasurementAverageKbps, Snapshot.MeasurementAverageKbps, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, MeasurementMinKbps, Snapshot.MeasurementMinKbps, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, MeasurementMaxKbps, Snapshot.MeasurementMaxKbps, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(BandwidthAllocator, MeasurementVariancePct, Snapshot.MeasurementVariancePercent, ECsvCustomStatOp::Set);
}

void UDownlinkBandwidthAllocatorSubsystem::UpdateCsvMetadata()
{
	CSV_METADATA(TEXT("DLBWCapOverrideKbps"), *FString::FromInt(GetCapOverrideKbps()));
	CSV_METADATA(TEXT("DLBWConfigPreset"), *DLBW::GConfigPresetName);
	CSV_METADATA(TEXT("DLBWEnforcementEnabled"), IsEnforcementEnabled() ? TEXT("1") : TEXT("0"));
	CSV_METADATA(TEXT("DLBWBandwidthProportion"), *FString::Printf(TEXT("%.3f"), DefinedConfig.BandwidthProportionToUse));
	CSV_METADATA(TEXT("DLBWBandwidthProportionNonGameplay"), *FString::Printf(TEXT("%.3f"), DefinedConfig.BandwidthProportionToUseNonGameplay));
	bCSVMetadataSet = true;
}
#endif

void UDownlinkBandwidthAllocatorSubsystem::CalculatePriorityBucketsAndDistributeBandwidth()
{
	using namespace UE::BandwidthAllocatorInterface;

	UE::TScopeLock Lock(Mutex);

	TelemetryDecisionCount++;
	
	int32 CurrentBandwidthBudgetInBytes = GetCurrentMaxAvailableBandwidthInBytes();
	LastDistributionBudgetKbps = CurrentBandwidthBudgetInBytes / KilobitsToBytesConversionValue;
	if (CurrentBandwidthBudgetInBytes <= 0 && GameplayBandwidthQualityPaddingKbps <= 0)
	{
		if (bCanPriorityBucketBandwidthCapErrorLog)
		{
			TrackAllocationErrors();
			bCanPriorityBucketBandwidthCapErrorLog = false;
			UE_LOGF(LogDownlinkBandwidthAllocator, Warning, "%ls - BandwidthBudgetPerFrame was set to less than 0. Value: %i, CapKbps: %i",
				UE_SOURCE_LOCATION, CurrentBandwidthBudgetInBytes, CapKbps);
		}

		return;
	}
	else
	{
		bCanPriorityBucketBandwidthCapErrorLog = true;
	}

	// If we are generating a new set of buckets, then we need to remove stale data
	if (PriorityBucketMapping.Num() != 0)
	{
		PriorityBucketMapping.Reset();
	}
	
	// We need to generate the current priority buckets since services could have changed
	for (TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		FManagedService& ServiceRef = ServicePair.Value;
		if (!ServiceRef.bActiveConnection)
		{
			//if not active, then don't distribute bandwidth for it, and make sure we're at the MinimumEnforcementBandwidth
			const bool bBandwidthNeedsUpdate = bForceServiceBandwidthCallback || ServiceRef.AllotedBandwidthKbps != MinimumEnforcementBandwidthKbps;
			if (ServiceRef.OnBandwidthUpdate.IsSet() && bBandwidthNeedsUpdate)
			{
				ServiceRef.AllotedBandwidthKbps = UE::BandwidthAllocatorInterface::MinimumEnforcementBandwidthKbps;
				ServiceRef.OnBandwidthUpdate(MoveTemp(ServiceRef.AllotedBandwidthKbps));
			}
			continue;
		}
	
		UE::BandwidthAllocatorInterface::FPriorityBucket& PriorityBucket = PriorityBucketMapping.FindOrAdd(GetPriorityValueForService(ServiceRef));
		PriorityBucket.ServicesForThisPriorityBucket.Add(ServicePair.Key);
	}

	// CurrentBandwidthBudgetInBytes is the amount to distribute to all services (gameplay reserve and protection padding have been applied by this point)
	// Each PriorityBucket takes a set percentage of RemainingBandwidthForPriority, apart from the last Bucket which takes the remainder
	// Then each one divides up the RemainingBandwidthForPriority for its services and can allocate up to this maximum
	// Leftovers are trickled down between services and to the next priority
	// We use actual bandwidth usage to correctly size the remaining buckets - this means that services can be scaled down if a service is behaving badly and
	// using more than its share, but this allows us to fit to the overall bandwidth budget as closely as possible - protecting gameplay rather than making
	// the situation worse by adding even more bandwidth usage on top to keep things 'fair' for lower priority services. Starvation is managed through the
	// Guaranteed minimum bandwidth values so in cases where a service was too greedy, we still allow oversubscription - this is effectively a managed
	// failstate where we allow normal packet congestion control to do its best, rather than allow services to 'break' by giving them less than needed.

	int32 PriorityStatesRemaining = PriorityBucketMapping.Num();
	for (TPair<EBandwidthPriority, FPriorityBucket>& CurrentPriorityStatePair : PriorityBucketMapping)
	{
		FPriorityBucket& Bucket = CurrentPriorityStatePair.Value;
		Bucket.BandwidthAllocatedForPriorityBucketBytes = 0;

		// If we are the last PriorityState, we get all remaining bandwidth, otherwise take a share of it and leave the rest for lower priority buckets
		int32 RemainingBandwidthForPriorityInBytes = PriorityStatesRemaining == 1 ? CurrentBandwidthBudgetInBytes : static_cast<int32>(static_cast<float>(CurrentBandwidthBudgetInBytes) * DefinedConfig.PriorityWeightFactor);
		CurrentBandwidthBudgetInBytes -= RemainingBandwidthForPriorityInBytes;
		int32 RemainingServices = Bucket.ServicesForThisPriorityBucket.Num();

		for (FServiceHandleID ServiceHandle : Bucket.ServicesForThisPriorityBucket)
		{
			if (!ensure(TrackedServices.Contains(ServiceHandle)))
			{
				continue;
			}

			// Guaranteed minimum can be 0, but BandwidthThrottle maximum defines 0 as unlimited
			FManagedService& ServiceRef = TrackedServices[ServiceHandle];
			FManagedServiceConfigurableData ServiceConfigData = GetConfigurableDataFromServiceOrOverride(ServiceRef);
			const int32 GuaranteedBandwidthInBytes = ServiceConfigData.GuaranteedBandwidthInKbps * UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue;
			int32 BandwidthThrottleLimitInBytes = ServiceConfigData.BandwidthThrottleLimitInKbps > 0 ? ServiceConfigData.BandwidthThrottleLimitInKbps * UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue : MAX_int32;
			BandwidthThrottleLimitInBytes = FMath::Max(BandwidthThrottleLimitInBytes, GuaranteedBandwidthInBytes); // ThrottleLimit cannot be less than GuaranteedBandwidth

			// Divide up the remaining bandwidth for this priority by the remaining services, and then apply the Minimum and Maximum clamps to ensure we meet our 'contract' with this service
			// but flag with Telemetry cases where doing so will cause 'oversubscription' because we're allocating more bandwidth than we should be.
			int32 BandwidthForServiceBytes = RemainingBandwidthForPriorityInBytes / FMath::Max(1, RemainingServices);
			BandwidthForServiceBytes = FMath::Clamp(BandwidthForServiceBytes, GuaranteedBandwidthInBytes, BandwidthThrottleLimitInBytes);
			BandwidthForServiceBytes = FMath::Max(BandwidthForServiceBytes, MinimumEnforcementBandwidthKbps * UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);

			const int32 PreviousAllocatedBandwidthKbps = ServiceRef.AllotedBandwidthKbps;
			ServiceRef.AllotedBandwidthKbps = BandwidthForServiceBytes / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue;
			Bucket.BandwidthAllocatedForPriorityBucketBytes += BandwidthForServiceBytes;
			
			const bool bBandwidthNeedsUpdate = bForceServiceBandwidthCallback || ServiceRef.AllotedBandwidthKbps != PreviousAllocatedBandwidthKbps;
			if (HasValueEnforcementPassed() && ServiceRef.OnBandwidthUpdate.IsSet() && bBandwidthNeedsUpdate)
			{
				ServiceRef.OnBandwidthUpdate(MoveTemp(ServiceRef.AllotedBandwidthKbps));
				TelemetryReallocationCount++;
			}
			
			// Reduce RemainingBandwidth by larger of GuaranteedMin or ActualUsage, do not reduce past 0
			const int32 BandwidthUsedBytes = FMath::Max(BandwidthForServiceBytes, ServiceRef.BandwidthUtilizedByServiceKbps * UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);
			
			RemainingBandwidthForPriorityInBytes = FMath::Max(0, RemainingBandwidthForPriorityInBytes-BandwidthUsedBytes);

			RemainingServices--;
		}

		// Trickle down any remaining bandwidth for the next priority bucket to use
		CurrentBandwidthBudgetInBytes += RemainingBandwidthForPriorityInBytes;

		PriorityStatesRemaining--;
	}

	if (HasValueEnforcementPassed())
	{
		bForceServiceBandwidthCallback = false;
	}
}

UE::BandwidthAllocatorInterface::EBandwidthPriority UDownlinkBandwidthAllocatorSubsystem::GetPriorityValueForService(const FManagedService& MonitoredService) const
{
	const UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData ServiceConfig = GetConfigurableDataFromServiceOrOverride(MonitoredService);
	return (CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay) ? ServiceConfig.IdleGameplayPriority : ServiceConfig.InGameplayPriority;
}

void UDownlinkBandwidthAllocatorSubsystem::LogAllocatorState(bool bPrint)
{
	constexpr const FStringView CategoryName = TEXT("Downlink Bandwidth Allocator");
	constexpr const float CategoryScale = 1.75f;
	constexpr const float EntryScale = 1.0f;
	const FColor CategoryColor = FColor::Emerald;
	const FColor EntryColor = FColor::Cyan;
	TArray<FString> LogText;

	auto WriteLogEntry = [bPrint, &LogText, &CategoryName](const FString& Message, float Scale, FColor Color, bool bIsSubHeader = false)
		{ 
			IClientBandwidthGlobalDelegates::AddTextToDebugDisplay(CategoryName, Message, Scale, Color, bIsSubHeader);
			if (bPrint) 
			{ 
				LogText.Add(Message);
			}
		};

	// Need to clear since we are logging on Tick
	IClientBandwidthGlobalDelegates::ClearDebugInfoForTick(CategoryName);
	
	FString PrintMsg = TEXT("UDownlinkBandwidthAllocatorSubsystem Internal Data:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	PrintMsg = FString::Printf(TEXT("Default Bandwidth Cap in Kbps: %i"), static_cast<int>(DLBW::GDefaultBandwidthToAllocate));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("NetDriver Reserved Bandwidth during gameplay in Kbps: %i"), static_cast<int>(ReservedGameplayBandwidthKbps));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Minimum Bandwidth Cap during gameplay in Kbps: %i"), static_cast<int>(MinReservedGameplayBandwidthKbps));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Current Bandwidth Cap in Kbps: %i"), static_cast<int>(CapKbps));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Current Gameplay Priority State: %ls"),
		(CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay) ? TEXT("Outside Normal Gameplay") : TEXT("In Active Gameplay"));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Additional Gameplay Padding State : %ls"), (DefinedConfig.EnableAdditionalGameplayProtection) ? TEXT("True") : TEXT("False"));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Gameplay Packet Loss Soft Threshold : %.2f"), DefinedConfig.GameplayQualityPaddingLossLower * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Gameplay Packet Loss Hard Threshold : %.2f"), DefinedConfig.GameplayQualityPaddingLossUpper * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Gameplay Latency Soft Threshold : %.2f"), DefinedConfig.GameplayQualityPaddingLatencyLower * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Gameplay Latency Hard Threshold : %.2f"), DefinedConfig.GameplayQualityPaddingLatencyUpper * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Current Gameplay Protection Score: %.2f"), CurrentGameplayPerformanceProportion * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Previous Frame Gameplay Protection Score: %.2f"), PreviousGameplayPerformanceProportion * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Current Gameplay Protection Score Delta: %.2f"), GetGameplayProtectionScoringDifference() * 100.0f);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Current Gameplay Protection Padding Kbps: %i"), GameplayBandwidthQualityPaddingKbps);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Gameplay Protection Padding Exponent : %.2f"), DefinedConfig.GameplayQualityPaddingStepExp);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Gameplay Protection Recovery Time : %.3f s"), DefinedConfig.GameplayProtectionRecoveryTimeInSeconds);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Tick Polling: %0.3f s"), DLBW::CVarDLBWDistributionPolling.GetValueOnAnyThread());
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	if (CurrentGameplayPriorityState == UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay)
	{
		PrintMsg = TEXT("UDownlinkBandwidthAllocatorSubsystem Gameplay Protection Values:");
		WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

		PrintMsg = FString::Printf(TEXT("Packet Loss Percent : %.2f"), CurrentGameplayNetworkingScore.PacketLossProportion);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Avg Ping Variance: %.2f ms"), CurrentGameplayNetworkingScore.AveragePingVarianceMS);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Baseline Ping: %.2f ms"), CurrentGameplayNetworkingScore.BaselinePingMS);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Baseline Shift: %.2f ms"), DefinedConfig.GameplayQualityPaddingLatencyShiftMS);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	PrintMsg = TEXT("UDownlinkBandwidthAllocatorSubsystem Prioritization:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	PrintMsg = FString::Printf(TEXT("Priority Weight Factor: %.2f"), DefinedConfig.PriorityWeightFactor);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	for (TPair<UE::BandwidthAllocatorInterface::EBandwidthPriority, UE::BandwidthAllocatorInterface::FPriorityBucket>& BucketData : PriorityBucketMapping)
	{
		PrintMsg = FString::Printf(TEXT("Bucket Priority Value: %ls"), *LexToString(BucketData.Key));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
		
		PrintMsg = FString::Printf(TEXT("Bucket Service Count: %u"), static_cast<uint32>(BucketData.Value.ServicesForThisPriorityBucket.Num()));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
		
		PrintMsg = FString::Printf(TEXT("Bandwidth Bytes for this Bucket: %i"), static_cast<int32>(BucketData.Value.BandwidthAllocatedForPriorityBucketBytes));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	PrintMsg = TEXT("UDownlinkBandwidthAllocatorSubsystem Tracked Services:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	for (const TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServiceData : TrackedServices)
	{
		PrintMsg = FString::Printf(TEXT("Tracked Service ID: %i, Name: %ls"), static_cast<int>(ServiceData.Key), *ServiceData.Value.ServiceName);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		const UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData ServiceConfig = GetConfigurableDataFromServiceOrOverride(ServiceData.Value);

		PrintMsg = FString::Printf(TEXT("Service Gameplay Priority Value: %ls"), *LexToString(ServiceConfig.InGameplayPriority));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Idle Priority Value: %ls"), *LexToString(ServiceConfig.IdleGameplayPriority));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Is Service Currently Active: %ls"), (ServiceData.Value.bActiveConnection) ? TEXT("True") : TEXT("False"));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = TEXT("Service Bandwidth Throttle Limit: Null");
		if (ServiceConfig.BandwidthThrottleLimitInKbps > 0)
		{
			PrintMsg = FString::Printf(TEXT("Service Bandwidth Throttle Limit in Kbps: %i"), static_cast<int>(ServiceConfig.BandwidthThrottleLimitInKbps));
		}
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = TEXT("Service Guaranteed Available Bandwidth: Null");
		if (ServiceConfig.GuaranteedBandwidthInKbps > 0)
		{
			PrintMsg = FString::Printf(TEXT("Service Guaranteed Available Bandwidth in Kbps: %i"), static_cast<int>(ServiceConfig.GuaranteedBandwidthInKbps));
		}
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Allotted Bandwidth in Kbps: %i"), static_cast<int>(ServiceData.Value.AllotedBandwidthKbps));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Bound Callback: %ls"), (ServiceData.Value.OnBandwidthUpdate.IsSet()) ? TEXT("Set") : TEXT("Unset"));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	if (bPrint)
	{
		UE_LOGF(LogDownlinkBandwidthAllocator, Log, "UDownlinkBandwidthAllocatorSubsystem Logging Breakdown:");

		for (const FString& Text : LogText)
		{
			UE_LOGF(LogDownlinkBandwidthAllocator, Log, "%ls", *Text);
		}

		UE_LOGF(LogDownlinkBandwidthAllocator, Log, "UDownlinkBandwidthAllocatorSubsystem Logging Complete.");
	}

	LogReactiveGameplayProtection(bPrint);

	PublishAllocationSnapshot();
}

void UDownlinkBandwidthAllocatorSubsystem::PublishAllocationSnapshot()
{
	using UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot;
	using UE::ClientBandwidthDelegates::FDebugPriorityBucketAllocation;
	using UE::ClientBandwidthDelegates::FDebugServiceAllocation;

	constexpr const FStringView CategoryName = TEXT("Downlink Bandwidth Allocation");

	FDebugBandwidthAllocationSnapshot Snapshot;
	{
		// Taken separately from Mutex, because Tick holds this lock while it takes Mutex
		UE::TScopeLock Lock(BandwidthChangedMutex);
		Snapshot.MeasuredBandwidthKbps = static_cast<int32>(LastBandwidthMeasurementBps / UE::BandwidthAllocatorInterface::KilobitsToBytesConversionValue);
	}

	{
		UE::TScopeLock Lock(Mutex);

		auto MakeDebugServiceAllocation = [this](UE::BandwidthAllocatorInterface::FServiceHandleID ServiceID, const FManagedService& Service)
		{
			const UE::BandwidthAllocatorInterface::FManagedServiceConfigurableData ServiceConfig = GetConfigurableDataFromServiceOrOverride(Service);

			FDebugServiceAllocation Allocation;
			Allocation.ServiceID = ServiceID;
			Allocation.ServiceName = Service.ServiceName;
			Allocation.bActiveConnection = Service.bActiveConnection;
			Allocation.AllotedBandwidthKbps = Service.AllotedBandwidthKbps;
			Allocation.BandwidthUtilizedByServiceKbps = Service.BandwidthUtilizedByServiceKbps;
			Allocation.GuaranteedBandwidthInKbps = ServiceConfig.GuaranteedBandwidthInKbps;
			Allocation.BandwidthThrottleLimitInKbps = ServiceConfig.BandwidthThrottleLimitInKbps;
			return Allocation;
		};

		Snapshot.BandwidthBudgetKbps = LastDistributionBudgetKbps;
		Snapshot.PriorityWeightFactor = DefinedConfig.PriorityWeightFactor;

		for (const TPair<UE::BandwidthAllocatorInterface::EBandwidthPriority, UE::BandwidthAllocatorInterface::FPriorityBucket>& BucketPair : PriorityBucketMapping)
		{
			FDebugPriorityBucketAllocation& BucketAllocation = Snapshot.PriorityBuckets.AddDefaulted_GetRef();
			BucketAllocation.PriorityName = UE::BandwidthAllocatorInterface::LexToString(BucketPair.Key);

			for (UE::BandwidthAllocatorInterface::FServiceHandleID ServiceID : BucketPair.Value.ServicesForThisPriorityBucket)
			{
				if (const FManagedService* Service = TrackedServices.Find(ServiceID))
				{
					BucketAllocation.Services.Add(MakeDebugServiceAllocation(ServiceID, *Service));
				}
			}
		}

		for (const TPair<UE::BandwidthAllocatorInterface::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
		{
			if (!ServicePair.Value.bActiveConnection)
			{
				Snapshot.InactiveServices.Add(MakeDebugServiceAllocation(ServicePair.Key, ServicePair.Value));
			}
		}
	}

	IClientBandwidthGlobalDelegates::ClearDebugInfoForTick(CategoryName);
	IClientBandwidthGlobalDelegates::AddBandwidthAllocationToDebugDisplay(CategoryName, Snapshot);
}

void UDownlinkBandwidthAllocatorSubsystem::LogReactiveGameplayProtection(bool bPrint)
{
	using namespace UE::BandwidthAllocatorInterface;

	constexpr const FStringView CategoryName = TEXT("Reactive Gameplay Protection");
	constexpr const float CategoryScale = 1.75f;
	constexpr const float EntryScale = 1.0f;
	const FColor CategoryColor = FColor::Emerald;
	const FColor EntryColor = FColor::Cyan;
	const FColor HighlightColor = FColor::Yellow;
	TArray<FString> LogText;

	auto WriteLogEntry = [bPrint, &LogText, &CategoryName](const FString& Message, float Scale, FColor Color, bool bIsSubHeader = false)
		{
			IClientBandwidthGlobalDelegates::AddTextToDebugDisplay(CategoryName, Message, Scale, Color, bIsSubHeader);
			if (bPrint)
			{
				LogText.Add(Message);
			}
		};

	auto GetDirectionColor = [](EReactiveGameplayProtectionProbeStateDirection Direction)
		{
			switch (Direction)
			{
			case EReactiveGameplayProtectionProbeStateDirection::DecreasingBandwidth:
				return FColor::Red;
			case EReactiveGameplayProtectionProbeStateDirection::IncreasingBandwidth:
				return FColor::Green;
			default:
				return FColor::Yellow;
			}
		};

	const double CurrentTime = FPlatformTime::Seconds();

	auto WriteWindowEntries = [&](const FReactiveBandwidthWindowMeasurement& Window, int32 WindowIndex)
		{
			WriteLogEntry(FString::Printf(TEXT("Window Index: %i, Age: %.1f s, Samples: %i"), WindowIndex, CurrentTime - Window.StartTimestamp, Window.SampleCount), EntryScale, EntryColor);
			WriteLogEntry(FString::Printf(TEXT("Avg Ping: %.2f ms, Baseline Ping: %.2f ms"), Window.AvgPing, Window.BaselinePing), EntryScale, EntryColor);
			WriteLogEntry(FString::Printf(TEXT("Avg Ping Diff: %.2f ms"), Window.AvgPingDiff), EntryScale, EntryColor);
			WriteLogEntry(FString::Printf(TEXT("Avg Packet Loss: %.2f%%, Avg Packet Loss Diff: %+.2f%%"), Window.AvgPacketLoss * 100.0f, Window.AvgPacketLossDiff * 100.0f), EntryScale, EntryColor);
			WriteLogEntry(FString::Printf(TEXT("Avg Bandwidth Usage: %.0f Kbps"), Window.AvgBandwidthUsageKbps), EntryScale, EntryColor);
			WriteLogEntry(FString::Printf(TEXT("Target Rating: %i, Actual Rating: %i"), Window.TargetBandwidthRating, Window.ActualBandwidthRating), EntryScale, EntryColor);
		};

	IClientBandwidthGlobalDelegates::ClearDebugInfoForTick(CategoryName);

	WriteLogEntry(TEXT("Reactive Gameplay Protection State:"), CategoryScale, CategoryColor, true);

	WriteLogEntry(FString::Printf(TEXT("Enabled: %ls"), DefinedConfig.EnableReactiveGameplayProtection ? TEXT("True") : TEXT("False")), EntryScale, EntryColor);
	WriteLogEntry(FString::Printf(TEXT("Bandwidth Direction: %ls"), *LexToString(CurrentWindowProbeStateDirection)), EntryScale, GetDirectionColor(CurrentWindowProbeStateDirection));
	WriteLogEntry(FString::Printf(TEXT("Current Bandwidth Rating: %i, Current Usage: %.0f Kbps"), CurrentWindowProbeStateBandwidthRatingSegment, CurrentBandwidthUsageKbps), EntryScale, EntryColor);
	WriteLogEntry(FString::Printf(TEXT("Bandwidth Limit: %.0f Kbps"), ReactiveProtectionBandwidthLimitKbps), EntryScale, EntryColor);
	WriteLogEntry(FString::Printf(TEXT("Packet Loss Diff Threshold: %.2f%%"), DefinedConfig.ReactiveGameplayPacketLossThreshold * 100.0f), EntryScale, EntryColor);
	WriteLogEntry(FString::Printf(TEXT("BestAvgPing: %.2f BestAvgPacketLoss: %.2f%%"), BestAvgPing, BestAvgPacketLoss), EntryScale, EntryColor);

	WriteLogEntry(TEXT("Bandwidth Ratings:"), CategoryScale, CategoryColor, true);

	if (BandwidthRatingThresholdKbpsList.IsEmpty())
	{
		WriteLogEntry(TEXT("No ratings, bandwidth cap is not set"), EntryScale, EntryColor);
	}

	for (int32 Index = 0; Index < BandwidthRatingThresholdKbpsList.Num(); ++Index)
	{
		const bool bIsCurrentRating = Index == CurrentWindowProbeStateBandwidthRatingSegment;
		WriteLogEntry(FString::Printf(TEXT("%ls Rating %i: %i Kbps"), bIsCurrentRating ? TEXT(">") : TEXT(" "), Index, BandwidthRatingThresholdKbpsList[Index]), EntryScale, bIsCurrentRating ? HighlightColor : EntryColor);
	}

	WriteLogEntry(TEXT("Current Window:"), CategoryScale, CategoryColor, true);

	if (ReactiveBandwidthWindowList.IsValidIndex(CurrentWindowIndex))
	{
		WriteWindowEntries(ReactiveBandwidthWindowList[CurrentWindowIndex], CurrentWindowIndex);
	}
	else
	{
		WriteLogEntry(TEXT("No window recorded"), EntryScale, EntryColor);
	}

	WriteLogEntry(TEXT("Previous Window:"), CategoryScale, CategoryColor, true);

	if (ReactiveBandwidthWindowList.IsValidIndex(PrevWindowIndex) && PrevWindowIndex != CurrentWindowIndex)
	{
		WriteWindowEntries(ReactiveBandwidthWindowList[PrevWindowIndex], PrevWindowIndex);

		if (ReactiveBandwidthWindowList.IsValidIndex(CurrentWindowIndex))
		{
			const float BestAvgPingDiff = ReactiveBandwidthWindowList[CurrentWindowIndex].AvgPing - BestAvgPing;
			WriteLogEntry(FString::Printf(TEXT("Best Avg Ping Change (Current - Best): %+.2f ms"), BestAvgPingDiff), EntryScale, EntryColor);

			const float BestAvgPacketLossDiff = ReactiveBandwidthWindowList[CurrentWindowIndex].AvgPacketLoss - BestAvgPacketLoss;
			WriteLogEntry(FString::Printf(TEXT("Best Avg Packet Loss Change (Current - Best): %+.2f%%"), BestAvgPacketLossDiff * 100.0f), EntryScale, EntryColor);
		}
	}
	else
	{
		WriteLogEntry(TEXT("No window recorded"), EntryScale, EntryColor);
	}

	if (bPrint)
	{
		for (const FString& Text : LogText)
		{
			UE_LOGF(LogDownlinkBandwidthAllocator, Log, "%ls", *Text);
		}
	}
}

double UDownlinkBandwidthAllocatorSubsystem::GetLastMeasurementTimeSec() const
{
	return LastMeasurementTimeSec;
}

void UDownlinkBandwidthAllocatorSubsystem::ResetReactiveTelemetryCounters()
{
	TelemetryReactiveWindowCount = 0;
	TelemetryReactiveTargetCapPercentSum = 0.0;
	TelemetryReactiveTargetCapPercentSampleCount = 0;
	TelemetryReactiveTargetKbpsSum = 0.0;
	TelemetryReactiveMaxRatingCount = 0;
	TelemetryReactiveMinRatingCount = 0;
	TelemetryReactiveRatingWindowCounts.Reset();
	TelemetryReactivePingDiffSum = 0.0;
	TelemetryReactivePingDiffSampleCount = 0;
	TelemetryReactiveLowUsagePingSum = 0.0;
	TelemetryReactiveLowUsageWindowCount = 0;
	TelemetryReactiveWorseQualityPingSum = 0.0;
	TelemetryReactiveWorseQualityWindowCount = 0;
}
