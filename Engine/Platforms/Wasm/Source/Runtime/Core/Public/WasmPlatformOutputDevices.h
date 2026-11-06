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

	/**
	 * The generic log file name, made absolute. With Saved on OPFS another instance of the page can hold that file (OPFS
	 * allows one writer per file): the old instance of a reload, for a moment, or a second tab of the same site. The
	 * first call waits for a reload's old instance (until about 2.5 s after the page's navigation), then picks
	 * <Project>_2.log (_3, ...) instead, and says so in one Display line.
	 */
	static CORE_API FString GetAbsoluteLogFilename();
};

typedef FWasmOutputDevices FPlatformOutputDevices;
