// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Provides PLATFORM_APPLE and UE_BUILD_SHIPPING for the gate below.
#include "Apple/ApplePlatformMemory.h"

// Support for proxying the default malloc zone, so that libmalloc and system framework allocations can be attributed to LLM.
#ifndef APPLE_SUPPORT_MALLOC_ZONE_PROXY
#	define APPLE_SUPPORT_MALLOC_ZONE_PROXY (PLATFORM_APPLE && !UE_BUILD_SHIPPING)
#endif // APPLE_SUPPORT_MALLOC_ZONE_PROXY

namespace AppleMZO
{
	void InstallMallocZoneProxy();

	/** True if the proxy reports malloc allocations to LLM. Set by InstallMallocZoneProxy and unchanged after it. */
	bool IsReportingToLLM();
}
