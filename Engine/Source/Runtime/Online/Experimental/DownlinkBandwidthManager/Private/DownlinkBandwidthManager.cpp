// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthManager.h"
#include "BandwidthDebugDelegates.h"
#include "DownlinkBandwidthManagerConfig.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/UObjectGlobals.h"

#include "BandwidthMeasurementToolFeature.h"

#if CSV_PROFILER_STATS
#include "ProfilingDebugging/CsvProfiler.h"
#endif

#include <random>

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthManager);

#if CSV_PROFILER_STATS
CSV_DEFINE_CATEGORY_MODULE(DOWNLINKBANDWIDTHMANAGER_API, BandwidthAllocator, true);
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

	/// Console Variables to determine Manager behavior
	int32 GDefaultBandwidthToAllocate = 4000; // 4 Mbps as low bandwidth fallback if Measurement Tool is off or Cellular Downloads are disabled
	static FAutoConsoleVariableRef CVarDLBWDefaultBandwidthToAllocate(
		TEXT("net.DLBW.DefaultBandwidth"),
		GDefaultBandwidthToAllocate,
		TEXT("Default value to use for bandwidth cap distribution in Kbps. Set as low bandwidth fallback if no bandwidth measurement was done."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarDLBWPriorityWeightExponent(
		TEXT("net.DLBW.PriorityWeightExponent"),
		3,
		TEXT("Bias weight used as an exponent for bucket distribution."),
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
		TEXT("0 - 1 value used to control the amount of bandwidth the manager will utilize. Applied on both Measured Bandwidth and Overrides."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			bDefinedConfigNeedsUpdating = true;
		}),
		ECVF_Default);

	static int32 GRolloutPercentage = 100;
	static FAutoConsoleVariableRef CVarDLBWRolloutPercentage(
		TEXT("net.DLBW.RolloutChance"),
		GRolloutPercentage,
		TEXT("A value from 0-100 that will be a percentage chance for the user to use values from the Distribution Manager. This is rolled per launch! For more guaranteed testing, enable the individual services for DLBW directly."),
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

	// Command to print logging information
	FAutoConsoleCommand FDLBWShowBandwidthTelemetry(
		TEXT("net.DLBW.PrintTelemetry"),
		TEXT("Prints a snapshot of the manager data for logging purposes."),
		FConsoleCommandDelegate::CreateLambda([]()
			{
				FDownlinkBandwidthManager* DLBWManager = FDownlinkBandwidthManager::Get();
				if (DLBWManager)
				{
					DLBWManager->Log(true);
				}
			}),
		ECVF_Cheat);

	static TSharedPtr<FDownlinkBandwidthManager> ManagerInstance = nullptr;

	static std::atomic<float> EmergencyRolloutChanceValue = -1.0f;
}

/// Non-Member Functions
FString LexToString(UE::BandwidthManager::EBandwidthPriority Value)
{
	switch (Value)
	{
	case UE::BandwidthManager::EBandwidthPriority::HighPriority:
		return TEXT("High Priority");
	case UE::BandwidthManager::EBandwidthPriority::MediumPriority:
		return TEXT("Medium Priority");
	case UE::BandwidthManager::EBandwidthPriority::LowPriority:
		return TEXT("Low Priority");
	default:
		return TEXT("When Available");
	}
}

/// Static Functions
FDownlinkBandwidthManager* FDownlinkBandwidthManager::Get()
{
	return DLBW::ManagerInstance.Get();
}

void FDownlinkBandwidthManager::CreateSingleton()
{
	if (!DLBW::ManagerInstance)
	{
		DLBW::ManagerInstance = MakeShared<FDownlinkBandwidthManager>();
	}
}

void FDownlinkBandwidthManager::DestroySingleton()
{
	// Perform tear-down before freeing
	if (DLBW::ManagerInstance)
	{
		DLBW::ManagerInstance->Shutdown();
	}

	DLBW::ManagerInstance.Reset();
}

bool FDownlinkBandwidthManager::IsEnforcementEnabled() const
{
	return DefinedConfig.EnableEnforceBandwidth;
}

const FBandwidthAllocatorDefinedConfig& FDownlinkBandwidthManager::GetDefinedConfig() const
{
	return DefinedConfig;
}

bool FDownlinkBandwidthManager::HasLocalUserPassedRolloutCheck()
{
	FDownlinkBandwidthManager* DLBWManager = FDownlinkBandwidthManager::Get();
	if (DLBWManager)
	{
		return static_cast<float>(DLBWManager->GetDefinedConfig().RolloutPercentage) >= DLBWManager->RolloutPercentage;
	}

	if (DLBW::EmergencyRolloutChanceValue.load() == -1.0f)
	{
		std::random_device Device;
		std::mt19937 Generator(Device());
		std::uniform_real_distribution<float> Distribution(0.0f, 100.0f);

		// A value in the range [0..100), EG. inclusive of 0, exclusive of 100.
		float Expected = -1.0f;
		float Candidate = Distribution(Generator);
		DLBW::EmergencyRolloutChanceValue.compare_exchange_strong(Expected, Candidate);
	}

	return DLBW::GRolloutPercentage >= DLBW::EmergencyRolloutChanceValue.load();
}

bool FDownlinkBandwidthManager::HasValueEnforcementPassed()
{
	FDownlinkBandwidthManager* DLBWManager = FDownlinkBandwidthManager::Get();
	if (DLBWManager)
	{
		return DLBWManager->IsEnforcementEnabled() && HasLocalUserPassedRolloutCheck();
	}

	return DLBW::GEnforceDistributionAllocation && HasLocalUserPassedRolloutCheck();
}

void BroadcastCVarSubscription()
{
	FDownlinkBandwidthManager* DLBWManager = FDownlinkBandwidthManager::Get();
	if (DLBWManager)
	{
		DLBWManager->CVarSubscriptionDelegate.Broadcast();
	}
}

/// Member Functions
FDownlinkBandwidthManager::FDownlinkBandwidthManager()
{

}

FDownlinkBandwidthManager::~FDownlinkBandwidthManager()
{
	TrackedServices.Empty();
}

FDelegateHandle FDownlinkBandwidthManager::BindToCVarSubscription(TFunction<void()> CallBack)
{
	return CVarSubscriptionDelegate.AddLambda(CallBack);
}

void FDownlinkBandwidthManager::UpdateDefinedConfigFromCVars()
{
	check(IsInGameThread());

	DefinedConfig.EnableEnforceBandwidth = DLBW::GEnforceDistributionAllocation;
	DefinedConfig.BandwidthProportionToUse = DLBW::GBandwidthProportionToUse;
	DefinedConfig.RolloutPercentage = FMath::Clamp(DLBW::GRolloutPercentage, 0, 100);
	DefinedConfig.PriorityWeightExponent = DLBW::CVarDLBWPriorityWeightExponent.GetValueOnAnyThread();
	DefinedConfig.EnableAdditionalGameplayProtection = DLBW::GEnableAdditionalGameplayProtection;
	DefinedConfig.GameplayQualityPaddingLossLower = DLBW::GGameplayQualityPacketLossSoftThreshold;
	DefinedConfig.GameplayQualityPaddingLossUpper = DLBW::GGameplayQualityPacketLossHardThreshold;
	DefinedConfig.GameplayQualityPaddingLatencyLower = DLBW::GGameplayQualityPingVarianceSoftThreshold;
	DefinedConfig.GameplayQualityPaddingLatencyUpper = DLBW::GGameplayQualityPingVarianceHardThreshold;
	DefinedConfig.GameplayQualityPaddingLatencyShiftMS = DLBW::GGameplayQualityPingVarianceEvaluationShiftMS;
	DefinedConfig.GameplayQualityScoringDelta = DLBW::GGameplayQualityScoringDelta;
	DefinedConfig.GameplayProtectionRecoveryTimeInSeconds = DLBW::GGameplayProtectionRecoveryTimeInSeconds;
	DefinedConfig.GameplayQualityPaddingStepExp = DLBW::GGameplayQualityPaddingStepExp;

	//Update bandwidth as proportions may have changed
	{
		UE::TScopeLock Lock(BandwidthChangedMutex);
		bAvailableBandwidthChanged = true;
	}

	BroadcastCVarSubscription();
}

void FDownlinkBandwidthManager::SetDynamicConfig(const FBandwidthAllocatorDynamicConfig& DynamicConfigStruct)
{
	check(IsInGameThread());
	CachedDynamicConfig = DynamicConfigStruct;
}

void FDownlinkBandwidthManager::UpdateDefinedConfigFromDynamicConfig()
{
	check(IsInGameThread());
	if (!DLBW::GEnableDynamicConfig)
	{
		UE_LOGF(LogDownlinkBandwidthManager, Log, "FDownlinkBandwidthManager::UpdateDefinedConfigFromDynamicConfig: Config not updated because GEnableDynamicConfig is false");
		return;
	}

	if (CachedDynamicConfig.EnableEnforceBandwidth.IsSet())
	{
		DefinedConfig.EnableEnforceBandwidth = CachedDynamicConfig.EnableEnforceBandwidth.GetValue();
	}
	if (CachedDynamicConfig.BandwidthProportionToUse.IsSet())
	{
		DefinedConfig.BandwidthProportionToUse = CachedDynamicConfig.BandwidthProportionToUse.GetValue();
	}
	if (CachedDynamicConfig.RolloutPercentage.IsSet())
	{
		DefinedConfig.RolloutPercentage = FMath::Clamp(CachedDynamicConfig.RolloutPercentage.GetValue(), 0, 100);
	}
	if (CachedDynamicConfig.PriorityWeightExponent.IsSet())
	{
		DefinedConfig.PriorityWeightExponent = CachedDynamicConfig.PriorityWeightExponent.GetValue();
	}
	if (CachedDynamicConfig.EnableAdditionalGameplayProtection.IsSet())
	{
		DefinedConfig.EnableAdditionalGameplayProtection = CachedDynamicConfig.EnableAdditionalGameplayProtection.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityPaddingLossLower.IsSet())
	{
		DefinedConfig.GameplayQualityPaddingLossLower = CachedDynamicConfig.GameplayQualityPaddingLossLower.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityPaddingLossUpper.IsSet())
	{
		DefinedConfig.GameplayQualityPaddingLossUpper = CachedDynamicConfig.GameplayQualityPaddingLossUpper.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityPaddingLatencyLower.IsSet())
	{
		DefinedConfig.GameplayQualityPaddingLatencyLower = CachedDynamicConfig.GameplayQualityPaddingLatencyLower.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityPaddingLatencyUpper.IsSet())
	{
		DefinedConfig.GameplayQualityPaddingLatencyUpper = CachedDynamicConfig.GameplayQualityPaddingLatencyUpper.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityPaddingLatencyShiftMS.IsSet())
	{
		DefinedConfig.GameplayQualityPaddingLatencyShiftMS = CachedDynamicConfig.GameplayQualityPaddingLatencyShiftMS.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityScoringDelta.IsSet())
	{
		DefinedConfig.GameplayQualityScoringDelta = CachedDynamicConfig.GameplayQualityScoringDelta.GetValue();
	}
	if (CachedDynamicConfig.GameplayProtectionRecoveryTimeInSeconds.IsSet())
	{
		DefinedConfig.GameplayProtectionRecoveryTimeInSeconds = CachedDynamicConfig.GameplayProtectionRecoveryTimeInSeconds.GetValue();
	}
	if (CachedDynamicConfig.GameplayQualityPaddingStepExp.IsSet())
	{
		DefinedConfig.GameplayQualityPaddingStepExp = CachedDynamicConfig.GameplayQualityPaddingStepExp.GetValue();
	}

	//Update bandwidth as proportions may have changed
	{
		UE::TScopeLock Lock(BandwidthChangedMutex);
		bAvailableBandwidthChanged = true;
	}
	
	BroadcastCVarSubscription();
}

void FDownlinkBandwidthManager::Initialize()
{
	// Get Rollout Data
	if (UClass* ConfigClass = UDownlinkBandwidthManagerConfig::StaticClass())
	{
		if (UDownlinkBandwidthManagerConfig* Config = ConfigClass->GetDefaultObject<UDownlinkBandwidthManagerConfig>())
		{
			Config->SetConfigurableValues();
		}
	}

	UpdateDefinedConfigFromCVars();

	std::random_device Device;
	std::mt19937 Generator(Device());
	std::uniform_real_distribution<float> Distribution(0.0f, 100.0f);

	// A value in the range [0..100), EG. inclusive of 0, exclusive of 100.
	RolloutPercentage = Distribution(Generator);

	// Set an initial value
	SetIncomingBandwidthCap(DLBW::GDefaultBandwidthToAllocate);
	
	// Bind to ModularFeatures to access the BandwidthMeasurementTool
	ModularFeatureRegisteredHandle = IModularFeatures::Get().OnModularFeatureRegistered().AddRaw(
		this, &FDownlinkBandwidthManager::HandleModularFeatureRegistered);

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
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float InDeltaSeconds)->bool
		{
			// let's us evaluate distribution on time cycle needs should anything change
			Tick();
			return true;
		}), DLBW::CVarDLBWDistributionPolling.GetValueOnAnyThread());
}

