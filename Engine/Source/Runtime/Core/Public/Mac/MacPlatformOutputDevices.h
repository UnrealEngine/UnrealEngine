// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================================
	MacPlatformOutputDevices.h: Mac platform OutputDevices functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformOutputDevices.h"

struct FMacPlatformOutputDevices : public FGenericPlatformOutputDevices
{
	static CORE_API FOutputDevice*			GetEventLog();
	static CORE_API FOutputDeviceError*      GetError();
};

typedef FMacPlatformOutputDevices FPlatformOutputDevices;

