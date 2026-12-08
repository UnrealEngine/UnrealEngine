// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/GenericPlatformMutex.h"
#include "HAL/PThreadsRecursiveMutex.h"
#include "HAL/PThreadsSharedMutex.h"

namespace UE
{

using FPlatformRecursiveMutex = FPThreadsRecursiveMutex;
//using FPlatformSharedMutex = FPThreadsSharedMutex; // TODO: Replace the line below with this - using the generic platform rw lock for now to keep it simple.
using FPlatformSharedMutex = TGenericPlatformSharedMutex<FPThreadsRecursiveMutex>;
using FPlatformSystemWideMutex = FPlatformSystemWideMutexNotImplemented;

} // UE
