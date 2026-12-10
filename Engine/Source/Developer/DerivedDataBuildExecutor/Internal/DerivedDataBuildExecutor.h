// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::DerivedData
{

/** Logs the statistics of the active build worker executor. Logs nothing after the first call. */
DERIVEDDATABUILDEXECUTOR_API void DumpBuildExecutorStats();

} // UE::DerivedData
