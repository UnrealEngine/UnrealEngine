// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

class FDefaultPakPlatformFile;

namespace UE::PakFile
{

/** Registers a UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider that reports PakPlatformFile. */
void RegisterDebugProvider(FDefaultPakPlatformFile& PakPlatformFile);

void UnregisterDebugProvider(FDefaultPakPlatformFile& PakPlatformFile);

} // namespace UE::PakFile

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
