// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace UE::DerivedData
{

/** Name of the environment variable through which a Zen compute runner passes its endpoint to a streaming worker. */
inline constexpr const TCHAR* StreamingEndpointVariable = TEXT("ZEN_COMPUTE_ENDPOINT");

/** Version of the zencompute-client API that the streaming worker is compiled against. */
uint32 GetStreamingBuildWorkerApiVersion();

/**
 * Serves build actions from the Zen compute runner at Endpoint until the runner disconnects.
 *
 * The runner launches the worker with no arguments and the endpoint in the environment, and plants
 * the zencompute-client library next to the worker executable. Build functions must be registered
 * before calling this, since the worker announces every registered function when it connects.
 *
 * @return The process exit code.
 */
int32 RunStreamingBuildWorker(const FString& Endpoint);

} // UE::DerivedData
