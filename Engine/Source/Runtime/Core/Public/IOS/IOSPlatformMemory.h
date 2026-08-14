// Copyright Epic Games, Inc. All Rights Reserved.


/*=============================================================================================
	IOSPlatformMemory.h: IOS platform memory functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformMemory.h"
#include "Apple/ApplePlatformMemory.h"

/**
* IOS implementation of the memory OS functions
**/
struct FIOSPlatformMemory : public FApplePlatformMemory
{
    // added this for now because Crashlytics doesn't properly break up different callstacks all ending in UE_LOGF(LogXXX, Fatal, ...)
    [[noreturn]] static CORE_API void OnOutOfMemory(uint64 Size, uint32 Alignment);
};

typedef FIOSPlatformMemory FPlatformMemory;
