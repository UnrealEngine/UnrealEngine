// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifndef PLATFORM_IMPLEMENTS_IO
#define PLATFORM_IMPLEMENTS_IO 0
#endif

#include "Templates/UniquePtr.h"

namespace UE
{

class FGenericPlatformIoDispatcherFactory
{
public:
	CORE_API static TUniquePtr<class IPlatformIoDispatcher> Create(struct FPlatformIoDispatcherCreateParams&&);
};

// Remove the guard once all platforms has platform I/O dispatcher header
#if !PLATFORM_IMPLEMENTS_IO
using FPlatformIoDispatcherFactory = FGenericPlatformIoDispatcherFactory;
#endif

}
