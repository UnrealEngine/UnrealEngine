// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/ErrorReporting.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceNull.h"

namespace UE::Mass::ErrorReporting
{
// TU-local: internal linkage so these can't be accidentally referenced from another translation unit.
static thread_local FOutputDevice* GOutputDevice = nullptr;
static FOutputDeviceNull GNullOutput;

FOutputDevice& GetOutputDevice()
{
	return GOutputDevice ? *GOutputDevice : GNullOutput;
}

FScopedOutputDevice::FScopedOutputDevice(FOutputDevice& OutputDevice)
{
	ActiveOutputDevice = GOutputDevice;
	GOutputDevice = &OutputDevice;
}

FScopedOutputDevice::~FScopedOutputDevice()
{
	GOutputDevice = ActiveOutputDevice;
}

} // namespace UE::Mass::ErrorReporting
