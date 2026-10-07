// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

class FPakPlatformFile;

namespace UE::PakFile
{

/**
 * Registers the UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider that reports PakPlatformFile.
 * Only the first FPakPlatformFile to register is reported, and a second one ensures.
 */
void RegisterDebugProvider(FPakPlatformFile& PakPlatformFile);

void UnregisterDebugProvider(FPakPlatformFile& PakPlatformFile);

} // namespace UE::PakFile

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
