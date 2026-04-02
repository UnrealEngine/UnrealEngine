// Copyright Epic Games, Inc. All Rights Reserved.

#if PLATFORM_MAC

#include "MetaHumanPhysicalDeviceProvider.h"

bool FMetaHumanPhysicalDeviceProvider::GetLUIDs(FString& OutUEPhysicalDeviceLUID, TArray<FString>& OutAllPhysicalDeviceLUIDs)
{
	return false;
}

int32 FMetaHumanPhysicalDeviceProvider::GetVRAMInMB()
{
	return -1;
}

#endif