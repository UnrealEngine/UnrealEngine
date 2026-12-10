// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

