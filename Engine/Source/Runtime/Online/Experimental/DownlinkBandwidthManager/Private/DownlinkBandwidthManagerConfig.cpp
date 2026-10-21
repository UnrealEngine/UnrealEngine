// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthManagerConfig.h"
#include "DownlinkBandwidthManager.h"
#include "HAL/IConsoleManager.h"


void UDownlinkBandwidthManagerConfig::PostReloadConfig(class FProperty* PropertyThatWasLoaded)
{
	SetConfigurableValues();
}

void UDownlinkBandwidthManagerConfig::SetConfigurableValues()
{
	FDownlinkBandwidthManager* Manager = FDownlinkBandwidthManager::Get();
	if (Manager)
	{
		Manager->SetGameplayBandwidthCapMinimum(MinimumGameplayReservedBandwidthInKbps);
	}
}
