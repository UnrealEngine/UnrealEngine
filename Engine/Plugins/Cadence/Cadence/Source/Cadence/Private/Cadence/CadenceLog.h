// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Engine/World.h"
#include "UObject/Package.h"

/** Shared Cadence log category (defined once in CadenceSubsystem.cpp). */
DECLARE_LOG_CATEGORY_EXTERN(LogCadence, Log, All);

/** UE_CADENCE_LOG mirrors UE_LOGF (narrow format, %ls for TCHAR strings) but prefixes each line with GFrameCounter, which the sub-tick loop advances multiple times per presented frame; use GetCadenceFrameNumber for the sim frame. */
#define UE_CADENCE_LOG(Verbosity, Format, ...) \
	UE_LOGF(LogCadence, Verbosity, "[GFrame %llu] " Format, (uint64)GFrameCounter, ##__VA_ARGS__)

/** Per-world tag (PIE package + net mode) for readable logging when multiple UWorlds share one stream. */
inline FString CadenceWorldTag(const UWorld* World)
{
	if (World == nullptr)
	{
		return TEXT("<null world>");
	}

	const TCHAR* NetModeStr = TEXT("?");
	switch (World->GetNetMode())
	{
	case NM_Standalone:      NetModeStr = TEXT("Standalone");   break;
	case NM_DedicatedServer: NetModeStr = TEXT("DedServer");    break;
	case NM_ListenServer:    NetModeStr = TEXT("ListenServer"); break;
	case NM_Client:          NetModeStr = TEXT("Client");       break;
	default: break;
	}

	return FString::Printf(TEXT("%s/%s"), *GetNameSafe(World->GetOutermost()), NetModeStr);
}
