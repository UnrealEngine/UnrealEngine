// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityStreamingLog.h"

DEFINE_LOG_CATEGORY(LogEntityStreaming);
DEFINE_LOG_CATEGORY(LogEntityStreamingHLOD);

DEFINE_STAT(STAT_ES_TickEditorSubsystem);
DEFINE_STAT(STAT_ES_TickGameSubsystem);
DEFINE_STAT(STAT_ES_UpdateStreamingState);
DEFINE_STAT(STAT_ES_ConcurrentAsyncLoadRequests);
DEFINE_STAT(STAT_ES_LoadedQueue);
DEFINE_STAT(STAT_ES_PendingInitQueue);
DEFINE_STAT(STAT_ES_PendingUninitQueue);
DEFINE_STAT(STAT_ES_PendingRegisterQueue);
