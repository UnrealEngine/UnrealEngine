// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Use native mach semaphores for IPC.
#define UBA_USE_NATIVE_MAC_SEMAPHORES 0//PLATFORM_MAC

// Experimental. Testing to use file mappings that are backed by files to reduce page file pressure
#define UBA_ENABLE_ON_DISK_FILE_MAPPINGS 0

// Disable pthread cancellation to reduce work when waking up from event.
// No uba code should rely on cancelling threads and shutdown is gracefully so this can be disabled
#define UBA_DISABLE_PTHREAD_CANCELLATIONS 1


// Enable this to test semaphore implementation for local events
#define UBA_TEST_WINDOWS_SEMAPHORES 0


namespace uba
{
	inline constexpr bool EventIsNative = bool(PLATFORM_WINDOWS && !UBA_TEST_WINDOWS_SEMAPHORES);
}