void FDownlinkBandwidthManager::Shutdown()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	PriorityBucketMapping.Empty();

	if (ModularFeatureRegisteredHandle.IsValid())
	{
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(ModularFeatureRegisteredHandle);
		ModularFeatureRegisteredHandle.Reset();
	}

	OnPreTickDelegate.Clear();
	PriorityStateChangeDelegate.Clear();

	DLBW::CVarDLBWBandwidthOverride->ClearOnChangedCallback();
	DLBW::CVarDLBWDefaultBandwidthToAllocate->ClearOnChangedCallback();
	TickHandle.Reset();
}

void FDownlinkBandwidthManager::ResetInternalState()
{
	{
		UE::TScopeLock Lock(Mutex);

		// Collected first because unregistering redistributes, which rebuilds TrackedServices.
		TArray<UE::BandwidthManager::FServiceHandleID> ServicesToUnregister;
		TrackedServices.GetKeys(ServicesToUnregister);

		for (UE::BandwidthManager::FServiceHandleID ServiceID : ServicesToUnregister)
		{
			UnregisterMonitoredService(ServiceID);
		}

		PriorityBucketMapping.Empty();
		PreviousAllocations.Empty();
		NextServiceId = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;

		CapKbps = 0;
		ReservedGameplayBandwidthKbps = UE::BandwidthManager::DefaultReservedGameplayBandwidthKbps;
		MinReservedGameplayBandwidthKbps = UE::BandwidthManager::DefaultMinReservedGameplayBandwidthKbps;

		GameplayBandwidthQualityPaddingKbps = 0;
		GameplayPaddingReductionStartTime = 0.0f;
		CurrentGameplayNetworkingScore = UE::BandwidthManager::FGameplayBandwidthProtectionScoring{};
		PreviousGameplayPerformanceProportion = 0.0f;
		CurrentGameplayPerformanceProportion = 0.0f;
		CurrentGameplayScoringDelta = 0.0f;

		CurrentGameplayPriorityState = UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay;

		TelemetryDecisionCount = 0;
		TelemetryReallocationCount = 0;
		TelemetryAllocatorErrors = 0;
		TelemetryGameplayScoreSum = 0.0;
		TelemetryGameplayScoreDeltaSum = 0.0;
		TelemetryGameplayPaddingKbpsSum = 0.0;
		TelemetryGameplaySampleCount = 0;
		TelemetryGameplayPaddingActiveCount = 0;
		TelemetryGameplayScoreDeltaSampleCount = 0;

		bCanPriorityBucketBandwidthCapErrorLog = true;

		CachedDynamicConfig = FBandwidthAllocatorDynamicConfig{};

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

IBandwidthMeasurementToolFeature* FDownlinkBandwidthManager::GetMeasurementToolFeature() const
{
	const FName FeatureName = IBandwidthMeasurementToolFeature::GetModuleFeatureName();

	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.GetModularFeatureImplementationCount(FeatureName) == 0)
	{
		return nullptr;
	}

	return static_cast<IBandwidthMeasurementToolFeature*>(ModularFeatures.GetModularFeatureImplementation(FeatureName, 0));
}

void FDownlinkBandwidthManager::HandleModularFeatureRegistered(const FName& Type, IModularFeature* Feature)
{
	if (Type != IBandwidthMeasurementToolFeature::GetModuleFeatureName())
	{
		return;
	}

	static_cast<IBandwidthMeasurementToolFeature*>(Feature)->RegisterForCompletedMeasurement(
		[this](uint64 MeasurementInBps)
		{
			UE::TScopeLock Lock(BandwidthChangedMutex);
			bAvailableBandwidthChanged = true;
			LastBandwidthMeasurementBps = MeasurementInBps;
			LastMeasurementTimeSec = FPlatformTime::Seconds();
		});
}

void FDownlinkBandwidthManager::RecordGameplayBandwidthProtectionScoring(const UE::BandwidthManager::FGameplayBandwidthProtectionScoring& NewGameplayBandwidthScoring)
{
	const float PacketLossSimVariationRange = DLBW::GProtectionSimulationVarianceProportion;
	const float PingVarianceSimVariationRange = DLBW::GSimulateGameplayProtectionPingVarianceAvg * DLBW::GProtectionSimulationVarianceProportion;

	UE::BandwidthManager::FGameplayBandwidthProtectionScoring SimulationScore = NewGameplayBandwidthScoring;
	const float CalculatedPacketLossSimValue = FMath::RandRange(-1.0f * PacketLossSimVariationRange, PacketLossSimVariationRange) + DLBW::GSimulateGameplayProtectionPacketLossProportion;
	SimulationScore.PacketLossProportion = FMath::Clamp(CalculatedPacketLossSimValue, 0.0f, 1.0f);
	const float CalculatedPingVarianceSimValue = FMath::RandRange(-1.0f * PingVarianceSimVariationRange, PingVarianceSimVariationRange) + DLBW::GSimulateGameplayProtectionPingVarianceAvg;
	SimulationScore.AveragePingVarianceMS = FMath::Max(CalculatedPingVarianceSimValue, 0.0f);
	SimulationScore.BaselinePingMS = FMath::Max(DLBW::GSimulateGameplayProtectionBaselinePing, 0.0f);

	const bool bIsSimulatingLatency = DLBW::GSimulateGameplayProtectionPingVarianceAvg > 0.0f && DLBW::GSimulateGameplayProtectionBaselinePing > 0.0f;
	const bool bShouldUseSimulationValue = DLBW::GSimulateGameplayProtectionPacketLossProportion > 0.0f || bIsSimulatingLatency;

	CurrentGameplayNetworkingScore = (bShouldUseSimulationValue) ? SimulationScore : NewGameplayBandwidthScoring;
}

void FDownlinkBandwidthManager::SetIncomingBandwidthCap(int32 InKbps)
{
	UE::TScopeLock Lock(Mutex);

	if (CapKbps != InKbps)
	{
		if (DLBW::GEnableBandwidthChangeLogPrinting)
		{
			UE_LOGF(LogDownlinkBandwidthManager, Log, "Bandwidth Cap has changed from %i Kbps to %i Kbps", CapKbps, InKbps);
		}

		CapKbps = InKbps;

		// a change to the cap value means we need to perform a full re-distribution
		GeneratePriorityBucketMap();
	}
}

bool FDownlinkBandwidthManager::IsUsingGameplayPrioritization()
{
	return CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay;
}

UE::BandwidthManager::FServiceHandleID FDownlinkBandwidthManager::GetServiceHandleByName(const FString& ServiceName)
{
	UE::TScopeLock Lock(Mutex);

	for (TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		if (ServicePair.Value.ServiceName.Compare(ServiceName) == 0)
		{
			return ServicePair.Key;
		}
	}

	return UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
}

void FDownlinkBandwidthManager::UpdateServiceGuaranteedAvailableBandwidth(const UE::BandwidthManager::FServiceHandleID& ServiceID, int32 NewCap)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->ConfigData.GuaranteedBandwidthInKbps != NewCap)
		{
			Service->ConfigData.GuaranteedBandwidthInKbps = NewCap;
			GeneratePriorityBucketMap();
		}
	}
}

