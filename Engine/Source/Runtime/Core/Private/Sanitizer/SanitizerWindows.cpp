// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/CoreMiscDefines.h"

#if PLATFORM_WINDOWS && USING_INSTRUMENTATION

#include "Sanitizer/Sanitizer.h"
#include "Sanitizer/SanitizerCommon.h"
#include "Sanitizer/RaceDetectorPlatform.h"
#include "Sanitizer/AddressSanitizerPlatform.h"
#include "Instrumentation/Defines.h"

#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"

// Process boot entry points for the sanitizer front-end: backend selection happens here.

// When building non monolithic we need to hook ourselves as fast as possible so do it here.
INSTRUMENTATION_FUNCTION_ATTRIBUTES BOOL WINAPI DllMain(
	HINSTANCE HinstDLL,
	DWORD     dwReason,
	LPVOID    LpvReserved
)
{
	switch (dwReason)
	{
	case DLL_PROCESS_ATTACH:
		UE::Sanitizer::Initialize();
		break;
	case DLL_PROCESS_DETACH:
		UE::Sanitizer::Shutdown();
		break;
	}

	return TRUE;
}

// Pre-static-init entry: dispatches to the boot hook of the backend selected on the command line.
extern "C" INSTRUMENTATION_FUNCTION_ATTRIBUTES int PreInit()
{
	return UE::Sanitizer::IsAddressSanitizerModeRequested()
		? UE::Sanitizer::AddressSanitizer::Platform::BootInitialize()
		: UE::Sanitizer::RaceDetector::Platform::BootInitialize();
}

#pragma section(".CRT$XCT",long,read)
__declspec(allocate(".CRT$XCT")) int (*SanitizerPreStaticInitFn)() = PreInit;

#include "Windows/HideWindowsPlatformTypes.h"

#endif // PLATFORM_WINDOWS && USING_INSTRUMENTATION
