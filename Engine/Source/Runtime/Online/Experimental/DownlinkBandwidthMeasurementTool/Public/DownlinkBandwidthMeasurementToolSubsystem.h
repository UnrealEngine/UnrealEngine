// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Subsystems/GameInstanceSubsystem.h"

#include "DownlinkBandwidthMeasurementToolSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHMEASUREMENTTOOL_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthMeasurementTool, Log, All);

/**
 * UDownlinkBandwidthMeasurementToolSubsystem
 * TODO: Move logic from BandwidthMeasurementTool.cpp into this Subsystem
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthMeasurementToolSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem interface
};

#undef UE_API