void FDownlinkBandwidthManager::UpdateServiceBandwidthThrottleLimit(const UE::BandwidthManager::FServiceHandleID& ServiceID, int32 NewThrottle)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->ConfigData.BandwidthThrottleLimitInKbps != NewThrottle)
		{
			Service->ConfigData.BandwidthThrottleLimitInKbps = NewThrottle;
			GeneratePriorityBucketMap();
		}
	}
}

void FDownlinkBandwidthManager::UpdateServiceUtilizationBandwidth(const UE::BandwidthManager::FServiceHandleID& ServiceID, int32 NewUtilizationAmountKbps)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (NewUtilizationAmountKbps >= 0)
		{
			Service->BandwidthUtilizedByServiceKbps = NewUtilizationAmountKbps;
		}
	}
}

UE::BandwidthManager::FServiceHandleID FDownlinkBandwidthManager::RegisterMonitoredService(
	const FString& ServiceName,
	UE::BandwidthManager::FManagedServiceConfigurableData& ServiceConfigData,
	bool StartActive /* = false*/,
	FOnBandwidthUpdate&& Callback /* = nullptr*/)
{
	UE::TScopeLock Lock(Mutex);

	UE::BandwidthManager::FServiceHandleID CheckForExistingService = GetServiceHandleByName(ServiceName);
	if (CheckForExistingService != UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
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
		GeneratePriorityBucketMap();
	}

	return NextServiceId;
}

