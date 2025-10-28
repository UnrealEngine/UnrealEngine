// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

// WITH_CURL_PLATFORM should be enabled on the platforms and configurations that
// support CURL in all or some modules in the executable.
#ifndef WITH_CURL_PLATFORM
#define WITH_CURL_PLATFORM WITH_EDITOR && PLATFORM_WINDOWS && !UE_BUILD_SHIPPING
#endif

// WITH_CURL should be enabled in Build.cs files of the modules that use curl
#ifndef WITH_CURL
#define WITH_CURL 0
#endif

#if WITH_CURL_PLATFORM

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "HAL/Thread.h"
#include "Misc/AssertionMacros.h"

#if WITH_CURL

#if PLATFORM_MICROSOFT
#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#endif

#ifdef PLATFORM_CURL_INCLUDE
#include PLATFORM_CURL_INCLUDE
#else
#include "curl/curl.h"
#endif

#if PLATFORM_MICROSOFT
#include "Microsoft/HideMicrosoftPlatformTypes.h"
#endif

#endif // WITH_CURL

/**
 * A lock structure provided to curl that it uses to guard access to data structures from functions that are the curl
 * user's (UnrealEngine's) responsibility to avoid using unsynchronized from multiple threads, e.g. the user must
 * access the functions only within a critical section of its own. This critical section is not expected to be used
 * in release version of the library because it is wastefully expensive. We enable it when debugging our usage of curl.
 * If two threads attempt to enter this critical section at the same time, we log a fatal error.
 */
struct FCurlDisallowMultithreadedLock
{
	FCriticalSection EnteredLock;
	int32 EnteredCount = 0;
	uint32 ThreadOwner = FThread::InvalidThreadId;
	TArray<uint64> OwnerStack;
};

CORE_API void* CurlDisallowMultithreadedLockAllocate();
CORE_API void CurlDisallowMultithreadedLockFree(void* In);
CORE_API void CurlDisallowMultithreadedLockLock(void* In);
CORE_API void CurlDisallowMultithreadedLockUnlock(void* In);
CORE_API void CurlSetTimeTree(void* Easy, void* Multi, bool bAdded);

#if WITH_CURL

// Initialize and ConditionalInitialize must be FORCE_INLINE so that each dll calls its own address of
// curl_set_disallowmultithreadedlock. We link curl statically into each dll using it, so every dll has its own copy
// of curl's "global" variables, and each dll needs to set the values of its own copy.
#ifndef PLATFORM_CURL_INCLUDE
#define InitializeUECurl() \
	curl_set_disallowmultithreadedlock(CurlDisallowMultithreadedLockAllocate, \
		CurlDisallowMultithreadedLockFree, CurlDisallowMultithreadedLockLock, CurlDisallowMultithreadedLockUnlock); \
	curl_set_settimetree(CurlSetTimeTree)
#else
// curl_set_disallowmultithreadedlock is only implemented in our custom version of curl
#define InitializeUECurl() 
#endif

#define ConditionalInitializeCurl(bStatusVariable) \
	do \
	{ \
		if (!bStatusVariable) \
		{ \
			bStatusVariable = true; \
			InitializeUECurl(); \
		} \
	} while (false)


#endif // WITH_CURL

#else // WITH_CURL_PLATFORM

#if WITH_CURL
#define InitializeUECurl() 
#define ConditionalInitializeCurl(bStatusVariable)
#endif

#endif // WITH_CURL_PLATFORM