// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

struct FMassExecutionContext;
class UWorld;

namespace UE::Mass::Debug
{
	/**
	 * Fetches the right world to draw the debug drawing in, depending on the state of mass.debug.ServerPIEDebugDrawMode.
	 * Makes sense only in PIE, nop for other cases. Will return nullptr if drawing shouldn't be attempted,
	 * for example when mass.debug.ServerPIEDebugDrawMode = 1 and the call is on client.
	 */
	MASSENTITY_API extern UWorld* GetDebugDrawWorld(const FMassExecutionContext& Context);
} // namespace UE::Mass::Debug