void FDownlinkBandwidthManager::UnregisterMonitoredService(UE::BandwidthManager::FServiceHandleID& ServiceID)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	// Only regenerate if we actually remove a service
	if (TrackedServices.Remove(ServiceID) != 0)
	{
		ServiceID = UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
		GeneratePriorityBucketMap();
	}
}

void FDownlinkBandwidthManager::UpdateServiceConfig(const UE::BandwidthManager::FServiceHandleID& ServiceID, const UE::BandwidthManager::FManagedServiceConfigurableData& NewConfigData)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		const UE::BandwidthManager::FManagedServiceConfigurableData& OldConfig = Service->ConfigData;
		const bool bPriorityChanged = OldConfig.InGameplayPriority != NewConfigData.InGameplayPriority
			|| OldConfig.IdleGameplayPriority != NewConfigData.IdleGameplayPriority;
		const bool bBandwidthChanged = OldConfig.GuaranteedBandwidthInKbps != NewConfigData.GuaranteedBandwidthInKbps
			|| OldConfig.BandwidthThrottleLimitInKbps != NewConfigData.BandwidthThrottleLimitInKbps;

		if (!bPriorityChanged && !bBandwidthChanged)
		{
			return;
		}

		UE_LOGF(LogDownlinkBandwidthManager, Log, "Service %ls config updated: InGameplay %u->%u, Idle %u->%u, Guaranteed %i->%i Kbps, Throttle %i->%i Kbps",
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
		GeneratePriorityBucketMap();
	}
}

void FDownlinkBandwidthManager::SortTrackedServicesByPriority()
{
	TrackedServices.ValueSort([&](const FManagedService& ServiceA, const FManagedService& ServiceB)
		{
			uint8 ValueA = (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? ServiceA.ConfigData.IdleGameplayPriority : ServiceA.ConfigData.InGameplayPriority;
			uint8 ValueB = (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? ServiceB.ConfigData.IdleGameplayPriority : ServiceB.ConfigData.InGameplayPriority;
			// Sorts in ascending priority, so lower numerical (higher listed) services can be allotted to first
			return ValueA < ValueB;
		});
}

void FDownlinkBandwidthManager::UpdateServiceAllocationCallback(const UE::BandwidthManager::FServiceHandleID& ServiceID, FOnBandwidthUpdate&& AllocationCallback)
{
	UE::TScopeLock Lock(Mutex);

	if (!TrackedServices.Contains(ServiceID) || ServiceID <= UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	TrackedServices[ServiceID].OnBandwidthUpdate = MoveTemp(AllocationCallback);

	if (TrackedServices[ServiceID].bActiveConnection && TrackedServices[ServiceID].AllotedBandwidthKbps > 0)
	{
		TrackedServices[ServiceID].OnBandwidthUpdate(MoveTemp(TrackedServices[ServiceID].AllotedBandwidthKbps));
	}
}

void FDownlinkBandwidthManager::UnbindToCVarSubscription(FDelegateHandle& Handle)
{ 
	if (Handle.IsValid())
	{
		CVarSubscriptionDelegate.Remove(Handle);
		Handle.Reset();
	}
}

void FDownlinkBandwidthManager::SetActivationForService(const UE::BandwidthManager::FServiceHandleID& ServiceID, bool ActiveState)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		if (Service->bActiveConnection != ActiveState)
		{
			Service->bActiveConnection = ActiveState;
			GeneratePriorityBucketMap();
		}
	}
}

void FDownlinkBandwidthManager::ChangeServicePriority(const UE::BandwidthManager::FServiceHandleID& ServiceID, UE::BandwidthManager::EBandwidthPriority NewPriority, UE::BandwidthManager::EBandwidthDistributionPriorityState PriorityState)
{
	UE::TScopeLock Lock(Mutex);

	if (ServiceID == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
	{
		return;
	}

	if (FManagedService* Service = TrackedServices.Find(ServiceID))
	{
		bool DidPriorityChange = false;
		switch (PriorityState) 
		{
		case UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay:
			DidPriorityChange = Service->ConfigData.IdleGameplayPriority != NewPriority;
			Service->ConfigData.IdleGameplayPriority = NewPriority;
			break;
		case UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay:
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
			GeneratePriorityBucketMap();
		}
	}
}

float FDownlinkBandwidthManager::GetGameplayProtectionScoringDifference() const
{
	return FMath::Abs(PreviousGameplayPerformanceProportion - CurrentGameplayPerformanceProportion);
}

float FDownlinkBandwidthManager::ScorePacketLossAccordingToThresholds() const
{
	const TRange<float> PercentageRange{ 0.0f, 1.0f };
	const TRange<float> ThresholdRange{ DefinedConfig.GameplayQualityPaddingLossLower, DefinedConfig.GameplayQualityPaddingLossUpper };

	return FMath::GetMappedRangeValueClamped<float>(ThresholdRange, PercentageRange, CurrentGameplayNetworkingScore.PacketLossProportion);
}

float FDownlinkBandwidthManager::ScoreLatencyAccordingToThresholds() const
{
	const float AdjustedBaselineMS = (CurrentGameplayNetworkingScore.BaselinePingMS + FMath::Max(DefinedConfig.GameplayQualityPaddingLatencyShiftMS, 1.0f));
	const float LowestBaselineInMS = AdjustedBaselineMS + (AdjustedBaselineMS * DefinedConfig.GameplayQualityPaddingLatencyLower);
	const float UpperBaselineInMS = AdjustedBaselineMS + (AdjustedBaselineMS * DefinedConfig.GameplayQualityPaddingLatencyUpper);
	const TRange<float> ThresholdRange{ LowestBaselineInMS, UpperBaselineInMS };
	const TRange<float> PercentageRange{ 0.0f, 1.0f };

	return FMath::GetMappedRangeValueClamped<float>(ThresholdRange, PercentageRange, CurrentGameplayNetworkingScore.AveragePingVarianceMS);
}

float FDownlinkBandwidthManager::CalculateGameplayDegradationScore() const
{
	const float PacketLossScore = ScorePacketLossAccordingToThresholds();
	const float LatencyScore = ScoreLatencyAccordingToThresholds();

	return FMath::Max(LatencyScore, PacketLossScore);
}

void FDownlinkBandwidthManager::EvaluateGameplayNetworkingPerformance()
{
	int32 AvailableBandwidthKbps = FMath::Abs(CapKbps);
	int32 ReservedGameplayBandwidthInKbpsToUse = (!DLBW::GDisableGameplayReserveBudget) ? ReservedGameplayBandwidthKbps : 0;

	if (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay && DefinedConfig.EnableAdditionalGameplayProtection)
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
				GameplayBandwidthQualityPaddingKbps = NetDriverReducedAvailableBandwidth - FMath::InterpEaseOut<int32>(NetDriverReducedAvailableBandwidth, 0, CurrentGameplayPerformanceProportion, ClampedPaddingExponent);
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
					FMath::InterpEaseOut<int32>(GameplayBandwidthQualityPaddingKbps, 0, AlphaBlendFromRampTime, ClampedPaddingExponent);
			}

			GameplayBandwidthQualityPaddingKbps = FMath::Clamp(GameplayBandwidthQualityPaddingKbps, 0.0f, static_cast<float>(NetDriverReducedAvailableBandwidth));

			PreviousGameplayPerformanceProportion = CurrentGameplayPerformanceProportion;
		}
	}
	else
	{
		// CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay
		// or DLBW::GEnableAdditionalGameplayProtection == false
		GameplayBandwidthQualityPaddingKbps = 0;
		PreviousGameplayPerformanceProportion = 0;
		CurrentGameplayPerformanceProportion = 0;
		CurrentGameplayScoringDelta = 0.0f;
	}
}

