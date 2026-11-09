// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HAL/IConsoleManager.h"

namespace Verse
{
VERSENATIVE_API extern TAutoConsoleVariable<bool> CVarLogEpicAuthoredVerseAPICalls; // Reports Verse API from live VKPlay sessions to our data warehouse
                                                                                    
VERSENATIVE_API extern TAutoConsoleVariable<bool> CVarCheckWorldContextForVerseTasks;
VERSENATIVE_API extern TAutoConsoleVariable<bool> CVarCheckAutoRTFMForTaskGroups;

VERSENATIVE_API extern TAutoConsoleVariable<int> CVarPredictsEnabled;

VERSENATIVE_API extern TAutoConsoleVariable<float> CVarPredictsClientLoadRetryDelaySeconds;

VERSENATIVE_API extern TAutoConsoleVariable<float> CVarPredictsClientPerTickBudgetSeconds;
VERSENATIVE_API extern TAutoConsoleVariable<int32> CVarPredictsClientCallMaxLoopIterations;

VERSENATIVE_API extern TAutoConsoleVariable<float> CVarPredictsCircuitBreakerCapacity;
VERSENATIVE_API extern TAutoConsoleVariable<float> CVarPredictsCircuitBreakerLeakRate;

VERSENATIVE_API extern TAutoConsoleVariable<int32> CVarPredictsClientErrorReportMaxUncompressedSize;
VERSENATIVE_API extern TAutoConsoleVariable<int32> CVarPredictsClientErrorReportMaxTextSize;
}
