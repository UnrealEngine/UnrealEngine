// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
// HEADER_UNIT_SKIP - Deprecated
#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.9, "MassDebugger.h has moved to the MassCore module and been renamed to Mass/Debugger.h. "
	"Include Mass/Debugger.h from MassCore and add a MassCore dependency to your .Build.cs. "
	"UE::Mass::Debug::GetDebugDrawWorld now lives in MassEntity's MassDebuggerWorld.h.")
#include "Mass/Debugger.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_9
// Downstream code used to get the world-bound GetDebugDrawWorld helper via this header.
#include "MassDebuggerWorld.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_9
