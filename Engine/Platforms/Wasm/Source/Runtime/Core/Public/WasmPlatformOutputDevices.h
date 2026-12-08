// Copyright Epic Games, Inc. All Rights Reserved.



#pragma once
#include "GenericPlatform/GenericPlatformOutputDevices.h"

struct CORE_API FWasmPlatformOutputDevices : FGenericPlatformOutputDevices 
{
	static FOutputDevice*				GetLog();
};

// generic version
typedef FWasmPlatformOutputDevices FPlatformOutputDevices;
