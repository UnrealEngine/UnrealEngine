// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "DownlinkBandwidthAllocatorSubsystem.h"

#include "DownlinkBandwidthAllocatorConfig.generated.h"

#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API

/**
 * Overrides from a config preset for one registered service, matched by service name.
 * Fields that are set replace the values the service registered with, while the preset is selected.
 */
struct FBandwidthAllocatorServiceOverride
{
	FString ServiceName;
	TOptional<int32> BandwidthThrottleLimitInKbps;
	TOptional<int32> GuaranteedBandwidthInKbps;
	TOptional<UE::BandwidthAllocatorInterface::EBandwidthPriority> InGameplayPriority;
	TOptional<UE::BandwidthAllocatorInterface::EBandwidthPriority> IdleGameplayPriority;
};

/**
 * A named set of config overrides defined in the ini, selected with net.DLBW.ConfigPreset.
 * The selected preset applies after the CVars and the DynamicConfig, so its set fields override both.
 * ImportTextItem reads the ini line, matching keys against UE_DLBW_CONFIG_FIELDS, so the field list lives in one place.
 */
USTRUCT()
struct FBandwidthAllocatorConfigPreset
{
	GENERATED_BODY()

	FName Name;

	// When set, replaces the measured or default connection speed, and takes priority over net.DLBW.CapOverrideKbps
	TOptional<int32> CapOverrideKbps;

	// When set, replaces net.DLBW.DisableGameplayReserveBudget. True stops the gameplay reserve from reducing service bandwidth during gameplay.
	TOptional<bool> DisableGameplayReserveBudget;

	// Fields that are set replace the DefinedConfig value, the same as the DynamicConfig
	FBandwidthAllocatorDynamicConfig Overrides;

	// Per-service overrides, read from keys of the form Service.<ServiceName>.<Field>
	TArray<FBandwidthAllocatorServiceOverride> ServiceOverrides;

	// Reads "(Name=X,CapOverrideKbps=1000,BandwidthProportionToUse=0.25)". Keys that are not fields log a Warning.
	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
};

template<>
struct TStructOpsTypeTraits<FBandwidthAllocatorConfigPreset> : public TStructOpsTypeTraitsBase2<FBandwidthAllocatorConfigPreset>
{
	enum
	{
		WithImportTextItem = true,
	};
};

UCLASS(config = Engine, MinimalAPI)
class UDownlinkBandwidthAllocatorConfig : public UObject
{
	GENERATED_BODY()
public:
	UDownlinkBandwidthAllocatorConfig() {};

	UE_API virtual void PostReloadConfig(class FProperty* PropertyThatWasLoaded) override;

	// The per platform configurable amount to act as the smallest amount of bandwidth
	// to use for preserving gameplay traffic bandwidth availability.
	UPROPERTY(Config)
	int32 MinimumGameplayReservedBandwidthInKbps = 500;

	// Named config presets that net.DLBW.ConfigPreset selects from. Field names match FBandwidthAllocatorDynamicConfig, plus CapOverrideKbps and DisableGameplayReserveBudget, and omitted fields stay unset. For example:
	// +ConfigPresets=(Name=Simulate1000KbpsConnection,CapOverrideKbps=1000,BandwidthProportionToUse=1.0,EnableAdditionalGameplayProtection=False)
	// Service.<ServiceName>.<Field> keys override BandwidthThrottleLimitInKbps, GuaranteedBandwidthInKbps, InGameplayPriority or IdleGameplayPriority for one service.
	// Priorities are HighPriority, MediumPriority, LowPriority or WhenAvailable. For example:
	// +ConfigPresets=(Name=SlowHttp,Service.HttpDispatcher.BandwidthThrottleLimitInKbps=500,Service.HttpDispatcher.InGameplayPriority=LowPriority)
	UPROPERTY(Config)
	TArray<FBandwidthAllocatorConfigPreset> ConfigPresets;
};

#undef UE_API
