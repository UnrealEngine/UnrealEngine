// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

class FPakPlatformFile;

namespace UE::PakFile
{

/** Registers a UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider that reports PakPlatformFile. */
void RegisterDebugProvider(FPakPlatformFile& PakPlatformFile);

void UnregisterDebugProvider(FPakPlatformFile& PakPlatformFile);

} // namespace UE::PakFile

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
