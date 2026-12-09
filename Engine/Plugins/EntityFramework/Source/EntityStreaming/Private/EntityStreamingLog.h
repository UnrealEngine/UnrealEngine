// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"
#include "Stats/Stats.h"

DECLARE_LOG_CATEGORY_EXTERN(LogEntityStreaming, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogEntityStreamingHLOD, Log, All);

DECLARE_STATS_GROUP(TEXT("Entity Streaming"), STATGROUP_EntityStreaming, STATCAT_Advanced);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Tick Editor Subsystem"), STAT_ES_TickEditorSubsystem, STATGROUP_EntityStreaming, );
DECLARE_CYCLE_STAT_EXTERN(TEXT("Tick Game Subsystem"), STAT_ES_TickGameSubsystem, STATGROUP_EntityStreaming, );
DECLARE_CYCLE_STAT_EXTERN(TEXT("Update Streaming State"), STAT_ES_UpdateStreamingState, STATGROUP_EntityStreaming, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Concurrent Async Load Requests"), STAT_ES_ConcurrentAsyncLoadRequests, STATGROUP_EntityStreaming, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Loaded Queue"), STAT_ES_LoadedQueue, STATGROUP_EntityStreaming, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Pending Init Queue"), STAT_ES_PendingInitQueue, STATGROUP_EntityStreaming, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Pending Uninit Queue"), STAT_ES_PendingUninitQueue, STATGROUP_EntityStreaming, );
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Pending Register Queue"), STAT_ES_PendingRegisterQueue, STATGROUP_EntityStreaming, );
