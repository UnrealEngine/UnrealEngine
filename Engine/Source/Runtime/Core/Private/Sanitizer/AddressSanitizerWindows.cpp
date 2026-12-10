// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/CoreMiscDefines.h"

#if PLATFORM_WINDOWS && USING_INSTRUMENTATION

#include "Sanitizer/AddressSanitizerPlatform.h"
#include "Instrumentation/Defines.h"

#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"

namespace UE::Sanitizer::AddressSanitizer::Platform {

	INSTRUMENTATION_FUNCTION_ATTRIBUTES int BootInitialize()
	{
		// Nothing to do: this backend has no thread tracking or context TLS. The allocator proxy
		// and shadow are set up in Initialize, early enough for heap-only sanitization.
		return 0;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool InitializePlatform()
	{
		SYSTEM_INFO SI;
		GetSystemInfo(&SI);

		// Classic ASan geometry: 1 shadow byte per 8 application bytes, covering the entire address range
		// (shadow-of-shadow included, those pages are just never touched). ~16TB reserved on a 128TB VA,
		// committed on demand by the shadow exception handler.
		InitShadowMemory((UPTRINT)SI.lpMaximumApplicationAddress >> 3);

		InstallShadowExceptionHandler();
		HideFirstChanceExceptionInVisualStudio();

		return true;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES bool CleanupPlatform()
	{
		// Deliberately nothing: the malloc proxy outlives Shutdown and relies on the shadow to classify
		// pointers, so the shadow and the exception handler must stay valid until process death.
		return true;
	}
}

#include "Windows/HideWindowsPlatformTypes.h"

#endif // PLATFORM_WINDOWS && USING_INSTRUMENTATION