void FDownlinkBandwidthManager::AccumulateGameplayProtectionTelemetry()
{
	UE::TScopeLock Lock(Mutex);

	if (CurrentGameplayPriorityState != UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay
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

int32 FDownlinkBandwidthManager::GetCurrentMaxAvailableBandwidthInBytes()
{
	EvaluateGameplayNetworkingPerformance();

	int32 AvailableBandwidthKbps = FMath::Abs(CapKbps);
	int32 ReservedGameplayBandwidthInKbpsToUse = (!DLBW::GDisableGameplayReserveBudget) ? ReservedGameplayBandwidthKbps : 0;

	int32 ReductionToUse = 0;
	if (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay)
	{
		const int32 CalculatedReductionBandwidth = ReservedGameplayBandwidthInKbpsToUse + GameplayBandwidthQualityPaddingKbps;
		ReductionToUse = (CalculatedReductionBandwidth <= 0) ? MinReservedGameplayBandwidthKbps : CalculatedReductionBandwidth;
	}

	AvailableBandwidthKbps = CapKbps - ReductionToUse;

	// Overflow and negative value protection for byte conversion
	constexpr int32 IntMax = TNumericLimits<int32>::Max(); 
	const int32 AbsoluteMinimumToReturn = UE::BandwidthManager::MinimumEnforcementBandwidthKbps * UE::BandwidthManager::KilobitsToBytesConversionValue;
	const int32 ReturnVal = (AvailableBandwidthKbps > IntMax / UE::BandwidthManager::KilobitsToBytesConversionValue) ? IntMax : AvailableBandwidthKbps * UE::BandwidthManager::KilobitsToBytesConversionValue;
	return FMath::Clamp(ReturnVal, AbsoluteMinimumToReturn, IntMax);
}

void FDownlinkBandwidthManager::SetDistributionGameplayState(UE::BandwidthManager::EBandwidthDistributionPriorityState State)
{
	UE::TScopeLock Lock(Mutex);

	if (CurrentGameplayPriorityState != State)
	{
		CurrentGameplayPriorityState = State;
		SortTrackedServicesByPriority();
		GeneratePriorityBucketMap();

		PriorityStateChangeDelegate.Broadcast(CurrentGameplayPriorityState);
	}
}

FDelegateHandle FDownlinkBandwidthManager::RegisterPriorityStateChangeCallback(UE::BandwidthManager::FOnPriorityStateChange&& Callback)
{
	if (!Callback.IsSet())
	{
		return FDelegateHandle();
	}

	UE::TScopeLock Lock(Mutex);

	// Invoke the callback with the current state. Since Mutex is locked we know that any calls to ::SetDistributionGameplayState on other threads
	// will be blocked until the registration is complete so the callback will not get out of sync with the state.
	Callback(CurrentGameplayPriorityState);

	FDelegateHandle Handle = PriorityStateChangeDelegate.AddLambda([Callback = MoveTemp(Callback)](UE::BandwidthManager::EBandwidthDistributionPriorityState PriorityState) mutable
	{
		Callback(PriorityState);
	});

	return Handle;
}

void FDownlinkBandwidthManager::UnregisterPriorityStateChangeCallback(FDelegateHandle Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}

	UE::TScopeLock Lock(Mutex);
	PriorityStateChangeDelegate.Remove(Handle);
}

FDelegateHandle FDownlinkBandwidthManager::BindToPreTick(TFunction<void()> Callback)
{
	if (!Callback.IsSet())
	{
		return FDelegateHandle();
	}

	return OnPreTickDelegate.AddLambda([PreTickCallback = MoveTemp(Callback)]() mutable
		{
			PreTickCallback();
		});
}

void FDownlinkBandwidthManager::UnbindFromPreTick(FDelegateHandle Handle)
{
	if (OnPreTickDelegate.IsBound())
	{
		OnPreTickDelegate.Remove(Handle);
	}
}

void FDownlinkBandwidthManager::Tick()
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_DownlinkBandwidthManager_Tick);

	if (OnPreTickDelegate.IsBound())
	{
		OnPreTickDelegate.Broadcast();
	}

	//If CVars have changed, then we need to update the config
	bool ExpectedValue = true;
	if (std::atomic_compare_exchange_strong(&DLBW::bDefinedConfigNeedsUpdating, &ExpectedValue, false))
	{
		UE_LOGF(LogDownlinkBandwidthManager, Log, "FDownlinkBandwidthManager::DefinedConfigNeedsUpdating");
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
		if (bAvailableBandwidthChanged)
		{
			// Apply bandwidth overrides in priority order if set:
			// GBandwidthOverrideAmountKbps > LastBandwidthMeasurementBps > GDefaultBandwidthToAllocate
			int32 AvailableBandwidthKbps = DLBW::GDefaultBandwidthToAllocate;
			if (DLBW::GBandwidthOverrideAmountKbps > 0)
			{
				AvailableBandwidthKbps = DLBW::GBandwidthOverrideAmountKbps;
			}
			else if (LastBandwidthMeasurementBps > 0)
			{
				AvailableBandwidthKbps = static_cast<int32>(LastBandwidthMeasurementBps / UE::BandwidthManager::KilobitsToBytesConversionValue);
			}

			// Always apply Percentage scaling to total bandwidth use, so we're simulating the size of client bandwidth correctly
			const float ScaledAvailableBandwidthKbps = static_cast<float>(AvailableBandwidthKbps) * FMath::Clamp(DefinedConfig.BandwidthProportionToUse, 0.0f, 1.0f);
			AvailableBandwidthKbps = static_cast<int32>(ScaledAvailableBandwidthKbps);
			SetIncomingBandwidthCap(AvailableBandwidthKbps);
			bAvailableBandwidthChanged = false;
		}
	}

	// Called as a background poll to see if redistribution is needed
	GeneratePriorityBucketMap();

	// One sample per poll interval, whatever number of times GeneratePriorityBucketMap ran this tick
	AccumulateGameplayProtectionTelemetry();

