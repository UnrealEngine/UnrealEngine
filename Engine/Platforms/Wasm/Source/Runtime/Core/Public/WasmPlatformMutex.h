// Copyright Epic Games, Inc. All Rights Reserved.
// w161: pthread mutexes; a "system-wide" mutex always succeeds (one process per page).

#pragma once

#include "CoreTypes.h"
#include "HAL/PThreadsRecursiveMutex.h"
#include "HAL/PThreadsSharedMutex.h"
#include "Misc/Timespan.h"

class FString;

namespace UE
{

class FWasmSystemWideMutex final
{
public:
	FWasmSystemWideMutex(const FWasmSystemWideMutex&) = delete;
	FWasmSystemWideMutex& operator=(const FWasmSystemWideMutex&) = delete;

	explicit FWasmSystemWideMutex(const FString& InName, FTimespan InTimeout = FTimespan::Zero())
	{
	}

	bool IsValid() const
	{
		return bOwned;
	}

	void Release()
	{
		bOwned = false;
	}

private:
	bool bOwned = true;
};

using FPlatformRecursiveMutex = FPThreadsRecursiveMutex;
using FPlatformSharedMutex = FPThreadsSharedMutex;
using FPlatformSystemWideMutex = FWasmSystemWideMutex;

} // UE
