// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HAL/IConsoleManager.h"

namespace Verse
{
VERSENATIVE_API extern TAutoConsoleVariable<bool> CVarLogEpicAuthoredVerseAPICalls; // Reports Verse API from live VKPlay sessions to our data warehouse
                                                                                    
VERSENATIVE_API extern TAutoConsoleVariable<bool> CVarCheckWorldContextForVerseTasks;
VERSENATIVE_API extern TAutoConsoleVariable<bool> CVarCheckAutoRTFMForTaskGroups;

VERSENATIVE_API extern TAutoConsoleVariable<int> CVarPredictsEnabled;
}
