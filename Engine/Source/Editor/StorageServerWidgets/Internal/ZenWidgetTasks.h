// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Tasks/Task.h"

#define UE_API STORAGESERVERWIDGETS_API

namespace UE::Zen
{

// Tasks must finish before this module unloads; object captures do not keep DLL code mapped.
// Registration after shutdown begins waits synchronously.
UE_API void TrackWidgetTask(const UE::Tasks::FTask& Task);

// Any thread; reload has no engine-exit signal, so tasks also need this shutdown flag.
UE_API bool IsWidgetModuleShuttingDown();

// Any thread; queues URLs through a removable module-owned ticker, not callbacks that can survive unload.
UE_API void OpenUrlOnGameThread(FString Url);

// Game thread only; query without launching a server. No browser on lookup failure or exit.
UE_API void OpenLocalServiceUrlAsync(FString PathAndQuery);

}

#undef UE_API
