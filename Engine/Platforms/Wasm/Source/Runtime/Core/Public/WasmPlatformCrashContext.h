// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "GenericPlatform/GenericPlatformCrashContext.h"

struct FWasmCrashContext : FGenericCrashContext
{
	using FGenericCrashContext::FGenericCrashContext;

	static CORE_API void SetHandler(UE::HAL::FCrashHandlerFunction CrashHandler);
};

using FPlatformCrashContext = FWasmCrashContext;
