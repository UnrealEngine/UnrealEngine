// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// HEADER_UNIT_SKIP - Only included by program targets that depend on Launch: ConcertSyncServerLoop.inl includes LaunchEngineLoop.h.

#pragma once

#include "CoreMinimal.h"
#include "ConcertSyncServerLoopInitArgs.h"

/**
 * Utility method to shutdown the ConcertSyncServer.
 */
void ShutdownConcertSyncServer(const FString& ServiceFriendlyName);

/**
 * Blocking main loop for running a Concert Sync server application.
 */
int32 ConcertSyncServerLoop(const TCHAR* CommandLine, const FConcertSyncServerLoopInitArgs& InitArgs);

#include "ConcertSyncServerLoop.inl"