#if CSV_PROFILER_STATS
	UpdateCsvStats();
#endif

	Log(DLBW::GEnableLogPrinting);
}

#if CSV_PROFILER_STATS
void FDownlinkBandwidthManager::UpdateCsvStats()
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

void FDownlinkBandwidthManager::UpdateCsvMetadata()
{
	CSV_METADATA(TEXT("DLBWCapOverrideKbps"), *FString::FromInt(DLBW::GBandwidthOverrideAmountKbps));
	CSV_METADATA(TEXT("DLBWEnforcementEnabled"), IsEnforcementEnabled() ? TEXT("1") : TEXT("0"));
	CSV_METADATA(TEXT("DLBWBandwidthProportion"), *FString::Printf(TEXT("%.3f"), DefinedConfig.BandwidthProportionToUse));
	bCSVMetadataSet = true;
}
#endif

void FDownlinkBandwidthManager::GeneratePriorityBucketMap()
{
	UE::TScopeLock Lock(Mutex);

	int32 BandwidthBudgetBytes = GetCurrentMaxAvailableBandwidthInBytes();
	const int32 TotalBandwidthBudgetBytes = BandwidthBudgetBytes;
	if (BandwidthBudgetBytes <= 0 && GameplayBandwidthQualityPaddingKbps <= 0)
	{
		if (bCanPriorityBucketBandwidthCapErrorLog)
		{
			TrackAllocationErrors();
			bCanPriorityBucketBandwidthCapErrorLog = false;
			UE_LOGF(LogDownlinkBandwidthManager, Warning, "%ls - BandwidthBudgetPerFrame was set to less than 0. Value: %i, CapKbps: %i",
				UE_SOURCE_LOCATION, BandwidthBudgetBytes, CapKbps);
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
	for (TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		const FManagedService& ServiceRef = ServicePair.Value;
		if (!ServiceRef.bActiveConnection)
		{
			//if not active, then don't distribute bandwidth for it
			continue;
		}

		UE::BandwidthManager::FPriorityBucket& PriorityBucket = PriorityBucketMapping.FindOrAdd(GetPriorityValueForService(ServiceRef));
		PriorityBucket.NumberOfServicesAtPriority++;
	}
	
	// we do not need an exponent larger than 255, so this lets us make sure that value is not too large and within the limits of the formula
	const int32 InitialBandwidthToBudget = BandwidthBudgetBytes;
	float WeightBiasExponent = FMath::Max(1.0f, DefinedConfig.PriorityWeightExponent);
	const int32 BucketCount = PriorityBucketMapping.Num();
	int32 BucketNumber = 0;
	double OverallReduction = 0.0;
	for (TPair<UE::BandwidthManager::EBandwidthPriority, UE::BandwidthManager::FPriorityBucket>& PriorityPair : PriorityBucketMapping)
	{
		UE::BandwidthManager::FPriorityBucket& BucketRef = PriorityPair.Value;
		// This method of distribution allows the highest priority bucket to take the 
		// highest percentage based on a weighted exponent value, then trickle down the
		// remainder while still considering the weight.
		// Example:
		// PriorityList = [High, Medium, Low], WeightBiasExponent = 3
		// This would yield a starting WeightedPercentage = 0.702
		// The next Cycle would be interpolate from 0 - 0.702 and then WeightedPercentage = 0.209
		// The Overall Reduction becomes 0.911, meaning the final bucket gets 1-0.911 or 0.089
		// In Percentages of the total bandwidth that is 70.2, 20.9, and 8.9%
		// This is the total bandwidth each bucket is allowed and that bucket then needs to
		// subdivide its allowance across it's own services

		if (++BucketNumber == BucketCount)
		{
			// Last Item, we want to give out what's left to maximize bandwidth usage
			BucketRef.BandwidthAllocationForPriorityBytes = BandwidthBudgetBytes;
		}
		else
		{
			double WeightedPercentage = FMath::InterpEaseOut<double>(0.0, 1.0 - OverallReduction, 1.0f / (float)BucketCount, WeightBiasExponent);
			OverallReduction += WeightedPercentage;

			// This is why we are tracking the remainder by bandwidth and not used percentage
			int32 WeightedBandwidth = static_cast<int32>(static_cast<double>(InitialBandwidthToBudget) * WeightedPercentage);
			BandwidthBudgetBytes -= FMath::Min<int32>(WeightedBandwidth, BandwidthBudgetBytes);
			// ^^^ Prevents any potential negative roll over
			BucketRef.BandwidthAllocationForPriorityBytes = WeightedBandwidth;

		}
	}

	// Now that the buckets have been created/changed, we need to distribute bandwidth to services
	DistributeBandwidth(TotalBandwidthBudgetBytes);
}

void FDownlinkBandwidthManager::DistributeBandwidth(int32 CurrentBandwidthBudgetInBytes)
{
	UE::TScopeLock Lock(Mutex);

	TelemetryDecisionCount++;

	if (CurrentBandwidthBudgetInBytes <= 0 && GameplayBandwidthQualityPaddingKbps <= 0)
	{
		UE_LOGF(LogDownlinkBandwidthManager, Warning, "%ls - BandwidthBudgetPerFrame was set to less than 0. Value: %i, CapKbps: %i", 
			UE_SOURCE_LOCATION, CurrentBandwidthBudgetInBytes, CapKbps);
		return;
	}

	// Distributes Allocations based on bucket allowance
	for (TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		FManagedService& ServiceRef = ServicePair.Value;
		if (!ServiceRef.bActiveConnection)
		{
			//if not active, then don't distribute bandwidth for it
			if (ServiceRef.OnBandwidthUpdate.IsSet() && ServiceRef.AllotedBandwidthKbps != UE::BandwidthManager::MinimumEnforcementBandwidthKbps)
			{
				ServiceRef.AllotedBandwidthKbps = UE::BandwidthManager::MinimumEnforcementBandwidthKbps;
				ServiceRef.OnBandwidthUpdate(MoveTemp(ServiceRef.AllotedBandwidthKbps));
			}
			continue;
		}

		const int32 PrevAllottedBandwidthKbps = ServiceRef.AllotedBandwidthKbps;

		if (UE::BandwidthManager::FPriorityBucket* PriorityBucket = PriorityBucketMapping.Find(GetPriorityValueForService(ServiceRef)))
		{
			// Gives us the highest available bandwidth this priority can have based on total service needs
			int32 CurrentServiceAbsoluteBandwidth = PriorityBucket->BandwidthAllocationForPriorityBytes / PriorityBucket->NumberOfServicesAtPriority;

			// If reducing BandwidthBudgetBytes by CurrentServiceAbsoluteBandwidth would yield less than 0 (rollover) then use the smallest
			int32 BandwidthToUse = FMath::Min(CurrentBandwidthBudgetInBytes,CurrentServiceAbsoluteBandwidth) / UE::BandwidthManager::KilobitsToBytesConversionValue; //bytes to Kb

			if (ServiceRef.ConfigData.GuaranteedBandwidthInKbps > 0 && ServiceRef.ConfigData.GuaranteedBandwidthInKbps >= BandwidthToUse)
			{
				const bool IsOverrideAvailable = CurrentBandwidthBudgetInBytes >= (ServiceRef.ConfigData.GuaranteedBandwidthInKbps * UE::BandwidthManager::KilobitsToBytesConversionValue);

				if (IsOverrideAvailable)
				{
					UE_LOGF(LogDownlinkBandwidthManager, Log, "Override for bandwidth applied for service %ls: \nCalculated Bandwidth: %d  Override Bandwidth: %d",
						*ServiceRef.ServiceName, BandwidthToUse, ServiceRef.ConfigData.GuaranteedBandwidthInKbps);
					BandwidthToUse = ServiceRef.ConfigData.GuaranteedBandwidthInKbps;
				}
				else
				{
					// not enough bandwidth for override
					UE_LOGF(LogDownlinkBandwidthManager, Warning, "Service %ls did not have enough available override to apply! \nAvailable: %d Override: %d Applied: %d",
						*ServiceRef.ServiceName, CurrentBandwidthBudgetInBytes, ServiceRef.ConfigData.GuaranteedBandwidthInKbps, BandwidthToUse);
				}
			}

			if (ServiceRef.ConfigData.BandwidthThrottleLimitInKbps > 0)
			{
				// Prevents any accidental zero-ing of bandwidth allocations
				ServiceRef.AllotedBandwidthKbps = FMath::Min(BandwidthToUse, ServiceRef.ConfigData.BandwidthThrottleLimitInKbps);
			}
			else
			{
				ServiceRef.AllotedBandwidthKbps = BandwidthToUse;
			}

			// At current we don't want to break services with a 0 value, so we will assign a near-zero value 
			if (ServiceRef.AllotedBandwidthKbps == 0)
			{
				ServiceRef.AllotedBandwidthKbps = UE::BandwidthManager::MinimumEnforcementBandwidthKbps;
			}

			// reduce total amount by amount distributed
			CurrentBandwidthBudgetInBytes -= ServiceRef.AllotedBandwidthKbps * UE::BandwidthManager::KilobitsToBytesConversionValue;

			if (HasValueEnforcementPassed() && ServiceRef.OnBandwidthUpdate.IsSet() && ServiceRef.AllotedBandwidthKbps != PrevAllottedBandwidthKbps)
			{
				ServiceRef.OnBandwidthUpdate(MoveTemp(ServiceRef.AllotedBandwidthKbps));
			}
		}
	}

	// Track reallocations: check if any service allocation changed from previous
	for (const TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		const int32* PreviousAllocation = PreviousAllocations.Find(ServicePair.Key);
		if (PreviousAllocation && *PreviousAllocation != ServicePair.Value.AllotedBandwidthKbps)
		{
			TelemetryReallocationCount++;
			break;
		}
	}

	// Store current allocations for next comparison
	PreviousAllocations.Reset();
	for (const TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		PreviousAllocations.Add(ServicePair.Key, ServicePair.Value.AllotedBandwidthKbps);
	}
}

UE::BandwidthManager::EBandwidthPriority FDownlinkBandwidthManager::GetPriorityValueForService(const FManagedService& MonitoredService) const
{
	return (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? MonitoredService.ConfigData.IdleGameplayPriority : MonitoredService.ConfigData.InGameplayPriority;
}

void FDownlinkBandwidthManager::Log(bool bPrint)
{
	constexpr const FStringView CategoryName = TEXT("Downlink Bandwidth Manager");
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
	
	FString PrintMsg = TEXT("FDownlinkBandwidthManager Internal Data:");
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
		(CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay) ? TEXT("Outside Normal Gameplay") : TEXT("In Active Gameplay"));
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

	if (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay)
	{
		PrintMsg = TEXT("FDownlinkBandwidthManager Gameplay Protection Values:");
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

	PrintMsg = TEXT("FDownlinkBandwidthManager Prioritization:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	PrintMsg = FString::Printf(TEXT("Priority Weight Exponent: %i"), static_cast<int32>(DefinedConfig.PriorityWeightExponent));
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	for (TPair<UE::BandwidthManager::EBandwidthPriority, UE::BandwidthManager::FPriorityBucket>& BucketData : PriorityBucketMapping)
	{
		PrintMsg = FString::Printf(TEXT("Bucket Priority Value: %ls"), *LexToString(BucketData.Key));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Bucket Service Count: %u"), static_cast<uint32>(BucketData.Value.NumberOfServicesAtPriority));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Bandwidth Bytes for this Bucket: %i"), static_cast<int32>(BucketData.Value.BandwidthAllocationForPriorityBytes));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	PrintMsg = TEXT("FDownlinkBandwidthManager Tracked Services:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	for (const TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServiceData : TrackedServices)
	{
		PrintMsg = FString::Printf(TEXT("Tracked Service ID: %i, Name: %ls"), static_cast<int>(ServiceData.Key), *ServiceData.Value.ServiceName);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Gameplay Priority Value: %ls"), *LexToString(ServiceData.Value.ConfigData.InGameplayPriority));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Idle Priority Value: %ls"), *LexToString(ServiceData.Value.ConfigData.IdleGameplayPriority));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Is Service Currently Active: %ls"), (ServiceData.Value.bActiveConnection) ? TEXT("True") : TEXT("False"));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = TEXT("Service Bandwidth Throttle Limit: Null");
		if (ServiceData.Value.ConfigData.BandwidthThrottleLimitInKbps > 0)
		{
			PrintMsg = FString::Printf(TEXT("Service Bandwidth Throttle Limit in Kbps: %i"), static_cast<int>(ServiceData.Value.ConfigData.BandwidthThrottleLimitInKbps));
		}
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = TEXT("Service Guaranteed Available Bandwidth: Null");
		if (ServiceData.Value.ConfigData.GuaranteedBandwidthInKbps > 0)
		{
			PrintMsg = FString::Printf(TEXT("Service Guaranteed Available Bandwidth in Kbps: %i"), static_cast<int>(ServiceData.Value.ConfigData.GuaranteedBandwidthInKbps));
		}
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Allotted Bandwidth in Kbps: %i"), static_cast<int>(ServiceData.Value.AllotedBandwidthKbps));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);

		PrintMsg = FString::Printf(TEXT("Service Bound Callback: %ls"), (ServiceData.Value.OnBandwidthUpdate.IsSet()) ? TEXT("Set") : TEXT("Unset"));
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	if (bPrint)
	{
		UE_LOGF(LogDownlinkBandwidthManager, Log, "FDownlinkBandwidthManager Logging Breakdown:");

		for (const FString& Text : LogText)
		{
			UE_LOGF(LogDownlinkBandwidthManager, Log, "%ls", *Text);
		}

		UE_LOGF(LogDownlinkBandwidthManager, Log, "FDownlinkBandwidthManager Logging Complete.");
	}
}

int32 FDownlinkBandwidthManager::GetNumRegisteredServices() const
{
	UE::TScopeLock Lock(Mutex);
	return TrackedServices.Num();
}

FBandwidthAllocatorTelemetry FDownlinkBandwidthManager::GetTelemetrySnapshot() const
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
		Telemetry.bInGameplay = (CurrentGameplayPriorityState == UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay);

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

	IBandwidthMeasurementToolFeature* MeasurementTool = GetMeasurementToolFeature();
	if (LastMeasurementTimeSec > 0.0 && MeasurementTool)
	{
		const FBandwidthSnapshotData& MeasurementData = MeasurementTool->GetTelemetryData();

		Telemetry.bMeasurementSuccess = (MeasurementData.RecentMeasurementInBps > 0);
		Telemetry.MeasurementResult = Telemetry.bMeasurementSuccess ? TEXT("Success") : TEXT("Failed");
		Telemetry.MeasuredBandwidthKbps = static_cast<int32>(MeasurementData.RecentMeasurementInBps / UE::BandwidthManager::KilobitsToBytesConversionValue);
		Telemetry.MeasurementDurationSec = static_cast<float>(MeasurementData.RecentMeasurementTime);
		Telemetry.MeasurementRequestCount = static_cast<int32>(MeasurementData.FinishRequestCount);
		Telemetry.MeasurementCompletedCount = static_cast<int32>(MeasurementData.CompleteRequestCount);
		Telemetry.MeasurementHistoryCount = static_cast<int32>(MeasurementData.RecentMeasurementCount);
		Telemetry.MeasurementAverageKbps = static_cast<int32>(MeasurementData.RecentAverageInBps / UE::BandwidthManager::KilobitsToBytesConversionValue);

		if (const TOptional<IBandwidthMeasurementToolFeature::FMeasurementQualityStats> QualityStats = MeasurementTool->ComputeMeasurementQuality())
		{
			Telemetry.MeasurementVariancePercent = QualityStats->VariancePercent;
			Telemetry.MeasurementMinKbps = static_cast<int32>(QualityStats->MinBps / UE::BandwidthManager::KilobitsToBytesConversionValue);
			Telemetry.MeasurementMaxKbps = static_cast<int32>(QualityStats->MaxBps / UE::BandwidthManager::KilobitsToBytesConversionValue);
		}
	}

	return Telemetry;
}

double FDownlinkBandwidthManager::GetLastMeasurementTimeSec() const
{
	return LastMeasurementTimeSec;
}

bool FDownlinkBandwidthManager::IsMeasurementInProgress() const
{
	if (IBandwidthMeasurementToolFeature* MeasurementTool = GetMeasurementToolFeature())
	{
		return MeasurementTool->IsBandwidthBeingMeasured();
	}
	return false;
}

void FDownlinkBandwidthManager::RequestMeasurement()
{
	if (IBandwidthMeasurementToolFeature* MeasurementTool = GetMeasurementToolFeature())
	{
		MeasurementTool->BeginMeasurement();
	}
	else
	{
		UE_LOGF(LogDownlinkBandwidthManager, Verbose, "RequestMeasurement ignored, no bandwidth measurement tool is registered.");
	}
}

TArray<FBandwidthServiceSnapshot> FDownlinkBandwidthManager::GetServiceSnapshots() const
{
	UE::TScopeLock Lock(Mutex);

	TArray<FBandwidthServiceSnapshot> Snapshots;
	Snapshots.Reserve(TrackedServices.Num());

	for (const TPair<UE::BandwidthManager::FServiceHandleID, FManagedService>& ServicePair : TrackedServices)
	{
		FBandwidthServiceSnapshot& Snapshot = Snapshots.AddDefaulted_GetRef();
		Snapshot.ServiceID = ServicePair.Key;
		Snapshot.ServiceName = ServicePair.Value.ServiceName;
		Snapshot.AllotedBandwidthKbps = ServicePair.Value.AllotedBandwidthKbps;
		Snapshot.BandwidthUtilizationKbps = ServicePair.Value.BandwidthUtilizedByServiceKbps;
	}

	return Snapshots;
}

void FDownlinkBandwidthManager::ResetTelemetryCounters()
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
}


