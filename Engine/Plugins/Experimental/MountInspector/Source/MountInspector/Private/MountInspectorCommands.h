// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

namespace UE::MountInspector::Private
{

/** Called from module startup and shutdown, so the commands only exist while the model they use does. */
void RegisterConsoleCommands();
void UnregisterConsoleCommands();

} // namespace UE::MountInspector::Private

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
