// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Templates/Function.h"

#include "DownlinkBandwidthAllocatorSubsystem.generated.h"

#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogDownlinkBandwidthAllocator, Log, All);

/**
 * UDownlinkBandwidthAllocatorSubsystem
 * TODO: Move logic from DownlinkBandwidthManager.cpp into this Subsystem
 *
 * This subsystem is Created if no child subsystem exists, so we should only have one
 * instantiated class of this type (engine or licensee implementation)
 */
UCLASS(MinimalAPI)
class UDownlinkBandwidthAllocatorSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	//~ End USubsystem interface

protected:


private:

};

#undef UE_API
