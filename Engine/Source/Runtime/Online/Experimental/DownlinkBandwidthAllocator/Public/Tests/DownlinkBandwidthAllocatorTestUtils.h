// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && UE_USE_DOWNLINK_BANDWIDTH_TOOLS

#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DownlinkBandwidthAllocator::Tests
{
	/** What the allocator reported back to one service through FOnBandwidthUpdateCallback. */
	struct FServiceResponseData
	{
		int32 LastAllocationKbps = 0;
		int32 UpdateCount = 0;
		bool bLastIsEnforcing = false;
	};

	/** Console variables the fixture owns for the lifetime of one test. */
	inline constexpr const TCHAR* ManagedConsoleVariableNames[] = {
		TEXT("net.DLBW.Enforcement"),
		TEXT("net.DLBW.RolloutChance"),
		TEXT("net.DLBW.BandwidthProportion"),
		TEXT("net.DLBW.BandwidthProportionNonGameplay"),
		TEXT("net.DLBW.EnableDynamicConfig"),
		TEXT("net.DLBW.PriorityWeightFactor"),
		TEXT("net.DLBW.EnableAdditionalGameplayProtection"),
		TEXT("net.DLBW.DisableGameplayReserveBudget"),
		TEXT("net.DLBW.DefaultBandwidth"),
		TEXT("net.DLBW.CapOverrideKbps"),
		TEXT("net.DLBW.GameplayProtectionLatencySoftThreshold"),
		TEXT("net.DLBW.GameplayProtectionLatencyHardThreshold"),
		TEXT("net.DLBW.GameplayProtectionLatencyEvaluationShiftMS"),
		TEXT("net.DLBW.GameplayPacketLossSoftThreshold"),
		TEXT("net.DLBW.GameplayPacketLossHardThreshold"),
		TEXT("net.DLBW.GameplayProtectionExponent"),
		TEXT("net.DLBW.QualityScoringDelta"),
		TEXT("net.DLBW.GameplayProtectionRecoveryTime"),
		TEXT("net.DLBW.PrintLog"),
		TEXT("net.DLBW.LogCapChanges"),
		TEXT("net.DLBW.SimulatedPacketLoss"),
		TEXT("net.DLBW.SimulatedPingVarianceAvg"),
		TEXT("net.DLBW.SimulatedBaselinePing"),
		TEXT("net.DLBW.SimulatedVariance"),
		TEXT("net.DLBW.EnableReactiveGameplayProtection"),
		TEXT("net.DLBW.ReactiveGameplayWindowCount"),
		TEXT("net.DLBW.ReactiveGameplayWindowTimeSeconds"),
		TEXT("net.DLBW.ReactiveGameplayNumRatingSegments"),
		TEXT("net.DLBW.ReactiveGameplayLowestRatingSegmentKbps"),
		TEXT("net.DLBW.ReactiveGameplayThresholdRatingExponent"),
		TEXT("net.DLBW.ReactiveGameplayPingDiffMinimumMs"),
		TEXT("net.DLBW.ReactiveGameplayPingDiffProportion"),
		TEXT("net.DLBW.ReactiveGameplayPacketLossThreshold"),
		TEXT("net.DLBW.ConfigPreset") };

	/**
	 * Tags every console variable a fixture writes, so one call pops them all on destruction.
	 * Shared, so only one fixture may be alive at a time.
	 */
	inline const FName FixtureConsoleVariableTag(TEXT("DLBWTestFixture"));

	/**
	 * What one test wants the allocator configured with.
	 * Most properties can be set via the DynamicConfig, remaining CVars are optional properties here
	 * An unset field keeps the shipping default
	 */
	struct FBandwidthAllocatorTestConfig
	{
		FBandwidthAllocatorDynamicConfig DynamicConfig;

		TOptional<int32> CapOverrideKbps;
		TOptional<int32> DefaultBandwidthKbps;
		TOptional<bool> bEnableDynamicConfig;
		TOptional<bool> bDisableGameplayReserveBudget;
		TOptional<int32> GameplayReserveKbps;
		TOptional<int32> GameplayReserveMinimumKbps;
		TOptional<bool> bInGameplay;

		/** Value for net.DLBW.ConfigPreset, naming a ConfigPresets entry in the ini. */
		TOptional<FString> ConfigPresetName;
	};

	/** Reaches the protected and private state of the allocator the current fixture owns, including the Reactive Gameplay Protection state. */
	struct FDownlinkBandwidthAllocatorTestAccessor
	{
		/** The allocator the live FBandwidthAllocatorTestFixture created. Only one fixture may be alive at a time. */
		static UDownlinkBandwidthAllocatorSubsystem& GetAllocator()
		{
			check(FixtureAllocator);
			return *FixtureAllocator;
		}

		static void SetIncomingBandwidthCap(int32 Kbps)
		{
			GetAllocator().SetIncomingBandwidthCap(Kbps);
		}
		static void SetDistributionGameplayState(UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState State)
		{
			GetAllocator().SetDistributionGameplayState(State);
		}


		static void UpdateDefinedConfigFromCVars()
		{
			GetAllocator().UpdateDefinedConfigFromCVars();
		}

		static void UpdateDefinedConfigFromDynamicConfig()
		{
			GetAllocator().UpdateDefinedConfigFromDynamicConfig();
		}

		static const FBandwidthAllocatorDefinedConfig& GetDefinedConfig()
		{
			return GetAllocator().GetDefinedConfig();
		}

		static FBandwidthAllocatorTelemetry GetTelemetrySnapshot()
		{
			return GetAllocator().GetTelemetrySnapshot();
		}

		/** Sets the bandwidth usage the reactive windows average, in Kbps, in place of the usage the services report. */
		static void SetBandwidthUsageKbps(double UsageKbps)
		{
			GetAllocator().CurrentBandwidthUsageKbps = UsageKbps;
		}

		static void CalculateReactiveGameplayBandwidth(float Ping, float PacketLoss, double Time)
		{
			GetAllocator().CalculateReactiveGameplayBandwidth(Ping, PacketLoss, Time);
		}

		static UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection GetProbeDirection()
		{
			return GetAllocator().CurrentWindowProbeStateDirection;
		}

		static int32 GetRatingSegment()
		{
			return GetAllocator().CurrentWindowProbeStateBandwidthRatingSegment;
		}

		static const TArray<int32>& GetRatingThresholds()
		{
			return GetAllocator().BandwidthRatingThresholdKbpsList;
		}

		static double GetReactiveLimitKbps()
		{
			return GetAllocator().ReactiveProtectionBandwidthLimitKbps;
		}

		/** The window completed most recently, or nullptr before the first window completes. */
		static const UE::BandwidthAllocatorInterface::FReactiveBandwidthWindowMeasurement* GetPreviousWindow()
		{
			const UDownlinkBandwidthAllocatorSubsystem& Allocator = GetAllocator();
			return Allocator.ReactiveBandwidthWindowList.IsValidIndex(Allocator.PrevWindowIndex) ? &Allocator.ReactiveBandwidthWindowList[Allocator.PrevWindowIndex] : nullptr;
		}

		static void SetProbeState(int32 Segment, UE::BandwidthAllocatorInterface::EReactiveGameplayProtectionProbeStateDirection Direction)
		{
			UDownlinkBandwidthAllocatorSubsystem& Allocator = GetAllocator();
			Allocator.CurrentWindowProbeStateBandwidthRatingSegment = Segment;
			Allocator.CurrentWindowProbeStateDirection = Direction;
		}

		static void SetActivationForService(UE::BandwidthAllocatorInterface::FServiceHandleID Handle, bool bActive)
		{
			GetAllocator().SetActivationForService(Handle, bActive);
		}

		static void UpdateServiceUtilizationBandwidth(UE::BandwidthAllocatorInterface::FServiceHandleID Handle, int32 UtilizationKbps)
		{
			GetAllocator().UpdateServiceUtilizationBandwidth(Handle, UtilizationKbps);
		}

		static void ChangeServicePriority(UE::BandwidthAllocatorInterface::FServiceHandleID Handle, UE::BandwidthAllocatorInterface::EBandwidthPriority Priority, UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState State)
		{
			GetAllocator().ChangeServicePriority(Handle, Priority, State);
		}

		static int32 GetNumRegisteredServices()
		{
			return GetAllocator().GetNumRegisteredServices();
		}

		/** Stands in for the per-frame sample the game feeds the gameplay protection scoring. */
		static void RecordGameplayBandwidthProtectionScoring(float PacketLossProportion, float BaselinePingMS, float AveragePingVarianceMS)
		{
			UE::BandwidthAllocatorInterface::FGameplayBandwidthProtectionScoring Scoring;
			Scoring.PacketLossProportion = PacketLossProportion;
			Scoring.BaselinePingMS = BaselinePingMS;
			Scoring.AveragePingVarianceMS = AveragePingVarianceMS;

			GetAllocator().RecordGameplayBandwidthProtectionScoring(Scoring);
		}

		static void ResetTelemetryCounters()
		{
			GetAllocator().ResetTelemetryCounters();
		}

		/** Opens or closes the interface the way an activation or deactivation does, without the polling tick or the measurement tool. */
		static void SetInterfaceReady(bool bIsReady)
		{
			GetAllocator().SetInterfaceReady(bIsReady);
		}

		static int32 GetNumPendingSignups()
		{
			UDownlinkBandwidthAllocatorSubsystem& Allocator = GetAllocator();
			UE::TScopeLock Lock(Allocator.Mutex);
			return Allocator.PendingSignups.Num();
		}

		static int32 GetNumPendingServiceCallbacks()
		{
			UDownlinkBandwidthAllocatorSubsystem& Allocator = GetAllocator();
			UE::TScopeLock Lock(Allocator.Mutex);
			return Allocator.PendingServiceCallbacks.Num();
		}

		static UE::BandwidthAllocatorInterface::FServiceHandleID GetServiceHandleByName(const FString& ServiceName)
		{
			return GetAllocator().GetServiceHandleByName(ServiceName);
		}

		static inline UDownlinkBandwidthAllocatorSubsystem* FixtureAllocator = nullptr;
	};

	/**
	 * Creates a standalone allocator for one test, configures it, and restores the console variables afterwards.
	 *
	 * The allocator is never initialized as an engine subsystem, so it registers no modular feature and runs no polling tick.
	 * The live allocator keeps its services and state while the test runs.
	 */
	struct FBandwidthAllocatorTestFixture
	{
		explicit FBandwidthAllocatorTestFixture(FAutomationTestBase& InTest,
			const FBandwidthAllocatorTestConfig& InConfig = FBandwidthAllocatorTestConfig{})
			: Test(InTest)
			, Config(InConfig)
		{
			check(FDownlinkBandwidthAllocatorTestAccessor::FixtureAllocator == nullptr);

			Allocator.Reset(NewObject<UDownlinkBandwidthAllocatorSubsystem>(GetTransientPackage()));
			FDownlinkBandwidthAllocatorTestAccessor::FixtureAllocator = Allocator.Get();

			ApplyConfig();
		}

		~FBandwidthAllocatorTestFixture()
		{
			OwnedServiceIds.Reset();
			ServiceResponses.Reset();

			IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(FixtureConsoleVariableTag, ECVF_SetByTemp);

			FDownlinkBandwidthAllocatorTestAccessor::FixtureAllocator = nullptr;
			Allocator.Reset();
		}

		FBandwidthAllocatorTestFixture(const FBandwidthAllocatorTestFixture&) = delete;
		FBandwidthAllocatorTestFixture& operator=(const FBandwidthAllocatorTestFixture&) = delete;

		UDownlinkBandwidthAllocatorSubsystem* GetAllocator() const { return Allocator.Get(); }

		/**
		 * Overrides one console variable for the lifetime of the fixture.
		 * The write is tagged with FixtureConsoleVariableTag, so the destructor pops it back to the original value
		 */
		void SetCVar(const TCHAR* Name, const FString& Value)
		{
			IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			if (Variable == nullptr)
			{
				Test.AddError(FString::Printf(TEXT("Console variable '%s' does not exist."), Name));
				return;
			}

			Variable->Set(*Value, ECVF_SetByTemp, FixtureConsoleVariableTag);
		}

		/**
		 * Registers a service the fixture owns.
		 * Returns UE::BandwidthAllocatorInterface::InvalidServiceHandle when the name is already taken.
		 */
		UE::BandwidthAllocatorInterface::FServiceHandleID RegisterService(
			const FString& ServiceName,
			const UE::BandwidthAllocatorInterface::FBandwidthServiceConfig& ServiceConfig,
			bool bStartActive)
		{
			// Shared with the callback, so it outlives a fixture the allocator still holds.
			TSharedRef<FServiceResponseData> ResponseData = MakeShared<FServiceResponseData>();

			const UE::BandwidthAllocatorInterface::FServiceHandleID Handle =
				Allocator->RegisterMonitoredService(
					ServiceName,
					ServiceConfig,
					bStartActive,
					MakeResponseCallback(ResponseData));

			if (Handle == UE::BandwidthAllocatorInterface::InvalidServiceHandle)
			{
				return Handle;
			}

			// A duplicate name returns the existing handle rather than registering a second service.
			if (OwnedServiceIds.Contains(Handle))
			{
				Test.AddError(FString::Printf(TEXT("Service name '%s' is already registered; pick a name unique to this test."), *ServiceName));
				return UE::BandwidthAllocatorInterface::InvalidServiceHandle;
			}

			OwnedServiceIds.Add(Handle);
			ServiceResponses.Add(Handle, ResponseData);
			return Handle;
		}

		/** A callback that records every allocation it receives into ResponseData. */
		static UE::BandwidthAllocatorInterface::FOnBandwidthUpdateCallback MakeResponseCallback(const TSharedRef<FServiceResponseData>& ResponseData)
		{
			return [ResponseData](int32&& AllocatedKbps, bool bIsEnforcing)
				{
					ResponseData->LastAllocationKbps = AllocatedKbps;
					ResponseData->bLastIsEnforcing = bIsEnforcing;
					ResponseData->UpdateCount++;
				};
		}

		const FServiceResponseData* GetServiceResponseData(UE::BandwidthAllocatorInterface::FServiceHandleID Handle) const
		{
			const TSharedRef<FServiceResponseData>* Found = ServiceResponses.Find(Handle);
			return Found != nullptr ? &Found->Get() : nullptr;
		}

		/** Current allocation for one service, read from the allocator rather than from the callback. */
		int32 GetServiceAllocationKbps(UE::BandwidthAllocatorInterface::FServiceHandleID Handle) const
		{
			for (const FBandwidthServiceSnapshot& Snapshot : Allocator->GetServiceSnapshots())
			{
				if (Snapshot.ServiceID == Handle)
				{
					return Snapshot.AllotedBandwidthKbps;
				}
			}

			return INDEX_NONE;
		}

		/** Drives one allocator re-evaluation. */
		void Tick()
		{
			Allocator->Tick();
		}

	private:
		void ApplyCVar(const TCHAR* Name, const TOptional<bool>& Value)
		{
			if (Value.IsSet())
			{
				SetCVar(Name, Value.GetValue() ? TEXT("1") : TEXT("0"));
			}
		}

		void ApplyCVar(const TCHAR* Name, const TOptional<int32>& Value)
		{
			if (Value.IsSet())
			{
				SetCVar(Name, FString::FromInt(Value.GetValue()));
			}
		}

		void ApplyConfig()
		{
			// Every managed variable starts from its compiled-in default, discarding any ini value.
			for (const TCHAR* Name : ManagedConsoleVariableNames)
			{
				IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
				if (Variable == nullptr)
				{
					Test.AddError(FString::Printf(TEXT("Console variable '%s' does not exist."), Name));
					continue;
				}

				SetCVar(Name, Variable->GetDefaultValue());
			}

			// Apply CVar-only config params
			ApplyCVar(TEXT("net.DLBW.EnableDynamicConfig"), Config.bEnableDynamicConfig);
			ApplyCVar(TEXT("net.DLBW.DisableGameplayReserveBudget"), Config.bDisableGameplayReserveBudget);
			ApplyCVar(TEXT("net.DLBW.DefaultBandwidth"), Config.DefaultBandwidthKbps);
			ApplyCVar(TEXT("net.DLBW.CapOverrideKbps"), Config.CapOverrideKbps);
			if (Config.ConfigPresetName.IsSet())
			{
				SetCVar(TEXT("net.DLBW.ConfigPreset"), Config.ConfigPresetName.GetValue());
			}

			// Apply allocator-only config params
			if (Config.GameplayReserveKbps.IsSet())
			{
				Allocator->SetGameplayBandwidthCap(Config.GameplayReserveKbps.GetValue());
			}
			if (Config.GameplayReserveMinimumKbps.IsSet())
			{
				Allocator->SetGameplayBandwidthCapMinimum(Config.GameplayReserveMinimumKbps.GetValue());
			}
			if (Config.bInGameplay.IsSet())
			{
				Allocator->SetDistributionGameplayState(Config.bInGameplay.GetValue()
					? UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::InGameplay
					: UE::BandwidthAllocatorInterface::EBandwidthDistributionPriorityState::IdleGameplay);
			}

			// Apply everything defined in the DynamicConfig
			Allocator->UpdateDefinedConfigFromCVars();
			Allocator->SetDynamicConfig(Config.DynamicConfig);
			Allocator->UpdateDefinedConfigFromDynamicConfig();
		}

		FAutomationTestBase& Test;
		FBandwidthAllocatorTestConfig Config;

		TStrongObjectPtr<UDownlinkBandwidthAllocatorSubsystem> Allocator;

		TArray<UE::BandwidthAllocatorInterface::FServiceHandleID> OwnedServiceIds;
		TMap<UE::BandwidthAllocatorInterface::FServiceHandleID, TSharedRef<FServiceResponseData>> ServiceResponses;
	};

	/**
	 * Feeds one reactive window of constant ping and packet loss, then completes it.
	 * Assumes a window length of 1 second. Each window also averages in the sample that completed the window before it.
	 */
	inline void CompleteReactiveWindow(double& Time, float Ping, float PacketLoss)
	{
		for (int32 SampleIndex = 0; SampleIndex < 10; ++SampleIndex)
		{
			Time += 0.05;
			FDownlinkBandwidthAllocatorTestAccessor::CalculateReactiveGameplayBandwidth(Ping, PacketLoss, Time);
		}

		Time += 1.0;
		FDownlinkBandwidthAllocatorTestAccessor::CalculateReactiveGameplayBandwidth(Ping, PacketLoss, Time);
	}

	/** Sets the bandwidth usage the reactive windows average, in Kbps. */
	inline void SetReactiveBandwidthUsageKbps(double UsageKbps)
	{
		FDownlinkBandwidthAllocatorTestAccessor::SetBandwidthUsageKbps(UsageKbps);
	}
}

#endif // WITH_AUTOMATION_TESTS && UE_USE_DOWNLINK_BANDWIDTH_TOOLS
