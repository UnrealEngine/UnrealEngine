// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformOutputDevices.h"

class FOutputDevice;
class FOutputDeviceError;

struct FWasmOutputDevices : public FGenericPlatformOutputDevices
{
	static CORE_API FOutputDeviceError* GetError();
};

typedef FWasmOutputDevices FPlatformOutputDevices;
