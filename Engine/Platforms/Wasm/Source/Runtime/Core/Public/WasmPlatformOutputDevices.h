// Copyright Epic Games, Inc. All Rights Reserved.



#pragma once
#include "GenericPlatform/GenericPlatformOutputDevices.h"

struct CORE_API FWasmPlatformOutputDevices : FGenericPlatformOutputDevices 
{
	static FOutputDevice*				GetLog();

	/** The generic feedback context, except that it does not echo log lines the debug output device already prints */
	static FFeedbackContext*			GetFeedbackContext();
};

// generic version
typedef FWasmPlatformOutputDevices FPlatformOutputDevices;
