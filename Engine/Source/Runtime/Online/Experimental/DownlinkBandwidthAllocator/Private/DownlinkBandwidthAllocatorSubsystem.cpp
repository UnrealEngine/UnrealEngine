// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthAllocatorSubsystem.h"

#include "DownlinkBandwidthManager.h"
#include "Engine/GameInstance.h"
#include "Misc/App.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DownlinkBandwidthAllocatorSubsystem)

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthAllocator);

bool UDownlinkBandwidthAllocatorSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}
	
	return Super::ShouldCreateSubsystem(Outer);
}
