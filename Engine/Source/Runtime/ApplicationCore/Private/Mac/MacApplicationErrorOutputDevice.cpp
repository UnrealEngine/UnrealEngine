// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mac/MacApplicationErrorOutputDevice.h"
#include "Mac/MacSystemIncludes.h"
#include "HAL/PlatformApplicationMisc.h"

#include <pthread.h>

void FMacApplicationErrorOutputDevice::HandleErrorRestoreUI()
{
	// The crash allocator may park the main thread while it holds locks needed by these UI calls.
	if (!pthread_main_np())
	{
		return;
	}

	// Unhide the mouse.
	// @TODO: Remove usage of deprecated CGCursorIsVisible function
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	while (!CGCursorIsVisible())
	{
		CGDisplayShowCursor(kCGDirectMainDisplay);
	}
#pragma clang diagnostic pop
	// Release capture and allow mouse to freely roam around.
	CGAssociateMouseAndMouseCursorPosition(true);

	FPlatformApplicationMisc::ClipboardCopy(GErrorHist);
}
