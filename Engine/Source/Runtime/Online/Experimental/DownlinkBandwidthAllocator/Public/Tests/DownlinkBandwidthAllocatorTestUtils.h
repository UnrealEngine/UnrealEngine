// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "DownlinkBandwidthManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/IConsoleManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DownlinkBandwidthAllocator::Tests
{
	/** What the allocator reported back to one service through FOnBandwidthUpdate. */
	struct FServiceResponseData
	{
		int32 LastAllocationKbps = 0;
		int32 UpdateCount = 0;
	};

	/**
	 * Builds one allocator subsystem with no world and no map.
	 *
	 * Creates a GameInstance and AllocatorSubsystem with appropriate Outers
	 * Init() is never called, because it would build every other game-instance subsystem.
	 */
	struct FBandwidthAllocatorSubsystemHarness
	{
		explicit FBandwidthAllocatorSubsystemHarness(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			if (GEngine == nullptr)
			{
				Test.AddError(TEXT("No engine available to own the harness game instance."));
				return;
			}

			GameInstance.Reset(NewObject<UGameInstance>(GEngine));
			Subsystem.Reset(NewObject<UDownlinkBandwidthAllocatorSubsystem>(GameInstance.Get()));
		}

		FBandwidthAllocatorSubsystemHarness(const FBandwidthAllocatorSubsystemHarness&) = delete;
		FBandwidthAllocatorSubsystemHarness& operator=(const FBandwidthAllocatorSubsystemHarness&) = delete;

		UDownlinkBandwidthAllocatorSubsystem* GetSubsystem() const { return Subsystem.Get(); }
		UGameInstance* GetGameInstance() const { return GameInstance.Get(); }

	private:
		FAutomationTestBase& Test;

		TStrongObjectPtr<UGameInstance> GameInstance;
		TStrongObjectPtr<UDownlinkBandwidthAllocatorSubsystem> Subsystem;
	};

	/** Console variables the fixture owns for the lifetime of one test. */
	inline constexpr const TCHAR* ManagedConsoleVariableNames[] = {
		TEXT("net.DLBW.Enforcement"),
		TEXT("net.DLBW.RolloutChance"),
		TEXT("net.DLBW.BandwidthProportion"),
		TEXT("net.DLBW.EnableDynamicConfig"),
		TEXT("net.DLBW.PriorityWeightExponent"),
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
		TEXT("net.DLBW.SimulatedVariance") };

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
	};

	/**
	 * Puts the allocator singleton into a known state for one test, and restores it afterwards.
	 *
	 * Construction resets the manager so the test owns the whole budget with no registered
	 * services, then applies the config. Destruction undoes both.
	 */
	struct FBandwidthAllocatorTestFixture
	{
		explicit FBandwidthAllocatorTestFixture(FAutomationTestBase& InTest,
			const FBandwidthAllocatorTestConfig& InConfig = FBandwidthAllocatorTestConfig{})
			: Test(InTest)
			, Config(InConfig)
		{
			FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get();
			if (Manager)
			{
				Manager->ResetInternalState();

				const int32 SurvivingServices = Manager->GetNumRegisteredServices();
				if (SurvivingServices != 0)
				{
					Test.AddError(FString::Printf(TEXT("Allocator still holds %d service(s) after a reset; the test cannot own the budget."), SurvivingServices));
				}
			}
			else
			{
				Test.AddError(FString::Printf(TEXT("Manager pointer returned null during fixture construction.")));
			}

			ApplyConfig();
		}

		~FBandwidthAllocatorTestFixture()
		{
			OwnedServiceIds.Reset();
			ServiceResponses.Reset();

			IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(FixtureConsoleVariableTag, ECVF_SetByTemp);

			FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get();
			if (Manager)
			{
				Manager->ResetInternalState();
				Manager->Tick();
				Manager->ResetTelemetryCounters();
			}
		}

		FBandwidthAllocatorTestFixture(const FBandwidthAllocatorTestFixture&) = delete;
		FBandwidthAllocatorTestFixture& operator=(const FBandwidthAllocatorTestFixture&) = delete;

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
		 * Returns UE_INVALID_BANDWIDTH_SERVICE_HANDLE when the name is already taken.
		 */
		UE::BandwidthManager::FServiceHandleID RegisterService(
			const FString& ServiceName,
			const UE::BandwidthManager::FManagedServiceConfigurableData& ServiceConfig,
			bool bStartActive)
		{
			FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get();
			if (!Manager)
			{
				Test.AddError(FString::Printf(TEXT("Service name '%s' attempted to register with a nullptr manager."), *ServiceName));
				return UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
			}

			UE::BandwidthManager::FManagedServiceConfigurableData ServiceConfigCopy = ServiceConfig;

			// Shared with the callback, so it outlives a fixture the allocator still holds.
			TSharedRef<FServiceResponseData> ResponseData = MakeShared<FServiceResponseData>();

			const UE::BandwidthManager::FServiceHandleID Handle =
				Manager->RegisterMonitoredService(
					ServiceName,
					ServiceConfigCopy,
					bStartActive,
					[ResponseData](int32&& AllocatedKbps)
					{
						ResponseData->LastAllocationKbps = AllocatedKbps;
						ResponseData->UpdateCount++;
					});

			if (Handle == UE_INVALID_BANDWIDTH_SERVICE_HANDLE)
			{
				return Handle;
			}

			// A duplicate name returns the existing handle rather than registering a second service.
			if (OwnedServiceIds.Contains(Handle))
			{
				Test.AddError(FString::Printf(TEXT("Service name '%s' is already registered; pick a name unique to this test."), *ServiceName));
				return UE_INVALID_BANDWIDTH_SERVICE_HANDLE;
			}

			OwnedServiceIds.Add(Handle);
			ServiceResponses.Add(Handle, ResponseData);
			return Handle;
		}

		const FServiceResponseData* GetServiceResponseData(UE::BandwidthManager::FServiceHandleID Handle) const
		{
			const TSharedRef<FServiceResponseData>* Found = ServiceResponses.Find(Handle);
			return Found != nullptr ? &Found->Get() : nullptr;
		}

		/** Current allocation for one service, read from the allocator rather than from the callback. */
		int32 GetServiceAllocationKbps(UE::BandwidthManager::FServiceHandleID Handle) const
		{
			if (FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get())
			{
				for (const FBandwidthServiceSnapshot& Snapshot : Manager->GetServiceSnapshots())
				{
					if (Snapshot.ServiceID == Handle)
					{
						return Snapshot.AllotedBandwidthKbps;
					}
				}
			}

			return INDEX_NONE;
		}

		/** Drives one allocator re-evaluation. */
		void Tick()
		{
			if (FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get())
			{
				Manager->Tick();
			}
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

			// Apply manager-only config params
			if (FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get())
			{
				if (Config.GameplayReserveKbps.IsSet())
				{
					Manager->SetGameplayBandwidthCap(Config.GameplayReserveKbps.GetValue());
				}
				if (Config.GameplayReserveMinimumKbps.IsSet())
				{
					Manager->SetGameplayBandwidthCapMinimum(Config.GameplayReserveMinimumKbps.GetValue());
				}
				if (Config.bInGameplay.IsSet())
				{
					Manager->SetDistributionGameplayState(Config.bInGameplay.GetValue()
						? UE::BandwidthManager::EBandwidthDistributionPriorityState::InGameplay
						: UE::BandwidthManager::EBandwidthDistributionPriorityState::IdleGameplay);
				}

				// Apply everything defined in the DynamicConfig
				Manager->UpdateDefinedConfigFromCVars();
				Manager->SetDynamicConfig(Config.DynamicConfig);
				Manager->UpdateDefinedConfigFromDynamicConfig();
			}
		}

		FAutomationTestBase& Test;
		FBandwidthAllocatorTestConfig Config;

		TArray<UE::BandwidthManager::FServiceHandleID> OwnedServiceIds;
		TMap<UE::BandwidthManager::FServiceHandleID, TSharedRef<FServiceResponseData>> ServiceResponses;
	};
}

#endif // WITH_AUTOMATION_TESTS
