// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
