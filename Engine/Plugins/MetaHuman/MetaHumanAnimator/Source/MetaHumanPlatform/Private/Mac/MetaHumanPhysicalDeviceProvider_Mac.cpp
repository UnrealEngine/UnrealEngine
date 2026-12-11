// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if PLATFORM_MAC

#include "MetaHumanPhysicalDeviceProvider.h"
#include "MetaHumanPlatformLog.h"
#include "MetaHumanFaceTrackerInterface.h"

#include "IMetalDynamicRHI.h"
#include "Math/UnitConversion.h"
#include "Features/IModularFeatures.h"

#import <Metal/Metal.h>

bool FMetaHumanPhysicalDeviceProvider::GetUEPhysicalDeviceLUID(FString& OutUEPhysicalDeviceLUID)
{
	if (!IsRHIMetal())
	{
		return false;
	}
	IMetalDynamicRHI* DynamicRHI = GetIMetalDynamicRHI();
	id<MTLDevice> MetalDevice = (__bridge id<MTLDevice>)DynamicRHI->RHIGetDevice();
	const uint64 RegistryId = [MetalDevice registryID];

	// Derived from the Metal registryID (Metal has no LUID); depth processing runs on this device (Unreal RDG).
	OutUEPhysicalDeviceLUID = FString::Printf(TEXT("%08x"), static_cast<uint32>(RegistryId & 0x00000000ffffffff));
	return true;
}

bool FMetaHumanPhysicalDeviceProvider::GetLUIDs(FString& OutUEPhysicalDeviceLUID, TArray<FString>& OutAllPhysicalDeviceLUIDs)
{
	GetUEPhysicalDeviceLUID(OutUEPhysicalDeviceLUID);

	const FName& FeatureName = IDepthProcessingMetadataProvider::GetModularFeatureName();
	if (IModularFeatures::Get().IsModularFeatureAvailable(FeatureName))
	{
		IDepthProcessingMetadataProvider& DepthProcessingMetadata = IModularFeatures::Get().GetModularFeature<IDepthProcessingMetadataProvider>(FeatureName);
		return DepthProcessingMetadata.ListPhysicalDeviceLUIDs(OutAllPhysicalDeviceLUIDs);
	}

	return false;
}

int32 FMetaHumanPhysicalDeviceProvider::GetVRAMInMB()
{
	int32 VRAMInMB = -1;

	if (IsRHIMetal())
	{
		IMetalDynamicRHI* DynamicRHI = GetIMetalDynamicRHI();
		id<MTLDevice> MetalDevice = (__bridge id<MTLDevice>)DynamicRHI->RHIGetDevice();
		const uint64 Bytes = [MetalDevice recommendedMaxWorkingSetSize];
		const uint64 MegaBytes = FUnitConversion::Convert(Bytes, EUnit::Bytes, EUnit::Megabytes);
		VRAMInMB = static_cast<int32>(MegaBytes);
	}

	return VRAMInMB;
}

#endif
