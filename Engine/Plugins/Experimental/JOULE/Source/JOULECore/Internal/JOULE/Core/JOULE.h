// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"

JOULECORE_API DECLARE_LOG_CATEGORY_EXTERN(LogJoule, Log, All);

#define JOULE_LOG(Severity, Category, Format, ...) UE_LOG(LogJoule, Severity, TEXT("[" #Category "] " Format), ##__VA_ARGS__)

#define JOULE_CHECK(Expr) checkf((Expr), TEXT("JOULE: Check failed: %hs"), #Expr)

namespace JOULE
{
	JOULECORE_API bool IsJOULEDumpEnabled();
}
