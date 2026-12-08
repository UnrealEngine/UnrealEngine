// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "GenericPlatform/GenericPlatformCrashContext.h"

struct FWasmCrashContext : FGenericCrashContext
{
	using FGenericCrashContext::FGenericCrashContext;

	static CORE_API void SetHandler(UE::HAL::FCrashHandlerFunction CrashHandler);
};

using FPlatformCrashContext = FWasmCrashContext;
