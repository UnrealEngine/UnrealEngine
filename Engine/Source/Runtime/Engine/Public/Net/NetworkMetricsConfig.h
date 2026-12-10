// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "NetworkMetricsConfig.generated.h"

struct FNetworkMetricsMutator;

UENUM()
enum class ENetworkMetricEnableMode : uint8
{
	EnableForAllReplication,
	EnableForIrisOnly,
	EnableForNonIrisOnly,
	ServerOnly,
	ClientOnly,
};

namespace UE::Net
{

/** A set of ENetworkMetricEnableMode values, one bit per mode. Callers that add listeners from config rows pass the modes that apply to them. */
enum class ENetworkMetricEnableModeFlags : uint32
{
	None = 0,
	EnableForAllReplication = 1 << static_cast<uint32>(ENetworkMetricEnableMode::EnableForAllReplication),
	EnableForIrisOnly = 1 << static_cast<uint32>(ENetworkMetricEnableMode::EnableForIrisOnly),
	EnableForNonIrisOnly = 1 << static_cast<uint32>(ENetworkMetricEnableMode::EnableForNonIrisOnly),
	ServerOnly = 1 << static_cast<uint32>(ENetworkMetricEnableMode::ServerOnly),
	ClientOnly = 1 << static_cast<uint32>(ENetworkMetricEnableMode::ClientOnly),
};
ENUM_CLASS_FLAGS(ENetworkMetricEnableModeFlags);

/** Returns true if EnabledModes includes Mode. */
inline bool HasNetworkMetricEnableMode(ENetworkMetricEnableModeFlags EnabledModes, ENetworkMetricEnableMode Mode)
{
	return EnumHasAnyFlags(EnabledModes, static_cast<ENetworkMetricEnableModeFlags>(1u << static_cast<uint32>(Mode)));
}

} // namespace UE::Net

USTRUCT()
struct FNetworkMetricConfig
{
	GENERATED_BODY()

public:
	/** The name of the metric to register the listener. Optional if a Mutator is specified. */
	UPROPERTY(meta = (PythonReadWrite))
	FName MetricName;

	/** Mutator to add to the listener. Optional if a MetricName is specified. */
	UPROPERTY(meta = (PythonReadWrite))
	TInstancedStruct<FNetworkMetricsMutator> Mutator;

	/** A sub-class of UNetworkMetricBaseListener. */
	UPROPERTY(meta = (PythonReadWrite))
	TSoftClassPtr<class UNetworkMetricsBaseListener> Class;

	UPROPERTY(meta = (PythonReadWrite))
	ENetworkMetricEnableMode EnableMode = ENetworkMetricEnableMode::EnableForAllReplication;
};

UCLASS(Config=Engine)
class UNetworkMetricsConfig : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY(Config, meta = (PythonReadOnly))
	TArray<FNetworkMetricConfig> Listeners;
};
