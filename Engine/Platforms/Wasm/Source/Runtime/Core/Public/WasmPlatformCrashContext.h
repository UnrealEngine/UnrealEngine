// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/GenericPlatformCrashContext.h"

struct FWasmCrashContext : public FGenericCrashContext
{
	FWasmCrashContext(ECrashContextType InType, const TCHAR* InErrorMessage)
		: FGenericCrashContext(InType, InErrorMessage)
	{
	}
};

typedef FWasmCrashContext FPlatformCrashContext;
