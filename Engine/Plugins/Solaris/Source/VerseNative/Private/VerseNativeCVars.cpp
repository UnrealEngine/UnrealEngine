// Copyright Epic Games, Inc. All Rights Reserved.
#include "VerseNativeCVars.h"

namespace Verse
{
TAutoConsoleVariable<bool> CVarLogEpicAuthoredVerseAPICalls(TEXT("Verse.LogEpicAPICalls"), true, TEXT("If true, log Epic API Verse functions that are called during runtime, send the report to analytics"));

TAutoConsoleVariable<bool> CVarCheckWorldContextForVerseTasks(TEXT("Verse.CheckWorldContextForVerseTasks"), true, TEXT("If true, Verse tasks will suspend unless a valid outer object for the task's content scope exists. This prevents leaking Verse tasks from executing any further Verse code after the server has begun shutting down."));

TAutoConsoleVariable<bool> CVarCheckAutoRTFMForTaskGroups(TEXT("Verse.CheckAutoRTFMForTaskGroups"), true, TEXT("If true, Verse task groups will enable additional validation for AutoRTFM transactions."));

TAutoConsoleVariable<int> CVarPredictsEnabled(
    TEXT("Verse.Predicts.Enabled"),
	0,
	TEXT("Enable <predicts> runtime functionality."));

}
