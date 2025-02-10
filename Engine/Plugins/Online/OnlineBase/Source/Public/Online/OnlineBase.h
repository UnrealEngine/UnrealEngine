// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "HAL/Platform.h"
#include "HAL/IConsoleManager.h"

#ifndef ONLINE_SUCCESS
#define ONLINE_SUCCESS 0
#endif

#ifndef ONLINE_FAIL
#define ONLINE_FAIL (uint32)-1
#endif

#ifndef ONLINE_IO_PENDING
#define ONLINE_IO_PENDING 997
#endif

ONLINEBASE_API TAutoConsoleVariable<int32>&  GetBuildIdOverrideCVar();

/*
 * OnlineInitDependencies blocks online framework components from initializing until the
 * configured dependencies of online systems are ready. Waiting for the dependencies to be ready
 * prevents the creation of OnlineService instances using the wrong config. This functionality can
 * be used for waiting for the EOSSDK to be initialized following process forking, or for waiting
 * for the application to modify online config based on runtime changes such as environment detection.
 * 
 * To add a dependency, add an entry to the InitDependencies array under the OnlineBase section in DefaultEngine.ini.
 * Example:
 * [OnlineBase]
 * +InitDependencies=RuntimeConfig
 * 
 * Online framework components will then be blocked from initializing until NotifyDependencyResolved(TEXT("RuntimeConfig")) is called.
 */
class FOnlineInitDependencies
{
public:
	/*
	 * Returns true when all dependencies have been resolved.
	 */
	static ONLINEBASE_API bool IsReady();

	/*
	 * Mark a dependency as resolved to allow init to proceed.
	 */
	static ONLINEBASE_API void NotifyDependencyResolved(FName Dependency);

	/*
	 * Delegate fired when all online init dependencies have been resolved.
	 */
	DECLARE_MULTICAST_DELEGATE(FOnReady);
	static ONLINEBASE_API FOnReady OnReady;
};
