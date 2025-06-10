// Copyright Epic Games, Inc. All Rights Reserved.

#include "Apple/AppleElectraDecodersPlatformResources.h"
#include "Templates/SharedPointer.h"
#include "RHI.h"


bool FElectraDecodersPlatformResourcesApple::GetMetalDevice(void** OutMetalDevice)
{
    *OutMetalDevice = nullptr;
	if (!GDynamicRHI || !OutMetalDevice)
	{
		return false;
	}
	auto RHIType = RHIGetInterfaceType();
	if (RHIType != ERHIInterfaceType::Metal)
	{
		return false;
	}
	*OutMetalDevice = GDynamicRHI->RHIGetNativeDevice();
	return true;
}
