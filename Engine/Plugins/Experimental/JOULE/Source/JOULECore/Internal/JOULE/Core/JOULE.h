// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"

JOULECORE_API DECLARE_LOG_CATEGORY_EXTERN(LogJoule, Log, All);

#define JOULE_LOG(Severity, Category, Format, ...) UE_LOGF(LogJoule, Severity, "[" #Category "] " Format, ##__VA_ARGS__)

#define JOULE_CHECK(Expr) checkf((Expr), TEXT("JOULE: Check failed: %hs"), #Expr)
