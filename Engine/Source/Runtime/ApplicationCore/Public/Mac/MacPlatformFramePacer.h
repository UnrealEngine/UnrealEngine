// Copyright Epic Games, Inc. All Rights Reserved.


/*=============================================================================================
	MacPlatformFramePacer.h: Apple Mac platform frame pacer classes.
==============================================================================================*/


#pragma once
#include "GenericPlatform/GenericPlatformFramePacer.h"

#define UE_API APPLICATIONCORE_API

struct FMacFramePacer;

typedef void (^FMacFramePacerHandler)(uint32 CGDirectDisplayID, double OutputSeconds, double OutputDuration);

/**
 * Mac implementation of FGenericPlatformRHIFramePacer
 **/
struct FMacPlatformRHIFramePacer : public FGenericPlatformRHIFramePacer
{
    // FGenericPlatformRHIFramePacer interface
    static UE_API bool IsEnabled();
	static UE_API void InitWithEvent(class FEvent* TriggeredEvent);
	static UE_API void AddHandler(FMacFramePacerHandler Handler);
	static UE_API void AddEvent(uint32 CGDirectDisplayID, class FEvent* TriggeredEvent);
	static UE_API void RemoveHandler(FMacFramePacerHandler Handler);
    static UE_API void Destroy();
    
    /** Access to the Mac Frame Pacer: CVDisplayLink */
    static UE_API FMacFramePacer* FramePacer;
};


typedef FMacPlatformRHIFramePacer FPlatformRHIFramePacer;
typedef FMacFramePacerHandler FPlatformRHIFramePacerHandler;

#undef UE_API
