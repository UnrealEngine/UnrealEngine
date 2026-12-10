// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformIoDispatcher.h"

#ifndef PLATFORM_IMPLEMENTS_IO
#define PLATFORM_IMPLEMENTS_IO 0
#endif

// Remove the guard once all platforms has platform I/O dispatcher header
#if PLATFORM_IMPLEMENTS_IO
#include "HAL/PreprocessorHelpers.h"
#include COMPILED_PLATFORM_HEADER_WITH_PREFIX(IO, PlatformIoDispatcher.h)
#else
#include "IO/GenericPlatformIoDispatcher.h"
#endif

DEFINE_LOG_CATEGORY(LogPlatformIoDispatcher);

namespace UE
{

TUniquePtr<IPlatformIoDispatcher> GPlatformIoDispatcher;

extern TUniquePtr<IPlatformIoDispatcher> MakeGenericPlatformIoDispatcher(FPlatformIoDispatcherCreateParams&&);

void FPlatformIoDispatcher::Create(FPlatformIoDispatcherCreateParams&& Params)
{
	if (Params.bForceGeneric)
	{
		GPlatformIoDispatcher = MakeGenericPlatformIoDispatcher(MoveTemp(Params));
	}
	else
	{
		GPlatformIoDispatcher = FPlatformIoDispatcherFactory::Create(MoveTemp(Params));
	}
}

void FPlatformIoDispatcher::Initialize()
{
	if (GPlatformIoDispatcher.IsValid())
	{
		if (FIoStatus Status = GPlatformIoDispatcher->Initialize(); Status.IsOk() == false)
		{
			UE_LOGF(LogPlatformIoDispatcher, Fatal, "Failed to initialize platform I/O dispatcher, reason '%ls'", *Status.ToString());
		}
	}
}

void FPlatformIoDispatcher::Shutdown()
{
	GPlatformIoDispatcher.Reset();
}

IPlatformIoDispatcher& FPlatformIoDispatcher::Get()
{
	return *GPlatformIoDispatcher;
}

IPlatformIoDispatcher* FPlatformIoDispatcher::TryGet()
{
	return GPlatformIoDispatcher.Get();
}

} // namespace UE
